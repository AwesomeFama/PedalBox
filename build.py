"""Builds the plugin and the test program. Usage: python build.py [plugin] [vst3] [render]
Builds and packs plugins with their pedals into zips to give out: python build.py package [package_vst3]
Makes a pedal's face picture from its FaceplateMaker spec: python build.py face "FZ-2" """
import os, platform, re, shlex, shutil, subprocess, sys, zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent; OUT = HERE/'out'
PCBSTUFF = Path(os.environ.get('PCBSTUFF', HERE.parent/'PCBstuff'))          # the repository with our own pedal designs, for designs.py only
def _find_vcvars():
    if env := os.environ.get('VCVARS'): return env
    vswhere = Path(os.environ.get('ProgramFiles(x86)', r'C:\Program Files (x86)'))/'Microsoft Visual Studio/Installer/vswhere.exe'
    if vswhere.is_file():
        r = subprocess.run([str(vswhere), '-latest', '-prerelease', '-products', '*', '-requires', 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64', '-property', 'installationPath'], capture_output=True, text=True)
        for line in r.stdout.splitlines():
            p = Path(line.strip())/'VC/Auxiliary/Build/vcvars64.bat'
            if p.is_file(): return str(p)
    roots = [Path(os.environ.get(k, '')) for k in ('ProgramFiles', 'ProgramFiles(x86)') if os.environ.get(k)]
    for drive in 'CDEF':
        try:
            for p in Path(f'{drive}:/').iterdir():
                try:
                    if (p/'Microsoft Visual Studio').is_dir(): roots.append(p)
                except OSError: pass
        except OSError: pass
    for root in roots:
        try:
            for p in sorted((root/'Microsoft Visual Studio').glob('*/*/VC/Auxiliary/Build/vcvars64.bat'), reverse=True):
                if p.is_file(): return str(p)
        except OSError: pass
    return ''

VCVARS = _find_vcvars() if sys.platform == 'win32' else ''
FACEPLATES = HERE.parent/'FaceplateMaker/packages/cli/src/main.ts'
FLAGS = '/nologo /O2 /Oi /fp:fast /arch:AVX2 /std:c++20 /EHsc /MT /W3 /utf-8'
UNIX_FLAGS = ['-O3', '-std=c++20', '-ffast-math', '-fno-finite-math-only', '-Wall', '-fPIC', '-fvisibility=hidden']
X86_SIMD = ['-mavx2', '-mfma', '-mbmi', '-mbmi2']
KEEP_BACK = ['Personal']                                                  # categories that are not given out

def where(pedal):
    """The folder of a pedal, in whichever category it is."""
    return next((d for d in [HERE/'pedals'/pedal, *(HERE/'pedals').glob('*/'+pedal)] if d.is_dir()), None) or sys.exit(f'there is no pedal folder called {pedal}')

def version():
    return re.search(r'ABOUT = .*?"(\d+\.\d+\.\d+(?:-[0-9A-Za-z.-]+)?)"', (HERE/'src/plugin.cpp').read_text(encoding='utf-8'))[1]

def run(cmd, cwd=OUT):
    OUT.mkdir(parents=True, exist_ok=True)
    r = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, errors='replace')
    if r.returncode: sys.exit(r.stdout+r.stderr)
    return r.stdout

def cl(args, flags=FLAGS):
    OUT.mkdir(parents=True, exist_ok=True)
    prefix = '' if shutil.which('cl') else f'"{VCVARS}" >nul && '
    r = subprocess.run(f'{prefix}cl {flags} {args}', shell=True, cwd=OUT, capture_output=True, text=True, errors='replace')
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
<key>CFBundleVersion</key><string>{v.split('-')[0]}</string>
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

def _copy_plugin(src, dst):
    dst.parent.mkdir(exist_ok=True)
    if src.is_dir():
        if dst.exists():
            try: shutil.rmtree(dst)
            except PermissionError: sys.exit(f'{dst} is in use: close the program that has the plugin open, then build again')
        shutil.copytree(src, dst)
    else:
        try: shutil.copyfile(src, dst)
        except PermissionError: sys.exit(f'{dst} is in use: close the program that has the plugin open, then build again')
    return dst

def vst3():
    """Builds both CLAP and VST3 via CMake + clap-wrapper and copies them into plugin/."""
    build_dir = OUT/'cmake-build'
    cfg = ['cmake', '-S', str(HERE), '-B', str(build_dir), '-DCMAKE_BUILD_TYPE=Release']
    if sys.platform == 'darwin':
        arches = ';'.join(a.strip() for a in os.environ.get('PEDALBOX_ARCH', 'arm64,x86_64').split(','))
        cfg.append(f'-DCMAKE_OSX_ARCHITECTURES={arches}')
    if sys.platform == 'win32':
        cfg.extend(['-G', 'Ninja'])
        use_vcvars = not (shutil.which('cl') and shutil.which('cmake') and shutil.which('ninja'))
        build_cmd = ['cmake', '--build', str(build_dir), '--config', 'Release', '--target', 'pedal-box_all']
        if use_vcvars:
            cmd = f'"{VCVARS}" >nul && ' + subprocess.list2cmdline(cfg) + ' && ' + subprocess.list2cmdline(build_cmd)
            r = subprocess.run(cmd, shell=True, cwd=HERE, capture_output=True, text=True, errors='replace')
            if r.returncode: sys.exit(r.stdout+r.stderr)
        else:
            run(cfg, cwd=HERE); run(build_cmd, cwd=HERE)
    else:
        if shutil.which('ninja'): cfg.extend(['-G', 'Ninja'])
        run(cfg, cwd=HERE); run(['cmake', '--build', str(build_dir), '--config', 'Release', '--target', 'pedal-box_all', '--parallel'], cwd=HERE)
    art = build_dir/'artifacts'
    clap_src = art/'CLAP'/'Pedal Box.clap' if sys.platform == 'win32' else art/'Pedal Box.clap'
    vst3_src = art/'VST3'/'Pedal Box.vst3' if sys.platform == 'win32' else art/'Pedal Box.vst3'
    _copy_plugin(clap_src, HERE/'plugin/Pedal Box.clap')
    return _copy_plugin(vst3_src, HERE/'plugin/Pedal Box.vst3')

def _tracked_pedals():
    known = subprocess.run(['git', 'ls-files', '-z', 'pedals'], cwd=HERE, capture_output=True, check=True).stdout.decode().split('\0')[:-1]
    return [f for f in known if f.split('/')[1] not in KEEP_BACK and (f.count('/') == 1 or (f.startswith('pedals/library/') and f.endswith('.txt')) or f.count('/') == 3 and (f.endswith(('/pedal.txt', '/face.png', '.cir'))))]

def _write_path(z, src, arc_prefix):
    if src.is_dir():
        for f in sorted(src.rglob('*')):
            if f.is_file():
                zi = zipfile.ZipInfo.from_file(f, arc_prefix + '/' + f.relative_to(src).as_posix())
                zi.compress_type = zipfile.ZIP_DEFLATED
                with open(f, 'rb') as fp: z.writestr(zi, fp.read())
    else:
        z.write(src, arc_prefix)

def package():
    """Only files that git knows go in, and of a pedal only what the plugin reads."""
    clap = HERE/'plugin/Pedal Box.clap' if os.environ.get('PEDALBOX_NO_BUILD') and (HERE/'plugin/Pedal Box.clap').exists() else plugin()
    v = version(); pedals = _tracked_pedals(); licence = HERE/'LICENSE'
    os_name = 'Windows' if sys.platform == 'win32' else 'macOS' if sys.platform == 'darwin' else 'Linux'
    to = OUT/f'Pedal Box {v} {os_name}.zip'
    with zipfile.ZipFile(to, 'w', zipfile.ZIP_DEFLATED) as z:
        _write_path(z, clap, 'Pedal Box/Pedal Box.clap')
        z.write(HERE/'Third-party notices.txt', 'Pedal Box/Third-party notices.txt')
        z.writestr('Pedal Box/README.txt', (HERE/'package/README.txt').read_text(encoding='utf-8').replace('@VERSION@', v))
        if licence.exists(): z.write(licence, 'Pedal Box/Licence.txt')
        for f in pedals: z.write(HERE/f, 'Pedal Box/'+f)
    print(f'{to}: {sum(f.endswith("/pedal.txt") for f in pedals)} pedals, {to.stat().st_size/1e6:.1f} MB')
    if not licence.exists(): print('NOT READY TO GIVE OUT: there is no LICENSE file yet')
    return to

def package_vst3():
    """Packs the VST3 bundle (self-contained with pedals inside Contents/Resources/pedals) into a zip."""
    bundle = HERE/'plugin/Pedal Box.vst3' if os.environ.get('PEDALBOX_NO_BUILD') and (HERE/'plugin/Pedal Box.vst3').exists() else vst3()
    v = version(); pedals = _tracked_pedals(); licence = HERE/'LICENSE'
    os_name = 'Windows' if sys.platform == 'win32' else 'macOS' if sys.platform == 'darwin' else 'Linux'
    to = OUT/f'Pedal Box {v} {os_name} VST3.zip'
    with zipfile.ZipFile(to, 'w', zipfile.ZIP_DEFLATED) as z:
        _write_path(z, bundle, 'Pedal Box VST3/Pedal Box.vst3')
        for f in pedals: z.write(HERE/f, 'Pedal Box VST3/Pedal Box.vst3/Contents/Resources/'+f)
        z.write(HERE/'Third-party notices.txt', 'Pedal Box VST3/Third-party notices.txt')
        z.writestr('Pedal Box VST3/README.txt', (HERE/'package/README-VST3.txt').read_text(encoding='utf-8').replace('@VERSION@', v))
        if licence.exists(): z.write(licence, 'Pedal Box VST3/Licence.txt')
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
