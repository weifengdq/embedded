/* shell_flexray.c — letter-shell front-end for the dual-ERAY self-test driver.
 *
 * Commands (all share one handler, `fr` is the short alias):
 *   fr                   : usage
 *   fr mode [ab|a|b]     : show/select channel mode for the next bring-up
 *   fr init [ab|a|b]     : blocking bring-up of FR0+FR1 (coldstart, verbose)
 *   fr status            : POC/CCSV/SUCC1/CUST1/EIR/SIR + A/B counters for both nodes
 *   fr send <0|1> [hex16]: transmit one static frame (default: seq pattern)
 *   fr recv <0|1> [A|B]  : show last valid received frame (channel flags + data)
 *   fr test [n] [ab|a|b] : automated bidirectional loopback check (default 5)
 *   fr regs              : raw register dump (SUCC1/CCSV/CCEV/EIR/SIR/TEST1/CUST1/...)
 *   fr pins              : P02/P14 mux (IOCR) + live levels of all 12 FlexRay pins
 *   fr txact             : TEST1 activity A/B (AOA/AOB/RXA/RXB/TXA/TXB/TXENA/B) + CERA/CERB
 *   fr txview <0|1> [buf]: OB VIEW of a message buffer (buf0=TX, 1=RX11A, 2=RX11B, 3=RX12A, 4=RX12B)
 */
#include "shell.h"
#include "shell_port.h"
#include "flexray_dual.h"
#include "IfxPort.h"
#include "IfxPort_reg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>



static void fr_msleep(uint32_t ms)
{
    uint32_t s = g_TickCount_1ms;
    while ((g_TickCount_1ms - s) < ms) {}
}

static int fr_parse_mode(const char *s)
{
    if (s == NULL) {
        return -1;
    }
    if ((strcmp(s, "ab") == 0) || (strcmp(s, "a+b") == 0) || (strcmp(s, "both") == 0)) {
        return FRD_CH_MODE_AB;
    }
    if ((strcmp(s, "a") == 0) || (strcmp(s, "A") == 0)) {
        return FRD_CH_MODE_A;
    }
    if ((strcmp(s, "b") == 0) || (strcmp(s, "B") == 0)) {
        return FRD_CH_MODE_B;
    }
    return -1;
}

static void fr_print_status(Shell *sh)
{
    for (int n = 0; n < 2; n++) {
        int poc = frd_node_poc(n);
        const FrdCounters *c = frd_counters(n);
        uint32_t succ1, cust1, test1;
        if (poc < 0) {
            shellPrint(sh, "%s: not prepared (run 'fr init')\r\n", frd_node_name(n));
            continue;
        }
        succ1 = frd_node_succ1(n);
        cust1 = frd_node_cust1(n);
        test1 = frd_node_test1(n);
        shellPrint(sh, "%s: POC=%d(%s) CCSV=0x%08lX SUCC1=0x%08lX EIR=0x%08lX SIR=0x%08lX\r\n",
                   frd_node_name(n), poc, frd_poc_name(poc),
                   (unsigned long)frd_node_ccsv(n), (unsigned long)succ1,
                   (unsigned long)frd_node_eir(n), (unsigned long)frd_node_sir(n));
        shellPrint(sh, "  CCHA=%lu CCHB=%lu RISA=%lu RISB=%lu CUST1=0x%08lX CERA=%lu CERB=%lu TEST1=0x%08lX\r\n",
                   (unsigned long)((succ1 >> 26) & 1U), (unsigned long)((succ1 >> 27) & 1U),
                   (unsigned long)((cust1 >> 10) & 3U), (unsigned long)((cust1 >> 12) & 3U),
                   (unsigned long)cust1,
                   (unsigned long)((test1 >> 24) & 0xFU), (unsigned long)((test1 >> 28) & 0xFU),
                   (unsigned long)test1);
        if (c != NULL) {
            shellPrint(sh, "  txOk=%lu txBusy=%lu rxOk=%lu(A=%lu,B=%lu) rxErr=%lu(A=%lu,B=%lu) rxNull=%lu(A=%lu,B=%lu) chMismatch=%lu\r\n",
                       (unsigned long)c->txOk, (unsigned long)c->txBusy,
                       (unsigned long)c->rxOk, (unsigned long)c->rxOkA, (unsigned long)c->rxOkB,
                       (unsigned long)c->rxErr, (unsigned long)c->rxErrA, (unsigned long)c->rxErrB,
                       (unsigned long)c->rxNull, (unsigned long)c->rxNullA, (unsigned long)c->rxNullB,
                       (unsigned long)c->rxChMismatch);
            shellPrint(sh, "  eirSeen=%lu lastEir=0x%08lX lastMbs=0x%08lX rejMbs=0x%08lX rejSlot=%u rejPlw=%u rejD0=0x%08lX\r\n",
                       (unsigned long)c->eirCount, (unsigned long)c->lastEir,
                       (unsigned long)c->lastMbs, (unsigned long)c->lastRejMbs,
                       (unsigned)c->lastRejSlot, (unsigned)c->lastRejPayloadWords,
                       (unsigned long)c->lastRejData0);
        }
    }
}

