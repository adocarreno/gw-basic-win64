"""Random programs on Microsoft's source and on gwbasic.exe: output and tokenized bytes must match.

usage: python -I fuzz.py <GW-BASIC source dir> <gwbasic.exe> [seconds] [seed] [files | ports]
With the word files: programs that use data files and CHAIN; the files on disk must match too.
"""
import os, random, subprocess, sys, tempfile, time
from concurrent.futures import ProcessPoolExecutor
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from refrun import Ref

NUM = '0 1 2 3 5 7 10 -1 255 256 300 .5 1.5 2.25 -3.75 1E10 1D0 1.1# 3! 7% 32767 32768 65536 .1 1E-5 &HFF &O17 123456789 1E38 1D-30'.split()
NV = 'A B C I J K% L% X# Y# Z! A(1) A(I) M%(2,1) D#(3) AB LONGNAME ABS1'.split()
SV = 'A$ B$ C$ S$(1) S$(2) NAME1$'.split()
WORDS = ('PRINT GOTO GOSUB IF THEN ELSE FOR TO NEXT STEP DATA READ REM \' ON ERROR RESUME LET DIM DEF FN USING TAB( SPC( AND OR NOT XOR MOD '
         'RUN LIST DELETE AUTO RENUM EDIT RESTORE RETURN WHILE WEND SWAP ERASE OPTION BASE "abc" "un ( ) , ; : ? = < > + - * / \\ ^ . # % ! $ & &H &HFG 10 100 65530 '
         '1.5E 1E5 12D3 A A$ GO TO GOTOX TOTAL FORMAT IFA THEN20 PRINTA FNA FN A USR0 LEFT$( RIGHT$ MID$ CSRLIN POS(0) LOCATE COLOR CLS WIDTH SCREEN SCREEN( TIME$ DATE$ CVI( MKI$ FIELD KEY OFF ERL ERR ELSE10 '
         'VARPTR( STRING$( INSTR( LINE INPUT WRITE CLEAR TRON TROFF END STOP CONT a print\tb "x:y" 1 2 3 GO SUB').split(' ')


