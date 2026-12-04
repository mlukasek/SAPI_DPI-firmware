"""Which code in RAM reaches into the flash: calls of functions in flash and pointers into flash (literal pools).

While the flash is erased or written (a firmware update, data in flash; docs/plan.md point 18) nothing can be read
from it (XIP). Core 1 serves the bus and must not touch the flash then: this lists every function in RAM
(__not_in_flash_func, section .data) that calls into the flash or loads an address of the flash, so the ones that run
on core 1 can be moved into RAM.

    python tools/flashref.py [firmware/build-dpi1/dpi.elf] [--all]

Without --all only functions whose name says they may run on core 1 are not filtered out: everything is listed, the
ones reached from devio_core1_loop through direct calls first (calls through the handler tables are not followed:
the handlers registered at run time are checked by 'flash check' on the DPI).
"""
import collections
import os
import re
import subprocess
import sys

TOOLS = os.path.expanduser('~/.pico-sdk/toolchain/15_2_Rel1/bin')
ELF = next((a for a in sys.argv[1:] if not a.startswith('--')),
           os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'firmware', 'build-dpi1', 'dpi.elf'))
FLASH = range(0x10000000, 0x11000000)
RAM = range(0x20000000, 0x20082000)


def run(*args):
    return subprocess.run([os.path.join(TOOLS, args[0])] + list(args[1:]), capture_output=True, text=True,
                          check=True).stdout


# the symbols: address -> name, and the functions in RAM with their size
syms, funcs = {}, []
for line in run('arm-none-eabi-nm', '-S', '-n', '--defined-only', ELF).splitlines():
    p = line.split()
    if len(p) == 4:
        addr, size, kind, name = int(p[0], 16), int(p[1], 16), p[2], p[3]
    elif len(p) == 3:
        addr, size, kind, name = int(p[0], 16), 0, p[1], p[2]
    else:
        continue
    syms.setdefault(addr & ~1, name)
    if kind in 'tT' and addr in RAM and size:
        funcs.append((addr & ~1, size, name))


def name_of(a):
    a &= ~1
    if a in syms:
        return syms[a]
    best = max((s for s in syms if s <= a and s in FLASH), default=None)
    return '%s+0x%X' % (syms[best], a - best) if best is not None else '?'


# A call from RAM to the flash is too far for BL: the linker puts a veneer into RAM (__name_veneer) that jumps on.
veneers = {a: n[2:-7] for a, n in syms.items() if a in RAM and n.startswith('__') and n.endswith('_veneer')}
# the bytes of .data (the code in RAM) for the literal pools: objdump shows them as instructions
data_vma = next(int(l.split()[3], 16) for l in run('arm-none-eabi-objdump', '-h', ELF).splitlines()
                if len(l.split()) > 3 and l.split()[1] == '.data')
tmp = ELF + '.data.bin'
subprocess.run([os.path.join(TOOLS, 'arm-none-eabi-objcopy'), '-O', 'binary', '-j', '.data', ELF, tmp], check=True)
data = open(tmp, 'rb').read()
os.remove(tmp)

# disassemble .data once and split it by function
dis = run('arm-none-eabi-objdump', '-D', '-j', '.data', '--no-show-raw-insn', ELF)
calls = collections.defaultdict(set)        # function -> RAM functions it calls directly
refs = collections.defaultdict(list)        # function -> what in flash it reaches
starts = {a: n for a, _, n in funcs}
ranges = sorted(funcs)
cur = None
for line in dis.splitlines():
    m = re.match(r'^([0-9a-f]{8}) <([^>]+)>:', line)
    if m:
        a = int(m.group(1), 16)
        cur = starts.get(a)
        continue
    if cur is None:
        continue
    m = re.match(r'^\s*([0-9a-f]+):\s+(\S+)\s+(.*)$', line)
    if not m:
        continue
    op, rest = m.group(2), m.group(3)
    if op.startswith('b') and not op.startswith('bic'):     # bl, blx, b.w ...: the target
        t = re.match(r'([0-9a-f]{8})\b', rest)
        if t:
            target = int(t.group(1), 16)
            if target in FLASH:
                refs[cur].append('%s calls %s' % (op, name_of(target)))
            elif target in veneers:
                refs[cur].append('calls %s (veneer)' % veneers[target])
            elif target in starts and starts[target] != cur:
                calls[cur].add(starts[target])

# the literal pools: words of the function that are addresses in the flash (constant tables, strings, functions)
for a, size, f in funcs:
    off = a - data_vma
    for i in range(off & ~3, off + size - 3, 4):
        w = int.from_bytes(data[i:i + 4], 'little')
        if w in FLASH:
            refs[f].append('pointer to %s' % name_of(w))

# reached from the core 1 loop by direct calls
reached, todo = set(), ['devio_core1_loop']
while todo:
    f = todo.pop()
    if f in reached:
        continue
    reached.add(f)
    todo += calls.get(f, ())

for group, cond in (('reached from devio_core1_loop (direct calls)', lambda f: f in reached),
                    ('other functions in RAM', lambda f: f not in reached)):
    names = [f for _, _, f in funcs if cond(f) and refs.get(f)]
    print('== %s: %d with references into the flash' % (group, len(names)))
    for f in names:
        for r in sorted(set(refs[f])):
            print('  %-40s %s' % (f, r))
print('== %d functions in RAM, %d reached from devio_core1_loop' % (len(funcs), len(reached)))
