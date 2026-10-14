"""Timing of read cycles with WAIT (step 05_wait), from a Logic 2 capture.

    python tools/wait_timing.py work/cap_wait0 [work/cap_wait20 ...]

Channels (docs/pracoviste.md): 1 = RDY, 2 = /IOR, 4, 5, 10, 11 = D1, D2, D3, D4.
For every /IOR pulse that has a RDY pulse inside: /IOR fall -> RDY fall (how fast the PIO stops the Z80),
RDY low time (ARM answer), RDY rise -> /IOR rise (the Z80 finishing the cycle), last data edge before
the RDY rise (data on the bus before the Z80 is released).
"""
import bisect
import sys

sys.path.insert(0, __file__.rsplit('\\', 1)[0].rsplit('/', 1)[0])
from logic_capture import load, lows

RDY, IOR = 1, 2
DATA = [4, 5, 10, 11]


def pct(xs, p):
    xs = sorted(xs)
    return xs[min(len(xs) - 1, int(p * len(xs)))] if xs else float('nan')


def analyse(path):
    c = load(path)
    rdy = lows(c, RDY)
    rdy_start = [s for s, _ in rdy]
    dtimes = sorted(t for ch in DATA for t, _ in c.edges[ch])
    ior = lows(c, IOR)
    to_rdy, rdy_low, rdy_to_end, data_before, width, plain = [], [], [], [], [], []
    for s, e in ior:
        width.append((e - s) * 1e9)
        i = bisect.bisect_left(rdy_start, s)
        if i < len(rdy) and rdy[i][0] < e:
            rs, re_ = rdy[i]
            to_rdy.append((rs - s) * 1e9)
            rdy_low.append((re_ - rs) * 1e9)
            rdy_to_end.append((e - re_) * 1e9)
            j = bisect.bisect_left(dtimes, re_)            # last data edge before RDY rises
            if j and dtimes[j - 1] > s:
                data_before.append((re_ - dtimes[j - 1]) * 1e9)
        else:
            plain.append((e - s) * 1e9)

    print('%s: %.3f s, %d /IOR pulses, %d with RDY' % (path, c.end, len(ior), len(to_rdy)))
    print('  /IOR low               ns: median %6.0f  max %6.0f' % (pct(width, .5), max(width)))
    print('  /IOR fall -> RDY fall  ns: median %6.0f  max %6.0f' % (pct(to_rdy, .5), pct(to_rdy, 1)))
    print('  RDY low                ns: min %6.0f  median %6.0f  max %6.0f'
          % (pct(rdy_low, 0), pct(rdy_low, .5), pct(rdy_low, 1)))
    print('  RDY rise -> /IOR rise  ns: min %6.0f  median %6.0f  max %6.0f'
          % (pct(rdy_to_end, 0), pct(rdy_to_end, .5), pct(rdy_to_end, 1)))
    print('  data stable before RDY rise ns: min %6.0f  median %6.0f' % (pct(data_before, 0), pct(data_before, .5)))


if __name__ == '__main__':
    for p in sys.argv[1:]:
        analyse(p)
