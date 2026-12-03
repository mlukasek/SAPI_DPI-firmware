"""The FTP server of the DPI (common/ftpd.c, 2026-11-18): the checks of Unicard mk4 (tools/tests/ftptest.py there)
and those of the DPI (SECRET.INI, images in use, /DPI, Czech names, the temporary file of STOR), speed.
2026-12-03: an image in use is read through its card (RETR, the end against the web viewer) but not changed (450);
MLSD, MLST, MFMT, MDTM in UTC; a session in QUIT that does not take its answers ends after 10 s.

    python tools/hwtest/ftptest_dpi.py [IP] [password] [big file]
    FTPTEST_ONLY=quit python tools/hwtest/ftptest_dpi.py [IP]       only the check of QUIT

Works in /FTPTEST (made and removed). Big file: the first of BIGS with 4 MB (only read). An image in use (a
mounted diskette, IDE disk, RAM disk image) is found over the web; without one the checks of 450 are left out.
The DPI time zone is taken as CET (the default). Prints one line per check, at the end PASS and FAIL.
"""
import datetime
import ftplib
import io
import json
import os
import socket
import subprocess
import sys
import time
import urllib.parse
import urllib.request
import zlib

HOST = sys.argv[1] if len(sys.argv) > 1 else '192.168.1.173'
PW = sys.argv[2] if len(sys.argv) > 2 else 'x'
BIGS = [sys.argv[3]] if len(sys.argv) > 3 else ['/ZRMD/A_1116C.BIN', '/ZRMD/PRED1120.BIN']
RES = []


def check(name, cond, info=''):
    RES.append((name, bool(cond)))
    print('%-4s %-48s %s' % ('PASS' if cond else 'FAIL', name, str(info)[:110]), flush=True)


def conn(enc='utf-8'):
    f = ftplib.FTP(encoding=enc)
    f.connect(HOST, 21, timeout=15)
    f.login('dpi', PW)
    return f


def resp(f, cmd):
    try:
        return f.sendcmd(cmd)
    except ftplib.all_errors as e:
        return str(e)


def alive():
    try:
        r = urllib.request.Request('http://%s/api/v1/status' % HOST, headers={'X-DPI': '1'})
        return urllib.request.urlopen(r, timeout=8).status == 200
    except Exception:
        return False


def dpi(cmd):
    r = urllib.request.Request('http://%s/api/v1/cmd?expert=1' % HOST, data=cmd.encode(), method='POST', headers={'X-DPI': '1'})
    return urllib.request.urlopen(r, timeout=20).read().decode(errors='replace')


def web_json(path):
    r = urllib.request.Request('http://%s%s' % (HOST, path), headers={'X-DPI': '1'})
    return json.loads(urllib.request.urlopen(r, timeout=20).read())


def web_peek(path, frm, n):
    r = urllib.request.Request('http://%s/api/v1/peek?path=%s&from=%d&len=%d' % (HOST, urllib.parse.quote(path), frm, n),
                               headers={'X-DPI': '1'})
    return urllib.request.urlopen(r, timeout=20).read()


def in_use():
    """the images the emulated cards have open (the web marks them "u"), [(path, size)]"""
    out = []
    for d in ['/PMD32', '/IDE', '/RAMDISK', '/RMD', '/TAPE', '/FDC', '/RPD', '/ZRMD']:
        try:
            out += [(d + '/' + x['n'], x['s']) for x in web_json('/api/v1/files?dir=' + d)['files'] if x.get('u')]
        except Exception:
            pass
    return out


