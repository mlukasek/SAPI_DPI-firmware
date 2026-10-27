"""Stage 2 on the DPI-1 (2026-10-27): the mutes over 'dpi restart'. RTC 72421 emulated on 70h beside the physical
clock of the ZRMD-1 (ZRMD-1:70-7F out of [bench]); muted at the start, then 'dpi restart': still muted?"""
import time, urllib.request
B = 'http://192.168.1.173'
def req(p, data=None, method='GET', tmo=60):
    r = urllib.request.Request(B + p, data=data, method=method, headers={'X-DPI': '1'})
    return urllib.request.urlopen(r, timeout=tmo).read()
def cmd(c):
    return req('/api/v1/cmd?expert=1', c.encode(), 'POST').decode(errors='replace')
def wait_up():
    time.sleep(4)
    for _ in range(40):
        try:
            cmd('sapi'); return
        except Exception:
            time.sleep(1)
def log(n=6):
    return [l.strip()[:150] for l in req('/api/v1/file?path=/DPI/LOG.TXT').decode(errors='replace').splitlines()
            if 'RTC' in l or 'muted' in l or 'gate' in l][-n:]
ini0 = open('dpi1_ini_1025.ini', 'rb').read()
assert req('/api/v1/file?path=/DPI/DPI.INI') == ini0, 'DPI.INI is not the one of 25. 10.'
s = ini0.decode('utf-8')
for o, n in (('[card.rtc]\ntype=ZRMD-1\nbase=70h\nenable=0', '[card.rtc]\ntype=ZRMD-1\nbase=70h\nenable=1'),
             ('ports=JPR-1V:00-02,MPH-1V:50-57,ZRMD-1:60-63,ZRMD-1:70-7F', 'ports=JPR-1V:00-02,MPH-1V:50-57,ZRMD-1:60-63')):
    assert s.count(o) == 1, o
    s = s.replace(o, n)
req('/api/v1/file?path=/DPI/DPI.INI&overwrite=1', s.encode('utf-8'), 'PUT')
print(cmd('dpi restart')[:40]); wait_up(); time.sleep(3)
print('1st start:', [l for l in cmd('bench check').splitlines() if 'emulated' in l], log(3))
print(cmd('dpi restart')[:40]); wait_up(); time.sleep(1)
st = req('/api/v1/status').decode(errors='replace')
print('after the 2nd restart, before any check: emu =', st[st.find('"emu"'):st.find('"emu"') + 90])
print('log:', log(4))
print('bench check:', [l for l in cmd('bench check').splitlines() if 'emulated' in l])
req('/api/v1/file?path=/DPI/DPI.INI&overwrite=1', ini0, 'PUT')
assert req('/api/v1/file?path=/DPI/DPI.INI') == ini0
print('DPI.INI back;', cmd('dpi restart')[:20]); wait_up(); time.sleep(3)
print('after restore:', [l for l in cmd('bench check').splitlines() if 'emulated' in l or 'ZRMD' in l])
