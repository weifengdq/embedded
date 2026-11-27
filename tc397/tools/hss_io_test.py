#!/usr/bin/env python3
"""HSS0 fly-wire IO verification for tc397_hss (2026-11-27 rework).

Drives the on-target 'hss test' matrix over the debug UART and records the log.

Target wiring under test (HSS0 / U30 WSTD6020AN):
    HSS0_IN0  = P34.3
    HSS0_DEN  = P34.4
    HSS0_DSEL = P33.14
    HSS0_IN1  = P33.15
Loads: 500 ohm from each HSS0 output to GND, VBAT ~26 V -> ~52 mA per channel.
Sense: HSS0_IS -> 1K to GND -> AN14 (EVADC G1CH6).

Usage:
    python3 tools/hss_io_test.py                 # full run, avg=32
    python3 tools/hss_io_test.py --avg 64
    python3 tools/hss_io_test.py --no-test       # only status/regs/ADC dump
"""
import argparse
import datetime
import os
import re
import sys
import time

try:
    import serial
except ImportError:
    sys.stderr.write("pyserial missing: pip3 install pyserial\n")
    sys.exit(2)

PROMPT = b"letter:/$"
DEFAULT_LOG_DIR = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "temp")


class Board:
    def __init__(self, port, baud):
        self.ser = serial.Serial(port, baud, bytesize=8, parity="N", stopbits=1,
                                 timeout=0.1, xonxoff=False, rtscts=False, dsrdtr=False)
        self.ser.reset_input_buffer()
        self.ser.reset_output_buffer()
        self.text = []
        time.sleep(0.2)
        # One empty command to sync on the prompt.
        self.cmd("", timeout=2.0)

    def cmd(self, line, timeout=15.0):
        self.ser.write((line + "\r\n").encode())
        buf = b""
        deadline = time.time() + timeout
        while time.time() < deadline:
            n = self.ser.in_waiting
            if n:
                buf += self.ser.read(n)
                if buf.rstrip().endswith(PROMPT):
                    # drain a little more (prompt may be followed by nothing)
                    time.sleep(0.05)
                    buf += self.ser.read(self.ser.in_waiting)
                    break
            else:
                time.sleep(0.02)
        out = buf.decode("utf-8", "replace")
        self.text.append(">>> " + line + "\n" + out)
        return out

    def close(self):
        self.ser.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="/dev/ttyACM0")
    ap.add_argument("--baud", type=int, default=921600)
    ap.add_argument("--avg", type=int, default=32, help="ADC samples per test case")
    ap.add_argument("--no-test", action="store_true", help="skip the hss test matrix")
    ap.add_argument("--log", default="", help="log file path (default temp/hss_io_test_<ts>.log)")
    args = ap.parse_args()

    log_path = args.log or os.path.join(
        DEFAULT_LOG_DIR, "hss_io_test_" + datetime.datetime.now().strftime("%Y%m%d_%H%M%S") + ".log")
    os.makedirs(os.path.dirname(log_path), exist_ok=True)

    b = Board(args.port, args.baud)
    try:
        b.cmd("version", 5)
        b.cmd("hss", 15)
        b.cmd("hss regs", 10)
        b.cmd("adc 10", 10)
        b.cmd("adc 14", 10)
        b.cmd("adc 15", 10)
        if not args.no_test:
            b.cmd("hss test %d" % args.avg, 30)
            b.cmd("hss", 15)
            b.cmd("hss offall", 5)
    finally:
        b.close()

    text = "\n".join(b.text)
    with open(log_path, "w") as f:
        f.write(text)
    print(text)
    print("=" * 60)
    print("log:", log_path)

    if args.no_test:
        return 0
    m = re.search(r"SUMMARY:\s*(\d+)/4 HSS0 control pins PASS", text)
    if not m:
        print("FAIL: no SUMMARY line found in target output")
        return 1
    passed = int(m.group(1))
    print("RESULT: %d/4 pins PASS" % passed)
    return 0 if passed == 4 else 1


if __name__ == "__main__":
    sys.exit(main())