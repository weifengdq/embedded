#!/bin/bash
# revb_eth_lwip_release_run.sh - run INSIDE /tmp/tc397_bench.lock (via rb.py lock).
# 1) flash tc397_lwip_iperf Release (build/gcc-rel)  2) test 1000T1 iperf -w 256K
# 3) restore tc397_selftest (default Debug build)    4) verify selftest restored
BASE=/home/z/temp/embedded/tc397
TEMP=$BASE/temp
TOOLS=$BASE/tools
TS=$(date +%Y%m%d_%H%M%S)
WRAP=$TEMP/revb_eth_lwip_release_wrap_$TS.log
mkdir -p "$TEMP"
exec > >(tee -a "$WRAP") 2>&1
export PATH=/opt/tricore-gcc/bin:$PATH
echo "=== wrapper start $(date -Is) pid=$$ lock holder check ==="
grep 6721 /proc/locks || true
echo "=== [1/4] flash tc397_lwip_iperf Release build/gcc-rel ==="
cd "$BASE/tc397_lwip_iperf" || { echo "ABORT: no project dir"; exit 2; }
./build.sh download --build-type Release --build-dir build/gcc-rel
FLASH_LWIP_RC=$?
echo "=== flash lwip rc=$FLASH_LWIP_RC $(date -Is) ==="
if [ $FLASH_LWIP_RC -ne 0 ]; then
  echo "WARN: lwip flash failed, will still try to restore selftest"
  echo "FLASH_LWIP_RC=$FLASH_LWIP_RC" > "$TEMP/revb_eth_lwip_release_flash_failed.txt"
else
  sleep 12
  echo "=== [2/4] run comparison test (iperf -w 256K 2x30s + optional 120s stability) ==="
  python3 "$TOOLS/revb_eth_lwip_release.py" --tag lwip_release --short-sec 30 --runs 2 --window 256K --stability-sec 120 --stability-if-under 110
  TEST_RC=$?
  echo "=== comparison test rc=$TEST_RC $(date -Is) ==="
fi
echo "=== [3/4] restore tc397_selftest (./build.sh download, default Debug build/gcc) ==="
cd "$BASE/tc397_selftest" || { echo "ABORT: no selftest dir"; exit 2; }
./build.sh download
RESTORE_RC=$?
echo "=== restore selftest rc=$RESTORE_RC $(date -Is) ==="
sleep 12
echo "=== [4/4] verify selftest restored ==="
python3 "$TOOLS/revb_eth_lwip_release.py" --verify-only --tag selftest_restore
VERIFY_RC=$?
echo "=== verify selftest rc=$VERIFY_RC $(date -Is) ==="
echo "=== wrapper end $(date -Is) ==="
echo "SUMMARY: flash_lwip=$FLASH_LWIP_RC test=${TEST_RC:-skipped} restore=$RESTORE_RC verify=$VERIFY_RC"
