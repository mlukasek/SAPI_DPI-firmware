"""Hardware test of a newly built DPI-1 / DPI-1S: every path of the card (buffers U1-U8, latch U9, OC gates U10,
the signals of the FRB), PASS/FAIL per check and a table by signal at the end. Over USB only (no Wi-Fi needed).
The procedure and what each check covers: SAPI_DPI-1 docs/oziveni.md.

    python tools/hwtest/board_test.py [--con COM25] [--line COM24] [--boot-key 3] [stage ...]

Stages (default all but the manual ones, in this order):
  desk    board check (pull resistors), VSYS, U6 drives PB; without SAPI also /RES = 0 (R7)
  idle    SAPI running: U6 (/RES, /HLDA, /AEN, ~BTN, CFG), latch U9, cycles of all kinds seen
  reset   /RTL (sapi reset) with COM24 open: /RES seen, CP/M boots with the console on the DSM-1V (DCD)
  hold    bus holdtest: /HOLD, /HLDA, /AEN
  master  bus master: 00h-FFh and back, walking address bits (aliases), OUT 63h (MAP of the RAM-1V)
  sniff   HWBUS.COM R, W, I under the trace of the sniffer: A0-A15 and D0-D7 in M1, MR, MW, IN, OUT; NMI
  data    HWBUS.COM D: OUT BFh 00h-FFh (bus log), IN of the 8255 latches (the DPI drives D0-D7, RDY)
  irq     INT0T.COM (IM 1, /INT0, /INTA) and IM2T.COM (the vector on D0-D7)
  win     WINT.COM: the memory window C000h (memory reads served by the DPI at full speed)
  disks   DIR of the emulated disks under CP/M (--drives, the author's BIOS: B C = IDE-1, D E = PMD32-SD)
  sd      sd stress 10 (with SAPI on, or on the desk), no new SD errors since the start of the test
  wifi    wifi scan (the antenna; no SSID needed)
  led     manual: LED D3 on and off (asks y/n)
  btn     manual: press BTN (SW2)
Before: SAPI on with CP/M at A> (or the ZRMD-1 boot menu, answered by --boot-key), the DPI console port free
(no Tera Term). The test resets SAPI (stage reset) and overwrites the TPA (CP/M programs not running).
Z80 programs from tests/z80 (built by pasmo when missing: E:/SAPI_GIT/Tools/pasmo-0.5.3/pasmo.exe).
"""
import argparse
import os
import re
import subprocess
import sys
import time

import serial

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.normpath(os.path.join(HERE, '..', '..'))
sys.path.insert(0, os.path.join(FW, 'tools'))
from sapimem import Usb                                     # noqa: E402

Z80 = os.path.join(FW, 'tests', 'z80')
PASMO = os.environ.get('PASMO', 'E:/SAPI_GIT/Tools/pasmo-0.5.3/pasmo.exe')
STAGES = ['desk', 'idle', 'reset', 'hold', 'master', 'sniff', 'data', 'irq', 'win', 'disks', 'sd', 'wifi']
MANUAL = ['led', 'btn']
NO_SAPI = ('desk', 'sd', 'wifi', 'btn')           # stages that run on the desk too (USB only)
WALK = [1 << k for k in range(8)] + [0xFF ^ (1 << k) for k in range(8)]     # data of blocks W, I

RES = []            # (name, ok, detail, nets)
NOTES = []


class Tee:
    def __init__(self, path):
        self.f = open(path, 'w', encoding='utf-8')

    def write(self, s):
        sys.__stdout__.write(s)
        self.f.write(s)

    def flush(self):
        sys.__stdout__.flush()
        self.f.flush()


def check(name, ok, detail='', nets=()):
    RES.append((name, bool(ok), str(detail), tuple(nets)))
    print('%-4s %-52s %s' % ('PASS' if ok else 'FAIL', name, str(detail)[:150]), flush=True)
    return ok


def note(text):
    NOTES.append(text)
    print('     ' + text, flush=True)


# ---- the CP/M console on the DSM-1V line A (USB COM port of the DPI)

