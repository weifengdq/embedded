#!/usr/bin/env python3
"""TC397 rev B TF card regression test (tc397_selftest firmware).

Covers the fixes for the intermittent TF-card failures on the rev B board:
  * selftest all (SD 32 KB write/verify) and repeated selftest
  * sd bench 4 / 8 (8 KB buffered multi-block writes, VERIFY-OK)
  * capacity from partition table / BPB and the explicit read probe
    (must be 124735488 sectors = 60906 MiB, never the old 49152 MiB)
  * out-of-range read (124735488) -> timeout + abort + re-init recovery:
    card must end in TRAN, sd init and selftest sd must still pass
  * 256 KB file write / verify / unlink
  * optional idle period followed by write (the original failure appeared
    right after the card had been idle for several minutes)
  * optional multi-boot cycles with a DAP reset before every cycle

Run under the bench lock, e.g.:
  flock /tmp/tc397_bench.lock python3 /home/z/temp/embedded/tc397/tools/revb_sd_test.py --cycles 3
The script itself does not use flock (like the other revb_* tools).
"""
import argparse, datetime, os, subprocess, sys, time

import serial

ROOT = '/home/z/temp/embedded/tc397'
PROMPT = b'letter:/$'
FLASHER = '/home/z/lz/tc387/ref/aurix_flasher_linux-master/linux/aurix_flasher'
EXPECT_SECTORS = 124735488
EXPECT_MIB = 60906

ap = argparse.ArgumentParser()
ap.add_argument('--port', default='/dev/ttyACM0')
ap.add_argument('--baud', type=int, default=921600)
ap.add_argument('--log', default='')
ap.add_argument('--cycles', type=int, default=1, help='boot cycles (DAP reset before each)')
ap.add_argument('--no-reset', action='store_true', help='do not reset before the first cycle')
ap.add_argument('--idle-sec', type=float, default=0.0, help='idle wait then write test (once, after cycles)')
ap.add_argument('--stress-mb', type=int, default=0, help='extra bench 8 loops totalling ~N MB')
ap.add_argument('--boot-timeout', type=float, default=25.0)
ap.add_argument('--timeout', type=float, default=60.0)
a = ap.parse_args()

log_path = a.log or os.path.join(ROOT, 'temp', 'revb_sd_test_' + datetime.datetime.now().strftime('%Y%m%d_%H%M%S') + '.log')
os.makedirs(os.path.dirname(log_path), exist_ok=True)
lf = open(log_path, 'w')
def emit(s):
    sys.stdout.write(s); sys.stdout.flush(); lf.write(s); lf.flush()

ser = serial.Serial(a.port, a.baud, timeout=0.1, exclusive=True)
ser.reset_input_buffer(); ser.reset_output_buffer()
emit('### log: %s\n' % log_path)

def read_until_prompt(timeout, initial=b''):
    buf = initial; end = time.time() + timeout
    while time.time() < end:
        n = ser.in_waiting
        if n:
            buf += ser.read(n)
            if buf.rstrip().endswith(PROMPT):
                time.sleep(0.05); buf += ser.read(ser.in_waiting); break
        else:
            time.sleep(0.015)
    return buf

def sync_prompt(timeout=5.0):
    ser.write(b'\r\n')
    return read_until_prompt(timeout)

def dap_reset():
    subprocess.run([FLASHER, '-id', '0', '-freq', '1000000', '-read', '0x80000000'],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=30)

def boot_and_wait():
    ser.reset_input_buffer()
    dap_reset()
    b = read_until_prompt(a.boot_timeout)
    if not b.rstrip().endswith(PROMPT):
        ser.write(b'\r\n')
        b += read_until_prompt(5.0)
    emit('=== BOOT ===\n' + b.decode('utf-8', 'replace'))
    return b

results = []
def check(name, ok, detail=''):
    results.append((name, bool(ok), detail))
    emit('[%s] %s%s\n' % ('PASS' if ok else 'FAIL', name, (': ' + detail) if detail else ''))

def cmd(c, timeout=None):
    t = a.timeout if timeout is None else timeout
    ser.write((c + '\r\n').encode())
    out = read_until_prompt(t)
    s = out.decode('utf-8', 'replace')
    emit('>>> ' + c + '\n' + s)
    return s

