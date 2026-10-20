"""The web page from the disk, everything else (/api, /mcp) to the DPI: the page can be tried without new firmware.

    python tools/web_proxy.py [--dpi http://192.168.1.173] [--port 8099]      # then http://localhost:8099/
"""
import argparse
import http.server
import os
import urllib.error
import urllib.request

PAGE = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'firmware', 'web', 'index.html')


def handler(dpi):
    class H(http.server.BaseHTTPRequestHandler):
        def _fwd(self):
            if self.path == '/' or self.path.startswith('/?'):
                body = open(PAGE, 'rb').read()
                self.send_response(200)
                self.send_header('Content-Type', 'text/html; charset=utf-8')
                self.send_header('Content-Length', str(len(body)))
                self.end_headers()
                self.wfile.write(body)
                return
            n = int(self.headers.get('Content-Length') or 0)
            req = urllib.request.Request(dpi + self.path, data=self.rfile.read(n) if n else None, method=self.command)
            for k in ('X-DPI', 'X-Password', 'Content-Type'):
                if self.headers.get(k) is not None:
                    req.add_header(k, self.headers[k])
            try:
                r = urllib.request.urlopen(req, timeout=60)
                code, hdrs, body = r.status, r.headers, r.read()
            except urllib.error.HTTPError as e:
                code, hdrs, body = e.code, e.headers, e.read()
            self.send_response(code)
            for k in ('Content-Type', 'Content-Disposition', 'X-Stream'):
                if hdrs.get(k):
                    self.send_header(k, hdrs[k])
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        do_GET = do_POST = do_PUT = do_DELETE = _fwd

        def log_message(self, *a):
            pass
    return H


ap = argparse.ArgumentParser()
ap.add_argument('--dpi', default='http://dpi1.local')
ap.add_argument('--port', type=int, default=8099)
a = ap.parse_args()
print('http://localhost:%d/ -> %s' % (a.port, a.dpi))
http.server.ThreadingHTTPServer(('127.0.0.1', a.port), handler(a.dpi.rstrip('/'))).serve_forever()
