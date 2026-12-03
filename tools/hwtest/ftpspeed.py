"""FTP speed of the DPI (2026-12-03): RETR and STOR of a 4 MB file a few times, then the longest step of a transfer
in the main loop ('ftp' on the console: while it runs, the emulated cards wait for the main loop).

    python tools/hwtest/ftpspeed.py [IP] [password] [big file] [rounds]

Only reads the big file; STOR goes to /FTPSPEED/big.bin, removed at the end. Right after a start of the DPI the
longest step is that of these transfers only.
"""
import ftplib
import io
import sys
import time
import urllib.request
import zlib

HOST = sys.argv[1] if len(sys.argv) > 1 else '192.168.1.173'
PW = sys.argv[2] if len(sys.argv) > 2 else 'x'
BIG = sys.argv[3] if len(sys.argv) > 3 else '/ZRMD/PRED1120.BIN'
ROUNDS = int(sys.argv[4]) if len(sys.argv) > 4 else 3


def dpi(cmd):
    r = urllib.request.Request('http://%s/api/v1/cmd?expert=1' % HOST, data=cmd.encode(), method='POST',
                               headers={'X-DPI': '1'})
    return urllib.request.urlopen(r, timeout=20).read().decode(errors='replace')


f = ftplib.FTP(encoding='utf-8')
f.connect(HOST, 21, timeout=30)
f.login('dpi', PW)
try:
    f.mkd('/FTPSPEED')
except ftplib.all_errors:
    pass
down, up = [], []
for i in range(ROUNDS):
    b = io.BytesIO()
    t0 = time.time()
    f.retrbinary('RETR ' + BIG, b.write, blocksize=65536)
    down.append(len(b.getvalue()) / 1024 / (time.time() - t0))
    data = b.getvalue()
    t0 = time.time()
    f.storbinary('STOR /FTPSPEED/big.bin', io.BytesIO(data), blocksize=65536)
    up.append(len(data) / 1024 / (time.time() - t0))
    back = io.BytesIO()
    f.retrbinary('RETR /FTPSPEED/big.bin', back.write, blocksize=65536)
    ok = zlib.crc32(back.getvalue()) == zlib.crc32(data)
    print('round %d: RETR %4.0f KB/s, STOR %4.0f KB/s, back the same: %s' % (i + 1, down[-1], up[-1], ok), flush=True)
f.delete('/FTPSPEED/big.bin')
f.rmd('/FTPSPEED')
f.quit()
print('RETR %.0f-%.0f KB/s, STOR %.0f-%.0f KB/s' % (min(down), max(down), min(up), max(up)))
print([l.strip() for l in dpi('ftp').splitlines() if 'main loop' in l][0])
