"""Set the 72421 clock of the real ZRMD-1 (70h-7Fh) by bus master writes through the DPI web console."""
import datetime
import http.client
import time

import sys
HOST = sys.argv[1] if len(sys.argv) > 1 else '192.168.1.173'
conn = http.client.HTTPConnection(HOST, timeout=20)


def cmd(line):
    conn.request('POST', '/api/v1/cmd?expert=1', body=line.encode(), headers={'X-DPI': '1'})
    return conn.getresponse().read().decode(errors='replace').strip()


def out(port, val):
    r = cmd('bus out %02X %X' % (port, val))
    return r


# round trip of one command, to release CF a half trip early
t0 = time.time()
cmd('bus in 7F')
rtt = time.time() - t0
print('round trip %.0f ms' % (rtt * 1000))

out(0x7F, 0x7)                      # TEST 0, 24 h, STOP, RESET
now = datetime.datetime.now()
target = (now + datetime.timedelta(seconds=4)).replace(microsecond=0)
d = target
digits = [d.second % 10, d.second // 10, d.minute % 10, d.minute // 10, d.hour % 10, d.hour // 10,
          d.day % 10, d.day // 10, d.month % 10, d.month // 10, d.year % 10, (d.year // 10) % 10,
          (d.weekday() + 1) % 7]    # W: 0 = Sunday
for i, v in enumerate(digits):
    out(0x70 + i, v)
out(0x7D, 0x0)                      # CD: no hold, no IRQ flag
left = target.timestamp() - time.time() - rtt / 2
if left < 0:
    raise SystemExit('too late, %.2f s' % left)
time.sleep(left)
out(0x7F, 0x4)                      # CF: running, 24 h
print('released for', target)

time.sleep(5)
regs = []
for p in range(0x70, 0x80):
    r = cmd('bus in %02X' % p)
    regs.append(int(r.split(':')[-1].strip(), 16) & 0x0F)
pc = datetime.datetime.now()
s, mi, h = regs[0] + 10 * regs[1], regs[2] + 10 * regs[3], regs[4] + 10 * regs[5]
dd, mo, yy = regs[6] + 10 * regs[7], regs[8] + 10 * regs[9], regs[10] + 10 * regs[11]
print('card 20%02d-%02d-%02d %02d:%02d:%02d W%d  CD %X CE %X CF %X' % (yy, mo, dd, h, mi, s, regs[12],
                                                                       regs[13], regs[14], regs[15]))
print('PC   %s (after reading 16 registers)' % pc.strftime('%Y-%m-%d %H:%M:%S.%f')[:-3])
