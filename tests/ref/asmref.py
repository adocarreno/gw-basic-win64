"""asmref - run Microsoft's 1983 GW-BASIC assembly *source* as a test reference.

This is a small source-level 8086 interpreter.  It parses the .ASM files of
github.com/microsoft/GW-BASIC (macros, EQUs, octal radix, INS86 raw bytes, the
"DB 260O ; SKIP" tricks), lays code and data out in two 64K segments, and
translates basic blocks to Python on demand.  Nothing here is needed to build or
run gwbasic.exe; it only produces the outputs the C port is compared with.

Layout notes: instruction lengths are only exact where the source depends on
them ($+3, SKIP bytes).  Code and data are separate memories, as with CS and DS.
"""
import re, os, sys

REG16 = ['AX', 'BX', 'CX', 'DX', 'SI', 'DI', 'BP', 'SP']
REG8 = {'AL': ('AX', 0), 'AH': ('AX', 8), 'BL': ('BX', 0), 'BH': ('BX', 8),
        'CL': ('CX', 0), 'CH': ('CX', 8), 'DL': ('DX', 0), 'DH': ('DX', 8)}
SEGS = {'CS', 'DS', 'ES', 'SS'}
JCC = {'JZ': 'ZF', 'JE': 'ZF', 'JNZ': 'not ZF', 'JNE': 'not ZF', 'JB': 'CF', 'JC': 'CF', 'JNAE': 'CF',
       'JAE': 'not CF', 'JNB': 'not CF', 'JNC': 'not CF', 'JS': 'SF', 'JNS': 'not SF', 'JO': 'OF', 'JNO': 'not OF',
       'JBE': '(CF or ZF)', 'JNA': '(CF or ZF)', 'JA': 'not (CF or ZF)', 'JNBE': 'not (CF or ZF)',
       'JL': 'SF!=OF', 'JNGE': 'SF!=OF', 'JGE': 'SF==OF', 'JNL': 'SF==OF', 'JLE': '(ZF or SF!=OF)',
       'JNG': '(ZF or SF!=OF)', 'JG': 'not (ZF or SF!=OF)', 'JNLE': 'not (ZF or SF!=OF)',
       'JPE': 'PAR[PR]', 'JP': 'PAR[PR]', 'JPO': 'not PAR[PR]', 'JNP': 'not PAR[PR]'}

# raw byte sequences the 1983 translator emitted through INS86
RAW = {
    '214,332': ['MOV DX,4096'],              # MOV DX,DS: BASIC_SEG in gw.h
    '56': ['CS:'], '46': [], '6': ['PUSHSEG'], '7': ['POPSEG'], '16': ['PUSHSEG'],
    '213,362,56,254': ['MOV SI,DX', 'CS: LODSB'], '136': ['POP SI'], '126': ['PUSH SI'],
    '213,373': ['MOV DI,BX'], '374': ['CLD'], '246': ['CMPSB'], '213,337': ['MOV BX,DI'],
    '213,360': ['MOV SI,AX'], '213,363': ['MOV SI,BX'], '213,303': ['MOV AX,BX'], '213,320': ['MOV DX,AX'],
    '53,302': ['SUB AX,DX'], '13,332': ['OR BX,DX'], '43,332': ['AND BX,DX'], '63,332': ['XOR BX,DX'],
    '367,323': ['NOT BX'], '62,344': ['XOR AH,AH'], '71,27': ['CMP WORD PTR [BX],DX'],
    '321,352': ['SHR DX,1'], '321,353': ['SHR BX,1'], '367,332': ['NEG DX'], '367,333': ['NEG BX'], '367,342': ['MUL DX'],
    '212,362': ['MOV DH,DL'], '376,306': ['INC DH'], '212,324': ['MOV DL,AH'],
    '377,047': ['JMP WORD PTR CS:[BX]'], '3,321': ['ADD DX,CX'],
}
# instructions whose operand follows as DB lines, in ADVGRP
SPLIT = [(r'INS86\t271\b.*\n\tDB\tOFFSET C\n\tDB\tOFFSET B', 'MOV CX,C+256*B'), (r'INS86\t272\b.*\n\tDB\tOFFSET E\n\tDB\tOFFSET D', 'MOV DX,E+256*D'),
         (r'INS86\t5\t.*\n\tDB\t128D\n\tDB\t0', 'ADD AX,128D'), (r'INS86\t163,2', 'JNB NOCARY')]
RAWF = {  # with a trailing symbol
    '211,46': 'MOV WORD PTR {},SP', '211,26': 'MOV WORD PTR {},DX', '71,36': 'CMP WORD PTR {},BX',
    '53,26': 'SUB DX,WORD PTR {}', '377,66': 'PUSH WORD PTR {}', '377,264': 'PUSH WORD PTR CS:{}[SI]',
}


def no_dos(): raise RuntimeError('unsupported: MS-DOS')


class AsmError(Exception):
    pass


def strip_comment(s):
    q = None
    for i, c in enumerate(s):
        if q:
            if c == q:
                q = None
        elif c in '"\'':
            # an apostrophe that never closes belongs to a comment
            if s.find(c, i + 1) >= 0:
                q = c
        elif c == ';':
            return s[:i]
    return s


def split_args(s):
    out, cur, q, d = [], '', None, 0
    for c in s:
        if q:
            cur += c
            if c == q:
                q = None
            continue
        if c in '"\'':
            q = c
        elif c in '([<':
            d += 1
        elif c in ')]>':
            d -= 1
        if c == ',' and d <= 0:
            out.append(cur.strip()); cur = ''
        else:
            cur += c
    if cur.strip() or out:
        out.append(cur.strip())
    return out


TOK = re.compile(r"""\s*(?:("[^"]*"|'[^']*')|([0-9][0-9A-Fa-f]*[HhOoQqDdBb]?)|([A-Za-z?$_@.][\w?$@.]*)|(.))""")


