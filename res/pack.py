"""Makes dist/gwbasic.exe (without debug data) and a zip with README and LICENSE; checks that nothing else is needed to run it."""
import hashlib, os, re, subprocess, sys, zipfile
os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
os.makedirs('dist', exist_ok=True)
exe = os.path.abspath('dist/gwbasic.exe')
subprocess.run(['llvm-strip', '-o', exe, 'build/gwbasic.exe'], check=True)
dlls = re.findall(r'DLL Name: (\S+)', subprocess.run(['llvm-objdump', '-p', exe], capture_output=True, text=True, check=True).stdout)
extra = [d for d in dlls if not re.fullmatch(r'(?i)(kernel32|user32|gdi32|winmm|advapi32)\.dll|api-ms-win-crt-.*\.dll', d)]
if not dlls or extra: sys.exit(f'needs files that Windows 11 does not have: {extra or "?"}')
version = subprocess.run([exe, '--version'], capture_output=True, text=True, check=True).stdout.split()[-1]
name = f'dist/gwbasic-{version}-win-x64.zip'
with zipfile.ZipFile(name, 'w', zipfile.ZIP_DEFLATED) as z:
    for f in exe, 'README.md', 'LICENSE': z.write(f, os.path.basename(f))
for f in 'dist/gwbasic.exe', name: print(f'{os.path.getsize(f):8} {f}  sha256 {hashlib.sha256(open(f, "rb").read()).hexdigest()}')
