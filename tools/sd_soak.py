"""SD card soak test with the real workload: XMODEM transfers to the CP/M disk A: (the emulated RAM disk, COM18)
again and again, the SD state checked after each one (`sd`, `zrd` on the console COM14).

    python tools/sd_soak.py FILE [--rounds 10] [--name SOAK.COM]

Needs CP/M on COM18 (tools/load.py --reset serial --boot 3). Each round: ERA, XMODEM, STAT; stops at the first
SD error and prints the state.
"""
import argparse
import re
import subprocess
import sys
import time

ap = argparse.ArgumentParser()
ap.add_argument('file')
ap.add_argument('--rounds', type=int, default=10)
ap.add_argument('--name', default='SOAK.COM')
a = ap.parse_args()
py = sys.executable
env = {'PYTHONIOENCODING': 'utf-8'}


def run(args, timeout=300):
    import os
    e = dict(os.environ, **env)
    return subprocess.run([py] + args, capture_output=True, text=True, timeout=timeout, env=e).stdout


t0 = time.time()
for r in range(1, a.rounds + 1):
    run(['tools/cpm_run.py', '--port', 'COM18', 'ERA ' + a.name])
    x = run(['tools/xmodem_send.py', a.file, a.name, '--port', 'COM18'], timeout=600)
    st = run(['tools/cpm_run.py', '--port', 'COM18', 'STAT ' + a.name])
    sd = run(['tools/dpi_console.py', '--port', 'COM14', 'sd', 'zrd'])
    # 'sd' since 2026-10-16: "errors     none" or "errors     3, 2 recovery attempts, 2 recovered"
    m = re.search(r'errors\s+(?:none|(\d+), (\d+) recovery attempts, (\d+) recovered)', sd)
    res = tuple(g or '0' for g in m.groups()) if m else None
    recs = re.search(r'(\d+)\s+\d+K\s+\d+\s+R/W A:' + re.escape(a.name.split('.')[0]), st)
    print(f'{time.time() - t0:6.0f} s  round {r}: xmodem {"ok" if "bytes" in x else "FAILED"}, '
          f'{recs.group(1) if recs else "?"} records, SD {res if res else "?"}', flush=True)
    if not res or res[0] != '0' or 'bytes' not in x:
        print(sd)
        break
run(['tools/cpm_run.py', '--port', 'COM18', 'ERA ' + a.name])
