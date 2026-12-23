"""Run sessions on Microsoft's source and on gwbasic.exe and show the first differences.

usage: python -I compare.py <GW-BASIC source dir> <gwbasic.exe> [--record] <session.in>...
--record writes the reference transcript next to the session as .out (the golden files).
"""
import difflib, os, subprocess, sys, tempfile
from concurrent.futures import ProcessPoolExecutor
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from refrun import Ref


def one(job):
    src, exe, rec, f = job
    ref = Ref(src)
    t = open(f, encoding='latin1', newline='').read().replace('\r\n', '\n')
    note, msg = '', []
    try: want = ref.session(t)
    except Exception as e: want = bytes(ref.out); note = f'  [reference stopped: {type(e).__name__} {e}]'
    with tempfile.TemporaryDirectory() as d:
        try: got = subprocess.run([exe, '--com1=test', '--com2=test'], input=t.encode('latin1'), capture_output=True, timeout=20, cwd=d).stdout
        except subprocess.TimeoutExpired as e: got = (e.stdout or b'')[:100000] + b'<timeout>'
        mine = {n.upper(): open(os.path.join(d, n), 'rb').read() for n in os.listdir(d)}
    disk = {n: bytes(v) for n, v in ref.dos.disk.items()}
    for n in sorted(disk.keys() | mine.keys()):
        if disk.get(n) != mine.get(n): msg.append(f'  file {n}\n  ref  {disk.get(n)!r}'[:600]); msg.append(f'  mine {mine.get(n)!r}'[:600]); note += ' [files differ]'
    w, g = want.split(b'\r\n'), got.split(b'\r\n')
    diff = [x for x in difflib.SequenceMatcher(None, w, g, False).get_opcodes() if x[0] != 'equal']
    msg.insert(0, f"{'same' if not diff else 'DIFF'} {os.path.basename(f)} ({len(w)} lines){note}")
    for _, a, b, c, d in diff[:12]:
        for k in range(max(0, a - 2), a): msg.append('       ' + w[k].decode('latin1')[:150])
        for k in range(a, min(b, a + 4)): msg.append('  ref  ' + repr(w[k])[1:150])
        for k in range(c, min(d, c + 4)): msg.append('  mine ' + repr(g[k])[1:150])
    if rec and not diff and not note:
        for n in sorted(disk):                                  # as in tests/run.py
            if n.startswith('PRINTER'): want += b'== ' + n.lower().encode() + b'\r\n' + disk[n]
        open(os.path.splitext(f)[0] + '.out', 'wb').write(want)
    return bool(diff or 'differ' in note), '\n'.join(msg)


def main():
    a = sys.argv[1:]
    rec = '--record' in a
    a = [x for x in a if x != '--record']; a[1] = os.path.abspath(a[1])
    with ProcessPoolExecutor(min(6, os.cpu_count() or 1)) as pool:
        r = list(pool.map(one, [(a[0], a[1], rec, f) for f in a[2:]]))
    print('\n'.join(m for _, m in r))
    sys.exit(any(b for b, _ in r))


if __name__ == '__main__': main()
