#!/usr/bin/env python3
"""
Long-run (hours/days) link stress + on-board lmon capture for TC397+YT8011AN.

Why another script?
  * `link_stress.py` polls the shell every few seconds and therefore only sees
    a link drop if it happens to poll at that moment.
  * `link_watch_fast.py` polls MII 0x13 every ~30 ms but owns the serial port,
    so the firmware's own 5 ms monitor (`lmon`) event lines are lost.
  * This script keeps the serial port *read-only for events* and only injects a
    short command burst every `--stat-interval` seconds.  The firmware monitor
    (`lmon`) catches 5 ms-level drops and prints `[LMON]` events immediately;
    everything is persisted verbatim.

It also:
  * runs back-to-back iperf2 TCP tests (60 s each, auto-restart on failure),
  * pings the board once a minute,
  * samples PC NIC carrier_changes / rx_crc_errors (alerts on any change),
  * appends a timestamped checkpoint (lmon stat + link + PHY regs + temp),
  * writes a compact JSON status file for quick inspection by a later session.

Usage:
  python3 tools/long_stress.py --duration 172800            # 48 h
  python3 tools/long_stress.py --duration 14400 --tag w48  # 4 h
  setsid nohup python3 tools/long_stress.py --duration 172800 \
      > /tmp/long_stress.out 2>&1 < /dev/null &
"""

import argparse
import json
import os
import re
import signal
import subprocess
import sys
import threading
import time

import serial

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_LOG = os.path.join(HERE, "..", "stress_logs")

# Commands sent in each checkpoint burst (short, read-only).
CHECKPOINT_CMDS = [
    "lmon stat",
    "link",
    "ext 0x9086",
    "ext 0x3009",
    "ext 0x3074",
    "ext 0x3070",
    "temp",
    "geth",
    "ethstat",
]

RE_EVENT = re.compile(r"\[LMON\] t=(\d+) (DOWN|UP|GLIT)")
RE_LINKLOSS = re.compile(r"\[LMON\] t=(\d+) linkloss PHY counter (\d+) -> (\d+)")
RE_STAT = re.compile(r"\[LMON\] stat: (.*)")
RE_MBPS = re.compile(r"([0-9]+(?:\.[0-9]+)?)\s+Mbits/sec")


def ts():
    return time.strftime("%Y-%m-%d %H:%M:%S")


class Log:
    """Line-oriented log + raw byte log, both flushed immediately."""

    def __init__(self, base):
        self.path = base + ".log"
        self.raw_path = base + ".raw"
        self.f = open(self.path, "a", buffering=1)
        self.raw = open(self.raw_path, "ab", buffering=0)
        self.lock = threading.Lock()

    def line(self, msg):
        with self.lock:
            self.f.write("%s %s\n" % (ts(), msg))
            self.f.flush()

    def raw_write(self, data):
        self.raw.write(data)

    def close(self):
        try:
            self.f.close()
            self.raw.close()
        except Exception:
            pass


def pick(counters, name):
    m = re.search(r"^\s*%s:\s*(\d+)" % re.escape(name), counters, re.M)
    return int(m.group(1)) if m else None


def pc_counters(ifname):
    out = {"carrier": None, "crc": None, "rx_err": None, "tx_err": None}
    try:
        out["carrier"] = int(open("/sys/class/net/%s/carrier_changes" % ifname).read().strip())
    except OSError:
        pass
    try:
        txt = subprocess.check_output(["ethtool", "-S", ifname], text=True,
                                      stderr=subprocess.DEVNULL)
        out["crc"] = pick(txt, "rx_crc_errors")
        out["rx_err"] = pick(txt, "rx_errors")
        out["tx_err"] = pick(txt, "tx_errors")
    except Exception:
        pass
    return out


class State:
    def __init__(self):
        self.start = time.time()
        self.events = 0
        self.linkloss_changes = 0
        self.last_event = None
        self.last_stat = None
        self.last_stat_time = None
        self.stat_down = 0
        self.stat_glitch = 0
        self.last_dump_request = 0.0
        self.iperf_runs = 0
        self.iperf_fail = 0
        self.iperf_last_mbps = None
        self.ping_loss = None
        self.pc_base = None
        self.pc_last = None
        self.serial_bytes = 0
        self.last_serial = time.time()
        self.alerts = 0


