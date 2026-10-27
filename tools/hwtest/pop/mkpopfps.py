"""2026-10-27: a copy of the PoP RAM disk image that counts frames: POP.COM gets flip_wr + OUT (0BFh),A into the
padding of its last record (BFF3h, after code_end; CCP loads whole records) and a jump from flip_wr (BB57h).
Addresses of the dos-graphics build of 2026-10-25 (build/pop.sym); check them for another build.
python mkpopfps.py <ramdisk.bin> <pop.com> <out.bin>"""
import sys
import zlib

img = bytearray(open(sys.argv[1], 'rb').read())
com = open(sys.argv[2], 'rb').read()
FLIP, CFG, CGA_CFG = 0xBB57, 0x1669, 0xFFFB
end = 0x100 + len(com)
off = FLIP - 0x100
want = bytes([0x32, CFG & 255, CFG >> 8, 0x32, CGA_CFG & 255, CGA_CFG >> 8, 0xC9])
assert com[off:off + 7] == want, 'flip_wr is not ld (cfg),a / ld (CGA_CFG),a / ret'
assert 128 - (len(com) % 128) >= 9, 'no room in the last record'
pos = []
for k in range(0, len(com), 1024):
    piece = com[k:k + 1024]
    i = img.find(piece)
    assert i >= 0 and img.find(piece, i + 1) < 0, ('POP.COM not found once in the image', k)
    pos.append(i)
last = pos[-1] + len(com) - (len(pos) - 1) * 1024          # image offset of address 'end'
fw = pos[off // 1024] + off % 1024
img[last:last + 9] = want[:6] + bytes([0xD3, 0xBF, 0xC9])     # the stub: as flip_wr, OUT (0BFh),A, RET
img[fw:fw + 3] = bytes([0xC3, end & 255, end >> 8])           # flip_wr: JP stub
open(sys.argv[3], 'wb').write(img)
print('stub at %04Xh, CRC32 %08X' % (end, zlib.crc32(img)))
