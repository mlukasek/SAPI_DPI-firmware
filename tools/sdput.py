"""Copy a file from the PC to the SD card in the DPI-1L (firmware with fput/fdata/fclose, e.g. 12_wifi).

    python tools/sdput.py LOCAL_FILE NAME_ON_SD [--port COM14]

Meant also for files with passwords (DPI.INI from E:\\SAPI_GIT\\secret.ini): the content is sent as hex in
pieces of 256 bytes with a checksum and is NEVER printed, neither here nor by the Pico (console echo is off,
the Pico answers only OK/ERR). Only the name and the size are shown.
The console port must not be open in another program (Tera Term).
"""
import argparse
import time

import serial


def wait_quiet(s, quiet=0.3):
    since = time.time()
    while time.time() - since < quiet:
        n = s.in_waiting
        if n:
            s.read(n)
            since = time.time()
        else:
            time.sleep(0.01)


def answer(s):
    """The next line starting with OK or ERR (anything else is dropped unseen)."""
    end = time.time() + 5
    while time.time() < end:
        line = s.readline().decode(errors='replace').strip()
        if line.startswith('OK') or line.startswith('ERR'):
            return line
    return 'ERR timeout'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('local')
    ap.add_argument('name')
    ap.add_argument('--port', default='COM14')
    a = ap.parse_args()
    data = open(a.local, 'rb').read()
    with serial.Serial(a.port, 115200, timeout=1) as s:
        s.write(b'\r')
        wait_quiet(s)
        s.write(b'echo off\r')           # without echo the Pico never sends our data back
        wait_quiet(s)
        s.write(('fput %s %d\r' % (a.name, len(data))).encode())
        r = answer(s)
        if not r.startswith('OK'):
            raise SystemExit('fput: %s' % r)
        for i in range(0, len(data), 256):
            piece = data[i:i + 256]
            for attempt in range(5):
                s.write(('fdata %s %02X\r' % (piece.hex().upper(), sum(piece) & 0xFF)).encode())
                r = answer(s)
                if r == 'OK':
                    break
            else:
                raise SystemExit('fdata failed at byte %d: %s' % (i, r))
        s.write(b'fclose\r')
        r = answer(s)
        s.write(b'echo on\r')
    data = None
    print('%s -> SD:%s, %s' % (a.local, a.name, r))


if __name__ == '__main__':
    main()
