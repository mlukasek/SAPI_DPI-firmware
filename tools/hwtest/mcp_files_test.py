"""The MCP tools for files and DPI.INI (firmware/mcp.c, 2026-12-03): write_file (text, base64, in pieces), move,
mkdir, copy, ini_set, and what they must refuse. JSON-RPC straight to POST /mcp, the results against the web API.

    python tools/hwtest/mcp_files_test.py [IP]

Works in /MCPTEST and /MCPTEST2 (made and removed); ini_set writes [mcptest] key=1 and deletes it again, DPI.BAK
gets the file before. Prints one line per check, at the end PASS and FAIL.
"""
import base64
import json
import os
import sys
import time
import urllib.parse
import urllib.request

HOST = sys.argv[1] if len(sys.argv) > 1 else '192.168.1.173'
RES = []
rid = 0


def check(name, cond, info=''):
    RES.append(bool(cond))
    print('%-4s %-46s %s' % ('PASS' if cond else 'FAIL', name, str(info)[:110]), flush=True)


def tool(name, **args):
    """(ok, text) of a tool"""
    global rid
    rid += 1
    body = json.dumps({'jsonrpc': '2.0', 'id': rid, 'method': 'tools/call', 'params': {'name': name, 'arguments': args}})
    r = urllib.request.Request('http://%s/mcp' % HOST, body.encode(), method='POST',
                               headers={'Content-Type': 'application/json'})
    d = json.loads(urllib.request.urlopen(r, timeout=30).read())
    if 'error' in d:
        return False, d['error']['message']
    return not d['result']['isError'], d['result']['content'][0]['text']


def download(path):
    r = urllib.request.Request('http://%s/api/v1/file?path=%s' % (HOST, urllib.parse.quote(path)), headers={'X-DPI': '1'})
    try:
        return urllib.request.urlopen(r, timeout=30).read()
    except urllib.error.HTTPError as e:
        return e.code


def files(d):
    r = urllib.request.Request('http://%s/api/v1/files?dir=%s' % (HOST, urllib.parse.quote(d)), headers={'X-DPI': '1'})
    return {x['n']: x for x in json.loads(urllib.request.urlopen(r, timeout=30).read())['files']}


r = urllib.request.Request('http://%s/mcp' % HOST, json.dumps({'jsonrpc': '2.0', 'id': 0, 'method': 'tools/list'}).encode(),
                           method='POST', headers={'Content-Type': 'application/json'})
names = [t['name'] for t in json.loads(urllib.request.urlopen(r, timeout=30).read())['result']['tools']]
check('tools/list has the new tools', all(n in names for n in ['write_file', 'ini_set', 'move', 'mkdir', 'copy']),
      '%d tools' % len(names))

def clean():
    for d in ['/MCPTEST2', '/MCPTEST']:
        for n in ['sub/b.txt', 'a.txt', 'big.txt', 'bin.dat']:
            tool('delete_file', path=d + '/' + n)
        tool('delete_file', path=d + '/sub')
        tool('delete_file', path=d)


