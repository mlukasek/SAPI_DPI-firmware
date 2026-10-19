"""SAPI switched on under the Saleae (2026-10-19, the cold start of the DPI: dpi_bus.h).

    python tools/power_on_capture.py [seconds]

Starts a capture of /RES (0), RDY (1) and /M1 (13), then switch SAPI on within the time (20 s by default). Prints
when the first /RES pulse and the first /M1 came, when the DPI pulled RDY low (WAIT) and let it go, how many
instructions the Z80 fetched before the WAIT, and the reset the DPI gives afterwards. Logic 2 with automation on.
For the cold start the DPI must get its power from SAPI only (no USB cable to it): with USB the Pico stays on.
"""
import os
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from logic_capture import capture  # noqa: E402

secs = float(sys.argv[1]) if len(sys.argv) > 1 else 20.0
out = os.path.join(os.getcwd(), 'work', 'cap_power_on')
res = {}
t = threading.Thread(target=lambda: res.setdefault('c', capture(out, seconds=secs, rate=2_000_000,
                                                                     channels=[0, 1, 13])))
t.start()
time.sleep(1.0)
print('capturing %.0f s: switch SAPI on now' % secs, flush=True)
t.join()
c = res['c']


def lows(ch):
    out, lvl, t0 = [], c.init[ch], 0.0
    for tt, v in c.edges[ch]:
        if lvl == 0 and v == 1:
            out.append((t0, tt))
        if v == 0:
            t0 = tt
        lvl = v
    if lvl == 0:
        out.append((t0, None))
    return out


m1 = [tt for tt, v in c.edges[13] if v == 0]
res_lows = lows(0)
rdy_long = [(a, b) for a, b in lows(1) if b is None or b - a > 0.01]
print('/RES low:', ['%.4f s for %s' % (a, '?' if b is None else '%.1f us' % ((b - a) * 1e6)) for a, b in res_lows][:6])
print('first /M1: %s' % ('%.4f s' % m1[0] if m1 else 'none'))
for a, b in rdy_long:
    before = [x for x in m1 if x < a]
    after = [x for x in m1 if b and x > b]
    print('RDY low (WAIT) %.4f-%s s, %s; /M1 before it: %d%s' % (
        a, '?' if b is None else '%.4f' % b, '?' if b is None else '%.0f ms' % ((b - a) * 1000), len(before),
        '' if not after else ', the first after it +%.1f us' % ((after[0] - b) * 1e6)))
    late = [x for x, _ in res_lows if b and x > b]
    if late:
        print('  the reset of the DPI: /RES %.1f ms after the WAIT' % ((late[0] - b) * 1000))
if not rdy_long:
    print('no long WAIT: the DPI did not start cold (powered over USB?)')
