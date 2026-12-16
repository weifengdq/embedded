#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""revb_eth_lwip_release.py - 1000BASE-T1 comparison test on tc397_lwip_iperf Release.

Run only while holding /tmp/tc397_bench.lock (called by the locked wrapper script).
Does not flash by itself; the wrapper flashes tc397_lwip_iperf (Release build/gcc-rel),
runs this script, then restores tc397_selftest.

Modes:
  (default)  verify firmware, ping both ways, 2x30 s iperf2 -w 256K, optional 120 s
             stability if short phase finished fast enough, host/board counters.
  --verify-only  just dump version/mcu/ifconfig/link/ethstat (used after restoring selftest).
"""
import argparse, datetime, json, os, re, subprocess, sys, threading, time

ROOT = '/home/z/temp/embedded/tc397'
PROMPT = b'letter:/$'
ENP = 'enp6s0'
BOARD = '192.168.0.100'
HOST = '192.168.0.1'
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
        try:
            self.f.close()
        except Exception:
            pass


def sh(cmd, log=None, timeout=60, quiet=False):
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
        out, rc = raw + '\n[TIMEOUT after %ss]' % timeout, 124
    except Exception as e:
        out, rc = '[EXC] %r' % (e,), 125
    if log is not None and not quiet:
        if out.strip():
            log(out.rstrip('\n'))
        log('[rc=%d, %.1fs]' % (rc, time.time() - t0))
    return rc, out


class Board:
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
        out = self._wait_prompt(timeout).decode('utf-8', 'replace')
        self.log('>>> <sync CR/LF>')
        self.log(out.rstrip('\n') if out.strip() else '(no output)')
        return out

    def cmd(self, text, timeout=10):
        pre = self.take()
        self.ser.write((text + '\r\n').encode())
        data = self._wait_prompt(timeout)
        out = (pre + data).decode('utf-8', 'replace')
        self.log('>>> ' + text)
        self.log(out.rstrip('\n') if out.strip() else '(no output)')
        if not out.rstrip().endswith(PROMPT.decode()):
            self.log('[WARN] no prompt within %ss for: %r' % (timeout, text))
        return out

    def drain(self, wait=1.5, label='serial async'):
        time.sleep(wait)
        out = self.take().decode('utf-8', 'replace')
        if out.strip():
            self.log('[%s]' % label)
            self.log(out.rstrip('\n'))
        return out

    def close(self):
        self.running = False
        time.sleep(0.1)
        for x in (self.ser, self.sf):
            try:
                x.close()
            except Exception:
                pass


def parse_ping(out):
    res = {'sent': None, 'recv': None, 'loss': None, 'rtt_avg': None}
    m = re.search(r'(\d+) packets transmitted, (\d+) received, ([\d.]+)% packet loss', out)
    if m:
        res.update(sent=int(m.group(1)), recv=int(m.group(2)), loss=float(m.group(3)))
    mr = re.search(r'min/avg/max/(?:mdev|stddev) = ([\d.]+)/([\d.]+)/([\d.]+)/([\d.]+)', out)
    if mr:
        res.update(rtt_min=float(mr.group(1)), rtt_avg=float(mr.group(2)), rtt_max=float(mr.group(3)))
    return res


def parse_board_ping(out):
    m = re.search(r'(\d+) sent, (\d+) received, ([\d.]+)% loss', out)
    if m:
        return {'sent': int(m.group(1)), 'recv': int(m.group(2)), 'loss_pct': float(m.group(3))}
    return {'sent': None, 'recv': None, 'loss_pct': None}


def parse_iperf(out):
    rows = []
    pat = re.compile(r'\[\s*\d+\]\s+([\d.]+)-\s*([\d.]+)\s+sec\s+'
                     r'([\d.]+)\s+([KMGT]?)Bytes\s+([\d.]+)\s+([KMG]?)bits/sec')
    mul = {'': 1e-6, 'K': 1e-3, 'M': 1.0, 'G': 1e3, 'T': 1e6}
    for m in pat.finditer(out):
        rows.append({'t0': float(m.group(1)), 't1': float(m.group(2)),
                     'mbps': float(m.group(5)) * mul.get(m.group(6), 1.0)})
    return rows


def run_iperf(log, target, duration, args='', interval=5, label='', retries=1):
    last = None
    for attempt in range(retries + 1):
        cmd = '/usr/bin/iperf -c %s -p 5001 -t %d -i %d %s' % (target, duration, interval, args)
        rc, out = sh(cmd, log=log, timeout=duration + 45)
        rows = parse_iperf(out)
        last = {'rc': rc, 'rows': rows}
        if rows:
            r = rows[-1]
            iv = rows[:-1]
            res = {
                'ok': True, 'complete': (r['t1'] - r['t0']) >= (duration - 3), 'rc': rc,
                'mbps': round(r['mbps'], 2),
                'duration_s': round(r['t1'] - r['t0'], 2),
                'intervals': [round(x['mbps'], 2) for x in iv],
                'args': args, 't': duration,
            }
            log('[iperf %s] summary=%.2f Mbps duration=%.1fs intervals=%s' % (
                label, res['mbps'], res['duration_s'], res['intervals']))
            return res
        log('[iperf %s] no bandwidth result (rc=%d)' % (label, rc))
        if attempt < retries:
            time.sleep(3)
    return {'ok': False, 'rc': last['rc'] if last else None, 'args': args}


def get_ipstats(iface):
    rc, out = sh('ip -s -j link show dev %s' % iface, quiet=True, timeout=15)
    try:
        d = json.loads(out)[0]['stats64']
        return {'rx': {k: int(v) for k, v in d['rx'].items()},
                'tx': {k: int(v) for k, v in d['tx'].items()}}
    except Exception:
        return None


def stat_delta(a, b):
    if not a or not b:
        return None
    return {d: {k: b[d][k] - a[d].get(k, 0) for k in b[d]} for d in ('rx', 'tx')}


def ethtool_stats(iface):
    rc, out = sh('sudo -n ethtool -S %s' % iface, quiet=True, timeout=30)
    d = {}
    for line in out.splitlines():
        m = re.match(r'\s*([A-Za-z0-9_]+):\s+(\d+)\s*$', line)
        if m:
            d[m.group(1)] = int(m.group(2))
    return d


def err_delta(a, b):
    if not a or not b:
        return None
    out = {}
    for k in sorted(set(a) | set(b)):
        d = b.get(k, 0) - a.get(k, 0)
        if d and re.search(r'err|drop|miss|fail|timeout|overrun|fifo|collision|carrier|reset', k, re.I):
            out[k] = d
    return out


def start_bg_ping(ip, count):
    return subprocess.Popen(['bash', '-lc', 'ping -n -i 1 -c %d -W 2 %s' % (count, ip)],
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


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--port', default='/dev/ttyACM0')
    ap.add_argument('--baud', type=int, default=921600)
    ap.add_argument('--short-sec', type=int, default=30)
    ap.add_argument('--runs', type=int, default=2)
    ap.add_argument('--window', default='256K')
    ap.add_argument('--stability-sec', type=int, default=120)
    ap.add_argument('--stability-if-under', type=float, default=110.0)
    ap.add_argument('--skip-stability', action='store_true')
    ap.add_argument('--verify-only', action='store_true')
    ap.add_argument('--tag', default='lwip_release')
    ap.add_argument('--log-dir', default=ROOT + '/temp')
    args = ap.parse_args()
    if args.stability_sec > 180:
        return 2
    os.makedirs(args.log_dir, exist_ok=True)
    ts = time.strftime('%Y%m%d_%H%M%S')
    base = 'revb_eth_%s_%s' % (args.tag, ts)
    log_path = os.path.join(args.log_dir, base + '.log')
    serial_path = os.path.join(args.log_dir, base + '_serial.log')
    json_path = os.path.join(args.log_dir, base + '_results.json')
    log = Logger(log_path)
    results = {}
    t0 = time.time()
    board = None
    exit_code = 0
    try:
        log('=' * 78)
        log('TC397 rev B 1000BASE-T1 comparison test (%s)  %s' % (args.tag, time.strftime('%Y-%m-%d %H:%M:%S %z')))
        log('args: %s' % vars(args))
        log('log: %s' % log_path)
        log('=' * 78)
        sh('date -Is; uname -r; grep 6721 /proc/locks || true', log=log)
        sh('ip -br addr show dev %s; sudo -n ethtool %s 2>&1 | grep -E "Speed|Duplex|Link detected" || true' % (ENP, ENP), log=log)

        board = Board(args.port, args.baud, log, serial_path)
        log('[serial] opened %s @ %d' % (args.port, args.baud))
        board.sync()
        ver = board.cmd('version', timeout=10)
        mcu = board.cmd('mcu', timeout=10)
        ifc = board.cmd('ifconfig', timeout=10)
        lnk = board.cmd('link', timeout=10)
        chip = re.search(r'ChipID\s*:\s*(0x[0-9A-Fa-f]+)', mcu)
        build = re.search(r'Build\s*:\s*(.+)', ver)
        results['firmware'] = {
            'chipid': chip.group(1) if chip else None,
            'chipid_rev_b': (chip.group(1).lower() == EXPECTED_CHIPID.lower()) if chip else False,
            'build': build.group(1).strip() if build else None,
            'link_up_1000': ('PHY link: UP' in lnk and 'speed=1000M' in lnk),
            'netif_en0': '192.168.0.100' in ifc,
            'netif_t1s_present': '192.168.1.100' in ifc,
        }
        log('[firmware] %s' % json.dumps(results['firmware']))

        if args.verify_only:
            board.cmd('ethstat', timeout=8)
            board.cmd('geth', timeout=8)
            if results['firmware']['netif_t1s_present']:
                board.cmd('t1stat', timeout=8)
                board.cmd('t1link', timeout=8)
            if not (results['firmware']['chipid_rev_b'] and results['firmware']['link_up_1000']):
                log('[FAIL] verify-only check failed')
                exit_code = 1
            return exit_code

        board.cmd('geth', timeout=8)
        board.cmd('lmon stat', timeout=8)
        board.cmd('ethstat', timeout=8)
        if not results['firmware']['chipid_rev_b']:
            log('[FAIL] ChipID is not rev B 0x8F239793')
            exit_code = 1

        # host setup (already 192.168.0.1/24; runtime only)
        sh('sudo -n ip link set %s up' % ENP, log=log, timeout=15)
        rc, out = sh('ip -4 addr show dev %s' % ENP, quiet=True)
        if '192.168.0.1/24' not in out:
            log('[1000T1] adding 192.168.0.1/24 (runtime)')
            sh('sudo -n ip addr add 192.168.0.1/24 dev %s' % ENP, log=log, timeout=15)

        log('\n===== ping =====')
        rc, out = sh('ping -n -c 4 -W 2 %s' % BOARD, log=log, timeout=20)
        r = parse_ping(out)
        results['host_ping'] = r
        log('[ping host->board] %s' % r)
        out = board.cmd('ping %s 4 32' % HOST, timeout=15)
        r = parse_board_ping(out)
        results['board_ping'] = r
        log('[ping board->host] %s' % r)
        if r['recv'] != 4:
            exit_code = 1

        ip_a = get_ipstats(ENP)
        eth_a = ethtool_stats(ENP)
        sh('ip -s link show dev %s' % ENP, log=log)
        sh('sudo -n ethtool -S %s' % ENP, log=log, timeout=30)

        results['short'] = []
        args_str = ('-w ' + args.window) if args.window else ''
        for i in range(args.runs):
            log('\n--- short run %d/%d: iperf -t %d -w %s ---' % (i + 1, args.runs, args.short_sec, args.window))
            ri = run_iperf(log, BOARD, args.short_sec, args=args_str, interval=5,
                           label='short%d' % (i + 1))
            results['short'].append(ri)
            board.drain(1.5)
            board.cmd('ethstat', timeout=8)
            board.cmd('link', timeout=8)
            board.cmd('geth', timeout=8)
            out = board.cmd('ping %s 2 32' % HOST, timeout=12)
            results.setdefault('board_ping_post_run', []).append(parse_board_ping(out))
            if not ri['ok'] or not ri.get('complete'):
                exit_code = 1

        elapsed = time.time() - t0
        log('[time] after short runs: %.1fs (stability threshold %.0fs)' % (elapsed, args.stability_if_under))
        if (not args.skip_stability) and elapsed < args.stability_if_under:
            log('\n--- stability: iperf -t %d -w %s + concurrent ping 1/s ---' % (args.stability_sec, args.window))
            ip_s0 = get_ipstats(ENP)
            eth_s0 = ethtool_stats(ENP)
            p = start_bg_ping(BOARD, args.stability_sec)
            log('$ (bg) ping -n -i 1 -c %d -W 2 %s' % (args.stability_sec, BOARD))
            rs = run_iperf(log, BOARD, args.stability_sec, args=args_str, interval=10,
                           label='stability', retries=0)
            ping_out = finish_bg_ping(p, kill=(not rs['ok']))
            log('--- stability concurrent ping ---')
            log(ping_out.rstrip('\n'))
            pr = parse_ping(ping_out)
            results['stability'] = rs
            results['stability_ping'] = pr
            log('[stab ping] %s' % pr)
            if not rs['ok'] or not rs.get('complete'):
                exit_code = 1
            if pr['recv'] is None or pr['recv'] < args.stability_sec - 2:
                exit_code = 1
            board.drain(1.5)
            board.cmd('ethstat', timeout=8)
            board.cmd('link', timeout=8)
            board.cmd('geth', timeout=8)
            board.cmd('lmon stat', timeout=8)
            out = board.cmd('ping %s 4 32' % HOST, timeout=15)
            results['board_ping_post_stability'] = parse_board_ping(out)
            ip_s1 = get_ipstats(ENP)
            eth_s1 = ethtool_stats(ENP)
            results['stability_ip_delta'] = stat_delta(ip_s0, ip_s1)
            results['stability_ethtool_err_delta'] = err_delta(eth_s0, eth_s1)
            log('[stability ip delta] %s' % json.dumps(results['stability_ip_delta']))
            log('[stability ethtool err delta] %s' % json.dumps(results['stability_ethtool_err_delta']))
            sh('ip -s link show dev %s' % ENP, log=log)
            sh('sudo -n ethtool -S %s' % ENP, log=log, timeout=30)
            rpost = parse_ping(sh('ping -n -c 4 -W 2 %s' % BOARD, log=log, timeout=20)[1])
            results['host_ping_post_stability'] = rpost
            log('[ping host->board post-stability] %s' % rpost)
            if rpost['recv'] != 4:
                exit_code = 1
        else:
            log('[stability] SKIPPED (skip flag or short phase too slow: %.1fs >= %.0fs)' % (elapsed, args.stability_if_under))
            results['stability'] = {'skipped': True, 'reason': 'time budget'}

        ip_b = get_ipstats(ENP)
        eth_b = ethtool_stats(ENP)
        results['short_ip_delta'] = stat_delta(ip_a, ip_b)
        results['short_ethtool_err_delta'] = err_delta(eth_a, eth_b)
        log('[all-runs ip delta] %s' % json.dumps(results['short_ip_delta']))
        log('[all-runs ethtool err delta] %s' % json.dumps(results['short_ethtool_err_delta']))

        log('\n===== final board state =====')
        board.sync(timeout=6)
        board.cmd('version', timeout=10)
        board.cmd('ifconfig', timeout=10)
        board.cmd('ethstat', timeout=8)
        board.cmd('geth', timeout=8)
        board.cmd('link', timeout=8)
        board.cmd('lmon stat', timeout=8)

    except Exception as e:
        import traceback
        log('[EXCEPTION] %s' % e)
        log(traceback.format_exc())
        exit_code = 1
    finally:
        if board is not None:
            board.close()
        log('\n' + '=' * 78)
        log('RESULT: %s  elapsed=%.1fs' % ('PASS' if exit_code == 0 else 'FAIL', time.time() - t0))
        log('LOG: %s' % log_path)
        log('SERIAL_LOG: %s' % serial_path)
        log('=' * 78)
        try:
            with open(json_path, 'w', encoding='utf-8') as f:
                json.dump({'timestamp': ts, 'result': 'PASS' if exit_code == 0 else 'FAIL',
                           'elapsed_s': round(time.time() - t0, 1), 'args': vars(args),
                           'results': results}, f, indent=2, ensure_ascii=False)
            log('RESULTS_JSON: %s' % json_path)
        except Exception as e:
            log('json write failed: %r' % (e,))
        log(json.dumps(results, indent=2, ensure_ascii=False))
        log.close()
    return exit_code


if __name__ == '__main__':
    sys.exit(main())
