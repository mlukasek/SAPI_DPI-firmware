"""One mDNS question for dpi1l.local sent by unicast straight to the DPI (2026-11-16): the responder of lwIP is alive
even when no multicast comes to the DPI. Edit the address."""
import socket, struct, time
name = 'dpi1l'
q = b''.join(bytes([len(p)]) + p.encode() for p in (name, 'local')) + b'\0'
pkt = struct.pack('>6H', 0x1234, 0, 1, 0, 0, 0) + q + struct.pack('>2H', 1, 1)
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(1)
for i in range(3):
    s.sendto(pkt, ('192.168.1.173', 5353))
    try:
        d, a = s.recvfrom(2000)
        an = struct.unpack('>H', d[6:8])[0]
        print('answer from', a, len(d), 'B, answers', an, 'IP in it:', socket.inet_ntoa(d[-4:]))
        break
    except socket.timeout:
        print('no answer', i)