static void fr_print_frame_one(Shell *sh, int node, uint8_t ch, const FrdRxFrame *f)
{
    shellPrint(sh, "%s last RX ch%s: slot=%u cycle=%u len=%u chA=%u chB=%u RCIS=%u MBS=0x%08lX seq=%lu data=",
               frd_node_name(node), (ch == FRD_CH_A) ? "A" : "B",
               (unsigned)f->slot, (unsigned)f->cycle, (unsigned)f->payloadLen,
               (unsigned)f->channelA, (unsigned)f->channelB, (unsigned)f->rcis,
               (unsigned long)f->mbs, (unsigned long)f->seq);
    for (int i = 0; i < f->payloadLen; i++) {
        shellPrint(sh, "%02X", f->payload[i]);
    }
    shellPrint(sh, "\r\n");
}

/* Parse up to 16 bytes of hex (32 hex chars, spaces allowed). Returns bytes. */
static int fr_parse_hex(const char *s, uint8_t *out16)
{
    int nibble = -1, count = 0;
    memset(out16, 0, 16);
    for (; *s != '\0'; s++) {
        int v = -1;
        if ((*s >= '0') && (*s <= '9')) {
            v = *s - '0';
        } else if ((*s >= 'a') && (*s <= 'f')) {
            v = *s - 'a' + 10;
        } else if ((*s >= 'A') && (*s <= 'F')) {
            v = *s - 'A' + 10;
        } else {
            continue;
        }
        if (nibble < 0) {
            nibble = v;
        } else {
            if (count < 16) {
                out16[count++] = (uint8_t)((nibble << 4) | v);
            }
            nibble = -1;
        }
    }
    return count;
}

static void fr_print_boot(Shell *sh)
{
    static const char *steps[] = {
        "OK", "HALT", "DEFAULT_CONFIG", "CONFIG", "READY",
        "WAKEUP", "WAKEUP_WAIT", "COLDSTART", "RUN", "NORMAL", "APPLY"
    };
    for (int n = 0; n < 2; n++) {
        const FrdBootInfo *bi = frd_boot_info(n);
        const char *step = " ?";
        int idx = (bi->rc < 0) ? -bi->rc : 0;
        if ((idx >= 0) && (idx <= 10)) {
            step = steps[idx];
        }
        shellPrint(sh, "%s boot: rc=%d@%s poc=%u(%s) SUCC1=0x%08lX CCSV=0x%08lX EIR=0x%08lX\r\n",
                   frd_node_name(n), bi->rc, step,
                   (unsigned)bi->poc, frd_poc_name(bi->poc),
                   (unsigned long)bi->succ1, (unsigned long)bi->ccsv,
                   (unsigned long)bi->eir);
    }
}

/* Wait until RX buffer (slot,ch) of rxNode holds a NEW data frame (seq has
 * advanced since prevSeq) whose payload equals want[16]. */
static int fr_wait_frame_seq(int rxNode, uint16_t slot, uint8_t ch, const uint8_t *want,
                             uint32_t prevSeq, FrdRxFrame *out)
{
    for (int w = 0; w < 20; w++) {
        fr_msleep(20);
        frd_poll();
        if (frd_rx_frame(rxNode, slot, ch, out) == 0) {
            if ((out->seq != prevSeq) && (out->payloadLen == FRD_PAYLOAD_BYTES) &&
                (memcmp(out->payload, want, FRD_PAYLOAD_BYTES) == 0)) {
                return 0;
            }
        }
    }
    return -1;
}

static void fr_print_round_line(Shell *sh, int round, const char *dir, uint16_t slot,
                                uint8_t ch, const FrdRxFrame *f, int ok)
{
    const char *chName = (ch == FRD_CH_A) ? "A" : "B";
    if (ok) {
        shellPrint(sh, "[%d] %s slot%u ch%s OK: chA=%u chB=%u RCIS=%u len=%u MBS=0x%08lX data=",
                   round, dir, (unsigned)slot, chName, (unsigned)f->channelA, (unsigned)f->channelB,
                   (unsigned)f->rcis, (unsigned)f->payloadLen, (unsigned long)f->mbs);
        for (int i = 0; i < f->payloadLen; i++) {
            shellPrint(sh, "%02X", f->payload[i]);
        }
        shellPrint(sh, "\r\n");
    } else {
        shellPrint(sh, "[%d] %s slot%u ch%s MISMATCH/TIMEOUT: got slot=%u chA=%u chB=%u RCIS=%u len=%u data=",
                   round, dir, (unsigned)slot, chName, (unsigned)f->slot,
                   (unsigned)f->channelA, (unsigned)f->channelB, (unsigned)f->rcis,
                   (unsigned)f->payloadLen);
        for (int i = 0; i < f->payloadLen; i++) {
            shellPrint(sh, "%02X", f->payload[i]);
        }
        shellPrint(sh, "\r\n");
    }
}