def quit_test():
    """QUIT while the client takes no answers. TCP holds some KB of answers (the window of the client, 2 KB here,
    and the send buffer of the DPI), then 512 B wait in the session; more closes it (reset). A binary search finds
    the most NOOPs that do not close it; then some fewer and QUIT: TCP full, the 221 waits in the session, which the
    server must abort after 10 s (log: 'did not take its answers after QUIT'). Windows grows the receive window of
    the client by itself, so it often takes the answers after all and the session ends with FIN: the check is that
    every session ends and none is left (2026-12-03: the abort seen once, 1778 NOOP + QUIT: RST after 10 s)."""
    def session(n_noop, quit, wait):
        s = socket.socket()
        s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 2048)
        s.settimeout(5)
        s.connect((HOST, 21))
        s.recv(200)
        s.sendall(b'USER dpi\r\n')
        s.recv(200)
        s.sendall(('PASS %s\r\n' % PW).encode())
        s.recv(200)
        s.sendall(b'NOOP\r\n' * n_noop + (b'QUIT\r\n' if quit else b''))
        time.sleep(wait)
        got, end = b'', 'open'
        s.settimeout(2)
        try:
            while True:
                d = s.recv(65536)
                if not d:
                    end = 'FIN'
                    break
                got += d
        except (ConnectionResetError, ConnectionAbortedError):
            end = 'RST'
        except socket.timeout:
            pass
        s.close()
        return got, end
    lo, hi = 200, 6000                  # lo: held, hi: closed
    while hi - lo > 20:
        mid = (lo + hi) // 2
        got, end = session(mid, False, 3)
        if end == 'open' and got.count(b'200 OK.') == mid:
            lo = mid
        else:
            hi = mid
        time.sleep(1)
    # what TCP holds differs between connections by more than the 512 B of answers (1740 to 1808 NOOPs): a few
    # counts below the limit, until one leaves the 221 waiting; the session must end every time
    ends = []
    for back in (10, 25, 40, 60, 90):
        n = lo - back
        got, end = session(n, True, 15)
        log = dpi('config log')
        hit = any('did not take its answers after QUIT' in l for l in log.splitlines()[-6:])
        ends.append(end)
        if hit:
            break
    time.sleep(2)
    left = [l for l in dpi('ftp').splitlines() if l.strip().startswith('session')]
    return lo, n, '/'.join(ends), hit, all(e in ('RST', 'FIN') for e in ends) and not left


def rmtree(f, d):
    try:
        lines = []
        f.retrlines('LIST ' + d, lines.append)
    except ftplib.all_errors:
        return
    for l in lines:
        n = l.split(None, 8)[8]
        (rmtree(f, d + '/' + n) if l.startswith('d') else resp(f, 'DELE %s/%s' % (d, n)))
    resp(f, 'RMD ' + d)


if os.environ.get('FTPTEST_ONLY') == 'quit':      # only the QUIT check (about a minute)
    most, n, end, hit, ok = quit_test()
    check('QUIT with a flood of answers: every session ends', ok,
          'held up to %d NOOPs; QUIT after %d: %s; abort after 10 s %s' % (most, n, end, 'seen' if hit else 'not needed'))
    sys.exit(0)

f = conn()
check('login, PWD', f.pwd() == '/', f.pwd())
feat = resp(f, 'FEAT')
check('FEAT has UTF8, MLST, MFMT', 'UTF8' in feat and 'MLST type*;size*;modify*;' in feat and 'MFMT' in feat)
check('OPTS MLST', resp(f, 'OPTS MLST type;size;modify;').startswith('200'))
BIG = next((b for b in BIGS if resp(f, 'SIZE ' + b) == '213 4194304'), BIGS[-1])
check('OPTS UTF8 ON', resp(f, 'OPTS UTF8 ON').startswith('200'))
check('SYST', resp(f, 'SYST').startswith('215'))
rmtree(f, '/FTPTEST')
check('MKD /FTPTEST', resp(f, 'MKD /FTPTEST').startswith('257'))
f.cwd('/FTPTEST')

# ---- TYPE (as Unicard) ----
for cmd, code in [('TYPE A', '200'), ('TYPE A N', '200'), ('TYPE a', '200'), ('TYPE I', '200'), ('TYPE L 8', '200'),
                  ('TYPE E', '504'), ('TYPE A T', '504'), ('TYPE L 7', '504'), ('TYPE X', '501'), ('TYPE', '501')]:
    r = resp(f, cmd)
    check(cmd, r.startswith(code), r)

# ---- EPSV ----
check('EPSV', resp(f, 'EPSV').startswith('229'))
check('EPSV 1', resp(f, 'EPSV 1').startswith('229'))
check('EPSV 2', resp(f, 'EPSV 2').startswith('522'))

