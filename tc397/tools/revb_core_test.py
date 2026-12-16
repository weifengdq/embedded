#!/usr/bin/env python3
"""Rev B core regression helper (tc397_selftest / tc397_adc).
Run under /tmp/tc397_bench.lock (rb.py lock / rb.py serial does that).
Sends commands over /dev/ttyACM0 at 921600 and stores the whole session log.
"""
import argparse, datetime, os, sys, time
import serial

ROOT = '/home/z/temp/embedded/tc397'
PROMPT = b'letter:/$'

# Built-in rev B core regression sequence (tc397_selftest firmware).
DEFAULT_CMDS = [
    ('mcu', 10),
    ('version', 10),
    ('uid', 10),
    ('adc', 10),
    ('stat', 10),
    ('selftest all', 40),
    ('selftest all', 40),
    ('selftest core', 20),
    ('selftest adc', 20),
    ('selftest sd', 20),
    ('bench', 40),
    ('bench sd 2', 40),
    ('bench sd 2', 40),
    ('bench sd 2', 40),
    ('bench sd 8', 60),
    ('sd init', 20),
    ('sd info', 20),
    ('sd clk meas', 20),
    ('sd bench 4', 60),
    ('sd bench 4', 60),
    ('sd bench 4', 60),
    ('sd bench 8', 90),
    ('sd write 0:/T32K.BIN 32', 20),
    ('sd read 0:/T32K.BIN', 20),
    ('sd rm 0:/T32K.BIN', 20),
    ('sd write 0:/T32K.BIN 32', 20),
    ('sd read 0:/T32K.BIN', 20),
    ('sd rm 0:/T32K.BIN', 20),
    ('sd write 0:/T32K.BIN 32', 20),
    ('sd read 0:/T32K.BIN', 20),
    ('sd rm 0:/T32K.BIN', 20),
    ('sd write 0:/T64K.BIN 64', 20),
    ('sd read 0:/T64K.BIN', 20),
    ('sd rm 0:/T64K.BIN', 20),
    ('sd free', 20),
    ('stat', 10),
]

ap = argparse.ArgumentParser()
ap.add_argument('--port', default='/dev/ttyACM0')
ap.add_argument('--baud', type=int, default=921600)
ap.add_argument('--log', default='')
ap.add_argument('--boot-reset', action='store_true', help='issue reset and capture boot log')
ap.add_argument('--boot-timeout', type=float, default=20.0)
ap.add_argument('--boot-marker', default='TC397 COMBINED PERIPHERAL SELF-TEST')
ap.add_argument('--timeout', type=float, default=15.0)
ap.add_argument('cmds', nargs='*')
a = ap.parse_args()

log_path = a.log or os.path.join(ROOT, 'temp', 'revb_core_auto_' + datetime.datetime.now().strftime('%Y%m%d_%H%M%S') + '.log')
os.makedirs(os.path.dirname(log_path), exist_ok=True)
lf = open(log_path, 'w')
def emit(s):
    sys.stdout.write(s)
    sys.stdout.flush()
    lf.write(s)
    lf.flush()

ser = serial.Serial(a.port, a.baud, timeout=0.1, exclusive=True)
ser.reset_input_buffer()
ser.reset_output_buffer()
emit('### log: %s\n' % log_path)

def read_until_prompt(timeout):
    buf = b''
    end = time.time() + timeout
    while time.time() < end:
        n = ser.in_waiting
        if n:
            buf += ser.read(n)
            if buf.rstrip().endswith(PROMPT):
                time.sleep(0.05)
                buf += ser.read(ser.in_waiting)
                return buf, True
        else:
            time.sleep(0.01)
    return buf, False

# sync prompt
ser.write(b'\r\n')
buf, ok = read_until_prompt(3.0)
if not ok:
    emit('### WARN: no prompt on sync; got %d bytes\n' % len(buf))

if a.boot_reset:
    marker = a.boot_marker.encode() if a.boot_marker else b''
    ser.write(b'reset\r\n')
    time.sleep(0.3)
    b = b''
    ok = False
    end = time.time() + a.boot_timeout
    last_tx = time.time()
    while time.time() < end:
        n = ser.in_waiting
        if n:
            b += ser.read(n)
        if (not marker or marker in b) and b.rstrip().endswith(PROMPT):
            ok = True
            break
        if time.time() - last_tx > 1.5:
            ser.write(b'\r\n')
            last_tx = time.time()
        time.sleep(0.01)
    emit('=== BOOT AFTER RESET (ok=%s) ===\n' % ok + b.decode('utf-8', 'replace'))
    if not ok:
        emit('### ERROR: no prompt after reset\n')
        ser.close(); lf.close()
        sys.exit(3)


if a.cmds:
    seq = [(c, a.timeout) for c in a.cmds]
else:
    seq = DEFAULT_CMDS

rc = 0
for cmd, tmo in seq:
    if isinstance(tmo, str):
        tmo = a.timeout
    ser.write((cmd + '\r\n').encode())
    out, ok = read_until_prompt(float(tmo))
    emit('>>> ' + cmd + '\n' + out.decode('utf-8', 'replace'))
    if not ok:
        emit('### TIMEOUT waiting for prompt after: %s\n' % cmd)
        ser.write(b'\r\n')
        out2, ok2 = read_until_prompt(3.0)
        if out2:
            emit(out2.decode('utf-8', 'replace'))
        if not ok2:
            emit('### ABORT: board not responding to prompt\n')
            rc = 2
            break
        rc = 1

emit('### saved: %s\n' % log_path)
ser.close()
lf.close()
sys.exit(rc)