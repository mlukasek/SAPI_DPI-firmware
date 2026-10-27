"""Reset SAPI with telnet 2323 connected (console on the DSM-1V), wait for A>, start fps2.py, type POP."""
import subprocess, sys, time, urllib.request
sys.path.insert(0, __import__('os').path.join(__import__('os').path.dirname(__import__('os').path.abspath(__file__)), '..'))
import xm_matrix as xm
xm.HOST = '192.168.1.173'
def cmd(c):
    r = urllib.request.Request('http://192.168.1.173/api/v1/cmd?expert=1', c.encode(), method='POST', headers={'X-DPI': '1'})
    return urllib.request.urlopen(r, timeout=30).read().decode(errors='replace')
tag, secs = sys.argv[1], sys.argv[2]
t = xm.Tel(2323); time.sleep(1)
cmd('sapi reset')
got = b''; end = time.time() + 30
while time.time() < end and b'A>' not in got:
    time.sleep(0.5); got += t.raw()
print('boot:', 'A>' if b'A>' in got else 'NO PROMPT', flush=True)
if b'A>' not in got: sys.exit(1)
p = subprocess.Popen([sys.executable, '-u', 'fps2.py', tag, secs] + sys.argv[3:])
time.sleep(1.5)
xm.typed(t, 'POP' + chr(13))
p.wait()
