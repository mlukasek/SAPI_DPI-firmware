"""After 'wifi drop', watch when the DPI answers a broadcast and a multicast mDNS query (legacy unicast answers)."""
import http.client, socket, struct, time
DPI = '192.168.1.184'
q = b''.join(bytes([len(p)]) + p.encode() for p in ('dpi1l', 'local')) + b'\0'
pkt = struct.pack('>6H', 0x4242, 0, 1, 0, 0, 0) + q + struct.pack('>2H', 1, 1)

def ask(dest):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton('192.168.1.188'))
    s.bind(('192.168.1.188', 0)); s.settimeout(0.7)
    s.sendto(pkt, (dest, 5353))
    try:
        while True:
            d, a = s.recvfrom(2000)
            if a[0] == DPI:
                return True
    except socket.timeout:
        return False
    finally:
        s.close()

c = http.client.HTTPConnection(DPI, timeout=10)
c.request('POST', '/api/v1/cmd?expert=1', body=b'wifi drop 3', headers={'X-DPI': '1'}); c.getresponse().read()
t0 = time.time()
up = None
while time.time() - t0 < 300:
    u = ask(DPI)
    if u and up is None:
        up = time.time()
    if up is not None:
        b = ask('192.168.1.255'); m = ask('224.0.0.251')
        print('%5.1f s after the drop: unicast %d broadcast %d multicast %d' % (time.time() - t0, u, b, m), flush=True)
        if time.time() - up > 150:
            break
        time.sleep(4)
    else:
        time.sleep(0.5)
