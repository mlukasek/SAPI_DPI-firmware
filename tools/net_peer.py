"""Second player for the NET tests (step 14c): a relay client on the PC, as BomberNet would be.

    python tools/net_peer.py create [--slots 2] [--bytes 2] [--frames 20]
    python tools/net_peer.py join CODE [--frames 20]

Talks to the relay by WebSocket (default ws://api.mzpico.com/net, as MZPico and the DPI) with a plain socket, no
libraries. After 'room' it sends 'ready'; after 'start' it sends 'input' for the frames 0..N-1 with the data bytes
(frame + 0x10*slot) and prints everything the relay sends. Ends when the other side leaves, or after --wait s.
"""
import argparse
import base64
import json
import os
import socket
import struct
import sys
import time

GAME = 16974                        # 424Eh, BomberNet


class WebSocket:
    def __init__(self, host, port, path):
        self.s = socket.create_connection((host, port), timeout=10)
        key = base64.b64encode(os.urandom(16)).decode()
        req = (f'GET {path} HTTP/1.1\r\nHost: {host}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n'
               f'Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\nUser-Agent: DPI-1L-test\r\n\r\n')
        self.s.sendall(req.encode())
        head = b''
        while b'\r\n\r\n' not in head:
            chunk = self.s.recv(1)
            if not chunk:
                raise ConnectionError('closed during the handshake')
            head += chunk
        status = head.split(b'\r\n')[0].decode()
        if ' 101 ' not in status + ' ':
            raise ConnectionError(f'handshake refused: {status}')
        self.buf = b''

    def send_text(self, text):
        data = text.encode()
        mask = os.urandom(4)
        n = len(data)
        head = bytes([0x81]) + (bytes([0x80 | n]) if n < 126 else bytes([0x80 | 126]) + struct.pack('>H', n))
        self.s.sendall(head + mask + bytes(b ^ mask[i & 3] for i, b in enumerate(data)))

    def _need(self, n):
        while len(self.buf) < n:
            chunk = self.s.recv(4096)
            if not chunk:
                raise ConnectionError('closed by the relay')
            self.buf += chunk

    def recv(self):
        """next text message, None on timeout; answers ping"""
        while True:
            try:
                self._need(2)
            except socket.timeout:
                return None
            op, l7 = self.buf[0] & 0x0F, self.buf[1] & 0x7F
            hl = 2
            if l7 == 126:
                self._need(4)
                l7, hl = struct.unpack('>H', self.buf[2:4])[0], 4
            elif l7 == 127:
                self._need(10)
                l7, hl = struct.unpack('>Q', self.buf[2:10])[0], 10
            self._need(hl + l7)
            payload, self.buf = self.buf[hl:hl + l7], self.buf[hl + l7:]
            if op == 9:                                     # ping -> pong with the same payload
                mask = os.urandom(4)
                self.s.sendall(bytes([0x8A, 0x80 | len(payload)]) + mask +
                               bytes(b ^ mask[i & 3] for i, b in enumerate(payload)))
            elif op == 8:
                raise ConnectionError('close frame from the relay')
            elif op in (0, 1):
                return payload.decode(errors='replace')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('mode', choices=['create', 'join'])
    ap.add_argument('code', nargs='?')
    ap.add_argument('--host', default='api.mzpico.com')
    ap.add_argument('--port', type=int, default=80)
    ap.add_argument('--game', type=int, default=GAME)
    ap.add_argument('--slots', type=int, default=2)
    ap.add_argument('--bytes', type=int, default=2)
    ap.add_argument('--frames', type=int, default=20)
    ap.add_argument('--wait', type=float, default=60, help='give up after this many seconds')
    ap.add_argument('--msg', default='', help='text sent to all with "msg" after start')
    a = ap.parse_args()

    if a.mode == 'join' and not a.code:
        sys.exit('join needs the room code')
    path = f'/net?game={a.game}&' + ('create=1' if a.mode == 'create' else f'code={a.code.upper()}')
    t0 = time.time()

    def log(text):
        print(f'{time.time() - t0:7.3f}  {text}', flush=True)

    ws = WebSocket(a.host, a.port, path)
    ws.s.settimeout(0.2)
    log(f'connected {a.host}:{a.port}{path}')
    if a.mode == 'create':
        first = {'op': 'create', 'game': a.game, 'build': 1, 'slots': a.slots, 'bytes': a.bytes,
                 'settings': '0102'}
    else:
        first = {'op': 'join', 'game': a.game, 'build': 1, 'code': a.code.upper()}
    ws.send_text(json.dumps(first, separators=(',', ':')))
    log(f'-> {first}')

    slot, nbytes, sent = None, a.bytes, 0
    started = ready = False
    while time.time() - t0 < a.wait:
        try:
            line = ws.recv()
        except ConnectionError as e:
            log(f'link: {e}')
            break
        if line is None:
            continue
        log(f'<- {line}')
        m = json.loads(line)
        op = m.get('op')
        if op == 'room':
            slot = m.get('slot')
            nbytes = m.get('bytes', nbytes)
            if a.mode == 'create':
                print(f'ROOM CODE {m.get("code")}', flush=True)
            elif slot is not None and slot >= 0:
                ws.send_text('{"op":"ready","ready":1}')
                log('-> ready')
        elif op == 'members' and a.mode == 'create' and m.get('count', 0) >= 2 and not ready:
            # the relay starts as soon as everybody present is ready: the creator waits for a second player
            ready = True
            ws.send_text('{"op":"ready","ready":1}')
            log('-> ready')
        elif op == 'start' and not started:
            started = True
            for f in range(m.get('frame', 0), m.get('frame', 0) + a.frames):
                data = bytes([(f + 0x10 * (slot or 0)) & 0xFF] * nbytes).hex()
                ws.send_text(json.dumps({'op': 'input', 'frame': f, 'data': data}, separators=(',', ':')))
                sent += 1
            log(f'-> input x {sent}')
            if a.msg:
                ws.send_text(json.dumps({'op': 'msg', 'to': -1, 'data': a.msg.encode().hex()}, separators=(',', ':')))
                log(f'-> msg {a.msg!r}')
        elif op == 'dropped':
            log('the other side left')
            break
    try:
        ws.send_text('{"op":"leave"}')
        log('-> leave')
    except OSError:
        pass
    ws.s.close()


if __name__ == '__main__':
    main()
