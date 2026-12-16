/**
  ******************************************************************************
  * @file    shell_port.c
  * @brief   Letter-shell port for STM32H723 + YT8010A 100BASE-T1 diagnostics
  ******************************************************************************
  * Line discipline / UART plumbing is the same as the TJA1103 reference project;
  * the commands are YT8010A specific (Clause22 + extended register space).
  ******************************************************************************
  */

#include "shell_port.h"

#include "ethernetif.h"
#include "shell.h"
#include "yt8010a.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lwip/pbuf.h"

extern struct netif gnetif;

static UART_HandleTypeDef *gShellUart;
static Shell gShell;
static char gShellBuffer[512];

#define SHELL_RX_RING_SIZE 256U
static volatile uint16_t gShellRxHead;
static volatile uint16_t gShellRxTail;
static uint8_t gShellRxByte;
static uint8_t gShellRxRing[SHELL_RX_RING_SIZE] __attribute__((section(".lwip_sec")));

uint32_t phy_irq_get_count(void);
void phy_irq_get_status(uint32_t *status0, uint32_t *status1);
void phy_irq_clear(void);

static void shell_rx_push(uint8_t ch)
{
    uint16_t next = (uint16_t)((gShellRxHead + 1U) % SHELL_RX_RING_SIZE);

    if (next != gShellRxTail)
    {
        gShellRxRing[gShellRxHead] = ch;
        gShellRxHead = next;
    }
}

static int shell_rx_pop(uint8_t *ch)
{
    if ((ch == NULL) || (gShellRxHead == gShellRxTail))
    {
        return 0;
    }

    *ch = gShellRxRing[gShellRxTail];
    gShellRxTail = (uint16_t)((gShellRxTail + 1U) % SHELL_RX_RING_SIZE);
    return 1;
}

static short userShellWrite(char *data, unsigned short len)
{
    if ((gShellUart == NULL) || (data == NULL) || (len == 0U))
    {
        return 0;
    }

    if (HAL_UART_Transmit(gShellUart, (uint8_t *)data, len, HAL_MAX_DELAY) != HAL_OK)
    {
        return 0;
    }

    return (short)len;
}

static short userShellRead(char *data, unsigned short len)
{
    unsigned short index;

    if ((data == NULL) || (len == 0U))
    {
        return 0;
    }

    for (index = 0; index < len; ++index)
    {
        uint8_t ch;

        if (!shell_rx_pop(&ch))
        {
            return (short)index;
        }

        data[index] = (char)ch;
    }

    return (short)len;
}

int __io_putchar(int ch)
{
    uint8_t byte = (uint8_t)ch;

    if (gShellUart != NULL)
    {
        (void)HAL_UART_Transmit(gShellUart, &byte, 1U, HAL_MAX_DELAY);
    }

    return ch;
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if ((huart != NULL) && (huart->Instance == LPUART1))
    {
        shell_rx_push(gShellRxByte);
        (void)HAL_UART_Receive_IT(huart, &gShellRxByte, 1U);
    }
}

/* ------------------------------------------------------------------ helpers */
static int phy_ready(void)
{
    if ((yt8010a_object()->IsInitialized == 0U))
    {
        printf("PHY not ready (MDIO init failed)\r\n");
        return 0;
    }
    return 1;
}

static int parse_u32(const char *text, uint32_t *value)
{
    char *end = NULL;
    unsigned long tmp;

    if ((text == NULL) || (value == NULL))
    {
        return -1;
    }

    tmp = strtoul(text, &end, 0);
    if ((end == text) || (*end != '\0'))
    {
        return -1;
    }

    *value = (uint32_t)tmp;
    return 0;
}

static int32_t phy_ext(uint16_t reg, uint16_t *value)
{
    return yt8010a_ext_read(reg, value);
}

/* -------------------------------------------------------------- MCU commands */
static int cmd_mcu(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    printf("=== MCU Info ===\r\n");
    printf("Build:  %s %s\r\n", __DATE__, __TIME__);
    printf("SYSCLK: %lu MHz\r\n", (unsigned long)(HAL_RCC_GetSysClockFreq() / 1000000U));
    printf("HCLK:   %lu MHz\r\n", (unsigned long)(HAL_RCC_GetHCLKFreq() / 1000000U));
    printf("RST:    0x%08lX\r\n", (unsigned long)RCC->RSR);
    printf("UID:    %08lX-%08lX-%08lX\r\n",
           (unsigned long)HAL_GetUIDw0(),
           (unsigned long)HAL_GetUIDw1(),
           (unsigned long)HAL_GetUIDw2());
    printf("Flash:  %lu KB\r\n", (unsigned long)(FLASH_SIZE / 1024U));
    printf("================\r\n");
    return 0;
}

static int cmd_uptime(int argc, char *argv[])
{
    uint32_t ms;
    uint32_t days;
    uint32_t hours;
    uint32_t minutes;
    uint32_t seconds;

    (void)argc;
    (void)argv;

    ms = HAL_GetTick();
    days = ms / 86400000U;
    ms %= 86400000U;
    hours = ms / 3600000U;
    ms %= 3600000U;
    minutes = ms / 60000U;
    ms %= 60000U;
    seconds = ms / 1000U;
    ms %= 1000U;

    printf("Uptime: %lu ms (%lu days %lu:%02lu:%02lu.%03lu)\r\n",
           (unsigned long)HAL_GetTick(), (unsigned long)days, (unsigned long)hours,
           (unsigned long)minutes, (unsigned long)seconds, (unsigned long)ms);
    return 0;
}

static int cmd_reset(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    printf("MCU software reset in 500 ms...\r\n");
    HAL_Delay(500);
    NVIC_SystemReset();
    return 0;
}

/* --------------------------------------------------------------- PHY basics */
static const char *role_name(uint32_t master)
{
    return (master != 0U) ? "master" : "slave";
}

