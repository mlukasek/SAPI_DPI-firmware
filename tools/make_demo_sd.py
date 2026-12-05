#!/usr/bin/env python3
"""The demo SD card of the DPI (DPI-1 and DPI-1L): sd/out/card/ and sd/out/DPI_SD_DEMO-<version>.zip.

    python tools/make_demo_sd.py [--check]

The text files are in sd/card/ (README.TXT, CTIMNE.TXT, DPI/DPI.INI = variant A); the variants in /DPI/VARIANTY are
DPI.INI with the changes in VARIANTS below. The binaries come from next to this repo: the media of SAPIemu (the same
sources and consents, ..\\SAPIemu\\docs\\vydani\\souhlasy.md; never Prince of Persia), the game list of SAPIemu
(tools/make_hry_disk.py) with BomberNet (..\\SAPI-BomberNet\\build, the network game over NET A0h, Martin 2026-10-28),
DPI.COM and HELLO.COM from cpm/. Made here:
  /RAMDISK/HRY.HEX   hry-a-dema.bin of SAPIemu (CP/M, the games, Bad Apple!!) with the system of _fixMFC (MFC8 needs
                     it), DPI.COM, HELLO.COM, CTIMNE.TXT, BOMBNET.COM
  /RAMDISK/CPM.HEX   CP/M of Martin 2019 (_fixMFC) with DPI.COM, HELLO.COM, CTIMNE.TXT
                     (Intel HEX as 'ramdisk save' writes it, docs/funkce/ramdisk_hex.md: with checksums, for
                     'ramdisk load' into the physical card or the emulated one, and for the tools of the real hardware)
  /PMD32/DEMO.2MB    an empty PMD32-SD 2 MB disk with DPI.COM, HELLO.COM, CTIMNE.TXT and the games and demos
  /HRY/*.COM         the programs as files (DPI GET, bus run)
  /IDE/SAPI_HDD.IMG  the disk of the IDE-1 (128 MB, 16 slots of 8 MB): B: with DPI.COM, HELLO.COM, CTIMNE.TXT and
                     the games, demos and programs (Martin 2026-12-05), C: and the rest empty; without it the DPI
                     would make an empty one at its first start
  /ROM/*.BIN         the monitors the variants need (PicoROM, EPROM 2716, EEPROM 28C64 of the JPR-1V), from
                     SAPIemu roms/ (ROMS below)
CTIMNE.TXT goes without the Czech accents (the BIOS sends the console to the DSM with 7 bits, so KOI-8 letters
lose theirs; ECMON writes so too), the other texts in UTF-8; all with CR LF. --check only reports
the sources. The zip must not hold SECRET.INI, logs or personal backups (checked at the end).
"""
import os
import re
import shutil
import sys
import unicodedata
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
UP = os.path.dirname(ROOT)
EMU = os.path.join(UP, 'SAPIemu')
MEDIA = os.path.join(EMU, 'media')
SD = os.path.join(ROOT, 'sd')
OUT = os.path.join(SD, 'out')
CARD = os.path.join(OUT, 'card')

sys.path.insert(0, os.path.join(EMU, 'tools'))
import cpmdisk  # noqa: E402  (RAM disk ZRD-1V / ZRMD-1, 4 MB)
import make_hry_disk  # noqa: E402  (FILES: the games and demos of the RAM disk, load())


ZRMD = os.path.join(MEDIA, 'zrmd-1')
PMD = os.path.join(MEDIA, 'pmd32sd')
CPM_COMS = [('DPI.COM', os.path.join(ROOT, 'cpm', 'dpi.com')), ('HELLO.COM', os.path.join(ROOT, 'cpm', 'hello.com'))]

# New since the card of 0.5.3 (Martin 2026-12-05): on D:, B:, in /HRY and in HRY.HEX like the games
NEW_PROGS = [('SAPITERM.COM', os.path.join(UP, 'SAPI-Term', 'build', 'sapiterm.com')),         # BBS over the DPI
             ('WCLOCK.COM', os.path.join(UP, 'SAPI-WorldClock', 'build', 'wclock.com')),       # world clock, CGA-1V
             ('JETPAC.COM', os.path.join(UP, 'SAPI-JetPac', 'build', 'JETPAC.COM')),           # the port, CGA-1V
             ('RAMTEST.COM', os.path.join(ROOT, 'tests', 'z80', 'RAMTEST.COM')),               # memory test, no DPI
             ('ZRDBENCH.COM', os.path.join(ROOT, 'tests', 'z80', 'zrdbench.com'))]             # RAM disk speed

