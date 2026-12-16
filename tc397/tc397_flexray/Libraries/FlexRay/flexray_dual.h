/* flexray_dual.h — TC397 dual ERAY (FR0 + FR1, A/B channels) self-test driver.
 *
 * Two ERAY controllers share the FlexRay buses (10 Mbit/s).
 * rev A board: only the A-channel transceivers were populated -> A only.
 * rev B board: all four NCV7383 are populated:
 *   FR0 (ERAY0): A = TXDA P02.0 / TXENA P02.4 / RXDA2 P02.1,
 *                B = TXDB P02.2 / TXENB P02.5 / RXDB2 P02.3, key slot 11
 *   FR1 (ERAY1): A = TXDA P14.10 / TXENA P14.9 / RXDA0 P14.8,
 *                B = TXDB P14.5 / TXENB P14.6 / RXDB0 P14.7, key slot 12
 * Channel mode is selectable (A+B default, A only, B only) so each physical
 * bus can be verified in isolation and both together.
 * Message RAM layout (5 buffers, no FIFO):
 *   buf0 = TX key slot, transmits on the enabled channel(s)
 *   buf1 = RX slot11 channel A   buf2 = RX slot11 channel B
 *   buf3 = RX slot12 channel A   buf4 = RX slot12 channel B
 */
#ifndef FLEXRAY_DUAL_H
#define FLEXRAY_DUAL_H

#include "Ifx_Types.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FRD_NODE0           0   /* FR0 = ERAY0, P02.x */
#define FRD_NODE1           1   /* FR1 = ERAY1, P14.x */
#define FRD_NODE_COUNT      2

/* Channel operating modes (SUCC1.CCHA/CCHB + TX buffer channel filter). */
#define FRD_CH_MODE_AB      0   /* A+B: both channels connected, TX on A and B */
#define FRD_CH_MODE_A       1   /* A only: CCHA=1, CCHB=0, TX on A */
#define FRD_CH_MODE_B       2   /* B only: CCHA=0, CCHB=1, TX on B */

#define FRD_CH_A            0u  /* channel index */
#define FRD_CH_B            1u

#define FRD_SLOT_NODE0      11u /* static key slot transmitted by FR0 */
#define FRD_SLOT_NODE1      12u /* static key slot transmitted by FR1 */
#define FRD_PAYLOAD_WORDS   8u  /* 8 words = 16 bytes static payload */
#define FRD_PAYLOAD_BYTES   16u
#define FRD_CYCLE_CODE      1u  /* cycle filter used by TX and RX buffers */
#define FRD_RX_BUF_COUNT    4u  /* slot11 A/B + slot12 A/B (buf1..buf4) */

/* Last received frame snapshot (per node / per channel / per buffer). */
typedef struct
{
    uint8_t  valid;
    uint8_t  channel;               /* 0 = channel A, 1 = channel B (buffer's configured channel) */
    uint8_t  channelA;              /* MBS.VFRA: valid frame received on channel A */
    uint8_t  channelB;              /* MBS.VFRB: valid frame received on channel B */
    uint8_t  rcis;                  /* MBS.RCIS: received-on-channel indicator (observed: 1=A, 0=B) */
    uint16_t slot;
    uint8_t  cycle;
    uint8_t  payloadLen;            /* bytes */
    uint8_t  payload[FRD_PAYLOAD_BYTES];
    uint32_t mbs;                   /* message buffer status at reception */
    uint32_t seq;                   /* per-buffer accepted-data-frame sequence (0 = never) */
} FrdRxFrame;

