"""Martin types POP; frames from the cumulative 'bus log' count every 0.5 s; [cap]: 5 s Saleae at the first frame +
84 s (the demo), WAIT by cycle kind. python man.py <tag> <seconds after the first frame> [nopace] [cap]"""
import bisect, collections, re, sys, time, urllib.request
sys.path.insert(0, 'E:/SAPI_GIT/SAPI_DPI-firmware/tools')
from logic_capture import capture, lows
LA = 'C:/Users/kiwis/AppData/Local/Temp/claude/E--SAPI-GIT-SAPI-DPI-1/be52ce66-1b79-409b-8ebf-5dc6c43ef44d/scratchpad/la/'
def cmd(c):
    r = urllib.request.Request('http://192.168.1.173/api/v1/cmd?expert=1', c.encode(), method='POST', headers={'X-DPI': '1'})
    return urllib.request.urlopen(r, timeout=30).read().decode(errors='replace')
def count(): return int(re.match(r'\s*(\d+)', cmd('bus log')).group(1))
tag, secs = sys.argv[1], float(sys.argv[2]); nopace = 'nopace' in sys.argv; cap = 'cap' in sys.argv
cmd('bus log clear'); t0 = time.time(); pts = []; first = None; capres = None
print('waiting for POP', flush=True)
while first is None or time.time() - first < secs:
    n = count(); t = time.time(); pts.append((t - t0, n))
    if n and first is None:
        first = t; print('first frame', flush=True)
        if nopace: cmd('bus poke BB6E 00')
    if cap and first and capres is None and t - first >= 84:
        c = capture(LA + 'man_' + tag, seconds=5.0, rate=25_000_000, channels=[1, 6, 13], threshold=1.8)
        st = cmd('bus stats'); capres = (c, st)
    time.sleep(0.5)
ev = []
for (ta, na), (tb, nb) in zip(pts, pts[1:]):
    if nb > na: ev += [ta + (tb - ta) * (k + 0.5) / (nb - na) for k in range(nb - na)]
parts = []
for t in ev:
    if parts and t - parts[-1][-1] < 5: parts[-1].append(t)
    else: parts.append([t])
print('%s: %d frames' % (tag, pts[-1][1]))
for s in parts:
    d = s[-1] - s[0]
    print('  %6.1f-%6.1f s: %4d frames, %.2f frames/s' % (s[0], s[-1], len(s), (len(s) - 1) / d if d > 0 else 0))
if capres:
    c, st = capres; lw = lows(c, 1); tot = sum(b - a for a, b in lw)
    print('RDY low: %.0f per s, %.1f %% of the time; /M1 %.0f per s' % (len(lw) / c.end, tot / c.end * 100, len(lows(c, 13)) / c.end))
    m1 = [x for x, v in c.edges[13]]; mr = [x for x, v in c.edges[6]]
    def lev(e, ch, t):
        i = bisect.bisect_right(e, t) - 1
        return c.edges[ch][i][1] if i >= 0 else c.init[ch]
    k = collections.Counter(); d = collections.Counter()
    for a, b in lw:
        x = 'M1' if lev(m1, 13, a + 5e-8) == 0 else 'mem read' if lev(mr, 6, a + 5e-8) == 0 else 'I/O or mem write'
        if b - a >= 1e-3: x = 'long >= 1 ms'
        k[x] += 1; d[x] += b - a
    for x in k: print('  %-17s %7.0f per s, %5.1f %% of the time' % (x, k[x] / c.end, d[x] / c.end * 100))
    print(st)