static int cmd_phyinfo(int argc, char *argv[])
{
    yt8010a_t *phy = yt8010a_object();
    yt8010a_diag_t diag;
    yt8010a_link_t link;
    uint32_t sqi = 0U;
    uint32_t snr_x10 = 0U;
    uint32_t mse = 0U;

    (void)argc;
    (void)argv;

    if (!phy_ready())
    {
        return -1;
    }

    if ((yt8010a_read_diag(&diag) != 0) || (yt8010a_get_link(&link) != 0))
    {
        printf("read registers failed\r\n");
        return -1;
    }

    (void)yt8010a_sqi(8U, &sqi, &snr_x10, &mse);

    printf("PHYAD=%lu PHYID=0x%04lX/0x%04lX\r\n",
           (unsigned long)phy->DevAddr, (unsigned long)phy->PhyId1, (unsigned long)phy->PhyId2);
    printf("MII mode=%s role=%s link=%s\r\n",
           yt8010a_mii_mode_name(diag.combo),
           role_name(link.master),
           (link.link_up != 0U) ? "UP" : "DOWN");
    printf("BMCR=0x%04lX BMSR=0x%04lX extctrl1=0x%04lX status2=0x%04lX\r\n",
           (unsigned long)diag.bmcr, (unsigned long)diag.bmsr,
           (unsigned long)diag.ext_ctrl1, (unsigned long)diag.status2);
    printf("loc_rcvr=%lu rem_rcvr=%lu scr_locked=%lu polarity=%s\r\n",
           (unsigned long)link.loc_rcvr_status, (unsigned long)link.rem_rcvr_status,
           (unsigned long)link.scrambler_locked,
           (link.polarity_inverted != 0U) ? "inverted" : "normal");
    printf("SQI=%lu SNR=%lu.%lu dB MSE=0x%04lX sym_err=%lu linkfail=%lu\r\n",
           (unsigned long)sqi, (unsigned long)(snr_x10 / 10U), (unsigned long)(snr_x10 % 10U),
           (unsigned long)mse, (unsigned long)diag.sym_err_cnt, (unsigned long)diag.linkfail_cnt);
    return 0;
}

static int cmd_link(int argc, char *argv[])
{
    yt8010a_link_t link;

    (void)argc;
    (void)argv;

    if (!phy_ready() || (yt8010a_get_link(&link) != 0))
    {
        return -1;
    }

    printf("link=%s role=%s\r\n", (link.link_up != 0U) ? "UP" : "DOWN", role_name(link.master));
    printf("loc_rcvr_status=%lu rem_rcvr_status=%lu scrambled_locked=%lu\r\n",
           (unsigned long)link.loc_rcvr_status, (unsigned long)link.rem_rcvr_status,
           (unsigned long)link.scrambler_locked);
    printf("polarity=%s interleave=%s\r\n",
           (link.polarity_inverted != 0U) ? "inverted" : "normal",
           (link.interleave_detected != 0U) ? "TBn,TAn" : "TAn,TBn");
    return 0;
}

static int cmd_role(int argc, char *argv[])
{
    yt8010a_link_t link;

    if (!phy_ready())
    {
        return -1;
    }

    if (argc >= 2)
    {
        if (strcmp(argv[1], "master") == 0)
        {
            if (yt8010a_set_master(1U) != 0) { printf("write failed\r\n"); return -1; }
        }
        else if (strcmp(argv[1], "slave") == 0)
        {
            if (yt8010a_set_master(0U) != 0) { printf("write failed\r\n"); return -1; }
        }
        else
        {
            printf("usage: role [master|slave]\r\n");
            return 0;
        }
        /* Role change restarts the link training. */
        HAL_Delay(20);
    }

    if (yt8010a_get_link(&link) == 0)
    {
        printf("role=%s link=%s loc_rcvr=%lu rem_rcvr=%lu\r\n",
               role_name(link.master), (link.link_up != 0U) ? "UP" : "DOWN",
               (unsigned long)link.loc_rcvr_status, (unsigned long)link.rem_rcvr_status);
    }
    return 0;
}

static int cmd_rmii(int argc, char *argv[])
{
    uint16_t combo = 0U;

    if (!phy_ready() || (phy_ext(YT_EXT_PHY_CTRL, &combo) != 0))
    {
        return -1;
    }

    if (argc >= 2)
    {
        uint32_t mode;

        if (strcmp(argv[1], "rmii2") == 0)      { mode = YT_COMBO_MII_MODE_RMII2; }
        else if (strcmp(argv[1], "rmii1") == 0) { mode = YT_COMBO_MII_MODE_RMII1; }
        else if (strcmp(argv[1], "mii") == 0)   { mode = YT_COMBO_MII_MODE_MII; }
        else
        {
            printf("usage: rmii [rmii1|rmii2|mii]\r\n");
            return 0;
        }

        if (yt8010a_set_mii_mode(mode) != 0)
        {
            printf("set mode failed\r\n");
            return -1;
        }
        printf("MII mode set to %s (soft reset done)\r\n", yt8010a_mii_mode_name(mode));
        (void)phy_ext(YT_EXT_PHY_CTRL, &combo);
    }

    printf("ext 0x4000=0x%04lX mode=%s ext_loopback=%lu remote_loopback=%lu jumbo=%lu\r\n",
           (unsigned long)combo, yt8010a_mii_mode_name(combo),
           (unsigned long)((combo & YT_COMBO_EXT_LOOPBACK) ? 1U : 0U),
           (unsigned long)((combo & YT_COMBO_REMOTE_LOOPBACK) ? 1U : 0U),
           (unsigned long)((combo & YT_COMBO_JUMBO_EN) ? 1U : 0U));
    return 0;
}

