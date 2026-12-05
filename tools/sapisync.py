"""Sets SAPIemu up like the real SAPI with the DPI, and runs one CP/M program on both (docs/funkce/sapisync.md).

    python tools/sapisync.py config [--images] [--zrmd] [--force] [--start]
    python tools/sapisync.py run PROG.COM [ARGS ...] [--wait S] [--until TEXT] [--hw-only | --emu-only] [--png]
    python tools/sapisync.py screens [--png]

config   Reads DPI.INI, the cards and the disks of the DPI and writes work/sapisync/<name>/<name>.sapi: the cards of
         the profile (tools/sapisync/rack_v.sapi: CPU card, ROM, jumpers, slots) that DPI.INI [bench] names, and the
         cards the DPI emulates, with the images they have in. Then it loads the machine into a running SAPIemu (its
         MCP server), or starts the GUI with it (--start).
           --images  download the images the cards of the DPI have in (later only those that changed)
           --zrmd    also the content of the real ZRD-1V / ZRMD-1 (ramdisk save on the DPI, about 9 s, then 4 MB)
           --force   download even what did not change
run      Puts the program on the SD card of the DPI and runs it as from A> (DPI-1: bus run), and the same in SAPIemu
         (into 0100h, the FCBs and the command line as the CCP leaves them, return to the warm boot). Then both
         screens side by side. CP/M must wait at A> on both; SAPIemu at the menu of ECMON gets --boot first.
           --wait S      how long the program runs before the screens are compared (default 3 s)
           --until TEXT  until TEXT is on both screens (at most --wait, then default 30 s)
screens  Both screens side by side, the rows that differ marked with *.

Common options: --dpi HOST (default dpi1.local, env DPI_HOST), --password (env DPI_PASSWORD, when SECRET.INI sets
[web] password), --emu-port N (MCP of SAPIemu, default 8580), --sapiemu DIR (default E:/SAPI_GIT/SAPIemu-release, env
SAPIEMU), --profile FILE, --rom FILE (a 2 KB or 8 KB image instead of the profile's), --name NAME (default the host
name of the DPI), --boot N (the choice typed when SAPIemu shows the menu of ECMON, default 3).
"""
import argparse
import base64
import json
import os
import re
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
PROFILE = os.path.join(HERE, 'sapisync', 'rack_v.sapi')
SAPIEMU = os.environ.get('SAPIEMU', 'E:/SAPI_GIT/SAPIemu-release')
CURSOR = ' ▒█_'                # the cursor SAPIemu draws at the end of a row (the AND-1V of SAPI not)
PROMPT = re.compile(r'^[A-P]>$')  # the CCP waits for a command


def fail(msg):
    sys.exit('sapisync: ' + msg)


def port_of(s):
    """28h, 0x28 or 40 (decimal) -> int"""
    s = s.strip().lower()
    if s.endswith('h'):
        return int(s[:-1], 16)
    return int(s, 16) if s.startswith('0x') else int(s)


def hexport(n):
    return '%02Xh' % n


def fwd(path):
    return os.path.abspath(path).replace('\\', '/')


def load_jsonc(path):
    """JSON with // comments (the .sapi files of SAPIemu)"""
    t, out, i, quoted = open(path, encoding='utf-8').read(), [], 0, False
    while i < len(t):
        c = t[i]
        if quoted:
            out.append(c)
            if c == '\\':
                out.append(t[i + 1])
                i += 1
            elif c == '"':
                quoted = False
        elif c == '"':
            quoted = True
            out.append(c)
        elif t.startswith('//', i):
            j = t.find('\n', i)
            i = len(t) if j < 0 else j
            continue
        else:
            out.append(c)
        i += 1
    return json.loads(''.join(out))


def parse_ini(text):
    """{section: {key: value}}, sections and keys in lower case, comments (; after a space) dropped"""
    ini, sec = {}, None
    for line in text.splitlines():
        s = line.strip()
        if not s or s[0] in ';#':
            continue
        if s.startswith('['):
            sec = s[1:s.index(']')].strip().lower()
            ini.setdefault(sec, {})
        elif '=' in s and sec is not None:
            k, v = s.split('=', 1)
            ini[sec][k.strip().lower()] = re.split(r'\s;', v)[0].strip()
    return ini


# ---- the DPI: web API and MCP (firmware/web_api.c, firmware/mcp.c)

