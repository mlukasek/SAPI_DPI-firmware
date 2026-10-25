"""RAM and flash of the DPI firmware by function and by module, from the linker map (docs/funkce/pamet.md).

    python tools/memmap.py                  # groups, the heap, flash
    python tools/memmap.py --modules        # also every module (object file)
    python tools/memmap.py --top 40         # also the 40 biggest pieces of RAM

Reads firmware/build/dpi.elf.map (after a build). The heap at run time: 'dpi' in expert mode.
"""
import argparse, collections, os, re

HERE = os.path.dirname(os.path.abspath(__file__))
MAP = os.path.join(HERE, '..', 'firmware', 'build', 'dpi.elf.map')

RAM, RAM_END = 0x20000000, 0x20080000      # 512 KB main SRAM (its top 16 KB: the stack of core 0); scratch X, Y above
FLASH, FLASH_SIZE = 0x10000000, 4 << 20     # Pico 2 W: 4 MB

GROUPS = [
    ('RAM disk ZRD-1V / ZRMD-1 (cache)', 'ramdisk'),
    ('lwIP, Wi-Fi CYW43', 'memp mem cyw43_ctrl cyw43_ll cyw43_lwip cyw43_bus_pio_spi cyw43_driver cyw43_arch '
     'cyw43_arch_threadsafe_background dns mdns mdns_out mdns_domain dhcp tcp tcp_in tcp_out udp netif etharp ip4 '
     'ip4_addr ip4_frag igmp timeouts pbuf raw init def inet_chksum lwip_nosys wifi ntp'),
    ('web', 'web web_api web_assets'),
    ('Repository API, NET', 'net netgame repo repo_fs'),
    ('ZRD-1V as bus master', 'zrdhw zrd bm'),
    ('emulated cards', 'rpd1 pmd32 ide_disk ide1 dpp1 rtc1 rtc72421 tape dsm1 dsp1 i8255 cards warm printer serline '
     'tcpser systime koi8'),
    ('console', 'shell commands telnet stackmon'),
    ('SD card, FatFs', 'sdhealth ff ffunicode ffsystem hw_config sd_card_spi sd_card sd_spi spi my_spi crc f_util glue '
     'ff_stdio rp2040_sdio sd_card_sdio my_debug util sd_timeouts dma_interrupts delays'),
    ('config, DPI.INI', 'ini config'),
    ('USB', 'msc_device dcd_rp2040 usb cdc_device usbd usbd_control rp2040_usb tusb usb_descriptors stdio_usb '
     'tusb_fifo reset_interface'),
    ('devio (ports on core 1)', 'devio dpi_bus sniffer vsys'),
]


def module(obj):
    m = obj.replace('\\', '/').split('/')[-1]
    if '.a(' in m:
        m = m.split('(')[1].rstrip(')')
    for ext in ('.c.obj', '.S.obj', '.obj', '.o'):
        if m.endswith(ext):
            return m[:-len(ext)]
    return m


def read_map(path):
    lines = open(path, encoding='latin-1').read().split('\n')
    start = next(k for k, l in enumerate(lines) if l.startswith('Linker script and memory map'))
    pieces, pending = [], None
    one = re.compile(r'^ (\.\S+)\s+(0x[0-9a-f]+)\s+(0x[0-9a-f]+)\s+(\S+)')
    cont = re.compile(r'^\s+(0x[0-9a-f]+)\s+(0x[0-9a-f]+)\s+(\S+)')
    syms = {}
    for l in lines[start:]:
        m = re.match(r'^ (\.\S+)\s*$', l)
        if m:
            pending = m.group(1)
            continue
        m = one.match(l)
        if m:
            sec, addr, size, obj = m.group(1), int(m.group(2), 16), int(m.group(3), 16), m.group(4)
        elif pending and cont.match(l):
            m = cont.match(l)
            sec, addr, size, obj = pending, int(m.group(1), 16), int(m.group(2), 16), m.group(3)
        else:
            pending = None
            m = re.match(r'^\s+(0x[0-9a-f]+)\s+(end|__HeapLimit)\s*=?', l)
            if m:
                syms.setdefault(m.group(2), int(m.group(1), 16))
            continue
        pending = None
        if size:
            pieces.append((addr, size, sec, module(obj)))
    return pieces, syms


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--modules', action='store_true')
    ap.add_argument('--top', type=int, default=0)
    ap.add_argument('--map', default=MAP)
    a = ap.parse_args()
    pieces, syms = read_map(a.map)
    ram = collections.Counter()
    flash = collections.Counter()
    for addr, size, sec, mod in pieces:
        if RAM <= addr < RAM_END and sec != '.heap':
            ram[mod] += size
        elif FLASH <= addr < FLASH + FLASH_SIZE:
            flash[mod] += size
    static = sum(ram.values())
    heap = RAM_END - RAM - static
    if 'end' in syms:
        static, heap = syms['end'] - RAM, syms.get('__HeapLimit', RAM_END) - syms['end']

    def table(counter, total_of, title):
        print('%s' % title)
        done = set()
        rows = []
        for name, mods in GROUPS:
            ms = mods.split()
            done |= set(ms)
            rows.append((name, sum(counter.get(m, 0) for m in ms)))
        rows.append(('other: SDK, libc, main', sum(n for m, n in counter.items() if m not in done)))
        for name, n in sorted(rows, key=lambda r: -r[1]):
            if n:
                print('  %-36s %8d B %7.1f KB %5.1f %%' % (name, n, n / 1024, 100 * n / total_of))
        return done

    print('RAM 512 KB: static %d B (%.1f KB), heap and pool %d B (%.1f KB) up to the stack of core 0' %
          (static, static / 1024, heap, heap / 1024))
    print('  stacks: core 0 16 KB at the top of the main RAM (__HeapLimit..0x20080000, MSPLIM), core 1 2 KB at the '
          'bottom of scratch X')
    table(ram, 512 * 1024, 'RAM by function (% of 512 KB)')
    fl = sum(flash.values())
    print('flash: %d B (%.1f KB) of 4 MB, %.1f MB free' % (fl, fl / 1024, (FLASH_SIZE - fl) / 1048576))
    table(flash, fl, 'flash by function (% of what is used)')
    if a.modules:
        print('RAM by module')
        for m, n in ram.most_common():
            print('  %8d  %s' % (n, m))
    if a.top:
        print('the biggest pieces of RAM')
        big = sorted((p for p in pieces if RAM <= p[0] < RAM_END and p[2] != '.heap'), key=lambda p: -p[1])
        for addr, size, sec, mod in big[:a.top]:
            print('  %8d  %08X  %-40s %s' % (size, addr, sec[:40], mod))


main()