class Line:
    def __init__(self, port):
        self.s = serial.Serial(port, 115200, timeout=0.02)
        self.s.dtr = True
        self.s.rts = True
        self.buf = b''

    def get(self, tmo):
        end = time.time() + tmo
        while time.time() < end:
            d = self.s.read(self.s.in_waiting or 1)
            if d:
                self.buf += d
                return d
        return b''

    def text(self):
        return self.buf.decode('latin-1').replace('\r', '')

    def clear(self):
        while self.get(0.2):
            pass
        self.buf = b''

    def expect(self, pattern, tmo):
        """Wait for a regex in what came since clear(); the match or None."""
        end = time.time() + tmo
        while True:
            m = re.search(pattern, self.text())
            if m or time.time() > end:
                return m
            self.get(0.2)

    def prompt(self, tmo):
        return self.expect(r'(?m)^[A-P]>\s*$', tmo)

    def typed(self, text):
        for ch in text.encode('latin-1'):
            self.s.write(bytes([ch]))
            time.sleep(0.01)


# ---- helpers

def z80(name):
    """The bytes of a test program (built by pasmo when the .com is missing)."""
    com = os.path.join(Z80, name + '.com')
    if not os.path.exists(com):
        subprocess.run([PASMO, os.path.join(Z80, name + '.asm'), com], check=True)
    return open(com, 'rb').read()


def num(pattern, text, default=None, base=10):
    m = re.search(pattern, text)
    return int(m.group(1), base) if m else default


def bits(mask, prefix):
    return ', '.join('%s%d' % (prefix, k) for k in range(16) if mask >> k & 1) or '-'


def u6(text):
    v = num(r'status U6 ([0-9A-F]{2})', text, None, 16)
    return v


def run_com(d, line, img, args='', wait_for=None, tmo=30):
    """Load a .COM over the bus master and start it as the CCP would (NMI); True when it started."""
    line.clear()
    d.write(0x100, img)
    out = d.cmd('bus run - %s' % args)
    if 'started by NMI' not in out:
        note('bus run: ' + ' '.join(out.split())[:120])
        return False
    if wait_for and not line.expect(wait_for, tmo):
        note('the program did not answer: ' + ' '.join(line.text().split())[-120:])
        return False
    return True


def boot(d, line, key):
    line.clear()
    d.cmd('sapi reset')
    menu = False
    end = time.time() + 30
    while time.time() < end:
        line.get(0.3)
        t = line.text()
        if not menu and 'Zadej 0-3' in t:               # the ZRMD-1 boot loader of the author
            menu = True
            time.sleep(0.3)
            line.typed(key)
        if re.search(r'(?m)^[A-P]>\s*$', t):
            return True, t
    line.typed('\r')
    return bool(line.prompt(5)), line.text()


# ---- the simulation of the HWBUS blocks: the bus cycles of one pass

def expect_pass(img, start):
    def m(a):
        return img[a - 0x100]
    pc, a, b, c, out = start, None, None, None, []
    while True:
        op = m(pc)
        if op == 0x3A:                                      # LD A,(nn)
            nn = m(pc + 1) | m(pc + 2) << 8
            out += [('M1', pc, op), ('MR', pc + 1, m(pc + 1)), ('MR', pc + 2, m(pc + 2)), ('MR', nn, None)]
            a, pc = None, pc + 3
        elif op == 0x3E:                                    # LD A,n
            out += [('M1', pc, op), ('MR', pc + 1, m(pc + 1))]
            a, pc = m(pc + 1), pc + 2
        elif op == 0x32:                                    # LD (nn),A
            nn = m(pc + 1) | m(pc + 2) << 8
            out += [('M1', pc, op), ('MR', pc + 1, m(pc + 1)), ('MR', pc + 2, m(pc + 2)), ('MW', nn, a)]
            pc += 3
        elif op == 0xDB:                                    # IN A,(n): A on A8-A15
            out += [('M1', pc, op), ('MR', pc + 1, m(pc + 1)), ('IN', a << 8 | m(pc + 1), None)]
            a, pc = None, pc + 2
        elif op == 0x01:                                    # LD BC,nn
            out += [('M1', pc, op), ('MR', pc + 1, m(pc + 1)), ('MR', pc + 2, m(pc + 2))]
            c, b, pc = m(pc + 1), m(pc + 2), pc + 3
        elif op == 0xED and m(pc + 1) == 0x79:              # OUT (C),A: B on A8-A15
            out += [('M1', pc, 0xED), ('M1', pc + 1, 0x79), ('OUT', b << 8 | c, a)]
            pc += 2
        elif op == 0x2B:                                    # DEC HL, LD A,H, OR L, JP NZ: the end of the pass
            out += [('M1', pc, 0x2B), ('M1', pc + 1, 0x7C), ('M1', pc + 2, 0xB5), ('M1', pc + 3, 0xC2),
                    ('MR', pc + 4, m(pc + 4)), ('MR', pc + 5, m(pc + 5))]
            return out
        else:
            raise ValueError('hwbus: opcode %02X at %04X not simulated' % (op, pc))


