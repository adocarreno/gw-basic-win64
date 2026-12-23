"""LOAD, SAVE and MERGE round trips, data files on a real disk, then damaged program files: gwbasic.exe must survive them all.

usage: python -I files.py [seconds] [seed]
"""
import os, random, subprocess, sys, tempfile, time
exe = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'build', 'gwbasic.exe')
PROG = '10 PRINT "hi":GOTO 30\n20 REM x\n30 A=1.5:B#=2#/3:PRINT A;B#\n'
LIST = '10 PRINT "hi":GOTO 30\r\n20 REM x\r\n30 A=1.5:B#=2#/3:PRINT A;B#\r\n'
OUT = 'hi\r\n 1.5  .6666666666666667 \r\nOk\r\n'
with tempfile.TemporaryDirectory() as d:
    path = lambda n: os.path.join(d, n)
    def run(t, *a): p = subprocess.run([exe, *a], input=t.encode('latin1'), capture_output=True, cwd=d, timeout=10); return p.returncode, p.stdout.decode('latin1')
    bad = 0
    def check(name, ok):
        global bad
        bad += not ok; print('ok  ' if ok else 'FAIL', name)
    run(PROG + 'RUN\nSAVE "p"\nSAVE "a",A\nSAVE "s",P\n')
    check('text file', open(path('a.BAS'), 'rb').read() == LIST.encode() + b'\x1a')
    for n in 'pa':
        run(f'LOAD "{n}"\nSAVE "again"\n')
        check(f'round trip through {n}.bas', open(path('again.BAS'), 'rb').read() == open(path('p.BAS'), 'rb').read())
        check(f'{n}.bas lists', run(f'LOAD "{n}"\nLIST\n')[1].endswith('LIST\r\n' + LIST + 'Ok\r\n'))
        check(f'{n}.bas from the command line', run('', n)[1] == OUT)
    run('LOAD "s"\nSAVE "s2",P\n')
    check('protected round trip', open(path('s.BAS'), 'rb').read() == open(path('s2.BAS'), 'rb').read())
    check('protected runs, does not list', run('LOAD "s"\nLIST\nRUN\n')[1] == 'Ok\r\nLOAD "s"\r\nOk\r\nLIST\r\nIllegal function call\r\nOk\r\nRUN\r\n' + OUT)
    check('merge', '5 REM five\r\n10 PRINT' in run('5 REM five\n10 X=1\nMERGE "a"\nLIST\n')[1])
    check('missing file keeps the program', '7 REM' in run('7 REM\nLOAD "none"\nLIST\n')[1].split('File not found')[1])

    # ---- data files ----
    has = lambda name, t, *want: check(name, all(w in got for got in [run(t)[1]] for w in want))
    size = lambda n: os.path.getsize(path(n)) if os.path.exists(path(n)) else -1
    run('1 FOR J=1 TO 3:OPEN "R" AS 1 LEN=77:FIELD 1,2 AS A$,8 AS B$,67 AS C$\n2 FOR I=1 TO 300:K=(I*7) MOD 300+1:LSET A$=MKI$(K):RSET B$=MKD$(K/7#):LSET C$=STRING$(K MOD 60,65+J):PUT 1,K:NEXT:CLOSE:NEXT\nRUN\n')
    b = open(path('R'), 'rb').read()
    check('random file on disk', len(b) == (300 * 77 + 127) // 128 * 128 and all(b[(k - 1) * 77:k * 77] == k.to_bytes(2, 'little') + b[(k - 1) * 77 + 2:(k - 1) * 77 + 10] + (b'D' * (k % 60)).ljust(67) for k in range(1, 301)))
    has('random file reads back', '1 OPEN "R" AS 1 LEN=77:FIELD 1,2 AS A$,8 AS B$,67 AS C$\n2 FOR I=300 TO 1 STEP -1:GET 1,I:IF CVI(A$)<>I OR CVD(B$)<>I/7# OR INSTR(C$+" "," ")<>I MOD 60+1 THEN PRINT "BAD";I\n3 NEXT:PRINT "done"LOF(1)\nRUN\n', 'RUN\r\ndone 23168 ')
    open(path('big'), 'wb').truncate(5_000_000)
    has('large file', 'OPEN "big" AS 1 LEN=200:FIELD 1,5 AS A$:LSET A$="hello":PUT 1,25001:GET 1,1:PRINT ASC(A$):GET 1,25001:PRINT A$;LOF(1)\n', 'hello 5000320 ')
    has('sequential, 2000 lines', '1 OPEN "S" FOR OUTPUT AS 1:FOR I=1 TO 2000:WRITE #1,I,"line, "+STR$(I):NEXT:CLOSE:OPEN "S" FOR INPUT AS 1\n2 IF EOF(1) THEN PRINT "sum"S#:END\n3 INPUT #1,A,A$:S#=S#+A+VAL(MID$(A$,7)):GOTO 2\nRUN\n', 'sum 4002000 ')
    open(path('nl.txt'), 'wb').write(b'unix\nline\r\nno end')
    has('text without Ctrl-Z', '1 OPEN "nl.txt" FOR INPUT AS 1\n2 IF NOT EOF(1) THEN LINE INPUT #1,A$:PRINT LEN(A$):GOTO 2\n3 PRINT "end"\nRUN\n', 'RUN\r\n 9 \r\n 6 \r\nend')
    run('OPEN "e" FOR OUTPUT AS 1:CLOSE\nOPEN "x" FOR OUTPUT AS 1:PRINT #1,"left open"\n')
    check('files are closed at the end', open(path('x'), 'rb').read() == b'left open\r\n\x1a' and size('e') == 1)
    os.mkdir(path('sub dir')); open(path('ro'), 'wb').write(b'x'); os.chmod(path('ro'), 0o444)
    has('folders and long names', 'OPEN "sub dir\\a long name.text" FOR OUTPUT AS 1:CLOSE\nFILES "sub dir\\*.*"\nNAME "sub dir\\a long name.text" AS "moved"\nFILES "MOV*"\nFILES "sub dir"\n', 'a long name.text', 'moved', 'File not found')
    has('errors', 'OPEN "ro" FOR OUTPUT AS 1\nOPEN "nodir\\x" FOR OUTPUT AS 1\nOPEN "sub dir" FOR INPUT AS 1\nOPEN "ro" AS 1:PUT 1\nCLOSE:KILL "sub dir"\nKILL "ro"\nPRINT "ok"\n', 'ok\r\nOk')
    check('nothing lost', size('ro') == 1 and os.path.isdir(path('sub dir')))
    has('open files are protected', 'OPEN "R" AS 1\nKILL "?"\nKILL "R"\nNAME "R" AS "Q"\nSAVE "R."\nOPEN "R" FOR OUTPUT AS 2\nLOAD "R."\n', 'KILL "?"\r\nFile already open', 'KILL "R"\r\nFile already open', 'AS "Q"\r\nFile already open', 'SAVE "R."\r\nFile already open', 'AS 2\r\nFile already open')
    check('and still there', size('R') == 23168 and size('S') > 0)
    has('KILL with a pattern', 'KILL "?"\nFILES "*"\n', 'moved')
    check('only the matching ones', size('R') == size('S') == -1 and size('moved') == 1 and size('nl.txt') > 0)
    has('devices', 'OPEN "SCRN:" FOR OUTPUT AS 1:PRINT #1,"to screen"\nOPEN "KYBD:" FOR INPUT AS 2:A$=INPUT$(3,2):PRINT "["A$"]"\nxyzOPEN "NUL" FOR INPUT AS 3\n10 REM r\nLIST ,"SCRN:"\n', '\nto screen\r\n', '[xyz]', '\n10 REM r\r\nOk')
    has('255 files', '1 FOR I=1 TO 255:OPEN "m"+MID$(STR$(I),2) AS I LEN=1:NEXT:PRINT "all":FOR I=1 TO 255:PRINT #I,"":NEXT\nRUN\nPRINT FRE("")>1000\nCLOSE\nKILL "m*"\n', 'all\r\n')
    has('memory runs out', '1 FOR I=1 TO 9:OPEN "m" AS I LEN=20000:PRINT I:NEXT\nRUN\nCLOSE:PRINT FRE(0)\n', ' 3 \r\nOut of memory')
    os.chmod(path('ro'), 0o644)
    rnd = random.Random(int(sys.argv[2]) if len(sys.argv) > 2 else 1)
    end = time.time() + (float(sys.argv[1]) if len(sys.argv) > 1 else 8); n = lost = 0
    good = [open(path(f), 'rb').read() for f in ('p.BAS', 's.BAS')]
    while time.time() < end:
        b = bytearray(rnd.choice(good)); m = rnd.random()
        if m < .5:
            for _ in range(rnd.randrange(1, 8)): b[rnd.randrange(1, len(b))] = rnd.randrange(256)
        elif m < .7: b = b[:rnd.randrange(1, len(b))]
        elif m < .9: b = bytearray([rnd.choice([255, 254])]) + rnd.randbytes(rnd.randrange(2000))
        else: b += rnd.randbytes(70000 if rnd.random() < .3 else 300)
        open(path('f.bas'), 'wb').write(b); n += 1
        try: c = run('LOAD "f"\nLIST\nRUN\nPRINT FRE(0)\nRENUM\nSAVE "g",A\nDELETE 1-100\nNEW\nPRINT "alive"\n')
        except subprocess.TimeoutExpired: c = (1, '')
        if c[0] or 'alive\r\nOk' not in c[1]: lost += 1; print('damaged file not survived:', bytes(b[:80]).hex())
    check(f'{n} damaged files', not lost)
sys.exit(bad > 0)
