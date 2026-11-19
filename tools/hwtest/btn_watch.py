"""Watch ~BTN in the status register U6 of a DPI-1 (off SAPI): python btn_watch.py COM25 30"""
import re
import sys
import time

import serial

port, secs = sys.argv[1], float(sys.argv[2])
s = serial.Serial(port, 115200, timeout=0.05)
s.write(b'\rexpert\r')
time.sleep(0.5)
s.read(100000)
t0 = time.time()
last, n, presses, buf = None, 0, 0, b''
while time.time() - t0 < secs:
    s.write(b'bus pins\r')
    t = time.time()
    buf = b''
    while time.time() - t < 0.35:
        buf += s.read(100000)
    m = re.search(rb'charged to 00: ([0-9A-F]{2}), to FF: ([0-9A-F]{2})', buf)
    if not m:
        continue
    n += 1
    v = int(m.group(1), 16)
    btn = (v >> 5) & 1
    if btn != last:
        if last == 1 and btn == 0:
            presses += 1
        print('%5.1f s  U6 %02X  ~BTN=%d%s' % (time.time() - t0, v, btn, '  <- pressed' if btn == 0 else ''))
        sys.stdout.flush()
        last = btn
print('samples %d, presses %d' % (n, presses))