def parse_trace(text):
    cyc = []
    for l in text.splitlines():
        mm = re.match(r'\s*(-?\d+)\s+(M1|MR|MW|IN|OUT)\s+([0-9A-F]{4})\s+([0-9A-F]{2})', l)
        if mm and int(mm.group(1)) >= 0:
            cyc.append((mm.group(2), int(mm.group(3), 16), int(mm.group(4), 16)))
    return cyc


def same(e, g):
    return e[0] == g[0] and e[1] == g[1] and (e[2] is None or e[2] == g[2])


def judge(exp, runs):
    """Traces of one block (one pass expected): (ok, detail). The order does not count: every expected cycle (kind,
    address, data) must be in some trace exactly; a trace entry that is no expected cycle is told by its bits.
    2026-11-20 the trace of the firmware lost or held twice a few cycles at times: ~86 cycles missing in the middle of
    a pass, or the last ~6 again (the first of them with the data byte of an older cycle). Such entries are mixes of
    expected cycles, a bad signal is not: it makes the same bits wrong in every pass and the right cycle is missing."""
    seen, odd = set(), []
    for got in runs:
        for g in got:
            hits = [i for i, e in enumerate(exp) if same(e, g)]
            if hits:
                seen.update(hits)
            else:
                odd.append(g)
    datas = set(e[2] for e in exp if e[2] is not None)
    places = set((e[0], e[1]) for e in exp)
    mixes = [g for g in odd if (g[0], g[1]) in places and g[2] in datas]
    wrong = [g for g in odd if g not in mixes]
    missing = [i for i in range(len(exp)) if i not in seen]
    abad = dbad = 0
    told = []
    for i in missing:
        k, a, v = exp[i]
        near = [g for g in odd if g[0] == k and bin(g[1] ^ a).count('1') <= 2]
        g = min(near, key=lambda x: (bin(x[1] ^ a).count('1'), x[1] != a)) if near else None
        if g is None:
            told.append('%s %04X not seen' % (k, a))
            continue
        abad |= g[1] ^ a
        if v is not None and g[1] == a:
            dbad |= g[2] ^ v
        told.append('%s %04X %s seen as %04X %02X' % (k, a, '%02X' % v if v is not None else '--', g[1], g[2]))
    detail = '%d cycles, %d seen right in %d trace(s)' % (len(exp), len(exp) - len(missing), len(runs))
    if mixes:
        detail += ', %d mixed entries skipped (firmware)' % len(mixes)
    if wrong:
        detail += ', %d entries unlike any cycle: %s' % (len(wrong), ' '.join('%s %04X %02X' % g for g in wrong[:3]))
    if abad:
        detail += '; address bits wrong: %s' % bits(abad, 'A')
    if dbad:
        detail += '; data bits wrong: %s' % bits(dbad, 'D')
    if told:
        detail += '; ' + '; '.join(told[:2])
    return not missing and not wrong, detail


# ---- stages

