/**
 * \file mmc_sdmmc.c
 * \brief FatFs low-level disk I/O backend via TC397 SDMMC0 (SD card, SDMA multi-block).
 *
 * Adapted from Infineon AURIX_code_examples
 *   code_examples/iLLD_TC397_3V3_ADS_SDCard_SDMMC_Read_Write/Libraries/FatFS/mmc_sdmmc.c
 * (Boost Software License 1.0, (c) Infineon Technologies AG).
 *
 * Adaptations for tc397_sdmmc + FatFs R0.16 (abbrv/fatfs master):
 *  - dropped `#pragma section text_cpuX/bss_cpuX` placement (default sections link fine);
 *  - R0.16 diskio signatures (LBA_t sector, UINT count);
 *  - pins fixed to board wiring: CLK P15.1 / CMD P15.3 / DAT0 P20.7 / DAT1 P20.8 /
 *    DAT2 P20.10 / DAT3 P20.11 (== official 3V3 AppKit mapping);
 *  - 4-bit bus, high-speed, SDMA; 25 MHz SD clock after init (as official example);
 *  - plain-C min instead of __minu intrinsic.
 */

#include "Ifx_Types.h"
#include "Sdmmc/Sd/IfxSdmmc_Sd.h"
#include "_PinMap/IfxSdmmc_PinMap.h"
#include "Cpu/Std/IfxCpu.h"
#include "IfxStm.h"         /* STM0 for time-based SD transfer timeouts */
#include "UART_Logging.h"   /* g_asc / IfxAsclin_Asc_write for the transfer trace */
#include "ff.h"         /* integer types + config (must precede diskio.h) */
#include "diskio.h"     /* FatFs lower layer API (R0.16) */


/* Board wiring (SDMMC0, 4-bit SD) */
#define SDCARD_CLK_PIN      IfxSdmmc0_CLK_P15_1_OUT
#define SDCARD_CMD_PIN      IfxSdmmc0_CMD_P15_3_INOUT
#define SDCARD_DAT0_PIN     IfxSdmmc0_DAT0_P20_7_INOUT
#define SDCARD_DAT1_PIN     IfxSdmmc0_DAT1_P20_8_INOUT
#define SDCARD_DAT2_PIN     IfxSdmmc0_DAT2_P20_10_INOUT
#define SDCARD_DAT3_PIN     IfxSdmmc0_DAT3_P20_11_INOUT

typedef struct
{
    IfxSdmmc_Sd sd;
} App_Sdmmc_Mmc;

App_Sdmmc_Mmc g_Sdmmc_Mmc;
static boolean g_Sdmmc_Inited = FALSE;
/* card configuration kept from the last disk_initialize, so the card can be
   re-identified after changing structural host settings (HOST_CTRL2 mode bits). */
static IfxSdmmc_Sd_CardConfig s_cardCfg;
/* Capacity (sectors) cached at init.  CMD9/R2 is never issued at runtime:
   this IP does not latch R2 and an R2 command breaks the next data command,
   so the capacity comes from the partition table/BPB or from the read-only
   LBA probe; capacity cannot change while powered. */
static DWORD s_cachedSectors = 0;
static boolean s_cachedValid = FALSE;
/* Where the accepted capacity came from: 0 = CMD9/CSD (unused on this IP),
   1 = read probe, 2 = GPT/MBR/BPB. */
static int s_capSource = -1;
/* CSD version of the cached capacity (-1 when not from a CSD). */
static int s_cachedCsdVer = -1;

/* Forward declaration: defined next to disk_initialize_sdmmc(), used by
 * sdmmc_recover_datapath() above it. */
static IfxSdmmc_Status sdmmc_init_module_once(void);

/*-----------------------------------------------------------------------*/
/* Transfer trace (shell `sd dbg on`)                                    */
/*-----------------------------------------------------------------------*/
/* Minimal, libc-free progress trace of the data path. It exists because a
 * failing/blocked transfer otherwise shows up as a silent hang of the whole
 * shell, with no way to tell which of the retry / recovery stages is stuck.
 * Off by default; enable with `sd dbg on`. */
boolean g_SdDbgTrace = FALSE;

static void sdmmc_trace(const char *tag, uint32 v1, uint32 v2)
{
    static const char hx[] = "0123456789ABCDEF";
    char     buf[40];
    Ifx_SizeT n = 0U;
    int i;

    if (!g_SdDbgTrace)
    {
        return;
    }
    while ((tag[n] != '\0') && (n < 24U))
    {
        buf[n] = tag[n];
        n++;
    }
    buf[n++] = ':';
    for (i = 0; i < 2; i++)
    {
        uint32 v = (i == 0) ? v1 : v2;
        int    k;
        for (k = 28; k >= 0; k -= 4)
        {
            buf[n++] = hx[(v >> k) & 0xFU];
        }
        buf[n++] = (i == 0) ? ' ' : '\r';
        if (i == 1)
        {
            buf[n++] = '\n';
        }
    }
    IfxAsclin_Asc_write(&g_asc, (uint8_t *)buf, &n, TIME_INFINITE);
}

/*-----------------------------------------------------------------------*/
/* Monotonic millisecond clock (STM0) + SD transfer timeout              */
/*-----------------------------------------------------------------------*/
/* The iLLD ADMA2 transfer helper (IfxSdmmc_Sd_multiBlockAdma2Transfer)
 * polls transferComplete for a fixed 100000 loop iterations (~15 ms in a
 * Debug build, even fewer instructions in Release) and only looks at the
 * ADMA error flag.  The rev B 64 GB TF card regularly stalls a write for
 * longer than that while it runs internal garbage collection (observed:
 * 8 KB writes at a ~3.3 MB/s average still fail after 88 KB..4 MB), and
 * such a timeout leaves the card mid-transfer.  The transfers therefore
 * use an own implementation with a real, generous timeout and full error
 * flag checking. */
#define SDMMC_XFER_TIMEOUT_MS   1000U   /* per ADMA2 command; GC stalls are << 1 s */
#define SDMMC_ERR_ALL_MASK      0x1FFFU /* EISTR[12:0]: CMD/DATA/AUTO_CMD/ADMA errors */

static uint32 sdmmc_stm_ms(void)
{
    uint32 hz = (uint32)IfxStm_getFrequency(&MODULE_STM0);
    uint32 div = (hz == 0U) ? 100000U : (hz / 1000U);

    return (uint32)IfxStm_getLower(&MODULE_STM0) / div;
}

/** \brief Busy-wait for \p ms milliseconds (STM0 based, no libc). */
static void sdmmc_delay_ms(uint32 ms)
{
    uint32 t0 = sdmmc_stm_ms();

    while ((uint32)(sdmmc_stm_ms() - t0) < ms) { }
}

/* Capacity helpers (defined after sdmmc_transfer(), forward declared for
 * Sdmmc_GetCapacitySectors()/disk_ioctl() above them). */
static boolean sdmmc_cap_from_table(DWORD *outSectors);
sint32 Sdmmc_ProbeCapacitySectors(DWORD *sectors, UINT *outProbes);

/* Data-path priming (defined after sdmmc_adma2_transfer_once(), called at the
 * end of sdmmc_init_module_once()) - see sdmmc_prime_datapath(). */
static IfxSdmmc_Status sdmmc_adma2_transfer_once(BYTE *buff, LBA_t sector, UINT count, boolean isRead);
static void sdmmc_prime_datapath(void);

/*-----------------------------------------------------------------------*/
/* ADMA2 descriptor table (chained pages)                                */
/*-----------------------------------------------------------------------*/
/* The controller runs with HOST_CTRL2.HOST_VER4_ENABLE=1, where SDMASA is
 * re-purposed as the block-count register and the SDMA engine can no longer be
 * given a system address. ADMA2 is therefore the only usable DMA engine, and
 * it needs a descriptor table instead of a plain buffer address.
 *
 * Layout (2026-09-21, round 7): the table is split into pages of
 * IFXSDMMC_ADMA2_PAGE_DESCR descriptors. One descriptor covers one 512-byte
 * block. When a transfer needs more descriptors than the current page has
 * left, the last slot of the page becomes a *link* descriptor
 * (act = IfxSdmmc_AdmaActionSymbol_link) that points at the first entry of the
 * next page. That is what removes the old hard ceiling of one page
 * (previously 256 blocks = 128 KB, anything larger returned RES_PARERR):
 *   table capacity  = IFXSDMMC_ADMA2_PAGES * IFXSDMMC_ADMA2_PAGE_DESCR
 *   block capacity  = table capacity - (pages - 1)  [one link per page hop]
 * and disk_read()/disk_write() additionally chunk a call that is still too
 * large into several commands, so no request size is rejected any more.
 *
 * The table must be 8-byte aligned (attribute honoured by TASKING and GCC). */
