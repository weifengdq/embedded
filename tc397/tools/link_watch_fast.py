#!/usr/bin/env python3
"""
Fast YT8011AN link-event watcher (no firmware change required).

Polls the PHY interrupt-status register MII 0x13 (read-clear) every ~30 ms.
Bit 11 (0x0800) = link_fail, bit 10 (0x0400) = link_success.  This catches a
link drop even when it recovers before a 1 s `link` poll.  On an event it
immediately snapshots the state that distinguishes the possible causes:

  ext 0x3009  state_power  (0x228 normal / 0x9xx sleep / 0x3xx safety-OT)
  ext 0x9086  link-loss counter
  ext 0x9081  link training time
  ext 0x3070/71/72/73  MSE / worst-case MSE / peak MSE
  ext 0x3074  SQI
  phyr 0x17   over-temp / link-change (read-clear)
  phyr 0x01   BMSR
  temp        TC397 DTS

It also keeps an iperf2 TCP load running (unless --no-iperf).

Usage:
  python3 tools/link_watch_fast.py --duration 900
"""

import argparse
import os
import re
import subprocess
import threading
import time
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from link_stress import Board, parse_hex, parse_ext, pc_counters, Logger  # noqa: E402


def iperf_loop(args, log, stop):
    n = 0
    while not stop.is_set():
        n += 1
        cmd = ["iperf", "-c", args.target, "-p", str(args.port), "-t", "60",
               "-w", args.window]
        log.log("iperf run %d" % n)
        try:
            p = subprocess.run(cmd, capture_output=True, text=True, timeout=90)
            tail = "\n".join((p.stdout + p.stderr).strip().splitlines()[-3:])
            log.log("iperf run %d: %s" % (n, tail.replace("\n", " | ")))
        except Exception as e:
            log.log("iperf run %d error %s" % (n, e))
            return


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--serial", default="/dev/ttyACM0")
    ap.add_argument("--baud", type=int, default=921600)
    ap.add_argument("--target", default="192.168.0.100")
    ap.add_argument("--port", type=int, default=5001)
    ap.add_argument("--window", default="256K")
    ap.add_argument("--ifname", default="enp6s0")
    ap.add_argument("--duration", type=int, default=900)
    ap.add_argument("--no-iperf", action="store_true")
    ap.add_argument("--logdir", default=os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                                      "..", "stress_logs"))
    args = ap.parse_args()

    os.makedirs(args.logdir, exist_ok=True)
    stamp = time.strftime("%Y%m%d_%H%M%S")
    path = os.path.join(args.logdir, "fast_watch_%s.log" % stamp)
    log = Logger(path)
    log.log("START fast watch duration=%s log=%s" % (args.duration, path))

    b = Board(args.serial, args.baud)
    log.block("boot", b.cmd("link") + b.cmd("ext 0x3009") + b.cmd("ext 0x9086"))

    stop = threading.Event()
    if not args.no_iperf:
        threading.Thread(target=iperf_loop, args=(args, log, stop), daemon=True).start()

    base_carrier, base_crc, _, _ = pc_counters(args.ifname)
    prev_carrier, prev_crc = base_carrier, base_crc
    last_summary = 0.0
    events = 0
    t0 = time.time()
    i = 0

    try:
        while time.time() - t0 < args.duration:
            i += 1
            raw13 = b.cmd("phyr 0x13", 2.0)
            r13 = parse_hex(raw13, r"MII 0x13 = 0x([0-9A-Fa-f]+)")
            bmsr = None
            if (i % 10) == 0:
                bmsr = parse_hex(b.cmd("phyr 0x01", 2.0), r"MII 0x01 = 0x([0-9A-Fa-f]+)")

            ev = []
            if r13 is not None and (r13 & 0x0800):
                ev.append("link_fail(0x%04X)" % r13)
            if r13 is not None and (r13 & 0x0400):
                ev.append("link_success(0x%04X)" % r13)
            if bmsr is not None and not (bmsr & 0x4):
                ev.append("BMSR down 0x%04X" % bmsr)

            if ev:
                events += 1
                # snapshot in the order that preserves read-clear bits
                parts = []
                for c in ["phyr 0x17", "phyr 0x01", "ext 0x3009", "ext 0x3008",
                          "ext 0x9086", "ext 0x9081", "ext 0x9082", "ext 0x9083",
                          "ext 0x3070", "ext 0x3071", "ext 0x3072", "ext 0x3073",
                          "ext 0x3074", "ext 0x9090", "temp", "link", "geth", "ethstat"]:
                    parts.append("### " + c + "\n" + b.cmd(c, 3.0))
                log.log("EVENT %d: %s" % (events, " ; ".join(ev)))
                log.block("EVENT %d snapshot" % events, "\n".join(parts))

            now = time.time()
            if now - last_summary >= 5.0:
                last_summary = now
                state = parse_ext(b.cmd("ext 0x3009", 2.0), 0x3009)
                ll = parse_ext(b.cmd("ext 0x9086", 2.0), 0x9086)
                sqi = parse_ext(b.cmd("ext 0x3074", 2.0), 0x3074)
                mse = parse_ext(b.cmd("ext 0x3070", 2.0), 0x3070)
                wc1 = parse_ext(b.cmd("ext 0x3071", 2.0), 0x3071)
                wc3 = parse_ext(b.cmd("ext 0x3073", 2.0), 0x3073)
                tmo = b.cmd("temp", 2.0)
                tm = re.search(r"([-+]?\d+\.\d+)\s*C", tmo)
                temp = float(tm.group(1)) if tm else float("nan")
                carrier, crc, _, _ = pc_counters(args.ifname)
                log.log("summary t=%.0fs events=%d state=%s ll=%s sqi=%s mse=%s wc=%s/%s "
                        "temp=%.1f bmsr=%s pc[carr=%d crc=%d]" %
                        (now - t0, events, hex(state) if state is not None else "?",
                         ll, sqi, hex(mse) if mse is not None else "?",
                         hex(wc1) if wc1 is not None else "?",
                         hex(wc3) if wc3 is not None else "?", temp,
                         hex(bmsr) if bmsr is not None else "?",
                         carrier, crc))
                prev_carrier, prev_crc = carrier, crc

            time.sleep(0.02)
    except KeyboardInterrupt:
        log.log("interrupted")
    finally:
        stop.set()
        log.log("END events=%d log=%s" % (events, path))
        b.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
