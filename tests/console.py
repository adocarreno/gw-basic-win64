"""Drive gwbasic.exe on a real Windows pseudo-console: typing, editing, colors, keys, Ctrl-C, window size.

usage: python -I console.py [-v]
"""
import ast, ctypes as C, ctypes.wintypes as W, os, subprocess, sys, tempfile, threading, time
k = C.WinDLL('kernel32', use_last_error=True)
exe = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'build', 'gwbasic.exe')


class SI(C.Structure):
    _fields_ = [('cb', W.DWORD), ('r', W.LPWSTR), ('desk', W.LPWSTR), ('title', W.LPWSTR)] + [(n, W.DWORD) for n in 'x y xs ys xc yc fill flags'.split()] + \
               [('show', W.WORD), ('cb2', W.WORD), ('r2', C.c_void_p), ('i', W.HANDLE), ('o', W.HANDLE), ('e', W.HANDLE), ('attr', C.c_void_p)]


class PI(C.Structure): _fields_ = [('p', W.HANDLE), ('t', W.HANDLE), ('pid', W.DWORD), ('tid', W.DWORD)]


k.CreatePseudoConsole.argtypes = [W.DWORD, W.HANDLE, W.HANDLE, W.DWORD, C.POINTER(C.c_void_p)]
k.UpdateProcThreadAttribute.argtypes = [C.c_void_p, W.DWORD, C.c_size_t, C.c_void_p, C.c_size_t, C.c_void_p, C.c_void_p]
k.InitializeProcThreadAttributeList.argtypes = [C.c_void_p, W.DWORD, W.DWORD, C.POINTER(C.c_size_t)]
k.ClosePseudoConsole.argtypes = [C.c_void_p]


# A second process that attaches to the console of the first and reports what its screen shows.
READER = r"""
import ctypes as C, ctypes.wintypes as W, sys
k = C.WinDLL('kernel32', use_last_error=True)
class INFO(C.Structure): _fields_ = [('size', W._COORD), ('cur', W._COORD), ('attr', W.WORD), ('win', W.SMALL_RECT), ('max', W._COORD)]
class CI(C.Structure): _fields_ = [('size', W.DWORD), ('visible', W.BOOL)]
k.CreateFileW.restype = W.HANDLE
k.FreeConsole(); assert k.AttachConsole(int(sys.argv[1])), C.get_last_error()
for line in sys.stdin:
    h = W.HANDLE(k.CreateFileW('CONOUT$', 0xC0000000, 3, None, 3, 0, None)); i = INFO(); c = CI(); n = W.DWORD()
    k.GetConsoleScreenBufferInfo(h, C.byref(i)); k.GetConsoleCursorInfo(h, C.byref(c))
    b = C.create_unicode_buffer(i.size.X + 1); a = (W.WORD * i.size.X)(); out = [[i.size.X, i.size.Y, i.cur.X + 1, i.cur.Y + 1 - i.win.Top, c.visible]]
    for y in range(i.win.Top, i.win.Bottom + 1):
        p = W._COORD(0, y)
        k.ReadConsoleOutputCharacterW(h, b, i.size.X, p, C.byref(n)); k.ReadConsoleOutputAttribute(h, a, i.size.X, p, C.byref(n))
        out.append((b[:n.value], list(a)))
    k.CloseHandle(h); print(ascii(out), flush=True)
"""


def pipe():
    r, w = W.HANDLE(), W.HANDLE(); assert k.CreatePipe(C.byref(r), C.byref(w), None, 0); return r, w