def ipv4_ping(target, count=3):
    try:
        p = subprocess.run(["ping", "-c", str(count), "-W", "1", target],
                           capture_output=True, text=True, timeout=count * 3 + 5)
        m = re.search(r"(\d+)% packet loss", p.stdout)
        r = re.search(r"rtt min/avg/max/mdev = ([\d.]+)/([\d.]+)/", p.stdout)
        loss = int(m.group(1)) if m else 100
        avg = float(r.group(2)) if r else None
        return loss, avg
    except Exception:
        return 100, None


def iperf_worker(args, log, state, stop):
    while not stop.is_set():
        state.iperf_runs += 1
        n = state.iperf_runs
        cmd = ["iperf", "-c", args.target, "-p", str(args.port),
               "-t", str(args.iperf_time), "-w", args.window]
        try:
            p = subprocess.run(cmd, capture_output=True, text=True,
                               timeout=args.iperf_time + 60)
            out = p.stdout + p.stderr
            mbps = RE_MBPS.findall(out)
            val = float(mbps[-1]) if mbps else None
            if val is not None:
                state.iperf_last_mbps = val
                log.line("[IPERF] run=%d OK %.1f Mbits/sec" % (n, val))
            else:
                state.iperf_fail += 1
                tail = " | ".join(out.strip().splitlines()[-3:])
                log.line("[ALERT] [IPERF] run=%d no throughput: %s" % (n, tail))
        except subprocess.TimeoutExpired:
            state.iperf_fail += 1
            log.line("[ALERT] [IPERF] run=%d TIMEOUT (>%ds)" % (n, args.iperf_time + 60))
        except FileNotFoundError:
            log.line("[ALERT] iperf not found; stopping iperf thread")
            return
        except Exception as e:
            state.iperf_fail += 1
            log.line("[ALERT] [IPERF] run=%d error %s" % (n, e))
        # small gap so a dead link cannot spin
        for _ in range(20):
            if stop.is_set():
                break
            time.sleep(0.25)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--serial", default="/dev/ttyACM0")
    ap.add_argument("--baud", type=int, default=921600)
    ap.add_argument("--target", default="192.168.0.100")
    ap.add_argument("--port", type=int, default=5001)
    ap.add_argument("--window", default="256K")
    ap.add_argument("--ifname", default="enp6s0")
    ap.add_argument("--duration", type=int, default=0, help="seconds; 0 = forever")
    ap.add_argument("--stat-interval", type=int, default=300,
                    help="seconds between checkpoint command bursts (default 300)")
    ap.add_argument("--iperf-time", type=int, default=60, help="seconds per iperf run")
    ap.add_argument("--ping-interval", type=int, default=60)
    ap.add_argument("--logdir", default=DEFAULT_LOG)
    ap.add_argument("--tag", default="", help="suffix for log/status file names")
    ap.add_argument("--no-iperf", action="store_true")
    args = ap.parse_args()

    os.makedirs(args.logdir, exist_ok=True)
    stamp = time.strftime("%Y%m%d_%H%M%S")
    if args.tag:
        stamp += "_" + args.tag
    base = os.path.join(args.logdir, "long_stress_%s" % stamp)
    log = Log(base)
    status_path = base + ".json"
    log.line("START long_stress serial=%s target=%s ifname=%s duration=%s tag=%s"
             % (args.serial, args.target, args.ifname, args.duration, args.tag))

    state = State()
    stop = threading.Event()

    def dump_status():
        end = time.time()
        data = {
            "log": log.path,
            "start": time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(state.start)),
            "elapsed_s": int(end - state.start),
            "duration_s": args.duration,
            "events": state.events,
            "linkloss_changes": state.linkloss_changes,
            "stat_down": state.stat_down,
            "stat_glitch": state.stat_glitch,
            "last_event": state.last_event,
            "last_stat": state.last_stat,
            "last_stat_age_s": (None if state.last_stat_time is None
                                else int(end - state.last_stat_time)),
            "iperf_runs": state.iperf_runs,
            "iperf_fail": state.iperf_fail,
            "iperf_last_mbps": state.iperf_last_mbps,
            "ping_loss_pct": state.ping_loss,
            "pc_base": state.pc_base,
            "pc_last": state.pc_last,
            "serial_bytes": state.serial_bytes,
            "serial_idle_s": int(end - state.last_serial),
            "alerts": state.alerts,
        }
        tmp = status_path + ".tmp"
        with open(tmp, "w") as f:
            json.dump(data, f, indent=2)
            f.write("\n")
        os.replace(tmp, status_path)

    def on_signal(signum, frame):
        log.line("SIGNAL %d -> stopping" % signum)
        stop.set()

    signal.signal(signal.SIGTERM, on_signal)
    signal.signal(signal.SIGINT, on_signal)

    # ---- serial open with retry -------------------------------------------
    ser = None
    while ser is None and not stop.is_set():
        try:
            ser = serial.Serial(args.serial, args.baud, timeout=0.02)
            time.sleep(0.2)
            ser.reset_input_buffer()
            log.line("serial open OK %s @ %d" % (args.serial, args.baud))
        except Exception as e:
            log.line("[ALERT] serial open failed: %s (retry in 5 s)" % e)
            ser = None
            time.sleep(5)
    if ser is None:
        return 3

    if not args.no_iperf:
        threading.Thread(target=iperf_worker, args=(args, log, state, stop),
                         daemon=True).start()

    base_pc = pc_counters(args.ifname)
    state.pc_base = base_pc
    state.pc_last = base_pc
    log.line("PC base carrier=%s crc=%s rx_err=%s tx_err=%s"
             % (base_pc["carrier"], base_pc["crc"], base_pc["rx_err"], base_pc["tx_err"]))

    # baseline + clear counters, then let the firmware monitor run untouched
    for c in ["lmon clear", "ver", "lmon stat", "link", "ext 0x9086", "uptime"]:
        try:
            ser.write((c + "\r\n").encode())
        except Exception:
            pass
        log.line("[HOST] >>> %s" % c)
        time.sleep(0.6)

    rx = b""
    linebuf = b""
    next_ckpt = time.time()
    next_ping = time.time()
    next_pc = time.time()
    next_status = time.time()
    pending_cmds = []          # [(due_time, cmd)]
    last_serial_log = time.time()

    try:
        while not stop.is_set():
            now = time.time()
            if args.duration and (now - state.start) >= args.duration:
                log.line("duration reached")
                break

            # ---- serial read ----
            try:
                data = ser.read(4096)
            except Exception as e:
                log.line("[ALERT] serial read failed: %s (reconnect in 5 s)" % e)
                try:
                    ser.close()
                except Exception:
                    pass
                time.sleep(5)
                try:
                    ser = serial.Serial(args.serial, args.baud, timeout=0.02)
                    ser.reset_input_buffer()
                    log.line("serial reconnect OK")
                except Exception as e2:
                    log.line("[ALERT] serial reconnect failed: %s" % e2)
                continue
            if data:
                state.serial_bytes += len(data)
                state.last_serial = now
                log.raw_write(data)
                linebuf += data
                while b"\n" in linebuf:
                    rawline, linebuf = linebuf.split(b"\n", 1)
                    line = rawline.decode(errors="replace").strip("\r")
                    if not line.strip():
                        continue
                    log.line("[SER] %s" % line)
                    m = RE_EVENT.search(line)
                    if m:
                        state.events += 1
                        state.last_event = {"t_ms": int(m.group(1)),
                                            "kind": m.group(2),
                                            "at": ts()}
                        log.line("[HOST] EVENT #%d %s at board t=%s ms"
                                 % (state.events, m.group(2), m.group(1)))
                    m = RE_LINKLOSS.search(line)
                    if m:
                        state.linkloss_changes += 1
                        log.line("[HOST] PHY linkloss counter %s -> %s (board t=%s ms)"
                                 % (m.group(2), m.group(3), m.group(1)))
                    m = RE_STAT.search(line)
                    if m:
                        state.last_stat = m.group(1)
                        state.last_stat_time = now
                        dm = re.search(r"down=(\d+) glitch=(\d+)", state.last_stat)
                        if dm:
                            down, glitch = int(dm.group(1)), int(dm.group(2))
                            if down > state.stat_down or glitch > state.stat_glitch:
                                log.line("[ALERT] lmon stat shows down=%d glitch=%d "
                                         "(event line may have been garbled); requesting dump"
                                         % (down, glitch))
                                state.alerts += 1
                                state.stat_down, state.stat_glitch = down, glitch
                                # dump the 64-entry ring a moment later, after any burst
                                state.last_dump_request = now
                                pending_cmds.append((now + 2.0, "lmon dump"))
                # avoid unbounded growth of a partial line
                if len(linebuf) > 8192:
                    log.line("[SER] %s" % linebuf.decode(errors="replace"))
                    linebuf = b""

            # ---- scheduled commands (one at a time) ----
            if now >= next_ckpt and not pending_cmds:
                log.line("[HOST] checkpoint (events=%d linkloss_changes=%d)"
                         % (state.events, state.linkloss_changes))
                t = now
                for c in CHECKPOINT_CMDS:
                    pending_cmds.append((t, c))
                    t += 0.5
                next_ckpt = now + args.stat_interval
            while pending_cmds and now >= pending_cmds[0][0]:
                _, c = pending_cmds.pop(0)
                try:
                    ser.write((c + "\r\n").encode())
                    log.line("[HOST] >>> %s" % c)
                except Exception as e:
                    log.line("[ALERT] serial write failed: %s" % e)
                    pending_cmds = []

            # ---- periodic PC counters ----
            if now >= next_pc:
                next_pc = now + 60
                pc = pc_counters(args.ifname)
                prev = state.pc_last or {}
                state.pc_last = pc
                changed = []
                for k in ("carrier", "crc", "rx_err", "tx_err"):
                    a, b = prev.get(k), pc.get(k)
                    if a is not None and b is not None and b != a:
                        changed.append("%s %d->%d" % (k, a, b))
                log.line("[PC] carrier=%s crc=%s rx_err=%s tx_err=%s%s"
                         % (pc["carrier"], pc["crc"], pc["rx_err"], pc["tx_err"],
                            ("  " + " ".join(changed)) if changed else ""))
                if changed:
                    state.alerts += 1
                    log.line("[ALERT] PC counters changed: %s" % " ; ".join(changed))

            # ---- periodic ping ----
            if now >= next_ping:
                next_ping = now + args.ping_interval
                loss, avg = ipv4_ping(args.target)
                state.ping_loss = loss
                if loss:
                    state.alerts += 1
                    log.line("[ALERT] ping loss=%d%% avg=%s" % (loss, avg))
                else:
                    log.line("[PING] 0%% loss avg=%sms" % avg)

            # ---- status file ----
            if now >= next_status:
                next_status = now + 60
                dump_status()

            # ---- stale serial detection (checkpoint should answer) ----
            if now - state.last_serial > 3 * args.stat_interval + 120:
                log.line("[ALERT] no serial data for %ds (board hung/reset?)"
                         % int(now - state.last_serial))
                state.last_serial = now       # avoid repeating every loop
                state.alerts += 1

            time.sleep(0.01)
    finally:
        stop.set()
        # final evidence: dump ring buffer and stats, then a checkpoint
        for c in ["lmon stat", "lmon dump", "link", "ext 0x9086", "temp"]:
            try:
                ser.write((c + "\r\n").encode())
                log.line("[HOST] FINAL >>> %s" % c)
            except Exception:
                pass
            time.sleep(0.8)
        time.sleep(1.0)
        dump_status()
        try:
            ser.close()
        except Exception:
            pass
        log.line("END elapsed=%ds events=%d linkloss_changes=%d iperf_runs=%d iperf_fail=%d"
                 % (int(time.time() - state.start), state.events,
                    state.linkloss_changes, state.iperf_runs, state.iperf_fail))
        log.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