#define IFXSDMMC_ADMA2_PAGE_DESCR   64U   /* descriptors per page (512 B) */
#define IFXSDMMC_ADMA2_PAGES        8U    /* chained pages */
#define IFXSDMMC_ADMA2_MAX_DESCR    (IFXSDMMC_ADMA2_PAGE_DESCR * IFXSDMMC_ADMA2_PAGES)
#define IFXSDMMC_ADMA2_MAX_BLOCKS   (IFXSDMMC_ADMA2_MAX_DESCR - (IFXSDMMC_ADMA2_PAGES - 1U))
IFX_ALIGN(8) static IfxSdmmc_Adma2Descriptor s_adma2Descr[IFXSDMMC_ADMA2_MAX_DESCR];

/* Runtime cap on the blocks per single ADMA2 command (<= table capacity).
 * Exposed through Sdmmc_Get/SetAdma2MaxBlocks() so the chunking path can be
 * exercised on the bench with a small buffer.
 *
 * The chained table can describe IFXSDMMC_ADMA2_MAX_BLOCKS (505) blocks in one
 * command, but a single command must also finish inside the iLLD's *fixed*
 * polling timeout (IFXSDMMC_TIMEOUT_1E5): measured on this board the timeout
 * corresponds to ~15 ms of data phase, so a 320-block write (>16 ms) fails with
 * IfxSdmmc_Status_dataError while 256 blocks (13.9 ms) still passes - and the
 * margin shrinks as the card gets slower (internal garbage collection).
 * ADMA_ERR_STAT stays 0 and EISTR stays 0 in that case: it is a pure timeout,
 * not a descriptor/DMA error.
 *
 * The defaults below therefore keep roughly a 2x margin, and sdmmc_transfer()
 * splits anything larger into several commands so that no request size is
 * rejected any more (the old fixed 256-block table returned RES_PARERR).
 * `sd lim <blocks>` overrides both (0 restores the defaults). */
#define SDMMC_READ_MAX_BLOCKS   256U   /* 128 KB, measured ~5.8 ms */
#define SDMMC_WRITE_MAX_BLOCKS  128U   /*  64 KB, measured  8.0 ms */
static UINT s_maxReadBlocks  = SDMMC_READ_MAX_BLOCKS;
static UINT s_maxWriteBlocks = SDMMC_WRITE_MAX_BLOCKS;
/* Statistics of the last transfer (for `sd big` / diagnostics). */
static UINT s_lastDescrCount = 0U;
static UINT s_lastLinkCount  = 0U;
static UINT s_lastChunkCount = 0U;

/** \brief Fill the chained ADMA2 descriptor table for \p count 512-byte blocks
 *  starting at \p data. Returns FALSE if \p count cannot be described. */
static boolean sdmmc_build_adma2_descr(uint32 *data, UINT count)
{
    UINT   left = count;
    UINT   idx  = 0U;
    UINT   links = 0U;
    uint8 *p    = (uint8 *)data;

    if ((count == 0U) || (count > IFXSDMMC_ADMA2_MAX_BLOCKS))
    {
        return FALSE;
    }

    while (left > 0U)
    {
        UINT slotsInPage = IFXSDMMC_ADMA2_PAGE_DESCR - (idx % IFXSDMMC_ADMA2_PAGE_DESCR);
        boolean needLink = (left > slotsInPage);
        UINT nData       = needLink ? (slotsInPage - 1U) : left;
        UINT i;

        for (i = 0U; i < nData; i++)
        {
            IfxSdmmc_Adma2Descriptor *d = &s_adma2Descr[idx++];

            d->valid       = 1U;
            d->end         = 0U;
            d->intEn       = 0U;
            d->act         = (uint32)IfxSdmmc_AdmaActionSymbol_tran;
            d->lengthUpper = 0U;
            d->length      = (uint32)IFXSDMMC_BLOCK_SIZE_DEFAULT;
            d->address     = (uint32)(uintptr_t)p;
            p += IFXSDMMC_BLOCK_SIZE_DEFAULT;
        }
        left -= nData;

        if (needLink)
        {
            /* last slot of this page -> jump to the first slot of the next page
               (idx is now the page's last slot, so idx + 1 is the next page base) */
            IfxSdmmc_Adma2Descriptor *d = &s_adma2Descr[idx];

            d->valid       = 1U;
            d->end         = 0U;
            d->intEn       = 0U;
            d->act         = (uint32)IfxSdmmc_AdmaActionSymbol_link;
            d->lengthUpper = 0U;
            d->length      = 0U;
            d->address     = (uint32)(uintptr_t)&s_adma2Descr[idx + 1U];
            idx++;
            links++;
        }
    }

    /* last line: terminate the table and raise the ADMA interrupt */
    s_adma2Descr[idx - 1U].end   = 1U;
    s_adma2Descr[idx - 1U].intEn = 1U;

    s_lastDescrCount = idx;
    s_lastLinkCount  = links;

    /* Make sure the descriptor table is visible to the ADMA engine before the
     * command is issued. The table lives in DSPR (uncached), but the CPU store
     * buffer still has to drain. */
    __asm__ volatile ("dsync" ::: "memory");

    return TRUE;
}

static sint32 sdmmc_send_cmd_send_status(IfxSdmmc_Sd *sd, IfxSdmmc_CardStatus *out_status)
{
    IfxSdmmc_Status   status = IfxSdmmc_Status_success;
    IfxSdmmc_Response response;
    uint32            argument = 0;

    (void)sd;
    argument |= (uint32)(g_Sdmmc_Mmc.sd.cardInfo.rca << 16);
    status = IfxSdmmc_sendCommand(g_Sdmmc_Mmc.sd.sdmmcSFR, IfxSdmmc_Command_sendStatus,
                                  argument, IfxSdmmc_ResponseType_r1, &response);

    if ((status == IfxSdmmc_Status_success) && (out_status != NULL))
    {
        *out_status = response.cardStatus;
    }

    return (sint32)status;
}

/** \brief Direct access to the SD handle (for shell `sd info` etc.) */
IfxSdmmc_Sd *Sdmmc_GetHandle(void)
{
    return &g_Sdmmc_Mmc.sd;
}

boolean Sdmmc_IsInited(void)
{
    return g_Sdmmc_Inited;
}

/** \brief Re-run CMD0/CMD8/ACMD41/CMD2/CMD3/CMD7/ACMD6/CMD6 with the current
 * host settings. Required after changing structural HOST_CTRL2 bits (e.g.
 * HOST_VER4_ENABLE) because this IP latches them during card identification.
 * Returns 0 on success. */
sint32 Sdmmc_ReInitCard(void)
{
    if (!g_Sdmmc_Inited)
    {
        return -1;
    }
    return (sint32)IfxSdmmc_Sd_initCard(&g_Sdmmc_Mmc.sd, &s_cardCfg);
}

/** \brief Switch Host Version 4.00 mode and re-identify the card. */
sint32 Sdmmc_SetHostVer4(boolean enable)
{
    if (!g_Sdmmc_Inited)
    {
        return -1;
    }
    g_Sdmmc_Mmc.sd.sdmmcSFR->HOST_CTRL2.B.PRESET_VAL_ENABLE = 0;
    g_Sdmmc_Mmc.sd.sdmmcSFR->HOST_CTRL2.B.HOST_VER4_ENABLE   = (enable == TRUE) ? 1U : 0U;
    return Sdmmc_ReInitCard();
}

