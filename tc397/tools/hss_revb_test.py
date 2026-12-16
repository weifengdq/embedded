#!/usr/bin/env python3
"""TC397 rev B HSS verification over the debug UART (tc397_hss firmware).

Runs the on-target 'hss test' matrix for both WSTD6020AN devices:
  U30 (dev 0): HSS0=1K  (P34.3/P34.4/P33.14/P33.15), IS -> AN14
  U31 (dev 1): HSS2=333R/HSS3=250R (P33.2/P33.3/P32.4/P23.0), IS -> AN15
plus off-state/baseline reads (hss sense) and the per-channel 'hss diag'
short-pulse point tests, then AllOff.

This script talks to /dev/ttyACM0 directly, so it must be run under the
bench lock, e.g.:
    flock /tmp/tc397_bench.lock python3 /home/z/temp/embedded/tc397/tools/hss_revb_test.py
or from the local Windows host via:
    python scripts/rb.py lock 'cd /home/z/temp/embedded/tc397 && python3 tools/hss_revb_test.py'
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
DEFAULT_LOG_DIR = os.path.join(
    os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "temp")
OUT_CH = {(0, 0): 0, (0, 1): 1, (1, 0): 2, (1, 1): 3}
LOAD_OHM = {(0, 0): 1000.0, (0, 1): 500.0, (1, 0): 333.0, (1, 1): 250.0}


class Board:
    def __init__(self, port, baud, boot=0.0):
        self.port = port
        self.ser = serial.Serial(port, baud, bytesize=8, parity="N", stopbits=1,
                                 timeout=0.1, xonxoff=False, rtscts=False,
                                 dsrdtr=False, exclusive=True)
        self.ser.reset_input_buffer()
        self.ser.reset_output_buffer()
        self.text = []
        time.sleep(0.2)
        if boot > 0:
            buf = self._read_until(PROMPT, boot)
            self.text.append("=== BOOT ===\n" + buf.decode("utf-8", "replace"))
        # Sync on the prompt with an empty command.
        self.cmd("", timeout=2.0)

    def _read_until(self, pat, timeout):
        buf = b""
        deadline = time.time() + timeout
        while time.time() < deadline:
            n = self.ser.in_waiting
            if n:
                buf += self.ser.read(n)
                if buf.rstrip().endswith(pat):
                    time.sleep(0.05)
                    buf += self.ser.read(self.ser.in_waiting)
                    break
            else:
                time.sleep(0.015)
        return buf

    def cmd(self, line, timeout=15.0):
        self.ser.write((line + "\r\n").encode())
        buf = self._read_until(PROMPT, timeout)
        out = buf.decode("utf-8", "replace")
        self.text.append(">>> " + line + "\n" + out)
        return out

    def close(self):
        self.ser.close()

    def reset_and_capture_boot(self, timeout=15.0, marker=b"HSS ready"):
        """Issue the firmware 'reset' shell command and capture the boot log."""
        self.ser.reset_input_buffer()
        self.ser.write(b"reset\r\n")
        buf = b""
        end = time.time() + timeout
        last_tx = time.time()
        while time.time() < end:
            n = self.ser.in_waiting
            if n:
                buf += self.ser.read(n)
            if (not marker or marker in buf) and buf.rstrip().endswith(PROMPT):
                time.sleep(0.05)
                buf += self.ser.read(self.ser.in_waiting)
                break
            if time.time() - last_tx > 1.5:
                self.ser.write(b"\r\n")
                last_tx = time.time()
            time.sleep(0.01)
        self.text.append(">>> reset (boot capture)\n" + buf.decode("utf-8", "replace"))
        return buf.decode("utf-8", "replace")


RESULT_RE = re.compile(
    r"RESULT\s+(\S+)\s+(P\d+\.\d+)\s+HSS(\d)/(\d+)R\s+"
    r"delta=\s*([-0-9.]+)\s*raw\s+Iout=\s*([-0-9.]+)mA\s+"
    r"exp=\s*([-0-9.]+)mA\s+(PASS|MARGINAL|FAIL)")
SUM_PINS_RE = re.compile(
    r"SUMMARY:\s*(\d+)/8 control pins PASS\s*\((\d+) MARGINAL,\s*(\d+) FAIL\)")
SUM_OUTS_RE = re.compile(r"SUMMARY:\s*(\d+)/4 outputs PASS")
VBAT_RE = re.compile(r"VBAT:.*ext=\s*([0-9.]+)V")
DIAG_AN_RE = re.compile(
    r"IS: AN(\d+) raw=\s*([0-9.]+) pin=\s*([0-9.]+)V ext=\s*([0-9.]+)V")
DIAG_A_RE = re.compile(r"A\(ext=Vis\): Iis=\s*([0-9.]+)mA Iout=\s*([0-9.]+)/")
SENSE_RAW_RE = re.compile(r"IS: AN\d+ raw=\s*([0-9.]+) pin=\s*([0-9.]+)V ext=\s*([0-9.]+)V")
CASE_RE = re.compile(r"case ([A-F]):.*raw=\s*([0-9.]+)")
# One raw LSB on AN14/AN15 in hypothesis-A units (K0=1560):
# (5/4096 V) * (50/3) / 1K * 1560 = 31.738 mA per raw LSB.
MA_PER_RAW = (5.0 / 4096.0) * (50.0 / 3.0) / 1000.0 * 1560.0 * 1000.0


def parse_test_output(out):
    results = []
    for m in RESULT_RE.finditer(out):
        results.append({
            "name": m.group(1),
            "pin": m.group(2),
            "out": int(m.group(3)),
            "ohm": int(m.group(4)),
            "delta": float(m.group(5)),
            "iout": float(m.group(6)),
            "exp": float(m.group(7)),
            "verdict": m.group(8),
        })
    mp = SUM_PINS_RE.search(out)
    mo = SUM_OUTS_RE.search(out)
    cases = [float(m.group(2)) for m in CASE_RE.finditer(out)]
    return {
        "results": results,
        "pins": (int(mp.group(1)), int(mp.group(2)), int(mp.group(3))) if mp else None,
        "outputs": int(mo.group(1)) if mo else None,
        "cases": cases,
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="/dev/ttyACM0")
    ap.add_argument("--baud", type=int, default=921600)
    ap.add_argument("--avg", type=int, default=256, help="ADC samples per test case (4..512)")
    ap.add_argument("--repeats", type=int, default=3, help="independent hss test runs")
    ap.add_argument("--boot", type=float, default=0.0, help="capture boot output for N sec first")
    ap.add_argument("--reset-boot", action="store_true",
                    help="send 'reset' and capture the boot log before testing")
    ap.add_argument("--boot-timeout", type=float, default=15.0)
    ap.add_argument("--no-test", action="store_true", help="baseline status/regs/adc only")
    ap.add_argument("--skip-diag", action="store_true", help="skip per-channel hss diag")
    ap.add_argument("--log", default="", help="log file path (default temp/revb_hss_<ts>.log)")
    args = ap.parse_args()

    log_path = args.log or os.path.join(
        DEFAULT_LOG_DIR, "revb_hss_" +
        datetime.datetime.now().strftime("%Y%m%d_%H%M%S") + ".log")
    os.makedirs(os.path.dirname(log_path), exist_ok=True)

    b = Board(args.port, args.baud, args.boot)
    test_outs = []
    diag_outs = {}
    base_sense = {}
    boot_text = ""
    base_hss = ""
    summary_lines = []
    ok = True
    fw_ok = True
    try:
        if args.reset_boot:
            boot_text = b.reset_and_capture_boot(args.boot_timeout)
        b.cmd("version", 5)
        base_hss = b.cmd("hss", 15)
        b.cmd("hss regs", 10)
        b.cmd("adc 10", 10)
        b.cmd("adc 14", 10)
        b.cmd("adc 15", 10)
        fw_ok = ("HSS rev B" in base_hss)
        if not fw_ok:
            summary_lines.append("ERROR: target did not answer 'hss' as tc397_hss rev B firmware")
        if not args.no_test and fw_ok:
            # Off-state / baseline comparison: DEN=0 vs DEN=1 (outputs off),
            # and DEN=0 with an output ON (IS must stay Hi-Z / baseline).
            b.cmd("hss offall", 5)
            base_sense["u30_den0_off"] = b.cmd("hss sense 0 256", 15)
            base_sense["u31_den0_off"] = b.cmd("hss sense 1 256", 15)
            b.cmd("hss den 0 1", 5)
            b.cmd("hss dsel 0 0", 5)
            base_sense["u30_den1_off"] = b.cmd("hss sense 0 256", 15)
            b.cmd("hss den 1 1", 5)
            b.cmd("hss dsel 1 0", 5)
            base_sense["u31_den1_off"] = b.cmd("hss sense 1 256", 15)
            b.cmd("hss offall", 5)
            b.cmd("hss on 0 0", 5)
            base_sense["u30_den0_ch0on"] = b.cmd("hss sense 0 256", 15)
            b.cmd("hss offall", 5)
            b.cmd("hss on 1 1", 5)
            base_sense["u31_den0_ch1on"] = b.cmd("hss sense 1 256", 15)
            b.cmd("hss offall", 5)
            for _ in range(args.repeats):
                test_outs.append(b.cmd("hss test %d" % args.avg, 60))
            if not args.skip_diag:
                for dev, ch in ((0, 0), (0, 1), (1, 0), (1, 1)):
                    diag_outs[(dev, ch)] = b.cmd("hss diag %d %d" % (dev, ch), 15)
            b.cmd("hss offall", 5)
            b.cmd("hss", 15)
    finally:
        b.close()

    log_text = "\n".join(b.text)

    if args.reset_boot:
        boot_ok = ("HSS ready" in boot_text) and ("HSS init (rev B" in boot_text)
        ok = ok and boot_ok
        summary_lines.append("BOOT capture: %s" % ("OK" if boot_ok else "FAIL"))
    if "HSS rev B" not in base_hss:
        ok = False

    if not args.no_test and fw_ok:
        all_parsed = []
        anomalies = []
        for idx, out in enumerate(test_outs, 1):
            p = parse_test_output(out)
            all_parsed.append(p)
            results, pins, outputs = p["results"], p["pins"], p["outputs"]
            run_ok = (len(results) == 8 and pins == (8, 0, 0) and outputs == 4)
            ok = ok and run_ok
            summary_lines.append(
                "RUN %d: results=%d pins=%s outputs=%s -> %s" % (
                    idx, len(results), pins, outputs, "OK" if run_ok else "FAIL"))
            for r in results:
                summary_lines.append(
                    "  %-8s %-6s HSS%d/%dR delta=%6.2f raw Iout=%5.1fmA exp=%5.1fmA %s" % (
                        r["name"], r["pin"], r["out"], r["ohm"], r["delta"],
                        r["iout"], r["exp"], r["verdict"]))
                if r["exp"] > 0 and (r["iout"] / r["exp"] < 0.7 or
                                      r["iout"] / r["exp"] > 1.5):
                    tag = "%s ratio=%.2fx" % (r["name"], r["iout"] / r["exp"])
                    if tag not in anomalies:
                        anomalies.append(tag)

        vbat = None
        for out in test_outs:
            m = VBAT_RE.search(out)
            if m:
                vbat = float(m.group(1))
                break
        summary_lines.append("VBAT ext: %s V" % ("%.3f" % vbat if vbat is not None else "unknown"))

        def sense_raw(key):
            m = SENSE_RAW_RE.search(base_sense.get(key, ""))
            return float(m.group(1)) if m else None

        def fmtv(v):
            return ("%.2f" % v) if v is not None else "n/a"

        b30 = [sense_raw(k) for k in ("u30_den0_off", "u30_den1_off", "u30_den0_ch0on")]
        b31 = [sense_raw(k) for k in ("u31_den0_off", "u31_den1_off", "u31_den0_ch1on")]
        summary_lines.append(
            "BASELINE AN14: DEN=0 off=%s raw, DEN=1 ch0off=%s raw, DEN=0+IN0=1(IS Hi-Z)=%s raw" %
            (fmtv(b30[0]), fmtv(b30[1]), fmtv(b30[2])))
        summary_lines.append(
            "BASELINE AN15: DEN=0 off=%s raw, DEN=1 ch1off=%s raw, DEN=0+IN1=1(IS Hi-Z)=%s raw" %
            (fmtv(b31[0]), fmtv(b31[1]), fmtv(b31[2])))

        cases0 = all_parsed[0]["cases"] if all_parsed else []

        def baseline_for(dev):
            idx = 0 if dev == 0 else 6
            if len(cases0) >= idx + 6:
                return (cases0[idx] + cases0[idx + 5]) / 2.0  # avg(case A, case F)
            return 0.0

        if diag_outs:
            summary_lines.append(
                "Per-channel diag (short pulse, AllOff after each; delta = raw - matrix off baseline):")
            for dev, ch in ((0, 0), (0, 1), (1, 0), (1, 1)):
                out = diag_outs[(dev, ch)]
                an_m = DIAG_AN_RE.search(out)
                a_m = DIAG_A_RE.search(out)
                off_ok = "AllOff after diag" in out
                out_idx = OUT_CH[(dev, ch)]
                ohm = LOAD_OHM[(dev, ch)]
                if an_m and a_m:
                    raw_abs = float(an_m.group(2))
                    bl = baseline_for(dev)
                    delta = raw_abs - bl
                    iout = delta * MA_PER_RAW
                    exp = (vbat / ohm * 1000.0) if vbat else 0.0
                    exp_delta = (exp / MA_PER_RAW) if exp else 0.0
                    pass_th = max(0.15, 0.25 * exp_delta)
                    ch_ok = off_ok and (delta >= pass_th)
                    ratio = (iout / exp) if exp else 0.0
                    anom = (exp > 0 and (ratio < 0.7 or ratio > 1.5))
                    ok = ok and ch_ok
                    summary_lines.append(
                        "  HSS%d (U%d ch%d, %dR): AN%s raw_abs=%.2f baseline=%.2f delta=%.2f "
                        "Iout=%.1fmA exp=%.1fmA ratio=%.2fx off=%s -> %s%s" % (
                            out_idx, 30 + dev, ch, int(ohm), an_m.group(1), raw_abs,
                            bl, delta, iout, exp, ratio, off_ok,
                            "OK" if ch_ok else "FAIL", " ANOMALY" if anom else ""))
                else:
                    ok = False
                    summary_lines.append("  HSS%d (U%d ch%d): parse FAIL" % (
                        out_idx, 30 + dev, ch))

        if anomalies:
            summary_lines.append(
                "NOTE: Iout/expected outside 0.7..1.5x: %s -- measurement anomaly, "
                "see README/agent_hss.md (do not treat Iout as calibrated)" % "; ".join(anomalies))

    summary_lines.append("OVERALL: %s" % ("PASS" if ok else "FAIL"))
    with open(log_path, "w") as f:
        f.write(log_text)
        f.write("\n" + "=" * 60 + "\n" + "\n".join(summary_lines) + "\n")
    print(log_text)
    print("=" * 60)
    print("\n".join(summary_lines))
    print("log:", log_path)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
