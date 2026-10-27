"""2026-10-26 evening, DPI-1L in the rack: check of all Saleae channels (ch 4 newly on /RES at J3/J4)."""
import sys, threading, urllib.request
sys.path.insert(0, 'E:/SAPI_GIT/SAPI_DPI-firmware/tools')
from logic_capture import capture, lows
LA = 'C:/Users/kiwis/AppData/Local/Temp/claude/E--SAPI-GIT-SAPI-DPI-1/be52ce66-1b79-409b-8ebf-5dc6c43ef44d/scratchpad/la/'
def cmd(c):
    r = urllib.request.Request('http://192.168.1.184/api/v1/cmd?expert=1', c.encode(), method='POST', headers={'X-DPI': '1'})
    return urllib.request.urlopen(r, timeout=30).read().decode(errors='replace')
CH = {1: 'RDY', 2: '/HLDA', 3: '/INTA', 4: '/RES', 6: '/MR', 8: '/HOLD', 11: '/INT0', 13: '/M1'}
threading.Timer(0.4, lambda: cmd('bench check')).start()
threading.Timer(1.6, lambda: cmd('sapi reset')).start()
c = capture(LA + 'wire_l', seconds=3.0, rate=25_000_000, channels=list(CH), threshold=1.8)
for ch, nm in CH.items():
    lw = lows(c, ch)
    d = [(b - a) * 1e6 for a, b in lw]
    print('%-6s ch%-2d init %d, %7d edges, %7d low pulses, longest %10.1f us%s' % (nm, ch, c.init[ch], len(c.edges[ch]),
          len(lw), max(d, default=0), ('  first at %.3f s' % lw[0][0]) if lw else ''))
