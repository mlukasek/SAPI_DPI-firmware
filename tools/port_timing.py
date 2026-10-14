"""Timing of the Pico's answers to IN (step 04_port_in), from a Logic 2 capture.

    python tools/port_timing.py work/cap_55 [work/cap_aa ...]

Channels on DKS-1 (2026-10-15): 2 = /IOR, 3 = /IOW, 4, 5, 10, 11 = four data bits.
For every /IOR pulse: width, when the data bits stop changing after the falling edge (our data valid on the
bus), the levels of the data bits just before the rising edge (what the Z80 takes) and the first data edge
after the rising edge (bus released, next cycle).
"""
import bisect
import sys

sys.path.insert(0, __file__.rsplit('\\', 1)[0].rsplit('/', 1)[0])
from logic_capture import load, lows

IOR = 2
DATA = [4, 5, 10, 11]


def pct(xs, p):
    xs = sorted(xs)
    return xs[min(len(xs) - 1, int(p * len(xs)))]


def analyse(path):
    c = load(path)
    times = {ch: [t for t, _ in c.edges[ch]] for ch in DATA}
    vals = {ch: [v for _, v in c.edges[ch]] for ch in DATA}

    def level(ch, t):
        i = bisect.bisect_right(times[ch], t)
        return vals[ch][i - 1] if i else c.init[ch]

    pulses = lows(c, IOR)
    width, settle, release, levels = [], [], [], set()
    for s, e in pulses:
        width.append((e - s) * 1e9)
        last = s
        nxt = None
        for ch in DATA:
            ts = times[ch]
            i = bisect.bisect_left(ts, e)          # first edge at or after the rising edge
            if i and ts[i - 1] > s:
                last = max(last, ts[i - 1])        # last edge inside the pulse
            if i < len(ts):
                nxt = ts[i] if nxt is None else min(nxt, ts[i])
        settle.append((last - s) * 1e9)
        if nxt is not None:
            release.append((nxt - e) * 1e9)
        levels.add(tuple(level(ch, e - 20e-9) for ch in DATA))

    print('%s: %.3f s, %d /IOR pulses' % (path, c.end, len(pulses)))
    print('  /IOR low            ns: min %4.0f  median %4.0f  max %4.0f' % (min(width), pct(width, .5), max(width)))
    print('  data valid after fall ns: median %4.0f  99%% %4.0f  max %4.0f' % (pct(settle, .5), pct(settle, .99), max(settle)))
    print('  next data edge after rise ns: min %4.0f  median %4.0f' % (min(release), pct(release, .5)))
    print('  data bits (ch %s) 20 ns before rise: %s' % (DATA, sorted(levels)))


if __name__ == '__main__':
    for p in sys.argv[1:]:
        analyse(p)
