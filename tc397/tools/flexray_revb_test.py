#!/usr/bin/env python3
"""tc397_flexray rev B (A+B channel) automated bench test.

Covers:
  * optional build (--build) and flash (--flash) of tc397_flexray
  * fr init ab / status / pins / regs / txact / txview evidence
  * fr test 10 a    (A-only isolation: channel B receives nothing)
  * fr test 10 b    (B-only isolation: channel A receives nothing)
  * fr test 10 ab   (A+B simultaneous: 10 rounds x 2 directions x 2 channels)
  * per-frame payload + MBS channel flag checks (chA/chB/RCIS), CERA/CERB, rxErr
  * fr recv + fr txview evidence after the A+B run
  * final fr status / fr regs in A+B mode

Bench lock: the whole flash+serial session is executed inside
/tmp/tc397_bench.lock.  Run EITHER
    python3 tools/flexray_revb_test.py --flash
(self-locks) OR inside an outer flock:
    flock /tmp/tc397_bench.lock python3 tools/flexray_revb_test.py --flash
(the script detects an inherited lock fd and does not lock twice).

Logs: temp/revb_fr_<timestamp>_{build,flash,boot,init_ab,pins,regs,txact,
status_ab,test_a,test_b,test_ab,recv,txview,final_status,final_regs,summary}.log
"""
import argparse
import datetime
import fcntl
import os
import re
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TEMP = os.path.join(ROOT, 'temp')
PROJ = os.path.join(ROOT, 'tc397_flexray')
LOCK_PATH = '/tmp/tc397_bench.lock'
PORT = '/dev/ttyACM0'
BAUD = 921600
PROMPT = b'letter:/$'

CHECKS = []
FAILED_PHASES = []


def check(phase, name, ok, detail=''):
    ok = bool(ok)
    CHECKS.append((phase, name, ok, detail))
    print(('  PASS' if ok else '  FAIL') + ' [%s] %s%s' % (phase, name, (' -- ' + detail) if detail else ''))
    return ok


def log(msg):
    print('[revb_fr] ' + msg, flush=True)


# ----------------------------------------------------------------------------
# lock handling
# ----------------------------------------------------------------------------
def lock_inherited():
    """True when our process (or parent, e.g. flock(1)) already holds LOCK_PATH."""
    try:
        for name in os.listdir('/proc/self/fd'):
            try:
                if os.readlink('/proc/self/fd/' + name) == LOCK_PATH:
                    return True
            except OSError:
                pass
    except OSError:
        pass
    return False


def acquire_bench_lock():
    if lock_inherited():
        log('bench lock already held (inherited fd, outer flock)')
        return None
    log('waiting for bench lock %s ...' % LOCK_PATH)
    f = open(LOCK_PATH, 'w')
    fcntl.flock(f.fileno(), fcntl.LOCK_EX)
    log('bench lock acquired')
    return f


# ----------------------------------------------------------------------------
# serial console
# ----------------------------------------------------------------------------
class Bench:
    def __init__(self, ts):
        self.ts = ts
        self.ser = None

    def open(self):
        import serial
        self.ser = serial.Serial(PORT, BAUD, timeout=0.1, exclusive=True)
        self.ser.reset_input_buffer()
        self.ser.reset_output_buffer()

    def close(self):
        if self.ser is not None:
            try:
                self.ser.close()
            except Exception:
                pass
            self.ser = None

    def read_until(self, pat, timeout, initial=b''):
        buf = initial
        end = time.time() + timeout
        while time.time() < end:
            n = self.ser.in_waiting
            if n:
                buf += self.ser.read(n)
                if pat in buf:
                    time.sleep(0.06)
                    n2 = self.ser.in_waiting
                    if n2:
                        buf += self.ser.read(n2)
                    return buf, True
            else:
                time.sleep(0.01)
        return buf, False

    def capture_boot(self, seconds):
        data = b''
        end = time.time() + seconds
        while time.time() < end:
            n = self.ser.in_waiting
            if n:
                data += self.ser.read(min(n, 8192))
            else:
                time.sleep(0.02)
        logp = os.path.join(TEMP, 'revb_fr_%s_boot.log' % self.ts)
        with open(logp, 'wb') as f:
            f.write(data)
        return logp, data

    def sync(self, total_timeout=35.0):
        end = time.time() + total_timeout
        while time.time() < end:
            self.ser.write(b'\r\n')
            self.ser.flush()
            buf, ok = self.read_until(PROMPT, 1.2)
            if ok:
                # drain any extra prompt bytes
                time.sleep(0.1)
                if self.ser.in_waiting:
                    self.ser.read(self.ser.in_waiting)
                return True
            time.sleep(0.25)
        return False

    def cmd(self, command, timeout=15.0, retries=3):
        last = ''
        for attempt in range(retries):
            self.ser.reset_input_buffer()
            self.ser.write((command + '\r\n').encode())
            self.ser.flush()
            buf, ok = self.read_until(PROMPT, timeout)
            text = buf.decode('utf-8', 'replace')
            if ok and ('Return:' in text) and ('Command not Found' not in text):
                return text, True
            last = text
            time.sleep(0.3)
        return last, False


# ----------------------------------------------------------------------------
# run a phase (list of commands) and save its log
# ----------------------------------------------------------------------------
def run_phase(bench, ts, phase, cmds):
    logp = os.path.join(TEMP, 'revb_fr_%s_%s.log' % (ts, phase))
    chunks = []
    with open(logp, 'w') as lf:
        lf.write('# phase: %s\n# date: %s\n' % (phase, datetime.datetime.now().isoformat(timespec='seconds')))
        for cmd, tmo in cmds:
            lf.write('\n### CMD: %s\n' % cmd)
            lf.flush()
            text, ok = bench.cmd(cmd, timeout=tmo)
            lf.write(text)
            lf.write('\n')
            lf.flush()
            chunks.append((cmd, text, ok))
            log('[%s] %s -> %s' % (phase, cmd, 'ok' if ok else 'TIMEOUT/no-Return'))
    combined = '\n'.join(t for _, t, _ in chunks)
    return logp, chunks, combined


