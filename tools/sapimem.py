"""The memory of SAPI from the PC through the DPI-1 (bus master; firmware: memput, memdump, bus load/go/run/say).

    python tools/sapimem.py load PROG.HEX [--go [ADDR]]          # Intel HEX: its addresses (start: record 03/05)
    python tools/sapimem.py load PROG.BIN --addr 8000 [--go]      # binary from --addr (.COM: from 0100)
    python tools/sapimem.py run PROG.COM [ARGS ...]                # CP/M: as if typed at A> (the CCP must wait)
    python tools/sapimem.py go 8000                                # start what is in the memory (NMI)
    python tools/sapimem.py dump OUT.BIN|OUT.HEX --addr 0 --len 10000
    python tools/sapimem.py say "Hotovo, můžeš"                   # a message bar on top of the AND-1V screen
    python tools/sapimem.py say                                    # the line under it back

On Windows also tools\\sapimem.cmd ... (the same with python in front).

The way to the DPI: the USB console (--port, default the environment variable DPI_PORT, else COM8), or Wi-Fi
(--web dpi1.local): the file goes onto the SD card as /DPI/LOAD/<name> and the DPI loads it from there; a web
password comes from the environment variable named by --password-env (DPI_PASSWORD), never the command line.

Over USB, 'load' writes 256 bytes per 'memput' (each read back by the DPI; a failed piece is sent again), then the
start ('go', 'run') is one command. Starting is by NMI (pulse on /INT1): 'go' jumps to the address with the stack
of the interrupted program and interrupts off; 'run' sets up the FCBs and the command tail as the CCP and ends by
the warm boot (docs/dpi1.md, step 5). The console port must not be open in another program (Tera Term).
"""
import argparse
import os
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

import serial

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from dpi_console import read_until_prompt, start          # noqa: E402

PIECE = 256


def read_hex(path):
    """Intel HEX -> (list of (addr, bytes) runs, start or None); records 00, 01, 03, 05; 02/04 must be 0."""
    runs, start_addr = [], None
    for n, line in enumerate(open(path), 1):
        line = line.strip()
        if not line:
            continue
        if not line.startswith(':'):
            sys.exit('%s:%d: not an Intel HEX line' % (path, n))
        rec = bytes.fromhex(line[1:])
        if sum(rec) & 0xFF or len(rec) != rec[0] + 5:
            sys.exit('%s:%d: checksum or length error' % (path, n))
        length, a, typ, payload = rec[0], (rec[1] << 8) | rec[2], rec[3], rec[4:4 + rec[0]]
        if typ == 0:
            runs.append((a, payload))
        elif typ == 1:
            break
        elif typ in (3, 5):
            start_addr = (payload[2] << 8) | payload[3]
        elif typ in (2, 4) and any(payload):
            sys.exit('%s:%d: an address over 64 KB' % (path, n))
    merged = []
    for a, d in sorted(runs):
        if merged and merged[-1][0] + len(merged[-1][1]) == a:
            merged[-1] = (merged[-1][0], merged[-1][1] + d)
        else:
            merged.append((a, bytes(d)))
    return merged, start_addr


def write_hex(path, addr, data):
    with open(path, 'w', newline='\r\n') as f:
        for i in range(0, len(data), 32):
            chunk = data[i:i + 32]
            a = addr + i
            rec = bytes([len(chunk), a >> 8, a & 0xFF, 0]) + chunk
            f.write(':%s%02X\n' % (rec.hex().upper(), -sum(rec) & 0xFF))
        f.write(':00000001FF\n')


