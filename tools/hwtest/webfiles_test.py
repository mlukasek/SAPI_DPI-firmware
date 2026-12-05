"""Tests of the web file operations (2026-11-18): copy of a file and a folder, overwrite, stop, guards."""
import json, os, sys, time, urllib.error, urllib.parse, urllib.request, zlib

B = 'http://' + (sys.argv[1] if len(sys.argv) > 1 else '192.168.1.173')
RES = []


def check(name, ok, detail=''):
    RES.append((name, bool(ok)))
    print('%-4s %-58s %s' % ('PASS' if ok else 'FAIL', name, str(detail)[:110]), flush=True)


def req(p, data=None, method='GET', tmo=120):
    r = urllib.request.Request(B + p, data=data, method=method, headers={'X-DPI': '1'})
    try:
        with urllib.request.urlopen(r, timeout=tmo) as f:
            return f.status, f.read()
    except urllib.error.HTTPError as e:
        return e.code, e.read()


q = lambda s: urllib.parse.quote(s, safe='')


def put(path, data):
    return req('/api/v1/file?path=%s&overwrite=1' % q(path), data, 'PUT')[0]


def get(path):
    return req('/api/v1/file?path=' + q(path))


def files(d):
    st, b = req('/api/v1/files?dir=' + q(d))
    return {f['n']: f for f in json.loads(b)['files']} if st == 200 else None


def copy(fr, to, over=False, wait=True):
    st, b = req('/api/v1/copy?from=%s&to=%s%s' % (q(fr), q(to), '&overwrite=1' if over else ''), b'', 'POST')
    if st != 200 or not wait:
        return st, json.loads(b or b'{}')
    t0 = time.time()
    while True:
        s = json.loads(req('/api/v1/copy')[1])
        if s['state'] in ('done', 'error'):
            s['secs'] = time.time() - t0
            return st, s
        time.sleep(0.2)


def delete(path):
    return req('/api/v1/file?path=' + q(path), method='DELETE')[0]


def rmtree(d):
    fs = files(d)
    for n, f in (fs or {}).items():
        if f['d']:
            rmtree(d + '/' + n)
        else:
            delete(d + '/' + n)
    delete(d)


# a big file of its own, 4 MB (2026-12-05: the image /ZRMD/A_1116C.BIN of the past was only on the card of the DPI-1L)
req('/api/v1/mkdir?path=' + q('/ZRMD'), b'', 'POST')
SRC = '/ZRMD/CPTSRC.BIN'
orig = os.urandom(4 << 20)
put(SRC, orig)
crc0 = zlib.crc32(orig)
delete('/ZRMD/CPT.BIN')
st, s = copy(SRC, '/ZRMD/CPT.BIN')
check('copy 4 MB', st == 200 and s['state'] == 'done' and s['bytes'] == len(orig),
      '%s %d B in %.1f s (%.0f KB/s, %d ms on the DPI)' % (s['state'], s['bytes'], s['secs'], s['bytes'] / 1024 / s['secs'], s['ms']))
st, back = get('/ZRMD/CPT.BIN')
check('the copy is the same (CRC32)', zlib.crc32(back) == crc0, '%08X %08X' % (zlib.crc32(back), crc0))
st, s = copy(SRC, '/ZRMD/CPT.BIN')
check('copy onto an existing file refused', st == 409, s)
put('/ZRMD/CPT24.BIN', bytes(range(24)))     # a small file of its own (2026-12-05: not every card has HELLO.COM)
st, s = copy('/ZRMD/CPT24.BIN', '/ZRMD/CPT.BIN', over=True)
delete('/ZRMD/CPT24.BIN')
st2, b = get('/ZRMD/CPT.BIN')
check('copy onto it with overwrite', st == 200 and s['state'] == 'done' and len(b) == 24, (s['state'], len(b)))
delete('/ZRMD/CPT.BIN')
st, s = copy(SRC, '/ZRMD/CPT.BIN', wait=False)
time.sleep(0.6)
st, b = req('/api/v1/copy', method='DELETE')
s = json.loads(b)
time.sleep(0.3)
fs = files('/ZRMD')
check('stop in the middle: no file, no temporary file', s['state'] == 'error' and 'CPT.BIN' not in fs and '~DPICPY.TMP' not in fs,
      (s['state'], s.get('error'), s['bytes']))
delete(SRC)

# a folder with folders in it, Czech names
rmtree('/CPT1')
rmtree('/CPT2')
req('/api/v1/mkdir?path=' + q('/CPT1'), b'', 'POST')
req('/api/v1/mkdir?path=' + q('/CPT1/sub'), b'', 'POST')
req('/api/v1/mkdir?path=' + q('/CPT1/sub/žluťoučký kůň'), b'', 'POST')
data = {'/CPT1/a.txt': b'hello\r\n', '/CPT1/sub/b.bin': os.urandom(70000), '/CPT1/sub/žluťoučký kůň/č.txt': 'čšř'.encode(),
        '/CPT1/empty.txt': b''}
for p, d in data.items():
    put(p, d)
st, s = copy('/CPT1', '/CPT2')
check('copy a folder with folders', st == 200 and s['state'] == 'done' and s['files'] == 4, (s['state'], s['files'], s.get('error')))
same = all(get(p.replace('/CPT1', '/CPT2', 1))[1] == d for p, d in data.items())
check('every file the same', same)
st, s = copy('/CPT1', '/CPT2')
check('a folder onto an existing one refused', st == 409, s)
st, s = copy('/CPT1', '/CPT1/sub/x')
check('a folder into itself refused', st == 400, s)
st, b = req('/api/v1/rename?from=%s&to=%s' % (q('/CPT1'), q('/CPT1/sub/y')), b'', 'POST')
check('a folder moved into itself refused', st == 400, b)
st, b = req('/api/v1/rename?from=%s&to=%s' % (q('/CPT2'), q('/CPT1/moved')), b'', 'POST')
check('a folder moved into another one', st == 200 and 'moved' in files('/CPT1'), b)
rmtree('/CPT1')
check('cleaned up', files('/CPT1') is None and files('/CPT2') is None)

# guards
rmtree('/DPICPT')
st, s = copy('/DPI', '/DPICPT')
fs = files('/DPICPT') or {}
check('copy of /DPI leaves SECRET.INI out', st == 200 and s['state'] == 'done' and 'SECRET.INI' not in fs and 'DPI.INI' in fs,
      sorted(fs)[:8])
rmtree('/DPICPT')
st, s = copy('/DPI/SECRET.INI', '/X.INI')
check('SECRET.INI can not be copied', st == 403, s)
st, s = copy('/dpi/./secret.ini', '/X.INI')
check('nor by another name', st in (400, 403), s)
st, s = copy('/DPI.INI', '/X.INI')
check('nor the old /DPI.INI', st == 403, s)
st, b = req('/api/v1/rename?from=%s&to=%s' % (q('/PMD32'), q('/PMD32X')), b'', 'POST')
check('a folder with an image in use stays', st == 409, b)
print('%d PASS, %d FAIL' % (sum(r[1] for r in RES), sum(not r[1] for r in RES)))