static int cmd_delay(int argc, char *argv[])
{
    uint16_t delay_reg = 0U;

    if (!phy_ready() || (phy_ext(YT_EXT_CLK_DELAY, &delay_reg) != 0))
    {
        return -1;
    }

    if (argc >= 3)
    {
        uint32_t rxc;
        uint32_t txc;

        if ((parse_u32(argv[1], &rxc) != 0) || (parse_u32(argv[2], &txc) != 0) ||
            (rxc > 0xFU) || (txc > 0xFU))
        {
            printf("usage: delay <mii_rxc_delay 0-15> <mii_txc_delay 0-15>\r\n");
            return 0;
        }

        delay_reg = (uint16_t)((delay_reg & 0x00FFU) |
                               ((uint16_t)rxc << YT_CLKDLY_MII_RXC_SHIFT) |
                               ((uint16_t)txc << YT_CLKDLY_MII_TXC_SHIFT));
        if (yt8010a_ext_write(YT_EXT_CLK_DELAY, delay_reg) != 0)
        {
            printf("write failed\r\n");
            return -1;
        }
    }

    printf("ext 0x4002=0x%04lX mii_rxc_delay_sel=%lu mii_txc_delay_sel=%lu\r\n",
           (unsigned long)delay_reg,
           (unsigned long)((delay_reg >> YT_CLKDLY_MII_RXC_SHIFT) & 0xFU),
           (unsigned long)((delay_reg >> YT_CLKDLY_MII_TXC_SHIFT) & 0xFU));
    return 0;
}

/* --------------------------------------------------------- register access */
static int cmd_miir(int argc, char *argv[])
{
    uint32_t reg;
    uint16_t value = 0U;

    if ((argc != 2) || (parse_u32(argv[1], &reg) != 0) || (reg > 0x1FU))
    {
        printf("usage: miir <reg 0x00-0x1F>\r\n");
        return 0;
    }

    if (yt8010a_mii_read((uint16_t)reg, &value) != 0)
    {
        printf("read failed\r\n");
        return -1;
    }

    printf("MII[0x%02lX] = 0x%04lX\r\n", (unsigned long)reg, (unsigned long)value);
    return 0;
}

static int cmd_miiw(int argc, char *argv[])
{
    uint32_t reg;
    uint32_t value;

    if ((argc != 3) || (parse_u32(argv[1], &reg) != 0) || (parse_u32(argv[2], &value) != 0) ||
        (reg > 0x1FU) || (value > 0xFFFFU))
    {
        printf("usage: miiw <reg> <value16>\r\n");
        return 0;
    }

    if (yt8010a_mii_write((uint16_t)reg, (uint16_t)value) != 0)
    {
        printf("write failed\r\n");
        return -1;
    }

    printf("MII[0x%02lX] <= 0x%04lX\r\n", (unsigned long)reg, (unsigned long)value);
    return 0;
}

static int cmd_extr(int argc, char *argv[])
{
    uint32_t reg;
    uint16_t value = 0U;

    if ((argc != 2) || (parse_u32(argv[1], &reg) != 0) || (reg > 0xFFFFU))
    {
        printf("usage: extr <ext_reg>\r\n");
        return 0;
    }

    if (phy_ext((uint16_t)reg, &value) != 0)
    {
        printf("read failed\r\n");
        return -1;
    }

    printf("EXT[0x%04lX] = 0x%04lX\r\n", (unsigned long)reg, (unsigned long)value);
    return 0;
}

static int cmd_extw(int argc, char *argv[])
{
    uint32_t reg;
    uint32_t value;

    if ((argc != 3) || (parse_u32(argv[1], &reg) != 0) || (parse_u32(argv[2], &value) != 0) ||
        (reg > 0xFFFFU) || (value > 0xFFFFU))
    {
        printf("usage: extw <ext_reg> <value16>\r\n");
        return 0;
    }

    if (yt8010a_ext_write((uint16_t)reg, (uint16_t)value) != 0)
    {
        printf("write failed\r\n");
        return -1;
    }

    printf("EXT[0x%04lX] <= 0x%04lX\r\n", (unsigned long)reg, (unsigned long)value);
    return 0;
}

static int cmd_mmdr(int argc, char *argv[])
{
    uint32_t devad;
    uint32_t reg;
    uint16_t value = 0U;

    if ((argc != 3) || (parse_u32(argv[1], &devad) != 0) || (parse_u32(argv[2], &reg) != 0) ||
        (devad > 31U) || (reg > 0xFFFFU))
    {
        printf("usage: mmdr <devad> <reg>\r\n");
        return 0;
    }

    if (yt8010a_mmd_read((uint8_t)devad, (uint16_t)reg, &value) != 0)
    {
        printf("read failed\r\n");
        return -1;
    }

    printf("MMD%lu[0x%04lX] = 0x%04lX\r\n",
           (unsigned long)devad, (unsigned long)reg, (unsigned long)value);
    return 0;
}

static int cmd_mmdw(int argc, char *argv[])
{
    uint32_t devad;
    uint32_t reg;
    uint32_t value;

    if ((argc != 4) || (parse_u32(argv[1], &devad) != 0) || (parse_u32(argv[2], &reg) != 0) ||
        (parse_u32(argv[3], &value) != 0) || (devad > 31U) || (reg > 0xFFFFU) ||
        (value > 0xFFFFU))
    {
        printf("usage: mmdw <devad> <reg> <value16>\r\n");
        return 0;
    }

    if (yt8010a_mmd_write((uint8_t)devad, (uint16_t)reg, (uint16_t)value) != 0)
    {
        printf("write failed\r\n");
        return -1;
    }

    printf("MMD%lu[0x%04lX] <= 0x%04lX\r\n",
           (unsigned long)devad, (unsigned long)reg, (unsigned long)value);
    return 0;
}

