/**
 * \file IfxGeth_Phy_Yt8011an_mon.c
 * \brief YT8011AN link-down monitor / event recorder.
 *
 * See header for rationale.  Everything here is diagnostic: it only reads
 * PHY/MAC registers (plus an optional PHY re-init on a stuck link).
 */

#include "IfxGeth_Phy_Yt8011an_mon.h"
#include "IfxGeth_Phy_Yt8011an.h"
#include "IfxGeth_reg.h"
#include "Dts/Std/IfxDts.h"
#include "Dts/Dts/IfxDts_Dts.h"
#include "IfxAsclin_Asc.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

/* This project has no working newlib _write (printf goes to the toolchain's
 * virtio stub).  All console output must go straight to ASCLIN0. */
extern IfxAsclin_Asc g_asc;

static void mon_printf(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0)
    {
        Ifx_SizeT cnt = (n < (int)sizeof(buf)) ? (Ifx_SizeT)n : (Ifx_SizeT)(sizeof(buf) - 1);
        IfxAsclin_Asc_write(&g_asc, (uint8 *)buf, &cnt, TIME_INFINITE);
    }
}

extern volatile uint32 g_TickCount_1ms;   /* Ifx_Lwip.c / Cpu0_Main.c */

volatile uint32 g_phy_mon_enable  = 1;
volatile uint32 g_phy_mon_recover = 0;

PhyMonStats g_phy_mon_stats;
PhyMonEvent g_phy_mon_events[PHY_MON_EVENT_MAX];
volatile uint32 g_phy_mon_head;
volatile uint32 g_phy_mon_count;

static uint32 s_last_poll;
static uint32 s_last_slow;
static uint32 s_last_link = 1;       /* assume up: low_level_init waited for link before we run */
static uint32 s_recover_done;

/* ------------------------------------------------------------------------- */
/* low-level register helpers                                                */
/* ------------------------------------------------------------------------- */

static uint16 rd_mii(uint32 reg)
{
    uint32 v = 0;
    IfxGeth_Eth_Phy_Yt8011an_read_mdio_reg(IFXGETH_PHY_YT8011AN_ADDR, reg, &v);
    return (uint16)(v & 0xFFFFu);
}

static uint16 rd_ext(uint32 reg)
{
    return (uint16)IfxGeth_Eth_Phy_Yt8011an_read_ext(reg);
}

static uint16 rd_mmd(uint32 dev, uint32 reg)
{
    return (uint16)IfxGeth_Eth_Phy_Yt8011an_read_mmd(dev, reg);
}

static sint16 read_temp_c10(void)
{
    float c = IfxDts_Dts_convertToCelsius(IfxDts_getTemperatureValue());
    return (sint16)(c * 10.0f);
}

/* ------------------------------------------------------------------------- */
/* event capture                                                             */
/* ------------------------------------------------------------------------- */

static void snapshot(PhyMonEvent *e, uint16 bmsr_ll, uint16 bmsr)
{
    memset(e, 0, sizeof(*e));
    e->tick      = g_TickCount_1ms;
    e->dur_ms    = 0;
    e->bmsr_ll   = bmsr_ll;
    e->bmsr      = bmsr;
    e->spec      = rd_mii(0x11);
    e->istat     = rd_mii(0x13);       /* RC: link fail/success events since last read */
    e->dbg17     = rd_mii(0x17);       /* RC: link-change / training-fail / over-temp */
    e->bmcr      = rd_mii(0x00);
    e->linkloss  = rd_ext(0x9086) & 0x003Fu;
    e->ltt       = rd_ext(0x9081) & 0x07FFu;
    e->mse       = rd_ext(0x3070) & 0x03FFu;
    e->sqi       = rd_ext(0x3074) & 0x0007u;
    e->csd       = rd_ext(0x9090);
    /* read the latched-low/high statuses twice: 1st = latched event, 2nd = realtime */
    e->pcs902_ll = rd_mmd(3, 0x902);
    e->pcs902    = rd_mmd(3, 0x902);
    e->pma901_ll = rd_mmd(1, 0x901);
    e->pma901    = rd_mmd(1, 0x901);
    e->pcs901    = rd_mmd(3, 0x901);
    e->mac_phyif  = GETH_MAC_PHYIF_CONTROL_STATUS.U;
    e->rx_good_bad = GETH_RX_PACKETS_COUNT_GOOD_BAD.U;
    e->rx_crc_err  = GETH_RX_CRC_ERROR_PACKETS.U;
    e->rx_fifo_ovf = GETH_RX_FIFO_OVERFLOW_PACKETS.U;
    e->temp_c10    = read_temp_c10();
}