def run_cycle(idx):
    emit('\n########## CYCLE %d ##########\n' % idx)
    s = cmd('version', 10)
    check('version', 'TC397 Letter-Shell Firmware' in s and 'rev B' in s)
    s = cmd('sd init', 30)
    ok = ('disk_initialize(0) -> 0x00' in s) and ('f_mount -> OK' in s) and ('FS: FAT32' in s) \
         and ('Capacity: %d sectors' % EXPECT_SECTORS in s)
    check('sd init (capacity %d / 60906 MiB / FAT32)' % EXPECT_SECTORS, ok)
    s = cmd('sd st', 10)
    check('sd st TRAN', 'state=4 (TRAN)' in s and 'disk_status=0x00' in s)
    s = cmd('selftest all', 90)
    ok = ('SUMMARY: 9 PASS  0 FAIL  1 SKIP' in s) and ('OVERALL PASS' in s) \
         and ('7 SD CARD      PASS' in s) and ('verify=OK' in s)
    check('selftest all 9 PASS / 0 FAIL / 1 SKIP', ok)
    s = cmd('sd bench 4', 60)
    check('sd bench 4 (8 KB writes, VERIFY-OK)', 'write 0:/BENCH.BIN 4096 KB' in s and 'OK in' in s and 'VERIFY-OK' in s and 'FAILED' not in s)
    s = cmd('sd bench 8', 90)
    check('sd bench 8 (8 KB writes, VERIFY-OK)', 'write 0:/BENCH.BIN 8192 KB' in s and 'OK in' in s and 'VERIFY-OK' in s and 'FAILED' not in s)
    s = cmd('sd cap probe', 90)
    ok = ('capacity = %d sectors' % EXPECT_SECTORS in s) and ('source=read probe' in s) \
         and ('first rejected LBA 0x%08X' % EXPECT_SECTORS in s)
    check('sd cap probe (read probe 34 attempts)', ok)
    s = cmd('sd raw r 124735488 1', 60)
    check('out-of-range read fails cleanly (disk_read -> 1)', 'disk_read(lba=124735488,n=1) -> 1' in s)
    s = cmd('sd st', 10)
    check('card back in TRAN after out-of-range recovery', 'state=4 (TRAN)' in s and 'disk_status=0x00' in s)
    s = cmd('sd init', 30)
    check('sd init after recovery', 'disk_initialize(0) -> 0x00' in s and 'f_mount -> OK' in s)
    s = cmd('selftest sd', 30)
    check('selftest sd after recovery', '7 SD CARD      PASS' in s and 'verify=OK' in s)
    s = cmd('sd write 0:/SDTEST.BIN 256', 30)
    check('sd write 256 KB', 'write 0:/SDTEST.BIN 256 KB' in s and 'OK' in s)
    s = cmd('sd read 0:/SDTEST.BIN', 30)
    check('sd read 256 KB VERIFY-OK', 'VERIFY-OK' in s)
    s = cmd('sd rm 0:/SDTEST.BIN', 10)
    check('sd rm', "f_unlink('0:/SDTEST.BIN') -> OK" in s)
    s = cmd('sd regs', 10)
    check('sd regs clean', 'EISTR=0x0000' in s and 'FAIL' not in s)

# ---- main ----
sync_prompt()
if not a.no_reset:
    boot_and_wait()
for i in range(1, a.cycles + 1):
    if i > 1:
        boot_and_wait()
    run_cycle(i)

if a.stress_mb > 0:
    emit('\n########## STRESS (%d MB via sd bench 8) ##########\n' % a.stress_mb)
    loops = max(1, (a.stress_mb + 7) // 8)
    okall = True
    for i in range(loops):
        s = cmd('sd bench 8', 90)
        ok = ('write 0:/BENCH.BIN 8192 KB' in s and 'OK in' in s and 'VERIFY-OK' in s and 'FAILED' not in s)
        okall = okall and ok
        emit('  stress loop %d/%d %s\n' % (i + 1, loops, 'OK' if ok else 'FAIL'))
    check('write stress %d MB' % (loops * 8), okall)

if a.idle_sec > 0:
    emit('\n########## IDLE TEST (%.0f s idle then write) ##########\n' % a.idle_sec)
    time.sleep(a.idle_sec)
    s = cmd('sd init', 30)
    ok1 = ('disk_initialize(0) -> 0x00' in s and 'f_mount -> OK' in s)
    s = cmd('selftest sd', 30)
    ok2 = ('7 SD CARD      PASS' in s and 'verify=OK' in s)
    s = cmd('sd bench 4', 60)
    ok3 = ('write 0:/BENCH.BIN 4096 KB' in s and 'OK in' in s and 'VERIFY-OK' in s and 'FAILED' not in s)
    check('idle %.0f s: sd init' % a.idle_sec, ok1)
    check('idle %.0f s: selftest sd' % a.idle_sec, ok2)
    check('idle %.0f s: sd bench 4' % a.idle_sec, ok3)

fails = [r for r in results if not r[1]]
emit('\n### SUMMARY: %d/%d checks passed, %d failed\n' % (len(results) - len(fails), len(results), len(fails)))
for name, ok, detail in fails:
    emit('  FAILED: ' + name + ((' ' + detail) if detail else '') + '\n')
ser.close(); lf.close()
sys.exit(1 if fails else 0)