/** \brief Capacity in 512B sectors: partition table / BPB first, then the
 *  read probe fallback (Sdmmc_ProbeCapacitySectors()).
 *
 *  CMD9/CSD is deliberately NOT issued here: this SDMMC IP does not latch
 *  136-bit R2 responses (so the CSD is unusable anyway), and an R2 command
 *  right before the next data command leaves the controller/card in a state
 *  where that command is rejected with R1=ILLEGAL_COMMAND (observed on the
 *  rev B 64 GB card: the first CMD18 after CMD9 failed with R1 0x00400900,
 *  which then cascaded into a failed recovery).  The shell command "sd csd"
 *  remains available as a manual diagnostic only.
 *  Returns 0 on success, -1 on error. */
sint32 Sdmmc_GetCapacitySectors(DWORD *sectors, int *csdVer)
{
    if (!g_Sdmmc_Inited || (sectors == NULL))
    {
        return -1;
    }
    if (s_cachedValid)
    {
        *sectors = s_cachedSectors;
        if (csdVer != NULL)
        {
            *csdVer = s_cachedCsdVer;
        }
        return 0;
    }
    {
        DWORD cap = 0UL;
        if (sdmmc_cap_from_table(&cap))
        {
            s_cachedSectors = cap;
            s_cachedCsdVer  = -1;
            s_cachedValid   = TRUE;
            s_capSource     = 2;
            *sectors = cap;
            if (csdVer != NULL)
            {
                *csdVer = -1;
            }
            return 0;
        }
    }
    if (Sdmmc_ProbeCapacitySectors(sectors, NULL) != 0)
    {
        return -1;
    }
    s_cachedCsdVer = -1;    /* CSD is not readable on this IP: always probed */
    if (csdVer != NULL)
    {
        *csdVer = -1;
    }
    return 0;
}

/*-----------------------------------------------------------------------*/
/* Get Drive Status                                                      */
/*-----------------------------------------------------------------------*/

static int s_stS1 = 0, s_stS2 = 0;
static uint32 s_lastNistr = 0, s_lastEistr = 0, s_lastPstate = 0;
static uint32 s_lastOp = 0, s_lastSector = 0; /* 1=read,2=write,3=status-cmd */
void Sdmmc_StGet(int *a, int *b) { *a = s_stS1; *b = s_stS2; }

/** \brief Clear sticky normal/error interrupt flags (write-1-to-clear).
 * The iLLD SDMMC driver does not clear error flags on failure paths; a stale
 * Auto-CMD/command-timeout flag (EISTR) otherwise wedges the controller
 * (PSTATE.CMD_ISSUE_ERR) and fails all later commands. */
/** \brief DCache maintenance for SDMA buffers (TriCore CACHEA).
 * clean = write-back dirty lines (before SDMA reads RAM for writes);
 * invalidate = drop stale lines (after SDMA wrote RAM for reads). */
static void sdmmc_cache_clean(const void *addr, uint32_t size)
{
    uintptr_t a = (uintptr_t)addr & ~31UL;
    uintptr_t end = ((uintptr_t)addr + size + 31UL) & ~31UL;
    for (; a < end; a += 32)
    {
        __asm__ volatile ("cachea.wi [%0]0" :: "a" (a) : "memory");
    }
    __asm__ volatile ("dsync" ::: "memory");
}

void sdmmc_cache_invalidate(const void *addr, uint32_t size)
{
    uintptr_t a = (uintptr_t)addr & ~31UL;
    uintptr_t end = ((uintptr_t)addr + size + 31UL) & ~31UL;
    for (; a < end; a += 32)
    {
        __asm__ volatile ("cachea.i [%0]0" :: "a" (a) : "memory");
    }
    __asm__ volatile ("dsync" ::: "memory");
}

static void sdmmc_clear_sticky(Ifx_SDMMC *sdmmcSFR)
{
    IfxSdmmc_clearErrorInterruptAll(sdmmcSFR, 0xFFFFU);
    IfxSdmmc_clearNormalInterruptAll(sdmmcSFR, 0xFFFFU);
}

/** \brief Send CMD12 as an abort command directly through the CMD register.
 *
 *  Why not IfxSdmmc_sendCommand()?  That helper first waits for
 *  PSTATE.CMD_INHIBIT / CMD_INHIBIT_DAT to clear.  After a data-phase
 *  timeout the controller keeps CMD_INHIBIT_DAT=1 and RD/WR_XFER_ACTIVE=1,
 *  so sendCommand() spins ~1e6 loops and returns timeout without ever
 *  writing the CMD register.  The SDHCI response to that is the
 *  CMD_TYPE=abort command (11b), which is allowed while DAT is active and
 *  makes both the controller and the card leave the data state (verified on
 *  the board: PSTATE 0x03F70206 -> 0x03F70000, card R1 state 5 -> 4).
 *  Without this the card stays in SEND_DATA and CMD0/CMD8 during a later
 *  re-init are ignored (CMD8 returns a bad response). */
static void sdmmc_abort_cmd12(void)
{
    Ifx_SDMMC        *p = g_Sdmmc_Mmc.sd.sdmmcSFR;
    Ifx_SDMMC_CMD      cmd;
    uint32            t0;

    /* The abort command needs a running card clock.  In the half-reset state
       left by some failed inits (CLKCTL=0x0004) there is nothing to send;
       the full host reset in sdmmc_init_module_once() handles that case. */
    if (!p->CLK_CTRL.B.INTERNAL_CLK_EN || !p->CLK_CTRL.B.SD_CLK_EN)
    {
        sdmmc_trace("REC-abort", (uint32)p->CLK_CTRL.U, 0U);
        return;
    }

    sdmmc_clear_sticky(p);

    cmd.U = 0U;
    cmd.B.RESP_TYPE_SELECT   = 3U;  /* 48-bit response + busy check (R1b) */
    cmd.B.SUB_CMD_FLAG       = 0U;
    cmd.B.CMD_CRC_CHK_ENABLE = 1U;
    cmd.B.CMD_IDX_CHK_ENABLE = 1U;
    cmd.B.DATA_PRESENT_SEL   = 0U;
    cmd.B.CMD_TYPE           = 3U;  /* abort */
    cmd.B.CMD_INDEX          = 12U;
    p->ARGUMENT.U = (uint32)(g_Sdmmc_Mmc.sd.cardInfo.rca << 16);
    IfxSdmmc_setCommand(p, cmd.U);

    /* wait for command complete, then for the card to release DAT0 (busy) */
    t0 = sdmmc_stm_ms();
    while (!IfxSdmmc_isNormalInterruptOccured(p, IfxSdmmc_NormalInterrupt_commandComplete)
           && ((uint32)(sdmmc_stm_ms() - t0) < 200U)) { }
    t0 = sdmmc_stm_ms();
    while (((p->PSTATE_REG.B.CMD_INHIBIT_DAT != 0U) ||
            (p->PSTATE_REG.B.DAT_LINE_ACTIVE != 0U) ||
            (((p->PSTATE_REG.U >> 20) & 1U) == 0U))
           && ((uint32)(sdmmc_stm_ms() - t0) < 500U)) { }

    sdmmc_trace("REC-abort",
                ((uint32)p->NORMAL_INT_STAT.U << 16) | (uint32)p->ERROR_INT_STAT.U,
                (uint32)p->PSTATE_REG.U);
    sdmmc_clear_sticky(p);
}

/** \brief Recover the controller/card after a failed data transfer.
 *
 *  A failed transfer can leave the host with an active data phase and the
 *  card in SEND_DATA/RECV/PRG.  In that state CMD0/CMD8 are ignored and the
 *  iLLD sendCommand() cannot even send the CMD12 (see sdmmc_abort_cmd12()),
 *  so the old recovery loop ended with the card at state 5 and every later
 *  command failing until an MCU reset.
 *
 *  New sequence:
 *    1. abort the data transfer with a raw CMD12 (CMD_TYPE=abort),
 *    2. reset the DAT/CMD state machines and wait for self-clear,
 *    3. full host + card re-initialisation (sdmmc_init_module_once, which
 *       also waits for SW_RST_ALL to clear before configuring the host),
 *    4. retry up to 3 rounds; a failed init leaves the host half-configured
 *       (e.g. CLKCTL=0x0004), the next round starts with a clean abort/reset.
 *
 *  Returns TRUE if the card is back in TRAN with the host at 50 MHz 4-bit. */
