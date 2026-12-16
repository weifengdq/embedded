#!/usr/bin/env python3
"""
TC397 + YT8011AN link-down stress harness.

Keeps a TCP load running (iperf2 against the board's lwiperf server) while
polling the board over its 921600 shell for:
  - MII BMSR (link bit, latched-low, so a drop between polls is visible)
  - EXT 0x9086[5:0]  PHY link-loss counter (the PHY's own truth)
  - EXT 0x3074 SQI, EXT 0x3070 MSE, TC397 DTS temperature

When link drops (or the PHY link-loss counter increments) it immediately
dumps the registers that matter for root-causing the drop:
  phy, ext 0x9086/0x9081/0x9090/0x3070/0x3074,
  mmd 3 0x902 (PCS), mmd 1 0x901 (PMA), mmd 3 0x901 (LPI),
  geth, ethstat, link, temp

Everything is timestamped and written to a log directory, including the PC
NIC's carrier_changes / rx_crc_errors deltas.

Usage:
  python3 tools/link_stress.py --duration 3600
  python3 tools/link_stress.py --duration 600 --no-iperf
"""

import argparse
import os
import re
import subprocess
import sys
import threading
import time

import serial

PROMPT = b"letter:/$"
HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_LOG = os.path.join(HERE, "..", "stress_logs")


class Board:
    def __init__(self, port, baud):
        self.ser = serial.Serial(port, baud, timeout=0.05)
        time.sleep(0.3)
        self._drain()

    def _drain(self, quiet=0.05, maxt=0.5):
        t0 = time.time()
        last = t0
        while time.time() - t0 < maxt:
            n = self.ser.in_waiting
            if n:
                self.ser.read(n)
                last = time.time()
            elif time.time() - last > quiet:
                break
            else:
                time.sleep(0.005)

    def cmd(self, c, timeout=5.0):
        """Send one shell command and wait for its final 'Return:' + prompt.

        The shell can be delayed by line-rate iperf; waiting for the end marker
        (instead of a fixed sleep) keeps commands from interleaving.
        """
        self._drain()
        self.ser.reset_input_buffer()
        self.ser.write((c + "\r\n").encode())
        buf = b""
        t0 = time.time()
        got_ret = False
        while time.time() - t0 < timeout:
            n = self.ser.in_waiting
            if n:
                buf += self.ser.read(n)
                if b"Return:" in buf:
                    got_ret = True
                if got_ret and PROMPT in buf[buf.rfind(b"Return:"):]:
                    break
            else:
                time.sleep(0.005)
        return buf.decode(errors="replace")

    def close(self):
        self.ser.close()



def parse_hex(text, pattern):
    m = re.findall(pattern, text)
    return int(m[-1], 16) if m else None


def parse_ext(text, reg):
    return parse_hex(text, r"EXT 0x%04X = 0x([0-9A-Fa-f]+)" % reg)


def pick(counters, name):
    m = re.search(r"^\s*%s:\s*(\d+)" % re.escape(name), counters, re.M)
    return int(m.group(1)) if m else 0


def pc_counters(ifname):
    try:
        carrier = int(open(f"/sys/class/net/{ifname}/carrier_changes").read().strip())
    except OSError:
        carrier = -1
    try:
        out = subprocess.check_output(["ethtool", "-S", ifname], text=True,
                                      stderr=subprocess.DEVNULL)
        rx_crc = pick(out, "rx_crc_errors")
        rx_err = pick(out, "rx_errors")
        tx_err = pick(out, "tx_errors")
    except Exception:
        rx_crc = rx_err = tx_err = 0
    return carrier, rx_crc, rx_err, tx_err


class Logger:
    def __init__(self, path):
        self.f = open(path, "a", buffering=1)
        self.lock = threading.Lock()

    def log(self, msg):
        line = "%s %s" % (time.strftime("%Y-%m-%d %H:%M:%S"), msg)
        with self.lock:
            self.f.write(line + "\n")
            print(line, flush=True)

    def block(self, tag, text):
        with self.lock:
            self.f.write("----- %s @ %s -----\n" % (tag, time.strftime("%Y-%m-%d %H:%M:%S")))
            self.f.write(text)
            if not text.endswith("\n"):
                self.f.write("\n")
            print("----- %s -----" % tag, flush=True)
            print(text[-4000:], flush=True)