class Usb:
    """The DPI console on USB."""

    def __init__(self, port):
        try:
            self.s = serial.Serial(port, 115200, timeout=0.05)
        except serial.SerialException as e:
            sys.exit('%s: %s (open in Tera Term? another port: --port or DPI_PORT)' % (port, e))
        time.sleep(0.3)
        start(self.s)

    def cmd(self, line, timeout=30):
        self.s.write(line.encode() + b'\r')
        out = read_until_prompt(self.s, timeout)
        lines = out.split('\n')
        return '\n'.join(lines[1:-1]).strip()             # without the echo and the prompt

    def put(self, addr, data):
        """One 'memput'; None = OK, else the error."""
        self.s.write(('memput %04X %s %02X\r' % (addr, data.hex().upper(), sum(data) & 0xFF)).encode())
        out = read_until_prompt(self.s, 5)
        if 'OK %04X' % addr in out:
            return None
        err = [x for x in out.split('\n') if x.startswith('ERR')]
        return err[0] if err else 'no answer'

    def write(self, addr, data):
        done = retries = 0
        while done < len(data):
            piece = data[done:done + PIECE]
            for _ in range(5):
                err = self.put(addr + done, piece)
                if not err:
                    break
                retries += 1
                if 'ROM' in err or 'SAPI' in err or 'HLDA' in err:
                    sys.exit('%04X: %s' % (addr + done, err))
            else:
                sys.exit('%04X: %s (5 times)' % (addr + done, err))
            done += len(piece)
        return retries

    def dump(self, addr, length):
        self.s.write(('memdump %X %X\r' % (addr, length)).encode())
        data, buf, end = bytearray(), b'', time.time() + 30 + length / 2000
        while time.time() < end:
            buf += self.s.read(4096)
            if b'END' in buf or b'ERROR' in buf:
                break
        for line in buf.decode(errors='replace').replace('\r', '').split('\n'):
            parts = line.split()
            if line.startswith('ERROR'):
                sys.exit(line)
            if len(parts) == 3 and len(parts[0]) == 4 and int(parts[0], 16) == addr + len(data):
                b = bytes.fromhex(parts[1])
                if sum(b) & 0xFF != int(parts[2], 16):
                    sys.exit('%s: checksum error' % parts[0])
                data += b
        if len(data) != length:
            sys.exit('only %d of %d bytes came' % (len(data), length))
        read_until_prompt(self.s, 2)
        return bytes(data)