# /PMD32: the PMD32-SD disks of SAPIemu as they are, and the 8" disks of the RPD-1 under names with .8SD
RPD = {'CPM22P_48A_Perina.img': 'PERINA48.8SD', 'CPM22P_62A_Perina.img': 'PERINA62A.8SD',
       'CPM22P_62Z_Perina.img': 'PERINA62.8SD', 'ELIS_61K.img': 'ELIS61K.8SD', 'CPM48K_IMA_003.img': 'IMA48_3.8SD',
       'CPM48K_IMA_004.img': 'IMA48_4.8SD', 'CPM64K_IMA_01.img': 'IMA64_1.8SD', 'CPM64K_IMA_02.img': 'IMA64_2.8SD',
       'CPM64K_IMA_03.img': 'IMA64_3.8SD', 'MIKOS_D_V5.0_system.img': 'MIKOSD5.8SD'}

# /ROM: name on the card -> SAPIemu roms/ (README.TXT says which variant needs which)
ROMS = {'ECMON_DPP.BIN': 'jpr-1zi/JPR-1ZI_ECMON_2k_Martin.bin', 'ECMON_IDE.BIN': 'jpr-1zi/JPR-1ZI_ECMON_2k_IDE-1_Martin.bin',
        'JPR1V_EE.BIN': 'jpr-1v/JPR-1V_28C64_MikroBIOS_ECMON.bin', 'MOR62Z.BIN': 'jpr-1z/MOR62Z.bin',
        'MOR62ZF.BIN': 'jpr-1z/MOR62ZF.bin', 'ELIS701.BIN': 'jpr-1z/ELIS_V7.01.bin',
        'JB_RPD.BIN': 'jpr-1zi/JPR-1ZI_MON271111_JB_RPD.bin', 'JB_FDC.BIN': 'jpr-1zi/JPR-1ZI_MON130711_JB_FDC.bin',
        'JB_MFC.BIN': 'jpr-1zi/JPR-1ZI_MON281211_JB_MFC.bin'}

# /DPI/VARIANTY: (file, first comment line, [(section, key, value)]); value None = the key goes away
VARIANTS = [
    ('B_RAMDISK_EMUL.INI', 'variant B: the RAM disk is emulated (/RAMDISK/RD.BIN, created empty; then in the console '
     '"ramdisk load /RAMDISK/HRY.HEX" and a reset of SAPI), take the physical ZRD-1V/ZRMD-1 out of the rack',
     [('card.zrd', 'enable', '1'), ('card.rtc', 'enable', '1'),
      ('bench', 'ports', 'JPR-1V:00-02')]),
    ('C_ECMON_IDE.INI', 'variant C: ECMON for the IDE-1 (/ROM/ECMON_IDE.BIN; PMD32-SD on 5Ch), the DPP-1 off',
     [('card.dpp', 'enable', '0'), ('card.ide', 'pmd', '1')]),
    ('D_DISKETY.INI', 'variant D: 8" floppies, RPD-1 (ECMON choice 1: B:, C:); on the DPI-1 MFC-1A too (choice 2, '
     'needs the system of _fixMFC on A:, /RAMDISK/CPM.HEX or HRY.HEX)',
     [('card.rpd', 'enable', '1'), ('card.mfc', 'type', 'MFC-1A'), ('card.mfc', 'folder', '/FDC'),
      ('card.mfc', 'drive_a', 'CPM48AF.IMG'), ('card.mfc', 'wp_a', '1'), ('card.mfc', 'drive_b', 'PRAZDNA8.IMG'),
      ('card.mfc', 'enable', '1')]),
    ('E_ZPS4_PERINA.INI', 'variant E: ZPS-4 of R. Perina from the RPD-1 with an RMD-1 (the monitor /ROM/MOR62Z.BIN in '
     'PicoROM or an EPROM 2716; python tools/rom.py perina-rpd)',
     [('card.rpd', 'drive_a', 'PERINA62.8SD'), ('card.rpd', 'wp_a', '0'), ('card.rpd', 'drive_b', None),
      ('card.rpd', 'wp_b', None), ('card.rpd', 'enable', '1'),
      ('card.rmd', 'size', '256'), ('card.rmd', 'image', '/RMD/RMDZPS.BIN'), ('card.rmd', 'enable', '1')]),
    ('F_RAM1V_DPI1.INI', 'variant F, the DPI-1 only: the DPI emulates the RAM-1V too, take the card RAM-1V out',
     [('card.ram1v', 'enable', '1'), ('bench', 'write', None)]),
]
NOT_ON_CARD = re.compile(r'(?i)(secret\.ini|log\.txt|log\.old|sdwear|warm\.bin|dpi\.bak|pop|prince|martin_se|'
                         r'rano\d|noc\d)')