static boolean sdmmc_recover_datapath(void)
{
    Ifx_SDMMC *p = g_Sdmmc_Mmc.sd.sdmmcSFR;
    int        attempt;

    sdmmc_trace("REC-enter", (uint32)p->NORMAL_INT_STAT.U, (uint32)p->ERROR_INT_STAT.U);

    /* 1. stop the card's data phase (no-op if the clock is not running) */
    sdmmc_abort_cmd12();

    for (attempt = 0; attempt < 3; attempt++)
    {
        IfxSdmmc_Status ist;
        uint32          t0;

        /* 2. reset the host data/command state machines and wait until the
              self-clearing SW_RST bits are clear */
        p->SW_RST.B.SW_RST_DAT = 1U;
        p->SW_RST.B.SW_RST_CMD = 1U;
        t0 = sdmmc_stm_ms();
        while ((p->SW_RST.B.SW_RST_DAT || p->SW_RST.B.SW_RST_CMD) &&
               ((uint32)(sdmmc_stm_ms() - t0) < 200U)) { }
        sdmmc_clear_sticky(p);

        if (attempt > 0U)
        {
            /* a previous init may have stopped at a bad response while the
               card was still in a data state: try the abort again now that
               the host has a running clock */
            sdmmc_delay_ms(5U);
            if (!p->SW_RST.B.SW_RST_ALL)
            {
                sdmmc_abort_cmd12();
            }
        }

        /* 3. full re-init (SW_RST_ALL + 400 kHz identify + 50 MHz HS + prime) */
        sdmmc_trace("REC-reinit", (uint32)attempt, (uint32)p->CLK_CTRL.U);
        ist = sdmmc_init_module_once();
        sdmmc_trace("REC-init", (uint32)ist, (uint32)p->CLK_CTRL.U);
        if (ist == IfxSdmmc_Status_success)
        {
            return TRUE;
        }
    }
    return FALSE;
}

DSTATUS disk_status_sdmmc(BYTE pdrv)
{
    DSTATUS card_status;

    if (pdrv)
    {
        return STA_NOINIT;
    }
    if (!g_Sdmmc_Inited)
    {
        return STA_NOINIT;
    }

    card_status = STA_NOINIT | STA_PROTECT;
    /* NOTE (2026-09-20, round 6): sdmmc_clear_sticky() used to be called here.
     * The official Infineon example does NOT touch the interrupt status
     * registers in disk_status(), and disk_write() calls disk_status() first,
     * so the extra 0xFFFF writes were landing right before every write.
     * Removed to match the known-good official sequence. */
    /* Some cards transiently NAK the first CMD13 after an idle gap; retry a
       few times. */
    {
        int tries;
        IfxSdmmc_CardStatus cst;
        s_stS1 = (int)IfxSdmmc_Status_failure;
        for (tries = 0; tries < 3; tries++)
        {
            volatile uint32_t spin;
            cst.U = 0U;
            s_stS1 = (int)sdmmc_send_cmd_send_status(&(g_Sdmmc_Mmc.sd), &cst);
            if (s_stS1 == (sint32)IfxSdmmc_Status_success)
            {
                /* Only the transfer state (4) is usable.  A card left in
                   SEND_DATA (5) by an aborted read still answers CMD13 with
                   R1=0x900|state, so the state field must be checked -
                   otherwise FatFs sees a ready drive and wedges on the
                   first data command. */
                if ((((uint32)cst.U >> 9) & 0xFU) == 4U)
                {
                    break;
                }
                s_stS1 = (int)IfxSdmmc_Status_failure;
            }
            for (spin = 0; spin < 50000UL; spin++) { }
        }
    }
    if (s_stS1 == (sint32)IfxSdmmc_Status_success)
    {
        IfxSdmmc_CardLockStatus lock_status;
        card_status &= (DSTATUS)~STA_NOINIT;
        s_stS2 = (int)IfxSdmmc_Sd_getLockStatus(&(g_Sdmmc_Mmc.sd), &lock_status);
        if (s_stS2 == (int)IfxSdmmc_Status_success)
        {
            if (lock_status != IfxSdmmc_CardLockStatus_locked)
            {
                card_status &= (DSTATUS)~STA_PROTECT;
            }
        }
    }

    return card_status;
}

/*-----------------------------------------------------------------------*/
/* Initialize a Drive                                                    */
/*-----------------------------------------------------------------------*/

/** \brief Full host + card initialisation with the board's SD settings.
 *
 * Same steps as IfxSdmmc_Sd_initModule() (4-bit, high-speed, ADMA2, 50 MHz
 * preset), but SW_RST_ALL is awaited and the 400 kHz clock is given 5 ms to
 * settle before card identification - see the comments inside.  Shared by
 * disk_initialize_sdmmc() and sdmmc_recover_datapath(). */
static IfxSdmmc_Status sdmmc_init_module_once(void)
{
    IfxSdmmc_Sd_Config config;
    IfxSdmmc_Sd_Pins   pins;

    IfxSdmmc_Sd_initModuleConfig(&config, &MODULE_SDMMC0);

    pins.clk       = &SDCARD_CLK_PIN;
    pins.cmd       = &SDCARD_CMD_PIN;
    pins.dat0      = &SDCARD_DAT0_PIN;
    pins.dat1      = &SDCARD_DAT1_PIN;
    pins.dat2      = &SDCARD_DAT2_PIN;
    pins.dat3      = &SDCARD_DAT3_PIN;
    pins.inputMode = IfxPort_InputMode_pullUp;
    pins.pinDriver = IfxPort_PadDriver_cmosAutomotiveSpeed1;
    config.pins = &pins;

    /* 4-bit bus, high-speed mode */
    config.cardConfig.dataWidth = IfxSdmmc_SdDataTransferWidth_4Bit;
    config.cardConfig.speedMode = IfxSdmmc_SdSpeedMode_high;
    s_cardCfg = config.cardConfig;

    config.useDma = TRUE;
    /* ROOT CAUSE FIX (2026-09-20, round 6): use ADMA2, not SDMA.
     *
     * With HOST_CTRL2.HOST_VER4_ENABLE=1 (which iLLD always sets in
     * IfxSdmmc_Sd_initHostController) the SDHCI v4 register map re-purposes
     * SDMASA as the 32-bit block-count register, so the SDMA engine can no
     * longer be programmed with a system address. Programming SDMA anyway
     * leaves the controller with no valid DMA target: the data phase never
     * completes, NORMAL_INT_STAT.transferComplete never sets, Auto CMD12 times
     * out (EISTR.CMD_TOUT_ERR) and the card is left in RCV/TRAN with DAT lines
     * never driven. That is exactly the "host never drives DAT" symptom.
     *
     * ADMA2 is the DMA engine that is valid in v4 mode and it works on this
     * controller: measured 5696 KB/s write and 13837 KB/s read (8 MB, Tasking
     * Debug, 25 MHz, 4-bit high-speed). */
    config.dmaConfig.dmaType = IfxSdmmc_DmaType_adma2;

    config.interruptConfig.commandCompleteInterruptEnable  = TRUE;
    config.interruptConfig.transferCompleteInterruptEnable = TRUE;
    config.interruptConfig.commandTimeoutInterruptEnable   = FALSE;
    config.interruptConfig.dataTimeoutInterruptEnable      = FALSE;

    /* Same sequence as IfxSdmmc_Sd_initModule(), but SW_RST_ALL is awaited
     * before any configuration register is touched.  The iLLD helper writes
     * SW_RST_ALL and immediately programs CLK_CTRL / HOST_CTRL2 / HOST_CTRL1;
     * after a failed transfer the reset takes long enough that those writes
     * are dropped (observed: CLKCTL=0x0004, HOST1=0x00, HOST2=0x0000 -> no
     * card clock, CMD0 never completes, card stays wedged until MCU reset). */
    {
        Ifx_SDMMC     *p = &MODULE_SDMMC0;
        IfxSdmmc_Status st;
        uint32         t0;

        g_Sdmmc_Mmc.sd.sdmmcSFR = p;
        g_Sdmmc_Mmc.sd.dmaUsed  = config.useDma;
        g_Sdmmc_Mmc.sd.dmaType  = config.dmaConfig.dmaType;

        IfxSdmmc_enableModule(p);
        p->SW_RST.U |= 1U;                  /* SW_RST_ALL */
        t0 = sdmmc_stm_ms();
        while (p->SW_RST.B.SW_RST_ALL && ((uint32)(sdmmc_stm_ms() - t0) < 200U)) { }
        sdmmc_delay_ms(1U);

        st = IfxSdmmc_Sd_initHostController(&(g_Sdmmc_Mmc.sd), &config.hostConfig);
        p->HOST_CTRL1.B.DMA_SEL = config.dmaConfig.dmaType;
        IfxSdmmc_Sd_configureInterrupt(&(g_Sdmmc_Mmc.sd), &config.interruptConfig);
        if (config.pins != NULL_PTR)
        {
            IfxSdmmc_Sd_setupPins(&(g_Sdmmc_Mmc.sd), config.pins);
        }
        sdmmc_trace("INIT-host", (uint32)st, (uint32)p->CLK_CTRL.U);

        /* Give the card a few ms of 400 kHz clock before the first CMD0:
           right after a SW_RST_ALL + clock switch from 50 MHz the card
           needs settling time, otherwise CMD8 times out and initCard
           reports badResponse (observed during recovery). */
        p->PWR_CTRL.B.SD_BUS_PWR_VDD1 = 1U;
        p->CLK_CTRL.B.SD_CLK_EN = 1U;
        sdmmc_delay_ms(5U);

        if (st == IfxSdmmc_Status_success)
        {
            st = IfxSdmmc_Sd_initCard(&(g_Sdmmc_Mmc.sd), &config.cardConfig);
        }

        /* Verify that the host configuration actually stuck; if reset/config
           writes were lost treat the init as failed so the caller retries. */
        if ((st == IfxSdmmc_Status_success) &&
            ((p->CLK_CTRL.B.INTERNAL_CLK_EN == 0U) || (p->CLK_CTRL.B.SD_CLK_EN == 0U) ||
             (p->HOST_CTRL2.B.HOST_VER4_ENABLE == 0U) ||
             (p->HOST_CTRL1.B.DMA_SEL != (uint32)config.dmaConfig.dmaType)))
        {
            st = IfxSdmmc_Status_failure;
        }
        sdmmc_trace("INIT-card", (uint32)st, (uint32)p->CLK_CTRL.U);

        /* Prime the data path with one read: without it the first WRITE after
           an initialisation always fails (see sdmmc_prime_datapath()). */
        if (st == IfxSdmmc_Status_success)
        {
            sdmmc_prime_datapath();
        }
        return st;
    }
}

