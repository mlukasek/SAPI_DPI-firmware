"""Put a ROM image into the PicoROM in the JPR-1V socket, with SAPI held in reset meanwhile.

    python tools/rom.py ecmon              # ECMON back (E:/SAPI_GIT/PicoROM/ECMON_2k_Martin.bin), PMD32-SD on DPP-1 2Ch
    python tools/rom.py ecmon-ide          # ECMON for IDE-1: PMD32-SD on 5Ch ([card.ide] pmd=1, DPP-1 off)
    python tools/rom.py jb-rpd             # monitor of J. Biba MON271111: CP/M from an 8" disk on RPD-1, RMD-1 as C:
    python tools/rom.py porttest           # z80/porttest.bin (also: repotest, iotest, inttest, setopt3)
    python tools/rom.py path/to/image.bin

Why the reset: if the image changes while the Z80 runs from it, the Z80 executes a half-written program for a
moment and may overwrite RAM. On 2026-10-15 that wiped ECMON's signature (AA 55 00 at F792h) and its boot choice
(003Bh); ECMON then stayed in its menu until 3 was chosen again (docs/mereni.md).
Sequence: reset low, upload, reset z (SAPI starts the new image).
PicoROM keeps the file name as the image name and refuses a long one ("payload too large", e.g.
JPR-1ZI_ECMON_2k_IDE-1_Martin.bin, after the data went in): the image is uploaded from a copy with a short name.
"""
import os
import shutil
import subprocess
import sys
import tempfile
import zipfile

PICOROM = 'E:/SAPI_GIT/PicoROM/picorom.exe'
NAME = 'SAPI_P28-01'
ECMON = 'E:/SAPI_GIT/PicoROM/ECMON_2k_Martin.bin'
ECMON_IDE_ZIP = 'E:/SAPI_GIT/SAPI-karty/JPR-1ZI/ROM_PROM/JPR-1ZI_ECMON_2k_IDE-1_Martin.zip'
JB_RPD = 'E:/SAPI_GIT/SAPIemu/roms/jpr-1zi/JPR-1ZI_MON271111_JB_RPD.bin'   # read only (SAPIemu docs/software/CPM_SAPIMAN.md)
Z80 = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'z80')


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    arg = sys.argv[1]
    if arg == 'ecmon':
        image = ECMON
    elif arg == 'jb-rpd':
        image = JB_RPD
    elif arg == 'ecmon-ide':                # out of the zip of the JPR-1ZI repository
        with zipfile.ZipFile(ECMON_IDE_ZIP) as z:
            name = [n for n in z.namelist() if n.lower().endswith('.bin')][0]
            image = os.path.join(tempfile.mkdtemp(), 'ECMON_IDE-1.bin')
            with open(image, 'wb') as f:
                f.write(z.read(name))
    elif os.path.exists(arg):
        image = arg
    else:
        image = os.path.join(Z80, arg + '.bin')
    if not os.path.exists(image):
        sys.exit('no image %s (assemble it with pasmo first)' % image)
    stem = os.path.splitext(os.path.basename(image))[0]
    if len(stem) > 15:                  # a short name for PicoROM
        short = os.path.join(tempfile.mkdtemp(), stem[-15:] + '.bin')
        shutil.copyfile(image, short)
        image = short
    steps = [['reset', NAME, 'low'], ['upload', NAME, image, '16KBit'], ['reset', NAME, 'z']]
    for s in steps:
        r = subprocess.run([PICOROM] + s, capture_output=True, text=True)
        if r.returncode != 0:
            subprocess.run([PICOROM, 'reset', NAME, 'z'], capture_output=True)   # never leave SAPI in reset
            sys.exit('picorom %s failed: %s' % (' '.join(s), r.stderr.strip() or r.stdout.strip()))
    print('PicoROM: %s, SAPI started' % os.path.basename(image))


if __name__ == '__main__':
    main()
