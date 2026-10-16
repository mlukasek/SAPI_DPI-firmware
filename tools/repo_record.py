"""Reference records of the Repository API from the real DPI-1L for SAPIemu (docs/sapiemu_dpi_repo.md).

    python tools/repo_record.py [--port COM14] [--out docs/sapiemu_dpi_repo_raw.md] [--only A,B]

Drives the DPI console (`repo`, `rout`, `rin`) as a Z80 program would drive the ports and writes every command as
    command parameters -> status | output
Works in /EMUTEST and removes it at the end. Never reads data from /DPI/SECRET.INI (only the status of OPEN).
The parts B.3 and E.2 reset SAPI (rtl, BOOT): run it with SAPI in ECMON or CP/M, nothing else using the ports.
"""
import argparse
import re
import subprocess
import sys
import time

import serial

sys.path.insert(0, __file__.rsplit('\\', 1)[0].rsplit('/', 1)[0])
from dpi_console import read_until_prompt  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument('--port', default='COM14')
ap.add_argument('--out', default='docs/sapiemu_dpi_repo_raw.md')
ap.add_argument('--only', default='A,B,C,D,E,F')
a = ap.parse_args()
parts = set(a.only.split(','))

out = []
s = None


def con(c, timeout=20):
    s.write(c.encode() + b'\r')
    txt = read_until_prompt(s, timeout)
    return txt


def hexs(b):
    return ' '.join('%02X' % x for x in b)


def note(t=''):
    out.append(t)
    print(t, flush=True)


def fmt_par(params):
    p = []
    for x in params:
        if isinstance(x, str):
            p.append('"%s"' % x)
        elif isinstance(x, (bytes, bytearray, list)):
            p.append(hexs(x))
        else:
            p.append('%02X' % x)
    return ' '.join(p)


def repo(cmd, *params, name=''):
    """one command through `repo`: returns (status bytes, output bytes)"""
    args = []
    for x in params:
        if isinstance(x, str):
            args.append('"%s"' % x)
        elif isinstance(x, (bytes, bytearray, list)):
            args.append(' '.join('%02x' % v for v in x))
        else:
            args.append('%02x' % x)
    txt = con('repo %02x %s' % (cmd, ' '.join(args)), timeout=30)
    m = re.search(r'status ((?:[0-9A-F]{2} ){3}[0-9A-F]{2})', txt)
    st = bytes.fromhex(m.group(1).replace(' ', '')) if m else b''
    o = re.search(r'output (\d+):((?: [0-9A-F]{2})*)', txt)
    ob = bytes.fromhex(o.group(2).replace(' ', '')) if o else b''
    line = '%02X%s%s → %s' % (cmd, (' ' + name) if name else '', (' ' + fmt_par(params)) if params else '', hexs(st))
    if ob:
        line += ' | ' + hexs(ob)
        if any(32 <= c < 127 for c in ob) and len(ob) > 4:
            line += '   "%s"' % ''.join(chr(c) if 32 <= c < 127 else '.' for c in ob)
    note(line)
    return st, ob


def rout(port, v):
    con('rout %d %02x' % (port, v))


def rin(port, n):
    txt = con('rin %d %d' % (port, n))
    m = re.search(r'((?: [0-9A-F]{2})+)\s+\|', txt)
    return bytes.fromhex(m.group(1).replace(' ', '')) if m else b''


def status():
    rout(0, 0x03)
    return rin(0, 4)


def raw_cmd(cmd, label):
    """a command byte alone (parameters follow by raw writes)"""
    rout(0, cmd)
    st = status()
    note('%02X %s (rout 0) → %s' % (cmd, label, hexs(st)))
    return st


def raw_write(data, label='', each=True):
    for i, b in enumerate(data):
        rout(1, b)
        if each:
            note('  B1h ← %02X → %s' % (b, hexs(status())))
    if not each:
        note('  B1h ← %d bytes %s → %s' % (len(data), label, hexs(status())))


