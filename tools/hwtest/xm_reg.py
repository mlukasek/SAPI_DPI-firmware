"""2026-10-28: XMODEM matrix with the filter (xmodem=1): both lines UTF-8, then binary; DPI.INI back at the end.
DPI-1, CP/M console on the DSM-1V line A by telnet (reset with DCD)."""
import json
import os
import subprocess
import sys
import time
import urllib.request

import xm_matrix as xm

xm.HOST = '192.168.1.173'
B = 'http://192.168.1.173'
HERE = os.path.dirname(os.path.abspath(__file__))
INI0 = os.path.join(HERE, 'dpi1_ini_1027.ini')     # a copy of DPI.INI as it was before (put it there)


def req(p, data=None, method='GET'):
    r = urllib.request.Request(B + p, data=data, method=method, headers={'X-DPI': '1'})
    return urllib.request.urlopen(r, timeout=30).read()


def cmd(c):
    return req('/api/v1/cmd?expert=1', c.encode(), 'POST').decode(errors='replace')


def boot():
    t = xm.Tel(2323)
    time.sleep(1)
    cmd('sapi reset')
    got = b''
    end = time.time() + 25
    while time.time() < end and b'A>' not in got:
        time.sleep(0.5)
        got += t.raw()
    xm.typed(t, '\r')
    ok, _ = xm.wait_prompt(t, 10)
    t.close()
    return ok


def lines(*cs):
    for c in cs:
        cmd('lines set ' + c)
    print('  lines', json.loads(req('/api/v1/status'))['dsm']['lines'], flush=True)


def matrix(*cases):
    return subprocess.run([sys.executable, os.path.join(HERE, 'xm_matrix.py'), 'c2', '115200'] + list(cases),
                          capture_output=True, text=True).stdout.strip()


ini0 = open(INI0, 'rb').read()
try:
    print('boot with telnet:', boot(), flush=True)
    print('1) both lines UTF-8, XMODEM recognized', flush=True)
    lines('10 charset utf-8', '14 charset utf-8', '10 baud 115200', '10 xmodem on', '14 xmodem on')
    print(matrix('A-tel', 'B-tel'), flush=True)
    print('2) both lines binary, XMODEM recognized', flush=True)
    lines('10 charset binary', '14 charset binary')
    print(matrix('A-tel', 'B-tel'), flush=True)
    print('3) both lines binary, XMODEM not recognized (as before 2026-10-28)', flush=True)
    lines('10 xmodem off', '14 xmodem off')
    print(matrix('A-tel', 'B-tel'), flush=True)
finally:
    lines('10 xmodem on', '14 xmodem on', '10 charset binary', '14 charset utf-8')
    req('/api/v1/file?path=/DPI/DPI.INI&overwrite=1', ini0, 'PUT')
    print('DPI.INI back:', req('/api/v1/file?path=/DPI/DPI.INI') == ini0, flush=True)
    print(cmd('lines').strip(), flush=True)