# ----------------------------------------------------------------------------
# parsers / expectation helpers
# ----------------------------------------------------------------------------
RE_BOOT = re.compile(r'FR(\d)\(ERAY\d\) boot: rc=(-?\d+)@(\w+) poc=(\d+)\(([^)]+)\) SUCC1=0x([0-9A-Fa-f]{8}) CCSV=0x([0-9A-Fa-f]{8}) EIR=0x([0-9A-Fa-f]{8})')
RE_OK = re.compile(r'\[(\d+)\] (FR0->FR1|FR1->FR0) slot(\d+) ch([AB]) OK: chA=(\d) chB=(\d) RCIS=(\d) len=(\d+) MBS=0x([0-9A-Fa-f]{8}) data=([0-9A-Fa-f]+)')
RE_PASS = re.compile(r'FR selftest\[(A\+B|A-only|B-only)\]: (PASS|FAIL) \((\d+) rounds, (\d+) fails, errFails=(\d+)\)')
RE_STATS = re.compile(r'stats FR(\d)\(ERAY\d\): txOk=(\d+) rxOkA=(\d+) rxOkB=(\d+) rxErr=(\d+) CERA=(\d+) CERB=(\d+) chMismatch=(\d+)')
RE_ST_HDR = re.compile(r'FR(\d)\(ERAY\d\): POC=(\d+)\(([^)]+)\) CCSV=0x([0-9A-Fa-f]{8}) SUCC1=0x([0-9A-Fa-f]{8}) EIR=0x([0-9A-Fa-f]{8}) SIR=0x([0-9A-Fa-f]{8})')
RE_ST_FLAGS = re.compile(r'CCHA=(\d) CCHB=(\d) RISA=(\d) RISB=(\d) CUST1=0x([0-9A-Fa-f]{8}) CERA=(\d) CERB=(\d) TEST1=0x([0-9A-Fa-f]{8})')
RE_ST_CNT = re.compile(r'txOk=(\d+) txBusy=(\d+) rxOk=(\d+)\(A=(\d+),B=(\d+)\) rxErr=(\d+)\(A=(\d+),B=(\d+)\) rxNull=(\d+)\(A=(\d+),B=(\d+)\) chMismatch=(\d+)')
RE_PINS_IOCR = re.compile(r'P02_IOCR0=0x([0-9A-Fa-f]{8}) P02_IOCR4=0x([0-9A-Fa-f]{8}) P14_IOCR4=0x([0-9A-Fa-f]{8}) P14_IOCR8=0x([0-9A-Fa-f]{8})')
RE_PINS_MASK = re.compile(r'P02 sticky-high mask=0x([0-9A-Fa-f]+).*?P14 sticky-high mask=0x([0-9A-Fa-f]+)', re.S)
RE_PINS_CUST = re.compile(r'CUST1 FR(\d)\(ERAY\d\)=0x([0-9A-Fa-f]{8}) RISA=(\d) RISB=(\d)')
RE_TXACT = re.compile(r'FR(\d)\(ERAY\d\): AOA=(\d) AOB=(\d) RXA=(\d) RXB=(\d) TXA=(\d) TXB=(\d) TXENA=(\d) TXENB=(\d) CERA (\d+)->(\d+) CERB (\d+)->(\d+) ACC=0x([0-9A-Fa-f]{8})')
RE_RECV = re.compile(r'FR(\d)\(ERAY\d\) last RX ch([AB]): slot=(\d+) cycle=(\d+) len=(\d+) chA=(\d) chB=(\d) RCIS=(\d) MBS=0x([0-9A-Fa-f]{8}) seq=(\d+) data=([0-9A-Fa-f]+)')
RE_TV_HDR = re.compile(r'FR(\d)\(ERAY\d\) buf(\d): RDHS1=0x([0-9A-Fa-f]{8}) RDHS2=0x([0-9A-Fa-f]{8}) RDHS3=0x([0-9A-Fa-f]{8}) MBS=0x([0-9A-Fa-f]{8}) MHDS=0x([0-9A-Fa-f]{8}) D0=0x([0-9A-Fa-f]{8}) D1=0x([0-9A-Fa-f]{8})')
RE_TV_FIELDS = re.compile(r'FID=(\d+) CYC=(\d+) CHA=(\d) CHB=(\d) CFG=(\d) PPIT=(\d) TXM=(\d) MBI=(\d) PLC=(\d+) CRC=0x([0-9A-Fa-f]+) DP=0x([0-9A-Fa-f]+)')
RE_TV_MBS = re.compile(r'MBS: VFRA=(\d) VFRB=(\d) SEOA=(\d) SEOB=(\d) CEOA=(\d) CEOB=(\d) SVOA=(\d) SVOB=(\d) TCIA=(\d) TCIB=(\d) MLST=(\d) FTA=(\d) FTB=(\d) RCIS=(\d) NFIS=(\d) CCS=(\d+)')
RE_TV_RC = re.compile(r'apply setslot rc: buf0=(-?\d+) buf1=(-?\d+) buf2=(-?\d+) buf3=(-?\d+) buf4=(-?\d+)')
RE_REGS_HDR = re.compile(r'FR(\d)\(ERAY\d\): SUCC1=0x([0-9A-Fa-f]{8}) CCSV=0x([0-9A-Fa-f]{8}) CCEV=0x([0-9A-Fa-f]{8}) EIR=0x([0-9A-Fa-f]{8}) SIR=0x([0-9A-Fa-f]{8}) TEST1=0x([0-9A-Fa-f]{8}) MHDS=0x([0-9A-Fa-f]{8}) ACS=0x([0-9A-Fa-f]{8}) FSR=0x([0-9A-Fa-f]{8}) CUST1=0x([0-9A-Fa-f]{8})')
RE_REGS_FLAGS = re.compile(r'NDAT1=0x([0-9A-Fa-f]{8}) TXRQ1=0x([0-9A-Fa-f]{8}) \| CCHA=(\d) CCHB=(\d) RISA=(\d) RISB=(\d) CERA=(\d) CERB=(\d) AOA=(\d) AOB=(\d) TXA=(\d) TXB=(\d) TXENA=(\d) TXENB=(\d)')
RE_CODING = re.compile(r'FR selftest: coding errors \(TEST1 read-clear\): startup FR0 CERA=(\d+) CERB=(\d+) FR1 CERA=(\d+) CERB=(\d+) \| test-window FR0 CERA=(\d+) CERB=(\d+) FR1 CERA=(\d+) CERB=(\d+)')
RE_STARTUP_CE = re.compile(r'FR selftest: startup coding errors \(TEST1 read-clear\) FR0 CERA=(\d+) CERB=(\d+) \| FR1 CERA=(\d+) CERB=(\d+)')

