"""PoP demo: where the time goes. Reset with telnet, POP, at T s a 5 s Saleae capture (RDY, /M1, /HOLD, /HLDA),
then 'bus stats' (ports per s). python attr.py <tag> [T]"""
import collections, re, sys, time, urllib.request
sys.path.insert(0, __import__('os').path.join(__import__('os').path.dirname(__import__('os').path.abspath(__file__)), '..')); sys.path.insert(0, 'E:/SAPI_GIT/SAPI_DPI-firmware/tools')
import xm_matrix as xm
from logic_capture import capture, lows
xm.HOST = '192.168.1.173'
LA = 'C:/Users/kiwis/AppData/Local/Temp/claude/E--SAPI-GIT-SAPI-DPI-1/be52ce66-1b79-409b-8ebf-5dc6c43ef44d/scratchpad/la/'
def cmd(c):
    r = urllib.request.Request('http://192.168.1.173/api/v1/cmd?expert=1', c.encode(), method='POST', headers={'X-DPI': '1'})
    return urllib.request.urlopen(r, timeout=30).read().decode(errors='replace')
tag = sys.argv[1]; T = float(sys.argv[2]) if len(sys.argv) > 2 else 128
t = xm.Tel(2323); time.sleep(1); cmd('sapi reset')
got = b''; end = time.time() + 30
while time.time() < end and b'A>' not in got:
    time.sleep(0.5); got += t.raw()
print('boot:', 'A>' if b'A>' in got else 'NO PROMPT', flush=True)
cmd('bus log clear'); xm.typed(t, 'POP' + chr(13)); t0 = time.time()
while time.time() - t0 < T: time.sleep(0.2)
n0 = int(re.match(r'\s*(\d+)', cmd('bus log')).group(1))
c = capture(LA + 'attr_' + tag, seconds=5.0, rate=25_000_000, channels=[1, 2, 6, 8, 13], threshold=1.8)
n1 = int(re.match(r'\s*(\d+)', cmd('bus log')).group(1))
st = cmd('bus stats')
print('frames during the capture window (+HTTP): %d' % (n1 - n0))
lw = [(b - a) * 1e9 for a, b in lows(c, 1)]
tot = sum(lw)
print('RDY low: %d pulses in %.2f s, %.1f per s, total %.1f ms per s (%.1f %% of the time)' %
      (len(lw), c.end, len(lw) / c.end, tot / 1e6 / c.end, tot / 1e9 / c.end * 100))
h = collections.Counter(min(int(d // 250) * 250, 5000) for d in lw)
print('  by length (ns):', ', '.join('%d-%d: %d' % (k, k + 250, h[k]) for k in sorted(h)))
big = sorted(lw)[-5:]
print('  longest (us):', ['%.1f' % (d / 1000) for d in big])
m1 = len(lows(c, 13))
print('/M1: %.0f per s' % (m1 / c.end))
hl = lows(c, 2)
print('/HLDA: %d sessions, %.2f ms per s' % (len(hl), sum(b - a for a, b in hl) * 1e3 / c.end))
import bisect
def level(ch, t):
    e = c.edges[ch]; i = bisect.bisect_right([x for x, v in e], t) - 1
    return e[i][1] if i >= 0 else c.init[ch]
cls = collections.Counter(); dur = collections.Counter()
mr_e = [x for x, v in c.edges[6]]; m1_e = [x for x, v in c.edges[13]]
def lev(edges_t, ch, t):
    i = bisect.bisect_right(edges_t, t) - 1
    return c.edges[ch][i][1] if i >= 0 else c.init[ch]
for a, b in lows(c, 1):
    tm = a + 50e-9
    k = 'M1 fetch' if lev(m1_e, 13, tm) == 0 else ('memory read' if lev(mr_e, 6, tm) == 0 else 'I/O or memory write')
    d = (b - a) * 1e9
    cls[k] += 1; dur[k] += d
for k in cls:
    print('  %-20s %7d (%.0f per s), total %.1f ms per s, mean %.2f us' % (k, cls[k], cls[k] / c.end, dur[k] / 1e6 / c.end, dur[k] / cls[k] / 1e3))
lg = [d for d in lw if d >= 5000]
for lo, hi in ((5e3, 2e4), (2e4, 1e5), (1e5, 1e6), (1e6, 1e8)):
    x = [d for d in lg if lo <= d < hi]
    print('  long %g-%g us: %d, total %.1f ms' % (lo / 1e3, hi / 1e3, len(x), sum(x) / 1e6))
print(st)
