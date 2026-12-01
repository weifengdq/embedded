#!/usr/bin/env python3
"""yt_shell.py -- talk to the STM32H723 + YT8010A letter-shell over the STLINK-V3 VCP.

Examples
--------
  python3 yt_shell.py "phyinfo" "link" "sqi 32"
  python3 yt_shell.py --reset "phyinfo"
  python3 yt_shell.py --poll "link" "link=UP" --timeout 20

Opens /dev/ttyACM0 (override with $PORT), 921600 8N1, sends every command with CR and
waits for the "letter:/$" prompt before returning.
"""
import argparse
import os
import select
import subprocess
import sys
import termios
import time
import tty

PORT = os.environ.get("PORT", "/dev/ttyACM0")
BAUD = int(os.environ.get("BAUD", "921600"))
PROMPT = "letter:/$"
HERE = os.path.dirname(os.path.abspath(__file__))
REPO_DIR = os.environ.get("YT_REPO", os.path.dirname(HERE))


def open_port():
    fd = os.open(PORT, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    tty.setraw(fd)
    speed = getattr(termios, "B%d" % BAUD)
    attrs = termios.tcgetattr(fd)
    attrs[4] = speed
    attrs[5] = speed
    attrs[3] = 0
    attrs[2] = (attrs[2] & ~(termios.PARENB | termios.CSTOPB | termios.CSIZE)) \
        | termios.CLOCAL | termios.CREAD | termios.CS8
    termios.tcsetattr(fd, termios.TCSANOW, attrs)
    return fd


def read_until_prompt(fd, timeout):
    buf = b""
    end = time.time() + timeout
    while time.time() < end:
        r, _, _ = select.select([fd], [], [], 0.2)
        if not r:
            continue
        try:
            chunk = os.read(fd, 65536)
        except BlockingIOError:
            continue
        if not chunk:
            continue
        buf += chunk
        if buf.rstrip().endswith(PROMPT.encode()):
            break
    return buf.decode("utf-8", "replace")


def send(fd, text, timeout=20.0):
    os.write(fd, text.encode() + b"\r")
    return read_until_prompt(fd, timeout)


def mcu_reset():
    subprocess.run(
        ["bash", "-lc",
         "cd " + os.path.join(REPO_DIR, "stm32h723_yt8010a") + " && timeout 40 openocd "
         "-f interface/stlink.cfg -f target/stm32h7x.cfg "
         "-c 'init; reset run; shutdown' >/dev/null 2>&1"],
        check=False)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("commands", nargs="*", help="shell commands to send")
    ap.add_argument("--reset", action="store_true", help="reset the MCU first (openocd)")
    ap.add_argument("--poll", nargs=2, metavar=("CMD", "SUBSTR"),
                    help="repeat CMD until SUBSTR appears")
    ap.add_argument("--timeout", type=float, default=20.0)
    ap.add_argument("--interval", type=float, default=0.25)
    args = ap.parse_args()

    if args.reset:
        mcu_reset()
        time.sleep(0.5)

    fd = open_port()
    read_until_prompt(fd, 1.0)

    if args.poll:
        cmd, substr = args.poll
        t0 = time.time()
        reply = ""
        while time.time() - t0 < args.timeout:
            reply = send(fd, cmd, timeout=3.0)
            if substr in reply:
                print("HIT %r after %.0f ms" % (substr, (time.time() - t0) * 1000))
                sys.stdout.write(reply)
                os.close(fd)
                return 0
            time.sleep(args.interval)
        print("TIMEOUT waiting for %r" % substr)
        print(reply)
        os.close(fd)
        return 1

    for cmd in args.commands:
        sys.stdout.write(send(fd, cmd, timeout=args.timeout))
    os.close(fd)
    return 0


if __name__ == "__main__":
    sys.exit(main())