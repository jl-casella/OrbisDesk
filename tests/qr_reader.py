#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""A small, independent QR Code reader for host tests: reads a module matrix back to bytes.

It reads the format bits (both copies), the version bits, rebuilds the function patterns, unmasks, reads the
zigzag, de-interleaves the blocks, checks every block's Reed-Solomon syndromes with Horner evaluation at the
generator's roots (not by recomputing the encoder's remainder), and parses byte-mode segments. Only what
native/hw_qr.h emits needs to be read: byte mode, levels L and M.
"""

ECC_PER_BLOCK = {
    'L': [None, 7, 10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24, 26, 30, 22, 24, 28, 30, 28, 28],
    'M': [None, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24, 28, 28, 26, 26, 26],
}
BLOCKS = {
    'L': [None, 1, 1, 1, 1, 1, 2, 2, 2, 2, 4, 4, 4, 4, 4, 6, 6, 6, 6, 7, 8],
    'M': [None, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16],
}
# ISO/IEC 18004 table of alignment pattern centres, versions 1..20
ALIGNMENT = [None, [], [6, 18], [6, 22], [6, 26], [6, 30], [6, 34], [6, 22, 38], [6, 24, 42], [6, 26, 46],
             [6, 28, 50], [6, 30, 54], [6, 32, 58], [6, 34, 62], [6, 26, 46, 66], [6, 26, 48, 70],
             [6, 26, 50, 74], [6, 30, 54, 78], [6, 30, 56, 82], [6, 30, 58, 86], [6, 34, 62, 90]]


class Unreadable(Exception):
    pass


def _gf_tables():
    exp, log, x = [0] * 512, [0] * 256, 1
    for i in range(255):
        exp[i], log[x] = x, i
        x <<= 1
        if x & 0x100:
            x ^= 0x11d
    for i in range(255, 512):
        exp[i] = exp[i - 255]
    return exp, log


EXP, LOG = _gf_tables()


def _format_valid(word):
    """BCH(15,5): the 15-bit word, unmasked, must be a multiple of the generator 0x537."""
    rem = word ^ 0x5412
    for i in range(14, 9, -1):
        if rem >> i & 1:
            rem ^= 0x537 << (i - 10)
    return rem == 0


def _mask(m, x, y):
    return [(x + y) % 2 == 0, y % 2 == 0, x % 3 == 0, (x + y) % 3 == 0, (x // 3 + y // 2) % 2 == 0,
            x * y % 2 + x * y % 3 == 0, (x * y % 2 + x * y % 3) % 2 == 0, ((x + y) % 2 + x * y % 3) % 2 == 0][m]


def read(matrix):
    """matrix: list of rows of 0/1 (1 = dark), without the quiet zone. Returns (bytes, version, level, mask)."""
    size = len(matrix)
    if size < 21 or (size - 17) % 4 or any(len(row) != size for row in matrix):
        raise Unreadable('not a QR size')
    version = (size - 17) // 4
    if version > 20:
        raise Unreadable('version above 20')
    at = lambda x, y: matrix[y][x]
    first = [at(8, i) for i in range(6)] + [at(8, 7), at(8, 8), at(7, 8)] + [at(14 - i, 8) for i in range(9, 15)]
    second = [at(size - 1 - i, 8) for i in range(8)] + [at(8, size - 15 + i) for i in range(8, 15)]
    words = [sum(bit << i for i, bit in enumerate(bits)) for bits in (first, second)]
    if words[0] != words[1] or not _format_valid(words[0]):
        raise Unreadable('format bits')
    data = (words[0] ^ 0x5412) >> 10
    level = {1: 'L', 0: 'M'}.get(data >> 3)
    if level is None:
        raise Unreadable('level other than L or M')
    mask = data & 7
    if version >= 7:
        bits = sum(at(size - 11 + i % 3, i // 3) << i for i in range(18))
        bits2 = sum(at(i // 3, size - 11 + i % 3) << i for i in range(18))
        if bits != bits2 or bits >> 12 != version:
            raise Unreadable('version bits')
    function = [[False] * size for _ in range(size)]

    def mark(x0, y0, w, h):
        for y in range(max(0, y0), min(size, y0 + h)):
            for x in range(max(0, x0), min(size, x0 + w)):
                function[y][x] = True

    mark(0, 0, 9, 9)
    mark(size - 8, 0, 8, 9)
    mark(0, size - 8, 9, 8)
    mark(6, 0, 1, size)
    mark(0, 6, size, 1)
    centres = ALIGNMENT[version]
    for cy in centres:
        for cx in centres:
            if (cx, cy) in ((6, 6), (6, size - 7), (size - 7, 6)):
                continue
            mark(cx - 2, cy - 2, 5, 5)
    if version >= 7:
        mark(size - 11, 0, 3, 6)
        mark(0, size - 11, 6, 3)
    bits = []
    right = size - 1
    while right >= 1:
        if right == 6:
            right = 5
        for vert in range(size):
            for j in (0, 1):
                x = right - j
                y = size - 1 - vert if ((right + 1) & 2) == 0 else vert
                if not function[y][x]:
                    bits.append(at(x, y) ^ _mask(mask, x, y))
        right -= 2
    codewords = [sum(bits[i * 8 + k] << (7 - k) for k in range(8)) for i in range(len(bits) // 8)]
    nblocks, ecc = BLOCKS[level][version], ECC_PER_BLOCK[level][version]
    total = len(codewords)
    short_len = total // nblocks
    short_blocks = nblocks - total % nblocks
    lengths = [short_len - ecc + (0 if b < short_blocks else 1) for b in range(nblocks)]
    blocks = [[] for _ in range(nblocks)]
    pos = 0
    for i in range(max(lengths)):
        for b in range(nblocks):
            if i < lengths[b]:
                blocks[b].append(codewords[pos])
                pos += 1
    for i in range(ecc):
        for b in range(nblocks):
            blocks[b].append(codewords[pos])
            pos += 1
    for block in blocks:
        for root in range(ecc):  # every syndrome S_i = c(alpha^i) is zero for a valid block
            value = 0
            for c in block:
                value = (EXP[LOG[value] + root] if value else 0) ^ c
            if value:
                raise Unreadable('Reed-Solomon syndrome')
    data = [c for b in range(nblocks) for c in blocks[b][:lengths[b]]]
    stream = ''.join(format(c, '08b') for c in data)
    if stream[:4] != '0100':
        raise Unreadable('not byte mode')
    count_bits = 8 if version < 10 else 16
    count = int(stream[4:4 + count_bits], 2)
    start = 4 + count_bits
    if start + count * 8 > len(stream):
        raise Unreadable('count past the data')
    payload = bytes(int(stream[start + i * 8:start + i * 8 + 8], 2) for i in range(count))
    return payload, version, level, mask
