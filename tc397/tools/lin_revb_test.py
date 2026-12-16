#!/usr/bin/env python3
"""TC397 rev B all-11 LIN validation + stress test.

Board: TC397 rev B (ChipID 0x8F239793), 3 x TLIN1024ARGYRQ1 (U16 LIN0-3,
U17 LIN4-7, U18 LIN8-11) with GND1/GND2 of all chips wired to GND.
Wiring (2026-12-16): bus A = LIN1,2,3 + DIP master LIN3; bus B = LIN4,5,6,7 +
DIP master LIN7; bus C = LIN8,9,10,11 + DIP master LIN11.
Firmware default roles: LIN3/LIN7/LIN11 master, others slave (matches DIP).

Checks:
  * flash + boot log / ChipID / initial linstat
  * lindomf on LIN1..11: each channel must be seen only by its own bus group
 * master->slave (linsend) and slave->master (linreq) for all 8 pairs
  * lindump on the receiving channel to verify ID/len/data/direction
  * payload lengths 1..8 for all pairs in both directions
  * enhanced checksum + classic checksum (0x3C master request / 0x3D slave
    response + explicit classic flag on a normal ID)
  * ID sweep 0x00..0x3B on one pair per bus (both directions), plus sampled
    boundary IDs on the remaining pairs
  * baud-rate spot checks at 4800/9600/19200
  * random stress rounds over all pairs/directions (default 20)
  * final linstat: zero error counters for every channel; restore default
    roles (3/7/11 master) and verify clean final state

Run under the bench lock (flash + all serial traffic):
  flock /tmp/tc397_bench.lock python3 tools/lin_revb_test.py --flash --rounds 20
or via local helper:
  python scripts/rb.py lock 'python3 /home/z/temp/embedded/tc397/tools/lin_revb_test.py --flash --rounds 20'
"""

import argparse
import os
import random
import re
import subprocess
import sys
import time

import serial

PROMPT = b"letter:/$"
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)            # /home/z/temp/embedded/tc397
PROJECT = os.path.join(ROOT, "tc397_lin_x11")
DEFAULT_LOGDIR = os.path.join(ROOT, "temp")

# rev B wiring: bus -> DIP master + members + expected lindomf rxMask
BUSES = [
    {"name": "A", "master": 3,  "members": [1, 2, 3],       "mask": 0x00E},
    {"name": "B", "master": 7,  "members": [4, 5, 6, 7],    "mask": 0x0F0},
    {"name": "C", "master": 11, "members": [8, 9, 10, 11],  "mask": 0xF00},
]
PAIRS = [(m, ch) for b in BUSES for m in [b["master"]] for ch in b["members"] if ch != m]
DEFAULT_MASTERS = (3, 7, 11)
CHIP_GROUPS = [("U16", [1, 2, 3]), ("U17", [4, 5, 6, 7]), ("U18", [8, 9, 10, 11])]
REVB_CHIPID = "0x8F239793"


class Logger:
    def __init__(self, path):
        self.path = path
        self.f = open(path, "a", buffering=1)

    def log(self, msg=""):
        print(msg, flush=True)
        self.f.write(str(msg) + "\n")
        self.f.flush()

    def block(self, tag, text):
        self.log("----- %s -----" % tag)
        self.log(text.rstrip("\r\n\r\n") if isinstance(text, str) else text.decode("utf-8", "replace").rstrip())
        self.log("----- end %s -----" % tag)

    def close(self):
        self.f.close()


