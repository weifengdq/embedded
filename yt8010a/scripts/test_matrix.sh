#!/usr/bin/env bash
# test_matrix.sh -- YT8010A 特性测试步骤 (在 Linux 主机上跑)
#
# 前提: 板子已烧 stm32h723_yt8010a 固件, /dev/ttyACM0 是 STLINK-V3 VCP,
#       <网口> = 192.168.0.1/24, 板 = 192.168.0.68
# 注意: 同一时刻只能有一个进程读写串口 / 使用 openocd。
# 每一步都尽量做"等待链路恢复 + ping 校验", 测试结束会 phyreset 恢复干净状态。
set -u
SCRIPT_DIR=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$SCRIPT_DIR/.." && pwd)
SH=$REPO/scripts/yt_shell.py
LOG=${LOG:-/tmp/yt8010a-testlog}
NIC=${NIC:-$(ip -o -4 route show default | awk '{print $5; exit}')}
mkdir -p "$LOG"
stty -F /dev/ttyACM0 921600 raw -echo -echoe -echok -crtscts

say() { echo; echo "===== $* ====="; }

wait_link() {
    local t=20
    if [ $# -ge 1 ]; then t=$1; fi
    python3 "$SH" --poll "link" "link=UP" --timeout "$t" >/dev/null 2>&1
}

wait_ping() {
    local i
    for i in $(seq 1 20); do
        if ping -c 1 -W 1 192.168.0.68 >/dev/null 2>&1; then
            return 0
        fi
        sleep 1
    done
    return 1
}

recover() {
    python3 "$SH" "loopback off" "pktcnt off" "role slave" >/dev/null 2>&1
    sleep 1
    if ! wait_ping; then
        python3 "$SH" "phyreset" >/dev/null 2>&1
        sleep 3
        wait_ping || true
    fi
}

say "reset + boot log"
python3 "$SH" --reset "phyinfo" | tee "$LOG/01_boot.log"
wait_ping || echo "WARN: ping not up yet"

say "register / identity"
python3 "$SH" "mcu" "uptime" "phyinfo" "regdump" "extr 0x1000" "extr 0x1004" \
    "extr 0x4000" "extr 0x4001" "extr 0x4002" "mmdr 7 0" | tee "$LOG/02_regs.log"

say "link / ping (host side)"
ping -c 5 -W 1 192.168.0.68 | tee "$LOG/03_ping.log"

say "diagnostics (SQI / MSE / counters)"
python3 "$SH" "sqi 64" "stat" "macstat" "ethdiag" | tee "$LOG/04_diag.log"

say "loopback internal + self-addressed frames (MMC counters)"
python3 "$SH" "loopback off" "macstat clr" "txframe 5" "macstat" \
    "loopback internal" "macstat clr" "txframe 5" "macstat" \
    "loopback off" | tee "$LOG/05_loopback_internal.log"
sleep 1
ping -c 3 -W 1 192.168.0.68 | tee -a "$LOG/05_loopback_internal.log"

say "remote loopback (expect duplicated echo requests, no reply)"
if sudo -n true 2>/dev/null; then
    python3 "$SH" "loopback remote" >/dev/null 2>&1
    ( sudo -n timeout 6 tcpdump -i "$NIC" -e -n -c 12 icmp > "$LOG/06_remote_loopback_tcpdump.log" 2>&1 ) &
    sleep 1
    ping -c 3 -W 1 192.168.0.68 | tee -a "$LOG/06_remote_loopback_tcpdump.log"
    sleep 3
    python3 "$SH" "loopback off" >/dev/null 2>&1
    echo -n "captured echo requests: "
    grep -c "ICMP echo request" "$LOG/06_remote_loopback_tcpdump.log" || true
    recover
else
    echo "skip: no sudo for tcpdump"
fi

say "packet generator (PHY sends frames; tcpdump observes)"
if sudo -n true 2>/dev/null; then
    ( sudo -n timeout 8 tcpdump -i "$NIC" -e -n -c 8 > "$LOG/07_pktgen.log" 2>&1 ) &
    sleep 1
    python3 "$SH" "pktgen start 64 100" "pktgen status" | tee -a "$LOG/07_pktgen.log"
    sleep 3
    python3 "$SH" "pktgen stop" >/dev/null 2>&1
    sleep 2
    grep -c "ethertype Unknown" "$LOG/07_pktgen.log" || true
fi

say "role / standby"
python3 "$SH" "role master" "link" | tee "$LOG/08_role.log"
sleep 1
python3 "$SH" "role slave" "link" | tee -a "$LOG/08_role.log"
wait_link 25 || echo "WARN: link did not come back"
sleep 1
ping -c 3 -W 1 192.168.0.68 | tee -a "$LOG/08_role.log"
python3 "$SH" "miiw 0 0x0800" "phyinfo" "miiw 0 0x0000" | tee "$LOG/09_standby.log"
sleep 2
wait_link 15 || true
python3 "$SH" "phyinfo" | tee -a "$LOG/09_standby.log"

say "nINT / LED"
python3 "$SH" "ledstat" "ledmon 1000" "intcfg on" "ledstat" "ledmon 1000" \
    "intstat" "intcfg off" | tee "$LOG/10_int_led.log"
sleep 1
ping -c 2 -W 1 192.168.0.68 | tee -a "$LOG/10_int_led.log"

say "cable diagnostics (expected busy timeout on this bench; link must survive)"
python3 "$SH" "cable" | tee "$LOG/11_cable.log"
sleep 2
recover
ping -c 3 -W 1 192.168.0.68 | tee -a "$LOG/11_cable.log"

say "recover clean state"
python3 "$SH" "loopback off" "pktcnt off" "role slave" "phyreset" "phyinfo" \
    | tee "$LOG/12_final.log"
sleep 3
wait_ping || echo "WARN: final ping failed"
ping -c 3 -W 1 192.168.0.68 | tee -a "$LOG/12_final.log"

say "done; logs in $LOG"