MODE_INFO = {
    'ab': {'name': 'A+B', 'chs': ['A', 'B'], 'ccha': 1, 'cchb': 1},
    'a': {'name': 'A-only', 'chs': ['A'], 'ccha': 1, 'cchb': 0},
    'b': {'name': 'B-only', 'chs': ['B'], 'ccha': 0, 'cchb': 1},
}
EXPECT_RISA_RISB = {0: (2, 2), 1: (0, 0)}


def expected_payload(direction, r):
    if direction == 'FR0->FR1':
        return bytes((r * 16 + i) & 0xFF for i in range(16))
    return bytes((~((r * 16 + i) & 0xFF)) & 0xFF for i in range(16))


def parse_status(text):
    """Return list of dicts per status block (in order FR0, FR1)."""
    lines = text.splitlines()
    blocks = []
    i = 0
    while i < len(lines):
        m = RE_ST_HDR.search(lines[i])
        if m:
            blk = {'node': int(m.group(1)), 'poc': int(m.group(2)), 'poc_name': m.group(3),
                   'ccsv': int(m.group(4), 16), 'succ1': int(m.group(5), 16),
                   'eir': int(m.group(6), 16), 'sir': int(m.group(7), 16)}
            j = i + 1
            while j < len(lines) and j <= i + 3:
                mf = RE_ST_FLAGS.search(lines[j])
                mc = RE_ST_CNT.search(lines[j])
                if mf:
                    blk.update({'ccha': int(mf.group(1)), 'cchb': int(mf.group(2)),
                                'risa': int(mf.group(3)), 'risb': int(mf.group(4)),
                                'cust1': int(mf.group(5), 16), 'cera': int(mf.group(6)),
                                'cerb': int(mf.group(7)), 'test1': int(mf.group(8), 16)})
                if mc:
                    blk.update({'txOk': int(mc.group(1)), 'txBusy': int(mc.group(2)),
                                'rxOk': int(mc.group(3)), 'rxOkA': int(mc.group(4)),
                                'rxOkB': int(mc.group(5)), 'rxErr': int(mc.group(6)),
                                'rxErrA': int(mc.group(7)), 'rxErrB': int(mc.group(8)),
                                'rxNull': int(mc.group(9)), 'rxNullA': int(mc.group(10)),
                                'rxNullB': int(mc.group(11)), 'chMismatch': int(mc.group(12))})
                j += 1
            blocks.append(blk)
            i = j
        else:
            i += 1
    return blocks


# ----------------------------------------------------------------------------
# verification
# ----------------------------------------------------------------------------
def verify_boot(phase, text, mode):
    exp = MODE_INFO[mode]
    boots = list(RE_BOOT.finditer(text))
    check(phase, 'two node boot lines', len(boots) == 2, 'found %d' % len(boots))
    for m in boots:
        node = int(m.group(0)[2])
        rc, step, poc, poc_name = int(m.group(2)), m.group(3), int(m.group(4)), m.group(5)
        succ1 = int(m.group(6), 16)
        ccsv = int(m.group(7), 16)
        eir = int(m.group(8), 16)
        check(phase, 'FR%d boot rc=0@OK' % node, rc == 0 and step == 'OK', 'rc=%d@%s' % (rc, step))
        check(phase, 'FR%d POC=NORMAL_ACTIVE' % node, poc == 2 and poc_name == 'NORMAL_ACTIVE',
              'poc=%d(%s)' % (poc, poc_name))
        ccha = (succ1 >> 26) & 1
        cchb = (succ1 >> 27) & 1
        check(phase, 'FR%d SUCC1.CCHA/CCHB=%d/%d' % (node, exp['ccha'], exp['cchb']),
              ccha == exp['ccha'] and cchb == exp['cchb'],
              'SUCC1=0x%08X CCSV=0x%08X EIR=0x%08X' % (succ1, ccsv, eir))


def verify_status(phase, text, mode, require_poc_normal=True, require_eir_zero=False,
                  require_rx_channels=False, allow_rx_zero=True):
    exp = MODE_INFO[mode]
    blocks = parse_status(text)
    check(phase, 'two status blocks', len(blocks) == 2, 'found %d' % len(blocks))
    for blk in blocks:
        n = blk['node']
        if require_poc_normal:
            check(phase, 'FR%d POC=NORMAL_ACTIVE' % n, blk['poc'] == 2 and blk['poc_name'] == 'NORMAL_ACTIVE',
                  'POC=%d(%s)' % (blk['poc'], blk['poc_name']))
        check(phase, 'FR%d CCHA/CCHB=%d/%d' % (n, exp['ccha'], exp['cchb']),
              blk.get('ccha') == exp['ccha'] and blk.get('cchb') == exp['cchb'],
              'CCHA=%s CCHB=%s SUCC1=0x%08X' % (blk.get('ccha'), blk.get('cchb'), blk['succ1']))
        risa, risb = EXPECT_RISA_RISB[n]
        check(phase, 'FR%d RISA/RISB=%d/%d' % (n, risa, risb),
              blk.get('risa') == risa and blk.get('risb') == risb,
              'RISA=%s RISB=%s CUST1=0x%08X' % (blk.get('risa'), blk.get('risb'), blk.get('cust1', 0)))
        check(phase, 'FR%d CERA=0 CERB=0' % n, blk.get('cera') == 0 and blk.get('cerb') == 0,
              'CERA=%s CERB=%s TEST1=0x%08X' % (blk.get('cera'), blk.get('cerb'), blk.get('test1', 0)))
        check(phase, 'FR%d rxErr=0' % n, blk.get('rxErr') == 0,
              'rxErr=%s(A=%s,B=%s) rxOk=%s(A=%s,B=%s) txOk=%s chMismatch=%s' % (
                  blk.get('rxErr'), blk.get('rxErrA'), blk.get('rxErrB'),
                  blk.get('rxOk'), blk.get('rxOkA'), blk.get('rxOkB'),
                  blk.get('txOk'), blk.get('chMismatch')))
        check(phase, 'FR%d rxChMismatch=0' % n, blk.get('chMismatch') == 0, 'chMismatch=%s' % blk.get('chMismatch'))
        if require_eir_zero:
            check(phase, 'FR%d EIR=0 (startup transient cleared)' % n, blk['eir'] == 0,
                  'EIR=0x%08X CCSV=0x%08X SIR=0x%08X' % (blk['eir'], blk['ccsv'], blk['sir']))
        if require_rx_channels:
            if mode == 'ab':
                check(phase, 'FR%d rxOkA>0 and rxOkB>0' % n,
                      blk.get('rxOkA', 0) > 0 and blk.get('rxOkB', 0) > 0,
                  'rxOkA=%s rxOkB=%s' % (blk.get('rxOkA'), blk.get('rxOkB')))
            elif mode == 'a':
                check(phase, 'FR%d rxOkA>0, rxOkB=0 (B isolated)' % n,
                      blk.get('rxOkA', 0) > 0 and blk.get('rxOkB', 0) == 0,
                  'rxOkA=%s rxOkB=%s' % (blk.get('rxOkA'), blk.get('rxOkB')))
            else:
                check(phase, 'FR%d rxOkB>0, rxOkA=0 (A isolated)' % n,
                      blk.get('rxOkB', 0) > 0 and blk.get('rxOkA', 0) == 0,
                  'rxOkA=%s rxOkB=%s' % (blk.get('rxOkA'), blk.get('rxOkB')))
    return blocks