static int cmd_regdump(int argc, char *argv[])
{
    uint32_t i;

    (void)argc;
    (void)argv;

    if (!phy_ready())
    {
        return -1;
    }

    for (i = 0U; i < 32U; i += 4U)
    {
        uint16_t v0 = 0U;
        uint16_t v1 = 0U;
        uint16_t v2 = 0U;
        uint16_t v3 = 0U;

        (void)yt8010a_mii_read((uint16_t)i, &v0);
        (void)yt8010a_mii_read((uint16_t)(i + 1U), &v1);
        (void)yt8010a_mii_read((uint16_t)(i + 2U), &v2);
        (void)yt8010a_mii_read((uint16_t)(i + 3U), &v3);
        printf("MII %02lX-%02lX: %04lX %04lX %04lX %04lX\r\n",
               (unsigned long)i, (unsigned long)(i + 3U),
               (unsigned long)v0, (unsigned long)v1, (unsigned long)v2, (unsigned long)v3);
    }
    return 0;
}

/* -------------------------------------------------------------- diagnostics */
static int cmd_sqi(int argc, char *argv[])
{
    uint32_t samples = 32U;

    if (argc >= 2)
    {
        (void)parse_u32(argv[1], &samples);
    }

    if (!phy_ready())
    {
        return -1;
    }

    {
        uint32_t sqi = 0U;
        uint32_t snr_x10 = 0U;
        uint32_t mse = 0U;

        if (yt8010a_sqi(samples, &sqi, &snr_x10, &mse) != 0)
        {
            printf("read failed\r\n");
            return -1;
        }

        printf("SQI=%lu SNR=%lu.%lu dB MSE_avg=0x%04lX (%lu samples)\r\n",
               (unsigned long)sqi, (unsigned long)(snr_x10 / 10U), (unsigned long)(snr_x10 % 10U),
               (unsigned long)mse, (unsigned long)samples);
    }
    return 0;
}

static int cmd_stat(int argc, char *argv[])
{
    yt8010a_diag_t diag;
    uint16_t status2 = 0U;

    (void)argc;
    (void)argv;

    if (!phy_ready() || (yt8010a_read_diag(&diag) != 0))
    {
        return -1;
    }

    status2 = (uint16_t)diag.status2;
    printf("status2=0x%04lX loc_rcvr=%lu rem_rcvr=%lu scr_locked=%lu polarity=%s interleave=%s\r\n",
           (unsigned long)status2,
           (unsigned long)((status2 & YT_A100_LOC_RCVR_STATUS) ? 1U : 0U),
           (unsigned long)((status2 & YT_A100_REM_RCVR_STATUS) ? 1U : 0U),
           (unsigned long)((status2 & YT_A100_SCR_LOCKED) ? 1U : 0U),
           ((status2 & YT_A100_POLARITY_INV) ? "inverted" : "normal"),
           ((status2 & YT_A100_INTERLEAVE_DETECT) ? "TBn,TAn" : "TAn,TBn"));
    printf("errors: sym=%lu ssd=%lu esd=%lu rx=%lu tx=%lu scr_lock=%lu\r\n",
           (unsigned long)((status2 & YT_A100_SYM_ERR) ? 1U : 0U),
           (unsigned long)((status2 & YT_A100_SSD_ERR) ? 1U : 0U),
           (unsigned long)((status2 & YT_A100_ESD_ERR) ? 1U : 0U),
           (unsigned long)((status2 & YT_A100_RECEIVE_ERR) ? 1U : 0U),
           (unsigned long)((status2 & YT_A100_TRANSMIT_ERR) ? 1U : 0U),
           (unsigned long)((status2 & YT_A100_SCR_LOCKED_ERR) ? 1U : 0U));
    printf("counters: sym_err=0x%04lX linkfail=%lu loc_rcvr_cnt=%lu rem_rcvr_cnt=%lu mse=0x%04lX\r\n",
           (unsigned long)diag.sym_err_cnt, (unsigned long)diag.linkfail_cnt,
           (unsigned long)diag.loc_rcvr_cnt, (unsigned long)diag.rem_rcvr_cnt,
           (unsigned long)diag.mse_raw);
    return 0;
}

static int cmd_cable(int argc, char *argv[])
{
    uint32_t result = 0U;
    uint32_t location = 0U;
    uint16_t ctrl = 0U;
    int32_t status;

    (void)argc;
    (void)argv;

    if (!phy_ready())
    {
        return -1;
    }

    status = yt8010a_cable_diag(&result, &location, &ctrl);
    if (status != 0)
    {
        printf("CSD failed status=%ld ctrl=0x%04lX\r\n", (long)status, (unsigned long)ctrl);
        return -1;
    }

    printf("CSD ctrl=0x%04lX result=%s(0x%lX) location=%lu cm\r\n",
           (unsigned long)ctrl, yt8010a_csd_result_name(result),
           (unsigned long)result, (unsigned long)location);
    return 0;
}

/* ------------------------------------------------------------ loopback / LED */
static int cmd_loopback(int argc, char *argv[])
{
    if (!phy_ready())
    {
        return -1;
    }

    if (argc < 2)
    {
        printf("usage: loopback off|internal|external|remote\r\n");
        return 0;
    }

    if (strcmp(argv[1], "off") == 0)
    {
        (void)yt8010a_loopback_off();
    }
    else if (strcmp(argv[1], "internal") == 0)
    {
        (void)yt8010a_loopback_off();
        (void)yt8010a_loopback_internal(1U);
    }
    else if (strcmp(argv[1], "external") == 0)
    {
        (void)yt8010a_loopback_off();
        (void)yt8010a_loopback_external(1U);
    }
    else if (strcmp(argv[1], "remote") == 0)
    {
        (void)yt8010a_loopback_off();
        (void)yt8010a_loopback_remote(1U);
    }
    else
    {
        printf("usage: loopback off|internal|external|remote\r\n");
        return 0;
    }

    {
        uint16_t bmcr = 0U;
        uint16_t combo = 0U;
        (void)yt8010a_mii_read(YT_MII_BMCR, &bmcr);
        (void)phy_ext(YT_EXT_PHY_CTRL, &combo);
        printf("BMCR=0x%04lX combo(0x4000)=0x%04lX internal_lb=%lu external_lb=%lu remote_lb=%lu\r\n",
               (unsigned long)bmcr, (unsigned long)combo,
               (unsigned long)((bmcr & YT_BMCR_LOOPBACK) ? 1U : 0U),
               (unsigned long)((combo & YT_COMBO_EXT_LOOPBACK) ? 1U : 0U),
               (unsigned long)((combo & YT_COMBO_REMOTE_LOOPBACK) ? 1U : 0U));
    }
    return 0;
}