def raw_read(n, each=True):
    got = b''
    for i in range(n):
        v = rin(1, 1)
        got += v
        if each:
            note('  B1h → %s, then %s' % (hexs(v), hexs(status())))
    return got


def read_stream(label):
    """records streamed after READDIR, FILELIST, GETCONFIG: status before and after each record"""
    k = 0
    while True:
        st = status()
        if not (st[0] & 0x04) or st[2] == 0 or k > 40:
            note('  end of %s: status %s' % (label, hexs(st)))
            return
        rec = rin(1, st[2])
        txt = ''.join(chr(c) if 32 <= c < 127 else '.' for c in rec)
        note('  status %s | record %d B: %s   "%s"' % (hexs(st), len(rec), hexs(rec), txt))
        k += 1


def fw_commit():
    try:
        return subprocess.check_output(['git', 'log', '-1', '--format=%h %s'], text=True).strip()
    except Exception:
        return '?'


with serial.Serial(a.port, 115200, timeout=0.05) as s:
    time.sleep(0.3)
    s.reset_input_buffer()
    s.write(b'\r')
    read_until_prompt(s, 2.0)
    note('# Záznamy Repository API ze skutečné DPI-1L')
    note()
    note('Firmware: `%s`. Pořízeno %s, `tools/repo_record.py`.' % (fw_commit(), time.strftime('%Y-%m-%d %H:%M')))
    note('Formát: `příkaz parametry → stav | výstup`; parametry `"text"` jsou KOI-8čs2 + 00h.')
    note()
    note('```')
    repo(0x00, name='RESET')
    repo(0x60, 16, 10, 46, name='RTCSETD')          # 16. 10. 2026 (year - 1980)
    repo(0x61, 12, 0, 0, name='RTCSETT')
    repo(0x62, name='RTCGETD')
    repo(0x63, name='RTCGETT')
    note('```')

    if 'A' in parts:
        note('\n## A. Základ\n\n```')
        repo(0x00, name='RESET')
        repo(0x22, name='GETCWD')
        repo(0x20, name='GETFREE')
        repo(0x40, '/EMUTEST', name='MKDIR')
        repo(0x40, '/EMUTEST', name='MKDIR')
        repo(0x21, '/EMUTEST', name='CHDIR')
        repo(0x22, name='GETCWD')
        repo(0x21, 'NENI', name='CHDIR')
        repo(0x21, '..', name='CHDIR')
        repo(0x22, name='GETCWD')
        repo(0x21, '/EMUTEST/..', name='CHDIR')
        repo(0x22, name='GETCWD')
        repo(0x21, '/EMUTEST', name='CHDIR')
        note('```')

    if 'B' in parts:
        note('\n## B. Soubor a stránka 4 KB\n\n### B.1\n\n```')
        repo(0x21, '/EMUTEST', name='CHDIR')
        repo(0x50, 0x0A, 'A.TXT', name='OPEN')
        raw_write(b'HELLO\r\n')
        repo(0x55, name='TELL')
        repo(0x56, name='SIZE')
        repo(0x54, name='CLOSE')
        repo(0x30, 'A.TXT', name='STAT')
        repo(0x30, 'a.txt', name='STAT')
        repo(0x50, 0x01, 'A.TXT', name='OPEN')
        raw_read(9)
        for mode, n in ((0, 2), (1, 2), (2, 1), (3, 2)):
            repo(0x51, mode, n, 0, 0, 0, name='SEEK')
            repo(0x55, name='TELL')
        repo(0x51, 4, 1, 0, 0, 0, name='SEEK')
        repo(0x54, name='CLOSE')
        note('```\n\n### B.2\n\n```')
        repo(0x50, 0x0A, 'B.BIN', name='OPEN')
        data = bytes(i & 0xFF for i in range(5000))
        raw_write(data[:4094], 'i & FFh (0-4093)', each=False)
        raw_write(data[4094:4098])
        raw_write(data[4098:], 'i & FFh (4098-4999)', each=False)
        repo(0x56, name='SIZE')
        repo(0x55, name='TELL')
        repo(0x51, 1, 10, 0, 0, 0, name='SEEK')
        repo(0x55, name='TELL')
        got = raw_read(10)
        note('  read %s (expected %s)' % (hexs(got), hexs(data[-10:])))
        repo(0x52, name='TRUNC')
        repo(0x56, name='SIZE')
        repo(0x54, name='CLOSE')
        repo(0x30, 'B.BIN', name='STAT')
        note('```\n\n### B.3 zápis a /RES\n\n```')
        repo(0x50, 0x0A, 'C.BIN', name='OPEN')
        raw_write(bytes(range(100)), '00-63h', each=False)
        txt = con('rtl')
        note('rtl (reset SAPI): %s' % txt.strip().splitlines()[1:2])
        time.sleep(2)
        note('status after the reset: %s' % hexs(status()))
        repo(0x30, 'C.BIN', name='STAT')
        repo(0x56, name='SIZE')
        repo(0x54, name='CLOSE')
        repo(0x30, 'C.BIN', name='STAT')
        note('```\n\n### B.4 chyby\n\n```')
        repo(0x50, 0x01, 'A.TXT', name='OPEN')
        note('write to a file opened for reading:')
        raw_write(b'X')
        repo(0x54, name='CLOSE')
        note('read without an open file:')
        raw_read(1)
        repo(0x52, name='TRUNC')
        repo(0x53, name='SYNC')
        repo(0x54, name='CLOSE')
        repo(0x50, 0x04, 'A.TXT', name='OPEN')
        repo(0x50, 0x01, 'NENI.TXT', name='OPEN')
        note('```')

    if 'C' in parts:
        note('\n## C. Adresáře a jména\n\n### C.1 soubory\n\n```')
        repo(0x21, '/EMUTEST', name='CHDIR')
        for n in ('Dlouhé jméno souboru číslo 1234567.txt', 'žába.txt', 'žaba.txt', 'Ünïcødé.txt'):
            repo(0x50, 0x0A, n, name='OPEN')
            repo(0x54, name='CLOSE')
        repo(0x40, 'SUB', name='MKDIR')
        note('```\n\n### C.2 výpisy\n\n```')
        repo(0x41, '.', name='READDIR')
        read_stream('READDIR .')
        repo(0x42, '.', name='FILELIST')
        read_stream('FILELIST .')
        repo(0x42, '.', name='FILELIST')
        st = status()
        note('  status %s' % hexs(st))
        raw_read(1)
        repo(0x43, name='NEXT')
        read_stream('after NEXT')
        repo(0x00, name='RESET')
        repo(0x43, name='NEXT')
        repo(0x41, '/', name='READDIR')
        read_stream('READDIR /')
        note('```\n\n### C.3 hledání jmen\n\n```')
        repo(0x21, '/EMUTEST', name='CHDIR')
        repo(0x30, 'ZABA.TXT', name='STAT')
        repo(0x50, 0x01, 'ZABA.TXT', name='OPEN')
        repo(0x54, name='CLOSE')
        repo(0x30, 'Dlouhé jméno souboru číslo 12', name='STAT')
        repo(0x30, 'Dlouhé jméno souboru číslo 1234567.txt', name='STAT')
        repo(0x30, 'UNICODE.TXT', name='STAT')
        repo(0x30, 'Ünïcødé.txt', name='STAT')
        note('```\n\n### C.4 mazání, přejmenování, atributy\n\n```')
        repo(0x34, 'A.TXT', 'SUB/A2.TXT', name='RENAME')
        repo(0x34, 'B.BIN', 'C.BIN', name='RENAME')
        repo(0x34, 'NENI.TXT', 'X.TXT', name='RENAME')
        repo(0x31, 'SUB', name='UNLINK')
        repo(0x31, 'NENI.TXT', name='UNLINK')
        repo(0x40, 'SUB', name='MKDIR')
        repo(0x32, 0x01, 0x01, 'C.BIN', name='CHMOD')     # attribute, mask: read only
        repo(0x30, 'C.BIN', name='STAT')
        repo(0x32, 0x00, 0x01, 'C.BIN', name='CHMOD')
        repo(0x33, 0, 0, 0, 0, 0, 0, '2026-10-16 12:34:56', name='UTIME')
        repo(0x33, 1, 2, 3, 4, 5, 6, 'C.BIN', name='UTIME')
        repo(0x30, 'C.BIN', name='STAT')
        note('```')

    if 'D' in parts:
        note('\n## D. Složka /DPI a nastavení\n\n```')
        repo(0x41, '/DPI', name='READDIR')
        read_stream('READDIR /DPI')
        repo(0x30, '/DPI/SECRET.INI', name='STAT')
        repo(0x34, '/DPI', '/DPI2', name='RENAME')
        repo(0x31, '/DPI', name='UNLINK')
        repo(0x50, 0x01, '/DPI/SECRET.INI', name='OPEN')   # status only: never read the data
        repo(0x54, name='CLOSE')
        for sec in ('net', 'repo', 'neni'):
            repo(0x92, sec, name='GETCONFIG')
            read_stream('GETCONFIG ' + sec)
        repo(0x99, 'emutest', 'klic', 'hodnota', name='SETCONFIG')
        repo(0x92, 'emutest', name='GETCONFIG')
        read_stream('GETCONFIG emutest')
        repo(0x99, 'emutest', 'klic', '', name='SETCONFIG')
        repo(0x92, 'emutest', name='GETCONFIG')
        read_stream('GETCONFIG emutest')
        repo(0x99, 'emutest', 'kl=ic', 'x', name='SETCONFIG')
        note('```')

    if 'E' in parts:
        note('\n## E. RTC, BOOT, SDCARD\n\n```')
        repo(0x62, name='RTCGETD')
        repo(0x63, name='RTCGETT')
        repo(0x60, 31, 2, 46, name='RTCSETD')
        repo(0x61, 24, 0, 0, name='RTCSETT')
        repo(0x62, name='RTCGETD')
        repo(0x63, name='RTCGETT')
        repo(0xB0, 0xFF, name='SDCARD')
        repo(0x07, name='BOOT')
        time.sleep(1.5)
        note('status after BOOT: %s' % hexs(status()))
        note('```')

    if 'F' in parts:
        note('\n## F. TCP a DNS\n\n```')
        repo(0x00, name='RESET')
        repo(0x89, name='DNSRES')
        repo(0x88, 'example.com', name='DNSREQ')
        ip = None
        for _ in range(30):
            st, ob = repo(0x89, name='DNSRES')
            if ob and ob[0] != 1:
                ip = ob[1:5] if ob[0] == 2 else None
                break
            time.sleep(0.2)
        repo(0x88, 'neexistuje.invalid', name='DNSREQ')
        for _ in range(40):
            st, ob = repo(0x89, name='DNSRES')
            if ob and ob[0] != 1:
                break
            time.sleep(0.2)
        repo(0x80, name='TCPSTATUS')
        if ip:
            repo(0x81, list(ip), name='TCPIP')
            repo(0x82, 80, 0, name='TCPPORT')
            repo(0x80, name='TCPSTATUS')
            repo(0x83, name='TCPOPEN')
            for _ in range(30):
                st, ob = repo(0x80, name='TCPSTATUS')
                if ob and ob[1] != 1:
                    break
                time.sleep(0.2)
            req = b'GET / HTTP/1.0\r\nHost: example.com\r\n\r\n'
            n = len(req) | 0x8000
            repo(0x85, [n & 0xFF, n >> 8] + list(req), name='TCPSEND')
            time.sleep(1.0)
            repo(0x80, name='TCPSTATUS')
            repo(0x86, 32, 0, name='TCPRECV')
            for _ in range(40):
                st, ob = repo(0x86, 0x2C, 0x01, name='TCPRECV')        # max 300: at most 253 come
                if ob[:2] == b'\x00\x00':
                    st, ob = repo(0x80, name='TCPSTATUS')
                    if ob and ob[1] == 4:
                        break
                    time.sleep(0.3)
            repo(0x80, name='TCPSTATUS')
            repo(0x84, name='TCPCLOSE')
            repo(0x80, name='TCPSTATUS')
        repo(0x81, 127, 0, 0, 1, name='TCPIP')
        repo(0x82, 9, 0, name='TCPPORT')
        repo(0x83, name='TCPOPEN')
        for _ in range(60):
            st, ob = repo(0x80, name='TCPSTATUS')
            if ob and ob[1] != 1:
                break
            time.sleep(0.25)
        repo(0x84, name='TCPCLOSE')
        repo(0x85, [253, 0x80] + [0x41] * 253, name='TCPSEND')
        repo(0x86, 32, 0, name='TCPRECV')
        repo(0x85, [3, 0x80, 0x41, 0x42, 0x43], name='TCPSEND')
        if ip:
            repo(0x81, list(ip), name='TCPIP')
            repo(0x82, 80, 0, name='TCPPORT')
            repo(0x83, name='TCPOPEN')
            for _ in range(30):
                st, ob = repo(0x80, name='TCPSTATUS')
                if ob and ob[1] != 1:
                    break
                time.sleep(0.2)
            repo(0x00, name='RESET')
            repo(0x80, name='TCPSTATUS')
        note('```')

    if 'G' in parts:
        note('\n## G. Dodatek k B.2: čtení a zápis v jednom souboru (režim 0Bh)\n\n```')
        repo(0x40, '/EMUTEST', name='MKDIR')
        repo(0x21, '/EMUTEST', name='CHDIR')
        repo(0x50, 0x0B, 'D.BIN', name='OPEN')
        data = bytes(i & 0xFF for i in range(5000))
        raw_write(data[:4094], 'i & FFh (0-4093)', each=False)
        raw_write(data[4094:4098])
        raw_write(data[4098:], 'i & FFh (4098-4999)', each=False)
        repo(0x56, name='SIZE')
        repo(0x51, 1, 10, 0, 0, 0, name='SEEK')
        repo(0x55, name='TELL')
        got = raw_read(10)
        note('  read %s (expected %s)' % (hexs(got), hexs(data[-10:])))
        repo(0x51, 0, 0xFE, 0x0F, 0, 0, name='SEEK')        # 4094: across the page boundary
        got = raw_read(4)
        note('  read %s (expected %s)' % (hexs(got), hexs(data[4094:4098])))
        repo(0x51, 0, 0x88, 0x13, 0, 0, name='SEEK')        # 5000 = the end
        raw_read(1)
        repo(0x52, name='TRUNC')
        repo(0x56, name='SIZE')
        repo(0x54, name='CLOSE')
        repo(0x30, 'D.BIN', name='STAT')
        repo(0x31, 'D.BIN', name='UNLINK')
        repo(0x00, name='RESET')
        repo(0x31, '/EMUTEST', name='UNLINK')
        note('```')

    if parts == {'G'}:                          # the addendum alone: no clean-up of the main run
        open(a.out, 'w', encoding='utf-8', newline='\n').write('\n'.join(out) + '\n')
        print('written', a.out)
        raise SystemExit

    note('\n## Úklid\n\n```')
    repo(0x00, name='RESET')
    for p in ('/EMUTEST/SUB/A2.TXT', '/EMUTEST/SUB', '/EMUTEST/C.BIN', '/EMUTEST/B.BIN', '/EMUTEST/A.TXT',
              '/EMUTEST/Dlouhé jméno souboru číslo 1234567.txt', '/EMUTEST/žába.txt', '/EMUTEST/žaba.txt',
              '/EMUTEST/Ünïcødé.txt', '/EMUTEST'):
        repo(0x31, p, name='UNLINK')
    note('```')

open(a.out, 'w', encoding='utf-8', newline='\n').write('\n'.join(out) + '\n')
print('written', a.out)
