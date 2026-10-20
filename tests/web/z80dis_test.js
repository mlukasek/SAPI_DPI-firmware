// The Z80 disassembler of the Debug page (z80dis in firmware/web/index.html): node tests/web/z80dis_test.js
// Test vectors: bytes at 9000h -> Zilog, Intel; then every opcode decodes with a length 1-4
const fs = require('fs');
const html = fs.readFileSync(__dirname + '/../../firmware/web/index.html', 'utf8');
const m = html.match(/\nfunction z80dis\([\s\S]*?\n}\n/);
if (!m) throw new Error('z80dis not found in index.html');
eval(m[0]);
const T = [
  ['00', 'NOP', 'NOP'],
  ['21 00 91', 'LD HL,9100H', 'LXI H,9100H'],
  ['22 00 91', 'LD (9100H),HL', 'SHLD 9100H'],
  ['10 FE', 'DJNZ 9000H', 'DJNZ 9000H'],
  ['18 F6', 'JR 8FF8H', 'JR 8FF8H'],
  ['20 05', 'JR NZ,9007H', 'JR NZ,9007H'],
  ['DB 11', 'IN A,(11H)', 'IN 11H'],
  ['D3 FF', 'OUT (0FFH),A', 'OUT 0FFH'],
  ['D2 3F F3', 'JP NC,0F33FH', 'JNC 0F33FH'],
  ['C3 00 01', 'JP 0100H', 'JMP 0100H'],
  ['CD 05 00', 'CALL 0005H', 'CALL 0005H'],
  ['C4 05 00', 'CALL NZ,0005H', 'CNZ 0005H'],
  ['C9', 'RET', 'RET'],
  ['D8', 'RET C', 'RC'],
  ['7E', 'LD A,(HL)', 'MOV A,M'],
  ['70', 'LD (HL),B', 'MOV M,B'],
  ['76', 'HALT', 'HLT'],
  ['3E 0D', 'LD A,0DH', 'MVI A,0DH'],
  ['36 E5', 'LD (HL),0E5H', 'MVI M,0E5H'],
  ['0A', 'LD A,(BC)', 'LDAX B'],
  ['32 00 C0', 'LD (0C000H),A', 'STA 0C000H'],
  ['2A 06 00', 'LD HL,(0006H)', 'LHLD 0006H'],
  ['09', 'ADD HL,BC', 'DAD B'],
  ['13', 'INC DE', 'INX D'],
  ['35', 'DEC (HL)', 'DCR M'],
  ['86', 'ADD A,(HL)', 'ADD M'],
  ['E6 7F', 'AND 7FH', 'ANI 7FH'],
  ['FE 41', 'CP 41H', 'CPI 41H'],
  ['F5', 'PUSH AF', 'PUSH PSW'],
  ['E1', 'POP HL', 'POP H'],
  ['E3', 'EX (SP),HL', 'XTHL'],
  ['EB', 'EX DE,HL', 'XCHG'],
  ['E9', 'JP (HL)', 'PCHL'],
  ['F9', 'LD SP,HL', 'SPHL'],
  ['F7', 'RST 30H', 'RST 6'],
  ['2F', 'CPL', 'CMA'],
  ['17', 'RLA', 'RAL'],
  ['08', "EX AF,AF'", "EX AF,AF'"],
  ['D9', 'EXX', 'EXX'],
  ['CB 7E', 'BIT 7,(HL)', 'BIT 7,(HL)'],
  ['CB 11', 'RL C', 'RL C'],
  ['ED B0', 'LDIR', 'LDIR'],
  ['ED B2', 'INIR', 'INIR'],
  ['ED 73 B6 00', 'LD (00B6H),SP', 'LD (00B6H),SP'],
  ['ED 57', 'LD A,I', 'LD A,I'],
  ['ED 45', 'RETN', 'RETN'],
  ['ED 4D', 'RETI', 'RETI'],
  ['ED 56', 'IM 1', 'IM 1'],
  ['ED 78', 'IN A,(C)', 'IN A,(C)'],
  ['ED 42', 'SBC HL,BC', 'SBC HL,BC'],
  ['DD 21 34 12', 'LD IX,1234H', 'LD IX,1234H'],
  ['DD 7E 05', 'LD A,(IX+05H)', 'LD A,(IX+05H)'],
  ['FD 77 FE', 'LD (IY-02H),A', 'LD (IY-02H),A'],
  ['DD 66 03', 'LD H,(IX+03H)', 'LD H,(IX+03H)'],
  ['DD 7C', 'LD A,IXH', 'LD A,IXH'],
  ['DD 36 02 99', 'LD (IX+02H),99H', 'LD (IX+02H),99H'],
  ['DD CB 04 46', 'BIT 0,(IX+04H)', 'BIT 0,(IX+04H)'],
  ['FD CB FF 1E', 'RR (IY-01H)', 'RR (IY-01H)'],
  ['DD E5', 'PUSH IX', 'PUSH IX'],
  ['DD E9', 'JP (IX)', 'JP (IX)'],
  ['DD 09', 'ADD IX,BC', 'ADD IX,BC'],
  ['DD 34 07', 'INC (IX+07H)', 'INC (IX+07H)'],
];
let bad = 0;
for (const [hex, zi, in_] of T) {
  const b = hex.split(' ').map(x => parseInt(x, 16));
  const get = a => b[a - 0x9000] ?? 0;
  const dz = z80dis(get, 0x9000, false), di = z80dis(get, 0x9000, true);
  const ok = dz.text === zi && di.text === in_ && dz.len === b.length && di.len === b.length;
  if (!ok) { bad++; console.log('BAD', hex, '|', dz.text, dz.len, '|', di.text, di.len, '| want', zi, '/', in_, b.length); }
}
// every opcode decodes with a length 1-4
let lens = 0;
for (const pre of [[], [0xCB], [0xED], [0xDD], [0xFD], [0xDD, 0xCB, 0x01]]) {
  for (let o = 0; o < 256; o++) {
    const b = pre.concat([o, 0x12, 0x34, 0x56]);
    const d = z80dis(a => b[a] ?? 0, 0, false);
    if (d.len < 1 || d.len > 4 || !d.text || /undefined|NaN/.test(d.text)) { lens++; if (lens < 10) console.log('LEN', pre, o.toString(16), d); }
  }
}
console.log(T.length + ' vectors, ' + bad + ' wrong; all opcodes: ' + lens + ' bad');
process.exit(bad || lens ? 1 : 0);