def ascii_cs(text):
    """Czech text without the accents (č -> c), for CP/M: TYPE on the AND-1V and on the DSM alike."""
    out = ''.join(c for c in unicodedata.normalize('NFKD', text) if not unicodedata.combining(c))
    bad = sorted(set(c for c in out if ord(c) > 127))
    if bad:
        raise SystemExit('CTIMNE.TXT: %r is not ASCII' % bad)
    return out.encode('ascii')


def crlf(text):
    return text.replace('\r\n', '\n').replace('\n', '\r\n')


def cpm_text(data):
    """A text file for CP/M: ^Z at the end, whole records of 128 B."""
    data += b'\x1a'
    return data + b'\x1a' * (-len(data) % 128)


# ---- PMD32-SD 2 MB disk: SPT 64 (128 B), BSH 4 (2 KB blocks), EXM 0, DSM 1019, DRM 255, AL0 F0h, OFF 0
# (SAPIemu docs/desky/PMD32-SD.md); 16-bit block numbers, 8 per entry = 16 KB = one extent
P_BLOCK, P_DSM, P_DRM, P_DIRB = 2048, 1019, 255, 4


def pmd_used(img):
    used = set(range(P_DIRB))
    for i in range(P_DRM + 1):
        e = img[32 * i:32 * i + 32]
        if e[0] <= 15:
            used.update(b for b in (e[16 + 2 * k] | e[17 + 2 * k] << 8 for k in range(8)) if b)
    return used


