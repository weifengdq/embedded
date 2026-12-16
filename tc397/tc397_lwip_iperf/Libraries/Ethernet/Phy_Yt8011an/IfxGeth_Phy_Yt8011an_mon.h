/**
 * \file IfxGeth_Phy_Yt8011an_mon.h
 * \brief YT8011AN link-down monitor / event recorder (stress-test instrumentation)
 *
 * The BMSR link bit is latched-low, so polling it every few ms catches even a
 * link drop that recovers before the next poll.  On every transition we take a
 * snapshot of the PHY/MAC state that matters for root-causing a 1000BASE-T1
 * link loss (PCS/PMA status, SQI/MSE, link-loss counter, CSD result, LPI,
 * temperature).  Events are kept in a 64-entry RAM ring and also printed on
 * UART so a long stress run can be analysed after the fact.
 *
 * Usage (shell): lmon [on|off|dump|clear|recover on|off|stat]
 */

#ifndef IFXGETH_PHY_YT8011AN_MON_H
#define IFXGETH_PHY_YT8011AN_MON_H 1

#include "Ifx_Types.h"

#define PHY_MON_EVENT_MAX       64
#define PHY_MON_POLL_MS         5u      /* BMSR poll period (latched bit, so this is the glitch resolution) */
#define PHY_MON_SLOW_MS         1000u   /* SQI/MSE/temperature sampling period while link is up */

typedef struct
{
    uint32 tick;            /* g_TickCount_1ms at detection */
    uint32 dur_ms;          /* down duration (0 for a down event, set on the matching up event) */
    uint16 bmsr_ll;         /* 1st BMSR read: latched link bit (0 = a drop happened) */
    uint16 bmsr;            /* 2nd BMSR read: current link bit */
    uint16 spec;            /* MII 0x11: speed/master/link realtime */
    uint16 istat;           /* MII 0x13: link_fail/link_success/... (read-clear) */
    uint16 dbg17;           /* MII 0x17: link change / training fail / over-temp (read-clear) */
    uint16 bmcr;            /* MII 0x00 */
    uint16 linkloss;        /* EXT 0x9086[5:0] link-loss counter */
    uint16 ltt;             /* EXT 0x9081[10:0] link training time (ms) */
    uint16 mse;             /* EXT 0x3070[9:0], bit9 = valid */
    uint16 sqi;             /* EXT 0x3074[2:0] */
    uint16 csd;             /* EXT 0x9090 CSD result (no trigger) */
    uint16 pcs902_ll;       /* MMD3 0x902 1st read: latched BER/block-lock */
    uint16 pcs902;          /* MMD3 0x902 2nd read: realtime */
    uint16 pma901_ll;       /* MMD1 0x901 1st read: latched link_up_pma_ll + rx_fault */
    uint16 pma901;          /* MMD1 0x901 2nd read */
    uint16 pcs901;          /* MMD3 0x901 EEE/LPI status */
    uint32 mac_phyif;       /* GETH MAC_PHYIF_CONTROL_STATUS */
    uint32 rx_good_bad;     /* GETH RX_PACKETS_COUNT_GOOD_BAD */
    uint32 rx_crc_err;      /* GETH RX_CRC_ERROR_PACKETS */
    uint32 rx_fifo_ovf;     /* GETH RX_FIFO_OVERFLOW_PACKETS */
    sint16 temp_c10;        /* TC397 DTS temperature, 0.1 C */
} PhyMonEvent;

typedef struct
{
    uint32 polls;
    uint32 down_events;         /* link was down on the 2nd BMSR read */
    uint32 glitch_events;       /* latched drop but link already up on 2nd read */
    uint32 up_events;
    uint32 last_down_tick;
    uint32 last_down_ms;        /* duration of the last completed down period */
    uint32 max_down_ms;
    uint32 total_down_ms;
    uint32 cur_down_start;      /* nonzero while down */
    uint32 recover_attempts;
    uint16 linkloss_base;       /* EXT 0x9086 snapshot at clear time */
    uint16 min_sqi;             /* min SQI seen while up since clear (8 = none) */
    uint16 max_mse;             /* max MSE seen while up since clear */
    uint16 last_sqi;
    uint16 last_mse;
    uint16 last_linkloss;
    sint16  min_temp_c10;
    sint16  max_temp_c10;
} PhyMonStats;

IFX_EXTERN volatile uint32 g_phy_mon_enable;
IFX_EXTERN volatile uint32 g_phy_mon_recover;
IFX_EXTERN PhyMonStats g_phy_mon_stats;
IFX_EXTERN PhyMonEvent g_phy_mon_events[PHY_MON_EVENT_MAX];
IFX_EXTERN volatile uint32 g_phy_mon_head;
IFX_EXTERN volatile uint32 g_phy_mon_count;

void PhyMon_init(void);
void PhyMon_poll(void);             /* call from the main loop, cheap (rate limited internally) */
void PhyMon_clear(void);
void PhyMon_dump(void);
void PhyMon_stat(void);

#endif /* IFXGETH_PHY_YT8011AN_MON_H */