def verify_test(phase, text, mode, rounds):
    exp = MODE_INFO[mode]
    exp_name = exp['name']
    chs = exp['chs']
    # bring-up
    check(phase, 'bring-up not marked FAILED', 'FR selftest[%s]: bring-up FAILED' % exp_name not in text)
    verify_boot(phase, text, mode)
    mode_line = 'FR selftest: mode=%s (A=%s B=%s), both nodes NORMAL, %d rounds each direction' % (
        exp_name, 'on' if mode != 'b' else 'off', 'on' if mode != 'a' else 'off', rounds)
    check(phase, 'selftest mode line', mode_line in text, mode_line)

    # failure markers
    for marker in ('MISMATCH/TIMEOUT', 'CHANNEL-FLAG MISMATCH', 'TEST-WINDOW CODING ERRORS', 'RX ERRORS',
                   'ISOLATION FAIL', 'CHANNEL MISSING', 'send FAILED'):
        check(phase, 'no "%s"' % marker, marker not in text)

    # TEST1.CERA/CERB are read-clear: startup transient and test window are
    # reported separately; the verdict requires the test-window value to be 0.
    mc = RE_CODING.search(text)
    if check(phase, 'coding-error line found (startup vs test-window)', mc is not None):
        st_vals = [int(mc.group(i)) for i in range(1, 5)]
        tw_vals = [int(mc.group(i)) for i in range(5, 9)]
        check(phase, 'test-window coding errors all 0 (CERA/CERB, both nodes)', all(v == 0 for v in tw_vals),
              'startup=%s test-window=%s' % (st_vals, tw_vals))
        log('[%s] coding errors (read-clear): startup=%s test-window=%s' % (phase, st_vals, tw_vals))
    ms = RE_STARTUP_CE.search(text)
    check(phase, 'startup coding-error line recorded', ms is not None,
          ('startup=' + str([int(ms.group(i)) for i in range(1, 5)])) if ms else 'not found')

    # per-round per-channel OK lines
    oks = list(RE_OK.finditer(text))
    seen = {}
    for m in oks:
        r = int(m.group(1))
        direction = m.group(2)
        slot = int(m.group(3))
        ch = m.group(4)
        chA, chB, rcis, plen = int(m.group(5)), int(m.group(6)), int(m.group(7)), int(m.group(8))
        data = bytes.fromhex(m.group(10))
        key = (r, direction, ch)
        seen[key] = {'chA': chA, 'chB': chB, 'rcis': rcis, 'len': plen, 'data': data,
                     'mbs': int(m.group(9), 16), 'slot': slot}
    exp_keys = set()
    for r in range(rounds):
        for direction in ('FR0->FR1', 'FR1->FR0'):
            for ch in chs:
                exp_keys.add((r, direction, ch))
    check(phase, 'OK frame count == %d' % len(exp_keys), set(seen.keys()) == exp_keys,
          'got %d, expected %d, missing=%s extra=%s' % (
              len(seen), len(exp_keys), sorted(exp_keys - set(seen.keys()))[:5],
              sorted(set(seen.keys()) - exp_keys)[:5]))
    bad_payload = []
    bad_flags = []
    for key in sorted(exp_keys):
        r, direction, ch = key
        rec = seen.get(key)
        if rec is None:
            continue
        want = expected_payload(direction, r)
        if rec['data'] != want or rec['len'] != 16:
            bad_payload.append((key, rec['data'].hex(), want.hex()))
        want_slot = 11 if direction == 'FR0->FR1' else 12
        if rec['slot'] != want_slot:
            bad_flags.append((key, 'slot', rec['slot'], want_slot))
        if ch == 'A':
            if not (rec['chA'] == 1 and rec['chB'] == 0 and rec['rcis'] == 1):
                bad_flags.append((key, 'flags', (rec['chA'], rec['chB'], rec['rcis']), (1, 0, 1)))
        else:
            if not (rec['chA'] == 0 and rec['chB'] == 1 and rec['rcis'] == 0):
                bad_flags.append((key, 'flags', (rec['chA'], rec['chB'], rec['rcis']), (0, 1, 0)))
    check(phase, 'all %d frame payloads match expected pattern (16 B)' % len(exp_keys), not bad_payload,
          str(bad_payload[:3]))
    check(phase, 'all frames carry correct slot + channel flags (chA/chB/RCIS)', not bad_flags,
          str(bad_flags[:3]))
    if mode == 'ab':
        mismatch = []
        for r in range(rounds):
            for direction in ('FR0->FR1', 'FR1->FR0'):
                a = seen.get((r, direction, 'A'))
                b = seen.get((r, direction, 'B'))
                if a and b and a['data'] != b['data']:
                    mismatch.append((r, direction))
        check(phase, 'channel A data == channel B data for every round/direction', not mismatch, str(mismatch[:3]))

    # PASS line
    mp = RE_PASS.search(text)
    if check(phase, 'PASS summary line found', mp is not None):
        ok = (mp.group(1) == exp_name and mp.group(2) == 'PASS' and int(mp.group(3)) == rounds
              and int(mp.group(4)) == 0 and int(mp.group(5)) == 0)
        check(phase, 'selftest %s PASS (%d rounds, 0 fails, errFails=0)' % (exp_name, rounds), ok, mp.group(0))

    # stats lines
    stats = list(RE_STATS.finditer(text))
    check(phase, 'two stats lines', len(stats) == 2, 'found %d' % len(stats))
    for m in stats:
        n = int(m.group(1))
        txOk, rxOkA, rxOkB = int(m.group(2)), int(m.group(3)), int(m.group(4))
        rxErr, cera, cerb, chmis = int(m.group(5)), int(m.group(6)), int(m.group(7)), int(m.group(8))
        check(phase, 'FR%d txOk=%d' % (n, rounds), txOk == rounds, 'txOk=%d' % txOk)
        check(phase, 'FR%d rxErr=0 CERA=0 CERB=0 chMismatch=0' % n,
              rxErr == 0 and cera == 0 and cerb == 0 and chmis == 0,
              'rxErr=%d CERA=%d CERB=%d chMismatch=%d' % (rxErr, cera, cerb, chmis))
        if mode == 'ab':
            check(phase, 'FR%d rxOkA>0, rxOkB>0' % n, rxOkA > 0 and rxOkB > 0,
                  'rxOkA=%d rxOkB=%d' % (rxOkA, rxOkB))
        elif mode == 'a':
            check(phase, 'FR%d rxOkA>0, rxOkB=0 (B isolated)' % n, rxOkA > 0 and rxOkB == 0,
                  'rxOkA=%d rxOkB=%d' % (rxOkA, rxOkB))
        else:
            check(phase, 'FR%d rxOkB>0, rxOkA=0 (A isolated)' % n, rxOkB > 0 and rxOkA == 0,
                  'rxOkA=%d rxOkB=%d' % (rxOkA, rxOkB))

    # status printed by selftest at the end
    blocks = parse_status(text)
    check(phase, 'end-of-test status blocks', len(blocks) == 2, 'found %d' % len(blocks))
    for blk in blocks:
        n = blk['node']
        risa, risb = EXPECT_RISA_RISB[n]
        check(phase, 'FR%d end status CCHA/CCHB/RISA/RISB/CERA/CERB/EIR' % n,
              blk.get('ccha') == exp['ccha'] and blk.get('cchb') == exp['cchb']
              and blk.get('risa') == risa and blk.get('risb') == risb
              and blk.get('cera') == 0 and blk.get('cerb') == 0 and blk['eir'] == 0,
              'CCHA=%s CCHB=%s RISA=%s RISB=%s CERA=%s CERB=%s EIR=0x%08X CCSV=0x%08X SUCC1=0x%08X' % (
                  blk.get('ccha'), blk.get('cchb'), blk.get('risa'), blk.get('risb'),
                  blk.get('cera'), blk.get('cerb'), blk['eir'], blk['ccsv'], blk['succ1']))


