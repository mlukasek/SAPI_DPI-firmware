"""Send a file from the PC to CP/M on SAPI with XMODEM (DOCPM10.COM receives it on DSM-1V channel A).

    python tools/xmodem_send.py LOCAL_FILE CPMNAME.EXT [--port COM17] [--run]

Needs the CP/M console on the same line (prompt A>), e.g. after 'python tools/load.py --reset serial'.
The script types 'DOCPM10 CPMNAME.EXT', waits for the receiver (NAK = checksum, 'C' = CRC-16), sends 128-byte
packets (the last one padded with 1Ah), EOT, and waits for the prompt again. --run then types the name and shows
what the program prints. DOCPM10.COM is on the RAM disk image SAPI_CPM_Martin_2019-10-07.bin.
"""
import argparse
import sys
import time

import serial

SOH, EOT, ACK, NAK, CAN = 0x01, 0x04, 0x06, 0x15, 0x18


def crc16(data):
    crc = 0
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) if crc & 0x8000 else crc << 1
            crc &= 0xFFFF
    return crc


def read_until(s, marker, timeout):
    buf = b''
    end = time.time() + timeout
    while time.time() < end and marker not in buf:
        buf += s.read(256)
    return buf


def wait_quiet(s, quiet=0.05, limit=2.0):
    # DOCPM10 prints its progress on the same UART between packets and does not read the line meanwhile: a packet
    # sent during that text loses bytes. Wait until nothing has come for 'quiet' seconds.
    t_end = time.time() + limit
    last = time.time()
    while time.time() < t_end and time.time() - last < quiet:
        n = s.in_waiting
        if n:
            s.read(n)
            last = time.time()
        else:
            time.sleep(0.005)


def reply(s, timeout=5.0):
    # DOCPM10 prints its progress on the same line (the CP/M console is there too): skip the text, take the first
    # ACK, NAK or CAN
    end = time.time() + timeout
    while time.time() < end:
        c = s.read(1)
        if c and c[0] in (ACK, NAK, CAN):
            return c[0]
    return None


def send(s, data, crc):
    # the receiver starts with NAK (checksum, DOCPM10) or 'C' (CRC-16). The 'C' is only taken with --crc: the text
    # DOCPM10 prints ("Cekam paket") has a C as well
    start = time.time()
    mode = None
    while time.time() - start < 20 and mode is None:
        c = s.read(1)
        if c == bytes([NAK]):
            mode = 'sum'
        elif c == b'C' and crc:
            mode = 'crc'
    if mode is None:
        raise SystemExit('no XMODEM receiver (no NAK within 20 s)')
    packets = [data[i:i + 128].ljust(128, b'\x1a') for i in range(0, len(data), 128)] or [b'\x1a' * 128]
    again = 0                           # packets sent once more (NAK or no answer)
    nak = 0                             # ... after a NAK: the receiver got a bad packet
    for n, p in enumerate(packets, 1):
        block = bytes([SOH, n & 0xFF, 0xFF - (n & 0xFF)]) + p
        block += bytes([sum(p) & 0xFF]) if mode == 'sum' else crc16(p).to_bytes(2, 'big')
        for attempt in range(10):
            wait_quiet(s)
            s.write(block)
            r = reply(s)
            if r == ACK:
                break
            if r == CAN:
                raise SystemExit('receiver cancelled at packet %d' % n)
            again += 1
            nak += r == NAK
        else:
            raise SystemExit('packet %d not accepted after 10 tries' % n)
        print('\rpacket %d/%d (%s)' % (n, len(packets), mode), end='', flush=True)
    for attempt in range(10):
        wait_quiet(s)
        s.write(bytes([EOT]))
        if reply(s) == ACK:
            break
    print('\n%d packets, %d sent again (%d after a NAK, %d without an answer)' % (len(packets), again, nak,
                                                                             again - nak))


def type_text(s, data, pace):
    # pace: each character waits for its echo (at most 50 ms); returns what came meanwhile
    if not pace:
        s.write(data)
        return b''
    got = b''
    for i in range(len(data)):
        s.write(data[i:i + 1])
        end = time.time() + 0.05
        while time.time() < end and not s.in_waiting:
            time.sleep(0.001)
        got += s.read(s.in_waiting)
    return got


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('local')
    ap.add_argument('cpmname')
    ap.add_argument('--port', default='COM17')
    ap.add_argument('--run', action='store_true', help='run the program after the transfer')
    ap.add_argument('--crc', action='store_true', help='accept a C (CRC-16) start from the receiver')
    ap.add_argument('--baud', type=int, default=115200, help='the DSM-1V line: channel A (COM17) runs at 115200 Bd since 2026-10-19; 9600 for the emulated DSM-1')
    ap.add_argument('--rtscts', action='store_true',
                    help='RTS/CTS flow control for the packets only: DOCPM10 raises RTS just while it looks for a '
                         'byte and leaves it off when it ends, so at the CCP CTS is inactive and nothing could be typed')
    ap.add_argument('--pace', action='store_true',
                    help='type one character at a time and wait for its echo (CP/M does not keep up with a whole '
                         'line at 115200 Bd: "DR:.M" for "DIR B:DPI.COM")')
    a = ap.parse_args()
    data = open(a.local, 'rb').read()
    with serial.Serial(a.port, a.baud, timeout=3, write_timeout=10) as s:
        time.sleep(0.2)
        s.reset_input_buffer()
        s.write(b'\r')
        if b'>' not in read_until(s, b'>', 5):
            raise SystemExit('no CP/M prompt on %s (python tools/load.py --reset serial)' % a.port)
        type_text(s, ('DOCPM10 %s' % a.cpmname.upper()).encode(), a.pace)
        s.write(b'\r')
        time.sleep(0.5)
        s.rtscts = a.rtscts
        send(s, data, a.crc)
        s.rtscts = False
        out = read_until(s, b'>', 10)
        s.write(b'\r')                                  # a late EOT may sit on the command line: clear it
        out += read_until(s, b'>', 5)
        print(out.decode('latin-1').strip())
        print('%s -> %s, %d bytes' % (a.local, a.cpmname.upper(), len(data)))
        if a.run:
            type_text(s, a.cpmname.upper().split('.')[0].encode(), a.pace)
            s.write(b'\r')
            sys.stdout.write(read_until(s, b'A>', 20).decode('latin-1'))
            print()


if __name__ == '__main__':
    main()
