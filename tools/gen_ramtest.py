"""RAMTEST.COM (tests/z80/ramtest.asm): the copy for 8000h first, then the program at 0100h with it inside.

    python tools/gen_ramtest.py [--pasmo PATH] [--out tests/z80/RAMTEST.COM]
"""
import argparse
import os
import shutil
import subprocess
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ASM = os.path.join(HERE, '..', 'tests', 'z80', 'ramtest.asm')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--pasmo', default='E:/SAPI_GIT/Tools/pasmo-0.5.3/pasmo.exe')
    ap.add_argument('--out', default=os.path.join(HERE, '..', 'tests', 'z80', 'RAMTEST.COM'))
    a = ap.parse_args()
    with tempfile.TemporaryDirectory() as t:
        shutil.copy(ASM, os.path.join(t, 'ramtest.asm'))
        subprocess.run([a.pasmo, '--equ', 'HICOPY=1', 'ramtest.asm', 'ramtestb.bin'], cwd=t, check=True)
        subprocess.run([a.pasmo, '--equ', 'HICOPY=0', 'ramtest.asm', 'RAMTEST.COM', 'ramtest.sym'], cwd=t, check=True)
        shutil.copy(os.path.join(t, 'RAMTEST.COM'), a.out)
        size_b = os.path.getsize(os.path.join(t, 'ramtestb.bin'))
    print('%s: %d B (the copy for 8000h %d B)' % (os.path.abspath(a.out), os.path.getsize(a.out), size_b))


main()
