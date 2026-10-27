"""2026-10-26: how long do the checks hold the Z80 (/HLDA low): at the start of SAPI (emu_check ~0.2 s, bench check
2 s) and a 'bench check' by hand. argv[1]: a tag for the log."""
import sys, threading, time
sys.path.insert(0, 'E:/SAPI_GIT/SAPI_DPI-firmware/tools')
from logic_capture import capture, lows
import urllib.request
def cmd(c, tmo=60):           # not regr_stack: it runs its stages from sys.argv on import
    r = urllib.request.Request('http://192.168.1.173/api/v1/cmd?expert=1', c.encode(), method='POST',
                               headers={'X-DPI': '1'})
    return urllib.request.urlopen(r, timeout=tmo).read().decode(errors='replace')
LA = 'C:/Users/kiwis/AppData/Local/Temp/claude/E--SAPI-GIT-SAPI-DPI-1/be52ce66-1b79-409b-8ebf-5dc6c43ef44d/scratchpad/la/'
tag = sys.argv[1]

def report(c, what):
    hl = lows(c, 2)
    m1 = [t for t, v in c.edges[13] if v == 0]
    gaps = [(a, b) for a, b in zip(m1, m1[1:]) if b - a > 0.01]      # no M1 for over 10 ms: the reset
    run = gaps[0][1] if gaps else 0.0
    print('%s %s: reset end (M1 again) at %.3f s' % (tag, what, run))
    groups = []
    for a, b in hl:
        if groups and a - groups[-1][-1][1] < 0.05:
            groups[-1].append((a, b))
        else:
            groups.append([(a, b)])
    for g in groups:
        d = [(b - a) * 1e6 for a, b in g]
        print('   at +%.3f s after the reset: %d sessions, %.0f us held in all, longest %.0f us, over %.1f ms' %
              (g[0][0] - run, len(g), sum(d), max(d), (g[-1][1] - g[0][0]) * 1e3))

threading.Timer(0.3, lambda: cmd('sapi reset')).start()
c = capture(LA + 'hold_start_' + tag, seconds=4.0, rate=25_000_000, channels=[2, 8, 13], threshold=1.8)
report(c, 'start of SAPI')
threading.Timer(0.3, lambda: cmd('bench check')).start()
c = capture(LA + 'hold_bc_' + tag, seconds=1.5, rate=25_000_000, channels=[2, 8, 13], threshold=1.8)
report(c, "'bench check'")
