"""Send commands to the DPI firmware console (USB CDC of the Pico) and print the answers.

    python tools/dpi_console.py [--port COM14] [--timeout 10] [--user] "status" "repo 03" ...

Each command is sent with CR, the answer is printed up to the next prompt (or until the timeout). The prompt is
'DPI> ' (everyday commands) or 'DPI# ' (expert mode) since 2026-10-16, '> ' before. With the new console the script
first quietly sends 'color off' and 'expert' (all commands, the old names too); --user stays in the everyday mode.
The port must not be open in another program (Tera Term).
"""
import argparse
import re
import sys
import time

import serial

ANSI = re.compile(rb'\x1b\[[0-9;]*[A-Za-z]')
PROMPT = re.compile(rb'(^|\n)(DPI)?[>#] $')


def clean(buf):
    """bytes without ANSI colours and cursor moves"""
    return ANSI.sub(b'', buf)


def at_prompt(buf):
    return PROMPT.search(clean(buf)) is not None


def read_until_prompt(s, timeout):
    buf = b''
    end = time.time() + timeout
    while time.time() < end:
        buf += s.read(4096)
        if at_prompt(buf):
            break
    return clean(buf).decode(errors='replace').replace('\r\n', '\n')


def start(s, expert=True):
    """A fresh prompt; with the new console no colours and (expert=True) expert mode. True = the new console."""
    s.reset_input_buffer()
    s.write(b'\r')
    out = read_until_prompt(s, 2.0)
    time.sleep(0.15)                            # a second prompt (the welcome when the port opened) goes away
    s.reset_input_buffer()
    new = 'DPI' in out.rsplit('\n', 1)[-1]
    if new:
        for c in ['color off'] + (['expert'] if expert else []):
            s.write(c.encode() + b'\r')
            read_until_prompt(s, 2.0)
    return new


def run(port, commands, timeout, expert=True):
    with serial.Serial(port, 115200, timeout=0.05) as s:
        time.sleep(0.3)
        start(s, expert)
        for cmd in commands:
            s.write(cmd.encode() + b'\r')
            out = read_until_prompt(s, timeout)
            sys.stdout.write(out)
            sys.stdout.flush()


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('--port', default='COM14')
    ap.add_argument('--timeout', type=float, default=10.0)
    ap.add_argument('--user', action='store_true', help='stay in the everyday mode (prompt DPI>)')
    ap.add_argument('commands', nargs='+')
    a = ap.parse_args()
    run(a.port, a.commands, a.timeout, not a.user)