class Gen:
    def __init__(self, r): self.r = r

    def num(self, d=0):
        r = self.r; k = r.random()
        if d > 3 or k < .3: return r.choice(NUM)
        if k < .55: return r.choice(NV)
        if k < .8: return self.num(d + 1) + r.choice(['+', '-', '*', '/', '\\', '^', ' MOD ', ' AND ', ' OR ', ' XOR ', ' EQV ', ' IMP ', '=', '<', '>', '<=', '>=', '<>', '=<']) + self.num(d + 1)
        if k < .85: return '(' + self.num(d + 1) + ')'
        if k < .88: return r.choice(['-', 'NOT ', '+']) + self.num(d + 1)
        if k < .95: return r.choice('SGN INT ABS FIX CINT CSNG CDBL SQR SIN COS ATN LOG EXP FNA RND'.split()) + '(' + self.num(d + 1) + ')'
        if k < .97: return r.choice(['LEN', 'ASC', 'VAL']) + '(' + self.str(d + 1) + ')'
        if k < .985: return 'INSTR(' + self.str(d + 1) + ',' + self.str(d + 1) + ')'
        return self.str(d + 1) + r.choice('=<>') + self.str(d + 1)

    def str(self, d=0):
        r = self.r; k = r.random()
        if d > 3 or k < .3: return '"' + ''.join(r.choice('abcXYZ 019,:;+-') for _ in range(r.randrange(8))) + '"'
        if k < .6: return r.choice(SV)
        if k < .75: return self.str(d + 1) + '+' + self.str(d + 1)
        s = r.choice([1, 2, 3, 4, 5, 0]); n = str(r.randrange(6)) if r.random() < .8 else self.num(d + 2)
        if s == 1: return 'LEFT$(' + self.str(d + 1) + ',' + n + ')'
        if s == 2: return 'RIGHT$(' + self.str(d + 1) + ',' + n + ')'
        if s == 3: return 'MID$(' + self.str(d + 1) + ',' + n + (',' + str(r.randrange(5)) if r.random() < .5 else '') + ')'
        if s == 4: return r.choice(['STR$', 'HEX$', 'OCT$']) + '(' + self.num(d + 1) + ')'
        if s == 5: return 'STRING$(' + n + ',' + r.choice(['42', '"xy"']) + ')'
        return 'CHR$(' + str(r.randrange(32, 127)) + ')'

    def stmt(self, d=0):
        r = self.r; k = r.randrange(24)
        if k < 6: return 'PRINT ' + ''.join(r.choice([self.num, self.num, self.str])() + r.choice([';', ',', ';', '']) for _ in range(r.randrange(1, 4)))
        if k < 9: return r.choice(NV) + '=' + self.num()
        if k < 11: return r.choice(SV) + '=' + self.str()
        if k == 11: return 'IF ' + self.num() + ' THEN ' + r.choice([self.line(), self.stmt(d + 1)]) + (' ELSE ' + r.choice([self.line(), self.stmt(d + 1)]) if r.random() < .6 else '')
        if k == 12: v = r.choice(['I', 'J', 'L%']); return f'FOR {v}={r.randrange(4)} TO {r.randrange(6)}' + r.choice(['', '', ' STEP 2', ' STEP -1', ' STEP .5'])
        if k == 13: return r.choice(['NEXT', 'NEXT I', 'NEXT J', 'NEXT J,I'])
        if k == 14: return 'GOSUB ' + self.line()
        if k == 15: return r.choice(['RETURN', 'RETURN ' + self.line(), 'END', 'REM x:y', 'RESTORE', 'RESTORE ' + self.line()])
        if k == 16: return 'READ ' + r.choice(NV + SV)
        if k == 17: return 'DATA ' + ','.join(r.choice(['1', '2.5', 'abc', '"q,r"', ' sp ', '', '&H10', '1E3']) for _ in range(r.randrange(1, 4)))
        if k == 18: return 'ON ' + self.num() + r.choice([' GOTO ', ' GOSUB ']) + self.line() + ',' + self.line()
        if k == 19: return r.choice(['SWAP A,B', 'SWAP A$,B$', 'SWAP A,A$', 'ERASE A', 'DIM A(20)', 'DIM S$(5),D#(4)', 'OPTION BASE 1', 'DEFINT A-C', 'DEFDBL X', 'DEFSTR N'])
        if k == 20: return r.choice(['ON ERROR GOTO ' + self.line(), 'ON ERROR GOTO 0', 'RESUME NEXT', 'RESUME ' + self.line(), 'ERROR ' + str(r.randrange(80)), 'TRON', 'TROFF', 'CLEAR'])
        if k == 21: return 'PRINT USING ' + r.choice(['"##.##"', '"+###.#^^^^"', '"$$##,.# x"', '"!"', '"\\ \\"', '"&"', '"**##- _#"']) + ';' + r.choice([self.num, self.num, self.str])() + r.choice(['', ';'])
        if k == 22: return r.choice(['WRITE ' + self.num() + ',' + self.str(), 'MID$(A$,2,2)=' + self.str(), 'PRINT TAB(' + self.num() + ');1', 'PRINT FRE(0);ERR;ERL'])
        return r.choice(['WHILE A<3:A=A+1', 'WEND', 'STOP', "'note", 'DEF FNA(X)=X*2+A', 'DEF FNA(Q)=' + self.num(1), 'PRINT FNA(' + self.num() + ')'])

    def line(self): return str(10 * self.r.randrange(1, 13))

    def program(self):
        r = self.r; out = []
        for i in range(1, r.randrange(3, 13)): out.append(f'{10 * i} ' + ':'.join(self.stmt() for _ in range(r.randrange(1, 4))))
        if r.random() < .3: r.shuffle(out)
        out += ['LIST', 'RUN', 'PRINT A;B;C;I;J;K%;A$;B$;FRE(0)', 'CONT']
        if r.random() < .3: out += [f'RENUM {r.randrange(1, 200)},{r.randrange(0, 60)},{r.randrange(1, 12)}', 'LIST']
        if r.random() < .3: out += [f'DELETE {r.randrange(1, 10) * 10}-{r.randrange(1, 13) * 10}', 'LIST', 'PRINT A;A$']
        return [l[:250] for l in out]

    # ---- data files ----
    def text(self):
        r = self.r
        return r.choice([self.str, self.str, lambda: r.choice(SV), lambda: '"' + ''.join(r.choice('ab ,;1.') for _ in range(r.randrange(12))) + '"',
                         lambda: 'CHR$(%d)' % r.choice([34, 34, 13, 10, 0, 26, 44, 32, 9]), lambda: 'CHR$(34)+"x, y"+CHR$(34)', lambda: 'STRING$(%d,"%s")' % (r.choice([14, 100, 127, 128, 129, 200, 255]), r.choice('ab ')),
                         lambda: 'MKI$(I)', lambda: 'MKD$(X#)'])()

    def fstmt(self):
        r = self.r; k = r.randrange(34); n = r.choice(['1', '1', '1', '2', '2', '3', '#1', '#2']); h = n if n[0] == '#' else '#' + n
        name = '"' + r.choice(['A', 'A', 'B', 'C.D', 'P1', 'P2.BAS', 'LONGNAME.TXT']) + '"'
        rec = r.choice(['', '', ',1', ',2', ',3', ',I', ',7', ',' + self.num(2)]); size = r.choice(['', ' LEN=16', ' LEN=16', ' LEN=5', ' LEN=128', ' LEN=200', ' LEN=300'])
        num = lambda: r.choice([self.num(2), 'I', 'A', '1', '-2.5', '1E10'])
        if k < 5: return f'OPEN {name} ' + r.choice(['FOR INPUT ', 'FOR OUTPUT ', 'FOR APPEND ', 'FOR OUTPUT ', '', '']) + f'AS {n}' + (size if r.random() < .8 else '')
        if k == 5: return f'OPEN "{r.choice("OIARoix")}",{n},{name}' + r.choice(['', '', ',20', ',0'])
        if k < 8: return 'CLOSE' + r.choice(['', ' ' + n, ' ' + n, ' 1,#2'])
        if k < 13: return f'PRINT {h},' + ''.join(r.choice([num, self.text, self.text])() + r.choice([';', ',', ';', '', ';","']) for _ in range(r.randrange(0, 4)))
        if k == 13: return f'WRITE {h},' + ','.join(r.choice([num, self.text])() for _ in range(r.randrange(1, 4)))
        if k == 14: return r.choice([f'PRINT {h},TAB({r.randrange(300)});1;SPC({r.randrange(270)});2', f'PRINT {h},USING "##.# !";A;A$', f'WIDTH {h},{r.choice([10, 20, 40, 80, 255])}'])
        if k < 18: return f'INPUT {h},' + ','.join(r.choice(NV + SV * 2) for _ in range(r.randrange(1, 4)))
        if k < 20: return f'LINE INPUT {h},{r.choice(SV)}:PRINT LEN(A$);A$'
        if k == 20: return f'A$=INPUT$({r.choice([1, 3, 10, 200])},{n}):PRINT A$'
        if k == 21: return f'PRINT EOF({n[-1]});LOC({n[-1]});LOF({n[-1]})'
        if k == 22: return f'IF NOT EOF({n[-1]}) THEN {self.line()}'
        if k < 25: return f'FIELD {n},{r.randrange(8)} AS {r.choice(SV)},{r.choice([2, 4, 8, 100])} AS {r.choice(SV)}'
        if k < 27: return r.choice(['LSET ', 'RSET ']) + r.choice(SV) + '=' + self.text()
        if k < 30: return r.choice(['GET ', 'PUT ', 'PUT ']) + n + rec
        if k == 30: return r.choice([f'KILL {name}', f'NAME {name} AS "{r.choice(["A", "B", "Z"])}"', 'CLOSE:KILL "?"', 'RESET'])
        if k == 31: return r.choice(['FILES', 'FILES "*"', 'FILES "?.*"', 'FILES "P*.BAS"', f'FILES {name}'])
        if k == 32: return r.choice(['COMMON A,A$,S$(),A()', 'COMMON B$,I', 'COMMON X#,C$,M%()'])
        return ('CHAIN ' + r.choice(['', '', 'MERGE ']) + r.choice(['"P1"', '"P2"', '"P1"', name]) + r.choice(['', '', f',{self.line()}', ',,ALL', f',{self.line()},ALL', f',,DELETE {self.line()}-{self.line()}',
                f',{self.line()},ALL,DELETE {self.line()}-{self.line()}'])) if r.random() < .8 else r.choice(['RUN "P1"', 'RUN "P2",R', 'LOAD "P1",R', 'MERGE "P2"', 'SAVE "P1",A'])

    def files(self):
        r = self.r; out = []
        for p in 'P1', 'P2', '':
            for i in range(1, r.randrange(3, 13)):
                out.append(f'{10 * i} ' + ':'.join(self.fstmt() if r.random() < .75 else self.stmt() for _ in range(r.randrange(1, 4))))
            if r.random() < .5: out.append('2 ' + ':'.join(r.choice(['OPEN "A" AS 1 LEN=16:FIELD 1,8 AS A$,4 AS B$,4 AS S$(1)', 'OPEN "B" FOR OUTPUT AS 2', 'OPEN "A" FOR OUTPUT AS 1:PRINT #1,"one, two";3:WRITE #1,"x y",4,5:CLOSE 1:OPEN "A" FOR INPUT AS 1',
                'OPEN "B" FOR APPEND AS 2', 'A$="s"+STR$(I)', 'I=I+1', 'DIM S$(5)']) for _ in range(3)))
            if r.random() < .7: out.append('1 ON ERROR GOTO 125'); out.append('125 PRINT ERR;ERL:RESUME NEXT')
            if p: out += [f'SAVE "{p}"' + r.choice(['', ',A']), 'NEW']
        out += ['RUN', 'PRINT A;B;C;I;A$;B$;FRE(0)', self.fstmt(), 'LIST', 'CLOSE', 'FILES']
        return [l[:250] for l in out]

    def junk(self):
        r = self.r; out = []
        for i in range(r.randrange(2, 9)):
            t = ''.join(r.choice(WORDS) + r.choice(['', ' ', ' ', '  ']) for _ in range(r.randrange(1, 9)))
            if r.random() < .1: t += chr(r.randrange(33, 127))
            out.append((f'{r.randrange(1, 100)} ' if r.random() < .8 else r.choice(['PRINT ', 'A=', ''])) + t)
        out = [l for l in out if 'AUTO' not in l.upper() or l[0].isdigit()]
        return [l[:250] for l in out] + ['LIST', 'LIST 20-60'] + (['RUN'] if r.random() < .5 else [])


    def port(self):
        r = self.r; c = r.choice; n = r.randrange(1, 4)
        opt = ''.join(c(['', '', ' ']) + x for x in [c(['300', '9600', '110', '75', '', '1200', '99999', '0', 'N']), c([',N', ',e', ',O', ',', ',S', ',m', ',x', '']), c([',8', ',7', ',5', ',', ',9', '']), c([',1', ',2', ',1.5', ',', ',3', '', ',1.'])]
                      + [c([',RS', ',cs', ',CS500', ',DS', ',DS10', ',CD1', ',LF', ',LF', ',BIN', ',ASC', ',ASC', ',C', ',']) for _ in range(r.randrange(4))]) if r.random() < .3 else '9600,N,8,1' + c(['', ',LF', ',ASC', ',BIN', ',LF,ASC', ',RS,LF,BIN'])
        dev = c(['LPT1:', 'LPT2:', 'lpt3:', 'LPT1:BIN', 'LPT2:bin', 'LPT1:x', 'CONS:', 'SCRN:'] + ['COM1:' + opt, 'COM2:' + opt, 'com1:' + opt] * 3)
        text = c(['"abc"', '"0123456789012345678901234"', 'A;B', 'A,B,', 'A$', 'CHR$(13)', 'CHR$(13)CHR$(10);', 'CHR$(10)"x"', 'CHR$(8);', 'CHR$(26)', 'STRING$(I*20,"-")', 'TAB(9)"t"SPC(3)A;', '1;2;3', 'USING "##.#-";A;', '1.5,"q";', '""'])
        return c([
            f'OPEN "{dev}" FOR {c(["OUTPUT", "OUTPUT", "INPUT", "APPEND"])} AS {n}', f'OPEN "{dev}" AS {n}' + c(['', '', ' LEN=20', ' LEN=5']), f'OPEN "{dev}" AS {n}', f'OPEN "{dev}" AS {n}',
            f'LPRINT {text}', f'LPRINT {text}', 'LPRINT', f'PRINT #{n},{text}', f'PRINT #{n},{text}', f'PRINT #{n},{text}', f'WRITE #{n},{c(["A$,A", "1,2", "B"])}', f'WIDTH #{n},{c([10, 20, 40, 255])}',
            f'WIDTH LPRINT {c([10, 40, 80, 132, 255])}', f'WIDTH "{dev}",{c([10, 40, 80, 255])}', 'PRINT LPOS(1)', f'PRINT EOF({n})', f'PRINT LOC({n});LOF({n})', f'PRINT LOC({n})', f'A$=INPUT$({c(["1", "3", f"LOC({n})"])},{n}):PRINT A$',
            f'INPUT #{n},A$:PRINT A$', f'INPUT #{n},A,B', f'LINE INPUT #{n},A$:PRINT A$', f'GET {n}' + c(['', ',3', ',5']), f'PUT {n}' + c(['', ',3', ',5']), f'CLOSE {n}', 'CLOSE', f'LLIST {c(["", "10-30"])}', f'LIST 10-20,"{dev}"',
            f'SAVE "{dev}"' + c(['', ',A']), f'COM({c([0, 1, 2])}) {c(["ON", "ON", "STOP", "OFF"])}', 'COM(1) ON', 'PRINT "x";', 'PRINT', 'ERROR 5', f'FIELD {n},5 AS B$', 'LSET B$="hello"', 'PRINT B$', 'I=I+1', 'A=A+7.5'])

    def ports(self):
        r = self.r
        out = ['1 ON ERROR GOTO 900'] * (r.random() < .7) + ['2 ON COM(1) GOSUB 800:ON COM(2) GOSUB 850:COM(1) ON'] * (r.random() < .5)
        out += [f'{10 * i} ' + ':'.join(self.port() for _ in range(r.randrange(1, 4))) for i in range(1, r.randrange(4, 14))]
        out += ['700 END', '800 PRINT "[1";LOC(1);"]":RETURN', '850 PRINT "[2]":IF LOC(2) THEN A$=INPUT$(1,2):RETURN ELSE RETURN', '900 PRINT ERR;ERL:RESUME NEXT', 'RUN', self.port(), 'PRINT "x"', self.port(), 'CLOSE', 'PRINT FRE(0)']
        return [l[:250] for l in out]


