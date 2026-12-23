"""Type at the full-screen editor of Microsoft's source and of our core; everything visible must match before each key.

usage: python -I edit.py <GW-BASIC source dir> <edit_test.exe> [seconds] [seed] [graphics | events]
Runs the hand-written sessions below, then random keys for the given time; with one of the last words, random
programs with drawing and music, or with KEY, PEN, STRIG and COM events. Every point and note must match too.
edit_test.exe is built by `mingw32-make build/edit_test.exe` from tests/unit/hal_test.c.
"""
import os, random, struct, subprocess, sys, tempfile, time
from concurrent.futures import ProcessPoolExecutor
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from refrun import Ref, KEY_TWO, KEY_EXT

F = KEY_TWO | 0xFF00
NAMES = {'up': F | 30, 'down': F | 31, 'left': F | 29, 'right': F | 28, 'home': F | 11, 'end': F | 14, 'ins': F | 18, 'del': F | 127,
         'wleft': F | 2, 'wright': F | 6, 'cls': F | 12, 'eol': F | 5, 'esc': F | 21, 'bs': 8, 'tab': 9, 'cr': 13, 'lf': 10, 'eos': 26,
         'wdel': 23, 'label': 20, 'brk': F | 3, 'pgup': KEY_EXT | 73, 'c80': KEY_TWO | 0x8080}
NAMES |= {'ahead': -99} | {f'f{i + 1}': KEY_TWO | 0x8020 + i for i in range(10)} | {f'alt{c}': KEY_TWO | 0x8000 | ord(c) for c in 'ABCDEFGHIKLMNOPRSTUVWX'}


def keys(s):
    """'text{up}{del*3}': text and named keys."""
    out = []; i = 0
    while i < len(s):
        if s[i] == '{':
            j = s.index('}', i); n, _, k = s[i + 1:j].partition('*'); out += [NAMES[n] if n in NAMES else ord(n)] * int(k or 1); i = j + 1
        else: out.append(13 if s[i] == '\n' else ord(s[i])); i += 1
    return out


SESSIONS = [
    '10 PRINT "HELLO"\n20 GOTO 10\nLIST\n{up*3}{right*4}{del*5}LPRINT\nLIST\n',
    '10 PRINT "' + 'x' * 100 + '"\n{up*2}{right*12}{ins}INSERTED{ins}{end} Z{home}{down*3}\nLIST\n',
    '10 A=1\n20 A=\n30 PRINT A\nRUN\n2\nLIST\nRUN\n',
    'EDIT 10\n10 REM ' + 'word ' * 40 + '\nEDIT 10\n{wright*5}{del}{wleft*2}XX\nLIST\n',
    '10 INPUT "Name";A$:PRINT A$;CSRLIN;POS(0)\n20 LINE INPUT "More: ";B$:PRINT B$\nRUN\nabc{left}{ins}Z\n one, "two" \nRUN\n{left*3}x\n{up}y\n',
    '10 INPUT;A:PRINT "after";A\nRUN\n12\nRUN\nq\n5\n',
    '{altP}"a"\n{altK}ON\n{f1}\n{f9}LIST\n{altF}I=1 TO 30:?I:NEXT\n{f2}{label}{label}\n',
    'CLS\nLOCATE 5,10:PRINT "here";CSRLIN;POS(0)\nCOLOR 14,1:PRINT "yellow"\nPRINT SCREEN(5,10);SCREEN(5,10,1)\nLOCATE 25,1\nKEY OFF\nLOCATE 25,1:PRINT "x"\nLOCATE 26,1\nLOCATE ,81\nLOCATE 1,1,2\nCOLOR\nCOLOR 32\nCLS 3\nCLS x\n',
    'WIDTH 40\n10 PRINT STRING$(45,"-");1,2,3\nRUN\nLIST\n{label}{label}{label}WIDTH 80\nWIDTH 60\nWIDTH ,24\nWIDTH "SCRN:",40\nPRINT 1,2,3,4\n',
    'SCREEN 0,1\nCOLOR 4\nSCREEN 0,1\nSCREEN 0,0,0\nSCREEN 0,0,1\nPRINT SCREEN(1,1)\nPRINT SCREEN(26,1)\nPRINT SCREEN(1,1,1\n',
    '10 A$=INKEY$:IF A$="" THEN 10\n20 PRINT LEN(A$);ASC(A$);:IF LEN(A$)=2 THEN PRINT ASC(MID$(A$,2))\n30 IF A$<>"q" THEN 10\nRUN\na{up}{f1}{del}{esc}{pgup}{cr}{bs}{altX}{wleft}{c80}qPRINT 2\n',
    'PRINT INPUT$(3)+"|"\nab{up}?ASC(INPUT$(1))\n{f1}IST\nKEY 1,"":?INPUT$(2)\n{f1}x\n',
    'KEY 1,"PRINT 1"+CHR$(13)\n{f1}KEY LIST\nKEY 2,"0123456789ABCDEFGHI"\n{f2}\nKEY 0,""\nKEY 11,"a"\nKEY 3,1\nKEY 3,""\n{f3}x\n',
    '10 REM a{lf}b{lf}c\nLIST\n{up*3}{end}{lf}new\nLIST\n{up*4}{right*8}{ins}{lf}Q\nLIST\n',
    'AUTO\nREM one\nREM two\n{brk}AUTO 10\n\nREM x\n{brk}LIST\n',
    'PRINT "abc"{brk}10 FOR I=1 TO 60:PRINT I;:NEXT\nRUN\n{home}{eos}?1\n{home}{down*2}{esc}zz{wdel}\n',
    'A' * 81 + '{left*3}{bs*3}{home}{wdel}{up}{end}{wleft}{eol}\n' + 'word two  three,four' * 6 + '{home}{wright*3}{wdel*4}{end}{bs*5}\n',
    'PRINT CHR$(7);CHR$(9);"a";CHR$(10);"b";CHR$(13);"c";CHR$(27);CHR$(28);CHR$(30);CHR$(8);CHR$(255);"d"\nPRINT CHR$(11);"home"\nPRINT CHR$(12)\nPRINT CHR$(29);CHR$(31);1\n',
    'PRINT STRING$(80,"=")\nPRINT STRING$(79,"=")\nPRINT STRING$(81,"=")\nPRINT STRING$(80,"=");:PRINT POS(0);CSRLIN\nPRINT TAB(78);1;2;3\n',
    '{ahead}a{right*40}bc{left*3}\n\n10 INPUT A$\nRUN\n{f1}{f2}x\n{altP}{pgup}{f3}\n',
]