def st_desk(d, line, a):
    out = d.cmd('dpi')
    check('board check (GP8-11, GP18-22 against the pulls)', 'board      check OK' in out and '400F00' in out,
          ' '.join(re.findall(r'board pins (\w+)', out)) or out[-80:], ('PB0-PB7', 'GP8-GP11, GP18-GP22'))
    v = re.search(r'VSYS ([0-9.]+) V', out)
    check('VSYS (ADC; USB or +5 V through D1)', v and 4.3 <= float(v.group(1)) <= 5.4, v.group(0) if v else out[-80:],
          ('VSYS',))
    print('     ' + ' '.join(re.findall(r'DPI-1 firmware v[\w.]+', out)[:1]))
    st = d.cmd('status')
    # 2026-11-20: the push-push slot of rev 1.2 ejects the card easily when the board goes into the rack; without the
    # card no DPI.INI, no DSM-1V, and ECMON waits on port 11h for ever (as SAPI without a DSM-1 card)
    sd_ok = re.search(r'SD card\s+OK', st)
    check('SD card mounted (DPI.INI, the emulated cards)', sd_ok,
          ' '.join(re.findall(r'SD card\s+(.*)', st))[:60] + ('' if sd_ok else ': push the card in, then dpi restart'),
          ('SD card',))
    out = d.cmd('bus pins')
    check('U6 drives PB (status register, ~OE_ST)', 'U6 drives PB: yes' in out,
          ' '.join(re.findall(r'U6 drives PB: .*', out)), ('U6', 'GP22 ~OE_ST'))
    if 'SAPI running: no' in out:
        m = re.search(r'charged to 00: ([0-9A-F]{2})', out)
        val = int(m.group(1), 16) if m else 0xFF
        check('without SAPI: /RES = 0 (R7 pull-down)', not val & 1, m.group(0) if m else out[-80:], ('/RES R7',))
        print('     U6 %02X without SAPI: ~BTN %d, CFG1 %d, CFG2 %d (CFG 0 = jumper JP1/JP2 on; DPI-1S has none: 1)' % (
            val, val >> 5 & 1, val >> 6 & 1, val >> 7 & 1))
        a.sapi = False


def st_idle(d, line, a):
    out = d.cmd('bus pins')
    s = u6(out)
    if s is None:
        return check('U6 in SAPI', False, out[-100:])
    check('U6: /RES = 1, /HLDA = 1, /AEN = 0 (SAPI runs)', s & 0x07 == 0x03, 'U6 %02X' % s, ('U6', '/RES', '/HLDA', '/AEN'))
    check('U6: ~BTN = 1 (not pressed)', s & 0x20, 'U6 %02X' % s, ('BTN SW2',))
    print('     U6 %02X: MAP1 %d MAP2 %d CFG1 %d CFG2 %d (CFG 0 = jumper on, DPI-1 JP1/JP2)' % (
        s, s >> 3 & 1, s >> 4 & 1, s >> 6 & 1, s >> 7 & 1))
    lat = num(r'latch U9 ([0-9A-F]{2})', out, 0xFF, 16)
    check('latch U9: MASTER, HOLD, RTL, INT0, INT1 = 0', lat & 0x1F == 0, 'U9 %02X' % lat, ('U9',))
    # what the Z80 does now (CP/M: the console loop IN, RLA, JP NC); 'bus cycles all' counts M1 wrong in such a
    # loop (2026-11-20: M1 220/s with IN 139 000/s), so the trace
    d.cmd('bus trace any 48 3')
    time.sleep(0.5)
    cyc = parse_trace(d.cmd('bus trace'))
    kinds = sorted(set(k for k, _, _ in cyc))
    check('sniffer: the Z80 now (bus trace any)', 'M1' in kinds and 'MR' in kinds, '%d cycles: %s; M1 at %s' % (
        len(cyc), ' '.join(kinds), ' '.join(sorted(set('%04X' % ad for k, ad, _ in cyc if k == 'M1')))[:60]),
        ('/M1', '/MR'))


def st_reset(d, line, a):
    out = d.cmd('bus cycles', 10)
    r0 = num(r'resets of SAPI seen \(/RES low\): (\d+)', out, 0)
    ok, t = boot(d, line, a.boot_key)
    out = d.cmd('bus cycles', 10)
    r1 = num(r'resets of SAPI seen \(/RES low\): (\d+)', out, 0)
    check('/RTL resets SAPI, /RES seen low (U9 RTL, U10, R6, U6)', r1 > r0, 'resets seen %d -> %d' % (r0, r1),
          ('/RTL', '/RES', 'U9 RTL', 'U10 /RTL'))
    check('CP/M boots, console on the DSM-1V (emulated I/O, DCD)', ok, ' '.join(t.split())[-110:],
          ('emulated I/O',))
    if not ok:
        note('no A> on %s: the ECMON menu after power-on? Press 3 on the SAPI keyboard and run again.' % a.line)
    a.cpm = ok


def st_hold(d, line, a):
    out = d.cmd('bus holdtest 20 200', 20)
    m = re.search(r'(\d+) of (\d+): /HLDA', out)
    check('/HOLD -> /HLDA, /AEN high (holdtest 20x)', m and m.group(1) == m.group(2), ' '.join(out.split())[:120],
          ('/HOLD', '/HLDA', '/AEN', 'U9 HOLD', 'U10 /HOLD'))