/* One direction of one round: send tx from txNode, verify the peer RX buffer
 * of every enabled channel received the exact 16-byte payload. */
static void fr_round_dir(Shell *sh, int round, int txNode, int rxNode, uint16_t slot,
                         const uint8_t *tx, int mode, int *fails)
{
    static const uint8_t chs[2] = { FRD_CH_A, FRD_CH_B };
    uint8_t en[2] = { (uint8_t)(mode != FRD_CH_MODE_B), (uint8_t)(mode != FRD_CH_MODE_A) };
    uint32_t prevSeq[2] = { 0U, 0U };
    FrdRxFrame f[2];
    int ok[2] = { 0, 0 };
    const char *dir = (txNode == 0) ? "FR0->FR1" : "FR1->FR0";

    memset(f, 0, sizeof(f));
    for (int c = 0; c < 2; c++) {
        FrdRxFrame tmp;
        if (en[c] && (frd_rx_frame(rxNode, slot, chs[c], &tmp) == 0)) {
            prevSeq[c] = tmp.seq;
        }
    }
    if (frd_send(txNode, tx) != 0) {
        shellPrint(sh, "[%d] %s send FAILED (node %d)\r\n", round, dir, txNode);
        (*fails)++;
        return;
    }
    for (int c = 0; c < 2; c++) {
        if (!en[c]) {
            continue;
        }
        if (fr_wait_frame_seq(rxNode, slot, chs[c], tx, prevSeq[c], &f[c]) == 0) {
            ok[c] = 1;
        }
    }
    for (int c = 0; c < 2; c++) {
        int pass;
        if (!en[c]) {
            continue;
        }
        pass = ok[c];
        if (pass) {
            /* Channel status flags: an A-buffer frame must carry VFRA=1 and a
             * B-buffer frame must carry VFRB=1; the opposite channel's bit
             * must stay 0 and RCIS must match the buffer channel
             * (observed: RCIS=1 for channel A, RCIS=0 for channel B). */
            if ((f[c].channel != chs[c]) ||
                ((chs[c] == FRD_CH_A) ? (f[c].channelA == 0U || f[c].channelB != 0U || f[c].rcis != 1U)
                                      : (f[c].channelB == 0U || f[c].channelA != 0U || f[c].rcis != 0U))) {
                pass = 0;
                shellPrint(sh, "[%d] %s slot%u ch%s CHANNEL-FLAG MISMATCH (chA=%u chB=%u RCIS=%u)\r\n",
                           round, dir, (unsigned)slot, (chs[c] == FRD_CH_A) ? "A" : "B",
                           (unsigned)f[c].channelA, (unsigned)f[c].channelB, (unsigned)f[c].rcis);
            }
        }
        if (!pass) {
            if (!ok[c]) {
                /* refresh current buffer snapshot for diagnostics */
                (void)frd_rx_frame(rxNode, slot, chs[c], &f[c]);
            }
            fr_print_round_line(sh, round, dir, slot, chs[c], &f[c], 0);
            (*fails)++;
        } else {
            fr_print_round_line(sh, round, dir, slot, chs[c], &f[c], 1);
        }
    }
}