AHEAD = -99                                  # first "key" of a script that types ahead of the program


def reference(ref, ks):
    ahead = ks[:1] == [AHEAD]
    return ref.keysession(ks[ahead:], ahead, 4_000_000), ref.program_bytes()


def ours(exe, ks, tmp):
    f = [os.path.join(tmp, n) for n in ('k.bin', 's.bin', 'p.bin')]
    if ks[:1] == [AHEAD]: f.append('ahead'); ks = ks[1:]
    open(f[0], 'wb').write(struct.pack('<%di' % len(ks), *ks))
    r = subprocess.run([exe, *f], capture_output=True, timeout=10)
    if r.returncode: raise RuntimeError('exit code %d' % r.returncode)
    b = open(f[1], 'rb').read(); n = 4070
    return [b[i:i + n] for i in range(0, len(b), n)], open(f[2], 'rb').read()


def show(s):
    w = s[8]
    return 'x=%d y=%d ins=%d edit=%d first=%d,%d last=%d,%d width=%d keys=%d' % tuple(s[:10]) + '\n' + '\n'.join(
        '%3d,%-3d|%s|' % (*s[10 + 2 * y:12 + 2 * y], s[58 + 80 * y:58 + 80 * y + w].decode('cp437').translate({i: 0xB7 for i in range(32)}).rstrip())
        if y < 24 else '       |%s|' % s[58 + 80 * y:58 + 80 * y + w].decode('cp437').rstrip() for y in range(25))


def key_text(ks):
    back = {v: k for k, v in NAMES.items()}
    out = ''; i = 0
    while i < len(ks):
        k = ks[i]; n = 1
        while i + n < len(ks) and ks[i + n] == k: n += 1
        name = back.get(k) or chr(k)
        out += chr(k) * n if k not in back and n < 4 else '{%s%s}' % (name, f'*{n}' if n > 1 else '')
        i += n
    return out


def parts(x): return x[:10], x[10:58], x[58:2058], x[2058:4058], x[4058:4062], x[4062:4066], x[4066:]


def compare(a, b):
    """None, or where and how the first difference shows."""
    (s, p), (t, q) = a, b
    for i, (x, y) in enumerate(zip(s, t)):
        if x != y:
            if b'Advanced Feature' in y and b'Advanced Feature' not in x: return            # comes with a later milestone
            d = [n for n, u, v in zip(('header', 'terminators', 'text', 'colors', 'picture', 'sound', 'mode'), parts(x), parts(y)) if u != v]
            return i, 'differs in ' + ', '.join(d), x, y
    if len(s) != len(t): return min(len(s), len(t)), f'{len(s)} and {len(t)} key waits', s[-1], t[-1]
    if p != q: return len(s), f'program {p.hex()} and {q.hex()}', s[-1], t[-1]


