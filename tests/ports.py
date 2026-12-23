"""The Windows side of printers, serial ports and options: files and named pipes in the place of real devices.

usage: python -I ports.py [gwbasic.exe]
"""
import ctypes, os, subprocess, sys, tempfile, threading, time
from ctypes import wintypes as w
exe = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'build', 'gwbasic.exe')
k = ctypes.WinDLL('kernel32', use_last_error=True); k.CreateNamedPipeW.restype = w.HANDLE
for f in 'ConnectNamedPipe', 'ReadFile', 'WriteFile', 'CloseHandle': getattr(k, f).argtypes = [w.HANDLE] + [ctypes.c_void_p, w.DWORD, ctypes.c_void_p, ctypes.c_void_p][:{'CloseHandle': 0, 'ConnectNamedPipe': 1}.get(f, 4)]


class Peer(threading.Thread):
    """The other end of the cable: sends each reply when the text before it has arrived."""
    def __init__(self, talk):
        super().__init__(daemon=True); self.talk = talk; self.got = b''; self.name_ = rf'\\.\pipe\gwtest{os.getpid()}-{id(self)}'
        self.h = k.CreateNamedPipeW(self.name_, 3, 0, 1, 65536, 65536, 0, None); self.start()

    def run(self):
        k.ConnectNamedPipe(self.h, None); n = w.DWORD(); b = ctypes.create_string_buffer(4096)
        for want, reply in self.talk + [(None, b'')]:
            while want is None or want not in self.got:
                if not k.ReadFile(self.h, b, 4096, ctypes.byref(n), None): k.CloseHandle(self.h); return
                self.got += b.raw[:n.value]
            if reply: k.WriteFile(self.h, reply, len(reply), ctypes.byref(n), None)


bad = 0
def check(name, ok, seen=''):
    global bad
    bad += not ok; print('ok  ' if ok else 'FAIL', name, '' if ok else repr(seen)[:900])