clean()                                             # leftovers of a run before
check('mkdir /MCPTEST', tool('mkdir', path='/MCPTEST')[0])
text = 'Ahoj z MCP.\nřádek dva, žluťoučký kůň\n'
ok, t = tool('write_file', path='/MCPTEST/a.txt', text=text)
check('write_file text', ok and download('/MCPTEST/a.txt') == text.encode(), t)
ok, t = tool('write_file', path='/MCPTEST/a.txt', text='nový obsah\n')
check('write_file replaces', ok and download('/MCPTEST/a.txt') == 'nový obsah\n'.encode(), t)
piece = ''.join(chr(48 + i % 43) for i in range(1300)) + '\n'
ok1 = tool('write_file', path='/MCPTEST/big.txt', text=piece)[0]
ok2 = tool('write_file', path='/MCPTEST/big.txt', text=piece, append=True)[0]
ok3, t = tool('write_file', path='/MCPTEST/big.txt', text=piece, append=True)
check('write_file in 3 pieces of 1.3 KB', ok1 and ok2 and ok3 and download('/MCPTEST/big.txt') == (piece * 3).encode(), t)
blob = bytes(range(256)) * 4
ok, t = tool('write_file', path='/MCPTEST/bin.dat', base64=base64.b64encode(blob).decode())
check('write_file base64 (1 KB, all bytes)', ok and download('/MCPTEST/bin.dat') == blob, t)
ok, t = tool('write_file', path='/MCPTEST/none.txt', text='x', append=True)
check('append to no file: refused', not ok, t)
ok, t = tool('write_file', path='/DPI/SECRET.INI', text='x')
check('write SECRET.INI: refused', not ok, t)
ok, t = tool('write_file', path='/DPI/./secret.ini', text='x')
check('write /DPI/./secret.ini: refused', not ok, t)
used = [('/IDE', n) for n, x in files('/IDE').items() if x.get('u')]
if used:
    ok, t = tool('write_file', path='%s/%s' % used[0], text='x')
    check('write over an image in use: refused', not ok, t)
    ok, t = tool('write_file', path='%s/%s' % used[0], text='x', append=True)
    check('append to an image in use: refused', not ok, t)
ok, t = tool('move', **{'from': '/MCPTEST/a.txt', 'to': '/MCPTEST/b.txt'})
check('move (rename)', ok and 'b.txt' in files('/MCPTEST') and 'a.txt' not in files('/MCPTEST'), t)
check('mkdir sub', tool('mkdir', path='/MCPTEST/sub')[0])
ok, t = tool('move', **{'from': '/MCPTEST/b.txt', 'to': '/MCPTEST/sub/b.txt'})
check('move into a folder', ok and 'b.txt' in files('/MCPTEST/sub'), t)
ok, t = tool('move', **{'from': '/MCPTEST', 'to': '/MCPTEST/sub/x'})
check('move a folder into itself: refused', not ok, t)
ok, t = tool('move', **{'from': '/DPI', 'to': '/DPIX'})
check('move /DPI: refused', not ok, t)
ok, t = tool('mkdir', path='/MCPTEST/sub')
check('mkdir of one there: refused', not ok, t)
ok, t = tool('copy', action='start', **{'from': '/MCPTEST', 'to': '/MCPTEST2'})
st = ''
for i in range(40):
    time.sleep(0.5)
    st = tool('copy', action='status')[1]
    if not st.startswith('copying') and not st.startswith('verifying'):
        break
same = all(download('/MCPTEST2/' + n) == download('/MCPTEST/' + n) for n in ['big.txt', 'bin.dat', 'sub/b.txt'])
check('copy a folder, status until done', ok and st.startswith('done') and same, st)
ok, t = tool('copy', action='start', **{'from': '/MCPTEST', 'to': '/MCPTEST2'})
check('copy onto a folder there: refused', not ok, t)
ok, t = tool('copy', action='status')
check('copy status after', 'done' in t or 'error' in t, t)
before = download('/DPI/DPI.INI')
ok, t = tool('ini_set', section='mcptest', key='key', value='1')
after = download('/DPI/DPI.INI')
check('ini_set adds a key', ok and b'[mcptest]' in after and b'key=1' in after and download('/DPI/DPI.BAK') == before, t)
ok, t = tool('ini_set', section='mcptest', key='key', value='')
gone = download('/DPI/DPI.INI')
check('ini_set with an empty value deletes it', ok and b'key=1' not in gone, t)
check('DPI.INI as before, byte by byte (the empty section gone too)', gone == before,
      '%d / %d B' % (len(gone), len(before)))
ok, t = tool('ini_set', section='web', key='na=me', value='x')
check('ini_set bad key: refused', not ok, t)
ok, t = tool('ini_set', section='web', key='name', value='x' * 70)
check('ini_set value over 63: refused', not ok, t)
clean()
check('cleaned up', 'MCPTEST' not in files('/') and 'MCPTEST2' not in files('/'))
print('\n%d PASS, %d FAIL' % (sum(RES), len(RES) - sum(RES)))
