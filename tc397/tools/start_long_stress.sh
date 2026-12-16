#!/usr/bin/env bash
# Start (or report) the long-running TC397/YT8011AN link stress test.
#
#   ./tools/start_long_stress.sh            # 48 h, tag 48h
#   ./tools/start_long_stress.sh 14400 4h   # 4 h
#   ./tools/start_long_stress.sh 0 forever  # until killed
#
# The process is detached with setsid+nohup so it survives the SSH/session.
# Logs:  tc397_lwip_iperf/stress_logs/long_stress_<stamp>_<tag>.{log,raw,json}
# Check: python3 tools/stress_report.py <log> --events
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DUR="${1:-172800}"
TAG="${2:-48h}"
LOGDIR="$ROOT/tc397_lwip_iperf/stress_logs"

RUNNING="$(pgrep -af 'tools/long_stress.py' | grep -E '^[0-9]+ python3 ' || true)"
if [ -n "$RUNNING" ]; then
    echo "already running:"
    echo "$RUNNING"
    exit 0
fi

mkdir -p "$LOGDIR"
OUT="/tmp/long_stress_${TAG}.out"
setsid nohup python3 "$ROOT/tools/long_stress.py" \
    --duration "$DUR" --stat-interval 300 --iperf-time 60 \
    --logdir "$LOGDIR" --tag "$TAG" > "$OUT" 2>&1 < /dev/null &
sleep 2
echo "started pid=$(pgrep -f "tools/long_stress.py --duration $DUR" | head -1)"
echo "stdout: $OUT"
echo "logs  : $LOGDIR/long_stress_*_${TAG}.{log,raw,json}"
echo "check : python3 $ROOT/tools/stress_report.py $LOGDIR/long_stress_*_${TAG}.log --events"
