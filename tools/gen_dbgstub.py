"""The NMI handler of the light debugger (2026-10-20): tests/z80/dbgstub.asm assembled into firmware/dbgstub.h (the
code for 0066h and the addresses of its variables).

    python tools/gen_dbgstub.py [--pasmo PATH]      # default E:/SAPI_GIT/Tools/pasmo-0.5.3/pasmo.exe
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ASM = os.path.join(HERE, '..', 'tests', 'z80', 'dbgstub.asm')
OUT = os.path.join(HERE, '..', 'firmware', 'dbgstub.h')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--pasmo', default='E:/SAPI_GIT/Tools/pasmo-0.5.3/pasmo.exe')
    a = ap.parse_args()
    with tempfile.TemporaryDirectory() as t:
        out, sym = os.path.join(t, 'd.bin'), os.path.join(t, 'd.sym')
        subprocess.run([a.pasmo, ASM, out, sym], check=True)
        code = open(out, 'rb').read()
        syms = {}
        for line in open(sym, encoding='latin-1'):
            m = re.match(r'(\w+)\s+EQU\s+0?([0-9A-F]+)H', line.strip(), re.I)
            if m:
                syms[m.group(1).upper()] = int(m.group(2), 16)
    if 0x66 + len(code) > syms['SSP']:
        sys.exit('the handler (%d B) runs into its variables at %04Xh' % (len(code), syms['SSP']))
    rows = ['    ' + ', '.join('0x%02X' % b for b in code[i:i + 16]) + ',' for i in range(0, len(code), 16)]
    text = ('// The NMI handler of the light debugger (tests/z80/dbgstub.asm), made by tools/gen_dbgstub.py: do not edit.\n\n'
            '#pragma once\n\n#include <stdint.h>\n\n'
            + ''.join('#define DBG_%s 0x%04X\n' % (k, syms[k]) for k in ('SSP', 'RREG', 'STATE', 'CMD', 'STK', 'EIOP'))
            + '#define DBG_AT 0x0066                   // the code from here; the DPI borrows DBG_AT..DBG_STK-1\n\n'
            + 'static const uint8_t dbgstub[%d] = {\n%s\n};\n' % (len(code), '\n'.join(rows)))
    open(OUT, 'w', encoding='utf-8', newline='\n').write(text)
    print('dbgstub.h: %d B at 0066h, the variables from %04Xh, the stack to %04Xh' % (len(code), syms['SSP'], syms['STK']))


main()
