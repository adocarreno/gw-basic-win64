"""Decode the Sixel images in terminal output onto one picture. Used by console.py."""
import re, struct, zlib


class Picture:
    def __init__(self, cols, rows, cw=10, ch=20):
        self.cw, self.ch, self.w, self.h = cw, ch, cols * cw, rows * ch
        self.px = [[(0, 0, 0)] * self.w for _ in range(self.h)]; self.images = 0

    def feed(self, raw):
        """Images sit where the last CSI row;column H put the cursor."""
        for m in re.finditer(rb'\x1b\[(\d+);(\d+)H(?:\x1b\[[0-9;?]*[a-zA-Z])*\x1bP[0-9;]*q(.*?)\x1b\\', raw, re.S): self.image((int(m[2]) - 1) * self.cw, (int(m[1]) - 1) * self.ch, m[3])

    def image(self, x0, y0, data):
        self.images += 1; colors = {}; c = (0, 0, 0); x = y = 0
        for m in re.finditer(rb'#(\d+);2;(\d+);(\d+);(\d+)|#(\d+)|!(\d+)([?-~])|([?-~])|(\$)|(-)|"[\d;]*', data):
            if m[1]: colors[int(m[1])] = tuple(round(int(v) * 2.55) for v in m.group(2, 3, 4))
            elif m[5]: c = colors[int(m[5])]
            elif m[9]: x = 0
            elif m[10]: x = 0; y += 6
            elif m[7] or m[8]:
                n = int(m[6] or 1); bits = (m[7] or m[8])[0] - 63
                for k in range(6):
                    if bits >> k & 1: self.px[y0 + y + k][x0 + x:x0 + x + n] = [c] * n
                x += n
        assert len(self.px) == self.h and all(len(r) == self.w for r in self.px), 'an image leaves the window'

    def png(self, name):
        chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
        rows = b''.join(b'\0' + bytes(v for p in r for v in p) for r in self.px)
        open(name, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', self.w, self.h, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b''))


def main():
    """The picture must arrive point by point, centered, at the largest whole size, in every window and cell size."""
    import os, random, subprocess
    exe = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'build', 'sixel_test.exe'); r = random.Random(1); bad = 0
    RGB = [(0, 0, 0), (0, 171, 0), (171, 0, 0), (255, 255, 84)]
    for cols, rows, cw, ch, pw in ((80, 25, 10, 20, 320), (80, 25, 10, 20, 640), (120, 30, 10, 20, 320), (100, 30, 9, 19, 640), (80, 25, 7, 14, 640), (200, 50, 10, 20, 320), (80, 25, 8, 16, 320), (90, 28, 12, 25, 640)):
        px = bytearray(128000)
        for _ in range(60):
            x, y, w, h, c = r.randrange(pw), r.randrange(200), r.randrange(1, 90), r.randrange(1, 40), r.randrange(4)
            for i in range(y, min(y + h, 200)): px[i * 640 + x:i * 640 + min(x + w, pw)] = bytes([c]) * (min(x + w, pw) - x)
        out = subprocess.run([exe, *map(str, (cols, rows, cw, ch, pw))], input=bytes(px), capture_output=True).stdout.split(b'|||')
        p = Picture(cols, rows, cw, ch); m = 1; ok = True
        while m < 6 and 320 * (m + 1) <= cols * cw and -(-200 * (m + 1) // 6) * 6 <= rows * ch: m += 1
        w, h = 320 * m, 200 * m; x0 = (cols - -(-w // cw)) // 2 * cw; y0 = (rows - -(-h // ch)) // 2 * ch
        for step, raw in enumerate(out):
            if step:
                for x in range(640): px[64000 + x] = x & 1
            p.feed(raw)
            for y in range(h): ok = ok and all(max(abs(a - b) for a, b in zip(p.px[y0 + y][x0 + x], RGB[px[y // m * 640 + x * pw // w]])) < 3 for x in range(w))
        ok = ok and out[0].count(b'\x1bP') > 1 == out[1].count(b'\x1bP');        # only the strip that changed
        bad += not ok
        print('ok  ' if ok else 'FAIL', f'{pw} x 200 points in {cols} x {rows} cells of {cw} x {ch}: {w} x {h}, {len(out[0])} and {len(out[1])} bytes')
    raise SystemExit(bad)


if __name__ == '__main__': main()
