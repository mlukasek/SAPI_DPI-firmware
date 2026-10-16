"""Claim a .local name over mDNS from the PC, as a second DPI-1L with the same [web] name would (2026-10-17).

    python tools/mdns_claim.py dpi [--seconds 60] [--dpi 192.168.1.184]

Answers every mDNS question for <name>.local with the address of this PC and announces it every 2 s. The DPI
then finds its name taken (when it probes at the start, or when it hears the announcement) and should go on as
<name>-2.local (common/wifi.c, mdns_poll). Prints the questions about <name>.local and <name>-N.local it sees.
Only the standard library; Windows lets it share port 5353 with its own mDNS (SO_REUSEADDR).
"""
import argparse
import socket
import struct
import time

GROUP, PORT = '224.0.0.251', 5353


def local_ip(towards):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.connect((towards, 9))
    ip = s.getsockname()[0]
    s.close()
    return ip


def read_name(pkt, off):
    labels, jumped, end = [], False, off
    while True:
        n = pkt[off]
        if n == 0:
            off += 1
            break
        if n & 0xC0 == 0xC0:                       # a pointer
            if not jumped:
                end = off + 2
            off = ((n & 0x3F) << 8) | pkt[off + 1]
            jumped = True
            continue
        labels.append(pkt[off + 1:off + 1 + n].decode('utf-8', 'replace'))
        off += 1 + n
    return '.'.join(labels), (end if jumped else off)


def questions(pkt):
    try:
        qd = struct.unpack('>H', pkt[4:6])[0]
        off, out = 12, []
        for _ in range(qd):
            name, off = read_name(pkt, off)
            qtype = struct.unpack('>H', pkt[off:off + 2])[0]
            off += 4
            out.append((name, qtype))
        return out
    except (IndexError, struct.error):
        return []


def answer(name, ip):
    labels = b''.join(bytes([len(p)]) + p.encode() for p in (name + '.local').split('.')) + b'\0'
    rr = labels + struct.pack('>HHIH', 1, 0x8001, 120, 4) + socket.inet_aton(ip)    # A, IN + cache flush
    return struct.pack('>HHHHHH', 0, 0x8400, 0, 1, 0, 0) + rr


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('name')
    ap.add_argument('--seconds', type=float, default=60)
    ap.add_argument('--dpi', default='192.168.1.184', help='to find the interface towards it')
    a = ap.parse_args()
    ip = local_ip(a.dpi)
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(('', PORT))
    s.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, socket.inet_aton(GROUP) + socket.inet_aton(ip))
    s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton(ip))
    s.settimeout(0.2)
    me = a.name.lower() + '.local'
    pkt_answer = answer(a.name, ip)
    print('claiming %s -> %s for %d s' % (me, ip, a.seconds), flush=True)
    t0 = last = time.time()
    s.sendto(pkt_answer, (GROUP, PORT))
    while time.time() - t0 < a.seconds:
        if time.time() - last > 2:
            s.sendto(pkt_answer, (GROUP, PORT))
            last = time.time()
        try:
            pkt, src = s.recvfrom(9000)
        except socket.timeout:
            continue
        if src[0] == ip:
            continue
        for name, qtype in questions(pkt):
            n = name.lower()
            if n == me or n.startswith(a.name.lower() + '-'):
                print('%5.1f s  %s asks %s (type %d)%s' % (time.time() - t0, src[0], name, qtype,
                                                         ', answered' if n == me else ''), flush=True)
            if n == me:
                s.sendto(pkt_answer, (GROUP, PORT))
    print('done', flush=True)


if __name__ == '__main__':
    main()
