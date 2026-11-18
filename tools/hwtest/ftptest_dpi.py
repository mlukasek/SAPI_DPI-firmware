"""The FTP server of the DPI (common/ftpd.c, 2026-11-18): the checks of Unicard mk4 (tools/tests/ftptest.py there)
and those of the DPI (SECRET.INI, images in use, /DPI, Czech names, the temporary file of STOR), speed.

    python tools/hwtest/ftptest_dpi.py [IP] [password]

Works in /FTPTEST (made and removed). Big file: /ZRMD/A_1116C.BIN (4 MB, only read). Needs an image in use (a
diskette in a PMD32-SD drive, /PMD32) for the checks of 450. Prints one line per check, at the end PASS and FAIL.
"""
import ftplib
import io
import os
import socket
import subprocess
import sys
import time
import urllib.request
import zlib

HOST = sys.argv[1] if len(sys.argv) > 1 else '192.168.1.173'
PW = sys.argv[2] if len(sys.argv) > 2 else 'x'
BIG = '/ZRMD/A_1116C.BIN'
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


f = conn()
check('login, PWD', f.pwd() == '/', f.pwd())
check('FEAT has UTF8', 'UTF8' in resp(f, 'FEAT'))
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
check('MDTM', resp(f, 'MDTM ftptest.bin').startswith('213 20'), resp(f, 'MDTM ftptest.bin'))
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
pmd = [l.split(None, 8)[8] for l in (lambda L: (f.retrlines('LIST /PMD32', L.append), L)[1])([]) if not l.startswith('d')]
used = [n for n in pmd if n.upper() in dpi('disk').upper()]
if used:
    f.sendcmd('PASV')
    check('RETR an image in use: 450', resp(f, 'RETR /PMD32/' + used[0]).startswith('450'), used[0])
    check('RNFR its folder: 450', resp(f, 'RNFR /PMD32').startswith('450'))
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
check('HTTP at the end', alive())
print('\n%d PASS, %d FAIL' % (sum(1 for _, c in RES if c), sum(1 for _, c in RES if not c)))
