"""XMODEM (checksum, 128 B) over a TCP connection to a serial line of an emulated card (DSP-1, DSM-1 with
backend raw:port), as the PC side of the CP/M programs of J. Biba (DOPCP: SAPI -> PC, DOCPMP: PC -> SAPI).

    python tools/xmodem_tcp.py recv OUT_FILE [--host 192.168.1.184] [--port 2325] [--timeout 120]
    python tools/xmodem_tcp.py send IN_FILE  [--host ...] [--port ...]

Start this first or second, the programs retry the start (DOPCP up to 10 times).
recv: sends NAK until the first packet comes, writes the data without the padding after the last ^Z.
send: waits for NAK, sends the file in 128-byte packets padded with ^Z, then EOT.
"""
import argparse
import socket
import sys
import time

SOH, EOT, ACK, NAK, CAN, SUB = 0x01, 0x04, 0x06, 0x15, 0x18, 0x1A


class Line:
    def __init__(self, host, port):
        self.s = socket.create_connection((host, port), timeout=10)
        self.buf = b''

    def read(self, n, timeout):
        end = time.time() + timeout
        while len(self.buf) < n and time.time() < end:
            self.s.settimeout(max(0.05, end - time.time()))
            try:
                d = self.s.recv(4096)
            except socket.timeout:
                continue
            if not d:
                break
            self.buf += d
        out, self.buf = self.buf[:n], self.buf[n:]
        return out

    def write(self, b):
        self.s.sendall(bytes(b))

    def drain(self, quiet=0.2):
        while self.read(1, quiet):
            pass


def recv(line, timeout):
    data = bytearray()
    expect = 1
    end = time.time() + timeout
    started = False
    while time.time() < end:
        if not started:
            line.write([NAK])
        h = line.read(1, 3.0 if not started else 10.0)
        if not h:
            continue
        if h[0] == EOT:
            line.write([ACK])
            break
        if h[0] == CAN:
            sys.exit('cancelled by the sender')
        if h[0] != SOH:
            continue
        started = True
        p = line.read(131, 5.0)
        if len(p) < 131 or p[0] ^ p[1] != 0xFF or (sum(p[2:130]) & 0xFF) != p[130]:
            line.drain()
            line.write([NAK])
            continue
        if p[0] == (expect & 0xFF):
            data += p[2:130]
            expect += 1
        line.write([ACK])           # a repeated packet is acknowledged again
        end = time.time() + timeout
    while data and data[-1] == SUB:
        data.pop()
    return bytes(data)


def send(line, data, timeout):
    end = time.time() + timeout
    while True:
        c = line.read(1, 1.0)
        if c and c[0] == NAK:
            break
        if time.time() > end:
            sys.exit('no NAK from the receiver')
    blocks = [data[i:i + 128] for i in range(0, len(data), 128)] or [b'']
    for n, b in enumerate(blocks, 1):
        b = b + bytes([SUB]) * (128 - len(b))
        pkt = bytes([SOH, n & 0xFF, 0xFF - (n & 0xFF)]) + b + bytes([sum(b) & 0xFF])
        for attempt in range(10):
            line.write(pkt)
            r = line.read(1, 10.0)
            if r and r[0] == ACK:
                break
            line.drain()
        else:
            sys.exit('packet %d not acknowledged' % n)
    for attempt in range(10):
        line.write([EOT])
        r = line.read(1, 5.0)
        if r and r[0] == ACK:
            return len(blocks)
    sys.exit('EOT not acknowledged')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('mode', choices=['recv', 'send'])
    ap.add_argument('file')
    ap.add_argument('--host', default='192.168.1.184')
    ap.add_argument('--port', type=int, default=2325)
    ap.add_argument('--timeout', type=float, default=120)
    a = ap.parse_args()
    line = Line(a.host, a.port)
    t0 = time.time()
    if a.mode == 'recv':
        data = recv(line, a.timeout)
        open(a.file, 'wb').write(data)
        print('received %d bytes in %.1f s' % (len(data), time.time() - t0))
    else:
        data = open(a.file, 'rb').read()
        n = send(line, data, a.timeout)
        print('sent %d bytes (%d packets) in %.1f s' % (len(data), n, time.time() - t0))


if __name__ == '__main__':
    main()
