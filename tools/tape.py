"""Cassette tapes of the DSM-1 for the DPI (step 19b): the .DTP format ("bytes with gaps") and WAV.

    python tools/tape.py info  TAPE.DTP               # blocks, gaps, MIKOS block headers and checksums
    python tools/tape.py wav2dtp in.wav out.DTP       # demodulate a recording (WAV, any rate, 8/16 bit, stereo)
    python tools/tape.py dtp2wav in.DTP out.wav       # a WAV to play into a real SAPI (48 kHz, 16 bit)

MP3: convert it to WAV first, e.g. with SAPIemu (load the tape, "Save as WAV" / --tape-export).

.DTP (little endian): "DPITAPE" + version byte 1, then blocks:
    u32 gap_us      tape time before the first byte of the block, from the end of the previous block (or the start)
    u16 count       bytes in the block (1..65535)
    u8  frame_bits  bits of one character on the line (start + data + parity + stop), 11 for MIKOS (8N2)
    count bytes     back to back at 2400 Bd
The DPI plays the bytes into the UART of the emulated DSM-1 at their time while the motor relay is on (KAZ, RD = 1)
and records them the same way (KAZ, RD = 0). Gaps are tape time (the tape stands while the motor is off).

The demodulator follows SAPIemu src/chips/tape_deck.cpp (TapeDeck::demodulate): zero crossings with a Schmitt
trigger at 25 % of the envelope, the first long interval after the lead-in tone is the start of a start bit, then
every bit is decided by comparing its two halves, the bit grid follows the crossings in the middle of the bits.
The modulation (docs/software/kazeta.md in SAPIemu): line level XOR the 2400 Hz clock, one period per bit.
"""
import math
import struct
import sys
import wave

BAUD = 2400
MAGIC = b'DPITAPE\x01'


# ---------------------------------------------------------------- .DTP

def read_dtp(path):
    data = open(path, 'rb').read()
    if data[:8] != MAGIC:
        sys.exit('%s: not a DPI tape' % path)
    blocks, i = [], 8
    while i + 7 <= len(data):
        gap, n, fb = struct.unpack_from('<IHB', data, i)
        i += 7
        blocks.append((gap, fb, data[i:i + n]))
        i += n
    return blocks


def write_dtp(path, blocks):
    with open(path, 'wb') as f:
        f.write(MAGIC)
        for gap, fb, b in blocks:
            for k in range(0, len(b), 65535):           # split very long blocks (gap 0 = back to back)
                f.write(struct.pack('<IHB', gap if k == 0 else 0, len(b[k:k + 65535]), fb))
                f.write(b[k:k + 65535])


# ---------------------------------------------------------------- WAV -> line -> bytes