static int cmd_led(int argc, char *argv[])
{
    uint16_t pad = 0U;

    if (!phy_ready() || (phy_ext(YT_EXT_PAD_CTRL, &pad) != 0))
    {
        return -1;
    }

    if (argc >= 2)
    {
        if (strcmp(argv[1], "led") == 0)
        {
            (void)yt8010a_set_int_pin(0U);
        }
        else if (strcmp(argv[1], "int") == 0)
        {
            (void)yt8010a_set_int_pin(1U);
        }
        else
        {
            printf("usage: led [led|int]\r\n");
            return 0;
        }
        (void)phy_ext(YT_EXT_PAD_CTRL, &pad);
    }

    printf("ext 0x4001=0x%04lX pin5=%s (int_n_led_dr=%lu xmii_dr=%lu mdio_dr=%lu)\r\n",
           (unsigned long)pad, ((pad & YT_PAD_INT_LED_SEL) ? "nINT" : "LED"),
           (unsigned long)((pad >> YT_PAD_INT_N_LED_DR_SHIFT) & 0x3U),
           (unsigned long)((pad >> YT_PAD_XMII_DR_SHIFT) & 0x3U),
           (unsigned long)((pad >> YT_PAD_MDIO_DR_SHIFT) & 0x3U));
    return 0;
}

/* ---------------------------------------------------------------- interrupt */
static int cmd_intcfg(int argc, char *argv[])
{
    uint16_t mask0 = 0U;
    uint16_t mask1 = 0U;
    uint16_t intr_pin = 0U;

    if (!phy_ready())
    {
        return -1;
    }

    if (argc >= 2)
    {
        if (strcmp(argv[1], "on") == 0)
        {
            /* link up/down + link status change + training failed + LPS/wake */
            mask0 = (uint16_t)(YT_INT0_LINK_SUCCEED | YT_INT0_LINK_FAILED);
            mask1 = (uint16_t)(YT_INT1_LINK_STATUS_CHANGE | YT_INT1_TRAINING_FAILED |
                               YT_INT1_LPS_RECV | YT_INT1_WAKE_RECV);
            if (yt8010a_set_int_pin(1U) != 0)
            {
                printf("set int pin failed\r\n");
                return -1;
            }
            (void)yt8010a_set_irq_masks(mask0, mask1);
            phy_irq_clear();
        }
        else if (strcmp(argv[1], "off") == 0)
        {
            (void)yt8010a_set_irq_masks(0U, 0U);
            (void)yt8010a_set_int_pin(0U);
        }
        else
        {
            printf("usage: intcfg [on|off]\r\n");
            return 0;
        }
    }

    {
        uint16_t v0 = 0U;
        uint16_t v1 = 0U;
        (void)yt8010a_mii_read(YT_MII_INT_MASK0, &v0);
        (void)yt8010a_mii_read(YT_MII_INT_MASK1, &v1);
        (void)phy_ext(YT_EXT_PAD_CTRL, &intr_pin);
        printf("mask0(0x12)=0x%04lX mask1(0x16)=0x%04lX pin5=%s\r\n",
               (unsigned long)v0, (unsigned long)v1,
               ((intr_pin & YT_PAD_INT_LED_SEL) ? "nINT" : "LED"));
    }
    return 0;
}

static int cmd_intstat(int argc, char *argv[])
{
    uint16_t status0 = 0U;
    uint16_t status1 = 0U;
    uint32_t latched0 = 0U;
    uint32_t latched1 = 0U;

    (void)argc;

    if (!phy_ready())
    {
        return -1;
    }

    if ((argc >= 2) && (strcmp(argv[1], "clr") == 0))
    {
        phy_irq_clear();
    }

    (void)yt8010a_mii_read(YT_MII_INT_STATUS0, &status0);
    (void)yt8010a_mii_read(YT_MII_INT_STATUS1, &status1);
    phy_irq_get_status(&latched0, &latched1);

    printf("irq_count=%lu\r\n", (unsigned long)phy_irq_get_count());
    printf("status0(0x13)=0x%04lX status1(0x17)=0x%04lX latched0=0x%08lX latched1=0x%08lX\r\n",
           (unsigned long)status0, (unsigned long)status1,
           (unsigned long)latched0, (unsigned long)latched1);
    printf("events: link_up=%lu link_down=%lu link_change=%lu training_fail=%lu lps=%lu wake=%lu\r\n",
           (unsigned long)((status0 & YT_INT0_LINK_SUCCEED) ? 1U : 0U),
           (unsigned long)((status0 & YT_INT0_LINK_FAILED) ? 1U : 0U),
           (unsigned long)((status1 & YT_INT1_LINK_STATUS_CHANGE) ? 1U : 0U),
           (unsigned long)((status1 & YT_INT1_TRAINING_FAILED) ? 1U : 0U),
           (unsigned long)((status1 & YT_INT1_LPS_RECV) ? 1U : 0U),
           (unsigned long)((status1 & YT_INT1_WAKE_RECV) ? 1U : 0U));
    return 0;
}