def pmd_add(img, data, cpmname):
    name, _, ext = cpmname.upper().partition('.')
    fcb = name.ljust(8)[:8].encode() + ext.ljust(3)[:3].encode()
    used = pmd_used(img)
    free = [b for b in range(P_DIRB, P_DSM + 1) if b not in used]
    data = data + b'\x1a' * (-len(data) % 128)
    nb = (len(data) + P_BLOCK - 1) // P_BLOCK
    if nb > len(free):
        raise SystemExit('DEMO.2MB: %s does not fit' % cpmname)
    blocks = free[:nb]
    for k, b in enumerate(blocks):
        chunk = data[k * P_BLOCK:(k + 1) * P_BLOCK]
        img[b * P_BLOCK:b * P_BLOCK + len(chunk)] = chunk
    slots = [i for i in range(P_DRM + 1) if img[32 * i] == 0xE5]
    records = len(data) // 128
    for x in range(0, max(nb, 1), 8):
        if not slots:
            raise SystemExit('DEMO.2MB: the directory is full')
        i = slots.pop(0)
        rc = min(records - (x // 8) * 128, 128)
        e = bytearray(32)
        e[1:12] = fcb
        e[12] = x // 8
        e[15] = rc
        for k, b in enumerate(blocks[x:x + 8]):
            e[16 + 2 * k], e[17 + 2 * k] = b & 0xFF, b >> 8
        img[32 * i:32 * i + 32] = e


# ---- the IDE disk (SAPIemu docs/desky/IDE-1.md, BIOS B3112HD): a raw image of 16 slots of 8 MB, B: slot 0, C: slot 1;
# DPB SPT 128, BSH 6 (8 KB blocks), EXM 3, DSM 1023, DRM 767, AL0 E0h (3 blocks of directory), OFF 0. 16-bit block
# numbers, 8 per entry = 64 KB = 4 logical extents. The DPI makes a new one the same way (common/ide_disk.c).
I_SLOT, I_BLOCK, I_DSM, I_DRM, I_DIRB = 8 << 20, 8192, 1023, 767, 3


def ide_add(img, base, data, cpmname):
    name, _, ext = cpmname.upper().partition('.')
    fcb = name.ljust(8)[:8].encode() + ext.ljust(3)[:3].encode()
    used = set(range(I_DIRB))
    for i in range(I_DRM + 1):
        e = img[base + 32 * i:base + 32 * i + 32]
        if e[0] <= 15:
            used.update(b for b in (e[16 + 2 * k] | e[17 + 2 * k] << 8 for k in range(8)) if b)
    free = [b for b in range(I_DIRB, I_DSM + 1) if b not in used]
    data = data + b'\x1a' * (-len(data) % 128)
    nb = (len(data) + I_BLOCK - 1) // I_BLOCK
    if nb > len(free):
        raise SystemExit('IDE B:: %s does not fit' % cpmname)
    blocks = free[:nb]
    for k, b in enumerate(blocks):
        chunk = data[k * I_BLOCK:(k + 1) * I_BLOCK]
        img[base + b * I_BLOCK:base + b * I_BLOCK + len(chunk)] = chunk
    slots = [i for i in range(I_DRM + 1) if img[base + 32 * i] == 0xE5]
    records = len(data) // 128
    for j in range(max(1, (nb + 7) // 8)):
        if not slots:
            raise SystemExit('IDE B:: the directory is full')
        i = slots.pop(0)
        recs = min(512, records - j * 512)          # records in this entry (64 KB)
        used_ext = max(1, (recs + 127) // 128)
        ex = 4 * j + used_ext - 1
        e = bytearray(32)
        e[1:12] = fcb
        e[12] = ex & 0x1F
        e[14] = ex >> 5
        e[15] = recs - (used_ext - 1) * 128
        for k, b in enumerate(blocks[j * 8:(j + 1) * 8]):
            e[16 + 2 * k], e[17 + 2 * k] = b & 0xFF, b >> 8
        img[base + 32 * i:base + 32 * i + 32] = e


def ide_image(files):
    img = bytearray(16 * I_SLOT)
    for slot in range(16):                          # every directory empty, as the DPI makes a new image
        img[slot * I_SLOT:slot * I_SLOT + (I_DRM + 1) * 32] = b'\xe5' * ((I_DRM + 1) * 32)
    for n, d in files:
        ide_add(img, 0, d, n)
    return img


def ide_free_kb(img):
    used = set(range(I_DIRB))
    for i in range(I_DRM + 1):
        e = img[32 * i:32 * i + 32]
        if e[0] <= 15:
            used.update(b for b in (e[16 + 2 * k] | e[17 + 2 * k] << 8 for k in range(8)) if b)
    return (I_DSM + 1 - len(used)) * I_BLOCK // 1024


def ini_variant(base, title, changes):
    lines = base.split('\n')
    lines.insert(0, '; ' + title)
    for sec, key, value in changes:
        start = next((i for i, l in enumerate(lines) if l.startswith('[%s]' % sec)), None)
        if start is None:
            while lines and not lines[-1].strip():
                lines.pop()
            lines += ['', '[%s]' % sec, '']
            start = len(lines) - 2
        end = next((i for i in range(start + 1, len(lines)) if lines[i].startswith('[')), len(lines))
        while end > start + 1 and not lines[end - 1].strip():
            end -= 1
        at = next((i for i in range(start + 1, end) if lines[i].split('=')[0].strip() == key), None)
        if value is None:
            if at is not None:
                del lines[at]
        elif at is None:
            lines.insert(end, '%s=%s' % (key, value))
        else:
            m = re.match(r'([^=]*=)([^;]*?)(\s*;.*)?$', lines[at])
            comment = m.group(3) or ''
            new = '%s=%s' % (key, value)
            lines[at] = (new.ljust(len(m.group(1)) + len(m.group(2))) + comment) if comment else new
    return '\n'.join(lines).rstrip('\n') + '\n'


def intel_hex(img):
    """The RAM disk as Intel HEX like 'ramdisk save' (common/rdhex.c): 32 B a line, 04 every 64 KB, CR LF."""
    out = []
    for a in range(0, len(img), 32):
        if a % 0x10000 == 0:
            r = bytes([2, 0, 0, 4, a >> 24 & 0xFF, a >> 16 & 0xFF])
            out.append(':%s%02X' % (r.hex().upper(), -sum(r) & 0xFF))
        r = bytes([32, a >> 8 & 0xFF, a & 0xFF, 0]) + img[a:a + 32]
        out.append(':%s%02X' % (r.hex().upper(), -sum(r) & 0xFF))
    out.append(':00000001FF')
    return ('\r\n'.join(out) + '\r\n').encode('ascii')


def put(rel, data):
    p = os.path.join(CARD, rel.replace('/', os.sep))
    os.makedirs(os.path.dirname(p), exist_ok=True)
    open(p, 'wb').write(data)


def copy(rel, src):
    p = os.path.join(CARD, rel.replace('/', os.sep))
    os.makedirs(os.path.dirname(p), exist_ok=True)
    shutil.copyfile(src, p)


def version():
    for line in open(os.path.join(ROOT, 'firmware', 'CMakeLists.txt')):
        m = re.match(r'set\(DPI_VERSION (\S+)\)', line)
        if m:
            return m.group(1)
    return 'x'


def main():
    sources = [src for _, src in CPM_COMS] + [src for _, src, _ in make_hry_disk.FILES] + [make_hry_disk.BOMBERNET]
    sources += [src for _, src in NEW_PROGS]
    sources += [os.path.join(ZRMD, n) for n in ('hry-a-dema.bin', 'SAPI_CPM_Martin_2019-10-07_fixMFC.bin')]
    sources += [os.path.join(MEDIA, 'rpd-1', n) for n in RPD]
    sources += [os.path.join(EMU, 'roms', p) for p in ROMS.values()]
    missing = [s for s in sources if not os.path.exists(s)]
    for s in missing:
        print('MISSING', s)
    if missing:
        raise SystemExit('%d sources missing' % len(missing))
    if '--check' in sys.argv:
        print('all %d sources there' % len(sources))
        return
    if os.path.exists(OUT):
        shutil.rmtree(OUT)

    readme = open(os.path.join(SD, 'card', 'README.TXT'), encoding='utf-8').read()
    put('README.TXT', crlf(readme).encode('utf-8'))
    ctimne = cpm_text(ascii_cs(crlf(open(os.path.join(SD, 'card', 'CTIMNE.TXT'), encoding='utf-8').read())))
    put('CTIMNE.TXT', ctimne)
    ini = open(os.path.join(SD, 'card', 'DPI', 'DPI.INI'), encoding='utf-8').read().replace('\r\n', '\n')
    put('DPI/DPI.INI', crlf(ini).encode('utf-8'))
    # an example SECRET.INI (Martin 2026-12-05: easier to edit than to find out its form): dummy network and password
    secret = open(os.path.join(SD, 'card', 'DPI', 'SECRET.INI'), encoding='utf-8').read().replace('\r\n', '\n')
    if 'ssid=MojeSit' not in secret or 'password="MojeHeslo"' not in secret:
        raise SystemExit('sd/card/DPI/SECRET.INI must hold only the example network MojeSit / MojeHeslo')
    put('DPI/SECRET.INI', crlf(secret).encode('utf-8'))
    for name, title, changes in VARIANTS:
        put('DPI/VARIANTY/' + name, crlf(ini_variant(ini, title, changes)).encode('utf-8'))

    extra = [(n, open(s, 'rb').read()) for n, s in CPM_COMS] + [('CTIMNE.TXT', ctimne)]
    games = [(n, make_hry_disk.load(s)) for n, s, _ in make_hry_disk.FILES]
    bombnet = ('BOMBNET.COM', open(make_hry_disk.BOMBERNET, 'rb').read())
    games.append(bombnet)
    new = [(n, open(s, 'rb').read()) for n, s in NEW_PROGS]
    games += new

    fix = open(os.path.join(ZRMD, 'SAPI_CPM_Martin_2019-10-07_fixMFC.bin'), 'rb').read()
    hry = bytearray(open(os.path.join(ZRMD, 'hry-a-dema.bin'), 'rb').read())
    hry[:0x8000] = fix[:0x8000]            # the same systems, only the RET of MFC8 fixed
    for n, d in extra + [bombnet] + new:
        cpmdisk.add(hry, d, n)
    put('RAMDISK/HRY.HEX', intel_hex(bytes(hry)))
    cpm = bytearray(fix)
    for n, d in extra:
        cpmdisk.add(cpm, d, n)
    put('RAMDISK/CPM.HEX', intel_hex(bytes(cpm)))

    demo = bytearray(b'\xe5' * (255 * 64 * 128))
    for n, d in extra + games:
        pmd_add(demo, d, n)
    put('PMD32/DEMO.2MB', bytes(demo))
    for n in sorted(os.listdir(PMD)):
        if n == 'images.cfg':
            cfg = open(os.path.join(PMD, n), encoding='ascii').read().replace('*VZOR_2M.2MB', '*DEMO.2MB')
            put('PMD32/images.cfg', crlf(cfg).encode('ascii'))
        else:                           # E: of ECMON is an 8" disk: the tools under a name without a space
            copy('PMD32/' + {'a_sluzebni CPM.8sd': 'SLUZEB_A.8SD'}.get(n, n), os.path.join(PMD, n))
    for src, dst in RPD.items():
        copy('PMD32/' + dst, os.path.join(MEDIA, 'rpd-1', src))
    for n, d in games:
        if n.endswith('.COM'):
            put('HRY/' + n, d)
    fdc = {'CPM22P_48AF_Perina.img': 'CPM48AF.IMG', 'CPM22P_62AF_Perina.img': 'PERIN62A.IMG',
           'CPM22P_62ZF_Perina.img': 'PERIN62F.IMG', 'prazdna_8SSSD.img': 'PRAZDNA8.IMG',
           'prazdna_3.5HD_CPM.img': 'PRAZD35.IMG', 'prazdna_5.25HD_CPM.img': 'PRAZD525.IMG'}
    for src, dst in fdc.items():
        copy('FDC/' + dst, os.path.join(MEDIA, 'fdc-1', src))
    for base, _, files in os.walk(os.path.join(MEDIA, 'sapiman')):
        for n in files:
            rel = os.path.relpath(os.path.join(base, n), os.path.join(MEDIA, 'sapiman')).replace(os.sep, '/')
            copy('SAPIMAN/' + rel, os.path.join(base, n))
    for dst, src in ROMS.items():
        copy('ROM/' + dst, os.path.join(EMU, 'roms', src))
    ide = ide_image(extra + games)
    put('IDE/SAPI_HDD.IMG', bytes(ide))
    for d in ('IDE', 'ZRMD', 'PRINT', 'RMD', 'DPI/UPDATE'):
        os.makedirs(os.path.join(CARD, d), exist_ok=True)

    names = []
    for base, _, files in os.walk(CARD):
        names += [os.path.relpath(os.path.join(base, n), CARD).replace(os.sep, '/') for n in files]
    bad = [n for n in names if NOT_ON_CARD.search(n) and n != 'DPI/SECRET.INI']     # the example only (above)
    if bad:
        raise SystemExit('not for the card: %s' % bad)
    z = os.path.join(OUT, 'DPI_SD_DEMO-%s.zip' % version())
    with zipfile.ZipFile(z, 'w', zipfile.ZIP_DEFLATED) as zf:
        for base, dirs, files in os.walk(CARD):
            for d in dirs:
                p = os.path.join(base, d)
                if not os.listdir(p):
                    zf.write(p, os.path.relpath(p, CARD) + '/')
            for n in files:
                p = os.path.join(base, n)
                zf.write(p, os.path.relpath(p, CARD))
    size = sum(os.path.getsize(os.path.join(CARD, n)) for n in names)
    print('%d files, %.1f MB on the card, %s %.1f MB' % (len(names), size / 1e6, os.path.relpath(z, ROOT),
                                                         os.path.getsize(z) / 1e6))
    print('HRY.HEX free %d KB, CPM.HEX free %d KB, DEMO.2MB free %d KB, IDE B: free %d KB' % (
        (cpmdisk.DSM + 1 - len(cpmdisk.used_blocks(hry))) * 4, (cpmdisk.DSM + 1 - len(cpmdisk.used_blocks(cpm))) * 4,
        (P_DSM + 1 - len(pmd_used(demo))) * 2, ide_free_kb(ide)))


if __name__ == '__main__':
    main()
