#!/usr/bin/env bash
# =============================================================================
# flash.sh -- STM32H723 (YT8010A / TJA1103A 评估板) 固件烧录 / 校验脚本
#
# 硬件链路: PC --USB--> STLINK-V3 (0483:3754) --SWD--> STM32H723ZGT6
#
# 用法:
#   scripts/flash.sh                       # 烧录默认 Debug 产物(先 build)
#   scripts/flash.sh path/to/fw.elf        # 烧录指定 ELF
#   scripts/flash.sh --verify-only fw.elf  # 只读回比对, 不擦不写
#   scripts/flash.sh --no-reset fw.elf     # 烧录后保持 halt, 不复位运行
#   scripts/flash.sh --speed 1800 fw.elf   # 指定 SWD 时钟(kHz), 默认 4000
#   scripts/flash.sh --probe               # 只做连接探测(读 chipid)后退出
#
# 环境变量覆盖:
#   OPENOCD        openocd 可执行文件       (默认 openocd)
#   STLINK_IF      interface 配置           (默认 interface/stlink.cfg)
#   TARGET_CFG     target 配置              (默认 target/stm32h7x.cfg)
#   OPENOCD_SPEED  SWD 时钟 kHz             (默认 4000)
# =============================================================================
# 已知坑 (2026-11-30 实测, openocd 0.12.0):
#   1) interface/stlink.cfg 对 STLINK-V3 会自动选择 "hla_swd" transport, 直接可用;
#      无需也不要在命令行再写 transport select, 写了反而重复。
#   2) 若出现 HLA/DAP 相关错误 (如 "Error: open failed" / "DAP transaction stalled"),
#      依次尝试: -c "transport select hla_swd"  ->  降速 --speed 1000
#      ->  换 interface/stlink-dap.cfg (transport select dapdirect_swd)
#      ->  最后兜底用 st-flash: st-flash --format elf write fw.elf 0x08000000
#      (st-flash 不做校验, 建议再手工 verify)。
#   3) 目标正在跑固件时 halt 会打印 "Warn : target was in unknown state when
#      halt was requested", 属正常, 不影响烧录。
#   4) 请求 4000kHz 时实际会降为 3300kHz (STLINK-V3 分频), 打印
#      "Unable to match requested speed 4000 kHz, using 3300 kHz", 正常。
#   5) ELF 里的 1MB Flash 尾部会补 padding 并整段擦除("Adding extra erase
#      range"), 这是 openocd 的 bank 对齐行为, 不影响。
# =============================================================================
set -uo pipefail

SCRIPT_DIR=$(cd "$(dirname "$0")" && pwd)
REPO_ROOT=$(cd "$SCRIPT_DIR/.." && pwd)

OPENOCD=${OPENOCD:-openocd}
STLINK_IF=${STLINK_IF:-interface/stlink.cfg}
TARGET_CFG=${TARGET_CFG:-target/stm32h7x.cfg}
SPEED=${OPENOCD_SPEED:-4000}

MODE=flash
DO_RESET=1
ELF=""

usage() { sed -n "3,20p" "$0" | sed "s/^# \{0,1\}//"; }

while [ $# -gt 0 ]; do
  case "$1" in
    --verify-only) MODE=verify ;;
    --no-reset)    DO_RESET=0 ;;
    --probe)       MODE=probe ;;
    --speed)       shift; SPEED=${1:-4000} ;;
    -h|--help)     usage; exit 0 ;;
    -*)            echo "未知参数: $1" >&2; usage; exit 2 ;;
    *)             ELF=$1 ;;
  esac
  shift
done

if [ -z "$ELF" ] && [ "$MODE" != probe ]; then
  ELF="$REPO_ROOT/stm32h723_yt8010a/build/Debug/stm32h723_yt8010a.elf"
fi

if ! command -v "$OPENOCD" >/dev/null 2>&1; then
  echo "ERROR: 找不到 openocd ($OPENOCD), 请安装: sudo apt install openocd" >&2
  exit 1
fi

if [ "$MODE" != probe ]; then
  if [ ! -f "$ELF" ]; then
    echo "ERROR: 固件不存在: $ELF" >&2
    echo "       先在 stm32h723_yt8010a/ 下构建: cmake --preset Debug && cmake --build --preset Debug" >&2
    exit 1
  fi
  echo "[flash] ELF    : $ELF"
  echo "[flash] size   : $(stat -c %s "$ELF") bytes"
fi
echo "[flash] openocd: $("$OPENOCD" --version 2>&1 | head -1)"
echo "[flash] iface  : $STLINK_IF  target: $TARGET_CFG  swd: ${SPEED}kHz  mode: $MODE"

LOG=$(mktemp /tmp/flash-XXXXXX.log)
trap "rm -f $LOG" EXIT

CMD=("$OPENOCD" -f "$STLINK_IF" -f "$TARGET_CFG" -c "adapter speed $SPEED" -c "init" -c "halt")
case "$MODE" in
  probe)
    CMD+=(-c "echo {CHIPID:}" -c "mdw 0x5C001000 1")
    CMD+=(-c "reset run" -c "shutdown")
    ;;
  verify)
    CMD+=(-c "verify_image $ELF")
    CMD+=(-c "reset run" -c "shutdown")
    ;;
  flash)
    CMD+=(-c "program $ELF verify")
    if [ "$DO_RESET" = 1 ]; then CMD+=(-c "reset run"); fi
    CMD+=(-c "shutdown")
    ;;
esac

"${CMD[@]}" 2>&1 | tee "$LOG"
RC=${PIPESTATUS[0]}

if [ "$RC" -ne 0 ]; then
  echo "[flash] FAILED (openocd rc=$RC), 见上方日志" >&2
  exit "$RC"
fi
if [ "$MODE" = flash ] && ! grep -q "Verified OK" "$LOG"; then
  echo "[flash] 警告: 未看到 Verified OK, 请检查上方日志" >&2
  exit 1
fi
if [ "$MODE" = verify ]; then
  if grep -qE "verified [0-9]+ bytes" "$LOG"; then
    echo "[flash] verify_image OK"
  else
    echo "[flash] 校验失败: 未见 verified N bytes, Flash 内容可能与 ELF 不一致" >&2
    exit 1
  fi
fi
echo "[flash] OK ($MODE)"