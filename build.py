"""Builds the test program. Usage: python build.py [render]"""
import subprocess, sys
from pathlib import Path

HERE = Path(__file__).resolve().parent; OUT = HERE.parent/'tmp/pedal-box'
VCVARS = r'E:\Ohjelmat\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat'
FLAGS = '/nologo /O2 /Oi /fp:fast /arch:AVX2 /std:c++20 /EHsc /MT /W3 /utf-8'

def cl(args):
    OUT.mkdir(parents=True, exist_ok=True)
    r = subprocess.run(f'"{VCVARS}" >nul && cl {FLAGS} {args}', shell=True, cwd=OUT, capture_output=True, text=True, errors='replace')
    if r.returncode: sys.exit(r.stdout+r.stderr)
    return r.stdout

def render(): print(cl(f'"{HERE/"src/render.cpp"}" /Fe:render.exe').strip()); return OUT/'render.exe'

if __name__ == '__main__':
    for part in sys.argv[1:] or ['render']: globals()[part]()