def iperf_loop(args, log, stop):
    n = 0
    while not stop.is_set():
        n += 1
        cmd = ["iperf", "-c", args.target, "-p", str(args.port), "-t", "60",
               "-w", args.window]
        log.log("iperf run %d: %s" % (n, " ".join(cmd)))
        try:
            p = subprocess.run(cmd, capture_output=True, text=True, timeout=90)
            out = p.stdout + p.stderr
            tail = "\n".join(out.strip().splitlines()[-4:])
            log.log("iperf run %d done: %s" % (n, tail.replace("\n", " | ")))
        except subprocess.TimeoutExpired:
            log.log("iperf run %d TIMEOUT" % n)
        except FileNotFoundError:
            log.log("iperf not found")
            return


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--serial", default="/dev/ttyACM0")
    ap.add_argument("--baud", type=int, default=921600)
    ap.add_argument("--target", default="192.168.0.100")
    ap.add_argument("--port", type=int, default=5001)
    ap.add_argument("--window", default="256K")
    ap.add_argument("--ifname", default="enp6s0")
    ap.add_argument("--duration", type=int, default=1800, help="seconds, 0 = forever")
    ap.add_argument("--no-iperf", action="store_true")
    ap.add_argument("--dump-every", type=int, default=30, help="periodic summary seconds")
    ap.add_argument("--logdir", default=DEFAULT_LOG)
    args = ap.parse_args()

    os.makedirs(args.logdir, exist_ok=True)
    stamp = time.strftime("%Y%m%d_%H%M%S")
    path = os.path.join(args.logdir, "link_stress_%s.log" % stamp)
    log = Logger(path)
    log.log("START port=%s target=%s ifname=%s duration=%s iperf=%s log=%s" %
            (args.serial, args.target, args.ifname, args.duration, not args.no_iperf, path))

    try:
        board = Board(args.serial, args.baud)
    except Exception as e:
        log.log("ERROR opening %s: %s" % (args.serial, e))
        return 2

    log.block("boot/version", board.cmd("ver", 2.0) + board.cmd("uptime") + board.cmd("link"))

    stop = threading.Event()
    if not args.no_iperf:
        th = threading.Thread(target=iperf_loop, args=(args, log, stop), daemon=True)
        th.start()

    # baseline
    base_carrier, base_crc, base_rxerr, base_txerr = pc_counters(args.ifname)
    base_ll = None
    base_sqi = None
    last_down = False
    last_dump = 0.0
    t_start = time.time()
    prev = (base_carrier, base_crc, base_rxerr)
    log.log("PC base: carrier_changes=%d rx_crc=%d rx_err=%d tx_err=%d" %
            (base_carrier, base_crc, base_rxerr, base_txerr))

    try:
        while True:
            now = time.time()
            if args.duration and (now - t_start) >= args.duration:
                break

            out = board.cmd("link")
            bmsr = parse_hex(out, r"BMSR=0x([0-9A-Fa-f]+)")
            spec = parse_hex(out, r"SPEC=0x([0-9A-Fa-f]+)")
            if bmsr is None:
                out = board.cmd("link")
                bmsr = parse_hex(out, r"BMSR=0x([0-9A-Fa-f]+)")
                spec = parse_hex(out, r"SPEC=0x([0-9A-Fa-f]+)")
            up = None if bmsr is None else bool(bmsr & 0x4)
            ll = parse_ext(board.cmd("ext 0x9086"), 0x9086)
            state = parse_ext(board.cmd("ext 0x3009"), 0x3009)
            sqi = parse_ext(board.cmd("ext 0x3074"), 0x3074)
            mse = parse_ext(board.cmd("ext 0x3070"), 0x3070)
            wc1 = parse_ext(board.cmd("ext 0x3071"), 0x3071)
            wc3 = parse_ext(board.cmd("ext 0x3073"), 0x3073)
            temp_o = board.cmd("temp")
            tm = re.search(r"([-+]?\d+\.\d+)\s*C", temp_o)
            temp = float(tm.group(1)) if tm else float("nan")

            carrier, crc, rxerr, txerr = pc_counters(args.ifname)
            dcarrier = carrier - prev[0]
            dcrc = crc - prev[1]
            prev = (carrier, crc, rxerr)

            if base_ll is None:
                base_ll = ll
            if base_sqi is None:
                base_sqi = sqi

            event = []
            if up is False:
                event.append("LINK DOWN")
            elif up is None:
                log.log("WARN: link status parse failed")
            if ll is not None and ll != base_ll:
                event.append("PHY linkloss %s->%s" % (base_ll, ll))
                base_ll = ll
            if dcarrier:
                event.append("PC carrier_changes +%d" % dcarrier)
            if dcrc:
                event.append("PC rx_crc +%d" % dcrc)
            if state is not None and (state & 0xF00) != 0x200:
                event.append("PHY state=0x%04X (not normal)" % state)

            log.log("poll up=%d bmsr=%s spec=%s state=%s ll=%s sqi=%s mse=%s wc=%s/%s temp=%.1f "
                    "pc[carr=%d crc=%d]" %
                    (1 if up else 0, hex(bmsr) if bmsr is not None else "?",
                     hex(spec) if spec is not None else "?",
                     hex(state) if state is not None else "?",
                     ll, sqi, hex(mse) if mse is not None else "?",
                     hex(wc1) if wc1 is not None else "?",
                     hex(wc3) if wc3 is not None else "?", temp,
                     carrier, crc))

            if event:
                log.log("EVENT: " + " ; ".join(event))
                stamps = []
                for c in ["phyr 0x13", "phyr 0x17", "link", "ext 0x3009",
                          "ext 0x3008", "ext 0x9086", "ext 0x9081",
                          "ext 0x9082", "ext 0x9083", "ext 0x9086",
                          "ext 0x9090", "ext 0x9091", "ext 0x9092",
                          "ext 0x9094", "ext 0x909c",
                          "ext 0x3070", "ext 0x3071", "ext 0x3072",
                          "ext 0x3073", "ext 0x3074",
                          "mmd 3 0x902", "mmd 1 0x901",
                          "mmd 3 0x901", "geth", "ethstat", "temp", "phy"]:
                    stamps.append("### " + c + "\n" + board.cmd(c, 2.0))
                log.block("DUMP " + " ; ".join(event), "\n".join(stamps))
                last_dump = now

            if up is True and last_down:
                log.log("link is UP again")
            last_down = (up is False)

            time.sleep(0.5)
    except KeyboardInterrupt:
        log.log("interrupted")
    finally:
        stop.set()
        time.sleep(0.2)
        log.block("final stat", board.cmd("link") + board.cmd("ext 0x9086") +
                  board.cmd("ext 0x9081") + board.cmd("geth") + board.cmd("ethstat"))
        board.close()
        log.log("END log=%s" % path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
