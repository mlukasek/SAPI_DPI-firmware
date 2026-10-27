"""XMODEM through the virtual DSM-1V of the DPI-1: DOCPM10/DOPC10 (channel A, 10h) and DOCPM/DOPC (channel B, 14h),
each over USB (COM19) or telnet (charset none; CR sent as CR NUL, FFh doubled, as telnet wants), at several speeds.
A round trip per case: the PC sends random data with DOCPMx to D:, takes it back with DOPCx, compares.

    python xm_matrix.py <config> <baud> <case> ...     config: c1 or c2 (see CONFIGS), case e.g. A-usb A-tel B-tel
"""
import os
import socket
import sys
import time
import urllib.request

import serial

HOST, USB = '192.168.1.173', 'COM19'
HERE = os.path.dirname(os.path.abspath(__file__))
LOG = os.path.join(HERE, 'xm_matrix.log')
SOH, EOT, ACK, NAK, CAN, SUB = 0x01, 0x04, 0x06, 0x15, 0x18, 0x1A


def log(msg):
    line = time.strftime('%H:%M:%S ') + msg
    print(line, flush=True)
    with open(LOG, 'a', encoding='utf-8') as f:
        f.write(line + '\n')


def web(path, data=None, method='GET'):
    r = urllib.request.Request('http://%s%s' % (HOST, path), data=data, method=method, headers={'X-DPI': '1'})
    return urllib.request.urlopen(r, timeout=30).read()


def web_cmd(c):
    return web('/api/v1/cmd?expert=1', c.encode(), 'POST').decode(errors='replace')


class Usb:
    def __init__(self):
        self.s = serial.Serial(USB, 115200, timeout=0.02)
        self.buf = b''

    def raw(self):
        return self.s.read(self.s.in_waiting or 1)

    def send(self, b):
        self.s.write(bytes(b))

    def close(self):
        self.s.close()


class Tel:
    def __init__(self, port):
        for attempt in range(5):            # the evening Wi-Fi drops packets: tried again
            try:
                self.s = socket.create_connection((HOST, port), timeout=5)
                break
            except OSError:
                if attempt == 4:
                    raise
                time.sleep(2)
        self.s.settimeout(0.02)
        self.iac = 0
        self.buf = b''

    def raw(self):
        try:
            d = self.s.recv(4096)
        except socket.timeout:
            return b''
        if not d:
            raise ConnectionError('telnet closed')
        out = bytearray()
        for b in d:
            if self.iac == 1:
                self.iac = 2 if b in (251, 252, 253, 254) else 0
                if b == 255:
                    out.append(255)
            elif self.iac == 2:
                self.iac = 0
            elif b == 255:
                self.iac = 1
            else:
                out.append(b)
        return bytes(out)

    def send(self, b):
        out = bytearray()
        for x in bytes(b):
            out.append(x)
            if x == 255:
                out.append(255)
            elif x == 13:
                out.append(0)
        self.s.sendall(bytes(out))

    def close(self):
        self.s.close()


def read(line, n, timeout):
    end = time.time() + timeout
    while len(line.buf) < n and time.time() < end:
        line.buf += line.raw()
    out, line.buf = line.buf[:n], line.buf[n:]
    return out


def drain(line, quiet=0.3):
    while read(line, 1, quiet):
        pass


def typed(line, text):
    for ch in text.encode('latin-1'):
        line.send([ch])
        time.sleep(0.01)


def wait_prompt(line, tmo):
    end, t = time.time() + tmo, b''
    while time.time() < end:
        t += read(line, 1, 0.2)
        if t.replace(b'\r', b'').rstrip().endswith(b'A>'):
            return True, t
    return False, t


def crc16(d):
    c = 0
    for b in d:
        c ^= b << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) & 0xFFFF if c & 0x8000 else (c << 1) & 0xFFFF
    return c


