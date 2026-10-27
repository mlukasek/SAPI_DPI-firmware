"""2026-10-26: bus holdtest on the DPI-1L (plan 9f): WAIT held, /HOLD low, WAIT released -> /HLDA. Saleae on RDY, /HOLD,
/HLDA, /M1 during 20 runs, then longer runs by the console only."""
import sys, threading, urllib.request
sys.path.insert(0, 'E:/SAPI_GIT/SAPI_DPI-firmware/tools')
from logic_capture import capture, lows
LA = 'C:/Users/kiwis/AppData/Local/Temp/claude/E--SAPI-GIT-SAPI-DPI-1/be52ce66-1b79-409b-8ebf-5dc6c43ef44d/scratchpad/la/'
def cmd(c):
    r = urllib.request.Request('http://192.168.1.184/api/v1/cmd?expert=1', c.encode(), method='POST', headers={'X-DPI': '1'})
    return urllib.request.urlopen(r, timeout=120).read().decode(errors='replace').strip()
out = {}
threading.Timer(0.3, lambda: out.setdefault('r', cmd('bus holdtest 20 100'))).start()
c = capture(LA + 'holdtest_l', seconds=1.6, rate=50_000_000, channels=[1, 2, 8, 13], threshold=1.8)
print('console:', out.get('r'))
rdy = [(a, b) for a, b in lows(c, 1) if b - a > 50e-6]
hold = lows(c, 8)
hlda = lows(c, 2)
print('RDY lows > 50 us: %d, /HOLD lows: %d, /HLDA lows: %d' % (len(rdy), len(hold), len(hlda)))
for (ra, rb), (ha, hb), (ga, gb) in list(zip(rdy, hold, hlda))[:5]:
    print('  RDY low %.1f us; /HOLD low %.2f us after RDY low, RDY released %.2f us after /HOLD; /HLDA %.0f ns after RDY '
          'released, /HLDA low %.0f ns, /HOLD released %.0f ns after /HLDA' % ((rb - ra) * 1e6, (ha - ra) * 1e6,
          (rb - ha) * 1e6, (ga - rb) * 1e9, (gb - ga) * 1e9, (hb - ga) * 1e9))
m1 = [t for t, v in c.edges[13] if v == 0]
during = sum(1 for t in m1 for a, b in rdy if a + 2e-6 < t < b)
print('/M1 falling edges while RDY held (after the first 2 us): %d' % during)
for a in ('bus holdtest 200 20', 'bus holdtest 50 1000', 'bus holdtest 20 10000'):
    print(a, '->', cmd(a))
