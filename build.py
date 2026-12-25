"""Builds the plugin and the test program. Usage: python build.py [plugin] [render] [tester]
Builds the plugin and packs it with its pedals into a zip to give out: python build.py package
Makes a pedal's face picture from its FaceplateMaker spec: python build.py face "Silicon Bender" """
import os, re, shutil, subprocess, sys, zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent; OUT = HERE/'out'
PCBSTUFF = Path(os.environ.get('PCBSTUFF', HERE.parent/'PCBstuff'))          # the repository with the pedal designs, the ngspice references and Python's packages
VCVARS = r'E:\Ohjelmat\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat'
FACEPLATES = HERE.parent/'FaceplateMaker/packages/cli/src/main.ts'
FLAGS = '/nologo /O2 /Oi /fp:fast /arch:AVX2 /std:c++20 /EHsc /MT /W3 /utf-8'
KEEP_BACK = ['Testing circuits']                                                # categories that are not given out

def where(pedal):
    """The folder of a pedal, in whichever category it is."""
    return next((d for d in [HERE/'pedals'/pedal, *(HERE/'pedals').glob('*/'+pedal)] if d.is_dir()), None) or sys.exit(f'there is no pedal folder called {pedal}')

def cl(args, flags=FLAGS):
    OUT.mkdir(parents=True, exist_ok=True)
    r = subprocess.run(f'"{VCVARS}" >nul && cl {flags} {args}', shell=True, cwd=OUT, capture_output=True, text=True, errors='replace')
    if r.returncode: sys.exit(r.stdout+r.stderr)
    return r.stdout

def render(): print(cl(f'"{HERE/"src/render.cpp"}" /Fe:render.exe').strip()); return OUT/'render.exe'

def tester(): print(cl(f'/I "{HERE/"tester/sim"}" "{HERE/"tester/sim/sim.cpp"}" /Fe:tester-sim.exe').strip()); return OUT/'tester-sim.exe'   # the component tester's firmware on a simulated board

def dll(name, *more):
    """The plugin with its guard, which runs first and so is built for any 64-bit processor."""
    cl(f'/c {" ".join(more)} "{HERE/"src/guard.cpp"}" /Fo:{name}-guard.obj', FLAGS.replace(' /arch:AVX2', ''))
    print(cl(f'/LD "{HERE/"src/plugin.cpp"}" {name}-guard.obj /Fe:{name}.dll /link /ENTRY:guard /MAP:{name}.map').strip()); return OUT/f'{name}.dll'

def plugin():
    made = dll('pedal-box'); to = HERE/'plugin/Pedal Box.clap'; to.parent.mkdir(exist_ok=True)
    try: shutil.copyfile(made, to)
    except PermissionError: sys.exit(f'{to} is in use: close the program that has the plugin open, then build again')
    return to

def package():
    """Only files that git knows go in, and of a pedal only what the plugin reads."""
    clap = plugin(); version = re.search(r'ABOUT = .*?"(\d+\.\d+\.\d+)"', (HERE/'src/plugin.cpp').read_text(encoding='utf-8'))[1]
    known = subprocess.run(['git', 'ls-files', '-z', 'pedals'], cwd=HERE, capture_output=True, check=True).stdout.decode().split('\0')[:-1]
    pedals = [f for f in known if f.split('/')[1] not in KEEP_BACK and (f.count('/') == 1 or f.count('/') == 3 and (f.endswith(('/pedal.txt', '/face.png', '.cir'))))]
    licence = HERE/'LICENSE'; to = OUT/f'Pedal Box {version} Windows.zip'
    with zipfile.ZipFile(to, 'w', zipfile.ZIP_DEFLATED) as z:
        z.write(clap, 'Pedal Box/Pedal Box.clap'); z.write(HERE/'Third-party notices.txt', 'Pedal Box/Third-party notices.txt')
        z.writestr('Pedal Box/README.txt', (HERE/'package/README.txt').read_text(encoding='utf-8').replace('@VERSION@', version))
        if licence.exists(): z.write(licence, 'Pedal Box/Licence.txt')
        for f in pedals: z.write(HERE/f, 'Pedal Box/'+f)
    print(f'{to}: {sum(f.endswith("/pedal.txt") for f in pedals)} pedals, {to.stat().st_size/1e6:.1f} MB')
    if not licence.exists(): print('NOT READY TO GIVE OUT: there is no LICENSE file yet')
    return to

def face(pedal):
    from PIL import Image
    d = where(pedal); subprocess.run(['node', str(FACEPLATES), 'build', str(d/'faceplate/faceplate.json')], check=True)
    im = Image.open(d/'faceplate/build/front.png').convert('RGB'); im.resize((900, round(900*im.height/im.width)), Image.LANCZOS).save(d/'face.png', optimize=True)

if __name__ == '__main__':
    if sys.argv[1:2] == ['face']: face(sys.argv[2])
    else: [globals()[part]() for part in sys.argv[1:] or ['render', 'plugin']]