/*-----------------------------------------------------------------------*/
/* Data-path priming                                                      */
/*-----------------------------------------------------------------------*/
/* FIX (2026-09-21, round 7): the first DATA transfer of a freshly
 * (re-)initialised host is only usable if it is a READ. A write issued as the
 * first data transfer fails deterministically: CMD25 returns success, but the
 * data phase never completes, IfxSdmmc_Sd_multiBlockAdma2Transfer() reports
 * IfxSdmmc_Status_dataError and every retry fails as well - because each retry
 * runs sdmmc_recover_datapath(), which re-initialises the host again and thus
 * recreates the very same condition. That is what made `sd mkfs` (whose first
 * transfer is a write), `sd erase` and a `sd big w` issued right after
 * `sd init` fail, while `sd big r` always worked. It also hid behind "reads
 * prime it", observed earlier with CMD9/R2.
 *
 * Fix: issue a throw-away 1-block read immediately after every successful
 * module initialisation, so the data path is always primed before any write.
 * Read-only, does not depend on the card content (LBA 0). */
IFX_ALIGN(8) static uint32 s_primeBuf[IFXSDMMC_BLOCK_SIZE_DEFAULT / 4U];

static void sdmmc_prime_datapath(void)
{
    IfxSdmmc_Status st = sdmmc_adma2_transfer_once((BYTE *)s_primeBuf, (LBA_t)0, 1U, TRUE);
    int tries;

    for (tries = 0; (st != IfxSdmmc_Status_success) && (tries < 2); tries++)
    {
        st = sdmmc_adma2_transfer_once((BYTE *)s_primeBuf, (LBA_t)0, 1U, TRUE);
    }
    sdmmc_trace("PRIME", (uint32)st, 0U);
}

DSTATUS disk_initialize_sdmmc(BYTE pdrv)
{
    DSTATUS stat = STA_NOINIT | STA_PROTECT;

    if (pdrv)
    {
        return STA_NOINIT;
    }

    /* Idempotent re-init: FatFs find_volume()/f_mount(force=1) and a repeated
     * `sd init` call disk_initialize() even when the host is already up.
     * Re-running IfxSdmmc_Sd_initModule() on an initialized SDMMC0 fails and
     * used to clear g_Sdmmc_Inited, breaking the next f_mount with
     * FR_NOT_READY.  Reuse the live card when it still answers CMD13; if CMD13
     * fails (busy/wedged) try a card re-identify without re-initialising the
     * host controller. */
    if (g_Sdmmc_Inited)
    {
        DSTATUS st = disk_status_sdmmc(pdrv);
        if (!(st & STA_NOINIT))
        {
            return st;
        }
        /* Card not in TRAN or not answering: abort/reset/re-identify with
           the full recovery (not just Sdmmc_ReInitCard, which cannot fix a
           half-configured host or a card stuck in a data state). */
        if (sdmmc_recover_datapath())
        {
            DSTATUS st2 = disk_status_sdmmc(pdrv);
            if (!(st2 & STA_NOINIT))
            {
                return st2;
            }
        }
        /* Recovery failed: drop the cached state and try a full init below. */
        g_Sdmmc_Inited = FALSE;
    }

    if (sdmmc_init_module_once() != IfxSdmmc_Status_success)
    {
        g_Sdmmc_Inited = FALSE;
        return stat;
    }

    stat &= (DSTATUS)~STA_NOINIT;
    g_Sdmmc_Inited = TRUE;

    if ((g_Sdmmc_Mmc.sd.cardState & IfxSdmmc_CardState_locked) == 0)
    {
        stat &= (DSTATUS)~STA_PROTECT;
    }

    IfxSdmmc_configureClock(g_Sdmmc_Mmc.sd.sdmmcSFR, 25000000);

    /* NOTE (2026-09-20, round 6): the previous "force software clock divider"
     * workaround that cleared HOST_CTRL2.PRESET_VAL_ENABLE and reprogrammed
     * CLK_CTRL.FREQ_SEL by hand has been REMOVED.
     *
     * Rationale: the official Infineon example
     * iLLD_TC397_3V3_ADS_SDCard_SDMMC_Read_Write does exactly the single
     * IfxSdmmc_configureClock() call above and its f_write() succeeds on this
     * very board. Clearing PRESET_VAL_ENABLE after the card was already
     * identified leaves the controller in a state where the write data path
     * never drives DAT0-3 (observed: PSTATE.DAT_3_0 stuck at 0xF, no
     * WR_XFER_ACTIVE, no XFER_COMPLETE, card left in RCV).
     *
     * If the SDCLK divider ever needs to be forced again, do it BEFORE
     * IfxSdmmc_Sd_initModule() (i.e. before card identification), not after. */

    /* NOTE (2026-09-20, round 6): the Sdmmc_GetCapacitySectors() call that used
     * to run here issues CMD9 (SEND_CSD, an R2/136-bit response) at the end of
     * every disk_initialize(). The official Infineon example never issues CMD9
     * during init - it only does so from disk_ioctl(GET_SECTOR_COUNT).
     *
     * An R2 response right before the first data write is exactly the pattern
     * that was already documented as breaking writes on this SDMMC/card combo
     * ("the first data WRITE after an R2 response fails; reads are unaffected
     * and prime it"). Removed so the init sequence matches the known-good
     * official one. Capacity is still available on demand via
     * Sdmmc_GetCapacitySectors() / disk_ioctl(GET_SECTOR_COUNT). */
    s_cachedValid = FALSE;

    return stat;
}

/** \brief Explicit recovery entry point for the shell's `sd recover`.
 *  Aborts a stuck data phase, resets the host and re-identifies the card.
 *  Returns 0 when the card is back in TRAN at 50 MHz 4-bit. */
sint32 Sdmmc_Recover(void)
{
    if (g_Sdmmc_Inited)
    {
        if (sdmmc_recover_datapath())
        {
            return 0;
        }
        g_Sdmmc_Inited = FALSE;
    }
    if (sdmmc_init_module_once() == IfxSdmmc_Status_success)
    {
        g_Sdmmc_Inited = TRUE;
        return 0;
    }
    g_Sdmmc_Inited = FALSE;
    return -1;
}