def verify_pins(phase, text):
    m = RE_PINS_IOCR.search(text)
    if check(phase, 'IOCR line found', m is not None):
        vals = [int(m.group(i), 16) for i in range(1, 5)]
        want = [0x00B000B0, 0x0000B0B0, 0x00B8B800, 0x00B8B800]
        check(phase, 'P02_IOCR0/P02_IOCR4/P14_IOCR4/P14_IOCR8 mux values',
              vals == want, 'got ' + '/'.join('0x%08X' % v for v in vals) + ' want ' + '/'.join('0x%08X' % v for v in want))
    mm = RE_PINS_MASK.search(text)
    if check(phase, 'sticky-high mask line found', mm is not None):
        p02 = int(mm.group(1), 16)
        p14 = int(mm.group(2), 16)
        check(phase, 'all 12 FlexRay pins seen high (idle/activity)', p02 == 0x3F and p14 == 0x7E0,
              'P02=0x%X P14=0x%X' % (p02, p14))
    cust = list(RE_PINS_CUST.finditer(text))
    check(phase, 'two CUST1 lines', len(cust) == 2, 'found %d' % len(cust))
    for m in cust:
        n = int(m.group(1))
        risa, risb = int(m.group(3)), int(m.group(4))
        exp = EXPECT_RISA_RISB[n]
        check(phase, 'FR%d CUST1 RISA/RISB=%d/%d' % (n, exp[0], exp[1]), (risa, risb) == exp,
              'CUST1=0x%s RISA=%d RISB=%d' % (m.group(2), risa, risb))


def verify_regs(phase, text, mode, require_eir_zero=False):
    exp = MODE_INFO[mode]
    lines = text.splitlines()
    rows = []
    for i, ln in enumerate(lines):
        m = RE_REGS_HDR.search(ln)
        if not m:
            continue
        rec = {'node': int(m.group(1)), 'succ1': int(m.group(2), 16), 'ccsv': int(m.group(3), 16),
               'ccev': int(m.group(4), 16), 'eir': int(m.group(5), 16), 'sir': int(m.group(6), 16),
               'test1': int(m.group(7), 16), 'mhds': int(m.group(8), 16),
               'acs': int(m.group(9), 16), 'fsr': int(m.group(10), 16), 'cust1': int(m.group(11), 16)}
        for j in range(i + 1, min(i + 3, len(lines))):
            mf = RE_REGS_FLAGS.search(lines[j])
            if mf:
                rec.update({'ndat1': int(mf.group(1), 16), 'txrq1': int(mf.group(2), 16),
                            'ccha': int(mf.group(3)), 'cchb': int(mf.group(4)),
                            'risa': int(mf.group(5)), 'risb': int(mf.group(6)),
                            'cera': int(mf.group(7)), 'cerb': int(mf.group(8)),
                            'aoa': int(mf.group(9)), 'aob': int(mf.group(10)),
                            'txa': int(mf.group(11)), 'txb': int(mf.group(12)),
                            'txena': int(mf.group(13)), 'txenb': int(mf.group(14))})
                break
        rows.append(rec)
    check(phase, 'two regs blocks', len(rows) == 2, 'found %d' % len(rows))
    for r in rows:
        n = r['node']
        risa, risb = EXPECT_RISA_RISB[n]
        ccha = (r['succ1'] >> 26) & 1
        cchb = (r['succ1'] >> 27) & 1
        check(phase, 'FR%d SUCC1/CUST1 CCHA/CCHB/RISA/RISB' % n,
              ccha == exp['ccha'] and cchb == exp['cchb'] and r.get('risa') == risa and r.get('risb') == risb,
              'SUCC1=0x%08X CUST1=0x%08X CCHA=%s/%s CCHB=%s/%s RISA=%s RISB=%s' % (
                  r['succ1'], r['cust1'], ccha, r.get('ccha'), cchb, r.get('cchb'), r.get('risa'), r.get('risb')))
        check(phase, 'FR%d CERA=0 CERB=0' % n, r.get('cera') == 0 and r.get('cerb') == 0,
              'CERA=%s CERB=%s TEST1=0x%08X' % (r.get('cera'), r.get('cerb'), r['test1']))
        if require_eir_zero:
            check(phase, 'FR%d EIR=0' % n, r['eir'] == 0, 'EIR=0x%08X CCSV=0x%08X SIR=0x%08X' % (
                r['eir'], r['ccsv'], r['sir']))
        log('[%s] FR%d regs: SUCC1=0x%08X CCSV=0x%08X CCEV=0x%08X EIR=0x%08X SIR=0x%08X TEST1=0x%08X MHDS=0x%08X ACS=0x%08X FSR=0x%08X CUST1=0x%08X' % (
            phase, n, r['succ1'], r['ccsv'], r['ccev'], r['eir'], r['sir'], r['test1'], r['mhds'], r['acs'], r['fsr'], r['cust1']))
    return rows


