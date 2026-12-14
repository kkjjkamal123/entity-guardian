#!/usr/bin/env python3
"""ENTITY Guardian live dashboard, served from the Pi: python3 dashboard/server.py [port]

Shows what the guardian on QNX is doing. Every protection decision is still made by the guardian;
this page only reads /dev/guardian and its CSV logs, and forwards the whitelisted commands below."""
import csv, glob, json, math, os, re, sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

DEV = os.environ.get('GUARDIAN_DEV', '/dev/guardian')
OUT = os.environ.get('OUT', '/tmp')
HERE = os.path.dirname(os.path.abspath(__file__))
CMD = re.compile(r'^(mode=(baseline|fixed|smart|signal)|link=\d{1,3},\d{1,3})$')
MODES = ('baseline', 'fixed', 'smart', 'signal')
SERIES = ('t', 'risk', 'worst_slack', 'slack_bound95', 'utility', 'signal_age_ms', 'misses', 'e2e_misses', 'cpu')


def num(v):
    try:
        x = float(str(v).rstrip('s%'))
        return None if math.isnan(x) else x
    except ValueError:
        return v


def parse_status(text):
    lines = text.splitlines()
    s = {k: num(v) for k, v in re.findall(r'(\w+)=(\S+)', lines[0])}
    s['mode'] = lines[0].split()[1]
    m = re.search(r'deadline ([\d.]+)\s+end-to-end ([\d.]+)\s+signal: age (\S+) ms\s+rx (\d+)\s+lost (\d+)'
                  r'\s+speed (\S+) km/h\s+steer (\S+) deg', text)
    if m:
        s.update(zip(('risk_deadline', 'risk_e2e', 'signal_age', 'signal_rx', 'signal_lost', 'speed', 'steer'),
                     map(num, m.groups())))
    m = re.search(r'end-to-end (\S+) <= (\S+) ms: jobs (\d+)\s+violations (\d+)\s+worst (\S+) ms', text)
    if m:
        s['e2e'] = dict(zip(('task', 'budget', 'jobs', 'violations', 'worst'), [m[1]] + [num(x) for x in m.groups()[1:]]))
    s['critical'] = [dict(zip(('name', 'period', 'jobs', 'misses', 'worst', 'slack', 'bound_hit'), [g[0]] + [num(x) for x in g[1:]]))
                     for g in re.findall(r'^  (\S+)\s+([\d.]+)ms\s+(\d+)\s+(\d+)\s+([\d.]+)ms\s+(\S+)\s+([\d.]+)%', text, re.M)]
    s['optional'] = [{'name': g[0], 'level': int(g[1]), 'max': int(g[2]), 'utility': num(g[3]), 'k': num(g[4])}
                     for g in re.findall(r'^  (\S+)\s+(\d)/(\d)\s+(\d+)\s+[\d.]+ [\d.]+ [\d.]+\s+([\d.]+)$', text, re.M)]
    m = re.search(r'experiments (\d+)', text)
    s['experiments'] = int(m[1]) if m else 0
    return s


def newest(pattern):
    files = glob.glob(os.path.join(OUT, pattern))
    return max(files, key=os.path.getmtime) if files else None


def read_csv(path):
    try:
        with open(path, newline='') as f:
            r = csv.DictReader(f)
            return [row for row in r if row.get(r.fieldnames[-1]) is not None]  # skip a line still being written
    except OSError:
        return []


def state():
    try:
        with open(DEV) as f:
            status = parse_status(f.read())
    except (OSError, IndexError):
        status = None  # guardian not running: show the most recent run
    g = newest('g_*.csv')
    rows = read_csv(g)[-600:] if g else []  # last 30 s at 50 ms ticks
    series = {k: [num(r.get(k)) if r.get(k) not in (None, '') else None for r in rows] for k in SERIES}
    d = newest('d_*.csv')
    decisions = read_csv(d)[-60:] if d else []
    return {'status': status, 'series': series, 'run': os.path.basename(g) if g else None,
            'last_mode': rows[-1]['mode'] if rows else None, 'decisions': decisions[::-1]}


def results():
    out = []
    for m in MODES:
        rows = read_csv(os.path.join(OUT, f'g_{m}.csv'))
        if len(rows) < 20:
            continue
        util = [num(r['utility']) for r in rows if num(r['utility']) is not None]
        last = rows[-1]
        out.append({'mode': m, 'misses': num(last['misses']), 'e2e_misses': num(last.get('e2e_misses', 0)),
                    'utility': sum(util) / len(util), 'seconds': num(last['t'])})
    return out


class H(BaseHTTPRequestHandler):
    def send(self, code, body, ctype='application/json'):
        b = body if isinstance(body, bytes) else json.dumps(body).encode()
        self.send_response(code)
        self.send_header('Content-Type', ctype)
        self.send_header('Cache-Control', 'no-store')
        self.end_headers()
        self.wfile.write(b)

    def do_GET(self):
        if self.path in ('/', '/index.html'):
            with open(os.path.join(HERE, 'index.html'), 'rb') as f:
                return self.send(200, f.read(), 'text/html; charset=utf-8')
        if self.path == '/api/state':
            return self.send(200, state())
        if self.path == '/api/results':
            return self.send(200, results())
        self.send(404, {'error': 'not found'})

    def do_POST(self):
        if self.path != '/api/cmd':
            return self.send(404, {'error': 'not found'})
        n = int(self.headers.get('Content-Length') or 0)
        cmd = self.rfile.read(min(n, 64)).decode(errors='replace').strip()
        if not CMD.match(cmd):  # trust boundary: only these commands reach the guardian
            return self.send(400, {'error': 'unsupported command'})
        try:
            with open(DEV, 'w') as f:
                f.write(cmd + '\n')
        except OSError as e:
            return self.send(503, {'error': f'guardian not running ({e.strerror})'})
        self.send(200, {'ok': cmd})

    def log_message(self, *a):
        pass


if __name__ == '__main__':
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8080
    print(f'ENTITY Guardian dashboard on http://0.0.0.0:{port}  (reading {DEV} and {OUT}/g_*.csv)')
    ThreadingHTTPServer(('0.0.0.0', port), H).serve_forever()
