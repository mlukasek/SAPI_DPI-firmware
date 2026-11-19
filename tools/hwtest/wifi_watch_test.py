"""Start a test of the link checks on the DPI ('wifi watch ...') and follow the Wi-Fi lines of LOG.TXT."""
import sys, time, urllib.request
B = 'http://192.168.1.173'
def cmd(c, t=15):
    r = urllib.request.Request(B + '/api/v1/cmd?expert=1', data=c.encode(), method='POST', headers={'X-DPI': '1'})
    return urllib.request.urlopen(r, timeout=t).read().decode(errors='replace')
def log():
    r = urllib.request.Request(B + '/api/v1/file?path=/DPI/LOG.TXT', headers={'X-DPI': '1'})
    return urllib.request.urlopen(r, timeout=15).read().decode(errors='replace').splitlines()
seen = len(log())
print(time.strftime('%H:%M:%S'), cmd(sys.argv[1]).splitlines()[0:1], flush=True)
end = time.time() + float(sys.argv[2])
while time.time() < end:
    time.sleep(10)
    try:
        lines = log()
    except Exception as e:
        print(time.strftime('%H:%M:%S'), 'no answer:', type(e).__name__, flush=True)
        continue
    for l in lines[seen:]:
        print(time.strftime('%H:%M:%S'), '|', l.strip(), flush=True)
    seen = len(lines)