def st_master(d, line, a):
    pat = bytes(range(256)) + bytes(255 - i for i in range(256))
    d.write(0x3000, pat)
    back = d.dump(0x3000, len(pat))
    bad = 0
    for x, y in zip(pat, back):
        bad |= x ^ y
    check('bus master: 00h-FFh and FFh-00h at 3000h, read back', back == pat,
          'data bits wrong: %s' % bits(bad, 'D') if bad else '512 bytes', ('D0-D7 master', '/MW master', '/MR master',
                                                                         'U9 MASTER', 'U10 ~MASTER'))
    abad, detail = 0, []
    for base in (0x1555, 0x2AAA):
        addrs = [base] + [base ^ (1 << k) for k in range(16)]
        vals = [0x5A] + [0x10 + k for k in range(16)]
        for ad, v in zip(addrs, vals):
            d.write(ad, bytes([v]))
        for k, (ad, v) in enumerate(zip(addrs, vals)):
            got = d.dump(ad, 1)[0]
            if got != v:
                abad |= 1 << (k - 1) if k else 0
                detail.append('%04X: %02X wanted %02X' % (ad, got, v))
    check('bus master: walking address bits, no aliases (U7, U8)', not detail,
          ('suspect %s; ' % bits(abad, 'A') + '; '.join(detail[:3])) if detail else '2 x 17 addresses',
          ('A0-A7 master', 'A8-A15 master'))
    plain = d.cmd('bus peek C000 16')
    mapped = d.cmd('bus map 40 peek C000 16')
    p = re.findall(r'C000:((?: [0-9A-F]{2})+)', plain)
    q = re.findall(r'C000:((?: [0-9A-F]{2})+)', mapped)
    check('bus master OUT 63h: RAM-1V maps C000h away (/IOW)', p and q and p[0] != q[0],
          'C000h %s / mapped %s' % (p[0].strip()[:23] if p else '?', q[0].strip()[:23] if q else ' '.join(mapped.split())[:40]),
          ('/IOW master',))


def trace_block(d, line, img, mode, start):
    if not run_com(d, line, img, mode):
        return None
    d.cmd('bus trace %04X 256 10' % start)
    t, end = '', time.time() + 14
    while time.time() < end:
        time.sleep(0.5)
        t = d.cmd('bus trace')
        if 'armed' not in t:
            break
    if not line.expect(r'HWBUS: block done', 15) or not line.prompt(5):
        note('HWBUS %s did not end: %s' % (mode, ' '.join(line.text().split())[-80:]))
    return parse_trace(t)


def st_sniff(d, line, a):
    img = z80('hwbus')
    nmi_ok = True
    # triggers: the block I loses ~40-90 cycles in some traces (firmware), so its OUT half gets a trace of its own
    for mode, start, triggers, what, nets in (
            ('R', 0x200, [0x200], 'memory reads, walking A0-A15', ('A0-A7 sniff', 'A8-A15 sniff', 'D0-D7 sniff', '/M1',
                                                                 '/MR')),
            ('W', 0x280, [0x280], 'memory writes, walking A and D', ('A0-A7 sniff', 'A8-A15 sniff', 'D0-D7 sniff', '/MW')),
            ('I', 0x300, [0x300, 0x340], 'IN and OUT, walking A0-A15 and D', ('A0-A7 sniff', 'A8-A15 sniff',
                                                                             'D0-D7 sniff', '/IOR', '/IOW'))):
        exp = expect_pass(img, start)
        if mode == 'W':
            waddr = [0x2155] + [0x2155 ^ (1 << k) for k in range(16)]
            for ad in waddr:
                d.write(ad, b'\xE5')
        runs = []
        for trig in triggers * 3:           # again only when the traces were not right everywhere
            got = trace_block(d, line, img, mode, trig)
            if got is None:
                break
            runs.append(got)
            ok, detail = judge(exp, runs)
            if ok and len(runs) >= len(triggers):
                break
        if not runs:
            nmi_ok = False
            check('HWBUS %s: %s' % (mode, what), False, 'did not start', nets)
            continue
        check('sniffer HWBUS %s: %s' % (mode, what), ok, detail, nets)
        if mode == 'W':
            want = [0] + WALK
            back = [d.dump(ad, 1)[0] for ad in waddr]
            wrong = ['%04X=%02X' % (ad, g) for ad, g, w in zip(waddr, back, want) if g != w]
            check('Z80 writes of HWBUS W in RAM (bus master reads them)', not wrong,
                  '; '.join(wrong[:4]) or '17 bytes', ('A0-A7 master', 'A8-A15 master'))
    check('NMI starts the programs (U9 INT1, U10 /INT1)', nmi_ok, 'bus run - (3x)', ('/INT1', 'U9 INT1'))


