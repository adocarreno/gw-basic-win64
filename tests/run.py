"""Compare gwbasic.exe with the recorded transcripts of Microsoft's own code (tests/golden)."""
import glob, os, subprocess, sys, tempfile
here = os.path.dirname(os.path.abspath(__file__))
exe = os.path.abspath(os.path.join(here, '..', 'build', 'gwbasic.exe'))
bad = 0
for f in sorted(glob.glob(os.path.join(here, 'golden', '*.in'))):
    want = open(f[:-3] + '.out', 'rb').read()
    with tempfile.TemporaryDirectory() as d:
        got = subprocess.run([exe, '--com1=test', '--com2=test'], input=open(f, 'rb').read(), capture_output=True, timeout=60, cwd=d).stdout
        for p in glob.glob(os.path.join(d, 'printer*.txt')): got += b'== ' + os.path.basename(p).encode() + b'\r\n' + open(p, 'rb').read()
    ok = got == want
    bad += not ok
    print('ok  ' if ok else 'FAIL', os.path.basename(f))
sys.exit(bad > 0)