class Board:
    """Minimal letter-shell console wrapper (same prompt/marker convention as
    tools/lin1011_test.py / tools/bench_console.py)."""

    def __init__(self, port, baud):
        self.ser = serial.Serial(port, baud, timeout=0.05, exclusive=True)
        self.ser.reset_input_buffer()
        self.ser.reset_output_buffer()
        self.last_timeout = False
        time.sleep(0.2)
        self._drain()

    def _drain(self, quiet=0.06, maxt=0.8):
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

    def read_until_prompt(self, timeout, initial=b""):
        buf = initial
        end = time.time() + timeout
        while time.time() < end:
            n = self.ser.in_waiting
            if n:
                buf += self.ser.read(n)
                if buf.rstrip().endswith(PROMPT):
                    time.sleep(0.03)
                    if self.ser.in_waiting:
                        buf += self.ser.read(self.ser.in_waiting)
                    return buf, True
            else:
                time.sleep(0.005)
        return buf, False

    def read_boot(self, timeout=10.0, marker=b"LIN 11ch init done"):
        """Collect boot output until marker is seen and the line goes quiet."""
        buf = b""
        end = time.time() + timeout
        last = time.time()
        while time.time() < end:
            n = self.ser.in_waiting
            if n:
                buf += self.ser.read(n)
                last = time.time()
            elif marker in buf and (time.time() - last) > 0.4:
                break
            else:
                time.sleep(0.01)
        return buf

    def sync(self, timeout=4.0):
        self._drain()
        self.ser.reset_input_buffer()
        self.ser.write(b"\r\n")
        buf, ok = self.read_until_prompt(timeout)
        return buf.decode("utf-8", "replace"), ok

    def raw_send(self, data):
        self.ser.write(data)

    def cmd(self, c, timeout=8.0):
        self._drain()
        self.ser.reset_input_buffer()
        self.ser.write((c + "\r\n").encode())
        buf = b""
        end = time.time() + timeout
        self.last_timeout = False
        while time.time() < end:
            n = self.ser.in_waiting
            if n:
                buf += self.ser.read(n)
                idx = buf.rfind(b"Return:")
                if idx >= 0 and PROMPT in buf[idx:]:
                    time.sleep(0.02)
                    if self.ser.in_waiting:
                        buf += self.ser.read(self.ser.in_waiting)
                    return buf.decode("utf-8", "replace")
            else:
                time.sleep(0.005)
        self.last_timeout = True
        out = buf.decode("utf-8", "replace") + "\n[BOARD_CMD_TIMEOUT after %.1fs]\n" % timeout
        # try to resync so subsequent commands still work
        try:
            self.ser.write(b"\r\n")
            _, ok = self.read_until_prompt(2.0)
            if not ok:
                out += "[RESYNC FAILED]\n"
        except Exception as e:  # noqa: BLE001
            out += "[RESYNC EXC %s]\n" % e
        return out

    def close(self):
        try:
            self.ser.close()
        except Exception:
            pass


# --------------------------- parsers ---------------------------

def parse_lindomf(text):
    m = re.search(r"lindomf LIN(\d+): txSelfLow=(\d) rxMask=0x([0-9A-Fa-f]+):\s*([01]+)", text)
    if not m:
        return None
    ch = int(m.group(1))
    selflow = int(m.group(2))
    mask = int(m.group(3), 16)
    bits = m.group(4)
    derived = 0
    for i, bit in enumerate(bits, start=1):
        if bit == "1":
            derived |= (1 << i)
    return {"ch": ch, "selflow": selflow, "mask": mask, "bits": bits, "derived": derived}


def parse_linstat(text):
    st = {"baud": None, "en": None, "ch": {}}
    m = re.search(r"baud=(\d+) bps EN: g0\(P02\.8\)=(\d) g1\(P00\.11\)=(\d) g2\(P00\.10\)=(\d)", text)
    if m:
        st["baud"] = int(m.group(1))
        st["en"] = (int(m.group(2)), int(m.group(3)), int(m.group(4)))
    pat = re.compile(
        r"^\s*(\d+)\(([MS-])\)\s*\|\s*(\d+)/(\d+)/(\d+)/(\d+)\s*\|\s*(\d+)/(\d+)\s*\|\s*"
        r"(\d+)/(\d+)/(\d+)/(\d+)\s*\|\s*id=0x([0-9A-Fa-f]+) len=(\d+) (\S+)")
    for line in text.splitlines():
        m = pat.match(line)
        if not m:
            continue
        ch = int(m.group(1))
        st["ch"][ch] = {
            "role": m.group(2),
            "txH": int(m.group(3)), "txR": int(m.group(4)),
            "rxH": int(m.group(5)), "rxR": int(m.group(6)),
            "hdrE": int(m.group(7)), "respE": int(m.group(8)),
            "par": int(m.group(9)), "ck": int(m.group(10)),
            "to": int(m.group(11)), "fe": int(m.group(12)),
            "lastId": int(m.group(13), 16), "lastLen": int(m.group(14)),
            "lastOk": m.group(15) == "ok",
        }
    return st


def parse_lindump(text, ch):
    pat = re.compile(
        r"\[(\d+)\]\s+LIN(\d+)([MS])\s+id=0x([0-9A-Fa-f]+)\s+pid=0x([0-9A-Fa-f]+)\s+"
        r"len=(\d+)\s+(enhanced|classic)\s+(mst->slv|slv->mst):\s*([0-9A-Fa-f ]*?)\s*\((ok|stale/never)\)")
    for line in text.splitlines():
        m = pat.search(line)
        if not m:
            continue
        if int(m.group(2)) != ch:
            continue
        raw = m.group(9).strip()
        data = [int(x, 16) for x in raw.split()] if raw else []
        return {
            "tick": int(m.group(1)), "ch": int(m.group(2)), "role": m.group(3),
            "id": int(m.group(4), 16), "pid": int(m.group(5), 16),
            "len": int(m.group(6)), "mode": m.group(7), "dir": m.group(8),
            "data": data, "ok": m.group(10) == "ok",
        }
    return None


