"""Reset SAPI repeatedly and classify where it ends up (port read rates from the DPI 'stats' command).

    python reset_series.py N rtl|picorom [--com17open] [--probe]

--com17open : keep COM17 (DSM-1V channel A) open during the whole series (pyserial asserts DTR/RTS)
--probe     : when the SAPI ends on the serial console, open COM17 afterwards and send CR, show the answer
"""
import re
import subprocess
import sys
import time

import serial

sys.path.insert(0, __file__.rsplit('\\', 1)[0].rsplit('/', 1)[0])
from dpi_console import at_prompt, start  # noqa: E402

PICOROM = 'E:/SAPI_GIT/PicoROM/picorom.exe'


def dpi(s, cmd, timeout=4.0):
    s.reset_input_buffer()
    s.write(cmd.encode() + b'\r')
    buf = b''
    end = time.time() + timeout
    while time.time() < end:
        buf += s.read(4096)
        if at_prompt(buf):
            break
    return buf.decode(errors='replace')


def stats(s):
    out = dpi(s, 'stats')
    rates = {}
    for m in re.finditer(r'^\s+([0-9A-F]{2})\s+(\d+)\s+(\d+)', out, re.M):
        rates[m.group(1)] = (int(m.group(2)), int(m.group(3)))
    return rates


def classify(r):
    top = max(r.items(), key=lambda kv: kv[1][0])[0] if r else None
    if top == '01':
        return 'ECMON menu (no CP/M)' if r['01'][0] > 30000 else 'AND-1V console'
    if top in ('11', '15'):
        return 'serial console (polls %sh)' % top
    if top in ('0C', '3C'):
        return 'HUNG on FDC (%sh)' % top
    return 'other (top %s)' % top


def reset(how, s):
    if how == 'rtl':
        dpi(s, 'rtl')
    else:
        subprocess.run([PICOROM, 'reset', 'SAPI_P28-01', 'low'], capture_output=True)
        time.sleep(0.3)
        subprocess.run([PICOROM, 'reset', 'SAPI_P28-01', 'z'], capture_output=True)


def probe():
    with serial.Serial('COM17', 9600, timeout=0.5) as c:
        time.sleep(0.2)
        c.reset_input_buffer()
        c.write(b'\r')
        time.sleep(1.0)
        return c.read(200)


def main():
    n = int(sys.argv[1])
    how = sys.argv[2]
    com17open = '--com17open' in sys.argv
    do_probe = '--probe' in sys.argv
    c17 = serial.Serial('COM17', 9600, timeout=0.1) if com17open else None
    if c17:
        print('COM17 open, DTR=%s RTS=%s' % (c17.dtr, c17.rts))
    with serial.Serial('COM14', 115200, timeout=0.05) as s:
        time.sleep(0.3)
        start(s)                        # expert mode for 'stats' (console of 2026-10-16)
        for i in range(n):
            reset(how, s)
            time.sleep(4.0)
            r = stats(s)
            cls = classify(r)
            line = '%2d %-8s %-28s %s' % (i + 1, how, cls,
                                          ' '.join('%s:%d/%d' % (p, v[0], v[1]) for p, v in sorted(r.items())))
            if do_probe and cls.startswith('serial') and not com17open:
                line += '  probe=%r' % probe()
            print(line, flush=True)
    if c17:
        c17.close()


if __name__ == '__main__':
    main()
