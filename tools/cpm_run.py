"""Run CP/M commands on SAPI through the serial console (DSM-1V channel A, COM17) and print what they show.

    python tools/cpm_run.py "DPI INFO" "DIR *.COM" [--port COM17] [--timeout 30]

Needs the CP/M console on that line (python tools/load.py --reset serial). Each command is typed with CR; the
output is shown up to the next prompt 'A>' (or the timeout). KOI-8cs2 letters (C0h-FFh) are shown as Czech letters.
"""
import argparse
import sys
import time

import serial

KOI = ('_á_čďěŕ_üíůĺľöňóôäřšťú_éàýž_ˇ_¬_'
       '´Á_ČĎĚŔ_ÜÍŮĹĽÖŇÓÔÄŘŠŤÚ_ÉÀÝŽ_____')


def show(data):
    out = []
    for b in data:
        if b >= 0xC0:
            out.append(KOI[b - 0xC0])
        elif b in (0x0D,):
            continue
        else:
            out.append(chr(b) if b < 0x80 else '?')
    return ''.join(out)


def to_koi(text):
    # typed text -> bytes as the SAPI keyboard sends them: Czech letters as KOI-8cs2
    out = bytearray()
    for ch in text:
        if ch != '_' and ch in KOI:
            out.append(0xC0 + KOI.index(ch))
        else:
            out += ch.encode('ascii', 'replace')
    return bytes(out)


def type_text(s, data, pace):
    # pace: each character waits for its echo (at most 50 ms); returns what came meanwhile
    if not pace:
        s.write(data)
        return b''
    got = b''
    for i in range(len(data)):
        s.write(data[i:i + 1])
        end = time.time() + 0.05
        while time.time() < end and not s.in_waiting:
            time.sleep(0.001)
        got += s.read(s.in_waiting)
    return got


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('commands', nargs='+')
    ap.add_argument('--port', default='COM17')
    ap.add_argument('--timeout', type=float, default=30)
    ap.add_argument('--baud', type=int, default=115200, help='the DSM-1V line: channel A (COM17) runs at 115200 Bd since 2026-10-19; 9600 for the emulated DSM-1')
    ap.add_argument('--rtscts', action='store_true', help='RTS/CTS flow control on the PC side')
    ap.add_argument('--pace', action='store_true',
                    help='type one character at a time and wait for its echo (CP/M does not keep up with a whole '
                         'line at 115200 Bd: "DR:.M" for "DIR B:DPI.COM")')
    a = ap.parse_args()
    with serial.Serial(a.port, a.baud, timeout=0.2, rtscts=a.rtscts) as s:
        time.sleep(0.2)
        s.reset_input_buffer()
        for c in a.commands:
            buf = type_text(s, to_koi(c), a.pace)
            s.write(b'\r')
            end = time.time() + a.timeout
            while time.time() < end and not buf.rstrip().endswith(b'A>'):
                buf += s.read(512)
            sys.stdout.write(show(buf))
            sys.stdout.flush()
    print()


if __name__ == '__main__':
    main()
