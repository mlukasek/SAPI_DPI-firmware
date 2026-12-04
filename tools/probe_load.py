"""The firmware into the DPI through the Debug Probe (openocd), with the partitions of the flash (docs/plan.md point 18).

    python tools/probe_load.py [dpi1|dpi1l] [--host HOST] [--pt] [--no-keep]

The firmware (dpi.bin of firmware/build-dpi1 or firmware/build) goes into partition A at 0x10002000; the bootrom
boots A when B holds the same version or nothing. 'openocd ... program dpi.elf' must not be used once the flash has
partitions: it writes from 0x10000000 over the partition table.

--pt       once per card, the change to the partitioned flash: the partition table (firmware/partitions.json,
           made by picotool) into the first 8 KB, the first sector of partition B erased (no old image there)
--host     the DPI for 'dpi keep' before (default dpi1.local; the emulated cards keep their state, SAPI goes on)
--no-keep  without 'dpi keep' (SAPI off, or the DPI does not answer)

Before loading, /DPI/UPDATE/<board>.UF2 on the SD card is renamed to .OLD: the DPI would otherwise write the
firmware of that file back at its next start (the automatic update, docs/funkce/aktualizace.md).
"""
import os
import subprocess
import sys
import urllib.error
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SDK = os.path.expanduser('~/.pico-sdk')
OPENOCD = os.path.join(SDK, 'openocd', '0.12.0+dev')
PICOTOOL = os.path.join(SDK, 'picotool', '2.3.1', 'picotool', 'picotool.exe')
PART_A = 0x10002000                    # firmware/partitions.json: A 002000h-181FFFh, B 182000h-301FFFh, data
PART_B = 0x10182000


def main():
    args = sys.argv[1:]
    board = next((a for a in args if a in ('dpi1', 'dpi1l')), 'dpi1')
    host = args[args.index('--host') + 1] if '--host' in args else 'dpi1.local'
    build = os.path.join(ROOT, 'firmware', 'build-dpi1' if board == 'dpi1' else 'build')
    image = os.path.join(build, 'dpi.bin').replace('\\', '/')
    if not os.path.exists(image):
        sys.exit('no ' + image + ': build it first')
    cmds = ['adapter speed 5000', 'init', 'reset halt']
    if '--pt' in args:
        pt = os.path.join(ROOT, 'work', 'partitions.bin').replace('\\', '/')
        os.makedirs(os.path.dirname(pt), exist_ok=True)
        subprocess.run([PICOTOOL, 'partition', 'create', os.path.join(ROOT, 'firmware', 'partitions.json'), pt,
                        '-t', 'bin'], check=True)
        cmds += ['flash write_image erase %s 0x10000000 bin' % pt, 'flash erase_address 0x%08X 0x1000' % PART_B]
    cmds += ['flash write_image erase %s 0x%08X bin' % (image, PART_A), 'verify_image %s 0x%08X bin' % (image, PART_A),
             'reset run', 'shutdown']
    if '--no-keep' not in args:
        # the file of the automatic update out of the way, or the DPI writes its firmware back at the next start
        name = '/DPI/UPDATE/%s' % ('DPI-1.UF2' if board == 'dpi1' else 'DPI-1L.UF2')
        r = urllib.request.Request('http://%s/api/v1/rename?from=%s&to=%s' % (host, name, name[:-4] + '.OLD'), b'',
                                   method='POST', headers={'X-DPI': '1'})
        try:
            urllib.request.urlopen(r, timeout=10).read()
            print('%s renamed to .OLD (the DPI would write it back at its start)' % name)
        except urllib.error.HTTPError:
            pass                        # no such file
        r = urllib.request.Request('http://%s/api/v1/cmd?expert=1' % host, b'dpi keep', method='POST',
                                   headers={'X-DPI': '1'})
        print(urllib.request.urlopen(r, timeout=10).read().decode('utf-8', 'replace').strip().splitlines()[-1])
    line = [os.path.join(OPENOCD, 'openocd.exe'), '-s', 'scripts', '-f', 'interface/cmsis-dap.cfg', '-f',
            'target/rp2350.cfg']
    for c in cmds:
        line += ['-c', c]
    p = subprocess.run(line, cwd=OPENOCD, capture_output=True, text=True)
    out = p.stdout + p.stderr
    for l in out.splitlines():
        if any(k in l.lower() for k in ('wrote', 'verified', 'error', 'erased', 'mismatch')):
            print(l)
    if p.returncode:
        sys.exit('openocd failed (%d)' % p.returncode)


if __name__ == '__main__':
    main()
