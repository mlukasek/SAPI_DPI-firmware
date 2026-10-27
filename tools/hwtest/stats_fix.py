"""2026-10-26: 'bus stats' and 'bus cycles' with PoP from the emulated ZRD-1V: the watchdog must answer 0 times."""
import re
import time
import xm_matrix as xm
from regr_stack import cmd, cpm

def wd():
    return int(re.search(r'answered by the watchdog (\d+)', cmd('bus counters')).group(1))

line = xm.Tel(2323)
cmd('sapi reset')
got = b''
end = time.time() + 25
while time.time() < end and b'A>' not in got:
    line.send([0x33])
    time.sleep(0.5)
    got += line.raw()
print('boot:', 'A>' if b'A>' in got else 'NO PROMPT', got[-80:])
if b'A>' not in got:
    raise SystemExit
xm.typed(line, '\r'); xm.wait_prompt(line, 5)
cpm(line, 'DIR')
print('watchdog before PoP:', wd())
xm.drain(line)
xm.typed(line, 'POP\r')
time.sleep(20)
w0 = wd()
r0 = cmd('ramdisk')
print('watchdog after 20 s of PoP:', w0)
for i in range(30):
    cmd('bus stats')
for i in range(10):
    cmd('bus cycles')
w1 = wd()
print('watchdog after 30x bus stats + 10x bus cycles:', w1, '(+%d)' % (w1 - w0))
print('\n'.join(l for l in cmd('ramdisk').splitlines()[:12] if any(k in l for k in ('Z80', 'loads', 'misses', 'main loop'))))
