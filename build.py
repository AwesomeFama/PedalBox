"""Builds the plugin and the test program. Usage: python build.py [plugin] [render] [tester]
Builds the plugin and packs it with its pedals into a zip to give out: python build.py package
Makes a pedal's face picture from its FaceplateMaker spec: python build.py face "Silicon Bender" """
import os, platform, re, shlex, shutil, subprocess, sys, zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent; OUT = HERE/'out'
PCBSTUFF = Path(os.environ.get('PCBSTUFF', HERE.parent/'PCBstuff'))          # the repository with the pedal designs, the ngspice references and Python's packages
VCVARS = r'E:\Ohjelmat\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat'
FACEPLATES = HERE.parent/'FaceplateMaker/packages/cli/src/main.ts'
FLAGS = '/nologo /O2 /Oi /fp:fast /arch:AVX2 /std:c++20 /EHsc /MT /W3 /utf-8'
UNIX_FLAGS = ['-O3', '-std=c++20', '-ffast-math', '-fno-finite-math-only', '-Wall', '-fPIC', '-fvisibility=hidden']
X86_SIMD = ['-mavx2', '-mfma', '-mbmi', '-mbmi2']
KEEP_BACK = ['Testing circuits']                                                # categories that are not given out

def where(pedal):
    """The folder of a pedal, in whichever category it is."""
    return next((d for d in [HERE/'pedals'/pedal, *(HERE/'pedals').glob('*/'+pedal)] if d.is_dir()), None) or sys.exit(f'there is no pedal folder called {pedal}')

def version():
    return re.search(r'ABOUT = .*?"(\d+\.\d+\.\d+)"', (HERE/'src/plugin.cpp').read_text(encoding='utf-8'))[1]

def run(cmd, cwd=OUT):
    OUT.mkdir(parents=True, exist_ok=True)
    r = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, errors='replace')
    if r.returncode: sys.exit(r.stdout+r.stderr)
    return r.stdout

def cl(args, flags=FLAGS):
    OUT.mkdir(parents=True, exist_ok=True)
    r = subprocess.run(f'"{VCVARS}" >nul && cl {flags} {args}', shell=True, cwd=OUT, capture_output=True, text=True, errors='replace')
    if r.returncode: sys.exit(r.stdout+r.stderr)
    return r.stdout

def pkg_config(*pkgs):
    cflags = shlex.split(run(['pkg-config', '--cflags', *pkgs]))
    libs = shlex.split(run(['pkg-config', '--libs', *pkgs]))
    return cflags, libs

def render():
    if sys.platform == 'win32':
        print(cl(f'"{HERE/"src/render.cpp"}" /Fe:render.exe').strip()); return OUT/'render.exe'
    cxx = os.environ.get('CXX', 'clang++' if sys.platform == 'darwin' else 'c++')
    simd = X86_SIMD if platform.machine().lower() in ('x86_64', 'amd64') else []
    out = OUT/'render'
    run([cxx, *UNIX_FLAGS, *simd, str(HERE/'src/render.cpp'), '-o', str(out)])
    return out

def tester():
    if sys.platform == 'win32':
        print(cl(f'/I "{HERE/"tester/sim"}" "{HERE/"tester/sim/sim.cpp"}" /Fe:tester-sim.exe').strip()); return OUT/'tester-sim.exe'
    cxx = os.environ.get('CXX', 'clang++' if sys.platform == 'darwin' else 'c++')
    out = OUT/'tester-sim'
    run([cxx, '-O2', '-std=c++20', f'-I{HERE/"tester/sim"}', str(HERE/'tester/sim/sim.cpp'), '-o', str(out)])
    return out

def dll(name, *more):
    """The Windows plugin with its guard, which runs first and so is built for any 64-bit processor."""
    cl(f'/c {" ".join(more)} "{HERE/"src/guard.cpp"}" /Fo:{name}-guard.obj', FLAGS.replace(' /arch:AVX2', ''))
    print(cl(f'/LD "{HERE/"src/plugin.cpp"}" {name}-guard.obj /Fe:{name}.dll /link /ENTRY:guard /MAP:{name}.map').strip()); return OUT/f'{name}.dll'