class Sym:
    __slots__ = ('v', 'k')      # k: 'c' const, 'x' code label, 'd' data label

    def __init__(s, v, k):
        s.v = v; s.k = k


class Asm:
    def __init__(self, srcdir):
        self.dir = srcdir
        self.pub = {}
        self.local = {}
        self.cmem = bytearray(65536)
        self.dmem = bytearray(65536)
        self.items = {}
        self.undef = set()
        self.auto = {}
        self.missing = {}
        self.passno = 0

    # ---- expressions --------------------------------------------------
    def num(self, t):
        u = t.upper()
        r = self.radix
        if u[-1] in 'OQ': return int(u[:-1], 8)
        if u[-1] == 'H': return int(u[:-1], 16)
        if u[-1] == 'D': return int(u[:-1], 10)
        if u[-1] == 'B': return int(u[:-1], 2)
        return int(u, r)

    def lookup(self, n):
        n = n.upper()
        if n == '$':
            return Sym(self.here(), 'x' if self.seg == 'C' else 'd')
        s = self.locs.get(n)
        if s is None and (self.locs is self.local.get('MATH1') or self.locs is self.local.get('MATH2')):
            # the two halves of the math package see each other first ($RND is also a token)
            s = self.local['MATH1'].get(n) or self.local.get('MATH2', {}).get(n)
        s = s or self.pub.get(n)
        if s is None:
            # MATH1/MATH2 were split from one file and lack some PUBLICs
            for d in self.local.values():
                if n in d: return d[n]
            if self.passno >= 2:
                self.undef.add(n)
            k = self.ext.get(n)
            if k in (None, 'NEAR'):
                if n not in self.missing: self.missing[n] = 0xE000 + len(self.missing)
                return Sym(self.missing[n], 'x')
            if n not in self.auto:          # RAM owned by an OEM module we do not load
                self.auto[n] = 3000 + sum(80 if x == 'TRPTBL' else 4 for x in self.auto)
            return Sym(self.auto[n], 'd')
        return s

    def expr(self, s):
        """-> (value, kind); kind 'x'/'d' when the expression is an address."""
        toks = []
        for m in TOK.finditer(s):
            if m.group(1) is not None:
                b = m.group(1)[1:-1]
                v = 0
                for ch in b: v = v * 256 + ord(ch)
                toks.append(('n', v))
            elif m.group(2) is not None: toks.append(('n', self.num(m.group(2))))
            elif m.group(3) is not None: toks.append(('i', m.group(3).upper()))
            elif m.group(4) and m.group(4).strip(): toks.append(('o', m.group(4)))
        self.t = toks; self.p = 0
        v = self.e_or()
        if self.p != len(toks):
            raise AsmError('expr %r at %r' % (s, toks[self.p:]))
        return v

    def peek(self):
        return self.t[self.p] if self.p < len(self.t) else (None, None)

    def e_or(self):
        v, k = self.e_and()
        while self.peek() in (('i', 'OR'), ('i', 'XOR')):
            o = self.peek()[1]; self.p += 1
            w, _ = self.e_and(); v = (v | w) if o == 'OR' else v ^ w
        return v, k

    def e_and(self):
        v, k = self.e_not()
        while self.peek() == ('i', 'AND'):
            self.p += 1; w, _ = self.e_not(); v &= w
        return v, k

    def e_not(self):
        if self.peek() == ('i', 'NOT'):
            self.p += 1; v, k = self.e_not(); return ~v & 0xffff, k
        return self.e_add()

    def e_add(self):
        v, k = self.e_mul()
        while self.peek() in (('o', '+'), ('o', '-')):
            o = self.peek()[1]; self.p += 1
            w, k2 = self.e_mul()
            if o == '+':
                v += w; k = k if k != 'c' else k2
            else:
                v -= w; k = 'c' if (k != 'c' and k2 != 'c') else k
        return v, k

    def e_mul(self):
        v, k = self.e_un()
        while self.peek() in (('o', '*'), ('o', '/'), ('i', 'MOD'), ('i', 'SHL'), ('i', 'SHR')):
            o = self.peek()[1]; self.p += 1
            w, _ = self.e_un()
            v = {'*': lambda: v * w, '/': lambda: v // w if w else 0, 'MOD': lambda: v % w if w else 0,
                 'SHL': lambda: v << w, 'SHR': lambda: v >> w}[o]()
        return v, k

    def e_un(self):
        t, x = self.peek()
        if t is None: raise AsmError('expression ends early')
        self.p += 1
        if (t, x) == ('o', '-'): v, k = self.e_un(); return -v, k
        if (t, x) == ('o', '+'): return self.e_un()
        if (t, x) in (('i', 'LOW'),): v, k = self.e_add(); return v & 255, 'c'
        if (t, x) in (('i', 'HIGH'),): v, k = self.e_add(); return (v >> 8) & 255, 'c'
        if (t, x) == ('i', 'OFFSET'): v, k = self.e_un(); return v, 'c'
        if (t, x) == ('o', '('):
            v = self.e_or()
            if self.peek() != ('o', ')'): raise AsmError('missing )')
            self.p += 1; return v
        if t == 'n': return x, 'c'
        if t == 'i':
            s = self.lookup(x); return s.v, s.k
        raise AsmError('bad token %r' % x)

    # ---- source reading ------------------------------------------------
    def readfile(self, name):
        for n in (name, name + '.ASM', name + '.H'):
            p = os.path.join(self.dir, n)
            if os.path.exists(p):
                d = open(p, 'rb').read().replace(b'\x1a', b'').replace(b'\r', b'')
                t = d.decode('latin1')
                for x, y in SPLIT: t = re.sub(x, y, t)
                return t.split('\n')
        raise AsmError('no file ' + name)

    def here(self):
        return self.loc[self.seg]

    def module(self, name):
        self.modname = name
        self.locs = self.local.setdefault(name, {})
        self.ext = {}
        self.publics = set()
        self.macros = {}
        self.radix = 8 if name == 'MATH2' else 10     # MATH2 continues MATH1
        self.seg = 'C'; self.segstack = []
        self.base = {'C': self.top['C'], 'D': self.top['D']}
        self.loc = dict(self.base)
        self.ended = False
        self.lines(self.readfile(name))
        for s in 'CD':
            self.top[s] = max(self.top[s], self.loc[s])
        for p in self.publics:
            if p in self.locs: self.pub[p] = self.locs[p]

    def lines(self, L):
        i = 0; n = len(L)
        skipping = []           # conditional stack
        while i < n and not self.ended:
            raw = L[i]; i += 1
            s = strip_comment(raw).strip()
            if not s: continue
            w = s.split(None, 1)
            op = w[0].upper(); rest = w[1] if len(w) > 1 else ''
            if op == 'COMMENT':
                d = rest.strip()[0]
                if d in rest.strip()[1:]: continue
                while i < n and d not in L[i]: i += 1
                i += 1; continue
            if op in ('IF', 'IFE', 'IFDEF', 'IFNDEF', 'IF1', 'IF2', 'IFB', 'IFNB'):
                if skipping and not skipping[-1]: skipping.append(False); continue
                if op == 'IF': c = self.expr(rest)[0] != 0
                elif op == 'IFE': c = self.expr(rest)[0] == 0
                elif op == 'IF1': c = True
                elif op == 'IF2': c = False
                elif op in ('IFB', 'IFNB'): c = (not rest.strip().strip('<>').strip()) == (op == 'IFB')
                else:
                    k = rest.strip().upper()
                    c = (k in self.locs) or (k in self.ext) or k in self.pub
                    if op == 'IFNDEF': c = not c
                skipping.append(c); continue
            if op == 'ELSE' and skipping:
                skipping[-1] = (not skipping[-1]) and all(skipping[:-1]); continue
            if op == 'ENDIF':
                if skipping: skipping.pop()
                continue
            w2 = rest.split(None, 1)
            ismac = w2 and w2[0].upper() == 'MACRO'
            if ismac or op in ('REPT', 'IRPC', 'IRP'):
                depth = 1; body = []
                while i < n:
                    x = strip_comment(L[i]).strip().upper().split()
                    raw2 = L[i]; i += 1
                    if x:
                        if x[0] in ('REPT', 'IRPC', 'IRP') or (len(x) > 1 and x[1] == 'MACRO'): depth += 1
                        if x[0] in ('ENDM', '&ENDM'):
                            depth -= 1
                            if depth == 0: break
                    body.append(raw2)
                if skipping and not skipping[-1]: continue
                if ismac:
                    self.macros[op] = ([a.strip().upper() for a in split_args(w2[1])] if len(w2) > 1 else [], body)
                elif op == 'REPT':
                    for _ in range(self.expr(rest)[0]): self.lines(body)
                else:
                    a = split_args(rest); var = a[0]; txt = a[1].strip('<> ')
                    for ch in (txt if op == 'IRPC' else split_args(txt)):
                        self.lines([self.subst(b, {var.upper(): ch}) for b in body])
                continue
            if skipping and not skipping[-1]: continue
            try:
                self.stmt(s)
            except (AsmError, KeyError, ValueError, IndexError) as e:
                raise AsmError('%s: %s: %s' % (self.modname, s, e))

    @staticmethod
    def subst(line, m):
        if not m: return line
        return re.sub(r'(?:&|(?<![\w?@]))(%s)(?:&|(?![\w?@]))' % '|'.join(map(re.escape, m)), lambda x: m[x.group(1).upper()], line, flags=re.I)

    # ---- one statement -------------------------------------------------
    def define(self, n, v, k):
        n = n.upper()
        s = self.locs.get(n)
        if s is None: self.locs[n] = Sym(v, k)
        else: s.v = v; s.k = k

    def emit(self, bs):
        m = self.cmem if self.seg == 'C' else self.dmem
        a = self.loc[self.seg]
        for b in bs:
            m[a & 0xffff] = b & 255; a += 1
        self.loc[self.seg] = a

    def data(self, args, size):
        for a in args:
            m = re.match(r'(.*?)\bDUP\s*\((.*)\)\s*$', a, re.I)
            if m:
                c = self.expr(m.group(1))[0]
                v = 0 if m.group(2).strip() == '?' else self.expr(m.group(2))[0]
                self.emit(list(v.to_bytes(size, 'little')) * c); continue
            if size == 1 and len(a) > 2 and a[0] in '"\'' and a[-1] == a[0] and a[0] not in a[1:-1]:
                self.emit(a[1:-1].encode('latin1')); continue
            if a == '?' or a == '': v = 0
            elif a in ('""', "''"): continue
            else: v = self.expr(a)[0]
            self.emit([v & 255] if size == 1 else [v & 255, (v >> 8) & 255])

    def stmt(self, s):
        m = re.match(r'([A-Za-z?$_@][\w?$@]*)\s*:(?!:)\s*(.*)$', s)
        if m and m.group(1).upper() not in SEGS:
            self.define(m.group(1), self.here(), 'x' if self.seg == 'C' else 'd')
            s = m.group(2).strip()
            if not s: return
        m = re.match(r'([A-Za-z?$_@][\w?$@]*)\s*=\s*(.*)$', s)
        if m:
            v, k = self.expr(m.group(2)); self.define(m.group(1), v, k); return
        m = re.match(r'(D[BW])(?=["\'])(.*)$', s, re.I)
        if m: s = m.group(1) + ' ' + m.group(2)
        w = s.split(None, 1)
        op = w[0].upper(); rest = (w[1] if len(w) > 1 else '').strip()
        w2 = rest.split(None, 1)
        k2 = w2[0].upper() if w2 else ''
        if k2 == 'SEGMENT':
            self.segstack.append(self.seg); self.seg = 'C' if op == 'CSEG' else 'D'; return
        if k2 == 'ENDS':
            self.seg = self.segstack.pop() if self.segstack else 'C'; return
        if k2 == 'LABEL': self.define(op, self.here(), 'x' if self.seg == 'C' else 'd'); return
        if k2 == 'EQU':
            v, k = self.expr(w2[1]); self.define(op, v, k); return
        if k2 in ('DB', 'DW'):
            self.define(op, self.here(), 'x' if self.seg == 'C' else 'd')
            self.data(split_args(w2[1]), 1 if k2 == 'DB' else 2); return
        if k2 == 'PROC': self.define(op, self.here(), 'x'); return
        if k2 == 'ENDP': return
        if op in self.macros and op not in ('DO_EXT', 'INS86', 'DC'):
            ps, body = self.macros[op]
            a = split_args(rest)
            a = [str(self.expr(x[1:])[0]) if x[:1] == '%' else x for x in a]
            mp = {p: (a[j] if j < len(a) else '') for j, p in enumerate(ps)}
            self.lines([self.subst(b, mp) for b in body] if mp else body); return
        if op in ('.RADIX',):
            self.radix = int(rest, 10); return
        if op in ('TITLE', 'SUBTTL', 'PAGE', 'ASSUME', '.SALL', '.XLIST', '.LIST', 'NAME', '%OUT', 'PURGE', 'DO_EXT',
                  '.XALL', '.LALL', 'UN_DEF', 'ADRP'): return
        if op == 'END': self.ended = True; return
        if op == 'INCLUDE':
            self.lines(self.readfile(rest.split()[0])); return
        if op == 'PUBLIC':
            for a in split_args(rest): self.publics.add(a.upper())
            return
        if op in ('EXTRN', 'GLOBAL'):
            for a in split_args(rest):
                a = a.split(':'); self.ext[a[0].strip().upper()] = (a[1].strip().upper() if len(a) > 1 else 'NEAR')
            return
        if op == 'ORG':
            v = self.expr(rest)[0]
            # "ORG $-1" is relative, plain numbers are relative to the module
            self.loc[self.seg] = v if '$' in rest else self.base[self.seg] + v
            self.top[self.seg] = max(self.top[self.seg], self.loc[self.seg]); return
        if op == 'DC': self.emit(rest.strip()[1:-1].encode('latin1')); return
        if op in ('DB', 'DW', 'ADR'):
            a = split_args(rest)
            if op == 'DB' and self.seg == 'C' and len(a) == 1:
                try: v = self.expr(a[0])[0] & 255
                except AsmError: v = -1
                sk = None
                if 0xB0 <= v <= 0xB7: sk = (2, 'MOV %s,%d' % (['AL', 'CL', 'DL', 'BL', 'AH', 'CH', 'DH', 'BH'][v & 7], 0), 1)
                elif 0xB8 <= v <= 0xBF: sk = (3, 'MOV %s,%d' % (['AX', 'CX', 'DX', 'BX', 'SP', 'BP', 'SI', 'DI'][v & 7], 0), 2)
                elif v == 0x0D: sk = (3, 'OR AX,%d' % 0x101, 0)
                elif v == 0x3C: sk = (2, 'CMP AL,0', 0)
                elif v == 0x2E: sk = (1, 'CS:', 0)
                if sk: self.items[self.here()] = ('skip', sk[0], sk[1], self.modname, sk[2], self.radix)
            if op == 'ADR': self.data(a, 2)
            else: self.data(a, 2 if op == 'DW' else 1)
            return
        self.instr(op, rest)

    def instr(self, op, rest):
        a = self.here()
        if self.seg != 'C':
            self.emit([0] * max(1, len(split_args(rest)))); return
        if op == 'INS86':
            args = [x for x in split_args(rest)]
            key = ','.join(args)
            if key in RAW: ln = len(args); txt = RAW[key]
            elif len(args) >= 3 and ','.join(args[:2]) in RAWF:
                sym = ','.join(args[2:]); txt = [RAWF[','.join(args[:2])].format(sym)]; ln = 4
            elif key.startswith('366,6,'): txt = ['TEST BYTE PTR %s,377O' % args[2]]; ln = 5
            elif key.startswith('216,6,'): txt = ['NOP']; ln = 4     # MOV ES,x: one segment here
            elif key == '203,372': txt = ['CMP DX,0FFFFH']; ln = 3
            else: txt = None; ln = len(args)
            if key.startswith('366,6,') or key == '203,372':
                # the immediate byte follows as a separate DB
                self.items[a] = ('i', ln, txt, self.modname, self.locs, self.ext, self.radix)
                self.loc['C'] = a + ln - 1; return
            self.items[a] = ('i', ln, txt if txt is not None else ['BADRAW ' + key], self.modname, self.locs, self.ext, self.radix)
            self.loc['C'] = a + ln; return
        text = op + ' ' + rest
        ln = self.length(op, rest)
        self.items[a] = ('i', ln, [text], self.modname, self.locs, self.ext, self.radix)
        self.loc['C'] = a + ln

    def length(self, op, rest):
        r = rest.upper()
        if op in ('RET', 'LAHF', 'SAHF', 'PUSHF', 'POPF', 'CLC', 'STC', 'CMC', 'CLD', 'STD', 'CLI', 'STI', 'CBW', 'CWD', 'STOSB',
                  'STOSW', 'LODSB', 'LODSW', 'MOVSB', 'MOVSW', 'CMPSB', 'CMPSW', 'NOP', 'XLAT', 'SCASB', 'SCASW', 'IRET'): return 1
        if op in ('PUSH', 'POP', 'INC', 'DEC') and r in REG16: return 1
        if op in JCC or op in ('JCXZ', 'LOOP', 'LOOPZ', 'LOOPNZ', 'REP', 'INT', 'REPE', 'REPNE'): return 2
        if op in ('JMP', 'CALL'): return 2 if r.startswith('SHORT') or r in REG16 else 3
        a = split_args(r)
        isr = lambda x: x in REG16 or x in REG8 or x in SEGS
        if all(isr(x) for x in a): return 2
        if len(a) == 2 and '[' not in r and isr(a[0]):
            k = self.operand(a[1])[0] if True else None
            if k == 'imm':
                if a[0] in REG8: return 2 if op == 'MOV' or a[0] == 'AL' else 3
                return 3 if op == 'MOV' else 4
        return 4

    # operand descriptor: ('r16',n) ('r8',n) ('seg',n) ('imm',v,k) ('mem',size,cs,regs,disp)
    def operand(self, s):
        u = s.strip()
        up = u.upper()
        if up in REG16: return ('r16', up)
        if up in REG8: return ('r8', up)
        if up in SEGS: return ('seg', up)
        size = 0; cs = False
        while True:
            m = re.match(r'(WORD|BYTE|DWORD)\s+PTR\b\s*(.*)$', u, re.I)
            if m: size = {'WORD': 2, 'BYTE': 1, 'DWORD': 4}[m.group(1).upper()]; u = m.group(2); continue
            m = re.match(r'(SHORT|NEAR)\s+(.*)$', u, re.I)
            if m: u = m.group(2); continue
            m = re.match(r'(CS|DS|ES|SS)\s*:\s*(.*)$', u, re.I)
            if m: cs = m.group(1).upper() == 'CS'; u = m.group(2); continue
            break
        regs = []
        b = re.findall(r'\[([^\]]*)\]', u)
        if b:
            u = re.sub(r'\[[^\]]*\]', '', u).strip()
            for t in '+'.join(b).split('+'):
                t = t.strip()
                if t.upper() in REG16: regs.append(t.upper())
                else: u = (u + '+' if u else '') + t
            v, k = self.expr(u) if u else (0, 'c')
            return ('mem', size, cs or k == 'x', tuple(regs), v & 0xffff)
        v, k = self.expr(u)
        if k == 'c' and not size and not cs: return ('imm', v, k)
        if k == 'x' and not size and not cs: return ('imm', v, k)
        return ('mem', size, cs or k == 'x', (), v & 0xffff)     # ASSUME CS:CSEG

    def assemble(self, mods, passes=4):
        for p in range(passes):
            self.passno = p
            self.top = {'C': 0, 'D': 0}
            self.items = {}
            self.undef = set()
            for m in mods: self.module(m)
        return self


