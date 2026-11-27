"""Decodes the QR codes QRTest.exe prints (rows of 0/1) and checks them: finder patterns, timing,
both format copies, version info, Reed-Solomon syndromes of every block, and the text itself.
usage: python qr_check.py codes.txt"""
import sys

# GF(256) with x^8+x^4+x^3+x^2+1
EXP, LOG = [0] * 512, [0] * 256
x = 1
for i in range(255):
    EXP[i] = x; LOG[x] = i
    x <<= 1
    if x & 0x100: x ^= 0x11D
for i in range(255, 512): EXP[i] = EXP[i - 255]

def gmul(a, b):
    return 0 if a == 0 or b == 0 else EXP[LOG[a] + LOG[b]]

# level M tables (ISO 18004 table 9): version -> (ecc per block, [data lengths of the blocks])
BLOCKS = {1: (10, [16]), 2: (16, [28]), 3: (26, [44]), 4: (18, [32, 32]), 5: (24, [43, 43]), 6: (16, [27] * 4),
          7: (18, [31] * 4), 8: (22, [38, 38, 39, 39]), 9: (22, [36] * 3 + [37] * 2), 10: (26, [43] * 4 + [44])}
ALIGN = {1: [], 2: [6, 18], 3: [6, 22], 4: [6, 26], 5: [6, 30], 6: [6, 34], 7: [6, 22, 38], 8: [6, 24, 42], 9: [6, 26, 46], 10: [6, 28, 50]}
MASKS = [lambda r, c: (r + c) % 2 == 0, lambda r, c: r % 2 == 0, lambda r, c: c % 3 == 0, lambda r, c: (r + c) % 3 == 0,
         lambda r, c: (r // 2 + c // 3) % 2 == 0, lambda r, c: (r * c) % 2 + (r * c) % 3 == 0,
         lambda r, c: ((r * c) % 2 + (r * c) % 3) % 2 == 0, lambda r, c: ((r + c) % 2 + (r * c) % 3) % 2 == 0]

def bch_format(data5):
    v = data5 << 10
    for i in range(14, 9, -1):
        if v & (1 << i): v ^= 0b10100110111 << (i - 10)
    return ((data5 << 10) | v) ^ 0b101010000010010

def check(text, m):
    n = len(m); ver = (n - 17) // 4
    assert n == 17 + 4 * ver and all(len(r) == n for r in m), 'not square / bad size'
    fn = [[False] * n for _ in range(n)]
    def mark(r0, c0, h, w):
        for r in range(max(0, r0), min(n, r0 + h)):
            for c in range(max(0, c0), min(n, c0 + w)): fn[r][c] = True
    # finders: 7x7 rings with a 3x3 core
    for (r0, c0) in [(0, 0), (0, n - 7), (n - 7, 0)]:
        for r in range(7):
            for c in range(7):
                ring = max(abs(r - 3), abs(c - 3))
                assert m[r0 + r][c0 + c] == (ring != 2), 'finder at %d,%d' % (r0, c0)
        mark(r0 - 1, c0 - 1, 9, 9)
    for i in range(8, n - 8):
        assert m[6][i] == (i % 2 == 0) and m[i][6] == (i % 2 == 0), 'timing'
    mark(6, 0, 1, n); mark(0, 6, n, 1)
    al = ALIGN[ver]
    for r in al:
        for c in al:
            if (r, c) in [(6, 6), (6, al[-1]), (al[-1], 6)]: continue
            for dr in range(-2, 3):
                for dc in range(-2, 3):
                    assert m[r + dr][c + dc] == (max(abs(dr), abs(dc)) != 1), 'alignment %d,%d' % (r, c)
            mark(r - 2, c - 2, 5, 5)
    # format: copy 1 around the top-left finder, copy 2 split at the other two (ISO 18004 fig. 25)
    seq1 = [(8, 0), (8, 1), (8, 2), (8, 3), (8, 4), (8, 5), (8, 7), (8, 8), (7, 8), (5, 8), (4, 8), (3, 8), (2, 8), (1, 8), (0, 8)]
    seq2 = [(n - 1, 8), (n - 2, 8), (n - 3, 8), (n - 4, 8), (n - 5, 8), (n - 6, 8), (n - 7, 8),
            (8, n - 8), (8, n - 7), (8, n - 6), (8, n - 5), (8, n - 4), (8, n - 3), (8, n - 2), (8, n - 1)]
    # bit 14 (most significant) first
    f1 = sum(m[r][c] << (14 - i) for i, (r, c) in enumerate(seq1))
    f2 = sum(m[r][c] << (14 - i) for i, (r, c) in enumerate(seq2))
    assert f1 == f2, 'format copies differ'
    match = [d for d in range(32) if bch_format(d) == f1]
    assert match, 'format bits are not a valid BCH codeword: %s' % bin(f1)
    ecl, mask = match[0] >> 3, match[0] & 7
    assert ecl == 0, 'not level M'
    assert m[n - 8][8], 'dark module'
    for (r, c) in seq1 + seq2: fn[r][c] = True
    fn[n - 8][8] = True
    if ver >= 7:
        v = ver << 12
        for i in range(17, 11, -1):
            if v & (1 << i): v ^= 0x1F25 << (i - 12)
        vbits = (ver << 12) | v
        for i in range(18):
            r, c = i // 3, n - 11 + i % 3
            assert m[r][c] == bool(vbits >> i & 1) and m[c][r] == bool(vbits >> i & 1), 'version info'
            fn[r][c] = fn[c][r] = True
    # data: zigzag pairs of columns from the bottom right, skipping the vertical timing column
    bits = []
    col = n - 1; up = True
    while col > 0:
        if col == 6: col -= 1
        rows = range(n - 1, -1, -1) if up else range(n)
        for r in rows:
            for c in (col, col - 1):
                if not fn[r][c]:
                    bits.append(int(m[r][c]) ^ int(MASKS[mask](r, c)))
        up = not up; col -= 2
    words = [int(''.join(map(str, bits[i:i + 8])), 2) for i in range(0, len(bits) - 7, 8)]
    ecc, lens = BLOCKS[ver]
    nb = len(lens)
    total = sum(lens) + ecc * nb
    assert len(words) >= total, 'too few codewords'
    data_blocks = [[] for _ in range(nb)]
    k = 0
    for i in range(max(lens)):
        for b in range(nb):
            if i < lens[b]: data_blocks[b].append(words[k]); k += 1
    ecc_blocks = [[] for _ in range(nb)]
    for i in range(ecc):
        for b in range(nb): ecc_blocks[b].append(words[k]); k += 1
    for b in range(nb):
        cw = data_blocks[b] + ecc_blocks[b]
        for j in range(ecc):  # syndromes: the codeword polynomial at alpha^j is 0
            s = 0
            for byte in cw: s = gmul(s, EXP[j]) ^ byte
            assert s == 0, 'block %d syndrome %d' % (b, j)
    data = sum(data_blocks, [])
    bs = ''.join(format(w, '08b') for w in data)
    assert bs[:4] == '0100', 'not byte mode'
    cbits = 8 if ver <= 9 else 16
    count = int(bs[4:4 + cbits], 2)
    out = bytes(int(bs[4 + cbits + 8 * i:12 + cbits + 8 * i], 2) for i in range(count)).decode('latin-1')
    assert out == text, 'decoded %r' % out
    return ver, mask

codes, cur, rows = [], None, []
for line in open(sys.argv[1]).read().splitlines():
    if line.startswith('TEXT '): cur, rows = line[5:], []
    elif line == 'END': codes.append((cur, [[c == '1' for c in r] for r in rows]))
    elif cur is not None: rows.append(line.strip())
for text, m in codes:
    ver, mask = check(text, m)
    print('ok  version %2d  mask %d  %s' % (ver, mask, text[:60]))
print('all %d codes decode' % len(codes))
