"""Static RAM (.data + .bss) of the DPI-1 firmware by object file, from the linker map."""
import collections
import re

m = open('E:/SAPI_GIT/SAPI_DPI-firmware/firmware/build-dpi1/dpi.elf.map', encoding='utf-8', errors='replace').read()
tot = collections.Counter()
big = []
pat = r'^ (\.(?:bss|data)\S*)\s+0x(2[0-9a-f]{7})\s+0x([0-9a-f]+)\s+(\S+)'
for sec, addr, size, obj in re.findall(pat, m, re.M):
    o = obj.replace(chr(92), '/').split('/')[-1]
    o = re.sub(r'\.(c|cpp|S)\.obj$', '', o)
    low = obj.lower()
    key = 'lwip' if 'lwip' in low else 'cyw43' if 'cyw43' in low else 'tinyusb' if 'tinyusb' in low else o
    n = int(size, 16)
    tot[key] += n
    big.append((n, sec, o))
print('total %.1f KB in sections matched' % (sum(tot.values()) / 1024))
for k, v in tot.most_common(30):
    print('%7.1f KB  %s' % (v / 1024, k))
print('largest single:')
for n, sec, o in sorted(big)[-15:]:
    print('%7.1f KB  %s  %s' % (n / 1024, sec, o))