PAR = [bin(i).count('1') % 2 == 0 for i in range(256)]


class Stop(Exception):
    pass


ORIGINAL = -1


class CPU:
    """Translates blocks of parsed instructions to Python functions."""

    def __init__(self, asm):
        self.a = asm
        self.g = {n: 0 for n in REG16}
        self.g.update(CF=0, ZF=0, SF=0, OF=0, PR=0, DF=0, M=asm.dmem, C=asm.cmem, PAR=PAR, Stop=Stop, cpu=self)
        self.blocks = {}
        self.stubs = {}
        self.interrupt = no_dos
        self.count = 0
        self.n = 0

    # symbol helpers
    def sym(self, n):
        n = n.upper()
        if n in self.a.pub: return self.a.pub[n].v
        for d in self.a.local.values():
            if n in d: return d[n].v
        if n in self.a.auto: return self.a.auto[n]
        if n in self.a.missing: return self.a.missing[n]
        raise KeyError(n)

    def rw(self, n): a = self.sym(n) if isinstance(n, str) else n; M = self.a.dmem; return M[a] | M[a + 1] << 8
    def ww(self, n, v): a = self.sym(n) if isinstance(n, str) else n; M = self.a.dmem; M[a] = v & 255; M[a + 1] = v >> 8 & 255
    def rb(self, n): return self.a.dmem[self.sym(n) if isinstance(n, str) else n]
    def wb(self, n, v): self.a.dmem[self.sym(n) if isinstance(n, str) else n] = v & 255

    def push(self, v):
        g = self.g; g['SP'] = (g['SP'] - 2) & 0xffff; self.ww(g['SP'], v)

    def pop(self):
        g = self.g; v = self.rw(g['SP']); g['SP'] = (g['SP'] + 2) & 0xffff; return v

    @property
    def al(self): return self.g['AX'] & 255
    @al.setter
    def al(self, v): self.g['AX'] = self.g['AX'] & 0xff00 | v & 255

    # code generation -----------------------------------------------------
    def rd(self, o, cs=False, size=0):
        k = o[0]
        if k == 'r16': return o[1]
        if k == 'r8': r, sh = REG8[o[1]]; return '(%s>>8)' % r if sh else '(%s&255)' % r
        if k == 'seg': return '0'
        if k == 'imm': return str(o[1] & 0xffff)
        m = 'C' if (o[2] or cs) else 'M'
        ea = self.ea(o)
        sz = o[1] or size or 2
        if sz == 1: return '%s[%s]' % (m, ea)
        if ea.isdigit(): return '(%s[%s]|%s[%d]<<8)' % (m, ea, m, (int(ea) + 1) & 0xffff)
        return '(%s[%s]|%s[(%s+1)&65535]<<8)' % (m, ea, m, ea)

    @staticmethod
    def ea(o):
        if not o[3]: return str(o[4])
        return '((%s+%d)&65535)' % ('+'.join(o[3]), o[4]) if o[4] or len(o[3]) > 1 else o[3][0]

    def wr(self, o, v, size=0):
        k = o[0]
        if k == 'r16': return ['%s=%s' % (o[1], v)]
        if k == 'r8':
            r, sh = REG8[o[1]]
            return ['%s=%s&255|(%s)<<8' % (r, r, v)] if sh else ['%s=%s&65280|(%s)' % (r, r, v)]
        if k == 'seg': return []
        ea = self.ea(o); sz = o[1] or size or 2
        if sz == 1: return ['M[%s]=%s' % (ea, v)]
        return ['_e=%s;_v=%s;M[_e]=_v&255;M[(_e+1)&65535]=_v>>8' % (ea, v)]

    def gen(self, pc):
        out = []; a0 = pc; n = 0
        cs = False
        while True:
            if pc in self.stubs and pc != a0:
                out.append('return %d' % pc); break
            it = self.a.items.get(pc)
            if it is None:
                raise AsmError('execution reached non-code %d (%s) from %d' % (pc, self.where(pc), a0))
            nxt = pc + it[1]
            n += 1
            if it[0] == 'skip':
                imm = 0
                for j in range(it[4]): imm |= self.a.cmem[pc + 1 + j] << (8 * j)
                t = it[2]
                if it[4]: t = t[:-1] + str(imm)
                texts = [t]; self.a.locs = {}; self.a.ext = {}; self.a.radix = 10
            else:
                texts = it[2]; self.a.locs = it[4]; self.a.ext = it[5]; self.a.radix = it[6]
            self.a.loc = {'C': pc, 'D': 0}; self.a.seg = 'C'
            done = False
            for t in texts:
                if t == 'CS:': cs = True; continue
                c = cs
                if t.startswith('CS: '): c = True; t = t[4:]
                cs = False
                done = self.one(t, c, nxt, out, pc)
            pc = nxt
            if done or n > 60:
                if not done: out.append('return %d' % pc)
                break
        name = 'b%d' % a0
        src = 'def %s():\n global AX,BX,CX,DX,SI,DI,BP,SP,CF,ZF,SF,OF,PR,DF\n %s\n' % (name, '\n '.join(out))
        exec(src, self.g)
        return self.g[name]

    def flags(self, out, r, sz):
        out.append('ZF=%s==0;SF=%s>>%d;PR=%s&255' % (r, r, 15 if sz == 2 else 7, r))

    def one(self, t, cs, nxt, out, pc):
        w = t.split(None, 1); op = w[0].upper(); rest = w[1] if len(w) > 1 else ''
        A = [self.a.operand(x) for x in split_args(rest)] if op not in ('REP', 'REPE', 'REPNE', 'BADRAW', 'INT') else []
        sz = 0
        for o in A:
            if o[0] == 'r16': sz = 2
            elif o[0] == 'r8': sz = 1
        if not sz:
            for o in A:
                if o[0] == 'mem' and o[1]: sz = o[1]
        if op in ('SHL', 'SHR', 'SAL', 'SAR', 'ROL', 'ROR', 'RCL', 'RCR'):
            sz = {'r16': 2, 'r8': 1}.get(A[0][0]) or A[0][1] or 2
        if not sz: sz = 2
        mask = 65535 if sz == 2 else 255; top = 15 if sz == 2 else 7
        R = lambda i: self.rd(A[i], cs, sz)
        X = out.append
        if op == 'MOV':
            v = R(1)
            if A[1][0] == 'imm': v = str(A[1][1] & mask)
            out += self.wr(A[0], v, sz)
        elif op == 'LEA': out += self.wr(A[0], self.ea(A[1]))
        elif op == 'XCHG':
            X('_a=%s;_b=%s' % (R(0), R(1))); out += self.wr(A[0], '_b', sz); out += self.wr(A[1], '_a', sz)
        elif op == 'PUSH':
            X('_t=%s;SP=(SP-2)&65535;M[SP]=_t&255;M[SP+1]=_t>>8' % R(0))
        elif op == 'POP':
            X('_t=M[SP]|M[SP+1]<<8;SP=(SP+2)&65535'); out += self.wr(A[0], '_t')
        elif op == 'PUSHSEG': X('SP=(SP-2)&65535;M[SP]=0;M[SP+1]=0')
        elif op == 'POPSEG': X('SP=(SP+2)&65535')
        elif op in ('ADD', 'ADC', 'SUB', 'SBB', 'CMP'):
            v = str(A[1][1] & mask) if A[1][0] == 'imm' else R(1)
            X('_a=%s;_b=%s' % (R(0), v))
            if op in ('ADD', 'ADC'):
                X('_r=_a+_b%s;CF=_r>>%d;_r&=%d;OF=((_a^_r)&(_b^_r))>>%d&1' % ('+CF' if op == 'ADC' else '', top + 1, mask, top))
            else:
                X('_r=_a-_b%s;CF=1 if _r<0 else 0;_r&=%d;OF=((_a^_b)&(_a^_r))>>%d&1' % ('-CF' if op == 'SBB' else '', mask, top))
            self.flags(out, '_r', sz)
            if op != 'CMP': out += self.wr(A[0], '_r', sz)
        elif op in ('AND', 'OR', 'XOR', 'TEST'):
            v = str(A[1][1] & mask) if A[1][0] == 'imm' else R(1)
            X('_r=%s%s%s;CF=0;OF=0' % (R(0), {'AND': '&', 'OR': '|', 'XOR': '^', 'TEST': '&'}[op], v))
            self.flags(out, '_r', sz)
            if op != 'TEST': out += self.wr(A[0], '_r', sz)
        elif op in ('INC', 'DEC'):
            X('_a=%s;_r=(_a%s1)&%d;OF=1 if _r==%d else 0' % (R(0), '+' if op == 'INC' else '-', mask,
              (mask >> 1) + 1 if op == 'INC' else mask >> 1))
            self.flags(out, '_r', sz); out += self.wr(A[0], '_r', sz)
        elif op == 'NEG':
            X('_a=%s;_r=-_a&%d;CF=1 if _a else 0;OF=1 if _a==%d else 0' % (R(0), mask, (mask >> 1) + 1))
            self.flags(out, '_r', sz); out += self.wr(A[0], '_r', sz)
        elif op == 'NOT': out += self.wr(A[0], '(%s^%d)' % (R(0), mask), sz)
        elif op in ('SHL', 'SAL', 'SHR', 'SAR', 'ROL', 'ROR', 'RCL', 'RCR'):
            c = '1' if A[1][0] == 'imm' else '(CX&255)'
            X('_a=%s;_n=%s' % (R(0), c))
            X('for _i in range(_n):')
            b = {'SHL': '_c=_a>>%d;_a=_a<<1&%d' % (top, mask), 'SAL': '_c=_a>>%d;_a=_a<<1&%d' % (top, mask),
                 'SHR': '_c=_a&1;_a>>=1', 'SAR': '_c=_a&1;_a=_a>>1|_a&%d' % ((mask >> 1) + 1),
                 'ROL': '_c=_a>>%d;_a=(_a<<1|_c)&%d' % (top, mask), 'ROR': '_c=_a&1;_a=_a>>1|_c<<%d' % top,
                 'RCL': '_c=_a>>%d;_a=(_a<<1|CF)&%d' % (top, mask), 'RCR': '_c=_a&1;_a=_a>>1|CF<<%d' % top}[op]
            X('  ' + b + ';CF=int(_c)')
            if op[0] == 'S': X('if _n: ZF=_a==0;SF=_a>>%d;PR=_a&255' % top)
            if op in ('SHL', 'SAL', 'RCL', 'ROL'): X('OF=(_a>>%d)^CF' % top)
            elif op in ('RCR', 'ROR', 'SHR'): X('OF=(_a>>%d^_a>>%d)&1' % (top, top - 1))
            else: X('OF=0')
            out += self.wr(A[0], '_a', sz)
        elif op in ('MUL', 'IMUL'):
            if sz == 1:
                X('_r=(AX&255)*%s' % R(0) if op == 'MUL' else '_a=AX&255;_b=%s;_r=((_a^128)-128)*((_b^128)-128)' % R(0))
                X('AX=_r&65535;CF=OF=1 if AX>>8 else 0' if op == 'MUL' else 'AX=_r&65535;CF=OF=0 if -128<=_r<128 else 1')
            else:
                X('_r=AX*%s' % R(0) if op == 'MUL' else '_b=%s;_r=((AX^32768)-32768)*((_b^32768)-32768)' % R(0))
                X('CF=OF=1 if _r>>16 else 0' if op == 'MUL' else 'CF=OF=0 if -32768<=_r<32768 else 1')
                X('_r&=0xffffffff;AX=_r&65535;DX=_r>>16')
        elif op in ('DIV', 'IDIV'):
            if sz == 1:
                if op == 'IDIV': raise AsmError('IDIV8')
                X('_b=%s;_q,_m=divmod(AX,_b);AX=_q&255|_m<<8' % R(0))
                X('if _q>255: raise ZeroDivisionError')
            elif op == 'DIV':
                X('_b=%s;_q,_m=divmod(DX<<16|AX,_b)' % R(0)); X('if _q>65535: raise ZeroDivisionError'); X('AX=_q;DX=_m')
            else:
                X('_b=%s;_b=(_b^32768)-32768;_n=((DX<<16|AX)^0x80000000)-0x80000000' % R(0))
                X('_q=abs(_n)//abs(_b);_q=-_q if (_n<0)!=(_b<0) else _q;_m=_n-_q*_b;AX=_q&65535;DX=_m&65535')
        elif op == 'INT': X('cpu.interrupt()')                  # MS-DOS
        elif op == 'CBW': X('AX=((AX&255)^128)-128&65535')
        elif op == 'CWD': X('DX=65535 if AX>>15 else 0')
        elif op == 'LAHF': X('AX=AX&255|((SF<<7)|(64 if ZF else 0)|(4 if PAR[PR] else 0)|2|CF)<<8')
        elif op == 'SAHF': X('_t=AX>>8;SF=_t>>7;ZF=bool(_t&64);PR=0 if _t&4 else 1;CF=_t&1')
        elif op == 'PUSHF': X('_t=CF|2|(4 if PAR[PR] else 0)|(64 if ZF else 0)|SF<<7|DF<<10|OF<<11;SP=(SP-2)&65535;M[SP]=_t&255;M[SP+1]=_t>>8')
        elif op == 'POPF': X('_t=M[SP]|M[SP+1]<<8;SP=(SP+2)&65535;SF=_t>>7&1;ZF=bool(_t&64);PR=0 if _t&4 else 1;CF=_t&1;DF=_t>>10&1;OF=_t>>11&1')
        elif op == 'CLC': X('CF=0')
        elif op == 'STC': X('CF=1')
        elif op == 'CMC': X('CF^=1')
        elif op == 'CLD': X('DF=0')
        elif op == 'STD': X('DF=1')
        elif op in ('CLI', 'STI', 'NOP'): pass
        elif op == 'XLAT': X('AX=AX&65280|%s[(BX+(AX&255))&65535]' % ('C' if cs or 'CSLAB' in rest.upper() else 'M'))
        elif op in ('STOSB', 'STOSW', 'LODSB', 'LODSW', 'MOVSB', 'MOVSW', 'CMPSB', 'CMPSW', 'LODS', 'MOVS'):
            if op == 'LODS':
                o = A[0]; cs = cs or o[2] or 'CSLAB' in rest.upper(); op = 'LODSB' if o[1] == 1 else 'LODSW'
            if op == 'MOVS':
                cs = cs or A[1][2]; op = 'MOVSB' if A[0][1] == 1 else 'MOVSW'
            self.string(op, cs, X)
        elif op in ('REP', 'REPE', 'REPNE'):
            q = rest.split(None, 1); sop = q[0].upper()
            if sop in ('MOVS', 'LODS'):
                o = [self.a.operand(x) for x in split_args(q[1])]
                cs = cs or o[-1][2]; sop = sop + ('B' if o[0][1] == 1 else 'W')
            X('while CX:')
            if sop == 'SCASB': cs = op == 'REPNE'       # the only one of those scans a table in the code segment
            tmp = []; self.string(sop, cs, tmp.append)
            for l in tmp: X('  ' + l)
            X('  CX=CX-1')
            if sop.startswith('CMPS') or sop.startswith('SCAS'):
                X('  if %sZF: break' % ('' if op == 'REPNE' else 'not '))
        elif op in JCC: X('return %d if %s else %d' % (A[0][1], JCC[op], nxt)); return True
        elif op == 'JCXZ': X('return %d if CX==0 else %d' % (A[0][1], nxt)); return True
        elif op == 'LOOP': X('CX=(CX-1)&65535'); X('return %d if CX else %d' % (A[0][1], nxt)); return True
        elif op in ('LOOPNZ', 'LOOPNE'): X('CX=(CX-1)&65535'); X('return %d if CX and not ZF else %d' % (A[0][1], nxt)); return True
        elif op in ('LOOPZ', 'LOOPE'): X('CX=(CX-1)&65535'); X('return %d if CX and ZF else %d' % (A[0][1], nxt)); return True
        elif op == 'JMP':
            if A[0][0] == 'imm': X('return %d' % A[0][1])
            else: X('return %s' % self.rd(A[0], cs, 2))
            return True
        elif op == 'CALL':
            X('SP=(SP-2)&65535;M[SP]=%d;M[SP+1]=%d' % (nxt & 255, nxt >> 8))
            X('return %s' % (A[0][1] if A[0][0] == 'imm' else self.rd(A[0], cs, 2))); return True
        elif op == 'RET':
            X('_t=M[SP]|M[SP+1]<<8;SP=(SP+2)&65535'); X('return _t'); return True
        else:
            X('raise RuntimeError(%r)' % ('unsupported: ' + t + ' at ' + self.where(pc))); return True
        return False

    @staticmethod
    def string(op, cs, X):
        m = 'C' if cs else 'M'; w = op[-1] == 'W'; d = '2' if w else '1'
        st = '%s=(%s+(-' + d + ' if DF else ' + d + '))&65535'
        si = st % ('SI', 'SI'); di = st % ('DI', 'DI')
        ld = '(%s[SI]|%s[(SI+1)&65535]<<8)' % (m, m) if w else '%s[SI]' % m
        if op[:4] == 'LODS': X(('AX=%s' % ld if w else 'AX=AX&65280|%s' % ld) + ';' + si)
        elif op[:4] == 'STOS': X(('M[DI]=AX&255;M[(DI+1)&65535]=AX>>8' if w else 'M[DI]=AX&255') + ';' + di)
        elif op[:4] == 'MOVS': X('_t=%s;' % ld + ('M[DI]=_t&255;M[(DI+1)&65535]=_t>>8' if w else 'M[DI]=_t') + ';' + si + ';' + di)
        elif op[:4] == 'CMPS':
            ld2 = '(M[DI]|M[(DI+1)&65535]<<8)' if w else 'M[DI]'
            X('_a=%s;_b=%s;_r=_a-_b;CF=1 if _r<0 else 0;_r&=%d;ZF=_r==0;SF=_r>>%d;PR=_r&255;OF=0;%s;%s' % (
                ld, ld2, 65535 if w else 255, 15 if w else 7, si, di))
        elif op == 'SCASB':
            X('_a=AX&255;_b=%s[DI];_r=_a-_b;CF=1 if _r<0 else 0;_r&=255;ZF=_r==0;SF=_r>>7;PR=_r;OF=0;%s' % (m, di))
        else: raise AsmError(op)

    def where(self, pc):
        best = None
        for n, v in self.a.missing.items():
            if v == pc: return 'unloaded ' + n
        for mod, d in self.a.local.items():
            for n, s in d.items():
                if s.k == 'x' and s.v <= pc and (best is None or s.v > best[0]): best = (s.v, mod + ':' + n)
        return '%s+%d' % (best[1], pc - best[0]) if best else str(pc)

    def stub(self, name, fn):
        """fn(cpu) runs in place of a routine; returns None to RET, a new pc, or ORIGINAL to run the routine after all."""
        if isinstance(name, str):
            try: a = self.sym(name)
            except KeyError: a = self.a.missing.setdefault(name, 0xE000 + len(self.a.missing))
        else: a = name

        code = []

        def run():
            r = fn(self)
            if r == ORIGINAL:
                if not code: code.append(self.gen(a))
                return code[0]()
            return self.pop() if r is None else r
        self.stubs[a] = run; self.blocks[a] = run

    def run(self, pc, limit=20_000_000):
        B = self.blocks; n = 0
        try:
            while True:
                f = B.get(pc)
                if f is None:
                    f = self.stubs.get(pc) or self.gen(pc); B[pc] = f
                last = pc
                pc = f()
                n += 1
                if n > limit: raise RuntimeError('too many steps at ' + self.where(pc))
        except Stop:
            return
        except (AsmError, RuntimeError, ZeroDivisionError, IndexError, KeyError) as e:
            raise RuntimeError('%s [block %s]' % (e, self.where(last))) from e

    def call(self, name, **regs):
        """Call a routine and return when it returns."""
        g = self.g
        for k, v in regs.items():
            if k in REG8:
                r, sh = REG8[k]; g[r] = g[r] & (0xff if sh else 0xff00) | (v & 255) << sh
            else: g[k] = v & 0xffff
        RETA = 0xFFF0

        def stop(): raise Stop()
        self.blocks[RETA] = stop; self.stubs[RETA] = stop
        self.push(RETA)
        self.run(self.sym(name) if isinstance(name, str) else name)
