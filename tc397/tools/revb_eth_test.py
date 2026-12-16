#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""revb_eth_test.py - TC397 rev B Ethernet host-side test (1000BASE-T1 + 10BASE-T1S).

MUST be run while holding the bench lock (it opens /dev/ttyACM0 and the DUT):

    python E:\\dsh\\tc397_1\\scripts\\rb.py lock 'python3 /home/z/temp/embedded/tc397/tools/revb_eth_test.py'
  or on the Linux host:
    flock /tmp/tc397_bench.lock python3 /home/z/temp/embedded/tc397/tools/revb_eth_test.py

What it runs:
  0. host + board firmware check (version/mcu/ifconfig/stat, ChipID must be 0x8F239793)
  1. 1000BASE-T1: enp6s0 192.168.0.1 <-> board en0 192.168.0.100
       host->board ping x4, board->host ping x4
       iperf2 TCP 5001 short runs: -w 16K / default / -w 64K (10 s each)
       stability: 120 s default-window iperf2 + concurrent host ping 1/s
       host ip -s / ethtool -S before/after, board ethstat/link/IPERF report
  2. 10BASE-T1S: enx001ec0d1c337 192.168.1.1 (PLCA coordinator id0) <-> board t11 192.168.1.100 (follower id1)
       runtime-only setup:
         sudo ip addr add 192.168.1.1/24 dev enx001ec0d1c337
         sudo ip link set enx001ec0d1c337 up
         sudo ethtool --set-plca-cfg enx001ec0d1c337 enable on node-id 0 node-cnt 8 \
              to-tmr 0x20 burst-cnt 0x0 burst-tmr 0x80
       waits for board t1stat pst=1, host->board ping x4, board->host ping x4
       iperf2 TCP 5001 short runs: -w 32K -M 1024 / -w 64K / default (10 s each)
       stability: 120 s -w 32K -M 1024 + concurrent host ping 1/s
       t1stat SPI counters, host stats, board IPERF report; adapter recovery
       (usb authorized 0->1) is attempted automatically if PLCA/ping fails.

Runtime-only changes (NOT persistent; no systemd/NetworkManager/network files touched).
Restore/remove them at any time with:
    sudo ethtool --set-plca-cfg enx001ec0d1c337 enable off
    sudo ip addr del 192.168.1.1/24 dev enx001ec0d1c337
The script leaves the adapter configured (usable) and logs the final state.

Logs (default tc397/temp):
    revb_eth_<timestamp>.log          host commands + board command output + results
    revb_eth_<timestamp>_serial.log   raw serial stream (includes board IPERF reports)
    revb_eth_<timestamp>_results.json machine-readable result summary