def st_data(d, line, a):
    img = z80('hwbus')
    d.cmd('bus log port BF')
    if not run_com(d, line, img, 'D'):
        return check('HWBUS D', False, 'did not start')
    m = line.expect(r'HWBUS D: 8255 A differences ([0-9A-F]{4})h .*B differences ([0-9A-F]{4})h[^\n]*\n', 30)
    line.prompt(5)
    if not m:
        return check('HWBUS D: IN of the 8255 latches', False, ' '.join(line.text().split())[-100:])
    ea, eb = int(m.group(1), 16), int(m.group(2), 16)
    check('IN 8255 latches 2 x 4096: the DPI drives D0-D7, RDY', ea == 0 and eb == 0, m.group(0).strip()[9:],
          ('D0-D7 to Z80', 'RDY', 'U10 RDY', 'GP18 WAIT'))
    out = d.cmd('bus log')
    got = []
    for l in out.splitlines():
        mm = re.match(r'\s+[0-9A-F]{3}:((?: [0-9A-F]{2})+)\s+\|', l)
        if mm:
            got += [int(x, 16) for x in mm.group(1).split()]
    bad = 0
    for i, v in enumerate(got[:256]):
        bad |= i ^ v
    check('OUT BFh 00h-FFh: bus log of the DPI', got[:256] == list(range(256)),
          '%d bytes' % len(got) + ('; data bits wrong: %s' % bits(bad, 'D') if bad else ''), ('D0-D7 sniff', '/IOW'))


def st_irq(d, line, a):
    if run_com(d, line, z80('int0t'), '', r'waiting for /INT0', 10):
        out = d.cmd('bus int0 100', 30)
        m = line.expect(r'INT0T: interrupts ([0-9A-F]+)h', 30)
        line.prompt(5)
        seen = num(r'(\d+) of 100 interrupts answered', out, 0)
        z = int(m.group(1), 16) if m else -1
        # 'bus int0' (IM 1) lets /INT0 go only some us after /INTA (2026-11-20: from the flash, the latch through
        # PB): the short handler of INT0T (EI, RET) then takes some pulses twice; it ends after 100 or (the count
        # jumped over 100) after ~20 s
        check('/INT0 (IM 1): INT0T counts 100 interrupts, /INTA seen', z >= 100 and seen >= 50,
              'Z80 %d interrupts, /INTA after %d of 100 pulses%s' % (
                  z, seen, ' (pulses taken twice: firmware)' if seen < 100 or z > 100 else ''),
              ('/INT0', '/INTA', 'U9 INT0', 'U10 /INT0'))
    else:
        check('/INT0 (IM 1)', False, 'INT0T did not start')
    if run_com(d, line, z80('im2t'), '', r'waiting for /INT0', 10):
        out = d.cmd('bus int0 100 40', 30)
        m = line.expect(r'good interrupts ([0-9A-F]+)h, wrong vectors ([0-9A-F]+)h', 30)
        line.prompt(5)
        check('IM 2: the vector 40h on D0-D7 in /INTA', m and int(m.group(1), 16) == 100 and int(m.group(2), 16) == 0,
              m.group(0) if m else ' '.join(out.split())[:90], ('D0-D7 to Z80', '/INTA'))
    else:
        check('IM 2 vector', False, 'IM2T did not start')


