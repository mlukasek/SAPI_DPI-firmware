"""Does 'bench check' leave the address of a physical RAM disk (ZRD-1V, ZRMD-1) where it was? (2026-12-03)

Reads the data port of the card by bus master over the web API (one read per command), nothing is written:
  1. 256 reads: the bytes ref[0..255] from the address where the Z80 left it; the counter of 61h wraps at 256
     without a carry into 62h, so the address is back where it started
  2. 4 reads: must be ref[0..3] (the wrap works on this card)
  3. reads up to a place whose 16 bytes differ from the 16 bytes at most other places (a shift by that many bytes
     shows; the script says by how many it would not), 'bench check' (256 reads of the data port in one session),
     then 16 reads: must be those 16 bytes; repeated --checks times
  4. reads up to a multiple of 256 in total: the address back where the Z80 left it

Between two commands the address is moved for a while: the Z80 must not use the RAM disk meanwhile (CP/M waiting
at its prompt, nobody typing). About 10 s per check.

python tools/hwtest/rd_bench_addr.py [--host dpi.local] [--port 60] [--checks 10]
"""
import argparse
import sys
import urllib.request


def cmd(host, text):
    req = urllib.request.Request('http://%s/api/v1/cmd?expert=1' % host, data=text.encode(), method='POST',
                                 headers={'X-DPI': '1'})
    with urllib.request.urlopen(req, timeout=15) as r:
        return r.read().decode('utf-8', 'replace')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--host', default='dpi.local')
    ap.add_argument('--port', default='60', help='the data port of the RAM disk (hex)')
    ap.add_argument('--checks', type=int, default=5)
    a = ap.parse_args()
    count = 0

    def rd():
        nonlocal count
        out = cmd(a.host, 'bus in %s' % a.port).strip()
        if not out.lower().startswith('port'):
            sys.exit('unexpected answer after %d reads: %r (read up to a multiple of 256 by hand!)' % (count, out))
        count += 1
        return int(out.split(':')[1], 16)

    ref = [rd() for _ in range(256)]
    print('256 reads: %d different values, first 16: %s' % (len(set(ref)), ' '.join('%02X' % v for v in ref[:16])))
    bad = 0
    got = [rd() for _ in range(4)]
    want = [ref[(count - 4 + i) % 256] for i in range(4)]
    ok = got == want
    bad += not ok
    print('after the wrap  %s  want %s  %s' % (' '.join('%02X' % v for v in got), ' '.join('%02X' % v for v in want),
                                               'ok' if ok else 'DIFFERENT'))
    W = 16
    windows = [tuple(ref[(o + i) % 256] for i in range(W)) for o in range(256)]
    blind = {o: [k for k in range(1, 256) if windows[(o + k) % 256] == windows[o]] for o in range(256)}
    best = min(len(b) for b in blind.values())
    places = [o for o in range(256) if len(blind[o]) == best]
    print('the best places: %d, a shift by %s would not show there'
          % (len(places), ', '.join('%+d' % (k if k < 128 else k - 256) for k in blind[places[0]]) or 'nothing'))
    if best > 16:
        print('warning: the page repeats itself a lot, the test says little')
    for n in range(a.checks):
        o = places[n * len(places) // a.checks]     # a different place each time
        while count % 256 != o:
            rd()
        line = [l for l in cmd(a.host, 'bench check').splitlines() if l.strip().upper().startswith(('ZRD', 'ZRMD'))]
        got = [rd() for _ in range(W)]
        want = [ref[(count - W + i) % 256] for i in range(W)]
        ok = got == want
        bad += not ok
        print('bench check %2d at +%02X  %s  want %s  %s  | %s' % (n + 1, (count - W) % 256,
                                                        ' '.join('%02X' % v for v in got),
                                                        ' '.join('%02X' % v for v in want), 'ok' if ok else 'DIFFERENT',
                                                        line[0].strip() if line else '-'))
    while count % 256:
        rd()
    print('%d reads in all (a multiple of 256: the address back where the Z80 left it)' % count)
    print('RESULT: %s' % ('PASS' if not bad else 'FAIL, %d differ' % bad))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
