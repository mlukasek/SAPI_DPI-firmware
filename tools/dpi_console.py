"""Send commands to the DPI firmware console (USB CDC of the Pico) and print the answers.

    python tools/dpi_console.py [--port COM14] [--timeout 10] "pins" "porttest" ...

Each command is sent with CR, the answer is printed up to the next prompt '> ' (or until the timeout).
The port must not be open in another program (Tera Term).
"""
import argparse
import sys
import time

import serial


def run(port, commands, timeout):
    with serial.Serial(port, 115200, timeout=0.05) as s:
        time.sleep(0.3)
        s.reset_input_buffer()
        s.write(b'\r')                          # get a fresh prompt
        read_until_prompt(s, 2.0)
        for cmd in commands:
            s.write(cmd.encode() + b'\r')
            out = read_until_prompt(s, timeout)
            sys.stdout.write(out)
            sys.stdout.flush()


def read_until_prompt(s, timeout):
    buf = b''
    end = time.time() + timeout
    while time.time() < end:
        buf += s.read(4096)
        if buf.endswith(b'\n> ') or buf.endswith(b'\r\n> '):
            break
    return buf.decode(errors='replace').replace('\r\n', '\n')


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('--port', default='COM14')
    ap.add_argument('--timeout', type=float, default=10.0)
    ap.add_argument('commands', nargs='+')
    a = ap.parse_args()
    run(a.port, a.commands, a.timeout)
