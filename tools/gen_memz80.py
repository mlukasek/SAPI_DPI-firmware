"""The memory test on the Z80 for the bench test (2026-10-20): tests/z80/memz80.asm assembled for 8000h and 0100h into
firmware/memz80.h (two byte arrays).

    python tools/gen_memz80.py [--pasmo PATH]      # default E:/SAPI_GIT/Tools/pasmo-0.5.3/pasmo.exe
"""
import argparse
import os
import subprocess
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ASM = os.path.join(HERE, '..', 'tests', 'z80', 'memz80.asm')
OUT = os.path.join(HERE, '..', 'firmware', 'memz80.h')


def assemble(pasmo, org):
    with tempfile.TemporaryDirectory() as t:
        out = os.path.join(t, 'm.bin')
        subprocess.run([pasmo, '--equ', 'BASE=%d' % org, ASM, out], check=True)
        return open(out, 'rb').read()


def carray(name, data):
    rows = ['    ' + ', '.join('0x%02X' % b for b in data[i:i + 16]) + ',' for i in range(0, len(data), 16)]
    return 'static const uint8_t %s[%d] = {\n%s\n};\n' % (name, len(data), '\n'.join(rows))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--pasmo', default='E:/SAPI_GIT/Tools/pasmo-0.5.3/pasmo.exe')
    a = ap.parse_args()
    hi, lo = assemble(a.pasmo, 0x8000), assemble(a.pasmo, 0x0100)
    text = ('// The memory test on the Z80 (tests/z80/memz80.asm), made by tools/gen_memz80.py: do not edit.\n'
            '// The block at +2: lo, hi (2 B each), errs, first (2 B), bits, done, firstel, elidx (1 B).\n\n'
            '#pragma once\n\n#include <stdint.h>\n\n' + carray('memz80_8000', hi) + '\n' + carray('memz80_0100', lo))
    open(OUT, 'w', encoding='utf-8', newline='\n').write(text)
    print('memz80.h: %d B at 8000h, %d B at 0100h' % (len(hi), len(lo)))


main()