with tempfile.TemporaryDirectory() as d:
    path = lambda n: os.path.join(d, n)
    def read(n): return open(path(n), 'rb').read() if os.path.exists(path(n)) else None
    def run(t, *a):
        try: p = subprocess.run([exe, *a], input=t.encode('latin1'), capture_output=True, cwd=d, timeout=8)
        except subprocess.TimeoutExpired as e: return '<timeout> ' + (e.stdout or b'').decode('latin1')
        return p.stdout.decode('latin1') + p.stderr.decode('latin1')

    run('LPRINT "one"\nLPRINT "two";\n'); run('LPRINT "three";:SYSTEM\n')
    check('printer.txt grows', read('printer.txt') == b'one\r\ntwo\r\nthree', read('printer.txt'))
    run('LPRINT CHR$(130);CHR$(205)\nOPEN "LPT2:" FOR OUTPUT AS 1:PRINT #1,"x"\nOPEN "LPT3:" FOR OUTPUT AS 2:PRINT #2,"y"\n', '--utf8', '--lpt1=my list.txt', '--LPT3=third')
    check('names and UTF-8', read('my list.txt') == '\u00e9\u2550\r\n'.encode() and read('printer2.txt') == b'x\r\n' and read('third') == b'y\r\n', read('my list.txt'))
    o = run('LPRINT "x"\nPRINT "ok"\nON ERROR GOTO 0\n', r'--lpt1=no\such\folder')
    check('no printer', o.count('Device Unavailable') == 1 and '\r\nok\r\n' in o, o)
    big = run('10 FOR I=1 TO 3000:LPRINT STRING$(79,"=");:LPRINT "+":NEXT\nRUN\n', '--lpt1=big')
    check('250 KB', read('big') == (b'=' * 79 + b'+\r\n') * 3000, len(read('big') or b''))

    o = run('OPEN "COM1:9600,N,8,1" AS 1\nOPEN "COM2:9600,N,8,1" AS 1\nPRINT "ok"\n', '--com1=COM250', '--com2=nothing')
    check('no such port', o.count('Device Unavailable') == 2 and '\r\nok\r\n' in o, o)
    p = Peer([(b'ATZ\r', b'OK\r\n'), (b'ATD555\r', b'CONNECT 1200\r\nwelcome')])
    o = run('10 OPEN "COM1:9600,N,8,1" AS 1:PRINT #1,"ATZ":LINE INPUT #1,A$:PRINT "<"A$">"\n20 PRINT #1,"ATD555":INPUT #1,B$:PRINT "<"B$">":PRINT INPUT$(7,1):CLOSE\nRUN\n', '--com1=' + p.name_)
    check('talk to a modem', '<OK>\r\n<CONNECT 1200>\r\nwelcome\r\n' in o and p.got == b'ATZ\rATD555\r', (o, p.got))
    p = Peer([(b'go', b'0123456789' * 100 + b'\x1a')])
    o = run('10 OPEN "COM2:9600,N,8,1" AS 1:PRINT #1,"go"\n20 M=0:N=0:WHILE A$<>CHR$(26):IF LOC(1)=0 THEN 30 ELSE IF LOC(1)>M THEN M=LOC(1)\n25 A$=INPUT$(1,1):N=N+1\n30 WEND:PRINT "got"N;M<256;LOF(1)>200\nRUN\n', '--com2=' + p.name_)
    check('more than the buffer holds', 'got 1001 -1 -1 ' in o, o)
    p = Peer([(b'go', b'a'), (b'a', b'bc')])
    o = run('10 ON COM(1) GOSUB 100:OPEN "COM1:9600,N,8,1" AS 1:COM(1) ON:PRINT #1,"go"\n20 IF LEN(B$)<3 THEN 20 ELSE PRINT "main "B$:END\n100 A$=INPUT$(LOC(1),1):B$=B$+A$:PRINT #1,A$;:RETURN\nRUN\n', '--com1=' + p.name_)
    check('ON COM', 'main abc\r\n' in o, o)
    p = Peer([])
    run('10 PRINT "sent"\nSAVE "COM1:9600,N,8,1",A\n', '--com1=' + p.name_); time.sleep(.2)
    check('SAVE through a port', p.got == b'10 PRINT "sent"\r\x1a', p.got)
    class Sender(Peer):
        def run(self): k.ConnectNamedPipe(self.h, None); n = w.DWORD(); s = b'10 PRINT "received"\r\n20 END\r\n\x1a'; k.WriteFile(self.h, s, len(s), ctypes.byref(n), None); super().run()
    p = Sender([])
    o = run('LOAD "COM1:9600,N,8,1"\nRUN\n', '--com1=' + p.name_)
    check('LOAD through a port', 'RUN\r\nreceived\r\n' in o, o)
    o = run('OPEN "COM1:9600,N,8,1,LF" AS 1:PRINT #1,"round":LINE INPUT #1,A$:PRINT "["A$"]"\n', '--com1=loop')
    check('loop', '[round]' in o, o)

    run('10 PRINT "' + '\x82\xcd' + '"\nSAVE "u",A\n', '--utf8')
    check('SAVE in UTF-8', read('u.BAS') == '10 PRINT "\u00e9\u2550"\r\n\x1a'.encode(), read('u.BAS'))
    open(path('b.bas'), 'wb').write('\ufeff10 PRINT "\u00e9";:PRINT "\u4e2d"\n'.encode())
    o = run('LOAD "b"\nRUN\nSAVE "b2"\nLOAD "b2"\nLIST\n', '--utf8')
    check('LOAD in UTF-8', 'RUN\r\n\x82?\r\n' in o and o.count('PRINT "\x82"') == 1, o)
    open(path('t.bas'), 'w').write('10 PRINT "run"\n')
    check('old options', run('', 't', '/F:5', '/s:512', '/C:1024', '/M:32000') == 'run\r\nOk\r\n', run('', 't', '/F:5'))
    check('wrong options', all('usage' in run('', *a) for a in (['--com3=x'], ['--lpt1='], ['/x'], ['a', 'b'], ['--speed=0'], ['--com1=COM7,fast'])))
    t = time.time(); run('10 FOR I=1 TO 1000:NEXT\nRUN\n', '--speed=pc'); t = time.time() - t
    check('speed of a PC', .8 < t < 1.6, t)
    check('license inside', 'Microsoft Corporation' in run('', '--license') and 'MERCHANTABILITY' in run('', '--license'))
print('all ok' if not bad else f'{bad} failed')
sys.exit(bad > 0)
