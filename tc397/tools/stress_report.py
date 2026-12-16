#!/usr/bin/env python3
"""
Summarise a `long_stress.py` log (and optionally its .json snapshot).

Usage:
  python3 tools/stress_report.py <long_stress_*.log> [--json] [--events]

Prints a compact pass/fail style report:
  * run duration / board uptime (first and last timestamp)
  * lmon events (DOWN / UP / GLIT) with board tick and duration
  * PHY link-loss counter transitions (independent of lmon)
  * iperf throughput statistics + failures
  * PC NIC counter changes / alerts / ping losses
  * min/max SQI, MSE, temperature from `lmon stat` checkpoints
"""

import argparse
import json
import os
import re
import statistics
import sys

RE_LINE_TS = re.compile(r"^(\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}) ")
RE_EVENT = re.compile(r"\[LMON\] t=(\d+) (DOWN|UP|GLIT) dur=(\d+)ms .*?llcnt=(\d+) "
                      r"ltt=(\d+) mse=([0-9A-F]+) sqi=(\d+) .*?pcs902=([0-9A-F]+)/([0-9A-F]+) "
                      r"pma901=([0-9A-F]+)/([0-9A-F]+) .*?temp=(-?\d+\.\d+)C")
RE_LINKLOSS = re.compile(r"\[LMON\] t=(\d+) linkloss PHY counter (\d+) -> (\d+)")
RE_STAT = re.compile(r"\[LMON\] stat: up=(\w+) polls=(\d+) down=(\d+) glitch=(\d+) up_ev=(\d+) "
                     r"last_down=(\d+)ms max_down=(\d+)ms total_down=(\d+)ms recover=(\d+) "
                     r"linkloss=(\d+)\(\+(\d+)\) sqi=(\d+)/min=(\d+) mse=([0-9A-F]+)/max=([0-9A-F]+) "
                     r"temp=(-?\d+\.\d+)\.\.(-?\d+\.\d+)C")