static void print_event(const PhyMonEvent *e, uint32 dur_ms)
{
    const char *st = (e->bmsr & 0x4u) ? (((e->bmsr_ll & 0x4u) == 0u) ? "GLIT" : "UP  ") : "DOWN";
    sint16 tc = e->temp_c10;
    mon_printf("[LMON] t=%lu %s dur=%lums bmsr_ll=%04X bmsr=%04X spec=%04X istat=%04X dbg17=%04X "
           "bmcr=%04X llcnt=%u ltt=%u mse=%03X sqi=%u csd=%04X "
           "pcs902=%04X/%04X pma901=%04X/%04X lpi=%04X mac=%08lX rxgb=%lu crc=%lu ovf=%lu temp=%s%d.%dC\r\n",
           (unsigned long)e->tick, st,
           (unsigned long)dur_ms,
           (unsigned)e->bmsr_ll, (unsigned)e->bmsr, (unsigned)e->spec, (unsigned)e->istat,
           (unsigned)e->dbg17, (unsigned)e->bmcr,
           (unsigned)e->linkloss, (unsigned)e->ltt, (unsigned)e->mse, (unsigned)e->sqi,
           (unsigned)e->csd,
           (unsigned)e->pcs902_ll, (unsigned)e->pcs902,
           (unsigned)e->pma901_ll, (unsigned)e->pma901,
           (unsigned)e->pcs901, (unsigned long)e->mac_phyif,
           (unsigned long)e->rx_good_bad, (unsigned long)e->rx_crc_err,
           (unsigned long)e->rx_fifo_ovf,
           (tc < 0) ? "-" : "", (int)((tc < 0 ? -tc : tc) / 10),
           (int)((tc < 0 ? -tc : tc) % 10));
}

static void push_event(const PhyMonEvent *e, uint32 dur_ms)
{
    uint32 idx = g_phy_mon_head;
    g_phy_mon_events[idx] = *e;
    g_phy_mon_events[idx].dur_ms = dur_ms;
    g_phy_mon_head = (idx + 1u) % PHY_MON_EVENT_MAX;
    if (g_phy_mon_count < PHY_MON_EVENT_MAX)
    {
        g_phy_mon_count++;
    }
    print_event(e, dur_ms);
}

/* ------------------------------------------------------------------------- */
/* public API                                                                */
/* ------------------------------------------------------------------------- */

void PhyMon_init(void)
{
    PhyMon_clear();
    s_last_link   = (rd_mii(0x01) & 0x4u) ? 1u : 0u;
    s_last_poll   = g_TickCount_1ms;
    s_last_slow   = g_TickCount_1ms;
    s_recover_done = 0;
    mon_printf("[LMON] monitor on: poll=%lums slow=%lums recover=%lu linkloss_base=%u\r\n",
           (unsigned long)PHY_MON_POLL_MS, (unsigned long)PHY_MON_SLOW_MS,
           (unsigned long)g_phy_mon_recover, (unsigned)g_phy_mon_stats.linkloss_base);
}

void PhyMon_clear(void)
{
    memset(&g_phy_mon_stats, 0, sizeof(g_phy_mon_stats));
    memset(g_phy_mon_events, 0, sizeof(g_phy_mon_events));
    g_phy_mon_head  = 0;
    g_phy_mon_count = 0;
    g_phy_mon_stats.min_sqi = 8;
    g_phy_mon_stats.max_mse = 0;
    g_phy_mon_stats.min_temp_c10 = 32767;
    g_phy_mon_stats.max_temp_c10 = -32768;
    g_phy_mon_stats.linkloss_base = rd_ext(0x9086) & 0x3Fu;
    g_phy_mon_stats.last_linkloss  = g_phy_mon_stats.linkloss_base;
}