def read_wav(path):
    with wave.open(path, 'rb') as w:
        ch, width, rate, n = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
        raw = w.readframes(n)
    if width == 1:
        vals = [(b - 128) * 256 for b in raw]
    elif width == 2:
        vals = list(struct.unpack('<%dh' % (len(raw) // 2), raw))
    elif width == 3:
        vals = [int.from_bytes(raw[i:i + 3], 'little', signed=True) >> 8 for i in range(0, len(raw), 3)]
    else:
        vals = [v >> 16 for v in struct.unpack('<%di' % (len(raw) // 4), raw)]
    if ch > 1:
        vals = [sum(vals[i:i + ch]) // ch for i in range(0, len(vals), ch)]
    return rate, vals


def demodulate(rate, samples):
    """the serial line as edges [(sample position, level)], as SAPIemu TapeDeck::demodulate"""
    n = len(samples)
    T = rate / BAUD
    us = 1e6 / rate
    hp = [0] * n
    cr = []
    dc = env = 0.0
    dc_k = 1.0 - math.exp(-1.0 / (rate * 0.005))
    env_decay = math.exp(-1.0 / (rate * 0.02))
    state = 0
    for i, s in enumerate(samples):
        v = s - dc
        dc += (s - dc) * dc_k
        hp[i] = v
        a = abs(v)
        env = a if a > env else env * env_decay
        th = max(env * 0.25, 300)
        ns = 1 if v > th else (-1 if v < -th else state)
        if ns != state and ns != 0:
            if state != 0:
                cr.append(float(i))
            state = ns
    pre = [0.0] * (n + 1)                   # prefix sums for the integrals
    acc = 0.0
    for i, v in enumerate(hp):
        acc += v
        pre[i + 1] = acc

    def integ(a, b):
        i0 = 0 if a <= 0 else min(n, math.ceil(a))
        i1 = 0 if b <= 0 else min(n, math.ceil(b))
        return pre[i1] - pre[i0] if i1 > i0 else 0.0

    import bisect
    line = [(0.0, 1)]
    k = 0
    while k + 1 < len(cr):
        j = k
        while j + 1 < len(cr) and (cr[j + 1] - cr[j]) * us <= 312:
            j += 1
        if j + 1 >= len(cr):
            break
        if (cr[j + 1] - cr[j]) * us > 1000:  # a gap before any data: the next burst
            k = j + 1
            continue
        b = (cr[j] + cr[j + 1]) * 0.5
        pol = 1 if integ(b, b + T * 0.5) - integ(b + T * 0.5, b + T) < 0 else -1
        level, period = 1, T
        while True:
            dd = (integ(b, b + period * 0.5) - integ(b + period * 0.5, b + period)) * pol
            bit = 1 if dd > 0 else 0
            if bit != level:
                line.append((b, bit))
                level = bit
            mid = b + period * 0.5
            ci = bisect.bisect_left(cr, mid - period * 0.25)
            if ci < len(cr) and abs(cr[ci] - mid) < period * 0.25:
                e = cr[ci] - mid
                b += e * 0.3
                period = min(max(period + e * 0.02, T * 0.9), T * 1.1)
            nxt = b + period
            c2 = bisect.bisect_left(cr, nxt)
            if c2 >= len(cr) or cr[c2] - nxt > period * 1.5:   # silence: the end of the burst
                if level != 1:
                    line.append((nxt, 1))
                k = c2
                break
            b = nxt
    return line


def frame(rate, line, data_bits=8, stop_bits=2):
    """UART characters on the line: [(start in samples, byte, framing ok)]"""
    import bisect
    T = rate / BAUD
    at = [e[0] for e in line]

    def level(p):
        i = bisect.bisect_right(at, p) - 1
        return line[i][1] if i >= 0 else 1

    chars, scan = [], 0.0
    while True:
        i = bisect.bisect_left(at, scan)
        while i < len(line) and line[i][1] != 0:
            i += 1
        if i >= len(line):
            break
        s = line[i][0]
        if level(s + T * 0.5) != 0:         # a glitch, not a start bit
            scan = s + T * 0.5
            continue
        v = 0
        for k in range(data_bits):
            if level(s + T * (1.5 + k)):
                v |= 1 << k
        end = s + T * (1 + data_bits + 0.5)
        chars.append((s, v, level(end) == 1))
        scan = end
    return chars


def wav2dtp(src, dst):
    rate, samples = read_wav(src)
    print('%s: %d Hz, %.1f s' % (src, rate, len(samples) / rate))
    line = demodulate(rate, samples)
    chars = frame(rate, line)
    T = rate / BAUD
    blocks, cur, last_end, prev_end = [], None, 0.0, 0.0
    for s, v, ok in chars:
        if cur is not None and s - last_end < T * 0.5:        # back to back: the same block
            cur[2].append(v)
        else:
            gap_us = int(round((s - (last_end if cur is not None else 0.0)) / rate * 1e6))
            cur = [gap_us, 11, bytearray([v])]
            blocks.append(cur)
        last_end = s + T * 11
    bad = sum(1 for c in chars if not c[2])
    write_dtp(dst, [(g, fb, bytes(b)) for g, fb, b in blocks])
    print('%d characters in %d blocks, %d framing errors -> %s' % (len(chars), len(blocks), bad, dst))


# ---------------------------------------------------------------- .DTP -> WAV

def dtp2wav(src, dst, rate=48000):
    blocks = read_dtp(src)
    per_bit = rate // BAUD                  # 20 samples per bit at 48 kHz, as SAPIemu recommends
    amp = 12000
    out = bytearray()

    def bit(level):
        for k in range(per_bit):
            clk = 0 if k < per_bit // 2 else 1
            out.extend(struct.pack('<h', amp if (level ^ clk) else -amp))

    for _ in range(BAUD // 2):              # 0.5 s lead-in tone (line idle)
        bit(1)
    for gap, fb, data in blocks:
        for _ in range(int(gap * BAUD / 1e6)):   # the gaps as idle tone, never silence (kazeta.md 1)
            bit(1)
        for v in data:
            bit(0)
            for k in range(8):
                bit((v >> k) & 1)
            for _ in range(fb - 9):
                bit(1)
    for _ in range(BAUD // 2):
        bit(1)
    with wave.open(dst, 'wb') as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(bytes(out))
    print('%s: %.1f s -> %s' % (src, len(out) / 2 / rate, dst))


# ---------------------------------------------------------------- info

def info(path):
    blocks = read_dtp(path)
    t = 0.0
    total = 0
    for i, (gap, fb, b) in enumerate(blocks):
        t += gap / 1e6
        desc = ''
        if len(b) >= 273 and b[:3] == b'\x10\x10\x10':  # a MIKOS block (docs/software/kazeta.md 2 in SAPIemu)
            typ = b[3]
            ok = sum(b[3:272]) & 0xFF == b[272]
            name = bytes((c & 0x3F) | (0x40 if (c & 0x3F) < 0x20 else 0) if c != 0x20 else 0x20 for c in b[259:270])
            desc = 'MIKOS type %02X block %02X file %02X %s checksum %s' % (
                typ, b[270], b[271], name.decode('ascii', 'replace'), 'OK' if ok else 'BAD')
            if typ == 0x01:
                desc += ' "%s"' % b[4:4 + 64].split(b'\x00')[0].decode('ascii', 'replace').strip()
        print('%3d  at %7.3f s  gap %6.0f ms  %5d bytes  %s' % (i, t, gap / 1000, len(b), desc))
        t += len(b) * fb / BAUD
        total += len(b)
    print('%d blocks, %d bytes, %.1f s' % (len(blocks), total, t))


if __name__ == '__main__':
    a = sys.argv[1:]
    if len(a) == 2 and a[0] == 'info':
        info(a[1])
    elif len(a) == 3 and a[0] == 'wav2dtp':
        wav2dtp(a[1], a[2])
    elif len(a) == 3 and a[0] == 'dtp2wav':
        dtp2wav(a[1], a[2])
    else:
        sys.exit(__doc__)