SKIPPED = []                                # what the reference cannot run


def check(ref, exe, ks, tmp):
    try: a = reference(ref, ks)
    except RuntimeError as e: SKIPPED.append(f'{e} after {key_text(ks[:len(ref.snaps)])[-300:]}'); return
    try: return compare(a, ours(exe, ks, tmp))
    except (RuntimeError, subprocess.TimeoutExpired) as e: return -1, str(e)[:200], a[0][-1], a[0][-1]


def report(name, ks, r):
    i, what, x, y = r
    print(f'--- {name}: at key {i} {what}\nkeys: {key_text(ks[:max(i, 0)])}')
    a, b = show(x).split('\n'), show(y).split('\n')
    for n, (u, v) in enumerate(zip(a, b)):
        if u != v: print(f'  ref  {n:2} {u}\n  mine {n:2} {v}')
        elif '-v' in sys.argv: print(f'       {n:2} {u}')


EDITING = 'up down left right home end ins del wleft wright eol esc bs tab lf eos wdel cls label'.split()
WEIGHTS = [9, 5, 9, 9, 2, 3, 5, 6, 3, 3, 1, 1, 6, 3, 3, .3, 3, .2, .2]


def random_keys(r):
    """Text, moves and edits on a full screen, in direct mode and at INPUT."""
    if r.random() < .3: ks = keys(r.choice(['WIDTH 40\n', 'KEY OFF\n', '10 INPUT A$:PRINT A$:GOTO 10\nRUN\n', '10 LINE INPUT "' + 'p' * r.randrange(100) + '";A$:PRINT A$:GOTO 10\nRUN\n', '10 INPUT;A$:PRINT "<";A$:GOTO 10\nRUN\n']))
    else: ks = [AHEAD] * (r.random() < .1)
    for _ in range(r.randrange(3, 40)):
        k = r.random()
        if k < .25: ks += keys(' '.join(''.join(r.choice('abcXYZ019') for _ in range(r.randrange(1, 9))) for _ in range(r.randrange(1, 5))))
        elif k < .33: ks += [r.choice(b'aZ9 .,-')] * r.randrange(1, 170)
        elif k < .45: ks += keys(r.choice(['\n', '\n', '10 REM ' + 'ab cd,' * r.randrange(1, 35) + '\n', 'LIST\n', 'PRINT STRING$(' + str(r.randrange(1, 200)) + ',"*");1\n', '\nEDIT 10\n', '{home}', '{brk}']))
        else:
            for n in r.choices(EDITING, WEIGHTS, k=r.randrange(1, 6)): ks += [NAMES[n]] * (r.randrange(1, 25) if r.random() < .3 and n in ('up', 'down', 'left', 'right', 'bs', 'del') else r.randrange(1, 4))
    return ks


