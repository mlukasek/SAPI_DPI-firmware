"""Timing of bus master sessions (step 09_bm_io), from a Logic 2 capture.

    python tools/bm_timing.py work/cap_bm

Channels (docs/pracoviste.md, JP1/JP2 in BM): 13 = /HOLD, 14 = /HLDA (on DKS-1), 2 = /IOR, 3 = /IOW,
4/5/10/11 = D1-D4, 6 = /MR, 7 = /MW.
For every /HOLD pulse: /HOLD -> /HLDA, the strobes inside (width, time from /HLDA fall to the first strobe,
last strobe to /HOLD release), data bits D1-D4 at the end of every strobe, Z80 memory cycles during /HLDA (must be 0).
"""
import bisect
import sys

sys.path.insert(0, __file__.rsplit('\\', 1)[0].rsplit('/', 1)[0])
from logic_capture import load, lows

HOLD, HLDA, IOR, IOW, MR, MW = 13, 14, 2, 3, 6, 7
DATA = [4, 5, 10, 11]


def pct(xs, p):
    xs = sorted(xs)
    return xs[min(len(xs) - 1, int(p * len(xs)))] if xs else float('nan')


def show(name, xs):
    print('  %-36s ns: min %6.0f  median %6.0f  max %6.0f  (%d)' % (name, pct(xs, 0), pct(xs, .5), pct(xs, 1), len(xs)))


def analyse(path):
    c = load(path)
    dt = {ch: ([t for t, _ in c.edges[ch]], [v for _, v in c.edges[ch]]) for ch in DATA}

    def level(ch, t):
        ts, vs = dt[ch]
        i = bisect.bisect_right(ts, t)
        return vs[i - 1] if i else c.init[ch]

    holds = lows(c, HOLD)
    hldas = lows(c, HLDA)
    hlda_start = [s for s, _ in hldas]
    strobes = {ch: lows(c, ch) for ch in (IOR, IOW)}
    mem = sorted(s for ch in (MR, MW) for s, _ in lows(c, ch))

    grant, width_r, width_w, first, last_to_free, release = [], [], [], [], [], []
    reads, writes = {}, []
    mem_during = 0
    for s, e in holds:
        i = bisect.bisect_left(hlda_start, s)
        if i >= len(hldas) or hldas[i][0] > e:
            continue
        h0, h1 = hldas[i]
        grant.append((h0 - s) * 1e9)
        release.append((h1 - e) * 1e9)
        inside = []
        for ch in (IOR, IOW):
            for a, b in strobes[ch]:
                if h0 < a < e:
                    inside.append((a, b, ch))
        inside.sort()
        if inside:
            first.append((inside[0][0] - h0) * 1e9)
            last_to_free.append((e - inside[-1][1]) * 1e9)
        for a, b, ch in inside:
            bits = tuple(level(k, b - 10e-9) for k in DATA)
            if ch == IOR:
                width_r.append((b - a) * 1e9)
                reads[bits] = reads.get(bits, 0) + 1
            else:
                width_w.append((b - a) * 1e9)
                writes.append(bits)
        j = bisect.bisect_left(mem, h0)
        while j < len(mem) and mem[j] < h1:
            mem_during += 1
            j += 1

    print('%s: %.3f s, %d /HOLD pulses, %d with /HLDA' % (path, c.end, len(holds), len(grant)))
    show('/HOLD fall -> /HLDA fall', grant)
    show('/HLDA fall -> first strobe', first)
    show('/IOW (Pico) low', width_w)
    show('/IOR (Pico) low', width_r)
    show('last strobe end -> /HOLD release', last_to_free)
    show('/HOLD release -> /HLDA rise', release)
    print('  Z80 /MR or /MW while /HLDA low: %d' % mem_during)
    print('  D1-D4 at the end of the reads: %s' % reads)
    # writes carry the session counter: D1-D4 = bits 1-4 of 0, 1, 2, ...
    ok = sum(1 for k, bits in enumerate(writes) if bits == tuple((k >> b) & 1 for b in (1, 2, 3, 4)))
    print('  writes whose D1-D4 match a counter starting at 0: %d of %d' % (ok, len(writes)))


if __name__ == '__main__':
    for p in sys.argv[1:]:
        analyse(p)
