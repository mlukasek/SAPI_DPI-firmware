"""Watch every bit of U6 (off SAPI, 'bus pins' charged value) and the console port itself (RESET of the Pico):
python u6_watch.py COM27 180"""
import re
import sys
import time

import serial
import serial.tools.list_ports as lp

port, secs = sys.argv[1], float(sys.argv[2])
NAMES = ['/RES', '/HLDA', '/AEN', 'MAP1', 'MAP2', '~BTN', 'CFG1', 'CFG2']
s = serial.Serial(port, 115200, timeout=0.05)
s.write(b'\rexpert\r')
time.sleep(0.5)
s.read(100000)
t0 = time.time()
last, presses = None, 0
while time.time() - t0 < secs:
    try:
        s.write(b'bus pins\r')
        t, buf = time.time(), b''
        while time.time() - t < 0.35:
            buf += s.read(100000)
    except serial.SerialException:
        print('%5.1f s  the console port is gone (RESET of the Pico?)' % (time.time() - t0), flush=True)
        s.close()
        while time.time() - t0 < secs and not any(p.device == port for p in lp.comports()):
            time.sleep(0.3)
        print('%5.1f s  the port is back' % (time.time() - t0), flush=True)
        time.sleep(2)
        s = serial.Serial(port, 115200, timeout=0.05)
        s.write(b'\rexpert\r')
        time.sleep(0.5)
        s.read(100000)
        s.write(b'dpi\r')
        time.sleep(0.8)
        up = re.search(rb'up\s+([^\r\n]+)', s.read(100000))
        print('       dpi: up %s' % (up.group(1).decode() if up else '?'), flush=True)
        continue
    m = re.search(rb'charged to 00: ([0-9A-F]{2}), to FF: ([0-9A-F]{2})', buf)
    if not m:
        continue
    v = int(m.group(1), 16)
    if v != last:
        if last is not None and last >> 5 & 1 and not v >> 5 & 1:
            presses += 1
        ch = '' if last is None else '  changed: ' + ', '.join(
            '%s %d->%d' % (NAMES[k], last >> k & 1, v >> k & 1) for k in range(8) if (last ^ v) >> k & 1)
        print('%5.1f s  U6 %02X%s' % (time.time() - t0, v, ch), flush=True)
        last = v
print('BTN presses %d' % presses, flush=True)
