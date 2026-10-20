"""Load firmware into the DPI Pico and optionally reset SAPI with a chosen console.

    python tools/load.py firmware                     # load firmware/build/dpi.elf only (SAPI keeps running)
    python tools/load.py firmware --reset and         # load, then reset SAPI, CP/M console on AND-1V
    python tools/load.py firmware --reset serial      # load, then reset SAPI, CP/M console on COM17 (DSM-1V)
    python tools/load.py archiv/kroky/11_zrd_write    # another project directory with build/*.elf, or an .elf
    python tools/load.py --reset and                  # no load, only the reset
    python tools/load.py --reset serial --show        # ... and print what SAPI wrote on COM17 while booting
    python tools/load.py --reset serial --boot 1      # ... choosing the system in ECMON (0-3, kept in RAM at 003Bh)

Why the wait: when the Pico reappears on USB, Windows' serenum filter on the MOXA port (COM17) probes for a
PnP serial device for about 4 s: DTR on, RTS toggling. DSM-1V channel A then sees DCD active and ECMON, if SAPI
is reset in that window, starts the CP/M console on COM17 instead of AND-1V (docs/mereni.md). So for
'--reset and' the script waits until DCD is inactive again: read as bus master ('bmin 10', bit 5 = 1) when the
firmware has 'bmin', otherwise a fixed wait. For '--reset serial' it keeps COM17 open (DTR on) during the reset.

The reset uses the firmware command 'rtl' when the firmware has it, otherwise PicoROM (/RTL through DKS-1).
Tera Term must not have COM14 or COM17 open.
"""
import argparse
import glob
import os
import re
import subprocess
import sys
import time

import serial

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from dpi_console import at_prompt, start  # noqa: E402

PICOTOOL = os.path.expanduser('~/.pico-sdk/picotool/2.3.1/picotool/picotool.exe')
PICO_SERIAL = 'A2B45BF3FCC5DE2A'
PICOROM = 'E:/SAPI_GIT/PicoROM/picorom.exe'
SERENUM_MAX_S = 6.0         # the probe window ends about 5 s after picotool returns (measured)


def find_elf(arg):
    if arg.endswith('.elf'):
        return arg
    elfs = glob.glob(os.path.join(arg, 'build', '*.elf'))
    if len(elfs) != 1:
        sys.exit('expected one .elf in %s/build, found %d' % (arg, len(elfs)))
    return elfs[0]


def open_console(port, timeout=15.0):
    end = time.time() + timeout
    while True:
        try:
            s = serial.Serial(port, 115200, timeout=0.05)
            time.sleep(0.2)
            return s
        except serial.SerialException:
            if time.time() > end:
                sys.exit('%s did not come up' % port)
            time.sleep(0.1)


def command(s, cmd, timeout=3.0):
    s.reset_input_buffer()
    s.write(cmd.encode() + b'\r')
    buf = b''
    end = time.time() + timeout
    while time.time() < end and not at_prompt(buf):
        buf += s.read(4096)
    return buf.decode(errors='replace')


def dcd_inactive(s):
    m = re.search(r'port 10:\s+([0-9A-F]{2})', command(s, 'bmin 10'))
    return m is not None and (int(m.group(1), 16) & 0x20) != 0


def wait_serenum(s, has_bmin, loaded_at):
    t0 = time.time()
    if has_bmin:
        good = 0
        while good < 3 and time.time() - t0 < 15:     # three inactive reads in a row
            good = good + 1 if dcd_inactive(s) else 0
            time.sleep(0.3)
        print('DCD inactive after %.1f s' % (time.time() - t0))
    elif loaded_at is not None:
        rest = SERENUM_MAX_S - (time.time() - loaded_at)
        if rest > 0:
            print('no bmin in this firmware, waiting %.1f s for the serenum probe to end' % rest)
            time.sleep(rest)


def reset(s, has_rtl):
    if has_rtl:
        command(s, 'rtl')
    else:
        subprocess.run([PICOROM, 'reset', 'SAPI_P28-01', 'low'], capture_output=True)
        time.sleep(0.3)
        subprocess.run([PICOROM, 'reset', 'SAPI_P28-01', 'z'], capture_output=True)