void PhyMon_poll(void)
{
    uint32 now;
    uint16 b1, b2;
    uint32 link;

    if (!g_phy_mon_enable)
    {
        return;
    }

    now = g_TickCount_1ms;
    if ((uint32)(now - s_last_poll) < PHY_MON_POLL_MS)
    {
        return;
    }
    s_last_poll = now;

    b1 = rd_mii(0x01);            /* may show a latched drop */
    b2 = rd_mii(0x01);            /* current state */
    link = (b2 & 0x4u) ? 1u : 0u;

    g_phy_mon_stats.polls++;

    /* current link state changed -> event */
    if (link != s_last_link)
    {
        PhyMonEvent e;
        uint32 dur = 0;
        snapshot(&e, b1, b2);

        if (link)
        {
            g_phy_mon_stats.up_events++;
            if (g_phy_mon_stats.cur_down_start != 0u)
            {
                dur = now - g_phy_mon_stats.cur_down_start;
                g_phy_mon_stats.last_down_ms = dur;
                g_phy_mon_stats.total_down_ms += dur;
                if (dur > g_phy_mon_stats.max_down_ms)
                {
                    g_phy_mon_stats.max_down_ms = dur;
                }
                g_phy_mon_stats.cur_down_start = 0;
            }
            s_recover_done = 0;
            s_last_link = 1;
            push_event(&e, dur);
        }
        else
        {
            g_phy_mon_stats.down_events++;
            g_phy_mon_stats.last_down_tick = now;
            g_phy_mon_stats.cur_down_start = now;
            s_last_link = 0;
            push_event(&e, 0);
        }
    }
    else if (link && (b1 & 0x4u) == 0u)
    {
        /* latched drop but already back up: a glitch shorter than the poll period */
        PhyMonEvent e;
        snapshot(&e, b1, b2);
        g_phy_mon_stats.glitch_events++;
        push_event(&e, 0);
    }

    /* slow channel: SQI/MSE/temperature while link is up */
    if (link && (uint32)(now - s_last_slow) >= PHY_MON_SLOW_MS)
    {
        uint16 sqi, mse, ll;
        sint16 t;
        s_last_slow = now;
        sqi = rd_ext(0x3074) & 0x7u;
        mse = rd_ext(0x3070) & 0x3FFu;
        ll  = rd_ext(0x9086) & 0x3Fu;
        t   = read_temp_c10();
        g_phy_mon_stats.last_sqi = sqi;
        g_phy_mon_stats.last_mse = mse;
        if (sqi < g_phy_mon_stats.min_sqi) g_phy_mon_stats.min_sqi = sqi;
        if (mse > g_phy_mon_stats.max_mse) g_phy_mon_stats.max_mse = mse;
        if (t < g_phy_mon_stats.min_temp_c10) g_phy_mon_stats.min_temp_c10 = t;
        if (t > g_phy_mon_stats.max_temp_c10) g_phy_mon_stats.max_temp_c10 = t;

        /* 6-bit link-loss counter is the PHY's own truth; report increments */
        if (ll != g_phy_mon_stats.last_linkloss)
        {
            mon_printf("[LMON] t=%lu linkloss PHY counter %u -> %u\r\n",
                   (unsigned long)now, (unsigned)g_phy_mon_stats.last_linkloss, (unsigned)ll);
            g_phy_mon_stats.last_linkloss = ll;
        }
    }

    /* optional recovery: PHY re-init if link is stuck down */
    if (!link && g_phy_mon_recover && !s_recover_done &&
        g_phy_mon_stats.cur_down_start != 0u &&
        (uint32)(now - g_phy_mon_stats.cur_down_start) >= 2000u)
    {
        s_recover_done = 1;
        g_phy_mon_stats.recover_attempts++;
        mon_printf("[LMON] t=%lu link down >2s -> re-init PHY (attempt %lu)\r\n",
               (unsigned long)now, (unsigned long)g_phy_mon_stats.recover_attempts);
        IfxGeth_Eth_Phy_Yt8011an_init();
        s_last_poll = g_TickCount_1ms;   /* init() takes a while; do not treat as glitch */
    }
}

void PhyMon_stat(void)
{
    const PhyMonStats *s = &g_phy_mon_stats;
    sint16 tmin = (s->min_temp_c10 == 32767) ? 0 : s->min_temp_c10;
    sint16 tmax = (s->max_temp_c10 == -32768) ? 0 : s->max_temp_c10;
    mon_printf("[LMON] stat: up=%s polls=%lu down=%lu glitch=%lu up_ev=%lu last_down=%lums max_down=%lums "
           "total_down=%lums recover=%lu linkloss=%u(+%u) sqi=%u/min=%u mse=%03X/max=%03X temp=%s%d.%d..%s%d.%dC\r\n",
           (s_last_link ? "UP" : "DOWN"),
           (unsigned long)s->polls,
           (unsigned long)s->down_events, (unsigned long)s->glitch_events,
           (unsigned long)s->up_events,
           (unsigned long)s->last_down_ms, (unsigned long)s->max_down_ms,
           (unsigned long)s->total_down_ms, (unsigned long)s->recover_attempts,
           (unsigned)s->last_linkloss,
           (unsigned)((s->last_linkloss - s->linkloss_base) & 0x3Fu),
           (unsigned)s->last_sqi, (unsigned)s->min_sqi,
           (unsigned)s->last_mse, (unsigned)s->max_mse,
           (tmin < 0) ? "-" : "", (int)((tmin < 0 ? -tmin : tmin) / 10), (int)((tmin < 0 ? -tmin : tmin) % 10),
           (tmax < 0) ? "-" : "", (int)((tmax < 0 ? -tmax : tmax) / 10), (int)((tmax < 0 ? -tmax : tmax) % 10));
}

void PhyMon_dump(void)
{
    uint32 n = g_phy_mon_count;
    uint32 start;
    uint32 i;

    mon_printf("[LMON] dump %lu event(s), newest last (head=%lu)\r\n",
           (unsigned long)n, (unsigned long)g_phy_mon_head);
    if (n == 0u)
    {
        return;
    }
    start = (g_phy_mon_head + PHY_MON_EVENT_MAX - n) % PHY_MON_EVENT_MAX;
    for (i = 0; i < n; i++)
    {
        const PhyMonEvent *e = &g_phy_mon_events[(start + i) % PHY_MON_EVENT_MAX];
        print_event(e, e->dur_ms);
    }
}
