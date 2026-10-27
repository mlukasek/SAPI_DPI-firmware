"""Day 26. 10. (after the fix of bus stats; the night 25./26. 10. as before): Prince of Persia (current build) from the emulated ZRD-1V on 60h of the DPI-1 (plan 12.2: core 0
over 200 ms, SD writes of the RAM disk). Every 60 s the state of the RAM disk, the main loop, counters; every 10 min
mem. A WAIT hang (plan 10c): Saleae (RDY, WAIT of the DPI, /INTA, /INT0, /M1, /HOLD, /HLDA), then 'dpi restart',
Saleae again (once). Only reads: no bus master.   python night_mon.py <hours> <log>"""
import re
import sys
import time
import urllib.request

sys.path.insert(0, 'E:/SAPI_GIT/SAPI_DPI-firmware/tools')
from logic_capture import capture

B = 'http://192.168.1.173'
LA = 'C:/Users/kiwis/AppData/Local/Temp/claude/E--SAPI-GIT-SAPI-DPI-1/be52ce66-1b79-409b-8ebf-5dc6c43ef44d/scratchpad/la/'
HOURS = float(sys.argv[1])
LOG = open(sys.argv[2], 'a', encoding='utf-8', buffering=1)
CH = [1, 2, 3, 4, 8, 11, 13, 6]
NAMES = {1: 'RDY', 2: '/HLDA', 3: '/INTA', 4: 'WAIT(DPI)', 8: '/HOLD', 11: '/INT0', 13: '/M1', 6: '/MR'}


def log(*a):
    LOG.write(time.strftime('%H:%M:%S ') + ' '.join(str(x) for x in a) + '\n')


def cmd(c, tmo=30):
    r = urllib.request.Request(B + '/api/v1/cmd?expert=1', c.encode(), method='POST', headers={'X-DPI': '1'})
    return urllib.request.urlopen(r, timeout=tmo).read().decode(errors='replace')


def pick(text, keys):
    return ' | '.join(' '.join(l.split()) for l in text.splitlines() if any(k in l for k in keys))


def snap(tag):
    try:
        c = capture(LA + 'night_' + tag, seconds=0.02, rate=50_000_000, channels=CH, threshold=1.8)
        log('  Saleae', tag, ' '.join('%s=%d(%d)' % (NAMES[k], c.init[k], len(c.edges[k])) for k in CH))
    except Exception as e:
        log('  Saleae failed', e)


end = time.time() + HOURS * 3600
n = 0
hang = 0
handled = False
log('start, PoP from the emulated ZRD-1V 60h')
while time.time() < end:
    n += 1
    try:
        rd = cmd('ramdisk')
        log('ramdisk', pick(rd, ('cache', 'Z80', 'loads', 'written', 'misses', 'main loop', 'SD writes')))
        log('loop', ' '.join(cmd('bus loop').split())[:200])
        mon = cmd('bus monitor')
        log('monitor', ' '.join(mon.split())[:200])
        log('counters', ' '.join(cmd('bus counters').split())[:200])    # the watchdog must stay at 0
        if n % 10 == 1:
            log('mem', pick(cmd('mem'), ('stacks', 'heap ', 'cache')))
        pins = cmd('bus pins')
        m1 = re.search(r'/M1=(\d)', pins).group(1)
        inta = re.search(r'/INTA=(\d)', pins).group(1)
        st = cmd('bus stats')                                            # the sniffer only (no 'bus cycles':
        cyc = ' '.join(st.split())[:120]                                 # it takes the emulated ports away)
        quiet = not re.search(r'^\s+[0-9A-F]{2}\s+\d+\s+\d+', st, re.M)  # PoP does I/O all the time
        log('ports', cyc[25:])
        if quiet or (m1 == '0' and inta == '0'):
            hang += 1
            log('POSSIBLE HANG', hang, pins.splitlines()[0][:120], cyc)
        else:
            hang = 0
        if hang >= 3 and not handled:
            handled = True
            log('HANG: diagnostics')
            log(pins)
            snap('before')
            log(cmd('dpi restart')[:120])
            time.sleep(15)
            log('after dpi restart:', cmd('bus pins').splitlines()[0][:120], ' '.join(cmd('bus stats').split())[:120])
            snap('after')
    except Exception as e:
        log('error', repr(e)[:150])
    time.sleep(60)
log('end')
