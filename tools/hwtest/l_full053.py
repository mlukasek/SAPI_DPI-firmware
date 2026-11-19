"""All functions of the DPI-1L with 0.5.3 (2026-10-25; for rev 1.2 2026-11-18: 192.168.1.173, COM22), PASS/FAIL per test. /_PUVODNI/DPITEST is moved to /DPITEST for
the test and back at the end. Never writes A: (no bus master on the DPI-1L to put it back)."""
import json
import os
import socket
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

import xm_matrix as xm

IP = '192.168.1.173'
xm.HOST = IP
B = 'http://' + IP
FW = 'E:/SAPI_GIT/SAPI_DPI-firmware/'
RES = []


def check(name, ok, detail=''):
    RES.append((name, bool(ok), detail))
    print('%-4s %-46s %s' % ('PASS' if ok else 'FAIL', name, str(detail)[:120]), flush=True)


def req(p, data=None, method='GET', tmo=60, hdr=None):
    h = {'X-DPI': '1'}
    h.update(hdr or {})
    r = urllib.request.Request(B + p, data=data, method=method, headers=h)
    try:
        with urllib.request.urlopen(r, timeout=tmo) as f:
            return f.status, f.read()
    except urllib.error.HTTPError as e:
        return e.code, e.read()


def cmd(c):
    return req('/api/v1/cmd?expert=1', c.encode(), 'POST', 120)[1].decode(errors='replace')


def q(p):
    return urllib.parse.quote(p)


def cpm(line, c, tmo=90):
    xm.drain(line)
    xm.typed(line, c + chr(13))
    ok, t = xm.wait_prompt(line, tmo)
    return ok, ' '.join(t.decode('latin-1').split())


def reset(line):
    cmd('sapi reset')
    got = b''
    end = time.time() + 20
    while time.time() < end and b'A>' not in got:
        time.sleep(0.5)
        got += line.raw()
    xm.typed(line, chr(13))
    return xm.wait_prompt(line, 10)[0]


mid = [0]


def mcp(method, params=None):
    mid[0] += 1
    body = json.dumps({'jsonrpc': '2.0', 'id': mid[0], 'method': method, 'params': params or {}}).encode()
    st, data = req('/mcp', body, 'POST', 60, {'Content-Type': 'application/json',
                                               'Accept': 'application/json, text/event-stream'})
    txt = data.decode(errors='replace')
    if txt.startswith('event:') or 'data:' in txt[:20]:
        txt = ''.join(l[5:].strip() for l in txt.splitlines() if l.startswith('data:'))
    return st, json.loads(txt) if txt.strip().startswith('{') else txt