class Web:
    """The DPI over Wi-Fi: commands through POST /api/v1/cmd, files through PUT /api/v1/file."""

    def __init__(self, host, password_env):
        self.host = host
        self.headers = {'X-DPI': '1'}
        if password_env and os.environ.get(password_env):
            self.headers['X-Password'] = os.environ[password_env]

    def request(self, method, path, data, timeout=60, may_fail=False):
        req = urllib.request.Request('http://%s%s' % (self.host, path), data=data, method=method,
                                     headers=self.headers)
        try:
            return urllib.request.urlopen(req, timeout=timeout).read().decode('utf-8', 'replace')
        except urllib.error.HTTPError as e:
            if may_fail:
                return None
            sys.exit('the DPI said %d: %s' % (e.code, e.read().decode(errors='replace').strip()))
        except urllib.error.URLError as e:
            sys.exit('%s: %s' % (self.host, e.reason))

    def cmd(self, line, timeout=60):
        return self.request('POST', '/api/v1/cmd?expert=1', line.encode(), timeout).strip()

    def upload(self, local, name):
        path = '/DPI/LOAD/' + name
        self.request('POST', '/api/v1/mkdir?path=/DPI/LOAD', b'', may_fail=True)     # there already: an error
        with open(local, 'rb') as f:
            data = f.read()
        # the timeout bounds the whole body (sendall): 120 s and 200 KB/s more, the web takes ~840 KB/s
        self.request('PUT', '/api/v1/file?path=%s&overwrite=1' % urllib.parse.quote(path), data,
                     timeout=120 + len(data) // (200 * 1024))
        return path


def connect(a):
    return Web(a.web, a.password_env) if a.web else Usb(a.port)


def failed(out):
    """True when the answer of the DPI is an error (bus load, go, run print a line starting with the result)."""
    ok = ('loaded', 'started', 'at 0100h')
    return not any(w in out for w in ok)


def load(d, a):
    """Into the memory; returns the start address."""
    ext = os.path.splitext(a.file)[1].upper()
    if isinstance(d, Web):
        path = d.upload(a.file, os.path.basename(a.file).upper())
        addr = a.addr or ('0100' if ext == '.COM' else None)
        if ext != '.HEX' and not addr:
            sys.exit('a binary file needs --addr')
        out = d.cmd('bus load %s %s' % (path, addr or ''))
        print(out)
        if failed(out):
            sys.exit(1)
        return int(out.split('start ')[1].rstrip(')'), 16)
    if ext == '.HEX':
        runs, start_addr = read_hex(a.file)
    else:
        addr = a.addr or ('0100' if ext == '.COM' else None)
        if not addr:
            sys.exit('a binary file needs --addr')
        runs, start_addr = [(int(addr, 16), open(a.file, 'rb').read())], None
    if not runs:
        sys.exit('no data in the file')
    t0 = time.time()
    total = retries = 0
    for addr, data in runs:
        if addr + len(data) > 0x10000:
            sys.exit('%04X + %d bytes: beyond FFFFh' % (addr, len(data)))
        retries += d.write(addr, data)
        total += len(data)
    lo = min(r[0] for r in runs)
    hi = max(r[0] + len(r[1]) for r in runs)
    print('%04X-%04X loaded, %d bytes in %.1f s%s' % (lo, hi - 1, total, time.time() - t0,
                                                     ', %d piece(s) again' % retries if retries else ''))
    return start_addr if start_addr is not None else lo


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--port', default=os.environ.get('DPI_PORT', 'COM8'), help='the DPI console (USB)')
    ap.add_argument('--web', metavar='HOST', help='over Wi-Fi instead, e.g. dpi1.local')
    ap.add_argument('--password-env', default='DPI_PASSWORD', help='environment variable with the web password')
    sub = ap.add_subparsers(dest='what', required=True)
    p = sub.add_parser('load', help='a .HEX, .COM or binary file into the memory of SAPI')
    p.add_argument('file')
    p.add_argument('--addr', help='hex; binary files (.COM: 0100)')
    p.add_argument('--go', nargs='?', const='start', metavar='ADDR', help='then start it (default: the start)')
    p = sub.add_parser('run', help='a CP/M program, as if typed at A> (the CCP must wait for a command)')
    p.add_argument('file')
    p.add_argument('args', nargs=argparse.REMAINDER)
    p = sub.add_parser('go', help='start at ADDR by NMI')
    p.add_argument('addr')
    p = sub.add_parser('dump', help='the memory into a file (.HEX or binary)')
    p.add_argument('out')
    p.add_argument('--addr', default='0')
    p.add_argument('--len', default='10000', help='hex')
    p = sub.add_parser('say', help='a message on top of the AND-1V screen; without text: the line back')
    p.add_argument('text', nargs='*')
    a = ap.parse_args()

    d = connect(a)
    if a.what == 'load':
        start_addr = load(d, a)
        if a.go:
            addr = start_addr if a.go == 'start' else int(a.go, 16)
            out = d.cmd('bus go %04X' % addr)
            print(out)
            if failed(out):
                sys.exit(1)
    elif a.what == 'run':
        if os.path.splitext(a.file)[1].upper() != '.COM':
            sys.exit('run takes a CP/M .COM file')
        if isinstance(d, Web):
            path = d.upload(a.file, os.path.basename(a.file).upper())
            out = d.cmd('bus run %s %s' % (path, ' '.join(a.args)))
        else:
            a.addr = '0100'
            load(d, a)
            out = d.cmd('bus run - %s' % ' '.join(a.args))
        print(out)
        if failed(out):
            sys.exit(1)
    elif a.what == 'go':
        out = d.cmd('bus go %s' % a.addr)
        print(out)
        if failed(out):
            sys.exit(1)
    elif a.what == 'dump':
        addr, length = int(a.addr, 16), int(a.len, 16)
        if isinstance(d, Web):
            sys.exit('dump: over USB only')
        data = d.dump(addr, length)
        if a.out.upper().endswith('.HEX'):
            write_hex(a.out, addr, data)
        else:
            open(a.out, 'wb').write(data)
        print('%04X-%04X -> %s' % (addr, addr + length - 1, a.out))
    elif a.what == 'say':
        text = ' '.join(a.text).replace('"', "'")   # in quotes: the console takes a bare '?' for help
        out = d.cmd('bus say "%s"' % text if text else 'bus say')
        if out:
            sys.exit(out)


if __name__ == '__main__':
    main()
