"""Regression of the DPI-1L with 0.5.3 (2026-10-25; for rev 1.2 2026-11-18: 192.168.1.173): CP/M by telnet 2323 (reset with telnet connected: DCD), the new
DPI.COM onto every disk that has the old one (from A:, which has the new one already), drives, DPI INFO, 40 KB
SD -> B: -> D: -> SD, 5 resets, XMODEM A and B, status, bench check, bus perf, mem. Never writes A: (no bus master on
the DPI-1L to put it back)."""
import json
import os
import subprocess
import sys
import time
import urllib.request

import xm_matrix as xm

xm.HOST = '192.168.1.173'
B = 'http://192.168.1.173'
HERE = os.path.dirname(os.path.abspath(__file__))


def req(p, data=None, method='GET', tmo=60):
    r = urllib.request.Request(B + p, data=data, method=method, headers={'X-DPI': '1'})
    return urllib.request.urlopen(r, timeout=tmo).read()


def cmd(c):
    return req('/api/v1/cmd?expert=1', c.encode(), 'POST', 120).decode(errors='replace')


def cpm(line, c, tmo=90, show=140):
    xm.drain(line)
    t0 = time.time()
    xm.typed(line, c + chr(13))
    ok, t = xm.wait_prompt(line, tmo)
    out = ' '.join(t.decode('latin-1').split())
    print('%-36s %-9s %5.1f s | %s' % (c, 'ok' if ok else 'NO PROMPT', time.time() - t0, out[-show:]), flush=True)
    return out


def reset(line):
    cmd('sapi reset')
    got = b''
    end = time.time() + 20
    while time.time() < end and b'A>' not in got:
        time.sleep(0.5)
        got += line.raw()
    xm.typed(line, chr(13))
    ok, t = xm.wait_prompt(line, 10)
    return ok


line = xm.Tel(2323)
time.sleep(1)
try:
    print('boot with telnet connected:', 'A>' if reset(line) else 'NO PROMPT', flush=True)
    cpm(line, 'DPI INFO')
    for d in ('B', 'C', 'D', 'E'):
        out = cpm(line, 'DIR %s:DPI.COM' % d)
        if 'DPI' in out.split('DIR %s:DPI.COM' % d)[-1] and 'No File' not in out:
            cpm(line, 'PIP %s:DPI.COM=A:DPI.COM[V]' % d)
            cpm(line, 'STAT %s:DPI.COM' % d)
    for c in ('DIR A:', 'DIR B:', 'DIR D:', 'DIR E:', 'STAT D:'):
        cpm(line, c, show=110)
    data = os.urandom(40960)
    req('/api/v1/file?path=/L50.BIN&overwrite=1', data, 'PUT')
    for c in ('ERA B:L50.BIN', 'ERA D:L50.BIN', 'DPI GET /L50.BIN B:L50.BIN', 'PIP D:L50.BIN=B:L50.BIN[V]',
              'DPI PUT D:L50.BIN /L50D.BIN', 'ERA B:L50.BIN', 'ERA D:L50.BIN'):
        cpm(line, c)
    got = req('/api/v1/file?path=/L50D.BIN')
    print('40 KB SD -> B: -> D: -> SD:', 'SAME' if got == data else 'DIFFERS (%d B)' % len(got), flush=True)
    req('/api/v1/file?path=/L50.BIN', method='DELETE')
    req('/api/v1/file?path=/L50D.BIN', method='DELETE')
    for i in range(5):
        print('reset %d: %s' % (i + 1, 'A>' if reset(line) else 'NO PROMPT'), flush=True)
    cpm(line, 'DIR D:', show=80)
finally:
    line.close()

subprocess.run([sys.executable, os.path.join(HERE, 'xm_matrix.py'), 'c2', '115200', 'A-tel', 'B-tel'])
st = json.loads(req('/api/v1/status'))
print('status: fw %s, cards %s, emu %r, problems %s' % (st.get('fw'), [c['name'] for c in st['cards']], st.get('emu'),
                                                      st.get('problems')))
print('bench check:', ' | '.join(l.strip() for l in cmd('bench check').splitlines()[1:]))
cmd('bus perf lo 3')
time.sleep(3.6)
print(cmd('bus perf').strip())
cmd('bus perf hi 3')
time.sleep(3.6)
print(cmd('bus perf').strip())
print('bus run:', cmd('bus run /HELLO.COM').strip()[:80])
print(' '.join(cmd('mem').split())[:300])
