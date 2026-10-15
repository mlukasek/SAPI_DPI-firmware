"""The real ZRD-1V RAM disk <-> PC over the DPI console (firmware: zrddump, zrdput; common/zrdhw.c).

    python tools/zrd.py dump OUT.bin|OUT.hex [--addr 0] [--len 400000] [--port COM14]
    python tools/zrd.py load IN.bin|IN.hex [--addr 0] [--port COM14]
    python tools/zrd.py hex IN.hex [--offset 0] [--port COM14]
    python tools/zrd.py compare A.bin B.bin [C.bin ...]

dump: reads the RAM disk through the Pico (bus master, the Z80 keeps running) as hex lines
      "<addr> <hex bytes> <sum mod 256>", checks every line and writes a binary file, or Intel HEX when the name
      ends with .hex (32-byte records, an extended linear address record 04 at every 64 KB, as the DPI writes it).
load: writes a binary file into the RAM disk from --addr (hex), 256 bytes per 'zrdput', each verified
      by the Pico; a failed piece is sent again. A .hex file goes as with 'hex' (--addr is its offset).
hex:  the same for an Intel HEX file (records 00, 01, 02, 04); addresses + --offset (hex).
Faster: 'zrdsave' / 'zrdload' in the DPI console with a file on the SD card, and the card to the PC as a USB disk
('sdcard pc'): 4 MB in 7 s (binary) or 12 s (HEX) instead of about 90 s here.
compare: byte differences between images, per 64 KB bank, and whether the CP/M system area
         (0000-7FFFh, 4 boot variants of 8 KB) and the directory (8000h-) match.
The console port must not be open in another program (Tera Term).
"""
import argparse
import sys
import time

import serial


CHUNK = 0x1000


def wait_quiet(s, quiet=0.3):
    """Read and drop everything until the console has been silent for 'quiet' seconds."""
    since = time.time()
    while time.time() - since < quiet:
        n = s.in_waiting                     # not s.read(4096): that blocks for the whole port timeout
        if n:
            s.read(n)
            since = time.time()
        else:
            time.sleep(0.01)


def dump_chunk(s, addr, length):
    """One 'zrddump' command; returns the bytes, or None after any error (lost characters, timeout)."""
    s.write(('zrddump %X %X\r' % (addr, length)).encode())
    data = bytearray(length)
    expected = addr
    while True:
        line = s.readline().decode(errors='replace').strip()
        if not line:
            return None                      # timeout
        if 'zrddump' in line:
            continue                         # echo of the command (maybe after the prompt "> ")
        if line == 'END':
            return bytes(data) if expected == addr + length else None
        parts = line.split()
        if len(parts) != 3 or parts[0] != '%06X' % expected:
            return None                      # a line was lost or damaged
        b = bytes.fromhex(parts[1]) if len(parts[1]) % 2 == 0 else b''
        if not b or sum(b) & 0xFF != int(parts[2], 16):
            return None
        data[expected - addr:expected - addr + len(b)] = b
        expected += len(b)