# ---- STOR, RETR, binary and TYPE A, sizes, MDTM ----
payload = bytes((i * 7 + 3) & 0xFF for i in range(70000)) + b'\r\n\n\r'
f.storbinary('STOR ftptest.bin', io.BytesIO(payload))
buf = io.BytesIO()
f.retrbinary('RETR ftptest.bin', buf.write)
check('STOR + RETR binary', buf.getvalue() == payload, '%d B' % len(buf.getvalue()))
f.sendcmd('TYPE A')
buf = io.BytesIO()
f.retrbinary('RETR ftptest.bin', buf.write)
check('RETR in TYPE A unchanged', buf.getvalue() == payload)
f.sendcmd('TYPE I')
check('SIZE', resp(f, 'SIZE ftptest.bin') == '213 %d' % len(payload), resp(f, 'SIZE ftptest.bin'))
r = resp(f, 'MDTM ftptest.bin')
utc = datetime.datetime.now(datetime.timezone.utc).replace(tzinfo=None)
try:
    off = (datetime.datetime.strptime(r[4:], '%Y%m%d%H%M%S') - utc).total_seconds()
except ValueError:
    off = 1e9
check('MDTM in UTC (within 3 min of now)', abs(off) < 180, '%s, %+.0f s' % (r, off))
lines = []
f.retrlines('MLSD', lines.append)
ml = [l for l in lines if l.endswith(' ftptest.bin')]
check('MLSD: facts of the file', ml and ('size=%d;' % len(payload)) in ml[0] and 'type=file;' in ml[0] and r[4:] in ml[0], ml[:1])
check('MLSD of a file: 501', resp(f, 'MLSD ftptest.bin').startswith('501'))
r2 = resp(f, 'MLST ftptest.bin')
check('MLST of the file', r2.startswith('250') and ('size=%d;' % len(payload)) in r2, r2.replace('\n', ' | ')[:100])
check('MLST of the root', 'type=dir;' in resp(f, 'MLST /'))
check('MFMT', resp(f, 'MFMT 20200102030406 ftptest.bin').startswith('213 Modify=20200102030406'))
check('MDTM after MFMT', resp(f, 'MDTM ftptest.bin') == '213 20200102030406', resp(f, 'MDTM ftptest.bin'))
t = [x['t'] for x in web_json('/api/v1/files?dir=/FTPTEST')['files'] if x['n'] == 'ftptest.bin']
check('MFMT: the local time on the card (CET +1 h)', t == ['2020-01-02 04:04'], t)
lines = []
f.retrlines('MLSD', lines.append)
check('MLSD after MFMT', any('modify=20200102030406;' in l and l.endswith(' ftptest.bin') for l in lines))
check('MFMT of the summer (CEST +2 h)', resp(f, 'MFMT 20250715101112 ftptest.bin').startswith('213') and
      [x['t'] for x in web_json('/api/v1/files?dir=/FTPTEST')['files'] if x['n'] == 'ftptest.bin'] == ['2025-07-15 12:11'])
check('MFMT bad: 501', resp(f, 'MFMT 2020 ftptest.bin').startswith('501') and resp(f, 'MFMT 20201301000000 ftptest.bin').startswith('501'))
check('MFMT of no file: 550', resp(f, 'MFMT 20200102030406 none.bin').startswith('550'))
f.storbinary('APPE ftptest.bin', io.BytesIO(b'TAIL'))
check('APPE', resp(f, 'SIZE ftptest.bin') == '213 %d' % (len(payload) + 4))
f.storbinary('STOR ftptest.bin', io.BytesIO(b'0123456789'))
f.storbinary('STOR ftptest.bin', io.BytesIO(b'AB'), rest=4)
buf = io.BytesIO()
f.retrbinary('RETR ftptest.bin', buf.write)
check('STOR replaces, REST + STOR from 4', buf.getvalue() == b'0123AB', buf.getvalue())
buf = io.BytesIO()
f.retrbinary('RETR ftptest.bin', buf.write, rest=2)
check('REST + RETR from 2', buf.getvalue() == b'23AB', buf.getvalue())