static int fr_selftest(Shell *sh, int rounds, int mode)
{
    int fails = 0;
    int errFails = 0;
    uint32_t cera[2], cerb[2], rxErr[2], rxOkA[2], rxOkB[2], chMis[2], txOk[2];
    uint32_t bootCera[2], bootCerb[2];

    if (rounds <= 0) {
        rounds = 1;
    }
    if (rounds > 50) {
        rounds = 50;
    }
    if (mode >= 0) {
        frd_set_channel_mode(mode);
    } else {
        mode = frd_channel_mode();
    }

    shellPrint(sh, "FR selftest[%s]: bring-up ...\r\n", frd_channel_mode_name(mode));
    if (frd_startup(1) != 0) {
        shellPrint(sh, "FR selftest[%s]: bring-up FAILED\r\n", frd_channel_mode_name(mode));
        fr_print_boot(sh);
        return -1;
    }
    fr_print_boot(sh);
    /* TEST1.CERA/CERB are read-clear coding-error counters (measured on this
     * silicon: a second read returns 0).  Read once after bring-up to record
     * and clear the POC startup/mode-switch transient, then read again after
     * the test rounds; the verdict uses the test-window value only, startup
     * counts are reported separately and never hidden. */
    for (int n = 0; n < 2; n++) {
        uint32_t t1 = frd_node_test1(n);
        bootCera[n] = (t1 >> 24) & 0xFU;
        bootCerb[n] = (t1 >> 28) & 0xFU;
    }
    shellPrint(sh, "FR selftest: startup coding errors (TEST1 read-clear) FR0 CERA=%lu CERB=%lu | FR1 CERA=%lu CERB=%lu\r\n",
               (unsigned long)bootCera[0], (unsigned long)bootCerb[0],
               (unsigned long)bootCera[1], (unsigned long)bootCerb[1]);
    shellPrint(sh, "FR selftest: mode=%s (A=%s B=%s), both nodes NORMAL, %d rounds each direction\r\n",
               frd_channel_mode_name(mode),
               (mode != FRD_CH_MODE_B) ? "on" : "off",
               (mode != FRD_CH_MODE_A) ? "on" : "off",
               rounds);

    for (int r = 0; r < rounds; r++) {
        uint8_t tx[16];
        /* Direction FR0(slot11) -> FR1: marker byte r, incrementing. */
        for (int i = 0; i < 16; i++) {
            tx[i] = (uint8_t)((r * 16 + i) & 0xFFU);
        }
        fr_round_dir(sh, r, 0, 1, FRD_SLOT_NODE0, tx, mode, &fails);
        /* Direction FR1(slot12) -> FR0: bit-inverted pattern. */
        for (int i = 0; i < 16; i++) {
            tx[i] = (uint8_t)(~((r * 16 + i) & 0xFFU));
        }
        fr_round_dir(sh, r, 1, 0, FRD_SLOT_NODE1, tx, mode, &fails);
    }

    /* Let the last cycle(s) settle, then collect per-channel error evidence. */
    fr_msleep(20);
    frd_poll();
    for (int n = 0; n < 2; n++) {
        const FrdCounters *c = frd_counters(n);
        uint32_t t1 = frd_node_test1(n);
        cera[n] = (t1 >> 24) & 0xFU;
        cerb[n] = (t1 >> 28) & 0xFU;
        txOk[n] = c->txOk;
        rxErr[n] = c->rxErr;
        rxOkA[n] = c->rxOkA;
        rxOkB[n] = c->rxOkB;
        chMis[n] = c->rxChMismatch;
        if ((cera[n] != 0U) || (cerb[n] != 0U)) {
            errFails++;
            shellPrint(sh, "FR selftest: TEST-WINDOW CODING ERRORS %s CERA=%lu CERB=%lu\r\n",
                       frd_node_name(n), (unsigned long)cera[n], (unsigned long)cerb[n]);
        }
        if (rxErr[n] != 0U) {
            errFails++;
            shellPrint(sh, "FR selftest: RX ERRORS %s rxErr=%lu\r\n",
                       frd_node_name(n), (unsigned long)rxErr[n]);
        }
        if (mode == FRD_CH_MODE_AB) {
            if ((rxOkA[n] == 0U) || (rxOkB[n] == 0U)) {
                errFails++;
                shellPrint(sh, "FR selftest: CHANNEL MISSING %s rxOkA=%lu rxOkB=%lu (A+B mode)\r\n",
                           frd_node_name(n), (unsigned long)rxOkA[n], (unsigned long)rxOkB[n]);
            }
        } else if (mode == FRD_CH_MODE_A) {
            if (rxOkB[n] != 0U) {
                errFails++;
                shellPrint(sh, "FR selftest: ISOLATION FAIL %s rxOkB=%lu in A-only mode\r\n",
                           frd_node_name(n), (unsigned long)rxOkB[n]);
            }
        } else {
            if (rxOkA[n] != 0U) {
                errFails++;
                shellPrint(sh, "FR selftest: ISOLATION FAIL %s rxOkA=%lu in B-only mode\r\n",
                           frd_node_name(n), (unsigned long)rxOkA[n]);
            }
        }
    }
    fails += errFails;

    shellPrint(sh, "FR selftest[%s]: %s (%d rounds, %d fails, errFails=%d)\r\n",
               frd_channel_mode_name(mode), (fails == 0) ? "PASS" : "FAIL",
               rounds, fails, errFails);
    shellPrint(sh, "FR selftest: coding errors (TEST1 read-clear): startup FR0 CERA=%lu CERB=%lu FR1 CERA=%lu CERB=%lu | test-window FR0 CERA=%lu CERB=%lu FR1 CERA=%lu CERB=%lu\r\n",
               (unsigned long)bootCera[0], (unsigned long)bootCerb[0],
               (unsigned long)bootCera[1], (unsigned long)bootCerb[1],
               (unsigned long)cera[0], (unsigned long)cerb[0],
               (unsigned long)cera[1], (unsigned long)cerb[1]);
    for (int n = 0; n < 2; n++) {
        shellPrint(sh, "  stats %s: txOk=%lu rxOkA=%lu rxOkB=%lu rxErr=%lu CERA=%lu CERB=%lu chMismatch=%lu\r\n",
                   frd_node_name(n), (unsigned long)txOk[n],
                   (unsigned long)rxOkA[n], (unsigned long)rxOkB[n],
                   (unsigned long)rxErr[n], (unsigned long)cera[n], (unsigned long)cerb[n],
                   (unsigned long)chMis[n]);
    }
    fr_print_status(sh);
    return (fails == 0) ? 0 : -2;
}