class Con:
    def __init__(self, cols=100, rows=30, args=''):
        ir, self.iw = pipe(); self.orr, ow = pipe(); self.h = C.c_void_p(); self.raw = b''
        assert k.CreatePseudoConsole(cols | rows << 16, ir, ow, 0, C.byref(self.h)) == 0
        n = C.c_size_t(); k.InitializeProcThreadAttributeList(None, 1, 0, C.byref(n))
        self.al = C.create_string_buffer(n.value); k.InitializeProcThreadAttributeList(self.al, 1, 0, C.byref(n))
        k.UpdateProcThreadAttribute(self.al, 0, 0x20016, self.h, C.sizeof(C.c_void_p), None, None)
        si = SI(); si.cb = C.sizeof(SI); si.attr = C.addressof(self.al); si.flags = 0x100; self.pi = PI()
        assert k.CreateProcessW(None, C.create_unicode_buffer(f'"{exe}" {args}'), None, None, False, 0x80000, None, None, C.byref(si), C.byref(self.pi)), C.get_last_error()
        threading.Thread(target=self.read, daemon=True).start()
        self.reader = subprocess.Popen([sys.executable, '-I', '-c', READER, str(self.pi.pid)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True,
                                       creationflags=0x08000000)

    def read(self):                                 # drain it, or the console stops
        b = C.create_string_buffer(4096); n = W.DWORD()
        while k.ReadFile(self.orr, b, 4096, C.byref(n), None) and n.value: self.raw += b.raw[:n.value]

    def send(self, s):
        b = s.encode(); n = W.DWORD(); k.WriteFile(self.iw, b, len(b), C.byref(n), None)

    def resize(self, cols, rows): k.ResizePseudoConsole(self.h, cols | rows << 16)

    def grab(self):
        self.reader.stdin.write('\n'); self.reader.stdin.flush()
        g = ast.literal_eval(self.reader.stdout.readline())
        self.info = g[0]; self.rows = [r[0].rstrip() for r in g[1:]]; self.attr = [r[1] for r in g[1:]]
        return self.rows

    def until(self, f, t=5):
        """Wait for f(rows) to hold."""
        end = time.time() + t
        while True:
            try:
                if f(self.grab()): return True
            except IndexError: pass
            if time.time() > end: return False
            time.sleep(.03)

    def code(self, t=3):
        """Exit code, or None if it still runs."""
        n = W.DWORD()
        if k.WaitForSingleObject(self.pi.p, int(t * 1000)): return None
        k.GetExitCodeProcess(self.pi.p, C.byref(n)); return n.value

    def close(self):
        self.reader.stdin.close(); self.reader.wait()
        if self.code(0) is None: k.TerminateProcess(self.pi.p, 1)
        k.ClosePseudoConsole(self.h)


bad = 0
UP, DOWN, RIGHT, LEFT, HOME, INS, DEL, F2 = '\x1b[A', '\x1b[B', '\x1b[C', '\x1b[D', '\x1b[H', '\x1b[2~', '\x1b[3~', '\x1bOQ'


def check(name, ok):
    global bad
    bad += not ok; print('ok  ' if ok else 'FAIL', name, flush=True)
    if not ok or '-v' in sys.argv: print(c.info, *[f'  |{r}' for r in c.rows if r], sep='\n')


def run(cmd, name, f, clear=True):
    """Type a line on an empty screen; rows[0] is that line."""
    if clear: c.send('\x1b[1;5H'); c.until(lambda r: not any(r[:24]) and c.info[2:4] == [1, 1])        # Ctrl-Home
    c.send(cmd); check(name, c.until(f))


c = Con()
check('banner, Ok and key line', c.until(lambda r: 'GW-BASIC' in r[0] and r[2] == 'Ok' and r[24].startswith('1LIST   2RUN\u2190') and c.info[2:4] == [1, 4]))
run('PRINT 1+2\r', 'immediate', lambda r: r[:4] == ['PRINT 1+2', ' 3', 'Ok', ''] and c.info[2:4] == [1, 4])
run('PRINT STRING$(85,"x")\r', 'wrap at 80 in a wider window', lambda r: r[1:4] == ['x' * 80, 'x' * 5, 'Ok'])
run('PRINT CHR$(219);CHR$(1);CHR$(27);"["\r', 'CP437 glyphs, no raw escapes', lambda r: r[1] == '\u2588\u263a\u2190[')
run('10 PRIMT "a"\r' + UP + RIGHT * 6 + 'N\r' + 'RUN\r', 'a line fixed in place', lambda r: r[:4] == ['10 PRINT "a"', 'RUN', 'a', 'Ok'])
run('10 PRINT "ac"\r' + UP + RIGHT * 11 + INS + 'b\rRUN\r', 'insert', lambda r: r[2] == 'abc')
run('10 PRINT 5\r20 X=)\rRUN\r', 'a syntax error brings up the line', lambda r: r[3:7] == [' 5', 'Syntax error in 20', 'Ok', '20 X=)'] and c.info[3] == 7)
run('NEW\rCOLOR 14,1:PRINT "hi":COLOR 7,0\r', 'colors', lambda r: r[3:] and r[3] == 'hi' and c.attr[3][0] & 0xFF == 0x1E and c.attr[2][0] & 0xFF == 0x07)
run('LOCATE 10,20:PRINT "x";:PRINT CSRLIN;POS(0)\r', 'LOCATE', lambda r: r[9] == ' ' * 19 + 'x 10  25')
run('10 A$=INKEY$:IF A$="" THEN 10 ELSE PRINT LEN(A$);ASC(RIGHT$(A$,1)):GOTO 10\rRUN\r', 'waiting for INKEY$', lambda r: r[1] == 'RUN'); time.sleep(.2)
c.send('a'); check('INKEY$', c.until(lambda r: r[2] == ' 1  97')); c.send(UP); check('INKEY$ of an arrow', c.until(lambda r: r[3] == ' 2  72'))
c.send('\x03'); check('Ctrl-C stops it', c.until(lambda r: r[4:6] == ['', 'Break in 10'] or r[4] == 'Break in 10'))
run('10 FOR I=0 TO 1 STEP 0:NEXT\rRUN\r', 'program running', lambda r: r[1] == 'RUN'); time.sleep(.3)
c.send('\x03'); check('Ctrl-C stops a loop', c.until(lambda r: 'Break in 10' in r[2:5]))
run('10 INPUT "n";N:PRINT N*2\rRUN\r', 'INPUT prompt', lambda r: r[2] == 'n?'); c.send('x\r'); check('redo', c.until(lambda r: r[3:5] == ['?Redo from start', 'n?']))
c.send('\x03'); check('Ctrl-C at INPUT', c.until(lambda r: 'Break in 10' in r)); c.send('CONT\r21\r'); check('CONT asks again', c.until(lambda r: ' 42' in r))
run('10 PRINT "f2"\r' + F2, 'function key', lambda r: r[1:3] == ['RUN', 'f2'])
run('NEW\rAUTO\rREM a\r', 'AUTO', lambda r: r[2:5] == ['AUTO', '10 REM a', '20'])
c.send('\x03'); c.until(lambda r: c.info[3] == 6); c.send('LIST\r'); check('AUTO ends with Ctrl-C', c.until(lambda r: '10 REM a' in r[5:]))
run('NEW\r' + ''.join(f'{i} PRINT {i};\r' for i in range(10, 210, 10)) + 'CLS:LIST 100-200\r', 'pasted text keeps every key', lambda r: r[:12] == [f'{i} PRINT {i};' for i in range(100, 201, 10)] + ['Ok'])
run('NEW\rOPEN "SCRN:" FOR OUTPUT AS 1:PRINT #1,"via file":CLOSE\r', 'a file on the screen', lambda r: r[3] == 'via file')
run('CLOSE:OPEN "KYBD:" FOR INPUT AS 1:PRINT INPUT$(2,1);LOC(1)\r', 'a file on the keyboard', lambda r: r[0].startswith('CLOSE')); time.sleep(.3)
c.send('ab'); check('which waits for keys', c.until(lambda r: r[1] == 'ab 0')); c.send('CLOSE\r')
run('FILES "C:\\Windows\\System32\\*.*"\r', 'FILES of a large folder', lambda r: len(' '.join(r)) > 1200); c.send('\x03'); check('Ctrl-C stops FILES', c.until(lambda r: 'Ok' in r[1:] and not any(x[:1] in 'wWxX' for x in r if x)))
run('KEY OFF:WIDTH 40\r', 'WIDTH 40, KEY OFF', lambda r: r[0] == 'Ok' and not r[24])
c.send('WIDTH 80:KEY ON\r'); c.until(lambda r: r[24].startswith('1LIST'))
run('SCREEN 1:COLOR 1,1:LINE(80,40)-(239,159),2,BF:LOCATE 23,1:PRINT "hi";:LOCATE 7,1\r', 'SCREEN 1: a box and text, without Sixel',
    lambda r: r[22][:4] == 'h i' and c.attr[10][30] >> 4 & 7 == 5 and c.attr[10][10] >> 4 == 1)
run('SCREEN 2:PSET(9,9):PRINT POINT(9,9);POINT(8,9)\r', 'SCREEN 2', lambda r: ' 1  0' in r)
c.send('SCREEN 0:PRINT "text"\r'); check('back to text', c.until(lambda r: 'text' in r))
c.send('10 ON KEY(2) GOSUB 30:KEY(2) ON\r20 GOTO 20\r30 PRINT "F2 pressed":RETURN\rRUN\r'); c.until(lambda r: 'RUN' in r); time.sleep(.2)
c.send(F2); check('ON KEY(2) GOSUB', c.until(lambda r: 'F2 pressed' in r)); c.send('\x03'); check('Ctrl-C still stops it', c.until(lambda r: 'Break in 20' in r)); c.send('NEW\r')
def takes(cmd, name, least, most):
    c.send('\x1b[1;5H'); c.until(lambda r: not any(r[:24])); t = time.time(); c.send(cmd + ':PRINT "end"\r')
    ok = c.until(lambda r: 'end' in r); t = time.time() - t; check(f'{name}: {t:.2f} s', ok and least < t < most)


takes('PLAY "MFT120P4P4P4"', 'three quarter pauses in the foreground, the last one does not hold the program', .9, 1.5)
takes('PLAY "MBT120P4P4P4"', 'and in the background', 0, .6)
c.send('PLAY "MFT32P1P1P1P1"\r'); time.sleep(.3); c.send('\x03'); check('Ctrl-C stops PLAY', c.until(lambda r: r[23] != '' or 'Break' in r or r.count('Ok') > 1, 2))
c.resize(60, 20); check('too small a window says so', c.until(lambda r: '80 x 25' in ' '.join(r)))
c.resize(120, 35); check('and comes back', c.until(lambda r: r[24].startswith('1LIST')))
run('SYSTEM\r', 'SYSTEM', lambda r: True); check('exit code 0', c.code() == 0)
check('screen restored', b'\x1b[?1049l' in c.raw)
c.close()
c = Con(100, 30, '--com1=loop'); c.until(lambda r: r[2] == 'Ok')
run('10 OPEN "COM1:9600,N,8,1" AS 1\r20 A$=INPUT$(1,1)\rRUN\r', 'waiting for a serial port', lambda r: 'RUN' in r); time.sleep(.4)
c.send('\x03'); check('Ctrl-C stops the wait', c.until(lambda r: 'Break in 20' in r))
run('PRINT #1,"back";:PRINT INPUT$(4,1)\r', 'and the port still works', lambda r: 'back' in r[1:4])
c.send('SYSTEM\r'); check('exit with a port open', c.code() == 0); c.close()
name = os.path.join(tempfile.mkdtemp(), 'T.BAS')
open(name, 'w', newline='\r\n').write('10 PRINT "from file"\n20 IF INKEY$="" THEN 20 ELSE SYSTEM\n')
c = Con(80, 25, f'"{name}"'); check('program on the command line', c.until(lambda r: r[0] == 'from file' and not r[24]))
c.send('x'); check('which ends', c.code() == 0); c.close()
sys.exit(bool(bad))