RE_IPERF_OK = re.compile(r"\[IPERF\] run=(\d+) OK ([\d.]+) Mbits/sec")
RE_IPERF_BAD = re.compile(r"\[(?:ALERT\] \[)?IPERF\] run=(\d+) (?:no throughput|TIMEOUT|error)")
RE_PC = re.compile(r"\[PC\] carrier=(\d+) crc=(\d+) rx_err=(\d+) tx_err=(\d+)(.*)$")
RE_PING = re.compile(r"\[PING\] 0% loss avg=([\d.]+)ms")
RE_PING_BAD = re.compile(r"\[ALERT\] ping loss=(\d+)%")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("log")
    ap.add_argument("--json", action="store_true", help="also print the matching .json")
    ap.add_argument("--events", action="store_true", help="list every event")
    args = ap.parse_args()

    if not os.path.exists(args.log):
        print("no such log: %s" % args.log, file=sys.stderr)
        return 2
    events = []
    linkloss = []
    stats = []
    mbps = []
    iperf_fail = []
    pc_changes = []
    ping_avg = []
    ping_bad = []
    alerts = []
    first_ts = last_ts = None

    with open(args.log, errors="replace") as f:
        for line in f:
            m = RE_LINE_TS.match(line)
            if m:
                if first_ts is None:
                    first_ts = m.group(1)
                last_ts = m.group(1)
            m = RE_EVENT.search(line)
            if m:
                events.append({
                    "tick": int(m.group(1)), "kind": m.group(2), "dur": int(m.group(3)),
                    "llcnt": int(m.group(4)), "ltt": int(m.group(5)),
                    "mse": m.group(6), "sqi": int(m.group(7)),
                    "pcs_ll": m.group(8), "pcs": m.group(9),
                    "pma_ll": m.group(10), "pma": m.group(11),
                    "temp": float(m.group(12)), "line": line.strip()})
            m = RE_LINKLOSS.search(line)
            if m:
                linkloss.append((m.group(1), m.group(2), m.group(3)))
            m = RE_STAT.search(line)
            if m:
                stats.append({
                    "up": m.group(1), "polls": int(m.group(2)), "down": int(m.group(3)),
                    "glitch": int(m.group(4)), "up_ev": int(m.group(5)),
                    "max_down": int(m.group(7)), "total_down": int(m.group(8)),
                    "linkloss": int(m.group(10)), "linkloss_delta": int(m.group(11)),
                    "sqi": int(m.group(12)), "min_sqi": int(m.group(13)),
                    "mse": m.group(14), "max_mse": m.group(15),
                    "tmin": float(m.group(16)), "tmax": float(m.group(17))})
            m = RE_IPERF_OK.search(line)
            if m:
                mbps.append(float(m.group(2)))
            elif RE_IPERF_BAD.search(line):
                iperf_fail.append(line.strip())
            m = RE_PC.search(line)
            if m and m.group(5).strip():
                pc_changes.append(line.strip())
            m = RE_PING.search(line)
            if m:
                ping_avg.append(float(m.group(1)))
            m = RE_PING_BAD.search(line)
            if m:
                ping_bad.append(line.strip())
            if "[ALERT]" in line:
                alerts.append(line.strip())

    print("=" * 72)
    print("log      : %s" % args.log)
    print("window   : %s  ->  %s" % (first_ts, last_ts))
    if stats:
        last = stats[-1]
        print("board    : polls=%d down=%d glitch=%d up_ev=%d max_down=%dms linkloss=%d(+%d) "
              "sqi=%d/min=%d mse=%s/max=%s temp=%.1f..%.1fC"
              % (last["polls"], last["down"], last["glitch"], last["up_ev"], last["max_down"],
                 last["linkloss"], last["linkloss_delta"], last["sqi"], last["min_sqi"],
                 last["mse"], last["max_mse"], last["tmin"], last["tmax"]))
    print("lmon ev  : %d (DOWN=%d UP=%d GLIT=%d)"
          % (len(events), sum(1 for e in events if e["kind"] == "DOWN"),
             sum(1 for e in events if e["kind"] == "UP"),
             sum(1 for e in events if e["kind"] == "GLIT")))
    print("linkloss : %d PHY counter transition(s)" % len(linkloss))
    for t, a, b in linkloss[:20]:
        print("           board t=%s ms: %s -> %s" % (t, a, b))
    if len(linkloss) > 20:
        print("           ... (%d more)" % (len(linkloss) - 20))
    if mbps:
        print("iperf    : %d run(s), min=%.1f avg=%.1f max=%.1f Mbits/sec, fail=%d"
              % (len(mbps), min(mbps), statistics.mean(mbps), max(mbps), len(iperf_fail)))
    else:
        print("iperf    : no successful run, fail=%d" % len(iperf_fail))
    print("ping     : %d ok (avg %.3f ms), %d loss event(s)"
          % (len(ping_avg), statistics.mean(ping_avg) if ping_avg else 0, len(ping_bad)))
    print("pc ctr   : %d change line(s)" % len(pc_changes))
    for l in pc_changes[:10]:
        print("           " + l)
    print("alerts   : %d" % len(alerts))
    for l in alerts[:10]:
        print("           " + l)
    if alerts and len(alerts) > 10:
        print("           ... (%d more)" % (len(alerts) - 10))

    stat_events = 0
    if stats:
        last = stats[-1]
        stat_events = last["down"] + last["glitch"] + last["linkloss_delta"]
        if stat_events and not events and not linkloss:
            print("WARNING  : lmon stat reports down=%d glitch=%d linkloss+%d but no event line "
                  "was parsed (garbled UART?) - run `lmon dump` on the board"
                  % (last["down"], last["glitch"], last["linkloss_delta"]))

    if args.events:
        print("-" * 72)
        for e in events:
            print("%s t=%d %-4s dur=%dms ll=%d pcs=%s/%s pma=%s/%s sqi=%d mse=%s temp=%.1f"
                  % (e["kind"], e["tick"], e["kind"], e["dur"], e["llcnt"],
                     e["pcs_ll"], e["pcs"], e["pma_ll"], e["pma"],
                     e["sqi"], e["mse"], e["temp"]))

    if args.json:
        jp = os.path.splitext(args.log)[0] + ".json"
        if os.path.exists(jp):
            print("-" * 72)
            print(json.dumps(json.load(open(jp)), indent=2))
    print("=" * 72)
    # machine-friendly verdict
    ok = (not events and not linkloss and not iperf_fail and not ping_bad
          and stat_events == 0)
    print("VERDICT: %s" % ("PASS (no link event, no throughput/ping failure)"
                           if ok else "EVENTS/FAILURES PRESENT - inspect above"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