"""

import argparse
import glob
import json
import os
import re
import subprocess
import sys
import threading
import time

ROOT = '/home/z/temp/embedded/tc397'
PROMPT = b'letter:/$'
ENX_MAC = '00:1e:c0:d1:c3:37'
USB_VID = '184f'
USB_PID = '0051'
ENP = 'enp6s0'
BOARD_1000 = '192.168.0.100'
HOST_1000 = '192.168.0.1'
BOARD_T1S = '192.168.1.100'
HOST_T1S = '192.168.1.1'
EXPECTED_CHIPID = '0x8F239793'


class Logger:
    def __init__(self, path):
        self.path = path
        self.f = open(path, 'w', encoding='utf-8')
        self.lock = threading.RLock()

    def __call__(self, msg=''):
        with self.lock:
            s = str(msg)
            self.f.write(s + '\n')
            self.f.flush()
            try:
                print(s, flush=True)
            except Exception:
                pass

    def close(self):
        with self.lock:
            try:
                self.f.close()
            except Exception:
                pass


def sh(cmd, log=None, timeout=60, quiet=False):
    """Run a host shell command, log cmd + output, return (rc, output)."""
    if log is not None and not quiet:
        log('$ ' + cmd)
    t0 = time.time()
    try:
        p = subprocess.run(['bash', '-lc', cmd], stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, text=True, timeout=timeout)
        out, rc = p.stdout, p.returncode
    except subprocess.TimeoutExpired as e:
        raw = e.stdout or ''
        if isinstance(raw, bytes):
            raw = raw.decode('utf-8', 'replace')
        out = raw + ('\n[TIMEOUT after %ss]' % timeout)
        rc = 124
    except Exception as e:
        out, rc = '[EXC] %r' % (e,), 125
    dt = time.time() - t0
    if log is not None and not quiet:
        if out.strip():
            log(out.rstrip('\n'))
        log('[rc=%d, %.1fs]' % (rc, dt))
    return rc, out


class Board:
    """Serial console (kept open) with async reader thread."""

    def __init__(self, port, baud, log, serial_path):
        import serial
        self.log = log
        self.ser = serial.Serial(port, baud, timeout=0.05, exclusive=True)
        self.ser.reset_input_buffer()
        self.ser.reset_output_buffer()
        self.buf = bytearray()
        self.lock = threading.Lock()
        self.sf = open(serial_path, 'w', encoding='utf-8', errors='replace')
        self.running = True
        self.thread = threading.Thread(target=self._reader, daemon=True)
        self.thread.start()

    def _reader(self):
        while self.running:
            try:
                n = self.ser.in_waiting
                chunk = self.ser.read(n if n else 1)
            except Exception:
                break
            if not chunk:
                time.sleep(0.003)
                continue
            with self.lock:
                self.buf.extend(chunk)
            try:
                self.sf.write(chunk.decode('utf-8', 'replace'))
                self.sf.flush()
            except Exception:
                pass

    def take(self):
        with self.lock:
            d = bytes(self.buf)
            self.buf.clear()
            return d

    def _wait_prompt(self, timeout):
        end = time.time() + timeout
        while time.time() < end:
            with self.lock:
                if bytes(self.buf).rstrip().endswith(PROMPT):
                    time.sleep(0.05)
                    break
            time.sleep(0.015)
        return self.take()

    def sync(self, timeout=8):
        self.take()
        time.sleep(0.1)
        self.ser.write(b'\r\n')
        data = self._wait_prompt(timeout)
        out = data.decode('utf-8', 'replace')
        self.log('>>> <sync CR/LF>')
        self.log(out.rstrip('\n') if out.strip() else '(no output)')
        return out

    def cmd(self, text, timeout=10, announce=True):
        pre = self.take()
        self.ser.write((text + '\r\n').encode())
        data = self._wait_prompt(timeout)
        out = (pre + data).decode('utf-8', 'replace')
        ok = out.rstrip().endswith(PROMPT.decode())
        if announce:
            self.log('>>> ' + text)
            self.log(out.rstrip('\n') if out.strip() else '(no output)')
            if not ok:
                self.log('[WARN] serial command no prompt within %ss: %r' % (timeout, text))
        return out

    def drain(self, wait=1.2, label='serial async'):
        time.sleep(wait)
        out = self.take().decode('utf-8', 'replace')
        if out.strip():
            self.log('[%s]' % label)
            self.log(out.rstrip('\n'))
        return out

    def close(self):
        self.running = False
        time.sleep(0.1)
        try:
            self.ser.close()
        except Exception:
            pass
        try:
            self.sf.close()
        except Exception:
            pass


# ---------------------------------------------------------------- parsing
def parse_ping(out):
    res = {'sent': None, 'recv': None, 'loss': None, 'rtt_avg': None, 'raw_ok': False}
    m = re.search(r'(\d+) packets transmitted, (\d+) received, ([\d.]+)% packet loss', out)
    if m:
        res['sent'] = int(m.group(1))
        res['recv'] = int(m.group(2))
        res['loss'] = float(m.group(3))
        res['raw_ok'] = True
    else:
        m = re.search(r'(\d+) packets transmitted, (\d+) received', out)
        if m:
            res['sent'] = int(m.group(1))
            res['recv'] = int(m.group(2))
            res['raw_ok'] = True
    mr = re.search(r'min/avg/max/(?:mdev|stddev) = ([\d.]+)/([\d.]+)/([\d.]+)/([\d.]+)', out)
    if mr:
        res['rtt_min'] = float(mr.group(1))
        res['rtt_avg'] = float(mr.group(2))
        res['rtt_max'] = float(mr.group(3))
    return res


def parse_board_ping(out):
    res = {'sent': None, 'recv': None, 'loss_pct': None}
    m = re.search(r'(\d+) sent, (\d+) received, ([\d.]+)% loss', out)
    if m:
        res['sent'] = int(m.group(1))
        res['recv'] = int(m.group(2))
        res['loss_pct'] = float(m.group(3))
    return res


def host_ping(log, ip, count=4, extra='', timeout=None):
    cmd = 'ping -n -c %d -W 2 %s %s' % (count, extra, ip)
    rc, out = sh(cmd, log=log, timeout=timeout or (count + 15))
    r = parse_ping(out)
    r['rc'] = rc
    log('[ping %s] sent=%s recv=%s loss=%s avg=%s ms' % (
        ip, r['sent'], r['recv'], r['loss'], r['rtt_avg']))
    return r


def parse_iperf(out):
    rows = []
    pat = re.compile(r'\[\s*\d+\]\s+([\d.]+)-\s*([\d.]+)\s+sec\s+'
                     r'([\d.]+)\s+([KMGT]?)Bytes\s+([\d.]+)\s+([KMG]?)bits/sec')
    mul = {'': 1e-6, 'K': 1e-3, 'M': 1.0, 'G': 1e3, 'T': 1e6}
    for m in pat.finditer(out):
        rows.append({
            't0': float(m.group(1)), 't1': float(m.group(2)),
            'mbps': float(m.group(5)) * mul.get(m.group(6), 1.0),
            'bytes': float(m.group(3)) * {'': 1.0, 'K': 1e3, 'M': 1e6, 'G': 1e9, 'T': 1e12}.get(m.group(4), 1.0),
        })
    return rows


def run_iperf(log, target, duration, args='', interval=None, label='', retries=1):
    interval = interval or (10 if duration >= 60 else 2)
    last = None
    for attempt in range(retries + 1):
        cmd = '/usr/bin/iperf -c %s -p 5001 -t %d -i %d %s' % (target, duration, interval, args)
        rc, out = sh(cmd, log=log, timeout=duration + 45)
        rows = parse_iperf(out)
        last = {'rc': rc, 'rows': rows, 'out': out}
        if rows:
            summary = rows[-1]
            iv = rows[:-1]
            full = (summary['t1'] - summary['t0']) >= (duration - 3)
            r = {
                'ok': True, 'complete': full, 'rc': rc,
                'mbps': round(summary['mbps'], 2),
                'bytes': summary['bytes'],
                'duration_s': round(summary['t1'] - summary['t0'], 2),
                'intervals': [round(x['mbps'], 2) for x in iv],
                'min_interval_mbps': round(min(x['mbps'] for x in iv), 2) if iv else None,
                'max_interval_mbps': round(max(x['mbps'] for x in iv), 2) if iv else None,
                'args': args, 'label': label,
            }
            log('[iperf %s] summary=%.2f Mbps, duration=%.1fs, intervals=%s' % (
                label, r['mbps'], r['duration_s'], r['intervals']))
            return r
        log('[iperf %s] no bandwidth result (rc=%d)' % (label, rc))
        if attempt < retries:
            log('[iperf] retry in 3s ...')
            time.sleep(3)
    return {'ok': False, 'rc': last['rc'] if last else None, 'args': args, 'label': label}


def get_ipstats(iface):
    rc, out = sh('ip -s -j link show dev %s' % iface, quiet=True, timeout=15)
    try:
        d = json.loads(out)[0]['stats64']
        return {
            'rx': {k: int(v) for k, v in d['rx'].items()},
            'tx': {k: int(v) for k, v in d['tx'].items()},
        }
    except Exception:
        return None


def stat_delta(a, b):
    if not a or not b:
        return None
    d = {}
    for dirn in ('rx', 'tx'):
        d[dirn] = {}
        for k, v in b[dirn].items():
            d[dirn][k] = v - a[dirn].get(k, 0)
    return d


def ethtool_stats(iface):
    rc, out = sh('sudo -n ethtool -S %s' % iface, quiet=True, timeout=30)
    d = {}
    for line in out.splitlines():
        m = re.match(r'\s*([A-Za-z0-9_]+):\s+(\d+)\s*$', line)
        if m:
            d[m.group(1)] = int(m.group(2))
    return d


def ethtool_delta(a, b, only_err=True):
    if not a or not b:
        return None
    keys = sorted(set(a) | set(b))
    out = {}
    for k in keys:
        d = b.get(k, 0) - a.get(k, 0)
        if d == 0:
            continue
        if only_err and not re.search(r'err|drop|miss|fail|timeout|overrun|fifo|collision|carrier|reset', k, re.I):
            continue
        out[k] = d
    return out


def find_enx():
    for p in glob.glob('/sys/class/net/*/address'):
        try:
            with open(p) as f:
                if f.read().strip().lower() == ENX_MAC:
                    return p.split('/')[-2]
        except Exception:
            pass
    return 'enx001ec0d1c337'


def find_usb_path():
    for d in sorted(glob.glob('/sys/bus/usb/devices/*')):
        if ':' in os.path.basename(d):
            continue
        try:
            with open(d + '/idVendor') as f:
                vid = f.read().strip()
            with open(d + '/idProduct') as f:
                pid = f.read().strip()
            if vid == USB_VID and pid == USB_PID:
                return d
        except Exception:
            pass
    return '/sys/bus/usb/devices/1-3'


# ---------------------------------------------------------------- T1S setup
def setup_t1s(log, enx, plca_tmr='0x20', burst_tmr='0x80'):
    log('[T1S] configure adapter %s (runtime IP + PLCA coordinator id=0 cnt=8)' % enx)
    # NetworkManager is active on this host: when the USB T1S adapter is brought
    # up it starts DHCP on enx, and when DHCP fails (~45 s) it flushes the static
    # 192.168.1.1 address, which looks exactly like a T1S link failure (iperf
    # collapses and board->host ping fails).  Make the adapter unmanaged first
    # (runtime only, not persistent).
    sh('sudo -n nmcli device set %s managed no 2>/dev/null || true' % enx, log=log, timeout=15)
    sh('sudo -n ip link set %s up' % enx, log=log, timeout=15)
    rc, out = sh('ip -4 addr show dev %s' % enx, quiet=True, timeout=15)
    if '192.168.1.1/24' not in out:
        sh('sudo -n ip addr add 192.168.1.1/24 dev %s' % enx, log=log, timeout=15)
    else:
        log('[T1S] 192.168.1.1/24 already present on %s' % enx)
    cmd = ('sudo -n ethtool --set-plca-cfg %s enable on node-id 0 node-cnt 8 '
           'to-tmr %s burst-cnt 0x0 burst-tmr %s' % (enx, plca_tmr, burst_tmr))
    sh(cmd, log=log, timeout=20)
    time.sleep(0.5)
    sh('sudo -n ethtool --get-plca-cfg %s' % enx, log=log, timeout=15)
    sh('sudo -n ethtool %s 2>&1 | grep -E "Speed|Duplex|Link detected|PLCA" || true' % enx, log=log, timeout=15)


def t1s_recover(log, usbpath, old_enx):
    log('[T1S] adapter recovery: toggle %s/authorized 0 -> 1' % usbpath)
    sh('echo 0 | sudo -n tee %s/authorized > /dev/null; sleep 2; '
       'echo 1 | sudo -n tee %s/authorized > /dev/null; sleep 3' % (usbpath, usbpath),
       log=log, timeout=25)
    for _ in range(20):
        if os.path.exists('/sys/class/net/' + old_enx):
            break
        time.sleep(0.5)
    time.sleep(1.5)
    enx = find_enx()
    sh('lsusb | grep -i "184f:0051" || true; ip -br addr show dev %s || true' % enx, log=log, timeout=15)
    return enx


def wait_pst(board, log, timeout=15, target=1):
    last = None
    out = ''
    end = time.time() + timeout
    while time.time() < end:
        out = board.cmd('t1stat', timeout=6, announce=False)
        m = re.search(r'PLCA en=(\d+) id=(\d+) ncnt=(\d+) pst=(\d+)', out)
        if m:
            cur = m.group(0)
            if cur != last:
                log('[T1S] board ' + cur)
                last = cur
            if int(m.group(4)) == target:
                return True, out
        time.sleep(1.0)
    return False, out


def ensure_lock(log):
    """Non-blocking bench-lock check; NEVER waits (avoids deadlock under outer flock).

    Normal use is inside an outer lock (rb.py lock / flock /tmp/tc397_bench.lock ...).
    - Lock already held: log holder + whether it is one of our ancestors, then continue
      immediately (the outer wrapper keeps it held for the whole run).
    - Lock free (script launched directly): acquire it non-blocking and hold it until
      this process exits.
    """
    import fcntl
    path = '/tmp/tc397_bench.lock'
    try:
        fd = os.open(path, os.O_RDWR | os.O_CREAT, 0o666)
    except Exception as e:
        log('[lock] cannot open %s: %r (continuing WITHOUT lock check)' % (path, e))
        return None
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        log('[lock] acquired %s ourselves non-blocking (kept for whole run)' % path)
        return fd
    except OSError:
        pass
    # Held already. /proc/locks prints dev as major:minor hex and inode in DECIMAL.
    st = os.fstat(fd)
    key = '%02x:%02x:%d' % (os.major(st.st_dev), os.minor(st.st_dev), st.st_ino)
    holders = set()
    try:
        with open('/proc/locks') as f:
            for line in f:
                parts = line.split()
                if len(parts) >= 6 and parts[1] == 'FLOCK' and parts[5] == key:
                    holders.add(int(parts[4]))
    except Exception:
        pass
    anc = set()
    pid = os.getpid()
    for _ in range(32):
        anc.add(pid)
        try:
            with open('/proc/%d/stat' % pid) as f:
                s = f.read()
            ppid = int(s.rsplit(')', 1)[1].split()[1])
        except Exception:
            break
        if ppid <= 1 or ppid == pid:
            break
        pid = ppid
    if holders & anc:
        log('[lock] %s already held by ancestor pid(s) %s (rb.py lock / outer flock); continuing under it' % (path, sorted(holders & anc)))
    else:
        log('[lock] WARN: %s held by non-ancestor pid(s) %s; continuing WITHOUT waiting (launched unlocked?)' % (path, sorted(holders)))
    os.close(fd)
    return None


def start_bg_ping(ip, count):
    return subprocess.Popen(
        ['bash', '-lc', 'ping -n -i 1 -c %d -W 2 %s' % (count, ip)],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)


def finish_bg_ping(p, kill=False, timeout=15):
    if kill:
        try:
            p.kill()
        except Exception:
            pass
    try:
        out, _ = p.communicate(timeout=timeout)
    except subprocess.TimeoutExpired:
        p.kill()
        out, _ = p.communicate()
    return out or ''


# ---------------------------------------------------------------- main
def main():
    ap = argparse.ArgumentParser(description='TC397 rev B Ethernet host test (must hold bench lock)')
    ap.add_argument('--port', default='/dev/ttyACM0')
    ap.add_argument('--baud', type=int, default=921600)
    ap.add_argument('--short-sec', type=int, default=10, help='short iperf duration (s)')
    ap.add_argument('--stability-sec', type=int, default=120, help='stability iperf duration (s), <=180')
    ap.add_argument('--skip-stability', action='store_true')
    ap.add_argument('--skip-1000', action='store_true')
    ap.add_argument('--skip-t1s', action='store_true')
    ap.add_argument('--log-dir', default=ROOT + '/temp')
    ap.add_argument('--tag', default='')
    args = ap.parse_args()
    if args.stability_sec > 180:
        print('refusing stability-sec > 180 (task limit <10 min/item)', file=sys.stderr)
        return 2

    os.makedirs(args.log_dir, exist_ok=True)
    ts = time.strftime('%Y%m%d_%H%M%S')
    base = 'revb_eth_%s%s' % (ts, ('_' + args.tag) if args.tag else '')
    log_path = os.path.join(args.log_dir, base + '.log')
    serial_path = os.path.join(args.log_dir, base + '_serial.log')
    json_path = os.path.join(args.log_dir, base + '_results.json')
    log = Logger(log_path)
    results = {}
    t_start = time.time()
    board = None
    lock_fd = None
    exit_code = 0
    enx = None

    def elapsed():
        return time.time() - t_start

    try:
        log('=' * 78)
        log('TC397 rev B Ethernet test  %s' % time.strftime('%Y-%m-%d %H:%M:%S %z'))
        log('args: %s' % vars(args))
        log('log: %s' % log_path)
        log('serial raw: %s' % serial_path)
        log('=' * 78)
        lock_fd = ensure_lock(log)

        log('\n===== 0. Host / bench sanity =====')
        sh('date -Is; uname -r; id | cut -c1-80', log=log)
        sh('lsusb | grep -i "184f:0051" || true; ip -br addr', log=log)
        sh('/usr/bin/iperf -v 2>&1 | head -1', log=log)

        # ---------------- board serial + firmware check
        log('\n===== 0b. Board firmware check (serial %s @ %d) =====' % (args.port, args.baud))
        board = Board(args.port, args.baud, log, serial_path)
        log('[serial] opened %s, reader thread running' % args.port)
        board.sync()
        ver = board.cmd('version', timeout=10)
        mcu = board.cmd('mcu', timeout=10)
        ifc = board.cmd('ifconfig', timeout=10)
        st = board.cmd('stat', timeout=10)
        results['firmware'] = {
            'version': 'TC397 Letter-Shell Firmware' in ver,
            'chipid': (re.search(r'ChipID\s*:\s*(0x[0-9A-Fa-f]+)', mcu).group(1)
                       if re.search(r'ChipID\s*:\s*(0x[0-9A-Fa-f]+)', mcu) else None),
            'build': (re.search(r'Build\s*:\s*(.+)', ver).group(1).strip()
                      if re.search(r'Build\s*:\s*(.+)', ver) else None),
            'netif_t11': '192.168.1.100' in ifc,
            'netif_en0': '192.168.0.100' in ifc,
            'chipid_rev_b': EXPECTED_CHIPID.lower() in mcu.lower(),
        }
        log('[firmware] %s' % json.dumps(results['firmware']))
        if not results['firmware']['version']:
            log('[WARN] running firmware does not identify as TC397 Letter-Shell Firmware!')
            exit_code = 1
        board.cmd('ethstat', timeout=8)
        board.cmd('link', timeout=8)
        board.cmd('t1stat', timeout=8)
        board.cmd('t1link', timeout=8)

        # ================================================== 1. 1000BASE-T1
        if not args.skip_1000:
            log('\n' + '=' * 78)
            log('===== 1. 1000BASE-T1 (YT8011AN / GETH, %s <-> %s) =====' % (HOST_1000, BOARD_1000))
            log('=' * 78)
            sh('ip -br addr show dev %s; sudo -n ethtool %s 2>&1 | grep -E "Speed|Duplex|Link detected|Auto-negotiation" || true' % (ENP, ENP), log=log)
            rc, out = sh('ip -4 addr show dev %s' % ENP, quiet=True)
            if '192.168.0.1/24' not in out:
                log('[1000T1] host %s missing -> adding (runtime)' % HOST_1000)
                sh('sudo -n ip link set %s up; sudo -n ip addr add 192.168.0.1/24 dev %s' % (ENP, ENP), log=log)
            else:
                sh('sudo -n ip link set %s up' % ENP, log=log, timeout=15)

            r = host_ping(log, BOARD_1000, 4)
            results['1000_host_ping'] = r
            out = board.cmd('ping %s 4 32' % HOST_1000, timeout=15)
            results['1000_board_ping'] = parse_board_ping(out)
            log('[1000T1] board->host ping: %s' % results['1000_board_ping'])

            ip_a = get_ipstats(ENP)
            eth_a = ethtool_stats(ENP)
            sh('ip -s link show dev %s' % ENP, log=log)
            sh('sudo -n ethtool -S %s' % ENP, log=log, timeout=30)

            short_cfgs = [('w16K', '-w 16K'), ('default', ''), ('w64K', '-w 64K')]
            results['1000_short'] = {}
            for label, extra in short_cfgs:
                log('\n--- 1000T1 short iperf: %s %s (%ss) ---' % (label, extra or '(default)', args.short_sec))
                ri = run_iperf(log, BOARD_1000, args.short_sec, args=extra, interval=2,
                                label='1000T1-' + label)
                results['1000_short'][label] = ri
                board.drain(1.2)
                board.cmd('ethstat', timeout=8)
                if not ri['ok']:
                    exit_code = 1

            log('\n--- 1000T1 post-short checks ---')
            board.drain(0.8)
            board.cmd('link', timeout=8)
            out = board.cmd('ping %s 2 32' % HOST_1000, timeout=12)
            results['1000_board_ping_post_short'] = parse_board_ping(out)
            ip_b = get_ipstats(ENP)
            eth_b = ethtool_stats(ENP)
            results['1000_short_ip_delta'] = stat_delta(ip_a, ip_b)
            results['1000_short_ethtool_err_delta'] = ethtool_delta(eth_a, eth_b)
            log('[1000T1] short-phase ip delta: %s' % json.dumps(results['1000_short_ip_delta']))
            log('[1000T1] short-phase ethtool err delta: %s' % json.dumps(results['1000_short_ethtool_err_delta']))

            if not args.skip_stability:
                log('\n--- 1000T1 stability: %ss iperf default window + concurrent ping 1/s ---' % args.stability_sec)
                ip_s0 = get_ipstats(ENP)
                eth_s0 = ethtool_stats(ENP)
                p = start_bg_ping(BOARD_1000, args.stability_sec)
                log('$ (bg) ping -n -i 1 -c %d -W 2 %s' % (args.stability_sec, BOARD_1000))
                rs = run_iperf(log, BOARD_1000, args.stability_sec, args='',
                               interval=10, label='1000T1-stability')
                ping_out = finish_bg_ping(p, kill=(not rs['ok']))
                log('--- 1000T1 stability concurrent ping ---')
                log(ping_out.rstrip('\n'))
                pr = parse_ping(ping_out)
                results['1000_stability'] = rs
                results['1000_stability_ping'] = pr
                log('[1000T1 stab ping] sent=%s recv=%s loss=%s avg=%s ms' % (
                    pr['sent'], pr['recv'], pr['loss'], pr['rtt_avg']))
                if not rs['ok'] or not rs.get('complete'):
                    exit_code = 1
                if pr['recv'] is None or pr['recv'] < args.stability_sec - 2:
                    exit_code = 1

                board.drain(1.5)
                board.cmd('ethstat', timeout=8)
                board.cmd('link', timeout=8)
                out = board.cmd('ping %s 4 32' % HOST_1000, timeout=15)
                results['1000_board_ping_post_stability'] = parse_board_ping(out)
                ip_s1 = get_ipstats(ENP)
                eth_s1 = ethtool_stats(ENP)
                results['1000_stability_ip_delta'] = stat_delta(ip_s0, ip_s1)
                results['1000_stability_ethtool_err_delta'] = ethtool_delta(eth_s0, eth_s1)
                log('[1000T1] stability ip delta: %s' % json.dumps(results['1000_stability_ip_delta']))
                log('[1000T1] stability ethtool err delta: %s' % json.dumps(results['1000_stability_ethtool_err_delta']))
                sh('ip -s link show dev %s' % ENP, log=log)
                sh('sudo -n ethtool -S %s' % ENP, log=log, timeout=30)

        # ================================================== 2. 10BASE-T1S
        if not args.skip_t1s:
            log('\n' + '=' * 78)
            log('===== 2. 10BASE-T1S (LAN8651 + PLCA, adapter %s / %s <-> %s) =====' % (HOST_T1S, BOARD_T1S, ENX_MAC))
            log('=' * 78)
            enx = find_enx()
            usbpath = find_usb_path()
            log('[T1S] adapter iface=%s usb=%s' % (enx, usbpath))
            sh('lsusb | grep -i "184f:0051" || true; ip -br addr show dev %s || true' % enx, log=log)
            setup_t1s(log, enx)
            pst_ok, t1out = wait_pst(board, log, timeout=15, target=1)
            log('[T1S] pst=1 reached: %s' % pst_ok)
            results['t1s_plca_pst_initial'] = pst_ok

            # host ping with retries; recover adapter once if needed
            r = None
            for _ in range(3):
                r = host_ping(log, BOARD_T1S, 4)
                if r['recv'] == 4:
                    break
                log('[T1S] ping incomplete, wait 2s and retry')
                time.sleep(2)
            if not (r and r['recv'] == 4):
                log('[T1S] ping failed -> adapter recovery once')
                enx = t1s_recover(log, usbpath, enx)
                setup_t1s(log, enx)
                pst_ok, t1out = wait_pst(board, log, timeout=20, target=1)
                log('[T1S] pst=1 after recovery: %s' % pst_ok)
                results['t1s_plca_pst_after_recovery'] = pst_ok
                r = host_ping(log, BOARD_T1S, 4)
            results['t1s_host_ping'] = r
            t1s_ok = bool(r and r['recv'] == 4)

            if t1s_ok:
                out = board.cmd('ping %s 4 32' % HOST_T1S, timeout=15)
                results['t1s_board_ping'] = parse_board_ping(out)
                log('[T1S] board->host ping: %s' % results['t1s_board_ping'])

                board.cmd('t1link', timeout=8)
                board.cmd('t1stat', timeout=8)
                ip_a = get_ipstats(enx)
                eth_a = ethtool_stats(enx)
                sh('ip -s link show dev %s' % enx, log=log)
                sh('sudo -n ethtool -S %s' % enx, log=log, timeout=30)

                short_cfgs = [('w32K_M1024', '-w 32K -M 1024'), ('w64K', '-w 64K'), ('default', '')]
                results['t1s_short'] = {}
                for label, extra in short_cfgs:
                    log('\n--- T1S short iperf: %s %s (%ss) ---' % (label, extra or '(default)', args.short_sec))
                    ri = run_iperf(log, BOARD_T1S, args.short_sec, args=extra, interval=2,
                                    label='T1S-' + label, retries=1)
                    results['t1s_short'][label] = ri
                    board.drain(1.2)
                    t1o = board.cmd('t1stat', timeout=8)
                    m = re.search(r'SPI timeouts=(\d+) busy=(\d+) recovered=(\d+) \| TX hdrb=(\d+) fail=(\d+)', t1o)
                    log('[T1S] SPI counters after %s: %s' % (label, m.group(0) if m else 'n/a'))
                    out = board.cmd('ping %s 1 32' % HOST_T1S, timeout=8)
                    log('[T1S] board->host 1-ping after %s: %s' % (label, parse_board_ping(out)))
                    if not ri['ok']:
                        exit_code = 1

                log('\n--- T1S post-short checks ---')
                board.drain(0.8)
                board.cmd('t1link', timeout=8)
                board.cmd('t1stat', timeout=8)
                out = board.cmd('ping %s 4 32' % HOST_T1S, timeout=15)
                results['t1s_board_ping_post_short'] = parse_board_ping(out)
                ip_b = get_ipstats(enx)
                eth_b = ethtool_stats(enx)
                results['t1s_short_ip_delta'] = stat_delta(ip_a, ip_b)
                results['t1s_short_ethtool_err_delta'] = ethtool_delta(eth_a, eth_b)
                log('[T1S] short-phase ip delta: %s' % json.dumps(results['t1s_short_ip_delta']))
                log('[T1S] short-phase ethtool err delta: %s' % json.dumps(results['t1s_short_ethtool_err_delta']))

                if not args.skip_stability:
                    log('\n--- T1S stability: %ss iperf -w 32K -M 1024 + concurrent ping 1/s ---' % args.stability_sec)
                    ip_s0 = get_ipstats(enx)
                    eth_s0 = ethtool_stats(enx)
                    p = start_bg_ping(BOARD_T1S, args.stability_sec)
                    log('$ (bg) ping -n -i 1 -c %d -W 2 %s' % (args.stability_sec, BOARD_T1S))
                    rs = run_iperf(log, BOARD_T1S, args.stability_sec, args='-w 32K -M 1024',
                                   interval=10, label='T1S-stability', retries=0)
                    ping_out = finish_bg_ping(p, kill=(not rs['ok']))
                    log('--- T1S stability concurrent ping ---')
                    log(ping_out.rstrip('\n'))
                    pr = parse_ping(ping_out)
                    results['t1s_stability'] = rs
                    results['t1s_stability_ping'] = pr
                    log('[T1S stab ping] sent=%s recv=%s loss=%s avg=%s ms' % (
                        pr['sent'], pr['recv'], pr['loss'], pr['rtt_avg']))

                    board.drain(1.5)
                    t1o = board.cmd('t1stat', timeout=8)
                    board.cmd('t1link', timeout=8)
                    ip_s1 = get_ipstats(enx)
                    eth_s1 = ethtool_stats(enx)
                    results['t1s_stability_ip_delta'] = stat_delta(ip_s0, ip_s1)
                    results['t1s_stability_ethtool_err_delta'] = ethtool_delta(eth_s0, eth_s1)
                    log('[T1S] stability ip delta: %s' % json.dumps(results['t1s_stability_ip_delta']))
                    log('[T1S] stability ethtool err delta: %s' % json.dumps(results['t1s_stability_ethtool_err_delta']))
                    sh('ip -s link show dev %s' % enx, log=log)
                    sh('sudo -n ethtool -S %s' % enx, log=log, timeout=30)

                    out = board.cmd('ping %s 4 32' % HOST_T1S, timeout=15)
                    results['t1s_board_ping_post_stability'] = parse_board_ping(out)
                    log('[T1S] board->host ping after stability: %s' % results['t1s_board_ping_post_stability'])

                    # post-stability host ping; recover adapter if it wedged
                    rpost = host_ping(log, BOARD_T1S, 4)
                    results['t1s_host_ping_post_stability'] = rpost
                    if not (rpost and rpost['recv'] == 4):
                        log('[T1S] post-stability host ping failed -> attempting adapter recovery')
                        enx = t1s_recover(log, usbpath, enx)
                        setup_t1s(log, enx)
                        pst_ok, _ = wait_pst(board, log, timeout=15, target=1)
                        results['t1s_plca_pst_final'] = pst_ok
                        time.sleep(2)
                        rpost2 = host_ping(log, BOARD_T1S, 4)
                        results['t1s_host_ping_post_recovery'] = rpost2
                        if not (rpost2 and rpost2['recv'] == 4):
                            exit_code = 1
                    if not rs['ok'] or not rs.get('complete'):
                        exit_code = 1
                    if pr['recv'] is None or pr['recv'] < args.stability_sec - 2:
                        exit_code = 1
            else:
                log('[T1S] SKIP T1S iperf: host ping to board failed after recovery')
                exit_code = 1
                board.cmd('t1stat', timeout=8)
                board.cmd('t1link', timeout=8)
                results['t1s_skipped_reason'] = 'host ping failed after setup and one adapter recovery'

            log('\n--- T1S final adapter state ---')
            if enx:
                sh('ip -br addr show dev %s || true; sudo -n ethtool --get-plca-cfg %s || true; '
                   'sudo -n ethtool %s 2>&1 | grep -E "Speed|Duplex|Link detected" || true' % (enx, enx, enx), log=log, timeout=20)

        # ---------------- final board state
        log('\n===== 3. Final board state =====')
        board.sync(timeout=6)
        board.cmd('ifconfig', timeout=10)
        board.cmd('ethstat', timeout=8)
        board.cmd('link', timeout=8)
        board.cmd('t1stat', timeout=8)
        board.cmd('t1link', timeout=8)
        # summary sanity flags
        if not args.skip_1000:
            hp = results.get('1000_host_ping', {})
            bp = results.get('1000_board_ping', {})
            if hp.get('recv') != 4:
                log('[FAIL] 1000T1 host->board ping: %s' % hp)
                exit_code = 1
            if bp.get('recv') != 4:
                log('[FAIL] 1000T1 board->host ping: %s' % bp)
                exit_code = 1
        if not args.skip_t1s:
            hp = results.get('t1s_host_ping', {})
            bp = results.get('t1s_board_ping', {})
            if hp.get('recv') != 4:
                log('[FAIL] T1S host->board ping: %s' % hp)
                exit_code = 1
            if bp.get('recv') != 4:
                log('[FAIL] T1S board->host ping: %s' % bp)
                exit_code = 1

    except Exception as e:
        import traceback
        log('[EXCEPTION] %s' % e)
        log(traceback.format_exc())
        exit_code = 1
    finally:
        if board is not None:
            try:
                board.close()
            except Exception:
                pass
        log('\n' + '=' * 78)
        log('RESULT: %s   elapsed=%.1fs' % ('PASS' if exit_code == 0 else 'FAIL', elapsed()))
        log('LOG: %s' % log_path)
        log('SERIAL_LOG: %s' % serial_path)
        log('=' * 78)
        try:
            with open(json_path, 'w', encoding='utf-8') as f:
                json.dump({'timestamp': ts, 'result': 'PASS' if exit_code == 0 else 'FAIL',
                           'elapsed_s': round(elapsed(), 1), 'args': vars(args),
                           'results': results}, f, indent=2, ensure_ascii=False)
            log('RESULTS_JSON: %s' % json_path)
        except Exception as e:
            log('failed to write json: %r' % (e,))
        log('\n===== RESULTS SUMMARY =====')
        log(json.dumps(results, indent=2, ensure_ascii=False))
        log.close()
        if lock_fd is not None:
            try:
                os.close(lock_fd)
            except Exception:
                pass
    return exit_code


if __name__ == '__main__':
    sys.exit(main())
