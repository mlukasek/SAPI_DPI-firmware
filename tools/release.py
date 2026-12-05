"""The files of a release of the DPI firmware (docs/plan.md point 19, "Postup vydání" in CLAUDE.md):
work/release/v<VERSION>/ with

  SAPI_DPI-1L_v<V>.uf2, SAPI_DPI-1_v<V>.uf2   the firmware of both cards, built on the tag (no commit in the name)
  SAPI_DPI_partitions.uf2                     the partition table: the first loading over USB (BOOTSEL), before
                                              the firmware (docs/funkce/aktualizace.md)
  DPI.COM, DPI.HEX                            the client of the Repository API for CP/M (cpm/dpi.c)
  DPI_SD_DEMO-<V>.zip                         the demo SD card, only with --demo ZIP (tools/make_demo_sd.py)
  SHA256SUMS.txt

    python tools/release.py VERSION [--demo ZIP]

Checks first that the versions agree: DPI_VERSION of firmware/CMakeLists.txt and common/repo.h; "DPI.COM <X>" in
cpm/dpi.com (DPI_COM_VERSION of cpm/dpi.c) may be older when DPI.COM did not change (0.6.1 has DPI.COM 0.6.0), never
newer. Every release carries DPI.COM and the demo card, so the latest one has all (the demo card of an older version
is fine: --demo sd/out/DPI_SD_DEMO-0.6.0.zip). Every .HEX is Intel HEX of its .COM from 0100h, start 0100h
(tools/mkhex.py; the rule for programs of SAPI-1: the HEX is the way to SAPI without a DPI card). Standard library only.
Other programs (RAMTEST, ZRDBENCH, the games) are only on the demo card and its disk images, not files of the release
(Martin 2026-12-05).
"""
import hashlib
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import mkhex  # noqa: E402

COMS = [('cpm/dpi.com', 'DPI')]
CARDS = [('build', 'DPI-1L'), ('build-dpi1', 'DPI-1')]


def fail(msg):
    sys.exit('release: ' + msg)


def text(rel):
    with open(os.path.join(ROOT, rel), encoding='utf-8') as f:
        return f.read()


def check_versions(v):
    m = re.search(r'set\(DPI_VERSION ([0-9.]+)\)', text('firmware/CMakeLists.txt'))
    if not m or m.group(1) != v:
        fail('firmware/CMakeLists.txt has DPI_VERSION %s, not %s' % (m.group(1) if m else '?', v))
    repo = text('common/repo.h')
    parts = []
    for k in ('MAJOR', 'MINOR', 'PATCH'):
        m = re.search(r'#define DPI_VERSION_%s (\d+)' % k, repo)
        parts.append(m.group(1) if m else '?')
    if '.'.join(parts) != v:
        fail('common/repo.h has %s, not %s' % ('.'.join(parts), v))
    with open(os.path.join(ROOT, 'cpm', 'dpi.com'), 'rb') as f:
        m = re.search(rb'DPI\.COM (\d+)\.(\d+)\.(\d+) ', f.read())
    if not m:
        fail('cpm/dpi.com has no "DPI.COM <version>": DPI_COM_VERSION in cpm/dpi.c, then zcc (cpm/README.md)')
    com = tuple(int(x) for x in m.groups())
    if com > tuple(int(x) for x in v.split('.')):
        fail('cpm/dpi.com is %d.%d.%d, newer than the firmware %s' % (com + (v,)))
    if com != tuple(int(x) for x in v.split('.')):
        print('DPI.COM stays %d.%d.%d (no change since)' % com)


def main():
    args = sys.argv[1:]
    if not args or args[0].startswith('-'):
        sys.exit(__doc__)
    v = args[0].lstrip('v')
    demo = args[args.index('--demo') + 1] if '--demo' in args else None
    check_versions(v)

    out = os.path.join(ROOT, 'work', 'release', 'v' + v)
    if os.path.isdir(out):
        shutil.rmtree(out)
    os.makedirs(out)

    for build, card in CARDS:
        name = 'SAPI_%s_v%s.uf2' % (card, v)
        src = os.path.join(ROOT, 'firmware', build, name)
        if not os.path.exists(src):
            fail('no firmware/%s/%s: build both cards on the tag v%s with no changes (a test build has the commit '
                 'in its name, firmware/release_name.cmake)' % (build, name, v))
        shutil.copyfile(src, os.path.join(out, name))
    pt = os.path.join(ROOT, 'firmware', 'build', 'SAPI_DPI_partitions.uf2')
    if not os.path.exists(pt):
        fail('no firmware/build/SAPI_DPI_partitions.uf2 (made by the build with picotool)')
    shutil.copyfile(pt, os.path.join(out, 'SAPI_DPI_partitions.uf2'))

    for src, base in COMS:
        with open(os.path.join(ROOT, src), 'rb') as f:
            data = f.read()
        hex_text = mkhex.to_hex(data, 0x100, 0x100)
        mem, start = mkhex.from_hex(hex_text)          # the check: the HEX gives the program back
        if start != 0x100 or bytes(mem[0x100 + i] for i in range(len(data))) != data:
            fail(base + '.HEX does not give ' + src + ' back')
        with open(os.path.join(out, base + '.COM'), 'wb') as f:
            f.write(data)
        with open(os.path.join(out, base + '.HEX'), 'wb') as f:
            f.write(hex_text.encode('ascii'))

    if demo:
        shutil.copyfile(demo, os.path.join(out, os.path.basename(demo)))

    names = sorted(n for n in os.listdir(out))
    with open(os.path.join(out, 'SHA256SUMS.txt'), 'w', newline='\n') as f:
        for n in names:
            with open(os.path.join(out, n), 'rb') as g:
                f.write('%s  %s\n' % (hashlib.sha256(g.read()).hexdigest(), n))
    for n in names + ['SHA256SUMS.txt']:
        print('  %-28s %8d' % (n, os.path.getsize(os.path.join(out, n))))
    if not demo:
        print('without the demo SD card (--demo ZIP)')
    sha = subprocess.run(['git', 'rev-parse', 'HEAD'], cwd=ROOT, capture_output=True, text=True).stdout.strip()
    print('%s\nthe release (GitHub wants the full SHA): gh release create v%s --target %s --title "DPI firmware %s" '
          '--notes-file NOTES.md work/release/v%s/*' % (out, v, sha, v, v))


if __name__ == '__main__':
    main()