# ---- names: Czech (UTF-8), folders, rename, move ----
cz = 'žluťoučký kůň.txt'
f.storbinary('STOR ' + cz, io.BytesIO('čšř'.encode()))
check('Czech name in NLST', cz in f.nlst())
f.mkd('sub')
f.rename(cz, 'sub/' + cz)
check('RNFR/RNTO into a folder', cz in f.nlst('sub') and cz not in f.nlst())
check('RNTO into itself refused', resp(f, 'RNFR sub') .startswith('350') and resp(f, 'RNTO sub/x').startswith('553'))
check('RMD of a folder not empty refused', resp(f, 'RMD sub').startswith('550'))
check('CWD, CDUP', f.cwd('sub').startswith('250') and f.pwd() == '/FTPTEST/sub' and resp(f, 'CDUP').startswith('250'))
check('CWD to a file refused', resp(f, 'CWD ftptest.bin').startswith('550'))
check('LIST with -la', any('sub' in l for l in (lambda L: (f.retrlines('LIST -la', L.append), L)[1])([])))

# ---- the rules of the DPI ----
lines = []
f.retrlines('LIST /DPI', lines.append)
check('LIST /DPI without SECRET.INI', not any('SECRET' in l.upper() for l in lines) and any('DPI.INI' in l for l in lines), len(lines))
check('RETR SECRET.INI: 550', resp(f, 'RETR /DPI/SECRET.INI').startswith('550'))
check('RETR /dpi/./secret.ini: 550', resp(f, 'RETR /dpi/./secret.ini').startswith('550'))
check('STOR SECRET.INI: 553', resp(f, 'STOR /DPI/SECRET.INI').startswith('553'))
check('DELE SECRET.INI: 550', resp(f, 'DELE /DPI/SECRET.INI').startswith('550'))
check('RMD /DPI: 550', resp(f, 'RMD /DPI').startswith('550'))
check('RNFR /DPI: 550', resp(f, 'RNFR /DPI').startswith('550'))
used = in_use()
if used:
    img, size = used[0]
    tail = min(16384, size)
    buf = io.BytesIO()
    f.retrbinary('RETR ' + img, buf.write, rest=size - tail)
    p = web_peek(img, -tail, tail)      # the viewer gives at most 16383 B
    check('RETR the end of an image in use', len(buf.getvalue()) == tail and buf.getvalue()[:len(p)] == p,
          '%s, %d B, the same as the web viewer' % (img, len(buf.getvalue())))
    sock = f.transfercmd('RETR ' + img)
    head = b''
    while len(head) < 16384:
        d = sock.recv(16384 - len(head))
        if not d:
            break
        head += d
    try:
        r = f.abort()
        if r.startswith('426'):
            f.getresp()
    except ftplib.all_errors:
        pass
    sock.close()
    p = web_peek(img, 0, 16384)
    check('RETR the start of it (ABOR after 16 KB)', head[:len(p)] == p and len(set(p)) > 2,
          '%d B, %d different bytes' % (len(head), len(set(p))))
    check('SIZE of it', resp(f, 'SIZE ' + img) == '213 %d' % size)
    check('DELE of it: 450', resp(f, 'DELE ' + img).startswith('450'))
    f.sendcmd('PASV')
    check('STOR over it: 450', resp(f, 'STOR ' + img).startswith('450'))
    check('MFMT of it: 450', resp(f, 'MFMT 20200102030406 ' + img).startswith('450'))
    check('RNFR its folder: 450', resp(f, 'RNFR ' + img.rsplit('/', 1)[0]).startswith('450'))
else:
    print('     (no image in use: its checks left out)')
check('STOR to the temporary name: 553', resp(f, 'STOR ~DPIFTP0.TMP').startswith('553'))

# ---- PASV leaks, RETR without PASV ----
for i in range(12):
    resp(f, 'PASV' if i & 1 else 'EPSV')
    resp(f, 'RETR /none_%d.bin' % i)
check('PASV after 12x PASV/EPSV + 550', resp(f, 'PASV').startswith('227'))
check('NLST after them', 'sub' in f.nlst())
check('RETR without PASV: 425', resp(f, 'RETR ftptest.bin').startswith('425'))

# ---- speed: 4 MB down and up ----
t0 = time.time()
big = io.BytesIO()
f.retrbinary('RETR ' + BIG, big.write, blocksize=65536)
t1 = time.time()
check('RETR 4 MB', len(big.getvalue()) == 4194304, '%.1f s, %.0f KB/s, CRC32 %08X' % (t1 - t0, 4096 / (t1 - t0), zlib.crc32(big.getvalue())))
t0 = time.time()
f.storbinary('STOR big.bin', io.BytesIO(big.getvalue()), blocksize=65536)
t1 = time.time()
back = io.BytesIO()
f.retrbinary('RETR big.bin', back.write, blocksize=65536)
check('STOR 4 MB, the same back', back.getvalue() == big.getvalue(), '%.1f s, %.0f KB/s' % (t1 - t0, 4096 / (t1 - t0)))

