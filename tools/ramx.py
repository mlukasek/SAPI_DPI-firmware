"""RAMX: thorough tests of the RAM of SAPI on the Z80 at full speed through the web API of the DPI-1 (2026-10-24,
tests/z80/ramx.asm, docs/mereni.md). The memory of SAPI is overwritten (CP/M too): reboot it afterwards.

    python tools/ramx.py [--host 192.168.1.173] [--rounds 1] [--quick]

For both halves (0000h-7FFFh with the program at 8000h, 8000h-F7FFh with the program at 0100h) and the register I
00h, 80h and C0h (the refresh into socket A, B, B): March C- on 4 backgrounds, the address pattern with 2 keys, LFSR
data with 2 seeds, walking bits, alternating b / /b with 2 bytes, hammer with 2 keys and test 7: random ALU code
over the whole half (every byte read as an opcode or an operand), run and compared with A and the carry computed
here (6 seeds, 200 runs each).
"""
import argparse
import json
import os
import random
import subprocess
import sys
import tempfile
import time
import urllib.request

PASMO = 'E:/SAPI_GIT/Tools/pasmo-0.5.3/pasmo.exe'
ASM = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tests', 'z80', 'ramx.asm')
HALVES = {'A': (0x0000, 0x7FFF, 0x8000), 'B': (0x8000, 0xF7FF, 0x0100)}
OFF = dict(test=2, ival=3, lo=4, hi=6, passes=8, seed=10, expv=12, rbc=14, rde=16, rhl=18, errs=20, first=22,
           bits=24, done=25, got=26, exp=27, pass_=28, log=30)


class Dpi:
    def __init__(self, host):
        self.b = 'http://' + host

    def _req(self, path, data=None, method='GET', timeout=60):
        r = urllib.request.Request(self.b + path, data=data, method=method, headers={'X-DPI': '1'})
        return urllib.request.urlopen(r, timeout=timeout).read()

    def cmd(self, c):
        return self._req('/api/v1/cmd?expert=1', c.encode(), 'POST').decode(errors='replace')

    def put(self, addr, data):
        return self._req('/api/v1/mem?addr=%04X' % addr, bytes(data), 'PUT', 120)

    def get(self, addr, n):
        return self._req('/api/v1/mem?addr=%04X&len=%d&format=bin' % (addr, n))


def assemble(base):
    with tempfile.TemporaryDirectory() as t:
        out = os.path.join(t, 'r.bin')
        subprocess.run([PASMO, '--equ', 'BASE=%d' % base, ASM, out], check=True, capture_output=True)
        return open(out, 'rb').read()


def w16(v):
    return [v & 0xFF, (v >> 8) & 0xFF]


# ---- test 7: random ALU code and what it leaves in A and the carry ----

def gen_code(rng, size, regs, hl_byte):
    """size bytes of random instructions ending with RET; returns (code, A, carry). Only operations that do not
    forget a difference in A (ADD, SUB, XOR, CP with another register or a constant, RLCA, RRCA, CPL, INC, DEC, CCF;
    not ADC, SBC, RLA, RRA: through the carry two different states can meet again): a byte read wrongly that changes
    A changes the final A for sure (a wrong operand of CP only the carry)."""
    b, c, d, e, h, l = regs
    rv = [b, c, d, e, h, l, hl_byte, None]          # the register operands 0..7 (7 = A)
    a, cy = 0, 0
    code = bytearray()
    one = [0x00, 0x07, 0x0F, 0x2F, 0x3F, 0x3C, 0x3D]
    groups = [0, 2, 5, 7]
    while len(code) < size - 1:
        left = size - 1 - len(code)
        k = rng.random()
        if k < 0.45 or left < 2:
            if rng.random() < 0.8:
                grp, r = rng.choice(groups), rng.randrange(7)
                op = 0x80 | (grp << 3) | r
                v = rv[r]
            else:
                op = rng.choice(one)
                grp = None
            code.append(op)
        else:
            grp = rng.choice(groups)
            op = 0xC6 | (grp << 3)
            v = rng.randrange(256)
            code += bytes([op, v])
        if grp is None:
            if op == 0x07:
                cy = a >> 7
                a = ((a << 1) | cy) & 0xFF
            elif op == 0x0F:
                cy = a & 1
                a = (a >> 1) | (cy << 7)
            elif op == 0x17:
                n = a >> 7
                a = ((a << 1) | cy) & 0xFF
                cy = n
            elif op == 0x1F:
                n = a & 1
                a = (a >> 1) | (cy << 7)
                cy = n
            elif op == 0x2F:
                a ^= 0xFF
            elif op == 0x3F:
                cy ^= 1
            elif op == 0x3C:
                a = (a + 1) & 0xFF
            elif op == 0x3D:
                a = (a - 1) & 0xFF
        elif grp in (0, 1):
            s = a + v + (cy if grp == 1 else 0)
            cy, a = int(s > 0xFF), s & 0xFF
        elif grp in (2, 3, 7):
            s = a - v - (cy if grp == 3 else 0)
            if grp == 7:
                cy = int(s < 0)
            else:
                cy, a = int(s < 0), s & 0xFF
        elif grp == 4:
            a, cy = a & v, 0
        elif grp == 5:
            a, cy = a ^ v, 0
        elif grp == 6:
            a, cy = a | v, 0
    code.append(0xC9)
    assert len(code) == size
    return bytes(code), a, cy