/* ----------------------------------------------------------- packet gen/chk */
static int cmd_pktgen(int argc, char *argv[])
{
    uint32_t length = 0x40U;
    uint32_t count = 0U;

    if (!phy_ready())
    {
        return -1;
    }

    if (argc < 2)
    {
        printf("usage: pktgen start [len] [count] | stop | status\r\n");
        return 0;
    }

    if (strcmp(argv[1], "start") == 0)
    {
        if (argc >= 3) { (void)parse_u32(argv[2], &length); }
        if (argc >= 4) { (void)parse_u32(argv[3], &count); }
        if (yt8010a_pktgen_start((uint16_t)length, (uint16_t)count) != 0)
        {
            printf("pktgen start failed\r\n");
            return -1;
        }
        printf("pktgen started len=%lu count=%lu (0=endless)\r\n",
               (unsigned long)length, (unsigned long)count);
    }
    else if (strcmp(argv[1], "stop") == 0)
    {
        (void)yt8010a_pktgen_stop();
        printf("pktgen stopped\r\n");
    }
    else if (strcmp(argv[1], "status") != 0)
    {
        printf("usage: pktgen start [len] [count] | stop | status\r\n");
        return 0;
    }

    {
        uint16_t ctrl = 0U;
        uint16_t length = 0U;
        uint16_t count = 0U;
        uint32_t busy = 0U;
        (void)phy_ext(YT_EXT_PKT_CTRL, &ctrl);
        (void)phy_ext(YT_EXT_PKT_LENGTH, &length);
        (void)phy_ext(YT_EXT_PKT_COUNT, &count);
        (void)yt8010a_pktgen_busy(&busy);
        printf("ext 0x40A0=0x%04lX gen_busy=%lu len=%lu count=%lu\r\n",
               (unsigned long)ctrl, (unsigned long)busy,
               (unsigned long)length, (unsigned long)count);
    }
    return 0;
}

static int cmd_pktcnt(int argc, char *argv[])
{
    uint32_t mdi_good, mdi_big, mdi_small, mdi_crc, mdi_crc_big, mdi_crc_small, mdi_nosfd;
    uint32_t xmii_good, xmii_big, xmii_small, xmii_crc, xmii_crc_big, xmii_crc_small, xmii_nosfd;

    if (!phy_ready())
    {
        return -1;
    }

    if (argc >= 2)
    {
        if (strcmp(argv[1], "on") == 0)
        {
            (void)yt8010a_pkt_checker_enable(1U);
            printf("packet checker on\r\n");
        }
        else if (strcmp(argv[1], "off") == 0)
        {
            (void)yt8010a_pkt_checker_enable(0U);
            printf("packet checker off\r\n");
        }
        else
        {
            printf("usage: pktcnt [on|off]\r\n");
            return 0;
        }
    }

    (void)yt8010a_pkt_checker_read(&mdi_good, &mdi_big, &mdi_small, &mdi_crc, &mdi_crc_big,
                                   &mdi_crc_small, &mdi_nosfd, &xmii_good, &xmii_big,
                                   &xmii_small, &xmii_crc, &xmii_crc_big, &xmii_crc_small,
                                   &xmii_nosfd);
    printf("MDI  good=%lu big=%lu small=%lu crc=%lu crc_big=%lu crc_small=%lu nosfd=%lu\r\n",
           (unsigned long)mdi_good, (unsigned long)mdi_big, (unsigned long)mdi_small,
           (unsigned long)mdi_crc, (unsigned long)mdi_crc_big, (unsigned long)mdi_crc_small,
           (unsigned long)mdi_nosfd);
    printf("xMII good=%lu big=%lu small=%lu crc=%lu crc_big=%lu crc_small=%lu nosfd=%lu\r\n",
           (unsigned long)xmii_good, (unsigned long)xmii_big, (unsigned long)xmii_small,
           (unsigned long)xmii_crc, (unsigned long)xmii_crc_big, (unsigned long)xmii_crc_small,
           (unsigned long)xmii_nosfd);
    return 0;
}

/* ------------------------------------------------------------- sleep / wake */
static int cmd_wake(int argc, char *argv[])
{
    uint16_t ctrl = 0U;
    uint16_t ctrl1 = 0U;

    (void)argc;
    (void)argv;

    if (!phy_ready())
    {
        return -1;
    }

    (void)phy_ext(YT_EXT_LOW_POWER_CTRL, &ctrl);
    (void)phy_ext(YT_EXT_AUTO100_CTRL1, &ctrl1);

    printf("ext 0x1007=0x%04lX wake_req=%lu sleep_req=%lu sleep_abort=%lu sleep_mode_en=%lu\r\n",
           (unsigned long)ctrl,
           (unsigned long)((ctrl & YT_LP_LOC_WAKE_REQ) ? 1U : 0U),
           (unsigned long)((ctrl & YT_LP_LOC_SLEEP_REQ) ? 1U : 0U),
           (unsigned long)((ctrl & YT_LP_LOC_SLEEP_ABORT) ? 1U : 0U),
           (unsigned long)((ctrl & YT_LP_SLEEP_MODE_EN) ? 1U : 0U));
    printf("ext 0x1000=0x%04lX link_control=%lu master=%lu tx_disable=%lu\r\n",
           (unsigned long)ctrl1,
           (unsigned long)((ctrl1 & YT_A100_LINK_CONTROL) ? 1U : 0U),
           (unsigned long)((ctrl1 & YT_A100_PMA_CONFIG_MASTER) ? 1U : 0U),
           (unsigned long)((ctrl1 & YT_A100_TX_DISABLE) ? 1U : 0U));
    printf("note: sleep/wake needs EN/WAKE/INH wiring (datasheet ch.5.8); this board\r\n");
    printf("      only brings out MDIO, so sleep mode is not triggered here\r\n");
    printf("      (device would stay powered down until the next power cycle).\r\n");
    return 0;
}

