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
from logic_capture import capture, level_at  # noqa: E402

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


# Power comes when RDY (1k pull-up on JPR-1V) rises after a low of more than 1 s with /RES low too: SAPI off at the
# start of the capture, or switched off and on in it. The WAIT of a cold start is as long, but /RES is high in it.
offs = [(a, b) for a, b in lows(1) if b is not None and b - a > 1.0 and level_at(c, 0, (a + b) / 2) == 0]
if offs:
    t_on = offs[-1][1]
    if offs[-1][0] > 0:
        print('SAPI switched off at %.4f s of the capture' % offs[-1][0])
else:
    t_on = 0.0
    print('SAPI was not switched on in the capture')
ms = lambda t: (t - t_on) * 1000  # noqa: E731
m1 = [tt for tt, v in c.edges[13] if v == 0 and tt >= t_on]
res_lows = [(a, b) for a, b in lows(0) if a >= t_on]   # the low while SAPI was off left out
# the power-on reset (MCP100): the first long /RES low, the chatter before it is /RES floating
por = next(((a, b) for a, b in res_lows if b is None or b - a > 0.05), None)
rdy_long = [(a, b) for a, b in lows(1) if a > t_on and (b is None or b - a > 0.01)]
print('power on at %.4f s of the capture' % t_on)
if por:
    chatter = [x for x in m1 if x < por[0]]
    print('/RES floats %.2f ms (/M1 in it: %d), then the power-on reset %.1f-%s ms' % (
        ms(por[0]), len(chatter), ms(por[0]), '?' if por[1] is None else '%.1f' % ms(por[1])))
for a, b in rdy_long:
    run = [x for x in m1 if (not por or por[1] is None or x > por[1]) and x < a]
    inside = [x for x in m1 if a <= x and (b is None or x < b) and (not por or por[1] is None or x > por[1])]
    print('RDY low (WAIT) %.1f-%s ms, %s; /M1 after the power-on reset: before it %d, inside it %d' % (
        ms(a), '?' if b is None else '%.1f' % ms(b), '?' if b is None else '%.0f ms' % ((b - a) * 1000),
        len(run), len(inside)))
    late = [x for x, _ in res_lows if b and x > b]
    if late:
        print('  the reset of the DPI: /RES %.1f ms after the WAIT' % ((late[0] - b) * 1000))
if not rdy_long:
    print('no long WAIT: the DPI did not start cold (powered over USB?)')