def work(a):
    src, exe, secs, seed, files = a
    ref = Ref(src); r = random.Random(seed); g = Gen(r); end = time.time() + secs; n = skipped = 0; bad = []
    tmp = tempfile.mkdtemp()
    while time.time() < end:
        s = g.ports() if files == 'ports' else g.files() if files else g.junk() if r.random() < .3 else g.program()
        t = '\n'.join(s) + '\n'
        try: want = ref.session(t, 400_000); prog = ref.program_bytes()
        except Exception as e:
            if 'unloaded' in str(e) or 'too many steps' in str(e) or 'unsupported' in str(e): skipped += 1; continue
            bad.append((seed, n, 'reference: ' + str(e), t)); continue
        n += 1
        f = os.path.join(tmp, 'p.bas')
        for x in os.listdir(tmp): os.remove(os.path.join(tmp, x))
        last = '' if files else 'SAVE "p"\n'
        try: p = subprocess.run([exe, '--com1=test', '--com2=test'], input=(t + last).encode('latin1'), capture_output=True, timeout=5, cwd=tmp)
        except subprocess.TimeoutExpired: bad.append((seed, n, 'timeout', t)); continue
        got = p.stdout
        k = len(got) if files else got.rfind(b'SAVE "p"\r\n')
        if p.returncode or k < 0 and b'SYSTEM' not in t.encode(): bad.append((seed, n, f'exit {p.returncode}', t)); continue
        if k >= 0 and got[:k] != want:
            w, q = want.split(b'\r\n'), got[:k].split(b'\r\n')
            i = next((i for i, (x, y) in enumerate(zip(w, q)) if x != y), min(len(w), len(q)))
            if any(b'Advanced Feature' in x for x in q[i:i + 1]): skipped += 1; continue     # not in this version yet
            bad.append((seed, n, f'line {i}: context {w[max(0, i - 2):i]}\n  ref  {w[i:i + 2]}\n  mine {q[i:i + 2]}', t)); continue
        if files:
            mine = {x.upper(): open(os.path.join(tmp, x), 'rb').read() for x in os.listdir(tmp)}
            for x in sorted(mine.keys() | ref.dos.disk.keys()):
                if mine.get(x) != ref.dos.disk.get(x): bad.append((seed, n, f'file {x}\n  ref  {ref.dos.disk.get(x)}\n  mine {mine.get(x)}', t)); break
        elif os.path.exists(f):
            mine = open(f, 'rb').read()
            if b'\x0d' not in prog and mine != b'\xff' + prog + b'\x1a': bad.append((seed, n, f'tokens\n  ref  {prog.hex()}\n  mine {mine[1:-1].hex()}', t))
    return n, skipped, bad


def main():
    secs = float(sys.argv[3]) if len(sys.argv) > 3 else 40
    seed = int(sys.argv[4]) if len(sys.argv) > 4 else 1
    k = min(6, os.cpu_count() or 1)
    with ProcessPoolExecutor(k) as p: r = list(p.map(work, [(sys.argv[1], os.path.abspath(sys.argv[2]), secs, seed * 100 + i, sys.argv[5] if len(sys.argv) > 5 else '') for i in range(k)]))
    bad = [b for x in r for b in x[2]]
    print(sum(x[0] for x in r), 'programs compared,', sum(x[1] for x in r), 'skipped (features one side lacks),', len(bad), 'differ')
    for b in sorted(bad, key=lambda b: len(b[3]))[:10]: print(f'--- seed {b[0]} #{b[1]}: {b[2][:700]}\n{b[3][:900]}')
    sys.exit(bool(bad))


if __name__ == '__main__': main()
