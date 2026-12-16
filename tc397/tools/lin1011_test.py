#!/usr/bin/env python3
"""
LIN10 <-> LIN11 transceiver send/receive test for TC397 + TLIN1024A-Q1.

Board under test (2026-11-23): the TLIN1024A-Q1 that owns LIN8..LIN11 had its
GND2 (pin 14, ground for channels 3/4 = LIN10/LIN11) flying-wired to GND.
LIN10 and LIN11 are wired together (bus F); LIN10 DIP = Master, LIN11 = Slave.

This script drives the on-board shell (921600, /dev/ttyACM0) and checks:
  * bus continuity (lindomf: dominant on 10/11 seen by both),
  * master->slave data in both directions (linsend),
  * slave->master response in both directions (linreq),
  * all payload lengths 1..8, enhanced + classic checksum,
  * a configurable stress loop with random IDs/lengths/data,
  * final linstat: zero header/response/parity/checksum/timeout/frame errors.

Usage:
  python3 tools/lin1011_test.py --rounds 50
  python3 tools/lin1011_test.py --rounds 200 --logdir tc397_lin_x11/logs
"""

import argparse
import os
import random
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from link_stress import Board  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_LOG = os.path.join(HERE, "..", "temp")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--serial", default="/dev/ttyACM0")
    ap.add_argument("--baud", type=int, default=921600)
    ap.add_argument("--rounds", type=int, default=50, help="stress rounds per direction")
    ap.add_argument("--logdir", default=DEFAULT_LOG)
    ap.add_argument("--no-stress", action="store_true")
    args = ap.parse_args()

    os.makedirs(args.logdir, exist_ok=True)
    stamp = time.strftime("%Y%m%d_%H%M%S")
    path = os.path.join(args.logdir, "lin1011_test_%s.log" % stamp)
    logf = open(path, "a", buffering=1)

    fails = []
    checks = 0

    def log(msg):
        print(msg, flush=True)
        logf.write(msg + "\n")

    def cmd(c, timeout=8.0):
        out = b.cmd(c, timeout)
        log("### " + c)
        log(out.rstrip())
        return out

    def expect(c, needle=": PASS", timeout=8.0):
        nonlocal checks
        checks += 1
        out = cmd(c, timeout)
        ok = needle in out
        if not ok:
            fails.append((c, out.strip()[-400:]))
            log("RESULT: FAIL (%s)" % c)
        else:
            log("RESULT: PASS (%s)" % c)
        return ok

    log("=" * 72)
    log("LIN10 <-> LIN11 test  log=%s  rounds=%d" % (path, args.rounds))
    try:
        b = Board(args.serial, args.baud)
    except Exception as e:
        log("ERROR opening %s: %s" % (args.serial, e))
        return 2

    cmd("version")
    cmd("linstat")

    # --- bus continuity: dominant driven on each channel must be seen by both
    for ch in (10, 11):
        out = cmd("lindomf %d" % ch)
        m = re.search(r"rxMask=0x([0-9A-Fa-f]+)", out)
        mask = int(m.group(1), 16) if m else 0
        checks += 1
        if (mask & ((1 << 10) | (1 << 11))) != ((1 << 10) | (1 << 11)):
            fails.append(("lindomf %d" % ch, "expected rxMask 0xC00, got 0x%X" % mask))
            log("RESULT: FAIL (bus continuity LIN%d)" % ch)
        else:
            log("RESULT: PASS (bus continuity LIN%d, rxMask=0x%X)" % (ch, mask))

    cmd("linrole 10 M")
    cmd("linrole 11 S")

    # --- all lengths, four directions
    for ln in range(1, 9):
        data = "".join("%02X" % ((0x10 + i + ln) & 0xFF) for i in range(ln))
        ids = (0x10 + (ln % 4), 0x20 + (ln % 4), 0x30 + (ln % 4), 0x00 + (ln % 4))
        expect("linsend 10 11 0x%02X %s" % (ids[0], data))
        expect("linsend 11 10 0x%02X %s" % (ids[1], data))
        expect("linreq 10 11 0x%02X %d %s" % (ids[2], ln, data))
        expect("linreq 11 10 0x%02X %d %s" % (ids[3], ln, data))

    # --- classic diagnostic IDs (0x3C master request, 0x3D slave response)
    expect("linsend 10 11 0x3C 0102030405060708")
    expect("linsend 11 10 0x3C 0102030405060708")
    expect("linreq 10 11 0x3D 8 0A0B0C0D0E0F1011")
    expect("linreq 11 10 0x3D 8 0A0B0C0D0E0F1011")

    # --- stress loop
    if not args.no_stress:
        for r in range(args.rounds):
            ln = 1 + (r % 8)
            id6 = (r * 7) & 0x3F          # <= 0x3B mostly, skip 0x3C..0x3F below
            if id6 >= 0x3C:
                id6 = 0x30 + (r % 12)
            data = "".join("%02X" % ((r * 13 + i * 31) & 0xFF) for i in range(ln))
            expect("linsend 10 11 0x%02X %s" % (id6, data))
            expect("linsend 11 10 0x%02X %s" % (id6, data))
            expect("linreq 10 11 0x%02X %d %s" % (id6, ln, data))
            expect("linreq 11 10 0x%02X %d %s" % (id6, ln, data))
            if (r + 1) % 10 == 0:
                log("... stress round %d/%d, failures so far=%d"
                    % (r + 1, args.rounds, len(fails)))

    # --- final status
    st = cmd("linstat")
    cmd("lindump 10")
    cmd("lindump 11")

    for ch in (10, 11):
        line = next((l for l in st.splitlines() if l.strip().startswith("%2d(" % ch)), None)
        if line is None:
            fails.append(("linstat", "LIN%d line missing" % ch))
            log("RESULT: FAIL (linstat LIN%d missing)" % ch)
            continue
        m = re.search(r"\|\s*(\d+)/(\d+)/(\d+)/(\d+)\s*\|\s*(\d+)/(\d+)\s*\|\s*"
                      r"(\d+)/(\d+)/(\d+)/(\d+)\s*\|.*id=0x([0-9A-Fa-f]+) len=(\d+) (\S+)",
                      line)
        if not m:
            fails.append(("linstat", line))
            log("RESULT: FAIL (linstat LIN%d parse: %s)" % (ch, line))
            continue
        hdr_e, resp_e = int(m.group(5)), int(m.group(6))
        par, ck, to, fe = (int(m.group(7)), int(m.group(8)),
                           int(m.group(9)), int(m.group(10)))
        last_ok = m.group(13) == "ok"
        checks += 1
        if hdr_e or resp_e or par or ck or to or fe or not last_ok:
            fails.append(("linstat LIN%d" % ch,
                          "hdrE=%d respE=%d par=%d ck=%d to=%d fe=%d lastOk=%s"
                          % (hdr_e, resp_e, par, ck, to, fe, last_ok)))
            log("RESULT: FAIL (LIN%d errors hdrE=%d respE=%d par=%d ck=%d to=%d fe=%d lastOk=%s)"
                % (ch, hdr_e, resp_e, par, ck, to, fe, last_ok))
        else:
            log("RESULT: PASS (LIN%d error counters all zero, last frame ok)" % ch)

    b.close()
    log("-" * 72)
    log("SUMMARY: checks=%d failures=%d -> %s" % (checks, len(fails),
                                                   "PASS" if not fails else "FAIL"))
    for c, o in fails[:20]:
        log("FAILED: %s\n%s" % (c, o))
    log("LOG: %s" % path)
    logf.close()
    return 0 if not fails else 1


if __name__ == "__main__":
    sys.exit(main())