def xsend(line, data, tmo=60):
    end, mode = time.time() + tmo, None
    while time.time() < end:
        c = read(line, 1, 1.0)
        if c and c[0] == NAK:           # not 'C': DOCPM prints "Cekam paket" on the console line
            mode = 'sum'
            break
    if not mode:
        return 'no NAK/C from the receiver'
    blocks = [data[i:i + 128] for i in range(0, len(data), 128)]
    again = 0
    for n, b in enumerate(blocks, 1):
        b = b + bytes([SUB]) * (128 - len(b))
        tail = crc16(b).to_bytes(2, 'big') if mode == 'crc' else bytes([sum(b) & 0xFF])
        pkt = bytes([SOH, n & 0xFF, 0xFF - (n & 0xFF)]) + b + tail
        for attempt in range(10):
            drain(line, 0.05)           # DOCPM prints its progress and does not read the line meanwhile
            line.send(pkt)
            r = read(line, 1, 10.0)
            while r and r[0] not in (ACK, NAK, CAN):     # stray console bytes
                r = read(line, 1, 10.0)
            if r and r[0] == ACK:
                break
            again += 1
            drain(line, 0.2)
        else:
            return 'packet %d not acknowledged' % n
    for attempt in range(10):
        drain(line, 0.05)
        line.send([EOT])
        r = read(line, 1, 5.0)
        if r and r[0] == ACK:
            return 'ok %d packets (%s), %d again' % (len(blocks), mode, again)
    return 'EOT not acknowledged'


def xrecv(line, tmo=60):
    data, expect, started, again = bytearray(), 1, False, 0
    end = time.time() + tmo
    while time.time() < end:
        h = read(line, 1, 5.0)
        if not h:
            line.send([NAK])
            continue
        if h[0] == EOT and started:
            line.send([ACK])
            break
        if h[0] == CAN:
            return None, 'cancelled'
        if h[0] != SOH:
            continue
        p = read(line, 131, 5.0)
        if len(p) < 131 or p[0] ^ p[1] != 0xFF or (sum(p[2:130]) & 0xFF) != p[130]:
            drain(line, 0.2)
            line.send([NAK])
            again += 1
            continue
        started = True
        if p[0] == (expect & 0xFF):
            data += p[2:130]
            expect += 1
        line.send([ACK])
        end = time.time() + tmo
    while data and data[-1] == SUB:
        data.pop()
    return bytes(data), '%d NAK' % again


def open_line(path, chan):
    if path == 'usb':
        return Usb()
    return Tel(2323 if chan == 'A' else 2324)


def case(cfg, baud, name):
    chan, path = name.split('-')
    prog_in, prog_out = ('DOCPM10', 'DOPC10') if chan == 'A' else ('DOCPM', 'DOPC')
    # the console is channel A: USB in c1, telnet in c2 (channel A has no USB there)
    con_path = path if chan == 'A' else ('usb' if cfg == 'c1' else 'tel')
    data = os.urandom(4095) + b'\x55'
    t0 = time.time()
    con = open_line(con_path, 'A')
    dat = con if chan == 'A' else open_line(path, 'B')
    try:
        time.sleep(0.5)
        drain(con)
        typed(con, '\r')
        ok, _ = wait_prompt(con, 5)
        if not ok:
            return log('%s %6d %-6s FAIL no prompt' % (cfg, baud, name))
        drain(con)
        typed(con, '%s D:XM.BIN\r' % prog_in)
        time.sleep(1.5)
        if dat is not con:
            drain(dat, 0.1)
        r1 = xsend(dat, data)
        ok, tail = wait_prompt(con, 30)
        t1 = time.time()
        if not r1.startswith('ok'):
            return log('%s %6d %-6s FAIL in (%s): %s; console %r' % (cfg, baud, name, prog_in, r1,
                                                                    tail[-80:].decode('latin-1')))
        drain(con)
        typed(con, '%s D:XM.BIN\r' % prog_out)
        time.sleep(1.5)
        drain(dat, 0.1) if dat is not con else None
        if dat is con:
            # the banner is on the same line: keep only what comes after it
            pass
        back, r2 = xrecv(dat)
        ok2, tail2 = wait_prompt(con, 30)
        t2 = time.time()
        same = back == data
        log('%s %6d %-6s %s in %s %.1f s, out %s %.1f s (%s)%s' % (
            cfg, baud, name, 'ok  ' if same else 'FAIL', r1, t1 - t0, '%d B' % len(back or b''), t2 - t1, r2,
            '' if same else ' differs from the data'))
    finally:
        if dat is not con:
            dat.close()
        con.close()


def main():
    cfg, baud, cases = sys.argv[1], int(sys.argv[2]), sys.argv[3:]
    for c in cases:
        try:
            case(cfg, baud, c)
        except Exception as e:
            log('%s %6d %-6s FAIL %s: %s' % (cfg, baud, c, type(e).__name__, e))
        time.sleep(1)


if __name__ == '__main__':
    main()
