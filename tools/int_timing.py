"""Timing of interrupts /INT0 -> /INTA (step 08_int), from a Logic 2 capture.

    python tools/int_timing.py work/cap_int

Channels (docs/pracoviste.md): 13 = /INT0, 14 = /INTA (on DKS-1 while measuring 08_int), 8 = STSTB, 12 = CLK,
4/5/10/11 = D1-D4, 6 = /MR, 7 = /MW, 3 = /IOW.
For every /INT0 pulse: /INT0 fall -> /INTA fall (Z80 accepts), /INTA width, /INTA fall -> /INT0 rise (the Pico
releases the request), /INT0 rise relative to the /INTA rise (must be before the handler can re-enable),
STSTB inside /INTA, data bits D1-D4 at the end of /INTA (what the Z80 reads as the vector byte).
"""
import bisect
import sys

sys.path.insert(0, __file__.rsplit('\\', 1)[0].rsplit('/', 1)[0])
from logic_capture import load, lows

INT0, INTA, STSTB, CLK = 13, 14, 8, 12
DATA = [4, 5, 10, 11]


def pct(xs, p):
    xs = sorted(xs)
    return xs[min(len(xs) - 1, int(p * len(xs)))] if xs else float('nan')


def show(name, xs):
    print('  %-34s ns: min %6.0f  median %6.0f  max %6.0f' % (name, pct(xs, 0), pct(xs, .5), pct(xs, 1)))


def analyse(path):
    c = load(path)
    ints = lows(c, INT0)
    intas = lows(c, INTA)
    inta_start = [s for s, _ in intas]
    st_rise = [t for t, v in c.edges[STSTB] if v == 1]
    clk_fall = [t for t, v in c.edges[CLK] if v == 0]
    dt = {ch: ([t for t, _ in c.edges[ch]], [v for _, v in c.edges[ch]]) for ch in DATA}

    def level(ch, t):
        ts, vs = dt[ch]
        i = bisect.bisect_right(ts, t)
        return vs[i - 1] if i else c.init[ch]

    accept, width, release, before_end, ststb, clocks = [], [], [], [], [], []
    vectors = {}
    for s, e in ints:
        i = bisect.bisect_left(inta_start, s)
        if i >= len(intas) or intas[i][0] > e + 1e-6:
            continue
        a0, a1 = intas[i]
        accept.append((a0 - s) * 1e9)
        width.append((a1 - a0) * 1e9)
        release.append((e - a0) * 1e9)
        before_end.append((a1 - e) * 1e9)
        j = bisect.bisect_left(st_rise, a0)
        if j < len(st_rise) and st_rise[j] < a1:
            ststb.append((st_rise[j] - a0) * 1e9)
        clocks.append(bisect.bisect_left(clk_fall, a1) - bisect.bisect_left(clk_fall, a0))
        v = tuple(level(ch, a1 - 10e-9) for ch in DATA)
        vectors[v] = vectors.get(v, 0) + 1

    print('%s: %.3f s, %d /INT0 pulses, %d with /INTA' % (path, c.end, len(ints), len(accept)))
    show('/INT0 fall -> /INTA fall', accept)
    show('/INTA low', width)
    show('/INTA fall -> /INT0 rise (Pico)', release)
    show('/INT0 rise before /INTA rise', before_end)
    show('/INTA fall -> STSTB rise', ststb)
    print('  CPU clocks (falling edges) during /INTA: %s' % sorted(set(clocks)))
    print('  D1-D4 at the end of /INTA (vector bits): %s' % vectors)


if __name__ == '__main__':
    for p in sys.argv[1:]:
        analyse(p)