def top_port(s):
    rates = re.findall(r'^\s+([0-9A-F]{2})\s+(\d+)\s+\d+', command(s, 'stats'), re.M)
    if not rates:
        return None
    port, n = max(rates, key=lambda r: int(r[1]))
    if port == '01' and int(n) > 30000:     # ECMON menu polls the keyboard about 60000x/s, CP/M about 12900x/s
        return 'menu'
    return port


def flush_first(port):
    """Before new firmware: the changed RPD-1 tracks and RAM disk blocks to the SD card, and the state of the cards
    to /DPI/WARM.BIN (common/warm.c: the boot ROM in BOOTSEL mode overwrites the RAM copy). Skipped when the console
    is not there."""
    try:
        s = serial.Serial(port, 115200, timeout=0.05)
    except serial.SerialException:
        return
    with s:
        time.sleep(0.2)
        command(s, 'dpi keep', timeout=8.0)            # also /DPI/WARM.BIN: BOOTSEL overwrites the RAM copy


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('step', nargs='?', help='project directory (firmware) or .elf; omit to only reset')
    ap.add_argument('--reset', choices=['none', 'and', 'serial'], default='none')
    ap.add_argument('--show', action='store_true', help="with '--reset serial': print the boot text of COM17")
    ap.add_argument('--boot', choices='0123', help="with '--reset serial': ECMON system 0-3 (1 = RPD-1, 3 = HDD)")
    ap.add_argument('--port', default='COM14')
    ap.add_argument('--com', default='COM17', help='DSM-1V channel A')
    ap.add_argument('--baud', type=int, default=115200, help='the DSM-1V line: channel A (COM17) runs at 115200 Bd since 2026-10-19; 9600 for the emulated DSM-1')
    ap.add_argument('--rtscts', action='store_true', help='RTS/CTS flow control on the PC side')
    a = ap.parse_args()

    loaded_at = None
    if a.step:
        elf = find_elf(a.step)
        flush_first(a.port)
        r = subprocess.run([PICOTOOL, 'load', '-x', elf, '--ser', PICO_SERIAL, '-f'], capture_output=True, text=True)
        if r.returncode != 0:
            sys.exit('picotool failed:\n' + r.stdout[-500:] + r.stderr[-500:])
        loaded_at = time.time()
        print('loaded %s' % elf)
    if a.reset == 'none':
        return

    s = open_console(a.port)
    if start(s):                        # the console of 2026-10-16 (DPI#): has all of them, as old names too
        has_rtl = has_bmin = has_stats = True
    else:
        help_text = command(s, 'help')
        # help lists commands as "  rtl   reset SAPI ..." or in a summary line "  pins, stats, rtl   as before"
        has_rtl, has_bmin, has_stats = (re.search(r'\b%s\b' % c, help_text) is not None
                                        for c in ('rtl', 'bmin', 'stats'))

    if a.reset == 'and':
        wait_serenum(s, has_bmin, loaded_at)
        reset(s, has_rtl)
        time.sleep(3.5)
        top = top_port(s) if has_stats else None
        print('SAPI reset, console: %s' % {'01': 'AND-1V (OK)', '11': 'COM17 (NOT what we wanted)',
                                            'menu': 'ECMON MENU, no CP/M (choose 3, see tools/rom.py)'}.get(top, top or '?'))
    else:
        with serial.Serial(a.com, a.baud, timeout=0.5, rtscts=a.rtscts) as c:    # open = DTR on = DCD active
            time.sleep(0.2)
            reset(s, has_rtl)
            boot = b''
            if a.boot:
                # ECMON looks for a key for 1.3-3 s after its header and takes it as the choice: send the digit
                # until it boots (a digit too many only makes CP/M answer '1?')
                end = time.time() + 4.0
                while time.time() < end and b'CP/M' not in boot:
                    c.write(a.boot.encode())
                    time.sleep(0.3)
                    boot += c.read(c.in_waiting)
            time.sleep(8.0 if a.show else 3.5)
            boot += c.read(c.in_waiting)
            if a.show:
                print(boot.decode('latin-1').replace('\r', ''))
            c.write(b'\r')
            time.sleep(1.0)
            answer = c.read(200).decode(errors='replace')
        print('SAPI reset, CP/M on %s: %s' % (a.com, 'prompt A> OK' if 'A>' in answer else repr(answer)))
    s.close()


if __name__ == '__main__':
    main()
