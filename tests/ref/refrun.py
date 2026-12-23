"""Run BASIC text or single math routines on Microsoft's 1983 source (see asmref.py).

usage: python -I refrun.py <GW-BASIC source dir> <transcript.txt>
The transcript holds what a user would type; its lines are echoed, as on screen.
"""
import sys, os, zlib
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from asmref import Asm, CPU, Stop, Sym, ORIGINAL
from dos import Dos

MODS = ('GWDATA IBMRES GWMAIN GWEVAL GWLIST BIMISC BIPTRG BISTRS NEXT86 FIVEO BIPRTU '
        'MATH1 MATH2 GWRAM GWSTS GIO86 GIODSK DSKCOM SCNDRV SCNEDT GIOSCN GIOKYB GIOTBL GENGRP ADVGRP MACLNG GIOLPT GIOCOM GIOCON').split()
TXTTAB, TOPMEM, STKSIZ, TRMCOM = 0x1001, 0xFFEE, 512, 0xEFFF
KEEP = 'AX BX CX DX SI DI BP SP CF ZF SF OF PR'.split()



class End(Exception):
    """No more input, or SYSTEM."""


KEY_TWO, KEY_EXT = 0x10000, 0x20000         # key codes as in src/hal/hal.h
ALT = ('AUTO BSAVE COLOR DELETE ELSE FOR GOTO HEX$ INPUT . KEY LOCATE MOTOR NEXT OPEN PRINT . RUN SCREEN THEN USING VAL WIDTH XOR . .').split()
ALTSCAN = bytes.fromhex('1E302E2012212223172425263231181910131F14162F112D152C')
FKEYSCAN = {2: 115, 5: 117, 6: 116, 11: 71, 12: 119, 14: 79, 18: 82, 28: 77, 29: 75, 30: 72, 31: 80, 127: 83}