static int cmd_flexray(int argc, char *argv[])
{
    Shell *sh = Shell_Get();
    if (sh == NULL) {
        return -1;
    }

    if (argc < 2) {
        shellPrint(sh, "Usage: flexray <mode|init|status|send|recv|test|regs|pins|txact|txview>\r\n");
        shellPrint(sh, "  fr mode [ab|a|b]      - show/select channel mode (default auto: A-only on rev A, A+B on rev B)\r\n");
        shellPrint(sh, "  fr init [ab|a|b]      - bring up FR0+FR1 on selected channel(s)\r\n");
        shellPrint(sh, "  fr status             - POC/regs + A/B counters of both nodes\r\n");
        shellPrint(sh, "  fr send <0|1> [hex]   - TX one frame (default seq pattern)\r\n");
        shellPrint(sh, "  fr recv <0|1> [A|B]   - show last RX frame (channel flags + data)\r\n");
        shellPrint(sh, "  fr test [n] [ab|a|b]  - auto loopback both directions (def 5, ab)\r\n");
        shellPrint(sh, "  fr regs               - raw register dump\r\n");
        shellPrint(sh, "  fr pins               - P02/P14 mux + all 12 FlexRay pin levels\r\n");
        shellPrint(sh, "  fr txact              - TEST1 A/B activity + CERA/CERB\r\n");
        shellPrint(sh, "  fr txview <0|1> [buf] - OB VIEW (buf0=TX, 1=RX11A, 2=RX11B, 3=RX12A, 4=RX12B)\r\n");
        shellPrint(sh, "Nodes: 0=FR0(ERAY0 P02.0/4/1=A, P02.2/5/3=B slot11), 1=FR1(ERAY1 P14.10/9/8=A, P14.5/6/7=B slot12)\r\n");
        return 0;
    }

    if (strcmp(argv[1], "mode") == 0) {
        int mode;
        if (argc >= 3) {
            mode = fr_parse_mode(argv[2]);
            if (mode < 0) {
                shellPrint(sh, "Usage: fr mode [ab|a|b]\r\n");
                return -1;
            }
            frd_set_channel_mode(mode);
        }
        shellPrint(sh, "FR channel mode=%s (%s); %s\r\n",
                   frd_channel_mode_name(frd_channel_mode()),
                   (frd_channel_mode() == FRD_CH_MODE_AB) ? "CCHA=1 CCHB=1, TX on A+B" :
                   (frd_channel_mode() == FRD_CH_MODE_A) ? "CCHA=1 CCHB=0, TX on A" :
                                                           "CCHA=0 CCHB=1, TX on B",
                   (frd_node_poc(0) >= 0) ? "takes effect at next 'fr init'/'fr test'" :
                                            "effective at next bring-up");
        return 0;
    }
    if (strcmp(argv[1], "init") == 0) {
        int rc;
        int mode = (argc >= 3) ? fr_parse_mode(argv[2]) : -1;
        if (argc >= 3) {
            if (mode < 0) {
                shellPrint(sh, "Usage: fr init [ab|a|b]\r\n");
                return -1;
            }
            frd_set_channel_mode(mode);
        }
        shellPrint(sh, "FR bring-up start (mode=%s) ...\r\n", frd_channel_mode_name(frd_channel_mode()));
        rc = frd_startup(1);
        shellPrint(sh, "FR bring-up %s (rc=%d)\r\n", (rc == 0) ? "OK" : "FAIL", rc);
        fr_print_boot(sh);
        fr_print_status(sh);
        return rc;
    }
    if (strcmp(argv[1], "status") == 0) {
        frd_poll();
        fr_print_status(sh);
        return 0;
    }
    if (strcmp(argv[1], "send") == 0) {
        int node = (argc >= 3) ? atoi(argv[2]) : -1;
        int rc;
        if ((node != 0) && (node != 1)) {
            shellPrint(sh, "Usage: fr send <0|1> [hex16bytes]\r\n");
            return -1;
        }
        if (argc >= 4) {
            uint8_t bytes[16];
            int n = fr_parse_hex(argv[3], bytes);
            shellPrint(sh, "FR send node %d, %d bytes%s\r\n", node, n,
                       (n != 16) ? " (padded with 00)" : "");
            rc = frd_send(node, bytes);
        } else {
            rc = frd_send(node, NULL);
            shellPrint(sh, "FR send node %d seq-pattern rc=%d TXRQ1=0x%08lX\r\n",
                       node, rc, (unsigned long)frd_node_txrq(node));
        }
        if (rc == -2) {
            shellPrint(sh, "FR not NORMAL yet, run 'fr init' first\r\n");
        }
        return rc;
    }
    if (strcmp(argv[1], "recv") == 0) {
        int node = (argc >= 3) ? atoi(argv[2]) : -1;
        int ch = -1;
        if ((node != 0) && (node != 1)) {
            shellPrint(sh, "Usage: fr recv <0|1> [A|B]\r\n");
            return -1;
        }
        if (argc >= 4) {
            if ((strcmp(argv[3], "A") == 0) || (strcmp(argv[3], "a") == 0)) {
                ch = FRD_CH_A;
            } else if ((strcmp(argv[3], "B") == 0) || (strcmp(argv[3], "b") == 0)) {
                ch = FRD_CH_B;
            } else {
                shellPrint(sh, "Usage: fr recv <0|1> [A|B]\r\n");
                return -1;
            }
        }
        frd_poll();
        if (ch >= 0) {
            FrdRxFrame f;
            if (frd_last_rx_ch(node, (uint8_t)ch, &f) != 0) {
                shellPrint(sh, "%s: no valid frame on channel %s yet\r\n",
                           frd_node_name(node), (ch == FRD_CH_A) ? "A" : "B");
            } else {
                fr_print_frame_one(sh, node, (uint8_t)ch, &f);
            }
        } else {
            for (int c = 0; c < 2; c++) {
                FrdRxFrame f;
                if (frd_last_rx_ch(node, (uint8_t)c, &f) != 0) {
                    shellPrint(sh, "%s: no valid frame on channel %s yet\r\n",
                               frd_node_name(node), (c == 0) ? "A" : "B");
                } else {
                    fr_print_frame_one(sh, node, (uint8_t)c, &f);
                }
            }
        }
        return 0;
    }
    if (strcmp(argv[1], "test") == 0) {
        int n = 5;
        int mode = -1;
        for (int a = 2; a < argc; a++) {
            int m = fr_parse_mode(argv[a]);
            if (m >= 0) {
                mode = m;
            } else {
                n = atoi(argv[a]);
            }
        }
        return fr_selftest(sh, n, mode);
    }
    if (strcmp(argv[1], "regs") == 0) {
        for (int node = 0; node < 2; node++) {
            uint32_t succ1, cust1, test1;
            if (frd_node_poc(node) < 0) {
                shellPrint(sh, "%s: not prepared\r\n", frd_node_name(node));
                continue;
            }
            succ1 = frd_node_succ1(node);
            cust1 = frd_node_cust1(node);
            test1 = frd_node_test1(node);
            shellPrint(sh, "%s: SUCC1=0x%08lX CCSV=0x%08lX CCEV=0x%08lX EIR=0x%08lX SIR=0x%08lX TEST1=0x%08lX MHDS=0x%08lX ACS=0x%08lX FSR=0x%08lX CUST1=0x%08lX\r\n",
                       frd_node_name(node),
                       (unsigned long)succ1, (unsigned long)frd_node_ccsv(node),
                       (unsigned long)frd_node_ccev(node), (unsigned long)frd_node_eir(node),
                       (unsigned long)frd_node_sir(node), (unsigned long)test1,
                       (unsigned long)frd_node_mhds(node), (unsigned long)frd_node_acs(node),
                       (unsigned long)frd_node_fsr(node), (unsigned long)cust1);
            shellPrint(sh, "  NDAT1=0x%08lX TXRQ1=0x%08lX | CCHA=%lu CCHB=%lu RISA=%lu RISB=%lu CERA=%lu CERB=%lu AOA=%lu AOB=%lu TXA=%lu TXB=%lu TXENA=%lu TXENB=%lu\r\n",
                       (unsigned long)frd_node_ndat(node), (unsigned long)frd_node_txrq(node),
                       (unsigned long)((succ1 >> 26) & 1U), (unsigned long)((succ1 >> 27) & 1U),
                       (unsigned long)((cust1 >> 10) & 3U), (unsigned long)((cust1 >> 12) & 3U),
                       (unsigned long)((test1 >> 24) & 0xFU), (unsigned long)((test1 >> 28) & 0xFU),
                       (unsigned long)((test1 >> 8) & 1U), (unsigned long)((test1 >> 9) & 1U),
                       (unsigned long)((test1 >> 18) & 1U), (unsigned long)((test1 >> 19) & 1U),
                       (unsigned long)((test1 >> 20) & 1U), (unsigned long)((test1 >> 21) & 1U));
        }
        return 0;
    }
    if (strcmp(argv[1], "pins") == 0) {
        /* Pin mux + live levels. Expect (rev B A+B):
         * P02: .0=ALT6 out PP TXDA0, .1=in RXDA0, .2=ALT6 out PP TXDB0,
         *      .3=in RXDB0, .4=ALT6 out PP TXENA0, .5=ALT6 out PP TXENB0
         * P14: .5=ALT7 out PP TXDB1, .6=ALT7 out PP TXENB1, .7=in RXDB1,
         *      .8=in RXDA1, .9=ALT7 out PP TXENA1, .10=ALT7 out PP TXDA1 */
        uint32_t p02iocr0 = MODULE_P02.IOCR0.U;
        uint32_t p02iocr4 = MODULE_P02.IOCR4.U;
        uint32_t p14iocr4 = MODULE_P14.IOCR4.U;
        uint32_t p14iocr8 = MODULE_P14.IOCR8.U;
        uint32_t p02seen = 0, p14seen = 0;
        shellPrint(sh, "P02_IOCR0=0x%08lX P02_IOCR4=0x%08lX P14_IOCR4=0x%08lX P14_IOCR8=0x%08lX\r\n",
                   (unsigned long)p02iocr0, (unsigned long)p02iocr4,
                   (unsigned long)p14iocr4, (unsigned long)p14iocr8);
        shellPrint(sh, "P02_IN=0x%08lX P14_IN=0x%08lX\r\n",
                   (unsigned long)MODULE_P02.IN.U, (unsigned long)MODULE_P14.IN.U);
        {
            uint32_t t0 = g_TickCount_1ms;
            uint32_t k = 0;
            do {
                p02seen |= MODULE_P02.IN.U;
                p14seen |= MODULE_P14.IN.U;
                if (((++k) & 0xFFU) == 0U) {
                    if ((g_TickCount_1ms - t0) >= 12U) {
                        break;
                    }
                }
            } while (k < 20000000U);
        }
        shellPrint(sh, "P02 sticky-high mask=0x%08lX (bits0..5: TXD0 RXD0 TXDB0 RXDB0 TXENA0 TXENB0)\r\n",
                   (unsigned long)(p02seen & 0x3FU));
        shellPrint(sh, "P14 sticky-high mask=0x%08lX (bits5..10: TXDB1 TXENB1 RXDB1 RXDA1 TXENA1 TXDA1)\r\n",
                   (unsigned long)(p14seen & 0x7E0U));
        shellPrint(sh, "FR0A: P02.0=%lu P02.1=%lu P02.4=%lu | FR0B: P02.2=%lu P02.3=%lu P02.5=%lu\r\n",
                   (unsigned long)((p02seen >> 0) & 1U), (unsigned long)((p02seen >> 1) & 1U),
                   (unsigned long)((p02seen >> 4) & 1U), (unsigned long)((p02seen >> 2) & 1U),
                   (unsigned long)((p02seen >> 3) & 1U), (unsigned long)((p02seen >> 5) & 1U));
        shellPrint(sh, "FR1A: P14.10=%lu P14.8=%lu P14.9=%lu | FR1B: P14.5=%lu P14.7=%lu P14.6=%lu\r\n",
                   (unsigned long)((p14seen >> 10) & 1U), (unsigned long)((p14seen >> 8) & 1U),
                   (unsigned long)((p14seen >> 9) & 1U), (unsigned long)((p14seen >> 5) & 1U),
                   (unsigned long)((p14seen >> 7) & 1U), (unsigned long)((p14seen >> 6) & 1U));
        for (int n = 0; n < 2; n++) {
            uint32_t cust1 = frd_node_cust1(n);
            shellPrint(sh, "CUST1 %s=0x%08lX RISA=%lu RISB=%lu\r\n", frd_node_name(n),
                       (unsigned long)cust1, (unsigned long)((cust1 >> 10) & 3U),
                       (unsigned long)((cust1 >> 12) & 3U));
        }
        return 0;
    }
    if (strcmp(argv[1], "txview") == 0) {
        int node = (argc >= 3) ? atoi(argv[2]) : -1;
        int bi = (argc >= 4) ? atoi(argv[3]) : 0;
        FrdTxView v;
        if (((node != 0) && (node != 1)) || (bi < 0) || (bi > 4) ||
            (frd_tx_view(node, (uint8_t)bi, &v) != 0)) {
            shellPrint(sh, "Usage: fr txview <0|1> [buf 0..4]\r\n");
            return -1;
        }
        shellPrint(sh, "%s buf%d: RDHS1=0x%08lX RDHS2=0x%08lX RDHS3=0x%08lX MBS=0x%08lX MHDS=0x%08lX D0=0x%08lX D1=0x%08lX\r\n",
                   frd_node_name(node), bi, (unsigned long)v.rdhs1, (unsigned long)v.rdhs2,
                   (unsigned long)v.rdhs3, (unsigned long)v.mbs, (unsigned long)v.mhds,
                   (unsigned long)v.data0, (unsigned long)v.data1);
        shellPrint(sh, "  FID=%lu CYC=%lu CHA=%lu CHB=%lu CFG=%lu PPIT=%lu TXM=%lu MBI=%lu PLC=%lu CRC=0x%03lX DP=0x%04lX\r\n",
                   (unsigned long)(v.rdhs1 & 0x7FFU), (unsigned long)((v.rdhs1 >> 16) & 0x7FU),
                   (unsigned long)((v.rdhs1 >> 24) & 1U), (unsigned long)((v.rdhs1 >> 25) & 1U),
                   (unsigned long)((v.rdhs1 >> 26) & 1U), (unsigned long)((v.rdhs1 >> 27) & 1U),
                   (unsigned long)((v.rdhs1 >> 28) & 1U), (unsigned long)((v.rdhs1 >> 29) & 1U),
                   (unsigned long)((v.rdhs2 >> 16) & 0x7FU), (unsigned long)(v.rdhs2 & 0x7FFU),
                   (unsigned long)(v.rdhs3 & 0xFFFFU));
        shellPrint(sh, "  MBS: VFRA=%lu VFRB=%lu SEOA=%lu SEOB=%lu CEOA=%lu CEOB=%lu SVOA=%lu SVOB=%lu TCIA=%lu TCIB=%lu MLST=%lu FTA=%lu FTB=%lu RCIS=%lu NFIS=%lu CCS=%lu\r\n",
                   (unsigned long)((v.mbs >> 0) & 1U), (unsigned long)((v.mbs >> 1) & 1U),
                   (unsigned long)((v.mbs >> 2) & 1U), (unsigned long)((v.mbs >> 3) & 1U),
                   (unsigned long)((v.mbs >> 4) & 1U), (unsigned long)((v.mbs >> 5) & 1U),
                   (unsigned long)((v.mbs >> 6) & 1U), (unsigned long)((v.mbs >> 7) & 1U),
                   (unsigned long)((v.mbs >> 8) & 1U), (unsigned long)((v.mbs >> 9) & 1U),
                   (unsigned long)((v.mbs >> 12) & 1U), (unsigned long)((v.mbs >> 14) & 1U),
                   (unsigned long)((v.mbs >> 15) & 1U), (unsigned long)((v.mbs >> 24) & 1U),
                   (unsigned long)((v.mbs >> 27) & 1U), (unsigned long)((v.mbs >> 16) & 0x3FU));
        shellPrint(sh, "  apply setslot rc: buf0=%d buf1=%d buf2=%d buf3=%d buf4=%d\r\n",
                   frd_setslot_rc(node, 0), frd_setslot_rc(node, 1), frd_setslot_rc(node, 2),
                   frd_setslot_rc(node, 3), frd_setslot_rc(node, 4));
        return 0;
    }
    if (strcmp(argv[1], "txact") == 0) {
        /* Accumulate TEST1 over >= 2 full ~5 ms cycles: AOA=8, AOB=9,
         * RXA=16, RXB=17, TXA=18, TXB=19, TXENA=20, TXENB=21;
         * CERA=27:24, CERB=31:28 sticky. */
        for (int node = 0; node < 2; node++) {
            uint32_t acc = 0;
            uint32_t cera0, cerb0, cera1, cerb1;
            uint32_t t0;
            if (frd_node_poc(node) < 0) {
                shellPrint(sh, "%s: not prepared\r\n", frd_node_name(node));
                continue;
            }
            cera0 = (frd_node_test1(node) >> 24) & 0xFU;
            cerb0 = (frd_node_test1(node) >> 28) & 0xFU;
            t0 = g_TickCount_1ms;
            {
                uint32_t k = 0;
                do {
                    acc |= frd_node_test1(node);
                    if (((++k) & 0xFFU) == 0U) {
                        if ((g_TickCount_1ms - t0) >= 12U) {
                            break;
                        }
                    }
                } while (k < 20000000U);
            }
            cera1 = (frd_node_test1(node) >> 24) & 0xFU;
            cerb1 = (frd_node_test1(node) >> 28) & 0xFU;
            shellPrint(sh, "%s: AOA=%lu AOB=%lu RXA=%lu RXB=%lu TXA=%lu TXB=%lu TXENA=%lu TXENB=%lu CERA %lu->%lu CERB %lu->%lu ACC=0x%08lX\r\n",
                       frd_node_name(node),
                       (unsigned long)((acc >> 8) & 1U), (unsigned long)((acc >> 9) & 1U),
                       (unsigned long)((acc >> 16) & 1U), (unsigned long)((acc >> 17) & 1U),
                       (unsigned long)((acc >> 18) & 1U), (unsigned long)((acc >> 19) & 1U),
                       (unsigned long)((acc >> 20) & 1U), (unsigned long)((acc >> 21) & 1U),
                       (unsigned long)cera0, (unsigned long)cera1,
                       (unsigned long)cerb0, (unsigned long)cerb1, (unsigned long)acc);
        }
        return 0;
    }

    shellPrint(sh, "Unknown flexray arg '%s'\r\n", argv[1]);
    return -1;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN), flexray, cmd_flexray, FlexRay dual-ERAY selftest);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN), fr, cmd_flexray, fr alias);
SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN), eray, cmd_flexray, eray alias);
