"""The firmware into the DPI through the Debug Probe (openocd), with the partitions of the flash (docs/plan.md point 18).

    python tools/probe_load.py [dpi1|dpi1l] [--elf PATH] [--host HOST] [--pt] [--no-keep]

The firmware (dpi.bin of firmware/build-dpi1 or firmware/build) goes into partition A at 0x10002000; the bootrom
boots A when B holds the same version or nothing. 'openocd ... program dpi.elf' must not be used once the flash has
partitions: it writes from 0x10000000 over the partition table.

--elf      the firmware as the .elf of a build (its .bin next to it is loaded, the card is read from the mark in it):
           the task Flash and F5 of VS Code (firmware/.vscode)

--pt       once per card, the change to the partitioned flash: the partition table (firmware/partitions.json,
           made by picotool) into the first 8 KB, the first sector of partition B erased (no old image there)
--host     the DPI for 'dpi keep' before (default: $DPI_HOST, else dpi1.local / dpi1l.local of Martin's bench, then
           dpi.local; the emulated cards keep their state, SAPI goes on). Not reachable: loaded anyway, with a warning
--no-keep  without 'dpi keep' (SAPI off, or the DPI does not answer)

Before loading, /DPI/UPDATE/<board>.UF2 on the SD card, if one waits there, is renamed to .OLD: the DPI would
otherwise write its firmware at the next start (the automatic update, docs/funkce/aktualizace.md; a file whose
firmware ran is .OLD already).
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


def post(host, path):
    """POST to the web API of the DPI: (status, text); status 0 = not reachable"""
    r = urllib.request.Request('http://%s%s' % (host, path), b'', method='POST',
                               headers={'X-DPI': '1'})
    try:
        return 200, urllib.request.urlopen(r, timeout=10).read().decode('utf-8', 'replace')
    except urllib.error.HTTPError as e:
        return e.code, ''
    except OSError:
        return 0, ''


def keep_and_rename(board, hosts):
    """'dpi keep' (the emulated cards keep their state) and the file of the automatic update out of the way, or the DPI
    writes its firmware back at its next start"""
    name = '/DPI/UPDATE/%s' % ('DPI-1.UF2' if board == 'dpi1' else 'DPI-1L.UF2')
    for host in hosts:
        code, _ = post(host, '/api/v1/rename?from=%s&to=%s' % (name, name[:-4] + '.OLD'))
        if code == 0:
            continue                    # not this name
        if code == 200:
            print('%s renamed to .OLD (the DPI would write it back at its start)' % name)
        elif code == 401:
            print('warning: %s wants the password of its web; rename %s yourself, or the DPI writes its firmware '
                  'back at its start' % (host, name))
        r = urllib.request.Request('http://%s/api/v1/cmd?expert=1' % host, b'dpi keep', method='POST',
                                   headers={'X-DPI': '1'})
        try:
            print(urllib.request.urlopen(r, timeout=10).read().decode('utf-8', 'replace').strip().splitlines()[-1])
        except OSError:
            pass
        return
    print('warning: no DPI answers (%s): if the SD card has %s, the DPI writes its firmware back at its start'
          % (', '.join(hosts), name))


def board_of(image):
    data = open(image, 'rb').read()
    if b'DPI-FIRMWARE;DPI-1L;' in data:
        return 'dpi1l'
    if b'DPI-FIRMWARE;DPI-1;' in data:
        return 'dpi1'
    sys.exit(image + ': no mark of the card in it (not a DPI firmware?)')


def main():
    args = sys.argv[1:]
    if '--elf' in args:
        image = os.path.abspath(os.path.splitext(args[args.index('--elf') + 1])[0] + '.bin')   # openocd runs elsewhere
        if not os.path.exists(image):
            sys.exit('no ' + image + ': build it first')
        board = board_of(image)
    else:
        board = next((a for a in args if a in ('dpi1', 'dpi1l')), 'dpi1')
        image = os.path.join(ROOT, 'firmware', 'build-dpi1' if board == 'dpi1' else 'build', 'dpi.bin')
        if not os.path.exists(image):
            sys.exit('no ' + image + ': build it first')
        if board_of(image) != board:
            sys.exit(image + ' is a firmware of another card')
    image = image.replace('\\', '/')
    if '--host' in args:
        hosts = [args[args.index('--host') + 1]]
    else:
        hosts = [os.environ['DPI_HOST']] if os.environ.get('DPI_HOST') else [board + '.local', 'dpi.local']
    print('%s: %s' % (board.upper().replace('DPI1', 'DPI-1'), image))
    cmds = ['adapter speed 5000', 'init', 'reset halt']
    if '--pt' in args:
        pt = os.path.join(ROOT, 'work', 'partitions.bin').replace('\\', '/')
        os.makedirs(os.path.dirname(pt), exist_ok=True)
        subprocess.run([PICOTOOL, 'partition', 'create', os.path.join(ROOT, 'firmware', 'partitions.json'), pt,
                        '-t', 'bin', '--abs-block'], check=True)
        cmds += ['flash write_image erase %s 0x10000000 bin' % pt, 'flash erase_address 0x%08X 0x1000' % PART_B]
    cmds += ['flash write_image erase %s 0x%08X bin' % (image, PART_A), 'verify_image %s 0x%08X bin' % (image, PART_A),
             'reset run', 'shutdown']
    if '--no-keep' not in args:
        keep_and_rename(board, hosts)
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
