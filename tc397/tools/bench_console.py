#!/usr/bin/env python3
"""Serial console helper for TC397 rev B bench (run under flock /tmp/tc397_bench.lock)."""
import argparse, datetime, os, sys, time
import serial
PROMPT = b'letter:/$'
ap = argparse.ArgumentParser()
ap.add_argument('--port', default='/dev/ttyACM0'); ap.add_argument('--baud', type=int, default=921600)
ap.add_argument('-t', '--timeout', type=float, default=15.0)
ap.add_argument('--boot', type=float, default=0.0, help='read boot output for N sec before sending commands')
ap.add_argument('--sync', type=float, default=2.0, help='wait for prompt after sync CR/LF')
ap.add_argument('--log', default='')
ap.add_argument('cmds', nargs='*')
a = ap.parse_args()
log_path = a.log or os.path.join('/home/z/temp/embedded/tc397/temp', 'bench_console_' + datetime.datetime.now().strftime('%Y%m%d_%H%M%S') + '.log')
os.makedirs(os.path.dirname(log_path), exist_ok=True)
lf = open(log_path, 'w')
def emit(s):
    sys.stdout.write(s); sys.stdout.flush(); lf.write(s); lf.flush()
ser = serial.Serial(a.port, a.baud, timeout=0.1, exclusive=True)
ser.reset_input_buffer(); ser.reset_output_buffer()
emit('### log: %s\n' % log_path)
def read_until(pat, timeout, initial=b''):
    buf = initial; end = time.time() + timeout
    while time.time() < end:
        n = ser.in_waiting
        if n:
            buf += ser.read(n)
            if pat and buf.rstrip().endswith(pat):
                time.sleep(0.05); buf += ser.read(ser.in_waiting); break
        else:
            time.sleep(0.015)
    return buf
if a.boot > 0:
    b = read_until(PROMPT, a.boot)
    emit('=== BOOT ===\n' + b.decode('utf-8', 'replace'))
else:
    time.sleep(0.2); b = ser.read(ser.in_waiting)
    if b: emit(b.decode('utf-8', 'replace'))
# sync prompt
ser.write(b'\r\n'); sync = read_until(PROMPT, a.sync)
for c in a.cmds:
    ser.write((c + '\r\n').encode()); out = read_until(PROMPT, a.timeout)
    emit('>>> ' + c + '\n' + out.decode('utf-8', 'replace'))
ser.close(); lf.close()
print('### saved:', log_path)