# ---- a STOR cut off leaves the old file and no temporary one ----
sock = f.transfercmd('STOR big.bin')
sock.sendall(b'x' * 100000)
sock.close()
try:
    f.voidresp()
except ftplib.all_errors:
    pass
time.sleep(1)
r = resp(f, 'SIZE big.bin')
names = f.nlst()
check('STOR closed early: the file is the new short one', r == '213 100000', r)
sock = f.transfercmd('STOR big.bin')
sock.sendall(b'y' * 50000)
r = f.abort()                           # 426, then 226 (as Unicard): read both
sock.close()
if r.startswith('426'):
    f.getresp()
time.sleep(1)
names = f.nlst()
check('ABOR during STOR: the old file stays, no ~DPIFTP', resp(f, 'SIZE big.bin') == '213 100000' and not any('DPIFTP' in n.upper() for n in names),
      resp(f, 'SIZE big.bin'))

# ---- ABOR during RETR ----
sock = f.transfercmd('RETR ' + BIG)
got = 0
while got < 200000:
    d = sock.recv(8192)
    if not d:
        break
    got += len(d)
try:
    r = f.abort()
except ftplib.all_errors as e:
    r = str(e)
sock.close()
if r.startswith('426'):
    try:
        f.getresp()
    except ftplib.all_errors:
        pass
check('ABOR during RETR', r.startswith('426') or r.startswith('226'), r)
check('NLST after ABOR', 'sub' in f.nlst())
check('ABOR without a transfer', resp(f, 'ABOR').startswith('226'))

# ---- a third session is turned away, two work ----
g = conn()
try:
    h = ftplib.FTP(encoding='utf-8')
    h.connect(HOST, 21, timeout=10)
    r = h.getwelcome()
except ftplib.all_errors as e:
    r = str(e)
check('third session: 421', r.startswith('421'), r)
check('second session lists', 'sub' in g.nlst('/FTPTEST'))
g.quit()

# ---- PASV and QUIT, disconnects in the middle ----
resp(f, 'PASV')
f.quit()
time.sleep(1)
check('PASV + QUIT', alive())
for i in range(5):
    g = conn()
    g.sendcmd('TYPE I')
    sk = g.transfercmd('RETR ' + BIG)
    sk.recv(30000)
    sk.close()
    g.sock.close()
time.sleep(3)
check('5x disconnect in the middle of RETR', alive())
g = conn()
check('a new session after them', 'sub' in g.nlst('/FTPTEST'))

# ---- active mode (PORT) ----
g.set_pasv(False)
try:
    lines = []
    g.retrlines('LIST /FTPTEST', lines.append)
    check('PORT + LIST', any('sub' in l for l in lines), '%d lines' % len(lines))
except ftplib.all_errors as e:
    check('PORT + LIST (firewall of the PC?)', str(e).startswith('425'), str(e))
g.set_pasv(True)
check('PASV after PORT', 'sub' in g.nlst('/FTPTEST'))

# ---- curl ----
r = subprocess.run(['curl', '-s', '-m', '20', '--user', 'dpi:' + PW, 'ftp://%s/FTPTEST/' % HOST], capture_output=True, text=True)
check('curl LIST', 'sub' in r.stdout, '%d B' % len(r.stdout))
rmtree(g, '/FTPTEST')
check('cleaned up', 'FTPTEST' not in g.nlst('/'))
g.quit()
st = dpi('ftp')
check('ftp on the console', 'since start' in st, st.splitlines()[-1] if st else '')
most, n, end, hit, ok = quit_test()
check('QUIT with a flood of answers: every session ends', ok,
      'held up to %d NOOPs; QUIT after %d: %s; abort after 10 s %s' % (most, n, end, 'seen' if hit else 'not needed'))
check('HTTP at the end', alive())
print('\n%d PASS, %d FAIL' % (sum(1 for _, c in RES if c), sum(1 for _, c in RES if not c)))