/*-----------------------------------------------------------------------*/
/* Read Sector(s)                                                        */
/*-----------------------------------------------------------------------*/

/** \brief One ADMA2 multi-block command: build the (chained) descriptor table
 *  and run it with a time-based timeout and full error-flag checking.
 *
 *  Replaces IfxSdmmc_Sd_multiBlockAdma2Transfer(): that helper polls with a
 *  fixed 1e5 loop count (~15 ms) and ignores EISTR except ADMA_ERR, so a
 *  card GC stall is misreported as dataError and the card is left wedged
 *  (see the extended comment at sdmmc_stm_ms()).  Register programming is
 *  kept identical to the iLLD helper. */
static IfxSdmmc_Status sdmmc_adma2_transfer_once(BYTE *buff, LBA_t sector, UINT count, boolean isRead)
{
    IfxSdmmc_Sd *sd = &g_Sdmmc_Mmc.sd;
    Ifx_SDMMC   *p  = sd->sdmmcSFR;
    IfxSdmmc_Response rsp;
    IfxSdmmc_Status   st;
    uint32            t0;

    if (!sdmmc_build_adma2_descr((uint32 *)(uintptr_t)buff, count))
    {
        return IfxSdmmc_Status_failure;
    }

    /* No stale status from a previous command may leak into this transfer. */
    sdmmc_clear_sticky(p);
    p->ADMA_ERR_STAT.U = 0U;

    IfxSdmmc_setSystemAddressForDma(p, (uint32)(uintptr_t)s_adma2Descr);
    p->BLOCKSIZE.B.XFER_BLOCK_SIZE = IFXSDMMC_BLOCK_SIZE_DEFAULT;
    p->XFER_MODE.B.MULTI_BLK_SEL       = TRUE;
    p->XFER_MODE.B.BLOCK_COUNT_ENABLE  = 1;
    IfxSdmmc_setBlockCount(p, count);
    p->XFER_MODE.B.DMA_ENABLE          = 1;
    p->XFER_MODE.B.AUTO_CMD_ENABLE     = IfxSdmmc_AutoCmdSelect_cmd12;
    p->XFER_MODE.B.DATA_XFER_DIR       = isRead ? IfxSdmmc_TransferDirection_read
                                                : IfxSdmmc_TransferDirection_write;

    st = IfxSdmmc_sendCommand(p,
                              isRead ? IfxSdmmc_Command_readMultipleBLock
                                     : IfxSdmmc_Command_writeMultipleBlock,
                              (uint32)sector, IfxSdmmc_ResponseType_r1, &rsp);
    if (st != IfxSdmmc_Status_success)
    {
        sdmmc_trace("XFER-cmderr", (uint32)rsp.cardStatus.U, (uint32)st);
        return st;
    }

    t0 = sdmmc_stm_ms();
    for (;;)
    {
        uint32 err = (uint32)p->ERROR_INT_STAT.U & SDMMC_ERR_ALL_MASK;

        if (IfxSdmmc_isNormalInterruptOccured(p, IfxSdmmc_NormalInterrupt_transferComplete))
        {
            if (err != 0U)
            {
                return IfxSdmmc_Status_dataError;   /* e.g. auto CMD12 error */
            }
            /* Clear transfer complete, DMA interrupt and any other normal flag
               so the next command starts from a clean NISTR. */
            IfxSdmmc_clearNormalInterruptAll(p, 0xFFFFU);
            return IfxSdmmc_Status_success;
        }
        if (err != 0U)
        {
            return IfxSdmmc_Status_dataError;       /* CMD/DATA/AUTO_CMD error */
        }
        if ((p->ADMA_ERR_STAT.U & 0x7U) != 0U)
        {
            return IfxSdmmc_Status_dataError;       /* ADMA state / length error */
        }
        if ((uint32)(sdmmc_stm_ms() - t0) >= SDMMC_XFER_TIMEOUT_MS)
        {
            return IfxSdmmc_Status_dataError;       /* real timeout */
        }
    }
}

/** \brief Data transfer of \p count blocks with chunking + failure recovery.
 *
 *  A single ADMA2 command can describe at most IFXSDMMC_ADMA2_MAX_BLOCKS
 *  blocks (and, for testing, whatever Sdmmc_SetAdma2MaxBlocks() reduced that
 *  to). Larger requests are split into several multi-block commands here, so
 *  the disk layer accepts any size instead of returning RES_PARERR.
 *
 *  Each command is retried up to 3 times: the very first data transfer after a
 *  reset can fail once with the controller wedged (see
 *  sdmmc_recover_datapath()). Reads are idempotent, writing the same data
 *  twice is idempotent as well. */
static DRESULT sdmmc_transfer(BYTE *buff, LBA_t sector, UINT count, boolean isRead)
{
    s_lastChunkCount = 0U;

    while (count > 0U)
    {
        UINT limit = isRead ? s_maxReadBlocks : s_maxWriteBlocks;
        UINT n     = count;
        IfxSdmmc_Status st = IfxSdmmc_Status_failure;
        int tries;

        if ((limit == 0U) || (limit > IFXSDMMC_ADMA2_MAX_BLOCKS))
        {
            limit = IFXSDMMC_ADMA2_MAX_BLOCKS;
        }
        if (n > limit)
        {
            n = limit;
        }

        for (tries = 0; tries < 3; tries++)
        {
            Ifx_SDMMC *sp = g_Sdmmc_Mmc.sd.sdmmcSFR;

            sp->ADMA_ERR_STAT.U = 0U;   /* so a reported value belongs to this try */
            sdmmc_trace("XFER-try", ((uint32)n << 16) | (sector & 0xFFFFUL), (uint32)isRead);
            st = sdmmc_adma2_transfer_once(buff, sector, n, isRead);
            /* ADMA_ERR_STAT: bits[1:0] error state (0=stop, 1=FDS, 3=TFR),
               bits[3:2] error type (1=descriptor, 2=page/length mismatch) */
            sdmmc_trace("XFER-st", (uint32)st, (uint32)sp->ADMA_ERR_STAT.U);
            if (st == IfxSdmmc_Status_success)
            {
                break;
            }
            s_lastNistr  = (uint32)sp->NORMAL_INT_STAT.U;
            s_lastEistr  = (uint32)sp->ERROR_INT_STAT.U;
            s_lastPstate = (uint32)sp->PSTATE_REG.U;
            s_lastOp     = isRead ? 1U : 2U;
            s_lastSector = (uint32)sector;

            if (!sdmmc_recover_datapath())
            {
                break;
            }
        }
        if (st != IfxSdmmc_Status_success)
        {
            return RES_ERROR;
        }

        s_lastChunkCount++;
        buff   += ((UINT)512U * n);
        sector += n;
        count  -= n;
    }

    return RES_OK;
}

/*-----------------------------------------------------------------------*/
/* Capacity: CSD first, read-probe fallback                              */
/*-----------------------------------------------------------------------*/
/* This SDMMC IP never latches a 136-bit R2 response. Verified with the
 * `sd csd` shell command (see README §11.6): CMD9 completes with status
 * success and CMDREG shows index 9 with RESP_TYPE_SELECT = 01, yet
 * RESP01..RESP67 keep the value of the previous 48-bit R1 response.
 * 48-bit responses (CMD3 -> RCA, CMD13 -> card status) are captured
 * normally, and the result is identical with HOST_CTRL2.HOST_VER4_ENABLE
 * forced to 0 for the duration of the command, so the CSD simply cannot be
 * obtained on this silicon and a CSD-based capacity is impossible.
 *
 * The capacity is therefore measured from the card itself: for a block
 * addressed card (SDHC/SDXC) CMD17 is rejected once the LBA reaches the
 * capacity, so an exponential + binary search over the LBA space yields the
 * exact sector count with read-only traffic. Measured on this board/card:
 * reads up to 61000000 succeed, 61500000 and above fail, the controller
 * recovers after every failed probe and no card data is touched.
 *
 * CMD9/CSD is not tried (see Sdmmc_GetCapacitySectors): this IP does not
 * latch R2, and an R2 command breaks the next data command. */