def verify_txact(phase, text):
    rows = list(RE_TXACT.finditer(text))
    check(phase, 'two txact lines', len(rows) == 2, 'found %d' % len(rows))
    for m in rows:
        n = int(m.group(1))
        aoa, aob, rxa, rxb, txa, txb, txena, txenb = [int(m.group(i)) for i in range(2, 10)]
        cera0, cera1, cerb0, cerb1 = [int(m.group(i)) for i in range(10, 14)]
        check(phase, 'FR%d TEST1 AOA=1 AOB=1 (activity on both channels)' % n,
              aoa == 1 and aob == 1, 'AOA=%d AOB=%d ACC=0x%s' % (aoa, aob, m.group(14)))
        check(phase, 'FR%d CERA 0->0 CERB 0->0' % n,
              cera0 == 0 and cera1 == 0 and cerb0 == 0 and cerb1 == 0,
              'CERA %d->%d CERB %d->%d' % (cera0, cera1, cerb0, cerb1))
        log('[%s] FR%d TEST1 pin readback RXA=%d RXB=%d TXA=%d TXB=%d TXENA=%d TXENB=%d' % (
            phase, n, rxa, rxb, txa, txb, txena, txenb))


def parse_txviews(text):
    lines = text.splitlines()
    out = {}
    for i, ln in enumerate(lines):
        m = RE_TV_HDR.search(ln)
        if not m:
            continue
        node, buf = int(m.group(1)), int(m.group(2))
        rec = {'mbs': int(m.group(6), 16), 'd0': int(m.group(8), 16), 'd1': int(m.group(9), 16)}
        for j in range(i + 1, min(i + 5, len(lines))):
            mf = RE_TV_FIELDS.search(lines[j])
            if mf and 'fid' not in rec:
                rec.update({'fid': int(mf.group(1)), 'cyc': int(mf.group(2)),
                            'cha': int(mf.group(3)), 'chb': int(mf.group(4)),
                            'cfg': int(mf.group(5)), 'plc': int(mf.group(9)),
                            'dp': int(mf.group(11), 16)})
            mb = RE_TV_MBS.search(lines[j])
            if mb and 'vfRA' not in rec:
                rec.update({'vfRA': int(mb.group(1)), 'vfRB': int(mb.group(2)),
                            'fta': int(mb.group(12)), 'ftb': int(mb.group(13)),
                            'rcis': int(mb.group(14)), 'nfis': int(mb.group(15))})
        out[(node, buf)] = rec
    return out


def verify_txview(phase, text, last_round):
    tvs = parse_txviews(text)
    # TX buffer 0 on both nodes: CHA=1 CHB=1, FTA=1 FTB=1 => same frame sent on A and B
    for node, slot in ((0, 11), (1, 12)):
        tv = tvs.get((node, 0))
        if not check(phase, 'FR%d buf0 txview present' % node, tv is not None):
            continue
        check(phase, 'FR%d buf0 TX header FID=%d CHA=1 CHB=1 CFG=1' % (node, slot),
              tv.get('fid') == slot and tv.get('cha') == 1 and tv.get('chb') == 1 and tv.get('cfg') == 1,
              'FID=%s CHA=%s CHB=%s CFG=%s PLC=%s DP=0x%X' % (
                  tv.get('fid'), tv.get('cha'), tv.get('chb'), tv.get('cfg'), tv.get('plc'), tv.get('dp', 0)))
        check(phase, 'FR%d buf0 MBS FTA=1 FTB=1 (frame transmitted on A and B)' % node,
              tv.get('fta') == 1 and tv.get('ftb') == 1, 'MBS=0x%08X FTA=%s FTB=%s' % (
                  tv.get('mbs', 0), tv.get('fta'), tv.get('ftb')))
    # RX buffer headers + per-channel MBS flags
    exp_hdr = {
        (0, 1): (11, 1, 0), (0, 2): (11, 0, 1), (0, 3): (12, 1, 0), (0, 4): (12, 0, 1),
        (1, 1): (11, 1, 0), (1, 2): (11, 0, 1),
    }
    for key, (fid, cha, chb) in exp_hdr.items():
        tv = tvs.get(key)
        if not check(phase, 'FR%d buf%d txview present' % key, tv is not None):
            continue
        check(phase, 'FR%d buf%d RX header FID=%d CHA=%d CHB=%d' % (key[0], key[1], fid, cha, chb),
              tv.get('fid') == fid and tv.get('cha') == cha and tv.get('chb') == chb,
              'FID=%s CHA=%s CHB=%s' % (tv.get('fid'), tv.get('cha'), tv.get('chb')))
    # peer-received buffers: FR0 buf3/4 (slot12 from FR1), FR1 buf1/2 (slot11 from FR0)
    exp_rx = {
        (0, 3): (1, 0, 1, 12), (0, 4): (0, 1, 0, 12),
        (1, 1): (1, 0, 1, 11), (1, 2): (0, 1, 0, 11),
    }
    for key, (vfRA, vfRB, rcis, slot) in exp_rx.items():
        tv = tvs.get(key)
        if tv is None:
            continue
        check(phase, 'FR%d buf%d RX MBS VFRA=%d VFRB=%d RCIS=%d NFIS=1' % (key[0], key[1], vfRA, vfRB, rcis),
              tv.get('vfRA') == vfRA and tv.get('vfRB') == vfRB and tv.get('rcis') == rcis and tv.get('nfis') == 1,
              'VFRA=%s VFRB=%s RCIS=%s NFIS=%s MBS=0x%08X' % (
                  tv.get('vfRA'), tv.get('vfRB'), tv.get('rcis'), tv.get('nfis'), tv.get('mbs', 0)))
    # channel A and B payload equality on the same received slot (last round)
    a = tvs.get((0, 3))
    b = tvs.get((0, 4))
    if a and b:
        want = expected_payload('FR1->FR0', last_round)
        w0 = int.from_bytes(want[0:4], 'little')
        check(phase, 'FR0 slot12 chA/chB received data equal and match round %d payload' % last_round,
              a.get('d0') == b.get('d0') == w0,
              'chA D0=0x%08X chB D0=0x%08X want=0x%08X' % (a.get('d0', 0), b.get('d0', 0), w0))
    a = tvs.get((1, 1))
    b = tvs.get((1, 2))
    if a and b:
        want = expected_payload('FR0->FR1', last_round)
        w0 = int.from_bytes(want[0:4], 'little')
        check(phase, 'FR1 slot11 chA/chB received data equal and match round %d payload' % last_round,
              a.get('d0') == b.get('d0') == w0,
              'chA D0=0x%08X chB D0=0x%08X want=0x%08X' % (a.get('d0', 0), b.get('d0', 0), w0))


