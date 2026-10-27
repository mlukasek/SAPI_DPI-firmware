"""2026-10-26 evening: SAPI and DPI-1L switched off and on together (DPI-1L without USB). 60 s capture, then the
timeline: power-on (/RES and /M1 come up), first long RDY low (the firmware holds WAIT), its end, the /RES pulse of
cold_reset, /HOLD. argv[1] = tag."""
import sys
sys.path.insert(0, 'E:/SAPI_GIT/SAPI_DPI-firmware/tools')
from logic_capture import capture, load, lows
LA = 'C:/Users/kiwis/AppData/Local/Temp/claude/E--SAPI-GIT-SAPI-DPI-1/be52ce66-1b79-409b-8ebf-5dc6c43ef44d/scratchpad/la/'
CH = {1: 'RDY', 2: '/HLDA', 3: '/INTA', 4: '/RES', 8: '/HOLD', 11: '/INT0', 13: '/M1'}   # /MR left out (size)
tag = sys.argv[1]
if len(sys.argv) > 2 and sys.argv[2] == 'load':
    c = load(LA + 'pon_' + tag, list(CH))
else:
    c = capture(LA + 'pon_' + tag, seconds=float(sys.argv[3]) if len(sys.argv) > 3 else 60.0, rate=2_000_000, channels=list(CH), threshold=1.8)
print('capture %.1f s' % c.end)
for ch, nm in CH.items():
    e = c.edges[ch]
    print('%-6s init %d, %8d edges, first %s, last %s' % (nm, c.init[ch], len(e), ('%.4f' % e[0][0]) if e else '-',
          ('%.4f' % e[-1][0]) if e else '-'))
# power: /M1 activity gaps over 0.5 s
m1 = [t for t, v in c.edges[13] if v == 0]
gaps = [(a, b) for a, b in zip(m1, m1[1:]) if b - a > 0.05]
print('/M1 gaps over 50 ms:', ['%.4f-%.4f (%.1f ms)' % (a, b, (b - a) * 1e3) for a, b in gaps][:10])
for ch in (1, 4, 8, 2):
    lw = [(a, b) for a, b in lows(c, ch) if b - a > 20e-6]
    print('%-6s low > 20 us:' % CH[ch], ['%.4f+%.3f ms' % (a, (b - a) * 1e3) for a, b in lw][:12])
for t, v in c.edges[4][:12]:
    print('  /RES %d at %.6f' % (v, t))
