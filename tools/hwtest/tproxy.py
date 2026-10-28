"""TCP proxy localhost:2323 -> DPI-1 192.168.1.173:2323 that logs every byte both ways with a time stamp.
Tera Term connects to localhost:2323 (telnet). Log: tproxy.log (one line per chunk: time, direction, hex, text)."""
import select
import socket
import sys
import time

LISTEN = ('127.0.0.1', int(sys.argv[1]) if len(sys.argv) > 1 else 2323)
TARGET = ('192.168.1.173', int(sys.argv[2]) if len(sys.argv) > 2 else 2323)
log = open('tproxy.log', 'a', buffering=1)
srv = socket.socket()
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(LISTEN)
srv.listen(1)
print('listening on %s:%d -> %s:%d' % (LISTEN + TARGET), flush=True)
while True:
    a, addr = srv.accept()
    b = socket.create_connection(TARGET)
    for s in (a, b):
        s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    t0 = time.time()
    log.write('=== connect %s at %s\n' % (addr, time.strftime('%H:%M:%S')))
    print('client', addr, flush=True)
    names = {a: 'PC>SAPI', b: 'SAPI>PC'}
    other = {a: b, b: a}
    alive = True
    while alive:
        r, _, _ = select.select([a, b], [], [], 1.0)
        for s in r:
            try:
                d = s.recv(4096)
            except OSError:
                d = b''
            if not d:
                alive = False
                break
            other[s].sendall(d)
            txt = ''.join(chr(c) if 32 <= c < 127 else '.' for c in d)
            log.write('%9.3f %s %4d  %s  |%s|\n' % (time.time() - t0, names[s], len(d), d.hex(' '), txt))
    for s in (a, b):
        s.close()
    log.write('=== closed at %s\n' % time.strftime('%H:%M:%S'))
    print('closed', flush=True)
