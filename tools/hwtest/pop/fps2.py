"""Frames of PoP (POPFPS.BIN: OUT (0BFh),A per page flip) from the cumulative count of 'bus log' every 0.5 s (no gaps).
python fps2.py <tag> <seconds> [nopace]; sections = runs of frames split by 5 s without one."""
import re, sys, time, urllib.request
def cmd(c):
    r = urllib.request.Request('http://192.168.1.173/api/v1/cmd?expert=1', c.encode(), method='POST', headers={'X-DPI': '1'})
    return urllib.request.urlopen(r, timeout=30).read().decode(errors='replace')
def count():
    m = re.match(r'\s*(\d+) bytes written', cmd('bus log'))
    return int(m.group(1)) if m else 0
tag, secs = sys.argv[1], float(sys.argv[2]); nopace = 'nopace' in sys.argv[3:]
cmd('bus log clear'); t0 = time.time(); pts = []; done = False
while time.time() - t0 < secs:
    n = count(); t = time.time() - t0; pts.append((t, n))
    if n and not done and nopace:
        cmd('bus poke BB6E 00'); done = True
    time.sleep(0.5)
open('fps2_%s.log' % tag, 'w').write('\n'.join('%.2f %d' % p for p in pts))
# frame arrival times (each step: frames spread over the interval), sections
ev = []
for (ta, na), (tb, nb) in zip(pts, pts[1:]):
    ev += [(ta + (tb - ta) * (k + 0.5) / (nb - na)) for k in range(nb - na)] if nb > na else []
secs_ = []
for t in ev:
    if secs_ and t - secs_[-1][-1] < 5: secs_[-1].append(t)
    else: secs_.append([t])
print('%s: %d frames' % (tag, pts[-1][1]))
for s in secs_:
    d = s[-1] - s[0]
    print('  %6.1f-%6.1f s: %4d frames, %.2f frames/s' % (s[0], s[-1], len(s), (len(s) - 1) / d if d > 0 else 0))
per = {}
for t in ev: per[int(t)] = per.get(int(t), 0) + 1
print('  per s:', ' '.join('%d:%d' % (k, per[k]) for k in sorted(per)))