def st_win(d, line, a):
    old = num(r'63h last written by the Z80: ([0-9A-F]{2})', d.cmd('bus win'), 0, 16)
    d.cmd('bus win on')
    d.cmd('bus win text C000 "DPI okno C000h OK$"')
    ok = run_com(d, line, z80('wint'), '%02X' % old)
    m = line.expect(r'differences ([0-9A-F]+)h', 30) if ok else None
    said = line.expect(r'C000h said: ([^\n]*)', 1)
    line.prompt(5)
    w = d.cmd('bus win')
    d.cmd('bus win off')
    check('memory window C000h: 16 KB read from the DPI, text', m and int(m.group(1), 16) == 0 and said and
          'okno C000h OK' in said.group(1), (m.group(0) if m else 'no result') + ' | ' +
          ' '.join(re.findall(r'switches.*', w))[:60], ('D0-D7 to Z80', 'A0-A7 sniff', 'A8-A15 sniff', 'MAP1 in'))


def st_disks(d, line, a):
    for drv in a.drives.split():
        line.clear()
        line.typed('DIR %s:\r' % drv)
        ok = line.prompt(40)
        t = ' '.join(line.text().split())
        files = t.count(' : ') + t.count(' | ') + 1 if ok else 0
        check('CP/M DIR %s: (emulated disk, the SD card through IN/OUT)' % drv,
              ok and not re.search(r'(?i)bdos err|r/w err|bad sector', t), (t[len('DIR %s:' % drv):][:90] if ok else 'no prompt: ' + t[-80:]),
              ('emulated I/O', 'SD card'))
        if not ok:
            break


def st_sd(d, line, a):
    out = d.cmd('sd stress 10', 60)
    m = re.search(r'stress done: .*?(\d+) wrong blocks, (\d+) failures.*SD errors (\d+)', out)
    check('SD card: stress 10 s%s' % (' with SAPI on' if a.sapi else ' (no SAPI)'), m and m.groups() == ('0', '0', '0'),
          m.group(0)[13:] if m else ' '.join(out.split())[-100:], ('SD card',))
    e1 = num(r'errors\s+(\d+)', d.cmd('sd'), 0)           # no 'errors' line: none
    check('SD card: no errors during the test', e1 == a.sd_errors0, 'errors %d -> %d' % (a.sd_errors0, e1), ('SD card',))


def st_wifi(d, line, a):
    out = d.cmd('wifi scan', 20)
    rssi = [int(x) for x in re.findall(r'RSSI\s+(-?\d+) dBm', out)]
    check('Wi-Fi scan (CYW43, antenna)', rssi, '%d answers, best %s dBm' % (len(rssi), max(rssi) if rssi else '-'),
          ('Wi-Fi',))


def ask(q):
    try:
        return input('     ? %s [y/n] ' % q).strip().lower().startswith(('y', 'a'))
    except EOFError:
        return False


def st_led(d, line, a):
    d.cmd('bus led on')
    on = ask('LED D3 lights?')
    d.cmd('bus led off')
    off = ask('LED D3 dark?')
    d.cmd('bus led auto')
    check('LED D3 from the latch U9 (LED)', on and off, 'on %s, off %s' % (on, off), ('U9 LED', 'LED D3'))


def st_btn(d, line, a):
    print('     press and hold BTN (SW2) within 20 s ...', flush=True)
    end, seen = time.time() + 20, None
    while time.time() < end:
        m = re.search(r'charged to 00: ([0-9A-F]{2})', d.cmd('bus pins'))
        if m and not int(m.group(1), 16) & 0x20:
            seen = m.group(0)
            break
        time.sleep(0.2)
    check('BTN (SW2) in U6 (~BTN = 0)', seen, seen or 'not seen', ('BTN SW2',))


