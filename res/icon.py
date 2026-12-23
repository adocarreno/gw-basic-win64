"""Draws gwbasic.ico: "Ok" and the cursor on a blue screen, in square points like the letters of 1983.

usage: python -I res/icon.py [preview.png]
"""
import os, struct, sys, zlib
ART = ['................', '................', '..####..#.......', '.##..##.#.......', '.##..##.#..##...', '.##..##.#.##....', '.##..##.###.....',
       '.##..##.#.##....', '..####..#..##...', '................', '................', '.oooo...........', '.oooo...........', '................', '................', '................']
COLOR = {'.': (0, 0, 170, 255), '#': (255, 255, 255, 255), 'o': (255, 255, 85, 255)}


def picture(n):                             # n x n points with rounded corners
    r = max(1, n // 10); out = bytearray()
    for y in range(n):
        out.append(0)
        for x in range(n):
            dx, dy = max(r - x, x - (n - 1 - r), 0), max(r - y, y - (n - 1 - r), 0)
            out += bytes(COLOR[ART[y * 16 // n][x * 16 // n]] if dx * dx + dy * dy <= r * r else (0, 0, 0, 0))
    chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', n, n, 8, 6, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(bytes(out), 9)) + chunk(b'IEND', b'')


sizes = [16, 24, 32, 48, 64, 256]; pics = [picture(n) for n in sizes]
at = 6 + 16 * len(sizes); head = struct.pack('<HHH', 0, 1, len(sizes))
for n, p in zip(sizes, pics): head += struct.pack('<BBBBHHII', n % 256, n % 256, 0, 0, 1, 32, len(p), at); at += len(p)
open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'gwbasic.ico'), 'wb').write(head + b''.join(pics))
if len(sys.argv) > 1: open(sys.argv[1], 'wb').write(pics[-1])