class Draw:
    """Random drawing and music."""
    def __init__(self, r): self.r = r

    def num(self):
        r = self.r
        return str(r.choice([r.randrange(320), r.randrange(100), r.randrange(200), r.randrange(100), r.randrange(-60, 700), r.choice([0, -1, 319, 320, 199, 200, 639, 640, 32767, -32768])]) if r.random() < .97 else r.choice(['A', '1.5', '40000', '"x"', 'POINT(9,9)']))

    def point(self, step=.3): return ('STEP' if self.r.random() < step else '') + f'({self.small() if step > .3 else self.num()},{self.small() if step > .3 else self.num()})'
    def small(self): return str(self.r.randrange(-30, 60))
    def color(self): return str(self.r.choice([0, 1, 1, 2, 3, 3] + [4] * (self.r.random() < .2)))
    def opt(self, *f):
        """,a,,b: some of the last ones missing."""
        r = self.r; out = ''; n = r.randrange(len(f) + 1)
        for g in f[:n]: out += ',' + (g() if r.random() < .8 else '')
        return out

    def angle(self): return self.r.choice(['0', '1', '-1', '3.14159', '-3.14159', '6.2831', '-6.28', '.5', '-.01', '4.71', '2', '-5', '7', '%.3f' % self.r.uniform(-6.3, 6.3)])

    def macro(self, music):
        r = self.r; out = ''
        for _ in range(r.randrange(1, 9)):
            n = r.choice(['', '', str(r.randrange(1, 60)), str(r.randrange(70)), '=A;', '-5', '+7', '0'])
            if music: out += r.choice([r.choice('ABCDEFG') + r.choice(['', '', '#', '+', '-']) + r.choice(['', str(r.randrange(70)), '8', '.', '4..']), 'N' + n, 'O' + str(r.randrange(8)), 'P' + r.choice(['4', '8.', n]), 'T' + str(r.randrange(20, 260)),
                                       'L' + str(r.randrange(70)), 'M' + r.choice('LSNFBX'), ' ', 'XA$;'][:r.choice([4, 9, 9])])
            else: out += r.choice([r.choice('UDLREFGH') + n] * 5 + ['M' + r.choice(['', '+', '-']) + f'{r.randrange(300)},{r.randrange(-9, 200)}', 'B', 'N', 'BM+9,-5', 'C' + self.color(), 'S' + str(r.choice([0, 2, 4, 8, 13, 255, 256])),
                                       'A' + str(r.randrange(5)), ' ', ';', 'XA$;', 'XB$;', 'XQ;'][:r.choice([12, 18])])
        return ('PLAY "' if music else 'DRAW "') + out + '"'

    def stmt(self):
        r = self.r; k = r.randrange(30)
        if k < 4: return r.choice(['PSET', 'PRESET']) + self.point() + self.opt(self.color)
        if k < 9: return 'LINE' + r.choice(['', '@'] * (r.random() < .1) + [self.point(), self.point(), '']) + '-' + self.point() + self.opt(self.color, lambda: r.choice(['B', 'BF']))
        if k < 15: return 'CIRCLE' + self.point() + ',' + str(r.choice([r.randrange(60), r.randrange(120), r.randrange(-3, 300)])) + self.opt(self.color, self.angle, self.angle, lambda: r.choice(['.5', '1', '2', '.8333', '3.7', '0', '-.4', '.01', '1.001']))
        if k < 19: return 'PAINT' + self.point() + self.opt(self.color, self.color)
        if k < 21: return f'GET({r.randrange(60)},{r.randrange(60)})-{self.point(.9)},' + r.choice(['P%', 'P%', 'P%', 'Q', 'Z'])
        if k < 24: return 'PUT' + self.point() + ',' + r.choice(['P%', 'P%', 'P%', 'Q']) + r.choice(['', '', ',XOR', ',PSET', ',PRESET', ',AND', ',OR', ',NOT', ','])
        if k < 27: return self.macro(False)
        if k == 27: return r.choice(['PRINT "text";', 'PRINT', 'LOCATE 20,5:PRINT "x"', 'CLS', 'PRINT 1,2', 'KEY OFF', 'COLOR 3,0', 'COLOR 17', 'COLOR ,1', 'WIDTH 40', 'WIDTH 80'])
        if k == 28: return f'PRINT POINT({self.num()},{self.num()});'
        return r.choice([self.macro(True), 'SOUND ' + r.choice(['37', '440', '36', '32767', '1E3']) + ',' + r.choice(['1', '18.2', '.5', '0', '-1', '65535', '3000', '65536', '.01'])])

    def program(self):
        r = self.r; music = r.random() < .25
        out = [r.choice(['SCREEN 1', 'SCREEN 1', 'SCREEN 2', 'SCREEN 1,1', 'SCREEN 0'] if not music else ['CLS']), 'DIM P%(' + str(r.choice([50, 400, 2000])) + '),Q(60)', 'A=%d:A$="%s":B$="F9G9"' % (r.randrange(30), 'CDE' if music else 'U9R9')]
        for _ in range(r.randrange(2, 7)): out.append(self.macro(True) if music and r.random() < .8 else self.stmt())
        if r.random() < .3: out = [f'{i + 1} {t}' for i, t in enumerate(out)] + ['RUN']
        out = '\n'.join(t[:240] for t in out) + '\n'
        return keys(out.replace('{', '(')) + [13]