def hexstr(data):
    return "".join("%02X" % b for b in data)


def datastr(data):
    return " ".join("%02X" % b for b in data)


# --------------------------- main test ---------------------------

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--serial", default="/dev/ttyACM0")
    ap.add_argument("--baud", type=int, default=921600)
    ap.add_argument("--rounds", type=int, default=20, help="random stress rounds (all 8 pairs x 2 dirs per round)")
    ap.add_argument("--logdir", default=DEFAULT_LOGDIR)
    ap.add_argument("--flash", action="store_true", help="run build.sh download inside this process before testing")
    ap.add_argument("--smoke", action="store_true", help="short run: boot + continuity + representative transactions")
    ap.add_argument("--skip-idscan", action="store_true")
    ap.add_argument("--skip-baud", action="store_true")
    ap.add_argument("--seed", type=int, default=20261216)
    args = ap.parse_args()

    os.makedirs(args.logdir, exist_ok=True)
    stamp = time.strftime("%Y%m%d_%H%M%S")
    log_path = os.path.join(args.logdir, "revb_lin_test_%s.log" % stamp)
    boot_path = os.path.join(args.logdir, "revb_lin_boot_%s.log" % stamp)
    logger = Logger(log_path)

    checks = 0
    fails = []
    fail_by_ch = {ch: 0 for ch in range(1, 12)}
    results_by_group = {g[0]: {"checks": 0, "fails": 0} for g in CHIP_GROUPS}
    rng = random.Random(args.seed)

    def log(msg=""):
        logger.log(msg)

    def channel_group(ch):
        for name, members in CHIP_GROUPS:
            if ch in members:
                return name
        return "?"

    def check(name, ok, detail="", chs=None):
        nonlocal checks
        checks += 1
        if ok:
            log("RESULT: PASS (%s)" % name)
        else:
            fails.append((name, detail))
            for ch in (chs or []):
                if ch in fail_by_ch:
                    fail_by_ch[ch] += 1
            log("RESULT: FAIL (%s) %s" % (name, detail))

    def run(c, timeout=8.0):
        out = board.cmd(c, timeout)
        log("### " + c)
        log(out.rstrip())
        return out

    def check_txn(c, m, s, id6, data, expect_mode=None, check_lindump_ch=None):
        """Run linsend/linreq and verify PASS + id/len/data echo in output."""
        out = run(c)
        is_linsend = c.startswith("linsend")
        ok = (not board.last_timeout) and (": PASS" in out) and ("FAIL" not in
              "\n".join(l for l in out.splitlines() if l.startswith(("linsend ", "linreq "))))
        detail = []
        if board.last_timeout:
            detail.append("cmd timeout")
        tag = ("linsend LIN%d->LIN%d" % (m, s)) if is_linsend else ("linreq LIN%d<-LIN%d" % (m, s))
        if tag not in out:
            ok = False
            detail.append("missing '%s'" % tag)
        if ("id=0x%02X" % id6) not in out:
            ok = False
            detail.append("missing id=0x%02X" % id6)
        if is_linsend:
            if ("len=%d" % len(data)) not in out:
                ok = False
                detail.append("missing len=%d" % len(data))
            if expect_mode and (expect_mode not in out):
                ok = False
                detail.append("missing mode %s" % expect_mode)
        if ("data: " + datastr(data)) not in out:
            ok = False
            detail.append("missing data echo %s" % datastr(data))
        want = list(data)
        if ok and check_lindump_ch is not None:
            lo = run("lindump %d" % check_lindump_ch)
            if board.last_timeout:
                ok = False
                detail.append("lindump LIN%d timeout" % check_lindump_ch)
            ld = parse_lindump(lo, check_lindump_ch)
            if ld is None:
                ok = False
                detail.append("lindump LIN%d unparsable" % check_lindump_ch)
            else:
                exp_mode = expect_mode or "enhanced"
                exp_dir = "mst->slv" if is_linsend else "slv->mst"
                exp_classic = "classic" if (id6 >= 0x3C or expect_mode == "classic") else "enhanced"
                if (ld["id"] != id6 or ld["len"] != len(data) or ld["data"] != want
                        or ld["mode"] != exp_classic or ld["dir"] != exp_dir or not ld["ok"]):
                    ok = False
                    detail.append("lindump LIN%d mismatch got=%s want(id=0x%02X len=%d data=%s mode=%s dir=%s ok=True)" % (
                        check_lindump_ch, ld, id6, len(data), datastr(data), exp_classic, exp_dir))
        check("%s id=0x%02X len=%d" % (tag, id6, len(data)), ok,
              "; ".join(detail), chs=[m, s])
        for gname in {channel_group(m), channel_group(s)}:
            if gname in results_by_group:
                results_by_group[gname]["checks"] += 1
                if not ok:
                    results_by_group[gname]["fails"] += 1
        return ok

    def check_default_roles(st, label):
        roles = {ch: st["ch"].get(ch, {}).get("role") for ch in range(1, 12)}
        exp = {ch: ("M" if ch in DEFAULT_MASTERS else "S") for ch in range(1, 12)}
        ok = roles == exp
        check("%s default roles 3/7/11=M rest=S" % label, ok,
              "roles=%s" % roles)
        return ok

    def check_errors_zero(st, label, require_last_ok=True, require_counts=False):
        bad = []
        for ch in range(1, 12):
            c = st["ch"].get(ch)
            if c is None:
                bad.append("LIN%d missing" % ch)
                continue
            errs = (c["hdrE"], c["respE"], c["par"], c["ck"], c["to"], c["fe"])
            if any(errs):
                bad.append("LIN%d errs(hdrE=%d respE=%d par=%d ck=%d to=%d fe=%d)" % ((ch,) + errs))
            if require_last_ok and not c["lastOk"]:
                bad.append("LIN%d lastOk=false" % ch)
            if require_counts and (c["txH"] + c["txR"] + c["rxH"] + c["rxR"]) == 0:
                bad.append("LIN%d zero counters" % ch)
        if st["baud"] != 19200:
            bad.append("baud=%s" % st["baud"])
        if st["en"] != (1, 1, 1):
            bad.append("EN=%s" % (st["en"],))
        check("%s: all 11 channels error counters zero, EN=1, baud=19200" % label,
              not bad, "; ".join(bad))
        return not bad

    def log_linstat_table(st, title):
        log("--- %s ---" % title)
        log("baud=%s EN=%s" % (st["baud"], st["en"]))
        log("ch role | txH/txR/rxH/rxR | hdrE/respE | par/ck/to/fe | last")
        for ch in range(1, 12):
            c = st["ch"].get(ch)
            if c is None:
                log("%2d ---- | MISSING" % ch)
                continue
            log("%2d  %s   | %d/%d/%d/%d | %d/%d | %d/%d/%d/%d | id=0x%02X len=%d %s" % (
                ch, c["role"], c["txH"], c["txR"], c["rxH"], c["rxR"],
                c["hdrE"], c["respE"], c["par"], c["ck"], c["to"], c["fe"],
                c["lastId"], c["lastLen"], "ok" if c["lastOk"] else "-"))

    board = None
    try:
        log("=" * 76)
        log("TC397 rev B all-11 LIN test  log=%s" % log_path)
        log("CMD: %s" % " ".join(sys.argv))
        log("ARGS: serial=%s baud=%d rounds=%d flash=%s smoke=%s seed=%d" % (
            args.serial, args.baud, args.rounds, args.flash, args.smoke, args.seed))
        log("TIME: %s" % time.strftime("%Y-%m-%d %H:%M:%S"))
        log("=" * 76)
        try:
            board = Board(args.serial, args.baud)
        except Exception as e:  # noqa: BLE001
            log("ERROR opening %s: %s" % (args.serial, e))
            return 2

        # ---------- flash + boot ----------
        boot_text = ""
        if args.flash:
            board._drain()
            board.ser.reset_input_buffer()
            fcmd = ("cd %s && export PATH=/opt/tricore-gcc/bin:$PATH && "
                    "./build.sh download") % PROJECT
            log("### FLASH CMD: " + fcmd)
            try:
                p = subprocess.run(["bash", "-lc", fcmd], capture_output=True,
                                   text=True, timeout=300, stdin=subprocess.DEVNULL)
                fout = (p.stdout or "") + (p.stderr or "")
                log(fout.rstrip())
                frc = p.returncode
            except Exception as e:  # noqa: BLE001
                log("FLASH EXCEPTION: %s" % e)
                frc = -999
            log("FLASH RC=%s" % frc)
            check("flash build.sh download", frc == 0, "rc=%s" % frc)
            if frc == 0:
                boot_bytes = board.read_boot(timeout=12.0)
                boot_text = boot_bytes.decode("utf-8", "replace")
                if "LIN 11ch init done" not in boot_text:
                    log("WARN: boot marker not captured after flash; trying 'reset' command")
                    sync_out, ok = board.sync(timeout=4.0)
                    if not ok:
                        log("WARN: shell sync failed after flash")
                    board.raw_send(b"reset\r\n")
                    boot_bytes = board.read_boot(timeout=12.0)
                    boot_text = boot_bytes.decode("utf-8", "replace")
                    boot_text += "\n[NOTE: boot captured via 'reset' after flash]\n"
            else:
                log("Flash failed; aborting before tests")
                return 2
        else:
            sync_out, ok = board.sync(timeout=4.0)
            log("### sync (no flash) ok=%s" % ok)
            log(sync_out.rstrip())
            board.raw_send(b"reset\r\n")
            boot_bytes = board.read_boot(timeout=12.0)
            boot_text = boot_bytes.decode("utf-8", "replace")
            boot_text += "\n[NOTE: boot captured via 'reset' command]\n"

        with open(boot_path, "w") as bf:
            bf.write(boot_text)
        log("BOOT LOG: %s" % boot_path)
        log("----- BOOT ----")
        log(boot_text.rstrip())
        log("----- end BOOT -----")
        board.sync(timeout=4.0)

        check("boot: TC397 LIN x11 banner", "TC397 LIN x11 + Letter-Shell" in boot_text)
        check("boot: rev B ChipID %s" % REVB_CHIPID,
              ("ChipID: " + REVB_CHIPID) in boot_text,
              "boot chipid lines=%s" % [l for l in boot_text.splitlines() if "ChipID" in l])
        check("boot: LIN 11ch init done masters=3/7/11",
              "LIN 11ch init done: 19200 masters=3(A:1-3) 7(B:4-7) 11(C:8-11)" in boot_text,
              "boot init lines=%s" % [l for l in boot_text.splitlines() if "LIN 11ch" in l])

        # ---------- version / mcu / initial linstat ----------
        vout = run("version")
        check("version banner/version 1.0.0",
              "TC397 Letter-Shell Firmware" in vout and "Version : 1.0.0" in vout)
        mout = run("mcu")
        check("mcu: rev B ChipID %s" % REVB_CHIPID, ("ChipID  : " + REVB_CHIPID) in mout,
              "mcu out: %s" % mout.strip().replace("\n", " | ")[:300])

        sout = run("linstat")
        st0 = parse_linstat(sout)
        log_linstat_table(st0, "initial linstat (after boot)")
        check("initial linstat: baud=19200, EN=(1,1,1), all 11 channels present",
              st0["baud"] == 19200 and st0["en"] == (1, 1, 1) and all(c in st0["ch"] for c in range(1, 12)),
              "baud=%s en=%s channels=%s" % (st0["baud"], st0["en"], sorted(st0["ch"])))
        check_default_roles(st0, "initial")
        # initial counters must be zero (fresh boot/init), errors zero; lastOk is false
        bad0 = []
        for ch in range(1, 12):
            c = st0["ch"].get(ch)
            if c is None:
                continue
            if any(c[k] for k in ("txH", "txR", "rxH", "rxR", "hdrE", "respE", "par", "ck", "to", "fe")):
                bad0.append("LIN%d=%s" % (ch, c))
        check("initial linstat: all counters/errors zero", not bad0, "; ".join(bad0)[:400])

        # ---------- lindomf bus continuity ----------
        log("\n===== BUS CONTINUITY (lindomf LIN1..11) =====")
        group_masks = {}
        for ch in range(1, 12):
            expected = next(b["mask"] for b in BUSES if ch in b["members"])
            out = run("lindomf %d" % ch)
            d = parse_lindomf(out)
            ok = d is not None and d["ch"] == ch and d["selflow"] == 1 and d["mask"] == expected
            detail = ""
            if d is None:
                detail = "unparsable lindomf output"
            elif d["selflow"] != 1:
                detail = "txSelfLow=%d (expected 1)" % d["selflow"]
            elif d["mask"] != expected:
                detail = "expected rxMask=0x%03X, got 0x%03X (bits=%s other-group bits=0x%03X)" % (
                    expected, d["mask"], d["bits"], d["mask"] & ~expected)
            check("lindomf LIN%d: txSelfLow=1 rxMask=0x%03X (no cross-group)" % (ch, expected),
                  ok, detail, chs=[ch])
            group_masks[ch] = d["mask"] if d else None
        for b in BUSES:
            masks = [group_masks.get(ch) for ch in b["members"]]
            all_same = all(m == b["mask"] for m in masks)
            check("bus %s (%s): all members see mask 0x%03X" % (b["name"], b["members"], b["mask"]),
                  all_same, "observed=%s" % ["0x%03X" % m if m is not None else None for m in masks])

        sout = run("linstat")
        st_after_dom = parse_linstat(sout)
        check_default_roles(st_after_dom, "after lindomf")
        check("after lindomf: counters/errors reset to zero",
              all(st_after_dom["ch"].get(c) is not None and
                  all(st_after_dom["ch"][c][k] == 0 for k in
                      ("txH", "txR", "rxH", "rxR", "hdrE", "respE", "par", "ck", "to", "fe"))
                  for c in range(1, 12)),
              "counters=%s" % {c: st_after_dom["ch"].get(c) for c in range(1, 12) if st_after_dom["ch"].get(c) and
                               any(st_after_dom["ch"][c][k] for k in ("txH", "txR", "rxH", "rxR", "hdrE"))})

        # ---------- baseline master->slave / slave->master for all 8 pairs ----------
        log("\n===== BASELINE PAIR TRANSACTIONS (8B, enhanced) =====")
        for i, (m, s) in enumerate(PAIRS):
            id_m2s = 0x10 + i
            data = bytes((0xA0 + i + j * 3) & 0xFF for j in range(8))
            check_txn("linsend %d %d 0x%02X %s" % (m, s, id_m2s, hexstr(data)),
                      m, s, id_m2s, data, expect_mode="enhanced", check_lindump_ch=s)
            id_s2m = 0x20 + i
            data2 = bytes((0x50 + i * 2 + j * 5) & 0xFF for j in range(8))
            check_txn("linreq %d %d 0x%02X 8 %s" % (m, s, id_s2m, hexstr(data2)),
                      m, s, id_s2m, data2, check_lindump_ch=m)

        # baseline error-counter snapshot before baud re-init clears counters
        sout = run("linstat")
        st_base = parse_linstat(sout)
        log_linstat_table(st_base, "linstat after baseline pair transactions")
        check_errors_zero(st_base, "after baseline pairs", require_last_ok=True, require_counts=True)

        if args.smoke:
            log("\nSMOKE MODE: skipping lengths/classic/idscan/baud/stress")
        else:
            # ---------- baud-rate spot checks (run before the bulk so the final
            # linstat counters cover lengths + classic + ID sweep + stress) ----------
            if not args.skip_baud:
                log("\n===== BAUD RATE SPOT CHECKS 4800 / 9600 / 19200 =====")
                for rate in (4800, 9600, 19200):
                    bout = run("linbaud %d" % rate)
                    check("linbaud %d accepted" % rate, ("re-init at %d bps" % rate) in bout)
                    stb_out = run("linstat")
                    stb = parse_linstat(stb_out)
                    log_linstat_table(stb, "linstat after linbaud %d" % rate)
                    check("linbaud %d: baud reported, default roles, counters/errors zero" % rate,
                          stb["baud"] == rate and stb["en"] == (1, 1, 1) and
                          all(stb["ch"].get(c, {}).get("role") == ("M" if c in DEFAULT_MASTERS else "S")
                              for c in range(1, 12)) and
                          all(stb["ch"].get(c) is not None and
                              all(stb["ch"][c][k] == 0 for k in
                                  ("txH", "txR", "rxH", "rxR", "hdrE", "respE", "par", "ck", "to", "fe"))
                              for c in range(1, 12)),
                          "baud=%s en=%s roles=%s" % (stb["baud"], stb["en"],
                                                      {c: stb["ch"].get(c, {}).get("role") for c in range(1, 12)}))
                    for (m, s) in [(3, 1), (7, 4), (11, 8)]:
                        data = bytes(((0x31 + rate // 100 + j) & 0xFF) for j in range(4))
                        check_txn("linsend %d %d 0x14 %s" % (m, s, hexstr(data)),
                                  m, s, 0x14, data, expect_mode="enhanced")
                        data2 = bytes(((0x61 + rate // 100 + j) & 0xFF) for j in range(4))
                        check_txn("linreq %d %d 0x24 4 %s" % (m, s, hexstr(data2)),
                                  m, s, 0x24, data2)
                    log("... baud %d done, checks=%d failures=%d" % (rate, checks, len(fails)))

            # ---------- payload lengths 1..8, both directions, all pairs ----------
            log("\n===== PAYLOAD LENGTHS 1..8 (all 8 pairs, both directions) =====")
            for ln in range(1, 9):
                for i, (m, s) in enumerate(PAIRS):
                    id_a = (ln * 4 + i) % 0x3C
                    data = bytes(((0x11 + ln * 7 + i * 13 + j * 5) & 0xFF) for j in range(ln))
                    check_txn("linsend %d %d 0x%02X %s" % (m, s, id_a, hexstr(data)),
                              m, s, id_a, data, expect_mode="enhanced")
                    id_b = (0x10 + ln * 3 + i) % 0x3C
                    data2 = bytes(((0x80 + ln * 11 + i * 17 + j * 3) & 0xFF) for j in range(ln))
                    check_txn("linreq %d %d 0x%02X %d %s" % (m, s, id_b, ln, hexstr(data2)),
                              m, s, id_b, data2)
                log("... length %d done, total checks=%d failures=%d" % (ln, checks, len(fails)))

            # ---------- enhanced / classic checksum ----------
            log("\n===== CLASSIC CHECKSUM 0x3C / 0x3D (+ explicit classic flag) =====")
            for i, (m, s) in enumerate(PAIRS):
                data = bytes((0xC0 + i + j * 2) & 0xFF for j in range(8))
                check_txn("linsend %d %d 0x3C %s" % (m, s, hexstr(data)),
                          m, s, 0x3C, data, expect_mode="classic")
                data2 = bytes((0x94 + i + j * 7) & 0xFF for j in range(8))
                check_txn("linreq %d %d 0x3D 8 %s" % (m, s, hexstr(data2)),
                          m, s, 0x3D, data2)
            for (m, s) in [(3, 1), (7, 4), (11, 8)]:
                data = bytes((0x21 + j * 9) & 0xFF for j in range(8))
                check_txn("linsend %d %d 0x2A %s 1" % (m, s, hexstr(data)),
                          m, s, 0x2A, data, expect_mode="classic")

            # ---------- ID sweep 0x00..0x3B on one pair per bus + sample on others ----------
            if not args.skip_idscan:
                log("\n===== ID SWEEP 0x00..0x3B (one pair per bus, both directions) =====")
                rep_pairs = [(3, 1), (7, 4), (11, 8)]
                for id6 in range(0x00, 0x3C):
                    for (m, s) in rep_pairs:
                        data = bytes(((id6 * 3 + j * 7 + 0x19) & 0xFF) for j in range(8))
                        check_txn("linsend %d %d 0x%02X %s" % (m, s, id6, hexstr(data)),
                                  m, s, id6, data, expect_mode="enhanced")
                        data2 = bytes(((id6 * 5 + j * 11 + 0x41) & 0xFF) for j in range(8))
                        check_txn("linreq %d %d 0x%02X 8 %s" % (m, s, id6, hexstr(data2)),
                                  m, s, id6, data2)
                    if id6 % 10 == 9:
                        log("... ID sweep through 0x%02X, checks=%d failures=%d" % (id6, checks, len(fails)))
                # sampled boundary IDs on the remaining pairs
                sample_ids = [0x00, 0x01, 0x0F, 0x1F, 0x2A, 0x38, 0x3B]
                others = [p for p in PAIRS if p not in rep_pairs]
                for k, (m, s) in enumerate(others):
                    for id6 in sample_ids:
                        data = bytes(((id6 + k * 19 + j * 23 + 0x03) & 0xFF) for j in range(8))
                        if (k + id6) % 2 == 0:
                            check_txn("linsend %d %d 0x%02X %s" % (m, s, id6, hexstr(data)),
                                      m, s, id6, data, expect_mode="enhanced")
                        else:
                            check_txn("linreq %d %d 0x%02X 8 %s" % (m, s, id6, hexstr(data)),
                                      m, s, id6, data)
                log("... sample IDs on remaining pairs done, checks=%d failures=%d" % (checks, len(fails)))

            # error-counter snapshot after ID sweep, before random stress
            sout = run("linstat")
            st_ids = parse_linstat(sout)
            log_linstat_table(st_ids, "linstat after lengths/classic/ID sweep (before stress)")
            check_errors_zero(st_ids, "after lengths/classic/ID sweep", require_last_ok=True, require_counts=True)

            # ---------- random stress ----------
            log("\n===== RANDOM STRESS (%d rounds x 8 pairs x 2 directions) =====" % args.rounds)
            for r in range(args.rounds):
                pair_order = list(PAIRS)
                rng.shuffle(pair_order)
                for (m, s) in pair_order:
                    ln = rng.randint(1, 8)
                    id6 = rng.randint(0x00, 0x3B)
                    data = bytes(rng.randrange(0x100) for _ in range(ln))
                    check_txn("linsend %d %d 0x%02X %s" % (m, s, id6, hexstr(data)),
                              m, s, id6, data, expect_mode="enhanced")
                    ln2 = rng.randint(1, 8)
                    id62 = rng.randint(0x00, 0x3B)
                    data2 = bytes(rng.randrange(0x100) for _ in range(ln2))
                    check_txn("linreq %d %d 0x%02X %d %s" % (m, s, id62, ln2, hexstr(data2)),
                              m, s, id62, data2)
                if (r + 1) % 5 == 0 or r + 1 == args.rounds:
                    log("... stress round %d/%d, checks=%d failures=%d" % (
                        r + 1, args.rounds, checks, len(fails)))

        # ---------- final state ----------
        log("\n===== FINAL STATE =====")
        sout = run("linstat")
        st1 = parse_linstat(sout)
        log_linstat_table(st1, "linstat after all transactions (before role restore)")
        check_errors_zero(st1, "after all transactions", require_last_ok=True, require_counts=True)

        # restore boot-default roles (matches rev B DIP: LIN3/7/11 master)
        for ch in range(1, 12):
            role = "M" if ch in DEFAULT_MASTERS else "S"
            rout = run("linrole %d %s" % (ch, role))
            check("restore role LIN%d=%s" % (ch, role), ("LIN%d now %s" % (ch, "master" if role == "M" else "slave")) in rout)

        sout = run("linstat")
        st2 = parse_linstat(sout)
        log_linstat_table(st2, "final linstat (after role restore)")
        check_default_roles(st2, "final")
        check_errors_zero(st2, "final", require_last_ok=True, require_counts=True)
        # counters should be preserved across linrole re-init (no memset in lin_init_channel)
        preserved = all(st1["ch"].get(c) is not None and st2["ch"].get(c) is not None and
                        all(st1["ch"][c][k] == st2["ch"][c][k] for k in ("txH", "txR", "rxH", "rxR"))
                        for c in range(1, 12))
        check("final: counters preserved across role restore", preserved,
              "before=%s after=%s" % (
                  {c: [st1["ch"].get(c, {}).get(k) for k in ("txH", "txR", "rxH", "rxR")] for c in range(1, 12)},
                  {c: [st2["ch"].get(c, {}).get(k) for k in ("txH", "txR", "rxH", "rxR")] for c in range(1, 12)}))

        ldout = run("lindump all")
        ld_bad = []
        for ch in range(1, 12):
            ld = parse_lindump(ldout, ch)
            if ld is None or not ld["ok"]:
                ld_bad.append("LIN%d=%s" % (ch, ld))
        check("final lindump all: all 11 channels last frame ok", not ld_bad, "; ".join(ld_bad)[:500])

        # per-channel summary
        log("\n===== PER-CHANNEL SUMMARY (final linstat + per-channel test failures) =====")
        log("ch chip role | txH/txR/rxH/rxR | hdrE/respE | par/ck/to/fe | last(id len ok) | testFails")
        for ch in range(1, 12):
            c = st2["ch"].get(ch, {})
            log("%2d %s   %s    | %s/%s/%s/%s | %s/%s | %s/%s/%s/%s | id=0x%02X len=%d %s | %d" % (
                ch, channel_group(ch), c.get("role", "?"),
                c.get("txH"), c.get("txR"), c.get("rxH"), c.get("rxR"),
                c.get("hdrE"), c.get("respE"), c.get("par"), c.get("ck"), c.get("to"), c.get("fe"),
                c.get("lastId", 0), c.get("lastLen", 0), "ok" if c.get("lastOk") else "-",
                fail_by_ch[ch]))
        for gname, members in CHIP_GROUPS:
            log("chip %s (LIN%s): checks=%d fails=%d" % (
                gname, ",".join(str(x) for x in members),
                results_by_group[gname]["checks"], results_by_group[gname]["fails"]))

    except Exception as e:  # noqa: BLE001
        import traceback
        log("EXCEPTION: %s" % e)
        log(traceback.format_exc())
        fails.append(("exception", str(e)))
    finally:
        if board is not None:
            board.close()
        log("-" * 76)
        log("SUMMARY: checks=%d failures=%d -> %s" % (checks, len(fails), "PASS" if not fails else "FAIL"))
        for name, detail in fails[:40]:
            log("FAILED: %s :: %s" % (name, detail))
        log("LOG: %s" % log_path)
        logger.close()
    return 0 if not fails else 1


if __name__ == "__main__":
    sys.exit(main())
