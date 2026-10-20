"""Put a ROM image into the PicoROM in the JPR-1V socket, then reset SAPI so that it starts the new image.

    python tools/rom.py ecmon              # ECMON back (E:/SAPI_GIT/PicoROM/ECMON_2k_Martin.bin), PMD32-SD on DPP-1 2Ch
    python tools/rom.py ecmon-ide          # ECMON for IDE-1: PMD32-SD on 5Ch ([card.ide] pmd=1, DPP-1 off)
    python tools/rom.py jb-rpd             # monitor of J. Biba MON271111: CP/M from an 8" disk on RPD-1, RMD-1 as C:
    python tools/rom.py jb-fdc             # MON130711: CP/M from an 8" disk on FDC-1 (/FDC/F1RMD.IMG in A:)
    python tools/rom.py jb-mfc             # MON281211: CP/M from an 8" disk on MFC-1A (/FDC/Z6PROGR.IMG in A:)
    python tools/rom.py perina-rpd         # MOR62Z of R. Perina (ZPS-4): CP/M 2.2/P 62K from RPD-1 A:, RMD-1 256 KB as E:
    python tools/rom.py perina-fdc         # MOR62ZF: the same from FDC-1 A:
    python tools/rom.py elis               # ELIS v7.01 (ZPS-4): ELIS 61k CP/M from RPD-1 A:, RMD-1 256 KB as C:
    python tools/rom.py porttest           # z80/porttest.bin (also: repotest, iotest, inttest, setopt3)
    python tools/rom.py path/to/image.bin

The reset pin of the PicoROM drives /RTL. /RTL does not hold the Z80 in reset: its falling edge discharges 20 uF
on the JPR-1V, about 20 ms later the JPR-1V makes one short /RES pulse (synchronised with /M1), and the capacitor
needs about 1 s through 10k before the next reset makes sense (docs/mereni.md 2026-10-14, SAPI_DPI-1L docs/navrh.md).
So the Z80 can not be held while the image changes: upload first, then reset (low 150 ms, then z).
Until 2026-10-17 this did reset low, upload, reset z: the reset came 20 ms after "low", during the upload, and the
Z80 started the OLD image (ECMON booted CP/M again instead of the new monitor). While the image changes the Z80 runs
a half-written program for a moment; on 2026-10-15 that wiped ECMON's signature (AA 55 00 at F792h) and its boot
choice (003Bh), the reset afterwards starts clean, but RAM may have been overwritten (load.py --boot N sets 003Bh).
PicoROM keeps the file name as the image name and refuses a long one ("payload too large", e.g.
JPR-1ZI_ECMON_2k_IDE-1_Martin.bin, after the data went in): the image is uploaded from a copy with a short name.
"""
import os
import time
import subprocess
import sys
import tempfile
import zipfile

PICOROM = 'E:/SAPI_GIT/PicoROM/picorom.exe'
NAME = 'SAPI_P28-01'
ECMON = 'E:/SAPI_GIT/PicoROM/ECMON_2k_Martin.bin'
ECMON_IDE_ZIP = 'E:/SAPI_GIT/SAPI-karty/JPR-1ZI/ROM_PROM/JPR-1ZI_ECMON_2k_IDE-1_Martin.zip'
JB_RPD = 'E:/SAPI_GIT/SAPIemu/roms/jpr-1zi/JPR-1ZI_MON271111_JB_RPD.bin'   # read only (SAPIemu docs/software/CPM_SAPIMAN.md)
JB_FDC = 'E:/SAPI_GIT/SAPIemu/roms/jpr-1zi/JPR-1ZI_MON130711_JB_FDC.bin'   # docs/karty/fdc1.md
JB_MFC = 'E:/SAPI_GIT/SAPIemu/roms/jpr-1zi/JPR-1ZI_MON281211_JB_MFC.bin'
# the systems of ZPS-4 (2026-10-20, SAPIemu docs/software/CPM_ZPS-4.md; for JPR-1Z, untried on the JPR-1V yet)
PERINA_RPD = 'E:/SAPI_GIT/SAPIemu/roms/jpr-1z/MOR62Z.bin'       # 2028 B
PERINA_FDC = 'E:/SAPI_GIT/SAPIemu/roms/jpr-1z/MOR62ZF.bin'      # 1700 B
ELIS = 'E:/SAPI_GIT/SAPIemu/roms/jpr-1z/ELIS_V7.01.bin'         # v3.00 takes keys twice with the Consul 262.3
Z80 = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'z80')


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    arg = sys.argv[1]
    if arg == 'ecmon':
        image = ECMON
    elif arg == 'jb-rpd':
        image = JB_RPD
    elif arg == 'jb-fdc':
        image = JB_FDC
    elif arg == 'jb-mfc':
        image = JB_MFC
    elif arg in ('perina-rpd', 'perina-fdc', 'elis'):
        image = {'perina-rpd': PERINA_RPD, 'perina-fdc': PERINA_FDC, 'elis': ELIS}[arg]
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
    data = open(image, 'rb').read()
    if len(stem) > 15 or len(data) < 2048:  # a short name for PicoROM; a smaller image padded to 2 KB with FFh
        short = os.path.join(tempfile.mkdtemp(), stem[-15:] + '.bin')
        with open(short, 'wb') as f:
            f.write(data.ljust(2048, bytes([0xFF])))
        image = short
    steps = [['upload', NAME, image, '16KBit'], ['reset', NAME, 'low'], ['reset', NAME, 'z']]
    for s in steps:
        r = subprocess.run([PICOROM] + s, capture_output=True, text=True)
        if s[-1] == 'low':
            time.sleep(0.15)            # /RTL low >= 100 ms: the 20 uF discharges, /RES pulses about 20 ms after the edge
        if r.returncode != 0:
            subprocess.run([PICOROM, 'reset', NAME, 'z'], capture_output=True)   # never leave SAPI in reset
            sys.exit('picorom %s failed: %s' % (' '.join(s), r.stderr.strip() or r.stdout.strip()))
    print('PicoROM: %s, SAPI started' % os.path.basename(image))


if __name__ == '__main__':
    main()