/* ------------------------------------------------------------------- PTP */
static int cmd_ptp(int argc, char *argv[])
{
    static const uint16_t regs[] = { 0x3000U, 0x3010U, 0x3016U, 0x3017U, 0x3040U, 0x3060U, 0x3062U, 0x3064U };
    uint32_t i;

    (void)argc;
    (void)argv;

    if (!phy_ready())
    {
        return -1;
    }

    for (i = 0U; i < (uint32_t)(sizeof(regs) / sizeof(regs[0])); ++i)
    {
        uint16_t v = 0U;
        if (phy_ext(regs[i], &v) == 0)
        {
            printf("EXT[0x%04lX] = 0x%04lX\r\n", (unsigned long)regs[i], (unsigned long)v);
        }
    }
    return 0;
}

static int cmd_ethdiag(int argc, char *argv[])
{
    ethernetif_diag_t diag;

    (void)argc;
    (void)argv;

    printf("netif: mtu=%u flags=0x%02X link_up=%d\r\n",
           (unsigned int)gnetif.mtu, (unsigned int)gnetif.flags,
           (int)netif_is_link_up(&gnetif));
    ethernetif_get_diag(&diag);
    printf("ETH rx_alloc_status=%lu errors=%lu recovered=%lu\r\n",
           (unsigned long)diag.rx_alloc_status,
           (unsigned long)diag.rx_alloc_error_count,
           (unsigned long)diag.rx_alloc_recover_count);
    printf("rx_desc_idx=%lu build_desc_idx=%lu build_desc_cnt=%lu DMACSR=0x%08lX\r\n",
           (unsigned long)diag.rx_desc_idx, (unsigned long)diag.rx_build_desc_idx,
           (unsigned long)diag.rx_build_desc_cnt, (unsigned long)diag.dma_csr);
    return 0;
}

static int cmd_phyreset(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    printf("YT8010A hardware reset + vendor init...\r\n");
    if (yt8010a_init(YT8010A_DEFAULT_ADDR) != 0)
    {
        printf("PHY re-init failed\r\n");
        return -1;
    }
    printf("PHY re-init done PHYAD=%lu PHYID=0x%04lX/0x%04lX\r\n",
           (unsigned long)yt8010a_object()->DevAddr,
           (unsigned long)yt8010a_object()->PhyId1,
           (unsigned long)yt8010a_object()->PhyId2);
    return 0;
}

static int cmd_ledstat(int argc, char *argv[])
{
    uint16_t pad = 0U;
    GPIO_PinState level;

    (void)argc;
    (void)argv;

    if (!phy_ready())
    {
        return -1;
    }

    (void)phy_ext(YT_EXT_PAD_CTRL, &pad);
    level = HAL_GPIO_ReadPin(PHY_INT_GPIO_Port, PHY_INT_Pin);

    printf("pin5 function=%s  PA0 level=%s  (LED on = pin low)  irq_count=%lu\r\n",
           ((pad & YT_PAD_INT_LED_SEL) ? "nINT" : "LED"),
           (level == GPIO_PIN_RESET) ? "LOW" : "HIGH",
           (unsigned long)phy_irq_get_count());
    return 0;
}

static int cmd_jumbo(int argc, char *argv[])
{
    uint16_t combo = 0U;

    if (!phy_ready() || (phy_ext(YT_EXT_PHY_CTRL, &combo) != 0))
    {
        return -1;
    }

    if (argc >= 2)
    {
        uint32_t want = (strcmp(argv[1], "on") == 0) ? 1U : 0U;
        if ((strcmp(argv[1], "on") != 0) && (strcmp(argv[1], "off") != 0))
        {
            printf("usage: jumbo [on|off]\r\n");
            return 0;
        }
        if (yt8010a_ext_modify(YT_EXT_PHY_CTRL, YT_COMBO_JUMBO_EN,
                               (want != 0U) ? YT_COMBO_JUMBO_EN : 0U) != 0)
        {
            printf("write failed\r\n");
            return -1;
        }
        (void)phy_ext(YT_EXT_PHY_CTRL, &combo);
    }

    printf("ext 0x4000=0x%04lX jumbo=%s (up to 18KB)\r\n",
           (unsigned long)combo, ((combo & YT_COMBO_JUMBO_EN) ? "on" : "off"));
    return 0;
}

static uint32_t gLedEdgeMs[8];

static int cmd_ledmon(int argc, char *argv[])
{
    uint32_t window_ms = 1000U;
    uint32_t t0;
    uint32_t samples = 0U;
    uint32_t high = 0U;
    uint32_t edges = 0U;
    uint32_t irq0;
    GPIO_PinState prev;

    if (argc >= 2)
    {
        (void)parse_u32(argv[1], &window_ms);
        if (window_ms == 0U) { window_ms = 1000U; }
    }

    if (!phy_ready())
    {
        return -1;
    }

    irq0 = phy_irq_get_count();
    prev = HAL_GPIO_ReadPin(PHY_INT_GPIO_Port, PHY_INT_Pin);
    t0 = HAL_GetTick();
    while ((HAL_GetTick() - t0) < window_ms)
    {
        GPIO_PinState now = HAL_GPIO_ReadPin(PHY_INT_GPIO_Port, PHY_INT_Pin);
        if (now != prev)
        {
            if (edges < 8U)
            {
                gLedEdgeMs[edges] = HAL_GetTick() - t0;
            }
            edges++;
            prev = now;
        }
        if (now == GPIO_PIN_SET)
        {
            high++;
        }
        samples++;
    }

    printf("pin5 monitor %lu ms: samples=%lu edges=%lu high_ratio=%lu%% irq_delta=%lu\r\n",
           (unsigned long)window_ms, (unsigned long)samples, (unsigned long)edges,
           (unsigned long)((samples != 0U) ? ((high * 100U) / samples) : 0U),
           (unsigned long)(phy_irq_get_count() - irq0));
    if (edges != 0U)
    {
        uint32_t i;
        uint32_t n = (edges < 8U) ? edges : 8U;
        printf("  edge_ms:");
        for (i = 0U; i < n; ++i)
        {
            printf(" %lu", (unsigned long)gLedEdgeMs[i]);
        }
        printf("\r\n");
    }
    return 0;
}