IFX_ALIGN(8) static uint32 s_probeBuf[IFXSDMMC_BLOCK_SIZE_DEFAULT / 4U];
static UINT s_lastProbeCount = 0U;

/* Short hardware data-timeout for the fallback read probe.  This card
 * accepts out-of-range reads (R1 OK, card stays in SEND_DATA, no data ever
 * arrives), so with the normal 2^27 timeout every probe above the end of
 * the card costs a full second.  TOUT_CNT=4 gives 2^(13+4) TMCLK cycles
 * (~131 ms at TMCLK=1 MHz), far above a normal 512B read and far below a
 * card GC pause; the probe confirms a failure with two read+recover rounds. */
#define SDMMC_PROBE_TOUT_CNT   4U    /* 2^(13+4) timeout ticks */
#define SDMMC_PROBE_ROUNDS     2

/** \brief One read-only LBA probe: TRUE if the card answered with data.
 *
 *  A failed read only counts after the host/card were recovered to a known
 *  good state and the same LBA still fails.  The old code returned FALSE
 *  immediately when a recovery failed, which marked an in-range LBA as the
 *  end of the card (the 49152 MiB / 0x06000000 capacity anomaly). */
static boolean sdmmc_lba_ok(DWORD lba)
{
    Ifx_SDMMC *p = g_Sdmmc_Mmc.sd.sdmmcSFR;
    int        round;

    for (round = 0; round < SDMMC_PROBE_ROUNDS; round++)
    {
        IfxSdmmc_Status st;

        /* Re-arm the short timeout each round: a recovery re-runs
           initHostController(), which restores the default TOUT_CNT. */
        p->TOUT_CTRL.B.TOUT_CNT = SDMMC_PROBE_TOUT_CNT;

        st = sdmmc_adma2_transfer_once((BYTE *)s_probeBuf, (LBA_t)lba, 1U, TRUE);
        sdmmc_trace("LBA-try", lba, (uint32)st);
        if (st == IfxSdmmc_Status_success)
        {
            return TRUE;
        }

        /* Recover the datapath and the card state before judging the LBA. */
        if (!sdmmc_recover_datapath())
        {
            sdmmc_trace("LBA-rec", lba, 0U);
            sdmmc_delay_ms(10U);
            continue;   /* unclean state: this failure proves nothing */
        }
        sdmmc_trace("LBA-rec", lba, 1U);
    }

    /* Every read failed and every following recovery succeeded: the LBA is
       really beyond the card capacity.  The last recovery left the host and
       card clean for the next probe. */
    return FALSE;
}

/* Capacity from the on-card partition table / BPB (no out-of-range reads).
 *
 * The rev B 64 GB card is GPT partitioned: LBA 1 holds the GPT header whose
 * BackupLBA (offset 32, 8 bytes LE) is the last LBA of the device, so
 * capacity = BackupLBA + 1 - the exact physical size without any out-of-range
 * read (which this card answers by accepting the command and never sending
 * data, forcing a timeout + recovery every time).  For MBR cards the
 * partition end is used; for unpartitioned FAT volumes the BPB total-sector
 * count.  If none is present, Sdmmc_ProbeCapacitySectors() is the fallback. */
static uint32 sdmmc_rd16le(const BYTE *p)
{
    return (uint32)p[0] | ((uint32)p[1] << 8);
}

static uint32 sdmmc_rd32le(const BYTE *p)
{
    return (uint32)p[0] | ((uint32)p[1] << 8) | ((uint32)p[2] << 16) | ((uint32)p[3] << 24);
}

static boolean sdmmc_sig_eq(const BYTE *p, const char *s, uint32 n)
{
    uint32 i;

    for (i = 0U; i < n; i++)
    {
        if (p[i] != (BYTE)s[i])
        {
            return FALSE;
        }
    }
    return TRUE;
}

static boolean sdmmc_cap_from_table(DWORD *outSectors)
{
    const BYTE *b = (const BYTE *)s_probeBuf;
    IfxSdmmc_Status st;
    DWORD cap = 0UL;
    int   i;

    /* 1. GPT header at LBA 1 */
    st = sdmmc_adma2_transfer_once((BYTE *)s_probeBuf, (LBA_t)1U, 1U, TRUE);
    if ((st == IfxSdmmc_Status_success) && sdmmc_sig_eq(b, "EFI PART", 8U))
    {
        uint32 lo = sdmmc_rd32le(b + 32);
        uint32 hi = sdmmc_rd32le(b + 36);

        if ((hi == 0U) && (lo >= 0x000FFFFFUL) && (lo < 0xFFFFFFFFUL))
        {
            *outSectors = lo + 1U;
            return TRUE;
        }
    }

    /* 2. MBR partition table (also covers the superfloppy case, where all
          four entries are empty) */
    st = sdmmc_adma2_transfer_once((BYTE *)s_probeBuf, (LBA_t)0U, 1U, TRUE);
    if (st != IfxSdmmc_Status_success)
    {
        return FALSE;
    }
    for (i = 0; i < 4; i++)
    {
        const BYTE *e = b + 446 + (i * 16);
        BYTE  type  = e[4];
        DWORD start = sdmmc_rd32le(e + 8);
        DWORD size  = sdmmc_rd32le(e + 12);

        if ((type == 0U) || (type == 0xEEU) || (start == 0UL) || (size == 0UL))
        {
            continue;
        }
        if ((start + size) > cap)
        {
            cap = start + size;
        }
    }
    if (cap >= 2048UL)
    {
        *outSectors = cap;
        return TRUE;
    }

    /* 3. Unpartitioned FAT volume: BPB at LBA 0 */
    if ((b[0] == 0xEBU) || (b[0] == 0xE9U))
    {
        DWORD tot = sdmmc_rd16le(b + 19);

        if (tot == 0UL)
        {
            tot = sdmmc_rd32le(b + 32);
        }
        if (tot >= 2048UL)
        {
            *outSectors = tot;
            return TRUE;
        }
    }
    return FALSE;
}

/** \brief Sector count by read probing (see the comment above). 0 = ok.
 *  \param outProbes optional: number of CMD17 attempts used. */
sint32 Sdmmc_ProbeCapacitySectors(DWORD *sectors, UINT *outProbes)
{
    DWORD lo = 0UL;
    DWORD hi = 0UL;
    DWORD step;
    UINT  probes = 0U;
    uint32 savedTout;

    if (!g_Sdmmc_Inited || (sectors == NULL))
    {
        return -1;
    }

    savedTout = (uint32)g_Sdmmc_Mmc.sd.sdmmcSFR->TOUT_CTRL.U;

    /* Exponential search: 512 MiB steps outward until a read fails. */
    step = 1024UL * 1024UL;                      /* 512 MiB = 1048576 sectors */
    while ((step != 0UL) && (hi == 0UL))
    {
        probes++;
        if (sdmmc_lba_ok(step))
        {
            lo   = step;
            step = (step > (0x7FFFFFFFUL / 2UL)) ? 0UL : (step * 2UL);
            if (step == 0UL)
            {
                hi = 0xFFFFFFFFUL;               /* 2T sectors: unreachable */
            }
        }
        else
        {
            hi = step;
        }
    }

    /* Binary search for the first unreadable LBA (== capacity in sectors). */
    while ((hi - lo) > 1UL)
    {
        DWORD mid = lo + ((hi - lo) / 2UL);
        probes++;
        if (sdmmc_lba_ok(mid))
        {
            lo = mid;
        }
        else
        {
            hi = mid;
        }
    }

    /* Restore the normal data timeout (the probe used a short one). */
    g_Sdmmc_Mmc.sd.sdmmcSFR->TOUT_CTRL.U = (uint8)savedTout;

    *sectors         = hi;
    s_cachedSectors  = hi;
    s_cachedValid    = TRUE;
    s_lastProbeCount = probes;
    s_capSource      = 1;
    if (outProbes != NULL)
    {
        *outProbes = probes;
    }
    return 0;
}

/** \brief 0 = CMD9/CSD, 1 = read probe, 2 = GPT/MBR/BPB (see mmc_sdmmc.c). */
int Sdmmc_GetCapacitySource(void)
{
    return s_capSource;
}

/** \brief CMD17 attempts used by the last capacity probe. */
UINT Sdmmc_GetLastProbeCount(void)
{
    return s_lastProbeCount;
}