def mac_plugin():
    cxx = os.environ.get('CXX', 'clang++')
    arches = os.environ.get('PEDALBOX_ARCH', 'arm64,x86_64').split(',')
    slices = []
    for arch in arches:
        arch = arch.strip(); simd = X86_SIMD if arch == 'x86_64' else []
        g_obj, p_obj, u_obj = OUT/f'guard-{arch}.o', OUT/f'plugin-{arch}.o', OUT/f'ui_mac-{arch}.o'
        bin_arch = OUT/f'pedal-box-{arch}.clap'
        run([cxx, *UNIX_FLAGS, '-arch', arch, '-c', str(HERE/'src/guard.cpp'), '-o', str(g_obj)])
        run([cxx, *UNIX_FLAGS, '-arch', arch, *simd, '-c', str(HERE/'src/plugin.cpp'), '-o', str(p_obj)])
        run([cxx, *UNIX_FLAGS, '-arch', arch, '-x', 'objective-c++', '-fobjc-arc', '-c', str(HERE/'src/ui_mac.mm'), '-o', str(u_obj)])
        run([cxx, '-arch', arch, '-bundle', str(g_obj), str(p_obj), str(u_obj), '-framework', 'Cocoa', '-framework', 'CoreGraphics', '-framework', 'ImageIO', '-o', str(bin_arch)])
        slices.append(bin_arch)
    bundle = HERE/'plugin/Pedal Box.clap'; macos = bundle/'Contents/MacOS'; macos.mkdir(parents=True, exist_ok=True)
    exe = macos/'Pedal Box'
    if len(slices) == 1: shutil.copyfile(slices[0], exe)
    else: run(['lipo', '-create', *(str(s) for s in slices), '-output', str(exe)])
    exe.chmod(0o755)
    v = version()
    (bundle/'Contents/Info.plist').write_text(f"""<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleExecutable</key><string>Pedal Box</string>
<key>CFBundleIdentifier</key><string>pcbstuff.pedal-box</string>
<key>CFBundleName</key><string>Pedal Box</string>
<key>CFBundlePackageType</key><string>BNDL</string>
<key>CFBundleShortVersionString</key><string>{v}</string>
<key>CFBundleVersion</key><string>{v}</string>
<key>LSMinimumSystemVersion</key><string>11.0</string>
</dict></plist>
""", encoding='utf-8')
    return bundle

def linux_plugin():
    cxx = os.environ.get('CXX', 'c++')
    simd = X86_SIMD if platform.machine().lower() in ('x86_64', 'amd64') else []
    cflags, libs = pkg_config('x11', 'cairo', 'pangocairo')
    g_obj, p_obj, u_obj = OUT/'guard.o', OUT/'plugin.o', OUT/'ui_linux.o'
    made = OUT/'pedal-box.clap'
    run([cxx, *UNIX_FLAGS, '-c', str(HERE/'src/guard.cpp'), '-o', str(g_obj)])
    run([cxx, *UNIX_FLAGS, *simd, '-c', str(HERE/'src/plugin.cpp'), '-o', str(p_obj)])
    run([cxx, *UNIX_FLAGS, *cflags, '-c', str(HERE/'src/ui_linux.cpp'), '-o', str(u_obj)])
    run([cxx, '-shared', str(g_obj), str(p_obj), str(u_obj), *libs, '-lpthread', '-lrt', '-o', str(made)])
    to = HERE/'plugin/Pedal Box.clap'; to.parent.mkdir(exist_ok=True); shutil.copyfile(made, to)
    return to

def plugin():
    if sys.platform == 'darwin': return mac_plugin()
    if sys.platform.startswith('linux'): return linux_plugin()
    made = dll('pedal-box'); to = HERE/'plugin/Pedal Box.clap'; to.parent.mkdir(exist_ok=True)
    try: shutil.copyfile(made, to)
    except PermissionError: sys.exit(f'{to} is in use: close the program that has the plugin open, then build again')
    return to

def package():
    """Only files that git knows go in, and of a pedal only what the plugin reads."""
    clap = plugin(); v = version()
    known = subprocess.run(['git', 'ls-files', '-z', 'pedals'], cwd=HERE, capture_output=True, check=True).stdout.decode().split('\0')[:-1]
    pedals = [f for f in known if f.split('/')[1] not in KEEP_BACK and (f.count('/') == 1 or f.count('/') == 3 and (f.endswith(('/pedal.txt', '/face.png', '.cir'))))]
    licence = HERE/'LICENSE'
    os_name = 'Windows' if sys.platform == 'win32' else 'macOS' if sys.platform == 'darwin' else 'Linux'
    to = OUT/f'Pedal Box {v} {os_name}.zip'
    with zipfile.ZipFile(to, 'w', zipfile.ZIP_DEFLATED) as z:
        if clap.is_dir():
            for f in sorted(clap.rglob('*')):
                if f.is_file(): z.write(f, 'Pedal Box/Pedal Box.clap/' + f.relative_to(clap).as_posix())
        else:
            z.write(clap, 'Pedal Box/Pedal Box.clap')
        z.write(HERE/'Third-party notices.txt', 'Pedal Box/Third-party notices.txt')
        z.writestr('Pedal Box/README.txt', (HERE/'package/README.txt').read_text(encoding='utf-8').replace('@VERSION@', v))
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