/* Per-node counters. */
typedef struct
{
    uint32_t txOk;
    uint32_t txBusy;                /* POC not ready when send requested */
    uint32_t rxOk;                  /* total valid data frames */
    uint32_t rxOkA;                 /* valid data frames on channel A */
    uint32_t rxOkB;                 /* valid data frames on channel B */
    uint32_t rxErr;                 /* VFRA/VFRB set but error flags (SEOA..TCIB) */
    uint32_t rxErrA;
    uint32_t rxErrB;
    uint32_t rxNull;                /* null frames (payload header NFI) skipped */
    uint32_t rxNullA;
    uint32_t rxNullB;
    uint32_t rxChMismatch;          /* MBS channel flags disagree with buffer channel */
    uint32_t eirCount;              /* error-interrupt snapshots seen */
    uint32_t lastEir;
    uint32_t lastMbs;               /* MBS of the most recent RX buffer hit */
    uint32_t lastRejMbs;            /* MBS of the most recent rejected frame */
    uint16_t lastRejSlot;           /* slot id of the most recent rejected frame */
    uint16_t lastRejPayloadWords;   /* payload length field of rejected frame */
    uint32_t lastRejData0;          /* first payload word of rejected frame */
} FrdCounters;

/* Bring-up trace for the last frd_startup() (per node). */
typedef struct
{
    int8_t   started;               /* 1 once boot of this node began */
    int      rc;                    /* 0 = reached RUN stage (phase A) */
    uint8_t  poc;                   /* POC snapshot at end of phase A */
    uint32_t succ1;
    uint32_t ccsv;
    uint32_t eir;
} FrdBootInfo;

void frd_prepare(void);                                   /* initModule + build configs (call once) */
int  frd_startup(int verbose);                            /* full POC sequence for both nodes; 0 = both NORMAL */
const FrdBootInfo *frd_boot_info(int node);
int  frd_node_poc(int node);                              /* POC state number, or -1 on bad node */
uint32_t frd_node_ccsv(int node);                         /* CCSV register snapshot */
uint32_t frd_node_succ1(int node);                        /* SUCC1 register snapshot */
uint32_t frd_node_eir(int node);                          /* EIR register snapshot */
uint32_t frd_node_sir(int node);                          /* SIR register snapshot */
uint32_t frd_node_ccev(int node);                         /* CCEV register snapshot */
uint32_t frd_node_test1(int node);                        /* TEST1 register snapshot */
uint32_t frd_node_mhds(int node);                         /* MHDS register snapshot */
uint32_t frd_node_acs(int node);                          /* ACS register snapshot */
uint32_t frd_node_fsr(int node);                          /* FSR register snapshot */
uint32_t frd_node_ndat(int node);                         /* NDAT1 new-data flags */
uint32_t frd_node_txrq(int node);                         /* TXRQ1 transmission request flags */
uint32_t frd_node_cust1(int node);                        /* CUST1 (RISA/RISB receive input select) */
/* TX buffer view (RDHS/MBS/MHDS snapshot for diagnostics). */
typedef struct
{
    uint32_t rdhs1;
    uint32_t rdhs2;
    uint32_t rdhs3;
    uint32_t mbs;
    uint32_t mhds;
    uint32_t data0;
    uint32_t data1;
} FrdTxView;

int  frd_send(int node, const uint8_t *bytes16);          /* NULL = auto incrementing pattern */
int  frd_tx_view(int node, uint8_t bufIdx, FrdTxView *out);
int  frd_setslot_rc(int node, int bufIdx);
int  frd_poll(void);                                      /* poll RX on both nodes; returns new frames */
int  frd_last_rx(int node, FrdRxFrame *out);              /* last valid frame, any channel */
int  frd_last_rx_ch(int node, uint8_t ch, FrdRxFrame *out); /* last valid frame on channel A/B */
int  frd_rx_frame(int node, uint16_t slot, uint8_t ch, FrdRxFrame *out); /* frame in slot/channel buffer */
const FrdCounters *frd_counters(int node);
const char *frd_poc_name(int poc);
const char *frd_node_name(int node);
const char *frd_channel_mode_name(int mode);
void frd_set_channel_mode(int mode);                      /* FRD_CH_MODE_*; applied at next frd_startup() */
int  frd_channel_mode(void);
int  frd_is_ready(void);                                  /* 1 when both nodes NORMAL_ACTIVE/PASSIVE */

#ifdef __cplusplus
}
#endif

#endif /* FLEXRAY_DUAL_H */
