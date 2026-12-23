"""The few MS-DOS calls that GIODSK.ASM makes, on a disk that is a Python dictionary {'NAME.EXT': bytearray}."""
F_MODE, F_FCB, F_ORCT, SQO, RND = 6, 7, 47, 2, 4            # offsets in a file block (MSDOSU)


def match(name, pat): return all(p == '?' or p == n for n, p in zip(name, pat))
def fcb_name(name): b, _, e = name.upper().partition('.'); return b.ljust(8)[:8] + e.ljust(3)[:3]
def plain(n): e = n[8:].rstrip(); return n[:8].rstrip() + ('.' + e if e else '')


class Dos:
    def __init__(self, cpu):
        self.c = cpu; self.disk = {}; self.count = 128; cpu.interrupt = self.call
        from asmref import ORIGINAL

        def writs(c): self.count = c.a.dmem[c.g['SI'] + F_ORCT]; return ORIGINAL
        cpu.stub('$WRITS', writs); self.out = bytearray()

    def reset(self, disk): self.disk = {k.upper(): bytearray(v) for k, v in (disk or {}).items()}; self.dma = 0; self.found = []

    def call(self):
        c = self.c; g = c.g; M = c.a.dmem; ah = g['AX'] >> 8; f = g['DX']
        name = ''.join(map(chr, M[f + 1:f + 12])).upper(); key = plain(name)
        num = lambda a, n: int.from_bytes(M[a:a + n], 'little')

        def size(n): M[f + 16:f + 20] = n.to_bytes(4, 'little')
        al = 0
        if ah in (13, 14, 16): pass
        elif ah == 25: al = 0
        elif ah == 6: self.out.append(f & 255); return                          # CONS:
        elif ah == 26: self.dma = f
        elif ah in (15, 22):                                                    # open, create
            if ah == 22: self.disk[key] = bytearray()
            if '?' in name: key = next((n for n in sorted(self.disk) if match(fcb_name(n), name)), key)
            if key not in self.disk: al = 255
            else:
                M[f] = M[f] or 1; size(len(self.disk[key])); b = f - F_FCB
                if f != c.sym('FILNAM') and M[b + F_MODE] == RND: M[b + 194:b + 194 + num(b + 185, 2)] = bytes(num(b + 185, 2))
        elif ah in (17, 18):                                                    # search
            if ah == 17: self.found = [n for n in sorted(self.disk) if match(fcb_name(n), name)]
            if not self.found: al = 255
            else: d = self.dma; M[d] = 1; M[d + 1:d + 12] = fcb_name(self.found.pop(0)).encode('latin1')
        elif ah == 19:                                                          # delete
            l = [n for n in self.disk if match(fcb_name(n), name)]; al = 0 if l else 255
            for n in l: del self.disk[n]
        elif ah == 23:                                                          # rename
            new = plain(''.join(map(chr, M[f + 17:f + 28])).upper())
            if new in self.disk or key not in self.disk: al = 255
            else: self.disk[new] = self.disk.pop(key)
        elif ah == 33:                                                          # random read
            t = self.disk[key]; at = num(f + 33, 3) * 128; s = t[at:at + 128]
            al = 0 if len(s) == 128 else 3 if s else 1
            if s: M[self.dma:self.dma + 128] = s.ljust(128, b'\0')
        elif ah == 34:                                                          # random write
            t = self.disk[key]; at = num(f + 33, 3) * 128; n = 128; seq = M[f - F_FCB + F_MODE] == SQO
            if seq: n = self.count                                              # without what is behind the Ctrl-Z
            if len(t) < at: t.extend(bytes(at - len(t)))
            t[at:at + n] = M[self.dma:self.dma + n]
            if seq: del t[at + n:]
            size(max(len(t), num(f + 16, 4)))
        elif ah == 39:                                                          # block read
            r = num(f + 14, 2); at = num(f + 33, 4 if r < 64 else 3) * r; s = self.disk[key][at:at + r * g['CX']]
            al = 0 if len(s) == r * g['CX'] else 1
            M[self.dma:self.dma + len(s)] = s; g['CX'] = len(s) // r
        elif ah == 41:                                                          # parse a name
            s = g['SI']; t = ''
            while M[s] > 32: t += chr(M[s]); s += 1
            d = g['DI']; M[d] = 0
            if t[1:2] == ':': M[d] = ord(t[0].upper()) - 64; t = t[2:]
            b, _, e = t.upper().partition('.')
            star = lambda x, n: x[:x.index('*')].ljust(n, '?')[:n] if '*' in x[:n] else x.ljust(n)[:n]
            n = star(b, 8) + star(e, 3); M[d + 1:d + 12] = n.encode('latin1'); al = int('?' in n)
        else: raise RuntimeError('unsupported: DOS call %d' % ah)
        c.al = al
