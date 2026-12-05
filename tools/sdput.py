"""Copy a file from the PC to the SD card in the DPI-1L (rewritten 2026-10-17 for the firmware 0.2).

    python tools/sdput.py LOCAL_FILE /PATH/ON/SD [--port COM14]     # over USB: the card is lent to the PC
    python tools/sdput.py LOCAL_FILE /PATH/ON/SD --web [--dpi dpi.local] [--password-env DPI_PASSWORD]

Over USB (the default) the console lends the card to the PC ('sd pc'), the file is copied to the drive with the
label SAPI_DPI-1L and the card goes back ('sd sapi', tried again while Windows is still writing). This works for
any file, also /DPI/SECRET.INI with the Wi-Fi password: its content is never printed, here or by the DPI; only
the name and the size are shown. The console port must not be open in another program (Tera Term), and the
emulated disks of SAPI are away for the few seconds the card is on the PC.

--web uploads over Wi-Fi (PUT /api/v1/file, no USB cable), replacing a file that is there. The DPI refuses
SECRET.INI on this way by design; a web password comes from the environment variable, never the command line.
In Git Bash a path that starts with / becomes a Windows path (C:/Program Files/Git/...): MSYS_NO_PATHCONV=1 first.
"""
import argparse
import os
import shutil
import string
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

import serial

LABEL = 'SAPI_DPI-1L'


def console(port, cmd, wait=4.0):
    with serial.Serial(port, 115200, timeout=0.1) as s:
        s.write(b'\r')
        time.sleep(0.3)
        s.reset_input_buffer()
        s.write(cmd.encode() + b'\r')
        out, end = b'', time.time() + wait
        while time.time() < end and not out.rstrip().endswith((b'DPI>', b'DPI#')):
            out += s.read(4096)
    return out.decode('utf-8', 'replace')


def drive_of_card():
    """The drive letter of the volume SAPI_DPI-1L, or None."""
    r = subprocess.run(['powershell', '-NoProfile', '-Command',
                        "(Get-Volume -FileSystemLabel '%s' -ErrorAction SilentlyContinue).DriveLetter" % LABEL],
                       capture_output=True, text=True)
    d = r.stdout.strip()
    return d[0] + ':\\' if d and d[0] in string.ascii_letters else None


def over_usb(local, path, port):
    out = console(port, 'sd pc')
    if 'on the PC' not in out:
        sys.exit('the DPI did not lend the card:\n' + out.strip())
    drive, end = None, time.time() + 20
    while not drive and time.time() < end:
        drive = drive_of_card()
        if not drive:
            time.sleep(0.5)
    try:
        if not drive:
            sys.exit('the card did not show up as a drive in Windows')
        target = os.path.join(drive, path.lstrip('/').replace('/', '\\'))
        os.makedirs(os.path.dirname(target), exist_ok=True)
        shutil.copyfile(local, target)
        print('%s -> %s (%d B)' % (os.path.basename(local), path, os.path.getsize(local)))
    finally:
        for _ in range(10):                             # 'busy' while Windows still writes: again
            time.sleep(3.5)
            if 'with SAPI' in console(port, 'sd sapi'):
                return
        print('the card is still on the PC: take it back with "sd sapi"')


def over_web(local, path, dpi, password_env):
    url = 'http://%s/api/v1/file?path=%s&overwrite=1' % (dpi, urllib.parse.quote(path))
    headers = {'X-DPI': '1'}
    if password_env and os.environ.get(password_env):
        headers['X-Password'] = os.environ[password_env]
    with open(local, 'rb') as f:
        data = f.read()
    req = urllib.request.Request(url, data=data, method='PUT', headers=headers)
    try:
        # the timeout bounds the whole body (sendall): 120 s and 200 KB/s more, the web takes ~840 KB/s
        urllib.request.urlopen(req, timeout=120 + len(data) // (200 * 1024)).read()
    except urllib.error.HTTPError as e:
        sys.exit('the DPI said %d: %s' % (e.code, e.read().decode(errors='replace').strip()))
    print('%s -> %s (%d B, over Wi-Fi)' % (os.path.basename(local), path, len(data)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('local')
    ap.add_argument('path', help='on the SD card, e.g. /DPI/SECRET.INI')
    ap.add_argument('--port', default='COM14')
    ap.add_argument('--web', action='store_true', help='over Wi-Fi instead of the card on USB')
    ap.add_argument('--dpi', default='dpi.local')
    ap.add_argument('--password-env', default='DPI_PASSWORD', help='environment variable with the web password')
    a = ap.parse_args()
    if not os.path.isfile(a.local):
        sys.exit('no file ' + a.local)
    path = '/' + a.path.lstrip('/')
    if a.web:
        over_web(a.local, path, a.dpi, a.password_env)
    else:
        over_usb(a.local, path, a.port)


if __name__ == '__main__':
    main()