extern ETH_HandleTypeDef heth;

static int cmd_macstat(int argc, char *argv[])
{
    (void)argc;

    if ((argc >= 2) && (strcmp(argv[1], "clr") == 0))
    {
        heth.Instance->MMCCR |= 0x1U;          /* MMC counter reset */
        HAL_Delay(2);
        heth.Instance->MMCCR &= ~0x1U;
        printf("MMC counters reset\r\n");
    }

    printf("ETH MMC: tx_good=%lu rx_unicast_good=%lu rx_crc_err=%lu rx_align_err=%lu\r\n",
           (unsigned long)heth.Instance->MMCTPCGR,
           (unsigned long)heth.Instance->MMCRUPGR,
           (unsigned long)heth.Instance->MMCRCRCEPR,
           (unsigned long)heth.Instance->MMCRAEPR);
    printf("DMA: DMACSR=0x%08lX rx_desc_idx=%lu build_desc_cnt=%lu\r\n",
           (unsigned long)heth.Instance->DMACSR,
           (unsigned long)heth.RxDescList.RxDescIdx,
           (unsigned long)heth.RxDescList.RxBuildDescCnt);
    return 0;
}

static int cmd_txframe(int argc, char *argv[])
{
    uint32_t count = 1U;
    uint32_t sent = 0U;
    uint32_t i;

    if (argc >= 2)
    {
        (void)parse_u32(argv[1], &count);
    }

    for (i = 0U; i < count; ++i)
    {
        uint8_t frame[60];
        struct pbuf *p;

        memset(frame, 0, sizeof(frame));
        /* Destination = our own MAC so that a looped-back frame passes the
           MAC address filter (internal loopback self test). */
        memcpy(&frame[0], gnetif.hwaddr, 6);
        frame[6] = 0x02U; frame[7] = 0x00U; frame[8] = 0x00U;
        frame[9] = 0x11U; frame[10] = 0x22U; frame[11] = 0x33U;
        frame[12] = 0x88U; frame[13] = 0xB5U;
        {
            uint32_t k;
            for (k = 14U; k < sizeof(frame); ++k)
            {
                frame[k] = (uint8_t)k;
            }
        }

        p = pbuf_alloc(PBUF_RAW, (u16_t)sizeof(frame), PBUF_RAM);
        if (p == NULL)
        {
            break;
        }

        if (pbuf_take(p, frame, (u16_t)sizeof(frame)) != ERR_OK)
        {
            pbuf_free(p);
            break;
        }

        if (gnetif.linkoutput(&gnetif, p) == ERR_OK)
        {
            sent++;
        }
        pbuf_free(p);
    }

    printf("txframe: sent %lu/%lu frames (DA=self, type=0x88B5)\r\n",
           (unsigned long)sent, (unsigned long)count);
    return 0;
}

/* ------------------------------------------------------------------ shell IO */
int Shell_Init(UART_HandleTypeDef *huart)
{
    gShellUart = huart;
    gShellRxHead = 0U;
    gShellRxTail = 0U;

    gShell.write = userShellWrite;
    gShell.read = userShellRead;
    shellInit(&gShell, gShellBuffer, sizeof(gShellBuffer));

    (void)HAL_UART_Receive_IT(huart, &gShellRxByte, 1U);
    return 0;
}

void Shell_Process(void)
{
    uint8_t ch;

    while (shell_rx_pop(&ch) != 0)
    {
        shellHandler(&gShell, ch);
    }
}

void Shell_PrintBanner(void)
{
    printf("\r\n=== STM32H723 + YT8010A 100BASE-T1 Shell ===\r\n");
    printf("Type 'help' for command list\r\n\r\n");
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, mcu, cmd_mcu, show MCU info);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, uptime, cmd_uptime, show MCU uptime);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, reset, cmd_reset, reset MCU);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, phyinfo, cmd_phyinfo, show YT8010A summary);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, phyreset, cmd_phyreset, hardware reset + vendor init);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, ledstat, cmd_ledstat, show pin5 LED/nINT level);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, ledmon, cmd_ledmon, monitor pin5 activity for a window);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, jumbo, cmd_jumbo, enable/disable jumbo frame support);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, link, cmd_link, show PHY link detail);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, role, cmd_role, show or set master slave role);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, rmii, cmd_rmii, show or set xMII mode);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, delay, cmd_delay, show or set MII clock delay);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, miir, cmd_miir, read Clause22 register);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, miiw, cmd_miiw, write Clause22 register);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, extr, cmd_extr, read extended register);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, extw, cmd_extw, write extended register);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, mmdr, cmd_mmdr, read MMD register);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, mmdw, cmd_mmdw, write MMD register);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, regdump, cmd_regdump, dump all Clause22 registers);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, sqi, cmd_sqi, show signal quality index);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, stat, cmd_stat, show PHY status and counters);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, cable, cmd_cable, run cable diagnostics (CSD));
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, loopback, cmd_loopback, control diagnostic loopback);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, led, cmd_led, select pin5 LED or nINT function);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, intcfg, cmd_intcfg, configure PHY interrupt);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, intstat, cmd_intstat, show PHY interrupt status);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, pktgen, cmd_pktgen, packet generator control);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, pktcnt, cmd_pktcnt, packet checker counters);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, wake, cmd_wake, show sleep wake registers);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, ptp, cmd_ptp, show PTP registers);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, ethdiag, cmd_ethdiag, show ETH DMA state);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, macstat, cmd_macstat, show ETH MAC MMC counters);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, txframe, cmd_txframe, transmit self-addressed raw frames);