def verify_recv(phase, text, last_round):
    rows = list(RE_RECV.finditer(text))
    # expect 4 lines: FR0 chA, FR0 chB, FR1 chA, FR1 chB (in order of commands recv 0 then recv 1)
    check(phase, 'four recv lines (FR0 A/B, FR1 A/B)', len(rows) == 4, 'found %d' % len(rows))
    got = {}
    for m in rows:
        node = int(m.group(1))
        ch = m.group(2)
        slot = int(m.group(3))
        plen = int(m.group(5))
        chA, chB, rcis = int(m.group(6)), int(m.group(7)), int(m.group(8))
        data = bytes.fromhex(m.group(11))
        got[(node, ch)] = {'slot': slot, 'len': plen, 'chA': chA, 'chB': chB, 'rcis': rcis,
                           'data': data, 'mbs': int(m.group(9), 16), 'cycle': int(m.group(4))}
    for node, direction, slot, want_ch in (
            (0, 'FR1->FR0', 12, {'A': (1, 0, 1), 'B': (0, 1, 0)}),
            (1, 'FR0->FR1', 11, {'A': (1, 0, 1), 'B': (0, 1, 0)})):
        want = expected_payload(direction, last_round)
        for ch in ('A', 'B'):
            g = got.get((node, ch))
            if not check(phase, 'FR%d recv ch%s present' % (node, ch), g is not None):
                continue
            flags = (g['chA'], g['chB'], g['rcis'])
            check(phase, 'FR%d recv ch%s slot=%d payload matches round %d (chA=%d chB=%d RCIS=%d)' % (
                node, ch, slot, last_round, want_ch[ch][0], want_ch[ch][1], want_ch[ch][2]),
                g['slot'] == slot and g['len'] == 16 and g['data'] == want and flags == want_ch[ch],
                'slot=%d len=%d flags=%s data=%s' % (g['slot'], g['len'], flags, g['data'].hex()))
        a, b = got.get((node, 'A')), got.get((node, 'B'))
        if a and b:
            check(phase, 'FR%d recv A data == B data' % node, a['data'] == b['data'],
                  'A=%s B=%s' % (a['data'].hex(), b['data'].hex()))


# ----------------------------------------------------------------------------
# build / flash
# ----------------------------------------------------------------------------
def do_build(ts):
    logp = os.path.join(TEMP, 'revb_fr_%s_build.log' % ts)
    env = dict(os.environ)
    env['PATH'] = '/opt/tricore-gcc/bin:' + env.get('PATH', '')
    cmd = ['./build.sh', 'build']
    log('build: cd %s && PATH=/opt/tricore-gcc/bin:$PATH ./build.sh build' % PROJ)
    with open(logp, 'w') as lf:
        lf.write('# date: %s\n# cmd: cd %s && PATH=/opt/tricore-gcc/bin:$PATH ./build.sh build\n' % (
            datetime.datetime.now().isoformat(timespec='seconds'), PROJ))
        lf.flush()
        p = subprocess.run(cmd, cwd=PROJ, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           text=True, timeout=600)
        lf.write(p.stdout)
    tail = '\n'.join(p.stdout.splitlines()[-6:])
    print(tail)
    ok = (p.returncode == 0) and ('Build done' in p.stdout)
    check('build', 'build succeeded (0 error)', ok, 'rc=%d log=%s' % (p.returncode, logp))
    return ok, logp


def do_flash(ts):
    logp = os.path.join(TEMP, 'revb_fr_%s_flash.log' % ts)
    env = dict(os.environ)
    env['PATH'] = '/opt/tricore-gcc/bin:' + env.get('PATH', '')
    cmd = ['./build.sh', 'download']
    log('flash: cd %s && PATH=/opt/tricore-gcc/bin:$PATH ./build.sh download' % PROJ)
    with open(logp, 'w') as lf:
        lf.write('# date: %s\n# cmd: cd %s && PATH=/opt/tricore-gcc/bin:$PATH ./build.sh download\n' % (
            datetime.datetime.now().isoformat(timespec='seconds'), PROJ))
        lf.flush()
        p = subprocess.run(cmd, cwd=PROJ, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           text=True, timeout=300)
        lf.write(p.stdout)
    ok = (p.returncode == 0) and ('Flash OK' in p.stdout) and ('AURIXFlasher Exit Status: Pass' in p.stdout)
    check('flash', 'flash succeeded (AURIXFlasher Pass)', ok, 'rc=%d log=%s' % (p.returncode, logp))
    for ln in p.stdout.splitlines():
        if 'Flash' in ln or 'Pass' in ln or 'Reset' in ln:
            print('  ' + ln)
    return ok, logp