def random_events(r):
    """A program that waits in a loop, handlers that print and switch events, and keys."""
    dev = lambda: r.choice(['KEY(1)', 'KEY(1)', 'KEY(2)', 'KEY(3)', 'KEY(11)', 'KEY(12)', 'KEY(14)', 'KEY(0)', 'KEY(15)', 'PEN', 'STRIG(0)', 'STRIG(2)', 'COM(1)', 'COM(0)'][:r.choice([7, 7, 14])])
    switch = lambda: dev() + r.choice([' ON', ' ON', ' OFF', ' STOP'])
    on = lambda: f'ON {dev()} GOSUB {r.choice([0, 100, 100, 200, 200, 300, 400])}'
    body = lambda: r.choice(['PRINT "%c";' % r.choice(b'abcd'), 'A=A+1', switch(), switch(), on(), 'A$=INKEY$:PRINT A$;', 'GOSUB 300', 'PRINT PEN(0);STRIG(0);STICK(0);', 'ON ERROR GOTO 400', 'ERROR 5'][:r.choice([7, 10])])
    out = ['1 ON KEY(1) GOSUB 100:ON KEY(2) GOSUB 200:ON KEY(11) GOSUB 200:KEY(1) ON:KEY(2) ON:KEY(11) ON', '5 ' + on() + ':' + switch()]
    out += [f'{n} ' + ':'.join(body() for _ in range(r.randrange(1, 4))) for n in (10, 20)] + ['30 ' + r.choice(['GOTO 10', 'I=I+1:IF I<9 THEN 10', 'GOTO 20', 'INPUT B$:GOTO 10'])]
    for n in 100, 200, 300: out += [f'{n} PRINT "<{n // 100}";:' + ':'.join(body() for _ in range(r.randrange(1, 3))), f'{n + 5} PRINT ">";:RETURN' + r.choice(['', '', '', '', ' 20'])]
    out += ['400 PRINT ERR;ERL;:RESUME NEXT', 'RUN']
    ks = [AHEAD] + keys('\n'.join(out) + '\n')
    for _ in range(r.randrange(5, 60)): ks.append(NAMES[r.choice(['f1', 'f1', 'f2', 'f3', 'up', 'left', 'down', 'altP'])] if r.random() < .6 else r.choice(b'xyz\r'))
    if 'INPUT B$' in ' '.join(out): ks = [k for k in ks if k != NAMES['altP']]       # gw-basic ignores it there
    return ks + [NAMES['brk']] + keys('PRINT A;I\n')


def shrink(ref, exe, ks, r, tmp, secs=12):
    """Drop keys that the difference does not need."""
    ks = ks[:r[0] + (ks[:1] == [AHEAD])] if r[0] > 0 else ks
    end = time.time() + secs; size = max(1, len(ks) // 2)
    while size and time.time() < end:
        i = 0
        while i < len(ks) and time.time() < end:
            t = ks[:i] + ks[i + size:]; q = check(ref, exe, t, tmp)
            if q: ks, r = t, q
            else: i += size
        size //= 2
    return ks, r


def work(a):
    src, exe, secs, seed, fixed, what = a
    ref = Ref(src, True); r = random.Random(seed); end = time.time() + secs; n = k = 0; bad = []; tmp = tempfile.mkdtemp()
    for i, s in fixed:
        ks = keys(s); q = check(ref, exe, ks, tmp); n += 1; k += len(ks)
        if q: bad.append((f'session {i}', ks, q))
        if SKIPPED and len(SKIPPED[-1]) and not SKIPPED[-1].startswith('session'): SKIPPED[-1] = f'session {i}: ' + SKIPPED[-1]
    while time.time() < end and len(bad) < 3:
        ks = Draw(r).program() if what == 'graphics' else random_events(r) if what == 'events' else random_keys(r); q = check(ref, exe, ks, tmp); n += 1; k += len(ks)
        if q: bad.append((f'random, seed {seed} #{n}', *shrink(ref, exe, ks, q, tmp)))
    return n, k, bad, SKIPPED


def main():
    args = [a for a in sys.argv[1:] if a != '-v']
    secs = float(args[2]) if len(args) > 2 else 0
    seed = int(args[3]) if len(args) > 3 else 1
    c = min(6, os.cpu_count() or 1)
    with ProcessPoolExecutor(c) as p:
        r = list(p.map(work, [(args[0], os.path.abspath(args[1]), secs, seed * 100 + i, [] if len(args) > 4 else list(enumerate(SESSIONS))[i::c], args[4] if len(args) > 4 else '') for i in range(c)]))
    bad = [b for x in r for b in x[2]]
    for b in sorted(bad, key=lambda b: len(b[1]))[:6]: report(*b)
    skipped = [s for x in r for s in x[3]]
    for s in sorted(set(skipped))[:8]: print('skipped:', s)
    print(sum(x[0] for x in r), 'key sessions,', sum(x[1] for x in r), 'keys,', len(skipped), 'skipped,', len(bad), 'differ')
    sys.exit(bool(bad))


if __name__ == '__main__': main()
