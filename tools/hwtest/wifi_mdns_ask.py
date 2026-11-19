"""Ask mDNS for <name>.local (A record) and print who answers: multicast (QM) and unicast-response (QU) queries."""
import socket
import struct
import sys
import time

name = sys.argv[1] if len(sys.argv) > 1 else 'dpi1l'
GROUP, PORT = '224.0.0.251', 5353
_t = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); _t.connect(('192.168.1.184', 9)); LOCAL = _t.getsockname()[0]


def query(qu):
    q = b''.join(bytes([len(p)]) + p.encode() for p in (name, 'local')) + b'\0'
    return struct.pack('>6H', 0, 0, 1, 0, 0, 0) + q + struct.pack('>2H', 1, 0x8001 if qu else 1)


def ask(qu):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(('', PORT if not qu else 0))
    if not qu:
        mreq = struct.pack('4s4s', socket.inet_aton(GROUP), socket.inet_aton(LOCAL))
        s.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, mreq)
    s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 255)
    s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton(LOCAL))
    s.settimeout(0.3)
    s.sendto(query(qu), (GROUP, PORT))
    end = time.time() + 3
    seen = []
    while time.time() < end:
        try:
            data, addr = s.recvfrom(9000)
        except socket.timeout:
            continue
        flags = struct.unpack('>H', data[2:4])[0]
        if flags & 0x8000 and name.encode() in data.lower():
            seen.append(addr)
            print('  answer from', addr, len(data), 'B')
    s.close()
    return seen


print('QM (multicast answer):'); r1 = ask(False)
print('QU (unicast answer):'); r2 = ask(True)
if not r1 and not r2:
    print('  nobody answered for', name + '.local')
