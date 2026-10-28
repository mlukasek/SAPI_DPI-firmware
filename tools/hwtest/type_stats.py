"""2026-10-28: TYPE of 40 KB (CR-only lines, no paging) at 115200 and 921600 Bd with 'bus stats' sampled while the
text flows: does the Z80 wait for the DPI (many status reads per character) or is it the Z80 itself?"""
import threading
import time
import urllib.request

import xm_matrix as xm

xm.HOST = '192.168.1.173'
B = 'http://192.168.1.173'


def req(p, data=None, method='GET'):
    r = urllib.request.Request(B + p, data=data, method=method, headers={'X-DPI': '1'})
    return urllib.request.urlopen(r, timeout=60).read()


def cmd(c):
    return req('/api/v1/cmd?expert=1', c.encode(), 'POST').decode(errors='replace')


def line(t, s, tmo):
    xm.drain(t)
    xm.typed(t, s + '\r')
    return xm.wait_prompt(t, tmo)


text = b''.join(b'%05d The quick brown fox jumps over the lazy dog 0123456789 ABCDEFGHIJ\r' % i for i in range(600))[:40960]
req('/api/v1/file?path=/L40.TXT&overwrite=1', text, 'PUT')
t = xm.Tel(2323)
time.sleep(1)
try:
    print('prompt', line(t, '', 5)[0], flush=True)
    print('get', line(t, 'DPI GET /L40.TXT B:L40.TXT', 60)[0], flush=True)
    for bd in (115200, 921600):
        cmd('lines set 10 baud %d' % bd)
        xm.drain(t)
        xm.typed(t, 'TYPE B:L40.TXT\r')
        got = [0]
        t0 = time.time()

        def reader():
            while time.time() - t0 < 45:
                d = t.raw()
                if d:
                    got[0] += len(d)
                    if got[0] > 40000 and b'A>' in d[-4:]:
                        return
                else:
                    time.sleep(0.003)

        th = threading.Thread(target=reader)
        th.start()
        while got[0] < 5000 and time.time() - t0 < 15:
            time.sleep(0.05)
        g0, s0 = got[0], time.time()
        st = cmd('bus stats')
        g1, s1 = got[0], time.time()
        th.join()
        print('== %d Bd: %d B in %.1f s; while stats ran %.0f B/s' % (bd, got[0], time.time() - t0, (g1 - g0) / (s1 - s0)),
              flush=True)
        print(st, flush=True)
    print('era', line(t, 'ERA B:L40.TXT', 20)[0], flush=True)
finally:
    t.close()
    cmd('lines set 10 baud 115200')
    req('/api/v1/file?path=/L40.TXT', None, 'DELETE')
