"""Listen to mDNS (224.0.0.251:5353) for N seconds and print what concerns the DPI (2026-11-16): does the DPI send
its probes and announcements, who answers.    python tools/hwtest/wifi_mdns_listen.py 25"""
import socket, struct, time, sys
GROUP, PORT = '224.0.0.251', 5353
t = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); t.connect(('192.168.1.184', 9)); LOCAL = t.getsockname()[0]
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(('', PORT))
s.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, struct.pack('4s4s', socket.inet_aton(GROUP), socket.inet_aton(LOCAL)))
s.settimeout(0.5)
end = time.time() + float(sys.argv[1]); senders = {}
while time.time() < end:
    try:
        d, a = s.recvfrom(9000)
    except socket.timeout:
        continue
    senders[a[0]] = senders.get(a[0], 0) + 1
    if b'dpi' in d.lower() or a[0] == '192.168.1.184':
        fl = struct.unpack('>H', d[2:4])[0]
        print('%.1f' % (end - time.time()), a[0], 'answer' if fl & 0x8000 else 'query', d[12:60])
print('packets per sender:', senders)
