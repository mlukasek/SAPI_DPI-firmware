"""ZRD-1V RAM disk <-> PC over the DPI console (step 10_zrd_read, command zrddump).

    python tools/zrd.py dump OUT.bin [--addr 0] [--len 400000] [--port COM14]
    python tools/zrd.py compare A.bin B.bin [C.bin ...]

dump: reads the RAM disk through the Pico (bus master, the Z80 keeps running) as hex lines
      "<addr> <hex bytes> <sum mod 256>", checks every line and writes a binary file.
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
        if s.read(4096):
            since = time.time()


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
    open(out, 'wb').write(data)
    dt = time.time() - t0
    print('%s: %d bytes in %.1f s (%.0f KB/s), %d chunk(s) repeated' % (out, length, dt, length / 1024 / dt, retries))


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


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest='cmd', required=True)
    d = sub.add_parser('dump')
    d.add_argument('out')
    d.add_argument('--addr', default='0')
    d.add_argument('--len', default='400000')
    d.add_argument('--port', default='COM14')
    c = sub.add_parser('compare')
    c.add_argument('files', nargs='+')
    a = ap.parse_args()
    if a.cmd == 'dump':
        dump(a.port, a.out, int(a.addr, 16), int(a.len, 16))
    else:
        compare(a.files)
