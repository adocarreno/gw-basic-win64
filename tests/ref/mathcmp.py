"""Compare the C math package with Microsoft's MATH1/MATH2 on random operands.

usage: python -I mathcmp.py <GW-BASIC source dir> <math.dll> [cases per routine] [seed]
"""
import sys, os, ctypes, random
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from refrun import Ref
from asmref import Stop

r = Ref(sys.argv[1]); c = r.c
dll = ctypes.CDLL(os.path.abspath(sys.argv[2]))
N = int(sys.argv[3]) if len(sys.argv) > 3 else 300
rnd = random.Random(int(sys.argv[4]) if len(sys.argv) > 4 else 1)
D = c.sym('$DFACL'); A = c.sym('$ARGLO'); err = [0]
def onerr(code):
    def f(cpu): err[0] = code; raise Stop
    return f
for n, k in (('$OVERR', 6), ('OVERR', 6), ('$FCERR', 5), ('FCERR', 5), ('$SNERR', 2), ('SNERR', 2), ('TMERR', 13), ('$TMERR', 13)):
    c.stub(n, onerr(k))
SP0 = c.g['SP']

def sng(lo=1, hi=255):
    k = rnd.random()
    if k < .03: return b'\0\0\0\0'
    m = rnd.getrandbits(24)
    if k < .3: m &= 0xFFF000
    if k > .9: m |= 0x7FFFF0
    return m.to_bytes(3, 'little') + bytes([rnd.randint(lo, hi)])
def dbl(lo=1, hi=255):
    k = rnd.random()
    if k < .03: return bytes(8)
    m = rnd.getrandbits(56)
    if k < .3: m &= 0xFFFFFF00000000
    if k > .9: m |= 0x7FFFFFFFFFFFF0
    return m.to_bytes(7, 'little') + bytes([rnd.randint(lo, hi)])
def near(e, d=30):  # exponents near each other matter most for add
    return max(1, e - d), min(255, e + d)

def both(op, name, fac, arg=bytes(8), typ=4, b=0, regs=None, text=b'', p=(0, 0, 0), resf=None, textout=None):
    c.g['SP'] = SP0; r.out.clear(); err[0] = 0
    c.a.dmem[D:D + 8] = fac; c.a.dmem[A:A + 8] = arg; c.wb('$VALTP', typ); c.wb('$FLGOV', 0); c.wb(D + 8, 0)
    c.ww('ONELIN', 0); c.wb('FLGSCN', 0); c.g['DF'] = 0
    q = dict(regs or {}); q.setdefault('BX', 0x1234)     # the evaluator leaves BX nonzero
    if op < 4 or op in (8, 17): q.update(BX=b >> 16, DX=b & 0xffff)
    if text:
        t = c.sym('BUF'); c.a.dmem[t:t + len(text) + 1] = text + b'\0'
    try: c.call(name, **q)
    except Stop: pass
    e = err[0] or (100 if r.out else 0)
    f = ctypes.create_string_buffer(fac, 8); a = ctypes.create_string_buffer(arg, 8); ty = ctypes.c_uint8(typ)
    res = ctypes.c_int(); tx = ctypes.create_string_buffer(text, 400)
    e2 = dll.mathop(op, f, a, ctypes.byref(ty), ctypes.c_uint32(b), ctypes.byref(res), tx, *p)
    if e or e2:
        if e != e2: return f'error {e} vs C {e2}'
        if e != 100: return None
    t1 = c.rb('$VALTP')
    if t1 != ty.value: return f'type {t1} vs C {ty.value}'
    lo = 0 if t1 == 8 else 4; hi = 6 if t1 == 2 else 8
    m = bytes(c.a.dmem[D:D + 8])[lo:hi]; k = f.raw[lo:hi]
    if op not in (23, 25, 8, 9):
        if m[-1:] == b'\0' and k[-1:] == b'\0' and t1 != 2: pass
        elif m != k: return f'{m.hex()} vs C {k.hex()}'
    if resf is not None:
        x = resf()
        if x != res.value: return f'result {x} vs C {res.value}'
    if textout:
        a0 = c.g['BX']; s = bytes(c.a.dmem[a0:a0 + 60]).split(b'\0')[0]
        if s != tx.value: return f'{s} vs C {tx.value}'
    return None

def u32(b): return int.from_bytes(b, 'little')
def s8(): v = c.g['AX'] & 255; return v - 256 if v > 127 else v
def numtext():
    k = rnd.random()
    d = ''.join(rnd.choice('0123456789') for _ in range(rnd.randint(1, 18 if k < .3 else 8)))
    if rnd.random() < .6: i = rnd.randint(0, len(d)); d = d[:i] + '.' + d[i:]
    if rnd.random() < .4: d += rnd.choice('EeDd') + rnd.choice(['', '+', '-']) + str(rnd.randint(0, 42))
    elif rnd.random() < .2: d += rnd.choice('!#%')
    return (rnd.choice(['', '', '-', '+', ' ']) + d + rnd.choice(['', '', ' ', ',5', 'ELSE', ':'])).encode()

