#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
serial.py -- STLINK-V3 VCP 非交互串口读取工具 (YT8010A / STM32H723, LPUART1)

硬件链路: STM32H723 LPUART1 (PA9/PA10, 921600 8N1) --SWD 排线-->
          STLINK-V3 的 VCP 通道 --USB--> PC /dev/ttyACM0

用法示例:
    scripts/serial.py                                  # 默认 /dev/ttyACM0 921600, 读 2s
    scripts/serial.py -p /dev/ttyACM0 -b 921600 -t 2 -o /tmp/uart.log
    scripts/serial.py --send "help"  -t 1              # 先发一行命令再收结果
    scripts/serial.py --send-hex "0d0a" --duration 3   # 发裸字节, 总时长上限 3s
    scripts/serial.py --hex                            # 额外打印十六进制

参数:
    -p/--port      串口设备 (默认 /dev/ttyACM0)
    -b/--baud      波特率   (默认 921600, 固件 LPUART1 固定 921600)
    -t/--timeout   空闲超时秒 (默认 2.0; 连续这么久没数据就结束)
    --duration     总时长上限秒 (0=只受空闲超时约束, 默认 0, 但另设 300s 硬上限)
    -o/--output    把收到的原始字节写入该文件
    --send         发送字符串(自动补 CRLF)
    --send-hex     发送十六进制字符串, 如 "0d0a"
    --hex          同时打印 hexdump
    --no-flush     打开后不清空输入缓冲

退出码: 0=端口打开成功(收到数据或空闲超时); 1=打开/参数失败; 2=收到 Ctrl-C

已知坑:
  * /dev/ttyACM0 属组 plugdev (crw-rw----+ root plugdev); 当前用户已在
    plugdev/dialout 组, 无需 sudo。若他人克隆环境报 Permission denied,
    执行: sudo usermod -aG plugdev $USER && newgrp plugdev
  * STLINK-V3 VCP 的波特率由本工具经 CDC-ACM 下发给 STLINK, 必须与固件
    LPUART1 一致(921600); 用错波特率时会收到 0x80 之类乱码或什么都收不到。
  * 不要用 screen/minicom 前台占用端口; 本工具读满超时即退出, 可脚本化。
  * 打开时报 Device or resource busy: 有别的进程占用, `lsof /dev/ttyACM0` 查。
"""
import argparse
import os
import sys
import time

# 注意: 本文件名就是 serial.py, 直接运行时其所在目录位于 sys.path[0], 会让
# "import serial" 命中脚本自身而不是 pyserial。这里先把自己所在目录移出 sys.path。
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path = [p for p in sys.path if os.path.abspath(p or os.getcwd()) != _HERE]

try:
    import serial
except ImportError:
    sys.stderr.write("缺少 pyserial: sudo apt install python3-serial 或 pip install pyserial\n")
    raise SystemExit(1)

if not hasattr(serial, "Serial"):
    sys.stderr.write(
        "import serial 命中了错误模块(应为 pyserial): %r\n" % getattr(serial, "__file__", serial))
    raise SystemExit(1)


def build_parser():
    p = argparse.ArgumentParser(
        description="非交互读取 STLINK-V3 VCP 串口(默认 921600), 空闲超时后退出",
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    p.add_argument("-p", "--port", default="/dev/ttyACM0", help="串口设备, 默认 /dev/ttyACM0")
    p.add_argument("-b", "--baud", type=int, default=921600, help="波特率, 默认 921600")
    p.add_argument("-t", "--timeout", type=float, default=2.0, help="空闲超时秒, 默认 2.0")
    p.add_argument("--duration", type=float, default=0.0, help="总时长上限秒, 0=不限")
    p.add_argument("-o", "--output", default=None, help="原始字节输出文件")
    p.add_argument("--send", default=None, help="先发送该字符串(自动补 CRLF)")
    p.add_argument("--send-hex", default=None, help="先发送该十六进制串, 如 0d0a")
    p.add_argument("--hex", action="store_true", help="额外打印 hexdump")
    p.add_argument("--no-flush", action="store_true", help="打开后不清空输入缓冲")
    p.add_argument("--quiet", action="store_true", help="只输出原始文本, 不加头部")
    return p


def hexdump(data):
    out = []
    for off in range(0, len(data), 16):
        chunk = data[off:off + 16]
        hexpart = " ".join("%02x" % b for b in chunk)
        asc = "".join(chr(b) if 32 <= b < 127 else "." for b in chunk)
        out.append("%08x  %-47s  |%s|" % (off, hexpart, asc))
    return "\n".join(out)


def main(argv=None):
    args = build_parser().parse_args(argv)
    if args.timeout <= 0:
        sys.stderr.write("timeout 必须 > 0\n")
        return 1

    try:
        ser = serial.Serial(args.port, args.baud, timeout=0.1)
    except PermissionError:
        sys.stderr.write("打开 %s 权限不足; 把用户加入 plugdev/dialout 组后重登\n" % args.port)
        return 1
    except serial.SerialException as exc:
        sys.stderr.write("打开 %s 失败: %s\n" % (args.port, exc))
        return 1

    try:
        if not args.no_flush:
            ser.reset_input_buffer()
        if args.send is not None:
            ser.write((args.send + "\r\n").encode("utf-8"))
            ser.flush()
        elif args.send_hex:
            ser.write(bytes.fromhex(args.send_hex.replace(" ", "")))
            ser.flush()
    except (serial.SerialException, ValueError) as exc:
        sys.stderr.write("写串口失败: %s\n" % exc)
        ser.close()
        return 1

    deadline = time.time() + (args.duration if args.duration > 0 else 300.0)
    last_rx = time.time()
    chunks = []
    total = 0
    try:
        while time.time() < deadline:
            chunk = ser.read(4096)
            if chunk:
                chunks.append(chunk)
                total += len(chunk)
                last_rx = time.time()
            elif time.time() - last_rx >= args.timeout:
                break
    except KeyboardInterrupt:
        sys.stderr.write("\n(用户中断)\n")
        ser.close()
        return 2
    finally:
        try:
            ser.close()
        except Exception:
            pass

    data = b"".join(chunks)
    if args.output:
        try:
            with open(args.output, "wb") as fp:
                fp.write(data)
        except OSError as exc:
            sys.stderr.write("写输出文件 %s 失败: %s\n" % (args.output, exc))

    if not args.quiet:
        idle = time.time() - last_rx
        print("=== serial %s @%d 8N1: %d bytes, 最后数据距结束 %.2fs, 空闲超时 %.1fs ==="
              % (args.port, args.baud, total, idle, args.timeout))
    if total == 0:
        print("(未收到数据: 端口打开正常, %.1fs 内静默 -- 视为通过)" % args.timeout)
    else:
        print(data.decode("utf-8", errors="replace"))
        if args.hex:
            print("--- hexdump ---")
            print(hexdump(data))
    if args.output:
        print("--- 原始数据已写入 %s ---" % args.output)
    return 0


if __name__ == "__main__":
    sys.exit(main())