# ----------------------------------------------------------------------------
# main
# ----------------------------------------------------------------------------
def main():
    ap = argparse.ArgumentParser(description='tc397_flexray rev B A+B channel bench test')
    ap.add_argument('--build', action='store_true', help='run ./build.sh build before flashing')
    ap.add_argument('--flash', action='store_true', help='flash tc397_flexray (./build.sh download)')
    ap.add_argument('--rounds', type=int, default=10, help='rounds per direction for each fr test (default 10)')
    ap.add_argument('--boot-wait', type=float, default=20.0, help='seconds to wait/read boot storm after flash')
    ap.add_argument('--no-test', action='store_true', help='only flash/sync/init (debug)')
    ap.add_argument('--tag', default='', help='optional timestamp tag override')
    args = ap.parse_args()

    os.makedirs(TEMP, exist_ok=True)
    ts = args.tag or datetime.datetime.now().strftime('%Y%m%d_%H%M%S')
    log('timestamp tag: %s' % ts)
    log('mode: build=%s flash=%s rounds=%d boot_wait=%.0fs' % (args.build, args.flash, args.rounds, args.boot_wait))

    if args.build:
        ok, _ = do_build(ts)
        if not ok:
            log('build failed -> abort')
            return 1

    lock_fd = acquire_bench_lock()
    bench = None
    try:
        if args.flash:
            ok, _ = do_flash(ts)
            if not ok:
                log('flash failed -> abort')
                return 1
        bench = Bench(ts)
        bench.open()
        if args.flash or args.boot_wait > 0:
            logp, raw = bench.capture_boot(args.boot_wait)
            log('boot capture: %d bytes -> %s' % (len(raw), logp))
        if not bench.sync():
            check('sync', 'serial prompt sync after boot', False, 'no prompt within timeout')
            return 1
        check('sync', 'serial prompt sync after boot', True)

        # ---- mcu identity ----
        _, _, t_mcu = run_phase(bench, ts, 'mcu', [('mcu', 10)])
        mm = re.search(r'ChipID\s*:\s*(0x[0-9A-Fa-f]+)\s*\(CHREV=(0x[0-9A-Fa-f]+)\)', t_mcu)
        check('mcu', 'ChipID readable (rev B = 0x8F239793, CHREV=0x13)', mm is not None and mm.group(1).upper() == '0X8F239793',
              mm.group(0) if mm else 'not found')
        mb = re.search(r'Build\s*:\s*([^\r\n]+)', t_mcu)
        log('[mcu] build: %s' % (mb.group(1) if mb else '?'))

        # ---- init A+B ----
        _, _, t_init = run_phase(bench, ts, 'init_ab', [('fr init ab', 25)])
        check('init_ab', 'FR bring-up OK (rc=0)', 'FR bring-up OK (rc=0)' in t_init)
        verify_boot('init_ab', t_init, 'ab')
        verify_status('init_ab', t_init, 'ab', require_poc_normal=True, require_eir_zero=False)

        # ---- status ----
        _, _, t_st = run_phase(bench, ts, 'status_ab', [('fr status', 10)])
        verify_status('status_ab', t_st, 'ab', require_poc_normal=True, require_eir_zero=True)

        # ---- pins ----
        _, _, t_pins = run_phase(bench, ts, 'pins', [('fr pins', 10)])
        verify_pins('pins', t_pins)

        # ---- regs ----
        _, _, t_regs = run_phase(bench, ts, 'regs', [('fr regs', 10)])
        verify_regs('regs', t_regs, 'ab', require_eir_zero=False)

        # ---- txact ----
        _, _, t_txact = run_phase(bench, ts, 'txact', [('fr txact', 10)])
        verify_txact('txact', t_txact)

        if args.no_test:
            log('--no-test: stopping before fr test phases')
        else:
            # ---- A-only ----
            _, _, t_a = run_phase(bench, ts, 'test_a', [('fr test %d a' % args.rounds, 60)])
            verify_test('test_a', t_a, 'a', args.rounds)

            # ---- B-only ----
            _, _, t_b = run_phase(bench, ts, 'test_b', [('fr test %d b' % args.rounds, 60)])
            verify_test('test_b', t_b, 'b', args.rounds)

            # ---- A+B ----
            _, _, t_ab = run_phase(bench, ts, 'test_ab', [('fr test %d ab' % args.rounds, 90)])
            verify_test('test_ab', t_ab, 'ab', args.rounds)

            # ---- recv (after A+B, round rounds-1 is on the bus) ----
            _, _, t_recv = run_phase(bench, ts, 'recv', [('fr recv 0', 10), ('fr recv 1', 10)])
            verify_recv('recv', t_recv, args.rounds - 1)

            # ---- txview ----
            tv_cmds = [('fr txview 0 0', 10), ('fr txview 0 1', 10), ('fr txview 0 2', 10),
                       ('fr txview 0 3', 10), ('fr txview 0 4', 10),
                       ('fr txview 1 0', 10), ('fr txview 1 1', 10), ('fr txview 1 2', 10)]
            _, _, t_tv = run_phase(bench, ts, 'txview', tv_cmds)
            verify_txview('txview', t_tv, args.rounds - 1)

            # ---- final status / regs in A+B mode ----
            _, _, t_fst = run_phase(bench, ts, 'final_status', [('fr status', 10)])
            verify_status('final_status', t_fst, 'ab', require_poc_normal=True,
                          require_eir_zero=True, require_rx_channels=True)
            _, _, t_fregs = run_phase(bench, ts, 'final_regs', [('fr regs', 10)])
            verify_regs('final_regs', t_fregs, 'ab', require_eir_zero=True)
    finally:
        if bench is not None:
            bench.close()
        if lock_fd is not None:
            try:
                fcntl.flock(lock_fd.fileno(), fcntl.LOCK_UN)
                lock_fd.close()
            except Exception:
                pass
            log('bench lock released')

    # ---- summary ----
    failed = [c for c in CHECKS if not c[2]]
    overall = 'PASS' if not failed else 'FAIL'
    summary = []
    summary.append('=== tc397_flexray rev B A+B test summary ===')
    summary.append('date: %s' % datetime.datetime.now().isoformat(timespec='seconds'))
    summary.append('timestamp tag: %s' % ts)
    summary.append('commands: build=%s flash=%s rounds=%d; serial cmds in per-phase logs' % (
        args.build, args.flash, args.rounds))
    summary.append('logs: %s/revb_fr_%s_*.log' % (TEMP, ts))
    summary.append('checks: %d total, %d passed, %d failed' % (len(CHECKS), len(CHECKS) - len(failed), len(failed)))
    for phase in ('build', 'flash', 'sync', 'mcu', 'init_ab', 'status_ab', 'pins', 'regs', 'txact',
                  'test_a', 'test_b', 'test_ab', 'recv', 'txview', 'final_status', 'final_regs'):
        rows = [c for c in CHECKS if c[0] == phase]
        if rows:
            summary.append('  %-13s %s (%d/%d)' % (phase, 'PASS' if all(c[2] for c in rows) else 'FAIL',
                                                    sum(1 for c in rows if c[2]), len(rows)))
    if failed:
        summary.append('FAILED CHECKS:')
        for ph, nm, ok, det in failed:
            summary.append('  [%s] %s -- %s' % (ph, nm, det))
    summary.append('Overall: %s' % overall)
    logp = os.path.join(TEMP, 'revb_fr_%s_summary.log' % ts)
    with open(logp, 'w') as f:
        f.write('\n'.join(summary) + '\n')
    print('\n'.join(summary))
    return 0 if not failed else 1


if __name__ == '__main__':
    sys.exit(main())
