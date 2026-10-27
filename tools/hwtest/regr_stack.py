"""Regression of the DPI-1 after the stack of core 0 moved to the main RAM (2026-10-25). Stages (argv): base, cpm,
win, dbg, xm, load, end. CP/M console over telnet 2323; test files only on B: and D: (never A:, Martin's RAM disk)."""
import json
import os
import re
import subprocess
import sys
import time
import urllib.parse
import urllib.request

import xm_matrix as xm

xm.HOST = '192.168.1.173'
B = 'http://192.168.1.173'
FW = 'E:/SAPI_GIT/SAPI_DPI-firmware/'
HERE = os.path.dirname(os.path.abspath(__file__))
PY = sys.executable


def req(p, data=None, method='GET', tmo=60):
    r = urllib.request.Request(B + p, data=data, method=method, headers={'X-DPI': '1'})
    return urllib.request.urlopen(r, timeout=tmo).read()


def cmd(c, tmo=120):
    return req('/api/v1/cmd?expert=1', c.encode(), 'POST', tmo).decode(errors='replace')


def show(c, keep=None):
    out = cmd(c)
    lines = [l.rstrip() for l in out.strip().splitlines() if l.strip()]
    if keep:
        lines = [l for l in lines if re.search(keep, l)]
    print('DPI# %s' % c)
    for l in lines[:40]:
        print('    ' + l)
    return out


def job(c, tmo=90):
    cmd(c)
    end = time.time() + tmo
    r = ''
    while time.time() < end:
        r = cmd('ramdisk')
        if 'job        none' in r:
            break
        time.sleep(1)
    last = [l.strip() for l in r.splitlines() if 'last job' in l]
    print('%-40s %s' % (c, last[0] if last else r[-200:]))
    return last[0] if last else ''


def cpm(line, c, tmo=40, show_n=150):
    xm.drain(line)
    xm.typed(line, c + '\r')
    ok, t = xm.wait_prompt(line, tmo)
    out = ' '.join(t.decode('latin-1').split())
    print('%-36s %s | %s' % (c, 'ok' if ok else 'NO PROMPT', out[-show_n:]), flush=True)
    return ok, out


def reset_boot(line):
    cmd('sapi reset')
    got = b''
    end = time.time() + 20
    while time.time() < end and b'A>' not in got:
        time.sleep(0.5)
        got += line.raw()
    xm.typed(line, '\r')
    ok, t = xm.wait_prompt(line, 10)
    return ok


def put(name, data):
    req('/api/v1/file?path=%s&overwrite=1' % urllib.parse.quote(name), data, 'PUT')


def status():
    s = json.loads(req('/api/v1/status'))
    print('status: fw %s build %s sapi %s cards %s emu %r problems %s' % (
        s.get('fw'), s.get('build'), s.get('sapi'), [c['name'] + (' MUTED' if c.get('muted') else '') for c in s['cards']],
        s.get('emu'), s.get('problems')))


def stage_base():
    status()
    show('mem', 'stacks|heap |pool  |cache')
    job('ramdisk verify /ZRMD/PRED1025.BIN')
    show('bench check')
    show('bus monitor')


def stage_cpm():
    line = xm.Tel(2323)
    time.sleep(1)
    try:
        print('boot with telnet (DCD) connected:', 'A>' if reset_boot(line) else 'NO PROMPT', flush=True)
        for c in ('DIR A:', 'DIR B:', 'DIR D:', 'DIR E:', 'DPI INFO', 'STAT D:', 'TYPE D:README.TXT'):
            cpm(line, c, show_n=120)
        data = os.urandom(40960)
        put('/R25.BIN', data)
        for c in ('ERA B:R25.BIN', 'ERA D:R25.BIN', 'DPI GET /R25.BIN B:R25.BIN', 'PIP D:R25.BIN=B:R25.BIN[V]',
                  'DPI PUT D:R25.BIN /R25D.BIN', 'ERA B:R25.BIN', 'ERA D:R25.BIN'):
            cpm(line, c)
        got = req('/api/v1/file?path=/R25D.BIN')
        print('40 KB SD -> B: -> D: -> SD:', 'SAME' if got == data else 'DIFFERS (%d B)' % len(got), flush=True)
        req('/api/v1/file?path=/R25.BIN', method='DELETE')
        req('/api/v1/file?path=/R25D.BIN', method='DELETE')
        for i in range(5):
            print('reset %d: %s' % (i + 1, 'A>' if reset_boot(line) else 'NO PROMPT'), flush=True)
        cpm(line, 'DIR B:', show_n=80)
    finally:
        line.close()
    show('cards')


def stage_win():
    for n in ('WINT.COM', 'WINX.COM'):
        put('/DPITEST/' + n, open(FW + 'tests/z80/' + n.lower(), 'rb').read())
    show('bus win on', 'memory window')
    show('bus win text C000 "Ahoj z DPI-1, tohle cte Z80 z okna C000h.$"')
    line = xm.Tel(2323)
    time.sleep(1)
    try:
        cpm(line, '')
        for n in ('WINT', 'WINX'):
            cpm(line, 'DPI GET /DPITEST/%s.COM B:%s.COM' % (n, n))
        cpm(line, 'B:WINT 00')
        show('bus win', 'switches|accesses|behind|at most')
        show('bus win peek C000 16')
        show('bus win load /DPITEST/WINXC.BIN')
        cpm(line, 'B:WINX')
        show('bus win', 'switches|accesses|behind|at most')
        cpm(line, 'ERA B:WINT.COM')
        cpm(line, 'ERA B:WINX.COM')
    finally:
        line.close()
    # WINLOOP: the fastest reads from the window, the collisions in the banks with and without the web, then a reset
    show('bus run /DPITEST/WINLOOP.COM')
    time.sleep(2)
    subprocess.run([PY, os.path.join(HERE, '..', 'perfrun.py'), 'after', 'win'])
    subprocess.run([PY, os.path.join(HERE, '..', 'perfrun.py'), 'after', 'load', 'win'])
    show('bus win', 'switches|accesses|behind|at most')
    line = xm.Tel(2323)
    time.sleep(1)
    try:
        print('reset in WINLOOP:', 'A>' if reset_boot(line) else 'NO PROMPT')
        show('bus win', 'switches|lost')
        cpm(line, 'DIR D:', show_n=80)
    finally:
        line.close()
    show('bus win off', 'memory window')


def stage_dbg():
    subprocess.run([PY, os.path.join(HERE, 'dbg3_test.py')])


def stage_xm():
    subprocess.run([PY, os.path.join(HERE, 'xm_matrix.py'), 'c2', '115200', 'A-tel', 'B-tel'])


def stage_load():
    subprocess.run([PY, os.path.join(HERE, '..', 'stackload.py'), '300'])


def stage_end():
    status()
    show('mem', 'stacks|heap |pool  |cache|lent')
    job('ramdisk verify /ZRMD/PRED1025.BIN')
    show('bus monitor')
    show('bus counters')
    show('bus loop')
    show('log', 'rror|fail|FAIL|problem|reset')


for st in sys.argv[1:]:
    print('\n===== %s %s' % (st, time.strftime('%H:%M:%S')), flush=True)
    globals()['stage_' + st]()