# ---- the test folder back in the root
st, _ = req('/api/v1/rename?from=%s&to=%s' % (q('/_PUVODNI/DPITEST'), q('/DPITEST')), b'', 'POST')
check('rename folder /_PUVODNI/DPITEST -> /DPITEST', st == 200, st)
try:
    # ---- web API
    st, page = req('/')
    check('GET / (the page)', st == 200 and len(page) > 30000, len(page))
    st, s = req('/api/v1/status')
    sj = json.loads(s)
    check('GET status', st == 200 and sj.get('fw') == '0.5.3' and sj.get('board') == 'DPI-1L', (sj.get('fw'), sj.get('sapi')))
    for v in ("status", "cards", "ports", "bench", "disk", "tape", "ramdisk", "time", "wifi", "net", "sd", "config",
              "usb", "sapi", "dpi", "lines", "mem"):
        st, d = req('/api/v1/view?cmd=%s&detail=1' % v)
        check('GET view %s' % v, st == 200 and len(d) > 20, len(d))
    for p in ('/api/v1/ports', '/api/v1/catalog'):
        st, d = req(p)
        check('GET ' + p, st == 200 and len(d) > 100, len(d))
    st, d = req('/api/v1/files?dir=/DPITEST')
    names = [f['n'] for f in json.loads(d)['files']]
    check('files /DPITEST (Czech, Polish, emoji, long names)', st == 200 and 'žába.txt' in names and
          any('dlouhé' in n for n in names) and any('😀' in n for n in names), len(names))
    bad = [n for n in names if not n.startswith('pod') and req('/api/v1/file?path=' + q('/DPITEST/' + n))[0] != 200]
    check('download every file of /DPITEST', not bad, bad)
    blob = os.urandom(262144)
    st1, _ = req('/api/v1/file?path=/DPITEST/W50.BIN&overwrite=1', blob, 'PUT', 120)
    st2, back = req('/api/v1/file?path=/DPITEST/W50.BIN', tmo=120)
    check('upload 256 KB and download it', st1 == 200 and back == blob, (st1, len(back)))
    st, _ = req('/api/v1/file?path=/DPITEST/W50.BIN', blob[:10], 'PUT')
    check('upload without overwrite refused', st != 200, st)
    st, _ = req('/api/v1/rename?from=/DPITEST/W50.BIN&to=' + q('/DPITEST/přejmenováno W50.bin'), b'', 'POST')
    check('rename a file (Czech name)', st == 200, st)
    st, _ = req('/api/v1/mkdir?path=' + q('/DPITEST/nová složka'), b'', 'POST')
    check('mkdir (Czech name)', st == 200, st)
    st, _ = req('/api/v1/rename?from=' + q('/DPITEST/přejmenováno W50.bin') + '&to=' + q('/DPITEST/nová složka/W50.BIN'),
                b'', 'POST')
    check('move a file into the folder', st == 200, st)
    st, _ = req('/api/v1/file?path=' + q('/DPITEST/nová složka'), method='DELETE')
    check('delete a folder that is not empty refused', st != 200, st)
    st1, _ = req('/api/v1/file?path=' + q('/DPITEST/nová složka/W50.BIN'), method='DELETE')
    st2, _ = req('/api/v1/file?path=' + q('/DPITEST/nová složka'), method='DELETE')
    check('delete the file and the empty folder', st1 == 200 and st2 == 200, (st1, st2))
    st, d = req('/api/v1/files?dir=/DPI')
    check('SECRET.INI never listed', st == 200 and 'SECRET' not in d.decode(errors='replace').upper(), st)
    st, _ = req('/api/v1/file?path=/DPI/SECRET.INI')
    check('SECRET.INI never downloaded', st != 200, st)
    st, d = req('/api/v1/mem?addr=0000&len=16')
    check('mem refused on the DPI-1L (no bus master)', st != 200, (st, d[:60]))
    st, d = req('/api/v1/ramdisk')
    check('ramdisk endpoint answers (emulated RAM disk off: error)', st in (200, 404, 409, 503), (st, d[:60]))
    st, d = req('/api/v1/term?line=A&from=0')
    check('GET term line A', st == 200, (st, d[:80]))
    check('cmd help', 'bench' in cmd('help'), '')
    check('cmd time', len(cmd('time')) > 10, cmd('time').strip()[:80])

    # ---- MCP
    st, r = mcp('initialize', {'protocolVersion': '2025-03-26', 'capabilities': {}, 'clientInfo': {'name': 't', 'version': '1'}})
    check('MCP initialize', st == 200 and isinstance(r, dict) and 'result' in r, st)
    st, r = mcp('tools/list')
    tools = [t['name'] for t in r['result']['tools']] if isinstance(r, dict) and 'result' in r else []
    check('MCP tools/list', len(tools) >= 15, len(tools))
    for name, args, want_ok in (('show', {'what': 'status'}, True), ('bench_check', {}, True), ('log', {}, True),
                                ('ini', {}, True), ('files', {'dir': '/DPITEST'}, True),
                                ('read_file', {'path': '/README.TXT'}, True), ('card', {'action': 'list'}, True),
                                ('console', {'command': 'mem'}, True), ('screen', {}, False), ('peek', {'addr': '0000'}, False)):
        st, r = mcp('tools/call', {'name': name, 'arguments': args})
        res = r.get('result', {}) if isinstance(r, dict) else {}
        err = res.get('isError') or 'error' in (r if isinstance(r, dict) else {})
        txt = ' '.join(c.get('text', '') for c in res.get('content', []))[:80]
        check('MCP %s%s' % (name, '' if want_ok else ' (refused on the DPI-1L)'), (not err) == want_ok and st == 200, txt)

    # ---- the DPI console over telnet 23
    s = socket.create_connection((IP, 23), timeout=10)
    time.sleep(1)
    s.settimeout(1)
    try:
        s.recv(4096)
    except socket.timeout:
        pass
    s.sendall(b'dpi\r\n')
    buf = b''
    end = time.time() + 5
    while time.time() < end:
        try:
            buf += s.recv(4096)
        except socket.timeout:
            pass
    s.close()
    check('console over telnet 23 (dpi)', b'0.5.3' in buf, len(buf))
    out = subprocess.run(['python', FW + 'tools/dpi_console.py', '--port', 'COM22', 'dpi'], capture_output=True,
                         text=True, errors='replace').stdout
    check('console over USB (COM22)', '0.5.3' in out, len(out))

    # ---- CP/M: DPI.COM commands, printer, SDCARD from the Z80
    line = xm.Tel(2323)
    time.sleep(1)
    try:
        check('CP/M boot with telnet connected', reset(line), '')
        steps = [('DPI MD /T50', 'OK'), ('DPI CD /T50', 'OK'), ('DPI PWD', '/T50'),
                 ('DPI GET /CTIMNE.TXT B:CTIMNE.TXT', '896 bytes'), ('DPI PUT B:CTIMNE.TXT X.TXT', 'bytes'),
                 ('DPI REN X.TXT Y.TXT', 'OK'), ('DPI DIR', 'Y.TXT'), ('DPI DEL Y.TXT', 'OK'), ('DPI CD /', 'OK'),
                 ('DPI DEL /T50', 'OK'), ('DPI DIR /DPITEST', 'files')]
        for c, want in steps:
            ok, out = cpm(line, c)
            check('CP/M ' + c, ok and want.upper() in out.upper(), out[-90:])
        st, d = req('/api/v1/files?dir=/PRINT')
        before = {f['n'] for f in json.loads(d)['files']} if st == 200 else set()
        p9100 = socket.create_connection((IP, 9100), timeout=10)
        p9100.settimeout(0.5)
        ok, out = cpm(line, 'PIP LST:=B:CTIMNE.TXT')
        got = b''
        end = time.time() + 8
        while time.time() < end:
            try:
                got += p9100.recv(4096)
            except socket.timeout:
                if got:
                    break
        p9100.close()
        check('printer: PIP LST: to raw TCP 9100', ok and len(got) >= 700, len(got))
        time.sleep(6)
        st, d = req('/api/v1/files?dir=/PRINT')
        new = {f['n'] for f in json.loads(d)['files']} - before if st == 200 else set()
        check('printer: a job in /PRINT', len(new) >= 1 or len(got) >= 700, sorted(new)[:3])
        ok, out = cpm(line, 'ERA B:CTIMNE.TXT')
        ok, out = cpm(line, 'DPI SDCARD PC', 60)
        check('CP/M DPI SDCARD PC', ok and 'PC' in out.upper(), out[-80:])
        time.sleep(4)
        st, s = req('/api/v1/status')
        check('status while the card is on the PC', st == 200, json.loads(s).get('sd') if st == 200 else st)
        ok, out = cpm(line, 'DPI SDCARD SAPI', 60)
        check('CP/M DPI SDCARD SAPI', ok, out[-80:])
        ok, out = cpm(line, 'DPI INFO')
        check('CP/M DPI INFO after the card came back', ok and 'v0.5.3' in out, out[-80:])
        ok, out = cpm(line, 'DIR D:')
        check('CP/M DIR D: after the card came back', ok and 'COM' in out, out[-60:])
    finally:
        line.close()

    # ---- dpi restart with CP/M running
    cmd('dpi restart')
    time.sleep(15)
    st, s = req('/api/v1/status')
    check('dpi restart: the DPI is back', st == 200 and json.loads(s).get('fw') == '0.5.3', st)
    line = xm.Tel(2323)
    time.sleep(1)
    try:
        ok, out = cpm(line, 'DIR B:', 30)
        check('CP/M goes on after dpi restart (DIR B:)', ok, out[-60:])
        ok, out = cpm(line, 'DPI INFO', 30)
        check('CP/M DPI INFO after dpi restart', ok and 'v0.5.3' in out, out[-60:])
    finally:
        line.close()
finally:
    st, _ = req('/api/v1/rename?from=%s&to=%s' % (q('/DPITEST'), q('/_PUVODNI/DPITEST')), b'', 'POST')
    check('folder back to /_PUVODNI/DPITEST', st == 200, st)
print('\n%d PASS, %d FAIL' % (sum(1 for r in RES if r[1]), sum(1 for r in RES if not r[1])))
for r in RES:
    if not r[1]:
        print('FAIL', r[0], r[2])