def dump(port, out, addr, length):
    """Whole range in 4 KB chunks; a chunk with any error is requested again."""
    data = bytearray()
    retries = 0
    t0 = time.time()
    with serial.Serial(port, 115200, timeout=2) as s:
        s.write(b'\r')
        wait_quiet(s)
        a = addr
        while a < addr + length:
            n = min(CHUNK, addr + length - a)
            for attempt in range(10):
                chunk = dump_chunk(s, a, n)
                if chunk is not None:
                    break
                retries += 1
                wait_quiet(s)
            else:
                raise SystemExit('chunk at %06X failed 10 times' % a)
            data += chunk
            a += n
            if (a - addr) % 0x40000 == 0:
                print('  %4d KB' % ((a - addr) // 1024), flush=True)
    if out.lower().endswith('.hex'):
        open(out, 'w', newline='').write(to_hex(addr, data))
    else:
        open(out, 'wb').write(data)
    dt = time.time() - t0
    print('%s: %d bytes in %.1f s (%.0f KB/s), %d chunk(s) repeated' % (out, length, dt, length / 1024 / dt, retries))


def to_hex(addr, data):
    """Intel HEX as the DPI writes it: 32-byte records, record 04 at every new 64 KB bank, CRLF, end record."""
    lines = []
    bank = -1
    for i in range(0, len(data), 32):
        a = addr + i
        chunk = data[i:i + 32]
        if a >> 16 != bank:
            bank = a >> 16
            rec = bytes([2, 0, 0, 4, bank >> 8, bank & 0xFF])
            lines.append(':%s%02X' % (rec.hex().upper(), -sum(rec) & 0xFF))
        rec = bytes([len(chunk), (a >> 8) & 0xFF, a & 0xFF, 0]) + chunk
        lines.append(':%s%02X' % (rec.hex().upper(), -sum(rec) & 0xFF))
    lines.append(':00000001FF')
    return '\r\n'.join(lines) + '\r\n'


def compare(files):
    imgs = [open(f, 'rb').read() for f in files]
    a = imgs[0]
    for f, b in zip(files[1:], imgs[1:]):
        n = min(len(a), len(b))
        diff = sum(1 for i in range(n) if a[i] != b[i])
        print('%s vs %s: %d of %d bytes differ' % (files[0], f, diff, n))
        sys_same = a[:0x8000] == b[:0x8000]
        dir_same = a[0x8000:0x8000 + 0x8000] == b[0x8000:0x8000 + 0x8000]
        print('  system area 0000-7FFF %s, directory 8000-FFFF %s'
              % ('same' if sys_same else 'DIFFERENT', 'same' if dir_same else 'DIFFERENT'))
        banks = []
        for k in range(0, n, 0x10000):
            d = sum(1 for i in range(k, min(k + 0x10000, n)) if a[i] != b[i])
            banks.append(d)
        print('  differing bytes per 64 KB bank:', ' '.join('%X:%d' % (i, d) for i, d in enumerate(banks) if d))


PIECE = 256


def put(s, addr, data):
    """One 'zrdput'; True if the Pico answered OK (it has written and verified the bytes)."""
    s.write(('zrdput %06X %s %02X\r' % (addr, data.hex().upper(), sum(data) & 0xFF)).encode())
    while True:
        line = s.readline().decode(errors='replace').strip()
        if not line:
            return False                     # timeout
        if line == 'OK %06X' % addr:
            return True
        if line.startswith('ERR'):
            print('  %06X: %s' % (addr, line))
            return False


def write_pieces(port, pieces):
    """pieces: list of (addr, bytes) with len <= 256 each, not crossing a 256-byte page."""
    total = sum(len(d) for _, d in pieces)
    done = retries = 0
    t0 = time.time()
    with serial.Serial(port, 115200, timeout=3) as s:
        s.write(b'\r')
        wait_quiet(s)
        s.write(b'echo off\r')               # half of the USB traffic, and no prompts in the answers
        wait_quiet(s)
        for addr, data in pieces:
            for attempt in range(10):
                if put(s, addr, data):
                    break
                retries += 1
                wait_quiet(s)
            else:
                raise SystemExit('piece at %06X failed 10 times' % addr)
            done += len(data)
            if done % 0x40000 < len(data):
                print('  %4d KB' % (done // 1024), flush=True)
        s.write(b'echo on\r')
    dt = time.time() - t0
    print('%d bytes written and verified in %.1f s (%.0f KB/s), %d piece(s) repeated'
          % (total, dt, total / 1024 / dt, retries))


def split_pages(addr, data):
    """Cut into pieces that do not cross a 256-byte page (the RAM disk counts inside a page only)."""
    out = []
    i = 0
    while i < len(data):
        n = min(PIECE - ((addr + i) & 0xFF), len(data) - i)
        out.append((addr + i, data[i:i + n]))
        i += n
    return out


def read_hex(path, offset):
    """Intel HEX -> list of (addr, bytes) runs; record types 00 data, 01 end, 02 segment, 04 linear address."""
    runs = []
    base = 0
    for n, line in enumerate(open(path), 1):
        line = line.strip()
        if not line:
            continue
        if not line.startswith(':'):
            raise SystemExit('%s:%d: not an Intel HEX line' % (path, n))
        rec = bytes.fromhex(line[1:])
        if sum(rec) & 0xFF:
            raise SystemExit('%s:%d: checksum error' % (path, n))
        length, a, typ, payload = rec[0], (rec[1] << 8) | rec[2], rec[3], rec[4:4 + rec[0]]
        if typ == 0:
            runs.append((base + a + offset, payload))
        elif typ == 1:
            break
        elif typ == 2:
            base = ((payload[0] << 8) | payload[1]) << 4
        elif typ == 4:
            base = ((payload[0] << 8) | payload[1]) << 16
    # merge neighbouring records into longer runs
    merged = []
    for a, d in sorted(runs):
        if merged and merged[-1][0] + len(merged[-1][1]) == a:
            merged[-1] = (merged[-1][0], merged[-1][1] + d)
        else:
            merged.append((a, bytes(d)))
    return merged


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest='cmd', required=True)
    d = sub.add_parser('dump')
    d.add_argument('out')
    d.add_argument('--addr', default='0')
    d.add_argument('--len', default='400000')
    d.add_argument('--port', default='COM14')
    lo = sub.add_parser('load')
    lo.add_argument('file')
    lo.add_argument('--addr', default='0')
    lo.add_argument('--port', default='COM14')
    hx = sub.add_parser('hex')
    hx.add_argument('file')
    hx.add_argument('--offset', default='0')
    hx.add_argument('--port', default='COM14')
    c = sub.add_parser('compare')
    c.add_argument('files', nargs='+')
    a = ap.parse_args()
    if a.cmd == 'dump':
        dump(a.port, a.out, int(a.addr, 16), int(a.len, 16))
    elif a.cmd == 'load' and a.file.lower().endswith('.hex'):
        pieces = []
        for start, data in read_hex(a.file, int(a.addr, 16)):
            pieces += split_pages(start, data)
        print('%s: %d bytes in %d piece(s)' % (a.file, sum(len(d) for _, d in pieces), len(pieces)))
        write_pieces(a.port, pieces)
    elif a.cmd == 'load':
        data = open(a.file, 'rb').read()
        start = int(a.addr, 16)
        if start + len(data) > 0x400000:
            raise SystemExit('does not fit into 4 MB')
        write_pieces(a.port, split_pages(start, data))
    elif a.cmd == 'hex':
        pieces = []
        for start, data in read_hex(a.file, int(a.offset, 16)):
            pieces += split_pages(start, data)
        print('%s: %d bytes in %d run(s)' % (a.file, sum(len(d) for _, d in pieces), len(pieces)))
        write_pieces(a.port, pieces)
    else:
        compare(a.files)
