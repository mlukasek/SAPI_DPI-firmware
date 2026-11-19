"""Ask for dpi1l.local by a broadcast (192.168.1.255:5353) and by a unicast, from an ephemeral port (legacy unicast)."""
import socket, struct
q = b''.join(bytes([len(p)]) + p.encode() for p in ('dpi1l', 'local')) + b'\0'
pkt = struct.pack('>6H', 0x4242, 0, 1, 0, 0, 0) + q + struct.pack('>2H', 1, 1)
for dest in ('192.168.1.255', '255.255.255.255', '192.168.1.173'):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    s.bind(('192.168.1.188', 0))
    s.settimeout(1.5)
    got = None
    for i in range(3):
        s.sendto(pkt, (dest, 5353))
        try:
            while True:
                d, a = s.recvfrom(2000)
                if a[0] == '192.168.1.173':
                    got = a
                    break
            break
        except socket.timeout:
            pass
    print('%-16s' % dest, 'answer from DPI' if got else 'no answer from DPI')
    s.close()