NETS = [
    ('PB0-PB7', 'the inner bus GP0-GP7'), ('GP8-GP11, GP18-GP22', 'pull resistors (board check)'),
    ('U6', 'status register'), ('GP22 ~OE_ST', ''), ('/RES', 'U6 bit 0'), ('/RES R7', 'pull-down 10k (rev 1.2)'),
    ('/HLDA', 'U6 bit 1'), ('/AEN', 'U6 bit 2'), ('MAP1 in', 'U6 bit 3'), ('BTN SW2', 'U6 bit 5'),
    ('A0-A7 sniff', 'U1'), ('A8-A15 sniff', 'U2'), ('D0-D7 sniff', 'U3 bus -> Pico'), ('D0-D7 to Z80', 'U3 Pico -> bus'),
    ('/M1', 'U5'), ('/INTA', 'U5'), ('/MR', 'U4'), ('/MW', 'U4'), ('/IOR', 'U4'), ('/IOW', 'U4'),
    ('/MR master', 'U4 out'), ('/MW master', 'U4 out'), ('/IOW master', 'U4 out'), ('D0-D7 master', 'U3 both ways'),
    ('A0-A7 master', 'U7'), ('A8-A15 master', 'U8'), ('U9 MASTER', ''), ('U10 ~MASTER', ''),
    ('U9 HOLD', ''), ('U10 /HOLD', ''), ('/HOLD', 'FRB'), ('U9 RTL', ''), ('U10 /RTL', ''), ('/RTL', 'R6 330R'),
    ('U9 INT0', ''), ('U10 /INT0', ''), ('/INT0', 'FRB'), ('U9 INT1', ''), ('/INT1', 'NMI'),
    ('RDY', 'FRB'), ('U10 RDY', ''), ('GP18 WAIT', ''), ('emulated I/O', 'DSM-1V console'),
    ('SD card', 'GP26-GP28'), ('Wi-Fi', 'antenna'), ('VSYS', 'ADC'), ('U9 LED', ''), ('LED D3', ''),
]
NOT_AUTO = [
    'U11 MAP1/MAP2 outputs and U9 MAP1/MAP2: only with the RAM-1V card out and its emulation (docs/oziveni.md)',
    'U12 MCP100 (POR of U9): power SAPI on with USB connected, the start gate holds the Z80 and the card check runs',
    'D1 (+5 V -> VSYS) and the power from SAPI alone: USB unplugged, LED D3 blinks (led=status)',
    'RESET (SW1), BOOT (SW3), LED D4: on the desk',
    'CFG1/CFG2 (DPI-1 JP1/JP2): a jumper on gives 0 in U6 (stage idle prints them)',
]


def summary():
    print('\n===== summary')
    fails = [r for r in RES if not r[1]]
    print('%d checks, %d PASS, %d FAIL' % (len(RES), len(RES) - len(fails), len(fails)))
    for r in fails:
        print('  FAIL %s: %s' % (r[0], r[2][:150]))
    print('\nby signal:')
    for net, what in NETS:
        rs = [r for r in RES if net in r[3]]
        st = '-   ' if not rs else ('PASS' if all(r[1] for r in rs) else 'FAIL')
        print('  %-4s %-22s %-28s %d check(s)' % (st, net, what, len(rs)))
    print('\nnot tested by the script:')
    for t in NOT_AUTO:
        print('  - ' + t)
    for t in NOTES:
        print('  note: ' + t)
    return not fails


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--con', default='COM25', help='the DPI console (USB, first COM port)')
    ap.add_argument('--line', default='COM24', help='the DSM-1V line A (USB, second COM port)')
    ap.add_argument('--boot-key', default='3', help='the answer to the ZRMD-1 boot menu (Zadej 0-3)')
    ap.add_argument('--drives', default='B C D E', help='the CP/M drives of the emulated disks (stage disks)')
    ap.add_argument('--log', help='the log file (default board_test_<date>.log here)')
    ap.add_argument('stages', nargs='*', help=' '.join(STAGES + MANUAL))
    a = ap.parse_args()
    stages = a.stages or STAGES
    for s in stages:
        if s not in STAGES + MANUAL:
            sys.exit('unknown stage %s' % s)
    sys.stdout = Tee(a.log or 'board_test_%s.log' % time.strftime('%Y%m%d_%H%M'))
    print('DPI board test %s, stages: %s' % (time.strftime('%Y-%m-%d %H:%M'), ' '.join(stages)))
    d = Usb(a.con)
    line = Line(a.line)
    a.sapi, a.cpm = True, True
    a.sd_errors0 = num(r'errors\s+(\d+)', d.cmd('sd'), 0)
    st = d.cmd('status')
    if 'SAPI       running' not in st:
        a.sapi = False
    try:
        for s in stages:
            print('\n===== %s %s' % (s, time.strftime('%H:%M:%S')), flush=True)
            if s not in NO_SAPI and not a.sapi:
                note('%s skipped: SAPI not running' % s)
                continue
            if s in ('sniff', 'data', 'irq', 'win', 'disks') and not a.cpm:
                note('%s skipped: no CP/M on %s' % (s, a.line))
                continue
            globals()['st_' + s](d, line, a)
    finally:
        line.s.close()
    ok = summary()
    sys.exit(0 if ok else 1)


if __name__ == '__main__':
    main()
