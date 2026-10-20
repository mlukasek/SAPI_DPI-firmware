// The lengths of every Z80 opcode by z80dis() of the web page (firmware/web/index.html), for z80next_test.c:
//   node tests/host/z80next_lens.js > lens.txt
// A line: 4 bytes hex, then the length. Prefixes followed by another prefix are left out (z80dis takes them together).
const fs = require('fs');
const html = fs.readFileSync(__dirname + '/../../firmware/web/index.html', 'utf8');
const m = html.match(/\nfunction z80dis\([\s\S]*?\n}\n/);
if (!m) throw new Error('z80dis not found in index.html');
eval(m[0]);
const out = [];
const add = b => {
  const d = z80dis(a => b[a] ?? 0, 0, false);
  out.push(b.map(x => x.toString(16).padStart(2, '0')).join('') + ' ' + d.len);
};
for (let o = 0; o < 256; o++) {
  if (o === 0xCB || o === 0xDD || o === 0xED || o === 0xFD) continue;
  add([o, 0x12, 0x34, 0x56]);
}
for (let o = 0; o < 256; o++) add([0xCB, o, 0x34, 0x56]);
for (let o = 0; o < 256; o++) add([0xED, o, 0x34, 0x56]);
for (const p of [0xDD, 0xFD]) {
  for (let o = 0; o < 256; o++) {
    if (o === 0xDD || o === 0xED || o === 0xFD) continue;
    add(o === 0xCB ? [p, 0xCB, 0x05, 0x46] : [p, o, 0x34, 0x56]);
  }
  for (let o = 0; o < 256; o++) add([p, 0xCB, 0x05, o]);
}
console.log(out.join('\n'));
