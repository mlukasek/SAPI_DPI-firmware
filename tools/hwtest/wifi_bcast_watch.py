"""Every 2 min: does the DPI answer an mDNS query sent by unicast, broadcast and multicast? One line per test into
bcast_watch.txt (the time of the PC), so the moment the DPI stops receiving group frames shows."""
import datetime, socket, struct, time
DPI, LOCAL = '192.168.1.173', '192.168.1.188'
q = b''.join(bytes([len(p)]) + p.encode() for p in ('dpi1l', 'local')) + b'\0'
pkt = struct.pack('>6H', 0x4242, 0, 1, 0, 0, 0) + q + struct.pack('>2H', 1, 1)

def ask(dest):
    for _ in range(3):
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton(LOCAL))
        s.bind((LOCAL, 0)); s.settimeout(1.0)
        s.sendto(pkt, (dest, 5353))
        try:
            while True:
                d, a = s.recvfrom(2000)
                if a[0] == DPI:
                    return 1
        except socket.timeout:
            pass
        finally:
            s.close()
    return 0

while True:
    r = (ask(DPI), ask('192.168.1.255'), ask('224.0.0.251'))
    line = '%s unicast %d broadcast %d multicast %d' % (datetime.datetime.now().strftime('%Y-%m-%d %H:%M:%S'), *r)
    with open('wifi_bcast_watch.txt', 'a') as f:
        f.write(line + '\n')
    time.sleep(120)
