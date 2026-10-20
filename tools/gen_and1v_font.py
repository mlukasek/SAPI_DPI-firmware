"""The character generator of the AND-1V into the web page (2026-10-20): the screen of the AND-1V on the page Memory.

    python tools/gen_and1v_font.py [FONT.BIN]      # default ../SAPIemu/roms/and-1v/font_and1v22_1024.bin

The font of the author's card: rev 2.3, type 1 (SAPIemu docs/desky/AND-1V.md, checked against a photo of the screen
with all 256 characters). The 32 KB ROM is read as the card does (SAPIemu src/cards/and1v.cpp): microline m = 0..23,
line = m >> 1, row index = line + 2 (line < 6) else line + 4; address 4000h | (m & 1) << 13 | half << 12 | code << 4 |
index; bits 3..7 of the byte are the 5 dots of the half (bit 3 = the left one). Each character becomes 24 rows of 10
bits (bit 9 = the left dot), 2 bytes a row, little end first; all of it base64 in the line 'const AND1V_FONT = ...'
of firmware/web/index.html.
"""
import base64
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
PAGE = os.path.join(HERE, '..', 'firmware', 'web', 'index.html')
DEFAULT = os.path.join(HERE, '..', '..', 'SAPIemu', 'roms', 'and-1v', 'font_and1v22_1024.bin')


def glyphs(rom):
    out = bytearray()
    for code in range(256):
        for m in range(24):
            line = m >> 1
            idx = line + 2 if line < 6 else line + 4
            row = 0
            for half in range(2):
                bits = rom[(0x4000 | (m & 1) << 13 | half << 12 | code << 4 | idx) & 0x7FFF]
                for x in range(5):
                    if bits & (0x08 << x):
                        row |= 1 << (9 - (half * 5 + x))
            out += bytes([row & 0xFF, row >> 8])
    return bytes(out)


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else DEFAULT
    rom = open(src, 'rb').read()
    if len(rom) != 0x8000:
        sys.exit('%s: %d B, a 32 KB ROM expected' % (src, len(rom)))
    data = base64.b64encode(glyphs(rom)).decode()
    page = open(PAGE, encoding='utf-8').read()
    new, n = re.subn(r"const AND1V_FONT = '[^']*';", "const AND1V_FONT = '%s';" % data, page)
    if n != 1:
        sys.exit("firmware/web/index.html: no line \"const AND1V_FONT = '';\"")
    open(PAGE, 'w', encoding='utf-8', newline='\n').write(new)
    print('%s -> AND1V_FONT, %d characters, %d B base64' % (os.path.basename(src), 256, len(data)))


main()