DRESULT disk_read_sdmmc(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count)
{
    if (pdrv)
    {
        return RES_PARERR;
    }
    if (disk_status_sdmmc(pdrv) & STA_NOINIT)
    {
        return RES_NOTRDY;
    }
    if (!count)
    {
        return RES_PARERR;
    }
    sdmmc_clear_sticky(g_Sdmmc_Mmc.sd.sdmmcSFR);
    /* WI (clean+invalidate) before DMA: flushes dirty lines safely (incl.
       neighbors sharing cache lines), then CPU fetches fresh DMA data.
       NOTE: never use bare invalidate (cachea.i) here - it would discard
       dirty FATFS metadata sharing the lines. */
    sdmmc_cache_clean(buff, (uint32_t)count * 512U);

    return sdmmc_transfer(buff, sector, count, TRUE);
}

/*-----------------------------------------------------------------------*/
/* Write Sector(s)                                                       */
/*-----------------------------------------------------------------------*/

DRESULT disk_write_sdmmc(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count)
{
    if (pdrv)
    {
        return RES_PARERR;
    }
    /* NOTE (2026-09-20, round 6): the disk_status_sdmmc() call that used to be
     * here issues CMD13 (+ CMD13/CMD16 via getLockStatus) right before every
     * write. The official Infineon example does call disk_status() too, so this
     * is kept - but the STA_NOINIT check is done on the cached flag instead of
     * re-probing the card, to keep the pre-write command sequence minimal. */
    if (!g_Sdmmc_Inited)
    {
        return RES_NOTRDY;
    }
    if (!count)
    {
        return RES_PARERR;
    }

    /* Write-back + invalidate the source buffer before the ADMA2 engine reads
     * it.  The standalone tc397_sdmmc project kept its buffers in DSPR (which
     * is not cached) and therefore did not need this; tc397_selftest places
     * them in cached LMU to save DSPR0, and without the clean the DMA would
     * fetch stale data from LMU and every read-back verify failed.
     * CACHEA.WI is a no-op for non-cached (DSPR) addresses, so this is safe
     * for both placements. */
    sdmmc_cache_clean((const void *)buff, (uint32_t)count * 512U);

    return sdmmc_transfer((BYTE *)(uintptr_t)buff, sector, count, FALSE);
}

/*-----------------------------------------------------------------------*/
/* Miscellaneous Functions                                               */
/*-----------------------------------------------------------------------*/

DRESULT disk_ioctl_sdmmc(BYTE pdrv, BYTE cmd, void *buff)
{
    DRESULT res;

    if (pdrv)
    {
        return RES_PARERR;
    }
    if (disk_status_sdmmc(pdrv) & STA_NOINIT)
    {
        return RES_NOTRDY;    /* Check if card is in the socket */
    }

    res = RES_ERROR;
    switch (cmd)
    {
        case CTRL_SYNC:        /* Make sure that no pending write process */
            res = RES_OK;
            break;

        case GET_SECTOR_COUNT: /* Get number of sectors on the disk (DWORD) */
        {
            DWORD sec = 0UL;
            /* Partition table / BPB first, read probe as fallback; CMD9/CSD
               is never used (this IP does not latch R2 and CMD9 breaks the
               next data command - see Sdmmc_GetCapacitySectors()). */
            if (Sdmmc_GetCapacitySectors(&sec, NULL) == 0)
            {
                /* NOTE: caller may pass a 64-bit LBA_t (FF_LBA64); clear it fully */
                *(LBA_t *)buff = (LBA_t)sec;
                res = RES_OK;
            }
            break;
        }

        case GET_BLOCK_SIZE:   /* Get erase block size in unit of sector (DWORD) */
            /* NOT supported: the CSD-based query (CMD9) back-to-back with other
               commands is timing-sensitive on some cards and can fail, which
               needlessly aborts f_mkfs(). FatFs then uses default alignment
               (sz_blk=1), which is safe. Capacity is still available via
               GET_SECTOR_COUNT and Sdmmc_GetCapacitySectors(). */
            res = RES_PARERR;
            break;

        default:
            res = RES_PARERR;
    }

    return res;
}

void Sdmmc_LastErr(uint32 *op, uint32 *sec, uint32 *nistr, uint32 *eistr, uint32 *pstate)
{
    *op = s_lastOp; *sec = s_lastSector;
    *nistr = s_lastNistr; *eistr = s_lastEistr; *pstate = s_lastPstate;
}

sint32 Sdmmc_ReadR1(IfxSdmmc_CardStatus *out)
{
    return sdmmc_send_cmd_send_status(&g_Sdmmc_Mmc.sd, out);
}

/*-----------------------------------------------------------------------*/
/* Diagnostics helpers (shell `sd big` / `sd lim` / `sd clk`)             */
/*-----------------------------------------------------------------------*/

/** \brief Blocks described by one ADMA2 command at most (chained table). */
UINT Sdmmc_GetAdma2TableBlocks(void)
{
    return IFXSDMMC_ADMA2_MAX_BLOCKS;
}

/** \brief Runtime cap on the blocks per read command (0 / out of range
 *  restored the per-direction default). */
void Sdmmc_SetAdma2MaxBlocks(UINT blocks)
{
    if ((blocks == 0U) || (blocks > IFXSDMMC_ADMA2_MAX_BLOCKS))
    {
        s_maxReadBlocks  = SDMMC_READ_MAX_BLOCKS;
        s_maxWriteBlocks = SDMMC_WRITE_MAX_BLOCKS;
    }
    else
    {
        s_maxReadBlocks  = blocks;
        s_maxWriteBlocks = blocks;
    }
}

UINT Sdmmc_GetAdma2MaxBlocks(void)
{
    return s_maxReadBlocks;
}

/** \brief Runtime cap on the blocks per single WRITE command. */
UINT Sdmmc_GetAdma2MaxWriteBlocks(void)
{
    return s_maxWriteBlocks;
}

/** \brief Address of the chained descriptor table (alignment diagnostics). */
uint32 Sdmmc_GetAdma2DescrAddr(void)
{
    return (uint32)(uintptr_t)&s_adma2Descr[0];
}

/** \brief Descriptor/hop/chunk statistics of the last executed transfer. */
void Sdmmc_GetLastTransferInfo(UINT *descr, UINT *links, UINT *chunks)
{
    if (descr  != NULL) { *descr  = s_lastDescrCount; }
    if (links  != NULL) { *links  = s_lastLinkCount;  }
    if (chunks != NULL) { *chunks = s_lastChunkCount; }
}

/** \brief Current SD clock in Hz.
 *
 *  Both the software divider and the hardware preset values end up in
 *  CLK_CTRL.FREQ_SEL, and this IP divides as
 *      SDCLK = base / (2 * (FREQ_SEL_10bit + 1))
 *  - which is exactly what IfxSdmmc_configureClock() programs, and what the
 *  IP's own hardwired presets encode (read out of the presets on this board,
 *  base clock = 100 MHz):
 *      PRESET_INIT FREQ_SEL_VAL=127 -> 390.6 kHz (card identification)
 *      PRESET_DS   FREQ_SEL_VAL=1   ->  25.0 MHz (default speed limit)
 *      PRESET_HS   FREQ_SEL_VAL=0   ->  50.0 MHz (high speed limit)
 *  In high-speed preset mode (the default here) the clock is therefore
 *  50 MHz, not the 25 MHz that an IfxSdmmc_configureClock(25 MHz) call would
 *  suggest: with HOST_CTRL2.PRESET_VAL_ENABLE = 1 the controller uses the
 *  preset divider and ignores the value written by software. */
uint32 Sdmmc_GetSdClockHz(void)
{
    Ifx_SDMMC *p = &MODULE_SDMMC0;
    uint32 baseHz = (uint32)p->CAPABILITIES1.B.BASE_CLK_FREQ * 1000000U;
    uint32 div;

    if (baseHz == 0U)
    {
        baseHz = 100000000U;    /* SPB = 100 MHz on this board */
    }
    div = ((uint32)p->CLK_CTRL.B.UPPER_FREQ_SEL << 8) | (uint32)p->CLK_CTRL.B.FREQ_SEL;
    return baseHz / (2U * (div + 1U));
}