def run(dpi, prog, half, test, ival, passes, seed, regs=(0, 0, 0, 0), expv=0, timeout=300):
    lo, hi, base = HALVES[half]
    dpi.put(base, prog[base])
    blk = [test, ival] + w16(lo) + w16(hi) + w16(passes) + w16(seed) + w16(expv)
    for r in regs[:3]:
        blk += w16(r)
    blk += [0] * 44                                 # the results, the log, cnt, ssum
    dpi.put(base + 2, blk)
    out = dpi.cmd('bus go %04X' % base)
    t0 = time.time()
    while time.time() - t0 < timeout:
        time.sleep(1)
        b = dpi.get(base, 64)
        if b[OFF['done']] == 1:
            break
    else:
        return {'timeout': True, 'go': out.strip()[:80]}
    g = lambda k: b[OFF[k]] | (b[OFF[k] + 1] << 8)
    log = [(b[30 + 4 * i] | b[31 + 4 * i] << 8, b[32 + 4 * i], b[33 + 4 * i]) for i in range(min(8, g('errs')))]
    return {'errs': g('errs'), 'first': g('first'), 'bits': b[OFF['bits']], 'got': b[OFF['got']],
            'exp': b[OFF['exp']], 'log': log, 's': round(time.time() - t0)}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--host', default='192.168.1.173')
    ap.add_argument('--rounds', type=int, default=1)
    ap.add_argument('--quick', action='store_true', help='one I value, fewer variants (a try of the setup)')
    ap.add_argument('--json', default='')
    a = ap.parse_args()
    dpi = Dpi(a.host)
    prog = {0x8000: assemble(0x8000), 0x0100: assemble(0x0100)}
    results = []

    def note(r, half, ival, name):
        r.update(half=half, ival=ival, test=name)
        results.append(r)
        bad = r.get('timeout') or r.get('errs')
        print('%s %s I=%02X %-22s %s' % (time.strftime('%T'), half, ival, name,
                                         'TIMEOUT ' + r.get('go', '') if r.get('timeout') else
                                         ('%d errors, first %04X got %02X exp %02X bits %02X %s' % (
                                             r['errs'], r['first'], r['got'], r['exp'], r['bits'], r['log'])
                                          if bad else 'ok (%d s)' % r['s'])), flush=True)

    ivals = [0x00] if a.quick else [0x00, 0x80, 0xC0]
    for rnd in range(a.rounds):
        for half in ('A', 'B'):
            lo, hi, base = HALVES[half]
            for ival in ivals:
                for bg in ([0x00] if a.quick else [0x00, 0x55, 0x33, 0x0F]):
                    note(run(dpi, prog, half, 1, ival, 1, bg), half, ival, 'March C- %02X' % bg)
                for key in ([0x00] if a.quick else [0x00, 0x5A]):
                    note(run(dpi, prog, half, 2, ival, 1, key), half, ival, 'address pattern %02X' % key)
                for sd in ([0xACE1] if a.quick else [0xACE1, 0x1234]):
                    note(run(dpi, prog, half, 3, ival, 1, sd), half, ival, 'LFSR %04X' % sd)
                note(run(dpi, prog, half, 4, ival, 1, 0), half, ival, 'walking bits')
                for p in ([0x00] if a.quick else [0x00, 0x55]):
                    note(run(dpi, prog, half, 5, ival, 1, p), half, ival, 'alternating %02X' % p)
                for key in ([0x00] if a.quick else [0x00, 0xA5]):
                    note(run(dpi, prog, half, 6, ival, 1, key), half, ival, 'hammer %02X' % key)
                hl = base + 2                       # (HL) = the byte 'test' of the block = 7
                for sd in ([1] if a.quick else range(1 + 6 * rnd, 7 + 6 * rnd)):
                    rng = random.Random(sd * 1000 + ival + (0 if half == 'A' else 500))
                    bc, de = rng.randrange(65536), rng.randrange(65536)
                    regs = (bc >> 8, bc & 0xFF, de >> 8, de & 0xFF, hl >> 8, hl & 0xFF)
                    code, ea, ec = gen_code(rng, hi - lo + 1, regs, 7)
                    # the program halted last may have its stack in this half: the NMI of 'bus go' would push into
                    # the code; an empty run first puts the program (and its stack) into the other half
                    run(dpi, prog, half, 0, ival, 1, 0)
                    dpi.put(lo, code)
                    note(run(dpi, prog, half, 7, ival, 200, 0, (bc, de, hl), ea | (ec << 8)), half, ival,
                         'run code, seed %d' % sd)
    bad = [r for r in results if r.get('timeout') or r.get('errs')]
    print('done: %d tests, %d with errors' % (len(results), len(bad)))
    if a.json:
        json.dump(results, open(a.json, 'w'), indent=1)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
