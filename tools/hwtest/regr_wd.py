"""2026-10-27 morning: which stage of the DPI-1 regression makes the watchdog answer (2 in the last two runs)."""
import re, subprocess, sys, time, urllib.request
def cmd(c):
    r = urllib.request.Request('http://192.168.1.173/api/v1/cmd?expert=1', c.encode(), method='POST', headers={'X-DPI': '1'})
    return urllib.request.urlopen(r, timeout=60).read().decode(errors='replace')
def wd():
    return int(re.search(r'answered by the watchdog (\d+)', cmd('bus counters')).group(1))
w = wd()
print('watchdog at the start:', w, flush=True)
for st in ['base', 'cpm', 'win', 'dbg', 'xm', 'load', 'end']:
    t0 = time.time()
    out = subprocess.run([sys.executable, 'regr_gate.py', st], capture_output=True, text=True, encoding='utf-8', errors='replace').stdout
    bad = [l for l in out.splitlines() if 'NO PROMPT' in l or 'FAIL' in l or 'DIFFER' in l]
    w2 = wd()
    print('%-5s %4.0f s  watchdog +%d%s' % (st, time.time() - t0, w2 - w, ('  problems: %s' % bad[:3]) if bad else ''), flush=True)
    w = w2