class Dpi:
    def __init__(self, host, password=None):
        self.host, self.password, self.rid = host, password, 0

    def _open(self, path, data=None, method=None, timeout=60):
        h = {'X-DPI': '1'}
        if self.password:
            h['X-Password'] = self.password
        r = urllib.request.Request('http://%s%s' % (self.host, path), data=data, method=method, headers=h)
        try:
            return urllib.request.urlopen(r, timeout=timeout)
        except urllib.error.HTTPError as e:
            fail('DPI %s: %s %s' % (path, e.code, e.read().decode('utf-8', 'replace').strip()[:200]))
        except OSError as e:
            fail('DPI %s does not answer (%s)' % (self.host, e))

    def json(self, path):
        return json.loads(self._open(path).read())

    def text(self, path):
        return self._open(path).read().decode('utf-8', 'replace')

    def cmd(self, line):
        """one line of the console, its answer"""
        return self._open('/api/v1/cmd?expert=1', line.encode(), 'POST').read().decode('utf-8', 'replace')

    def view(self, cmd):
        return self.json('/api/v1/view?cmd=' + cmd)

    def files(self, d):
        return {x['n']: x for x in self.json('/api/v1/files?dir=' + urllib.parse.quote(d))['files']}

    def mkdir(self, path):
        h = {'X-DPI': '1'}
        if self.password:
            h['X-Password'] = self.password
        r = urllib.request.Request('http://%s/api/v1/mkdir?path=%s' % (self.host, urllib.parse.quote(path)), b'',
                                   method='POST', headers=h)
        try:
            urllib.request.urlopen(r, timeout=30).read()
        except urllib.error.HTTPError:
            pass                                # it is there already

    def upload(self, path, data):
        # the timeout bounds the whole body (sendall): 120 s and 200 KB/s more, the web takes ~840 KB/s
        self._open('/api/v1/file?overwrite=1&path=' + urllib.parse.quote(path), data, 'PUT',
                   120 + len(data) // (200 * 1024)).read()

    def download(self, path, local, size):
        tmp = local + '.part'
        r = self._open('/api/v1/file?path=' + urllib.parse.quote(path), timeout=120)
        n, t0, shown = 0, time.time(), 0
        with open(tmp, 'wb') as f:
            while True:
                b = r.read(65536)
                if not b:
                    break
                f.write(b)
                n += len(b)
                if size > 4 << 20 and n - shown >= 4 << 20:
                    shown = n
                    print('\r    %s: %d / %d MB' % (path, n >> 20, size >> 20), end='', flush=True)
        if shown:
            print()
        if n != size:
            os.remove(tmp)
            fail('%s: %d B came instead of %d B' % (path, n, size))
        os.replace(tmp, local)
        return time.time() - t0

    def tool(self, name, **args):
        """(ok, text) of a tool of the MCP server of the DPI"""
        self.rid += 1
        body = json.dumps({'jsonrpc': '2.0', 'id': self.rid, 'method': 'tools/call',
                           'params': {'name': name, 'arguments': args}}).encode()
        h = {'Content-Type': 'application/json'}
        if self.password:
            h['Authorization'] = 'Bearer ' + self.password
        r = urllib.request.Request('http://%s/mcp' % self.host, body, method='POST', headers=h)
        try:
            d = json.loads(urllib.request.urlopen(r, timeout=60).read())
        except OSError as e:
            fail('MCP of the DPI: %s' % e)
        if 'error' in d:
            return False, d['error']['message']
        return not d['result'].get('isError'), ''.join(c.get('text', '') for c in d['result']['content'])

    def screen(self):
        ok, t = self.tool('screen', rows=20)
        if not ok:
            fail('the screen of SAPI: ' + t.strip())
        return t.split('\n')[:20]


# ---- SAPIemu: its MCP server (sapiemu.exe or sapiemu-cli --mcp), as SAPIemu tools/hwbench/emu_run.py

class Emu:
    def __init__(self, port):
        self.url, self.sid, self.nid = 'http://127.0.0.1:%d/mcp' % port, None, 0

    def rpc(self, method, params=None, timeout=600):
        self.nid += 1
        body = json.dumps({'jsonrpc': '2.0', 'id': self.nid, 'method': method, 'params': params or {}}).encode()
        req = urllib.request.Request(self.url, body, {'Content-Type': 'application/json',
                                                      'Accept': 'application/json, text/event-stream'})
        if self.sid:
            req.add_header('Mcp-Session-Id', self.sid)
        with urllib.request.urlopen(req, timeout=timeout) as r:
            self.sid = r.headers.get('Mcp-Session-Id') or self.sid
            t = r.read().decode('utf-8')
        if 'data:' in t:
            t = [l[5:] for l in t.splitlines() if l.startswith('data:')][-1]
        return json.loads(t)

    def alive(self):
        try:
            self.rpc('initialize', {'protocolVersion': '2025-03-26', 'capabilities': {},
                                    'clientInfo': {'name': 'sapisync', 'version': '1'}}, timeout=3)
            return True
        except OSError:
            return False

    def tool(self, name, **a):
        res = self.rpc('tools/call', {'name': name, 'arguments': a}).get('result', {})
        if res.get('isError'):
            fail('SAPIemu %s: %s' % (name, ''.join(c.get('text', '') for c in res.get('content', [])).strip()))
        return res.get('content', [])

    def text(self, name, **a):
        return ''.join(c.get('text', '') for c in self.tool(name, **a))

    def screen(self):
        return self.text('screen_text').split('\n')[:20]


def start_gui(emu, machine, port, sapiemu):
    exe = os.path.join(sapiemu, 'sapiemu.exe')
    if not os.path.exists(exe):
        fail('no ' + exe + ' (--sapiemu)')
    flags = getattr(subprocess, 'DETACHED_PROCESS', 0) | getattr(subprocess, 'CREATE_NEW_PROCESS_GROUP', 0)
    subprocess.Popen([exe, '--machine', machine, '--mcp-port', str(port)], cwd=sapiemu, creationflags=flags,
                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    for _ in range(100):
        if emu.alive():
            return
        time.sleep(0.2)
    fail('SAPIemu started, but its MCP server on port %d does not answer' % port)


# ---- images: copies of the files of the DPI in work/sapisync/<name>/ (sapisync.json: what they were when copied)

class Media:
    def __init__(self, dpi, out, fetch, force, notes):
        self.dpi, self.out, self.fetch, self.force, self.notes = dpi, out, fetch, force, notes
        self.state_path = os.path.join(out, 'sapisync.json')
        self.state = json.load(open(self.state_path)) if os.path.exists(self.state_path) else {}
        self.dirs = {}

    def entry(self, remote):
        d, n = remote.rsplit('/', 1)
        d = d or '/'
        if d not in self.dirs:
            try:
                self.dirs[d] = self.dpi.files(d)
            except SystemExit:
                self.dirs[d] = {}
        files = self.dirs[d]
        return files.get(n) or next((v for k, v in files.items() if k.lower() == n.lower()), None)

    def get(self, remote, rel, force=False, always=False):
        """path of the copy of a file of the DPI (downloaded when asked and changed, a small one always = when it
        changed); None without a copy"""
        local = os.path.join(self.out, rel)
        e = self.entry(remote)
        if e is None:
            self.notes.append('%s is not on the SD card of the DPI' % remote)
            return None
        st = self.state.get(rel)
        have = os.path.exists(local)
        same = bool(have and st and st['remote'] == remote and st['size'] == e['s'] and st['t'] == e['t']
                    and os.path.getsize(local) == e['s'] and int(os.path.getmtime(local)) == st['mtime'])
        if (self.fetch or always) and (self.force or force or not same):
            os.makedirs(os.path.dirname(local), exist_ok=True)
            secs = self.dpi.download(remote, local, e['s'])
            print('  %s -> %s (%d KB, %.1f s)' % (remote, rel.replace('\\', '/'), e['s'] >> 10, secs))
            self.state[rel] = {'remote': remote, 'size': e['s'], 't': e['t'], 'mtime': int(os.path.getmtime(local))}
            json.dump(self.state, open(self.state_path, 'w'), indent=1)
        elif not have:
            self.notes.append('%s: no copy yet, the drive stays empty (config --images)' % remote)
            return None
        elif not same:
            self.notes.append('%s: the copy is not the same as on the DPI (changed there or in SAPIemu), '
                              'config --images downloads it again' % remote)
        return fwd(local)


def save_real_ramdisk(dpi, media, name, port):
    """the content of the real ZRD-1V / ZRMD-1: ramdisk save on the DPI as bus master, then download it"""
    remote = '/SAPISYNC/%s%02X.BIN' % (name.split('-')[0], port)
    dpi.mkdir('/SAPISYNC')
    print('  %s: ramdisk save %s (the DPI reads the card as bus master)' % (name, remote))
    t = dpi.cmd('ramdisk save ' + remote.lstrip('/')).strip()
    if re.search(r'^(usage|unknown|no |cannot|error|a job is running)|failed', t, re.I | re.M):
        fail('ramdisk save: ' + t)
    for _ in range(240):
        time.sleep(1)
        block = next((b for b in dpi.view('ramdisk') if 'real card' in b.get('info', '')), None)
        lines = {l['l']: l['v'] for l in (block or {}).get('lines', [])}
        if lines.get('job', 'none') != 'none':
            continue
        last = lines.get('last job', '')
        if remote.split('/')[-1] not in last.upper() or re.search('stopped|failed', last):
            fail('ramdisk save: ' + (last or 'the job did not run'))
        break
    else:
        fail('ramdisk save did not end in 4 minutes')
    media.dirs.pop('/SAPISYNC', None)
    return media.get(remote, os.path.join('ramdisk', remote.split('/')[-1]), force=True)


# ---- the machine

def bench_cards(ini):
    """{NAME: first port or None} of DPI.INI [bench]"""
    b, names = ini.get('bench', {}), {}
    for key in ('ports', 'write', 'other'):
        for item in b.get(key, '').split(','):
            name, _, rng = item.strip().partition(':')
            if name:                            # the ports of [bench] are hex without the h (60-63)
                names.setdefault(name.strip().upper(), int(rng.split('-')[0].rstrip('hH'), 16) if rng else None)
    return names


def pmd32_state(dpi):
    """where the PMD32-SD unit is and what it has in now: (card, folder, [4 names or None])"""
    for b in dpi.view('disk'):
        if b.get('name') != 'PMD32-SD':
            continue
        lines = {l['l']: l['v'] for l in b.get('lines', [])}
        drives = []
        for d in 'ABCD':
            v = lines.get('drive ' + d, 'empty')
            drives.append(None if v.startswith('empty') else v.split(',')[0].strip())
        card = 'IDE-1' if 'IDE-1' in b.get('info', '') else 'DPP-1'
        return card, lines.get('folder', '/PMD32'), drives
    return None, None, [None] * 4


def build_machine(args, dpi, out, notes):
    ini = parse_ini(dpi.text('/api/v1/file?path=/DPI/DPI.INI'))
    status = dpi.json('/api/v1/status')
    profile = load_jsonc(args.profile)
    media = Media(dpi, out, args.images or args.zrmd, args.force, notes)
    off = {o['section'] for o in status.get('off', [])}

    def on(sec):
        return sec in ini and ini[sec].get('enable', '1') != '0' and sec not in off

    # the real cards: the CPU card always, the others when [bench] names them
    bench, real, taken = bench_cards(ini), [], set()
    for c in profile['cards']:
        t = c['type'].upper()
        if t in taken or not (c['type'].startswith('JPR') or t in bench):
            continue
        c, taken = dict(c), taken | {t}
        if bench.get(t) is not None and t in ('ZRD-1V', 'ZRMD-1', 'MPH-1V'):
            c['base'] = hexport(bench[t])
        if t in ('ZRD-1V', 'ZRMD-1'):
            local = None
            if args.zrmd:
                local = save_real_ramdisk(dpi, media, t, bench.get(t) or 0x60)
            else:
                old = os.path.join(out, 'ramdisk', '%s%02X.BIN' % (t.split('-')[0], bench.get(t) or 0x60))
                if os.path.exists(old):
                    local = fwd(old)
                    notes.append('%s: its content from the copy of %s (config --zrmd: a new one)' % (
                        t, time.strftime('%Y-%m-%d %H:%M', time.localtime(os.path.getmtime(old)))))
                else:
                    notes.append('%s: content %s from SAPIemu, not from the card (config --zrmd)' % (t, c['image']))
            if local:
                c['image'], c['mode'] = local, 'nosave'
        real.append(c)
    for n in bench:
        if n not in taken:
            notes.append('[bench] %s is not in the profile %s: left out' % (n, os.path.basename(args.profile)))
    jpr = next((c for c in real if c['type'].startswith('JPR')), None)
    if jpr and (args.rom or jpr.get('rom')):
        rom = args.rom or jpr['rom']
        path = rom if os.path.isabs(rom) else os.path.join(args.sapiemu, rom)
        data = open(path, 'rb').read()
        if len(data) < 8192 and 8192 % len(data) == 0:   # the PicoROM serves a 2 KB image over the whole 28C64
            os.makedirs(out, exist_ok=True)
            path = os.path.join(out, 'rom_8k.bin')
            open(path, 'wb').write(data * (8192 // len(data)))
        jpr['rom'] = fwd(path)

    # the cards the DPI emulates
    emu = []
    pmd_card, pmd_folder, pmd_drives = pmd32_state(dpi)

    def pmd32sd():
        folder = pmd_folder.rstrip('/')
        if not media.get(folder + '/images.cfg', os.path.join('pmd32', 'images.cfg'), always=True):
            notes.append('PMD32-SD: no images.cfg in %s, SAPIemu does not know the geometry of the images' % folder)
        drives = []
        for n in pmd_drives:
            drives.append(n if n and media.get(folder + '/' + n, os.path.join('pmd32', n)) else None)
        return {'sd_card': fwd(os.path.join(out, 'pmd32')), 'drives': drives, 'card_locked': False, 'startup_ms': 0}

    if on('card.dpp'):
        s = ini['card.dpp']
        c = {'type': 'DPP-1', 'base': hexport(port_of(s.get('base', '28h'))),
             'pmd_channel': int(s.get('pmd_channel', 2))}
        if pmd_card == 'DPP-1':
            c['pmd32sd'] = pmd32sd()
        emu.append(c)
    if on('card.ide'):
        s = ini['card.ide']
        c = {'type': 'IDE-1', 'ide_base': hexport(port_of(s.get('ide_base', '58h'))),
             'pmd_base': hexport(port_of(s.get('pmd_base', '5Ch')))}
        img = s.get('image') and media.get(s['image'], os.path.join('ide', s['image'].split('/')[-1]))
        if img:
            ro = s.get('readonly', '0').lower() in ('1', 'yes', 'true', 'on')
            c['ide'] = {'image': img, 'create_mb': 0, 'readonly': ro}
        if pmd_card == 'IDE-1':
            c['pmd32sd'] = pmd32sd()
        emu.append(c)
    if on('card.dsm'):
        s = ini['card.dsm']
        if s.get('type', 'DSM-1V').upper() == 'DSM-1':
            emu.append({'type': 'DSM-1', 'base': hexport(port_of(s.get('base', '10h'))),
                        'baud': int(s.get('baud', 9600)), 'connected': False})
            if s.get('tape'):
                notes.append('DSM-1: the tape %s is .DTP, SAPIemu wants WAV (tools/tape.py dtp2wav)' % s['tape'])
        else:
            ch = lambda base, baud: {'enabled': True, 'base': hexport(port_of(base)), 'baud': int(baud),
                                     'connected': False}
            c = {'type': 'DSM-1V', 'a': ch(s.get('base', '10h'), s.get('baud', 115200))}
            c['b'] = ch(s['base_b'], s.get('baud_b', 115200)) if s.get('base_b') else {'enabled': False}
            emu.append(c)
    if on('card.zrd'):
        s = ini['card.zrd']
        t = s.get('type', 'ZRD-1V').upper()
        c = {'type': t, 'base': hexport(port_of(s.get('base', '60h'))), 'mode': 'nosave'}
        img = s.get('image') and media.get(s['image'], os.path.join('ramdisk', s['image'].split('/')[-1]))
        if img:
            c['image'] = img
        emu.append(c)
    if on('card.rtc'):
        zrmd = next((c for c in real + emu if c['type'] == 'ZRMD-1'), None)
        if zrmd:
            zrmd['rtc'] = True
        else:
            notes.append('RTC-72421 at %s: SAPIemu has the 72421 only on the ZRMD-1, left out'
                         % ini['card.rtc'].get('base', '70h'))
    if on('card.rpd'):
        s = ini['card.rpd']
        c = {'type': 'RPD-1'}
        for d in 'ab':
            n = s.get('drive_' + d)
            img = n and media.get(s.get('folder', '/RPD').rstrip('/') + '/' + n, os.path.join('rpd', n))
            if img:
                c['drive_' + d] = {'image': img, 'write_protect': s.get('wp_' + d, '0') == '1'}
        emu.append(c)
    if on('card.rmd'):
        s = ini['card.rmd']
        if port_of(s.get('base', '40h')) != 0x40:
            notes.append('RMD-1 at %s: SAPIemu decodes the RMD-1 by its PROM at 40h, left out' % s['base'])
        else:
            c = {'type': 'RMD-1', 'size_kb': int(s.get('size', 1024))}
            img = s.get('image') and media.get(s['image'], os.path.join('rmd', s['image'].split('/')[-1]))
            if img:
                c['image'] = img
            emu.append(c)
    if on('card.rtc1'):
        emu.append({'type': 'RTC-1', 'base': hexport(port_of(ini['card.rtc1'].get('base', 'A0h')))})
    if on('card.dsp'):
        emu.append({'type': 'DSP-1'})
        notes.append('DSP-1: the jumpers of SAPIemu by default, check its ports against the DPI')
    for sec in ('card.fdc', 'card.mfc', 'card.ram1v'):
        if on(sec):
            notes.append('[%s]: sapisync does not set it up yet, left out' % sec)
    if ini.get('repo', {}).get('enable', '1') != '0':
        relay = ini.get('net', {}).get('relay', 'api.mzpico.com:80')
        host, _, rport = relay.partition(':')
        sd = os.path.join(out, 'sd')
        os.makedirs(sd, exist_ok=True)
        emu.append({'type': 'DPI-1L', 'base': hexport(port_of(ini['repo'].get('port', 'B0h'))),
                    'net': {'transport': ini.get('net', {}).get('transport', 'ws'), 'host': host,
                            'port': int(rport or 80)},
                    'sd': {'folder': fwd(sd)}})
        if status.get('board') != 'DPI-1L':
            notes.append('the %s is a DPI-1L in SAPIemu: only the Repository API and NET, its SD card is %s'
                         % (status.get('board'), fwd(sd)))

    # the slots: the real cards where the profile has them, the emulated ones in the free slots
    bus = dict(profile.get('bus', {'type': 'ARB-1C-8', 'jp3': '2-3'}))
    slots = 14 if bus.get('type') == 'ARB-1C' else 8
    if len(real) + len(emu) > slots:
        bus['type'], slots = 'ARB-1C', 14
        notes.append('%d cards: the ARB-1C with 14 positions instead of 8' % (len(real) + len(emu)))
    free = [s for s in range(1, slots + 1) if s not in {c['slot'] for c in real}]
    for c in emu:
        c['slot'] = free.pop(0)
    cards = [dict([('slot', c['slot'])] + [(k, v) for k, v in c.items() if k != 'slot'])
             for c in sorted(real + emu, key=lambda c: c['slot'])]
    now = time.strftime('%Y-%m-%d %H:%M')
    return {
        'name': 'SAPI-1 like %s (%s)' % (status.get('wifi', {}).get('host', args.dpi), now),
        'description': 'sapisync from the %s %s (firmware %s) on %s: the real cards of %s, the cards the DPI '
                       'emulates from DPI.INI. Real: %s. Emulated by the DPI: %s.' % (
                           status.get('board'), args.dpi, status.get('fw'), now, os.path.basename(args.profile),
                           ', '.join(c['type'] for c in real), ', '.join(c['type'] for c in emu)),
        'bus': bus,
        'cards': cards,
    }, status


def write_sapi(machine, path):
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write('// SAPI-1 machine description written by SAPI_DPI-firmware tools/sapisync.py from a real SAPI\n'
                '// with a DPI (docs/funkce/sapisync.md). sapisync config writes it again: copy it to change it.\n')
        f.write(json.dumps(machine, indent=4, ensure_ascii=False) + '\n')


def summary(c):
    """a card in one line: ports and media"""
    s = ['%s %s' % (k, c[k]) for k in ('base', 'ide_base', 'pmd_base') if k in c]
    s += ['%s %s %s Bd' % (ch.upper(), c[ch]['base'], c[ch]['baud']) for ch in 'ab' if c.get(ch, {}).get('enabled')]
    if 'pmd32sd' in c:
        drives = ', '.join(d or '-' for d in c['pmd32sd']['drives'])
        s.append('PMD32-SD (channel %s) %s' % (c.get('pmd_channel', '-'), drives))
    if 'ide' in c:
        s.append('IDE ' + c['ide']['image'].split('/')[-1])
    for k in ('image', 'rom'):
        if k in c:
            s.append('%s %s' % (k, c[k].split('/')[-1]))
    return ', '.join(s)


def c_config(args):
    dpi = Dpi(args.dpi, args.password)
    name = args.name or dpi.json('/api/v1/status').get('wifi', {}).get('host') or 'dpi'
    out = os.path.join(ROOT, 'work', 'sapisync', name)
    os.makedirs(out, exist_ok=True)
    notes = []
    machine, status = build_machine(args, dpi, out, notes)
    path = os.path.join(out, name + '.sapi')
    write_sapi(machine, path)
    print('%s %s (%s, fw %s) -> %s' % (status.get('board'), args.dpi, name, status.get('fw'), fwd(path)))
    for c in machine['cards']:
        print('  X%-2d %-8s %s' % (c['slot'], c['type'], summary(c)))
    for n in notes:
        print('  ! ' + n)
    emu = Emu(args.emu_port)
    if emu.alive():
        emu.tool('load_machine', path=fwd(path))
        print('SAPIemu (MCP %d): the machine loaded and on' % args.emu_port)
    elif args.start:
        start_gui(emu, fwd(path), args.emu_port, args.sapiemu)
        print('SAPIemu started with the machine (MCP %d)' % args.emu_port)
    else:
        print('SAPIemu does not run (MCP %d): open the machine in it, or sapisync config --start' % args.emu_port)


# ---- run: one program on both

def fcb(word):
    """an FCB of CP/M from a word of the command line, as the CCP (and firmware/sapimem.c fcb_fill) fills it"""
    f = bytearray(b' ' * 12)
    f[0] = 0
    if len(word) > 1 and word[1] == ':':
        f[0] = ord(word[0].upper()) - ord('A') + 1
        word = word[2:]
    name, _, typ = word.partition('.')
    for part, i, end in ((name, 1, 9), (typ.split('.')[0], 9, 12)):
        for ch in part:
            if ch == '*':
                while i < end:
                    f[i] = ord('?')
                    i += 1
            elif i < end:
                f[i] = ord(ch.upper())
                i += 1
    return f


def low_page(args):
    """005Ch-00FFh as the CCP leaves it: FCB 1, FCB 2 and the command line"""
    page = bytearray(0x100 - 0x5C)
    page[0:12] = fcb(args[0] if args else '')
    page[0x10:0x1C] = fcb(args[1] if len(args) > 1 else '')
    tail = ''.join(' ' + a.upper() for a in args)[:126].encode('ascii', 'replace')
    page[0x80 - 0x5C] = len(tail)
    page[0x81 - 0x5C:0x81 - 0x5C + len(tail)] = tail
    return page


def at_prompt(rows):
    last = next((r for r in reversed(rows) if r.strip()), '')
    return bool(PROMPT.match(last.strip().rstrip(CURSOR)))


def emu_to_prompt(emu, boot):
    rows = emu.screen()
    if at_prompt(rows):
        return
    print('SAPIemu does not wait at A> (the menu of ECMON after power on): choice %s' % boot)
    emu.text('type_text', text=str(boot), run_ms=0)
    for _ in range(60):
        time.sleep(0.5)
        rows = emu.screen()
        if at_prompt(rows):
            return
    fail('SAPIemu does not wait at A>:\n' + '\n'.join(r for r in rows if r.strip()))


def emu_run(emu, prog, args):
    """the program into the memory of SAPIemu and started as the CCP starts it (the DPI-1 does the same by NMI)"""
    emu.tool('pause')
    z = bytes.fromhex(re.sub(r'[^0-9A-Fa-f]', '', emu.text('read_memory', address='0000', length=8, format='hex')))
    bdos = z[6] | z[7] << 8
    if z[0] != 0xC3 or z[5] != 0xC3 or bdos < 0x1000:
        emu.tool('resume')
        fail('SAPIemu: no CP/M in the memory (0000h, 0005h are not JP)')
    size = os.path.getsize(prog)
    if 0x100 + size > bdos - 6 - 0x800:
        emu.tool('resume')
        fail('the program reaches the CCP')
    emu.tool('write_memory', address='005C', data=low_page(args).hex(' '))
    emu.tool('load_binary', path=fwd(prog), address='0100')
    sp = bdos - 2                                   # LD SP,(0006h), PUSH 0: RET goes to the warm boot
    emu.tool('write_memory', address='%04X' % sp, data='00 00')
    emu.tool('set_registers', sp='%04X' % sp, pc='0100')
    emu.tool('resume')


def show_screens(hw, em):
    w = 64
    print('%-*s   %s' % (w, '--- SAPI (DPI) ' + '-' * (w - 15), '--- SAPIemu ' + '-' * (w - 12)))
    differ = 0
    for i in range(max(len(hw or []), len(em or []), 1)):
        a = hw[i] if hw and i < len(hw) else ''
        b = em[i] if em and i < len(em) else ''
        same = a.rstrip(CURSOR) == b.rstrip(CURSOR)    # SAPIemu draws the cursor, the AND-1V of SAPI not
        mark = ' ' if same or hw is None or em is None else '*'
        differ += mark == '*'
        print('%-*s %s %s' % (w, a[:w], mark, b[:w]))
    if hw is not None and em is not None:
        print('the screens are the same' if not differ else '%d rows differ (*)' % differ)


def emu_png(emu, path):
    for c in emu.tool('screenshot', scale=2):
        if c.get('type') == 'image':
            open(path, 'wb').write(base64.b64decode(c['data']))
            print('SAPIemu screenshot: ' + fwd(path))


def c_run(args):
    prog = args.program
    if not os.path.isfile(prog):
        fail('no ' + prog)
    name = os.path.basename(prog).upper()
    dpi = None if args.emu_only else Dpi(args.dpi, args.password)
    emu = None if args.hw_only else Emu(args.emu_port)
    if emu and not emu.alive():
        fail('SAPIemu does not run (MCP %d): sapisync config --start' % args.emu_port)
    if dpi:
        st = dpi.json('/api/v1/status')
        if st.get('board') != 'DPI-1':
            fail('%s: run needs the DPI-1 (bus run by NMI); on the DPI-1L use --emu-only and start it by hand'
                 % st.get('board'))
        if not at_prompt(dpi.screen()):
            fail('SAPI does not wait at A> (screen of the AND-1V)')
    if emu:
        emu_to_prompt(emu, args.boot)
    if dpi:
        dpi.mkdir('/DPI/RUN')
        dpi.upload('/DPI/RUN/' + name, open(prog, 'rb').read())
        ok, t = dpi.tool('run', file='/DPI/RUN/' + name, args=' '.join(args.args))
        if not ok:
            fail('bus run: ' + t.strip())
        print('SAPI: ' + (t.strip().split('\n')[0] if t.strip() else 'bus run ' + name))
    if emu:
        emu_run(emu, prog, args.args)
        print('SAPIemu: %s at 0100h, started from the CCP' % name)
    limit = args.wait or (30 if args.until else 3)
    if not args.until:
        time.sleep(limit)
    else:
        t0 = time.time()
        while time.time() - t0 < limit:
            time.sleep(0.5)
            if all(r is None or any(args.until in x for x in r)
                   for r in (dpi.screen() if dpi else None, emu.screen() if emu else None)):
                break
        else:
            print('"%s" is not on both screens in %g s' % (args.until, limit))
    show_screens(dpi.screen() if dpi else None, emu.screen() if emu else None)
    if emu and args.png:
        emu_png(emu, os.path.join(ROOT, 'work', 'sapisync', os.path.splitext(name)[0] + '_emu.png'))


def c_screens(args):
    dpi = Dpi(args.dpi, args.password)
    emu = Emu(args.emu_port)
    em = emu.screen() if emu.alive() else None
    if em is None:
        print('SAPIemu does not run (MCP %d)' % args.emu_port)
    show_screens(dpi.screen(), em)
    if em is not None and args.png:
        emu_png(emu, os.path.join(ROOT, 'work', 'sapisync', 'screen_emu.png'))


def main():
    for s in (sys.stdout, sys.stderr):
        s.reconfigure(encoding='utf-8')
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument('--dpi', default=os.environ.get('DPI_HOST', 'dpi1.local'))
    common.add_argument('--password', default=os.environ.get('DPI_PASSWORD'))
    common.add_argument('--emu-port', type=int, default=8580)
    common.add_argument('--sapiemu', default=SAPIEMU)
    p = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    sub = p.add_subparsers(dest='cmd', required=True)
    c = sub.add_parser('config', parents=[common])
    c.add_argument('--images', action='store_true')
    c.add_argument('--zrmd', action='store_true')
    c.add_argument('--force', action='store_true')
    c.add_argument('--start', action='store_true')
    c.add_argument('--profile', default=PROFILE)
    c.add_argument('--rom')
    c.add_argument('--name')
    r = sub.add_parser('run', parents=[common])
    r.add_argument('program')
    r.add_argument('args', nargs='*')
    r.add_argument('--wait', type=float)
    r.add_argument('--until')
    r.add_argument('--hw-only', action='store_true')
    r.add_argument('--emu-only', action='store_true')
    r.add_argument('--png', action='store_true')
    r.add_argument('--boot', default='3')
    s = sub.add_parser('screens', parents=[common])
    s.add_argument('--png', action='store_true')
    args = p.parse_args()
    {'config': c_config, 'run': c_run, 'screens': c_screens}[args.cmd](args)


if __name__ == '__main__':
    main()
