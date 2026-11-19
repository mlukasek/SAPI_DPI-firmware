"""Send console commands to the DPI over USB:  python tools/hwtest/dpi_con.py COM25 "status" "dpi" ..."""
import sys
import time

import serial

port = sys.argv[1]
s = serial.Serial(port, 115200, timeout=0.2)
time.sleep(0.3)
s.reset_input_buffer()
s.write(b'\r')
time.sleep(0.4)
s.read(100000)
for cmd in sys.argv[2:]:
    wait = 1.5
    if '|' in cmd:
        cmd, w = cmd.split('|')
        wait = float(w)
    s.write(cmd.encode() + b'\r')
    t = time.time()
    out = b''
    while time.time() - t < wait:
        out += s.read(100000)
    print('>>>', cmd)
    print(out.decode('utf-8', 'replace').replace('\r', ''))
s.close()