S4 = bytes(4)
tests = []
for i, n in enumerate(('$FADDS', '$FSUBS', '$FMULS', '$FDIVS')):
    def g(i=i, n=n):
        x = sng(); lim = near(x[3] or 128) if i < 2 else (1, 255)
        return both(i, n, S4 + x, b=u32(sng(*lim)))
    tests.append((n, g))
for i, n in enumerate(('$FADDD', '$FSUBD', '$FMULD', '$FDIVD')):
    def g(i=i, n=n):
        x = dbl(); lim = near(x[7] or 128, 62) if i < 2 else (1, 255)
        return both(4 + i, n, x, dbl(*lim), typ=8)
    tests.append((n, g))
tests.append(('$FCOMP', lambda: both(8, '$FCOMP', S4 + sng(120, 130), b=u32(sng(120, 130)), resf=s8)))
for i, n in enumerate(('SQR', 'LOG', 'EXP', 'SIN', 'COS', 'TAN', 'ATN')):
    def g(i=i, n=n):
        x = sng(100, 160) if n not in ('SQR', 'LOG') else sng()
        if n == 'EXP': x = sng(90, 137)
        if n in ('SQR', 'LOG') and rnd.random() < .9: x = x[:2] + bytes([x[2] & 127, x[3]])
        return both(10 + i, n, S4 + x)
    tests.append((n, g))
def pw():
    if rnd.random() < .5:
        c.g['DX'] = 0; k = rnd.randint(-60, 200); f = ctypes.create_string_buffer(8); ty = ctypes.c_uint8(4)
        both(20, 'FRCSNG', S4 + (k & 0xffff).to_bytes(2, 'little') + b'\0\0', typ=2)
        y = bytes(c.a.dmem[D + 4:D + 8]); return both(17, '$FPWR', S4 + y, b=u32(sng(125, 134)))
    return both(17, '$FPWR', S4 + sng(118, 134), b=u32(sng(110, 145)))
tests.append(('$FPWR', pw))
def two(op, n): return lambda: both(op, n, *((S4 + sng(110, 170), bytes(8), 4) if rnd.random() < .5 else (dbl(110, 190), bytes(8), 8)))
tests += [('VINT', two(18, 'VINT')), ('FIXER', two(19, 'FIXER')), ('FRCSNG', lambda: both(20, 'FRCSNG', dbl(), typ=8)),
          ('FRCDBL', lambda: both(21, 'FRCDBL', S4 + sng())),
          ('FRCINT', lambda: both(22, 'FRCINT', S4 + sng(120, 146)))]
def fo(n=23):
    k = rnd.random()
    if k < .4: a = (S4 + sng(), 4)
    elif k < .7: a = (S4 + sng(100, 160), 4)
    elif k < .8: a = (S4 + rnd.getrandbits(16).to_bytes(2, 'little') + b'\0\0', 2)
    elif k < .9: a = (dbl(), 8)
    else: a = (dbl(100, 190), 8)
    return a
tests.append(('$FOUT', lambda: (lambda a: both(23, '$FOUT', a[0], typ=a[1], textout=1))(fo())))
def fi():
    t = numtext()
    w = rnd.random() < .2
    return (lambda e: e and f'{t} {e}')(both(24, 'FINDBL' if w else '$FIN', bytes(8), text=t, regs=dict(BX=c.sym('BUF')), p=(int(w), 0, 0), resf=lambda: c.g['BX'] - c.sym('BUF')))
tests.append(('$FIN', fi))
def pu():
    a = fo(); f = 128 | rnd.choice([0, 0, 64]) | rnd.choice([0, 32]) | rnd.choice([0, 16]) | rnd.choice([0, 0, 4, 8, 12]) | rnd.choice([0, 0, 1])
    h = rnd.randint(0, 20); l = rnd.randint(0, 24 - h)
    if h + l == 0: h = 1
    if a[1] != 2 and rnd.random() < .6: a = (S4 + sng(100, 155), 4) if rnd.random() < .5 else (dbl(100, 180), 8)
    e = both(25, '$PUFOT', a[0], typ=a[1], regs=dict(AX=f, CX=h << 8 | l), p=(f, h, l), textout=1)
    return e and f'fmt {f:x} {h},{l} {a[0].hex()} {a[1]}: {e}'
tests.append(('$PUFOT', pu))
def ii(op, n):
    def g():
        w = lambda: rnd.choice([rnd.randint(-32768, 32767), rnd.randint(-300, 300), rnd.choice([-32768, 32767, 0, 1, -1])])
        x, y = w(), w()
        e = both(op, n, bytes(8), typ=2, regs=dict(DX=x & 0xffff, BX=y & 0xffff), p=(x, y, 0))
        return e and f'{x},{y}: {e}'
    return g
tests += [(n, ii(26 + i, n)) for i, n in enumerate(('IADD', 'ISUB', 'IMULT', 'IDIV', 'IMOD'))]

bad = 0
only = sys.argv[5].split(',') if len(sys.argv) > 5 else None
for n, g in tests:
    if only and n not in only: continue
    f = []
    for k in range(N):
        e = g()
        if e: f.append(e)
    print(f'{n:8} {N - len(f)}/{N}' + (''.join('\n    ' + x for x in f[:6])))
    bad += len(f)
print('FAILED' if bad else 'all equal'); sys.exit(bool(bad))