class Ref:
    def __init__(self, src, keymode=False):
        self.keymode = keymode
        a = Asm(src); a.pub['TRMCOM'] = Sym(TRMCOM, 'x')            # GWSTS has a label of that name
        self.asm = a.assemble(MODS)
        # TON: MOV AX,imm16 whose operand is the XOR AL,AL of TOFF, so AL = 32H
        self.c = CPU(self.asm)
        t = self.c.sym('TON'); i = list(self.asm.items[t]); i[2] = 'MOV AX,49202'; self.asm.items[t] = tuple(i)
        self.image = bytes(self.asm.dmem)
        self.out = bytearray(); self.input = []; self.keys = None
        self.stubs(); self.oem(); self.ports()
        self.dos = None if keymode else Dos(self.c)
        if self.dos: self.dos.out = self.out
        self.reset()

    # ---- machine state as GWINIT leaves it ----
    def reset(self):
        c = self.c; c.a.dmem[:] = self.image
        for r in 'AX BX CX DX SI DI BP CF DF OF SF ZF PR'.split(): c.g[r] = 0
        self.out.clear(); self.fg = 7; self.bg = 0; self.burst = 0; self.fkfirst = 1; self.ready_key = True; self.snaps = []; self.sounds = zlib.crc32(b''); self.mode(0)
        self.ch = [bytearray(b' ' * 81) for _ in range(26)]; self.at = [bytearray(b'\7' * 81) for _ in range(26)]
        w = c.ww; b = c.wb
        b(c.sym('KBUF') - 1, 58); b('BUFMIN', 44)
        w('NUMCON', 30 | 16 << 8); b(c.sym('NUMCON') - 1, 32); w('ENDPRG', 58)
        for n in ('RNDCOP', 'RNDX'):
            a = c.sym(n)
            for i, v in enumerate((0o122, 0o307, 0o117, 0o200)): b(a + i, v)
        w('PRMPRV', c.sym('PRMSTK')); w('TEMPPT', c.sym('TEMPST')); b('INITFG', 255)
        w('DEVPTR', c.sym('_DVPTR')); w('DEVTBL', c.sym('_DVTBL'))
        self.c.wb('WDTFLG', 80)
        w('MAXMEM', TOPMEM); w('TOPMEM', TOPMEM); w('SAVSTK', TOPMEM); w('CURLIN', 65534)
        stk = TOPMEM - STKSIZ
        w('STKLOW', stk); w('FILTAB', stk); b(stk - 1, 0); w('MEMSIZ', stk - 2); w('FRETOP', stk - 2)
        w('TXTTAB', TXTTAB); b(TXTTAB - 1, 0); w('OVERRI', c.sym('OVRMSG'))
        for i in range(10): w(c.sym('USRTAB') + 2 * i, 65535)
        b('LPTSIZ', 132)
        c.g['SP'] = TOPMEM
        for n, v in dict(SCNSWI=0, SCNBRK=0, KYBINI=0).items(): c.call(n, AL=80, CL=25)
        for i in range(4, 7): c.call('LPTINI', DI=2 * i)
        for i in range(7, 9): c.call('COMINI', DI=2 * i)
        self.com = [None, None]; self.echoing = False
        self.clrscn(c)
        c.call('SCRTCH')
        c.g['SP'] = TOPMEM

    def stubs(self):
        s = self.c.stub

        def outdo(c):                               # OUTDO without the device tables, except for files
            f = c.rw('PTRFIL')
            if f and (f == 65535 or c.rb(f + 52) != 0xFE): return ORIGINAL                  # not SCRN:
            al = c.al
            if al != 255 and not (al == 5 and c.rb('F_EDIT')): self.out.append(al)
            keep = dict(c.g); c.g['SI'] = 0
            self.echoing = True; c.call('SCNSOT'); self.echoing = False
            for r in KEEP: c.g[r] = keep[r]

        def put(c, t):
            for ch in t: c.al = ch; outdo(c)

        def line(c, prompt=b''):
            if c.rw('PTRFIL') and not prompt: return ORIGINAL
            if self.keys is not None: raise RuntimeError('line input in key mode')
            put(c, prompt)
            c.wb('F_EDIT', 0); c.wb('SEMFLG', 0)
            if not self.input: raise End
            t = self.input.pop(0)[:254]
            if c.rb('AUTFLG') and not prompt: t = t[:254 - len(b'%d ' % c.rw('AUTLIN'))]
            put(c, t + b'\r\n')
            if c.rb('AUTFLG') and not prompt: t = b'%d%c' % (c.rw('AUTLIN'), c.rb('AUTFLG')) + t
            a = c.sym('BUF')
            c.a.dmem[a:a + len(t) + 1] = t + b'\0'
            c.g['BX'] = a - 1; c.g['CF'] = 0

        def ptrgps(c):
            if c.rw('PTRFIL'): return ORIGINAL
            col = min(c.rb('CSRX'), c.rb('LINLEN')) - 1
            c.g['AX'] = col * 0x101; c.g['ZF'] = col == 0; c.g['CF'] = 0

        def ptrwdc(c):
            if c.rw('PTRFIL'): return ORIGINAL
            w = c.rb('LINLEN'); c.g['CX'] = w << 8 | (w // 14 - 1) * 14

        def ptrwid(c):
            if c.rw('PTRFIL'): return ORIGINAL
            c.g['AX'] = c.g['AX'] & 255 | c.rb('LINLEN') << 8

        loaded = self.asm.local['DSKCOM']['??L008'].v + 12

        def runc(c):                                # a tokenized LOAD leaves one byte too many; gwbasic.exe does not
            if c.rw(c.g['SP']) == loaded: c.ww('VARTAB', c.rw('VARTAB') - 1)
            return ORIGINAL

        def stop(c): raise End

        def nop(c): pass

        def isram(c): c.g['ZF'] = False

        def beeps(c):
            if not self.echoing: self.out.append(7)        # else outdo has it already
        s('OUTDO', outdo); s('PTRGPS', ptrgps); s('PTRWDC', ptrwdc); s('PTRWID', ptrwid); s('RUNC', runc)
        s('OUTCH1', lambda c: c.sym('OUTDO'))
        if self.keymode:                            # no files
            for n, f in (('FINPRT', lambda c: c.ww('PTRFIL', 0)), ('CLSALL', nop), ('PRGFIN', nop), ('PROCHK', nop), ('PRODIR', nop), ('DSKCHI', nop)): s(n, f)
        def derr(n):                                # DERMAK
            def f(c): c.g['DX'] = c.sym('ERR' + n); return c.sym('ERROR')
            return f
        for n in 'IFN FNO DNA FDR RAD DFL IOE BFM FNF BFN IER RPE FAO NMF BRN FOV TMF FAE'.split(): s('DER' + n, derr(n))
        for n, f in (('SYSTME', stop),  ('PEKFLT', isram), ('POKFLT', isram)):
            s(n, f)

        def chkint(c):                              # only POLCOM of it
            keep = dict(c.g); c.call('POLCOM')
            for r in KEEP: c.g[r] = keep[r]
        if not self.keymode: s('CHKINT', chkint)
        if not self.keymode:                        # typed lines come from a file; no function keys, no editing
            for n, f in (('PINLIN', line), ('INLIN', line), ('SINLIN', line), ('QINLIN', lambda c: line(c, b'? ')), ('POLKEY', nop),
                         ('ERREDT', nop), ('BEEPS', beeps)): s(n, f)

    # ---- printers and serial ports, as gwbasic.exe has them with --com1=test --com2=test ----
    def ports(self):
        s = self.c.stub; QUEUE = 255; word = lambda c, a: c.rw(a)

        def sndlpt(c):
            if not self.dos: raise RuntimeError('unsupported: printer')
            c.g['AX'], u = c.al, c.g['AX'] >> 8
            self.dos.disk.setdefault('PRINTER%s.TXT' % (u + 1 if u else ''), bytearray()).append(c.al)

        def inicom(c):
            b = c.g['BX']; u = c.rb(b); w = lambda n: c.rw(b + n)
            if not w(1): c.g['AX'] = 0xFF00; return
            self.com[u] = bytearray(b'%d,%d,%d,%d,%d,%d,%d,%d\r\n' % (w(1), c.rb(b + 4), c.rb(b + 3), c.rb(b + 5), c.rb(b + 12) >> 1 & 1, w(8), w(10), w(6)))
            c.g['AX'] = 0

        def reccom(c):
            q = self.com[c.g['AX'] >> 8]
            c.g['AX'] = q.pop(0) if q else 0x300                # nothing will ever come: a timeout
            c.g['ZF'] = False

        def sndcom(c):
            q = self.com[c.g['AX'] >> 8]
            if len(q) < QUEUE: q.append(c.al); c.g['AX'] = c.al
            else: c.g['AX'] = 0x100

        def stacom(c): n = len(self.com[c.g['AX'] >> 8]); c.g['DX'], c.g['CX'], c.g['AX'] = n, QUEUE - n, 0
        def trmcom(c): c.g['AX'] = 0
        for n, f in dict(SNDLPT=sndlpt, INICOM=inicom, RECCOM=reccom, SNDCOM=sndcom, STACOM=stacom).items(): s(n, f)
        s(TRMCOM, trmcom)

    # ---- the routines each PC maker had to write; the same definitions as in src/core and src/hal ----
    def attr(self): return self.fg & 15 | (self.bg & 7) << 4 | (self.fg & 16) << 3

    def scrout(self, ch, x, y):
        if 1 <= x <= 80 and 1 <= y <= 25: 
            self.ch[y][x] = ch; self.at[y][x] = self.attr()
            if self.gm and x * 8 <= self.gw:
                fg, bg = self.fg & self.gmax, self.bg & self.gmax
                for i in range(8):
                    b = 0 if ch == 32 else ch * 37 + i * 91 & 255; o = (y * 8 - 8 + i) * 640 + x * 8 - 8
                    self.px[o:o + 8] = bytes(fg if b & 128 >> j else bg for j in range(8))

    def clreol(self, x, y):
        for i in range(max(x, 1), 81): self.scrout(32, i, y)

    def scroll(self, x, y, x2, y2, cols, lines):
        if not (1 <= x <= 80 and 1 <= x2 <= 80 and 1 <= y <= 25 and 1 <= y2 <= 25): return
        cols = min(cols, 81 - max(x, x2)); lines = min(lines, 26 - max(y, y2))
        if cols <= 0: return
        for g in self.ch, self.at:
            rows = [bytes(g[y + i][x:x + cols]) for i in range(lines)]
            for i, r in enumerate(rows): g[y2 + i][x2:x2 + cols] = r
        w = min(cols * 8, self.gw - 8 * max(x, x2) + 8)
        if self.gm and w > 0 and lines > 0:
            rows = [bytes(self.px[(o := (y * 8 - 8 + i) * 640 + x * 8 - 8):o + w]) for i in range(lines * 8)]
            for i, r in enumerate(rows): o = (y2 * 8 - 8 + i) * 640 + x2 * 8 - 8; self.px[o:o + w] = r

    def mode(self, m):
        self.gm = m; self.gw = (0, 320, 640)[m]; self.gh = 200 if m else 0; self.gmax = 3 if m == 1 else 1; self.gbits = (0, 2, 1)[m]
        self.px = bytearray(128000); self.fg = self.gmax if m else 7; self.bg = 0; self.colors = [0, 1, 1]
        self.c.call('GRPINI'); self.color = self.gmax if m else 0

    def clrscn(self, c):
        for y in range(1, 25): self.clreol(1, y)
        w = c.rb('LINLEN')
        for y in range(1, 26):
            for x in range(w + 1, 81): self.ch[y][x] = 32; self.at[y][x] = 0
        keep = dict(c.g); c.call('SCNCLR')
        for r in KEEP: c.g[r] = keep[r]

    def oem(self):
        s = self.c.stub; self.c.a.missing.setdefault('SCROLL', 0xE7FF)
        lo, hi = (lambda v: v & 255), (lambda v: v >> 8)

        def nop(c): pass
        def ok(c): c.g['CF'] = 0

        def scrout(c): self.scrout(c.al, hi(c.g['DX']), lo(c.g['DX']))

        def scrinp(c):
            x, y = hi(c.g['DX']), lo(c.g['DX'])
            c.g['AX'] = self.ch[y][x] if 1 <= x <= 80 and 1 <= y <= 25 else 32; c.g['CF'] = 0

        def scroll(c):
            a, b, n = c.g['AX'], c.g['BX'], c.g['CX']
            self.scroll(hi(a), lo(a), hi(b), lo(b), hi(n), lo(n))

        def clrscn(c):
            if c.al > 2: return c.sym('FCERR')
            self.clrscn(c); c.call('GRPINI')

        def swidth(c):
            w, h = c.al, lo(c.g['CX'])
            if w not in (40, 80) or h != 25: c.g['CF'] = 1; return
            keep = dict(c.g)
            if self.gm and w != c.rb('LINLEN'): self.mode(1 if w == 40 else 2)
            c.call('SCNSWI', AL=w, CL=h); self.fkfirst = 1; self.clrscn(c)
            for r in KEEP: c.g[r] = keep[r]
            c.g['CF'] = 0

        def params(c):
            b = c.g['BX']; n = c.rb(b); return n, [(c.rb(b + 1 + 2 * i), c.rb(b + 2 + 2 * i)) for i in range(min(n, 8))]

        def setclr(c):
            n, l = params(c); l = [v if g else None for g, v in l]
            if self.gm:
                c.g['CF'] = int(self.gm == 2 or not 1 <= n <= 2)
                if c.g['CF']: return
                if l[0] is not None: self.colors[0] = l[0] & 15; self.colors[2] = l[0] >> 4 & 1
                if n > 1 and l[1] is not None: self.colors[1] = l[1] & 1
                return
            c.g['CF'] = int(not 1 <= n <= 3 or any((v or 0) > m for v, m in zip(l, (31, 15, 15))))
            if c.g['CF']: return
            if l[0] is not None: self.fg = l[0]
            if n > 1 and l[1] is not None: self.bg = l[1] & 7

        def scrstt(c):
            n, l = params(c); l = [v if g else None for g, v in l] + [None] * 4
            c.g['CF'] = int(not 1 <= n <= 4 or (l[0] or 0) > 2 or bool(l[2]) or bool(l[3]))
            if c.g['CF']: return
            if l[0] is not None and l[0] != self.gm:
                self.burst = int(bool(l[1])); self.mode(l[0]); w = self.gw // 8 or c.rb('LINLEN')
                c.call('SCNSWI', AL=w, CL=25); self.fkfirst = 1; self.clrscn(c); c.g['CF'] = 0; return
            if l[1] is None or int(l[1] != 0) == self.burst: return
            self.burst = int(l[1] != 0); self.mode(self.gm); self.clrscn(c); c.g['CF'] = 0

        def scratr(c):
            c.g['BX'] = self.at[lo(c.g['BX'])][lo(c.g['AX'])]

        def getfbc(c): c.g['AX'], c.g['BX'] = (self.fg & self.gmax, 0) if c.g['CF'] else (self.fg, self.bg)
        def setfbc(c): self.fg, self.bg = c.g['AX'], c.g['BX']

        def csratr(c):
            c.g['CF'] = int(lo(c.g['AX']) > 1 or lo(c.g['BX']) > 31 or lo(c.g['CX']) > 31)

        def fkyfmt(c):
            a = 0xF000; c.wb(a, 6); c.wb(a + 1, c.rb('LINLEN') // 8); c.wb(a + 2, self.fkfirst); c.g['BX'] = a

        def fkyadv(c):
            if c.g['ZF']: self.fkfirst = 1; c.g['ZF'] = False
            elif c.rb('LINLEN') == 40 and self.fkfirst == 1: self.fkfirst = 6; c.g['ZF'] = False
            else: c.g['ZF'] = True

        def edtmap(c):
            a = c.g['AX']; c.g['ZF'] = False
            if a < 256 and (a == 127 or (a < 32 and a != 27)): c.g['AX'] = 0xFF00 | a

        def prtmap(c):
            a = c.g['AX']; c.g['ZF'] = False
            if a in (7, 9, 10, 11, 12, 13, 28, 29, 30, 31, 255): c.g['AX'] = 0xFF00 | a

        def inkmap(c):
            a = c.g['AX']; two = c.g['CF']; c.g['ZF'] = False
            if not two:
                if a & 255 == 254: c.g['AX'] = c.g['DX']; c.g['CF'] = 1
                return
            h, l = a >> 8, a & 255
            if h == 128: c.g['AX'] = 59 + l - 32 if 32 <= l < 42 else ALTSCAN[l - 65] if 65 <= l <= 90 else a
            elif l in FKEYSCAN: c.g['AX'] = FKEYSCAN[l]
            else: c.g['AX'] = 27 if l == 21 else l; c.g['CF'] = 0

        def mapsup(c):
            """AL = letter; CH = position of its word in the reserved word table."""
            w = ALT[c.al - 65]
            if w == '.': raise RuntimeError('unsupported: Alt-' + chr(c.al))
            cm = c.a.cmem; n = 1
            for tab in 'ALPTAB', 'ALPTAX':
                p = c.sym(tab) + 2 * (c.al - 65); p = cm[p] | cm[p + 1] << 8
                while cm[p]:
                    t = ''
                    while cm[p] < 128: t += chr(cm[p]); p += 1
                    t += chr(cm[p] & 127); p += 2
                    if t == w[1:]: c.g['CX'] = c.g['CX'] & 255 | n << 8; return
                    n += 1
            raise RuntimeError('no word ' + w)

        def keyinp(c):
            g = c.g
            q = c.sym('KYBQDS')
            if not self.ahead and c.rw(q) != c.rw(q + 2): c.g['ZF'] = True; return      # the last key is still being read
            self.ready_key = not self.ready_key         # one key, then none, and so on
            if self.ready_key: g['ZF'] = True; return
            self.snap()
            if not self.keys: raise End
            k = self.keys.pop(0); g['ZF'] = False; g['CF'] = 0
            if k & KEY_EXT: g['AX'] = 254; g['DX'] = k & 0xFFFF
            elif k & KEY_TWO: g['AX'] = k & 0xFFFF; g['CF'] = 1
            else: g['AX'] = k

        def lftq(c):
            """POLKEY calls LFTQ without pointing SI at the keyboard queue, so its test for room looks at some other
            memory. Do what the comments there say."""
            q = c.sym('KYBQDS'); c.g['AX'] = (c.rw(q + 2) - 1 - c.rw(q)) % 32

        def donote(c):
            b = b'\377' if c.al == 255 else bytes((c.al, lo(c.g['CX']), hi(c.g['CX']), lo(c.g['DX']), hi(c.g['DX'])))
            self.sounds = zlib.crc32(b, self.sounds); c.g['CF'] = 0

        # graphics: "C" is AL = line, BX = column
        self.cx = self.cy = 0; inside = lambda: self.cx < self.gw and self.cy < self.gh
        get = lambda: self.px[self.cy * 640 + self.cx]

        def set_(v):
            if inside(): self.px[self.cy * 640 + self.cx] = v

        def move(dx, dy):
            def f(c): self.cx = self.cx + dx & 65535; self.cy = self.cy + dy & 65535
            return f

        def scalxy(c):
            x, y = (v - 65536 if v > 32767 else v for v in (c.g['CX'], c.g['DX']))
            a, b = min(max(x, 0), max(self.gw - 1, 0)), min(max(y, 0), max(self.gh - 1, 0))
            c.g['CX'], c.g['DX'] = a, b; c.g['CF'] = int(bool(self.gm) and (a, b) == (x, y))

        def mapxyc(c): self.cx, self.cy = c.g['CX'], c.g['DX']
        def fetchc(c): c.al = self.cy; c.g['BX'] = self.cx
        def storec(c): self.cy = c.al; self.cx = c.g['BX']
        def readc(c): c.al = get()

        def setatr(c):
            c.g['CF'] = int(c.al > self.gmax)
            if not c.g['CF']: self.color = c.al

        def nsetcx(c):
            for _ in range(c.g['BX']): set_(self.color); self.cx += 1

        def pntini(c): self.border = c.al; c.g['CF'] = int(c.al > self.gmax)

        def vertical(d):
            def f(c):
                c.g['CF'] = int(self.cy == (0 if d < 0 else self.gh - 1))
                if not c.g['CF']: self.cy += d
            return f

        def fill():
            new = get() != self.color; set_(self.color); return new

        def scanr(c):
            skip = c.g['DX']; n = new = 0
            while inside() and get() == self.border:
                self.cx += 1; skip -= 1
                if not skip: break
            if not skip or not inside(): c.g['DX'] = 0; c.g['BX'] = 0; c.g['CX'] &= 0xFF00; return
            c.ww('CSAVEA', self.cx); c.wb('CSAVEM', self.cy)
            while inside() and get() != self.border: new |= fill(); self.cx += 1; n += 1
            c.g['DX'] = skip; c.g['BX'] = n; c.g['CX'] = c.g['CX'] & 0xFF00 | new

        def scanl(c):
            n = new = 0
            while self.cx and self.px[self.cy * 640 + self.cx - 1] != self.border: self.cx -= 1; n += 1; new |= fill()
            c.g['BX'] = n; c.g['CX'] = c.g['CX'] & 0xFF00 | new

        def pginit(c): self.pg = [c.g['BX'], c.g['CX'], c.al]

        def nread(c):
            a, bits, _ = self.pg; w = bits // self.gbits; o = self.cy * 640 + self.cx; row = (bits + 7) // 8; v = 0
            for p in self.px[o:o + w]: v = v << self.gbits | p
            v <<= row * 8 - bits
            for i, b in enumerate(v.to_bytes(row, 'big')): c.wb(a + i & 65535, b)
            self.pg[0] = a + row

        def nwrite(c):
            a, bits, how = self.pg; w = bits // self.gbits; o = self.cy * 640 + self.cx; row = (bits + 7) // 8; m = self.gmax
            v = int.from_bytes(bytes(c.rb(a + i & 65535) for i in range(row)), 'big')
            for i in range(w):
                d = v >> row * 8 - (i + 1) * self.gbits & m; p = self.px[o + i]
                self.px[o + i] = (p | d, p & d, ~d & m, d, p ^ d)[how]
            self.pg[0] = a + row

        def grpsiz(c): c.g['CX'] = self.gw - 1 & 65535; c.g['DX'] = self.gh - 1 & 65535
        def gtaspc(c): c.g['BX'], c.g['DX'] = (213, 307) if self.gm == 1 else (107, 614)
        def pixsiz(c): c.al = self.gbits
        def pollev(c): c.g['ZF'] = False
        def rdpen(c): c.g['BX'] = 0
        def rdtrig(c): c.al = 0
        def rdstik(c): c.g['CF'] = int(c.al > 3); c.g['BX'] = 0
        up, down = move(0, -1), move(0, 1)
        for n, f in dict(SCALXY=scalxy, MAPXYC=mapxyc, FETCHC=fetchc, STOREC=storec, READC=readc, SETC=lambda c: set_(self.color), SETATR=setatr, NSETCX=nsetcx,
                         UPC=up, DOWNC=down, LEFTC=move(-1, 0), RIGHTC=move(1, 0), TUPC=vertical(-1), TDOWNC=vertical(1), PNTINI=pntini, SCANR=scanr, SCANL=scanl,
                         PGINIT=pginit, NREAD=nread, NWRITE=nwrite, GRPSIZ=grpsiz, GTASPC=gtaspc, PIXSIZ=pixsiz,
                         POLLEV=pollev, RDPEN=rdpen, RDTRIG=rdtrig, RDSTIK=rdstik).items(): s(n, f)
        for n, f in dict(LFTQ=lftq, SCROUT=scrout, SCRINP=scrinp, SCROLL=scroll, CLRSCN=clrscn, SWIDTH=swidth, SETCLR=setclr, SCRSTT=scrstt, SCRATR=scratr,
                         GETFBC=getfbc, SETFBC=setfbc, CSRATR=csratr, CSRDSP=nop, FKYFMT=fkyfmt, FKYADV=fkyadv, EDTMAP=edtmap, PRTMAP=prtmap,
                         INKMAP=inkmap, INFMAP=inkmap, MAPSUP=mapsup, KEYINP=keyinp, DONOTE=donote,
                         CLREOL=lambda c: self.clreol(hi(c.g['DX']), lo(c.g['DX'])),
                         DOESC=lambda c: c.sym('CTLDP0')).items(): s(n, f)     # ESC prints an arrow, as on the IBM PC

    def snap(self):
        """What the user sees and what the editor knows, in the layout of tests/unit/hal_test.c."""
        c = self.c; M = c.a.dmem; l = c.sym('LINTTB')
        self.snaps.append(bytes([c.rb(n) for n in 'CSRX CSRY F_INST F_EDIT FSTLIN FSTCOL LSTLIN LSTCOL LINLEN KEYSW'.split()]) + bytes(M[l:l + 48]) +
                          b''.join(bytes(r[1:]) for r in self.ch[1:]) + b''.join(bytes(r[1:]) for r in self.at[1:]) +
                          zlib.crc32(self.px).to_bytes(4, 'little') + self.sounds.to_bytes(4, 'little') + bytes([self.gm] + self.colors))

    def keysession(self, keys, ahead=False, limit=30_000_000):
        """Type keys at the full-screen editor; returns a snapshot before each key. ahead: type as fast as keys are
        polled for, which fills the queue; otherwise each key waits until the one before it is used."""
        self.reset()
        self.keys = list(keys); self.ahead = ahead
        c = self.c; c.call('SKEYON')
        try: c.run(c.sym('READY'), limit)
        except End: pass
        return self.snaps

    def session(self, text, limit=30_000_000, disk=None):
        """Feed typed lines, return the screen transcript as bytes. disk: {'NAME.EXT': bytes}; self.dos.disk afterwards."""
        self.reset()
        self.input = [l.encode('latin1') for l in text.split('\n')]
        if self.input and not self.input[-1]: self.input.pop()
        self.dos.reset(disk)
        try: self.c.run(self.c.sym('READY'), limit)
        except End: pass
        n = len(self.out); self.c.ww('PTRFIL', 0); self.c.call('CLSALL')        # as at the end of gwbasic.exe
        return bytes(self.out[:n])

    def program_bytes(self):
        c = self.c; return bytes(c.a.dmem[c.rw('TXTTAB'):c.rw('VARTAB')])


def main():
    r = Ref(sys.argv[1])
    t = open(sys.argv[2], 'r', encoding='latin1').read()
    try:
        o = r.session(t)
    finally:
        sys.stdout.buffer.write(bytes(r.out))


if __name__ == '__main__':
    main()
