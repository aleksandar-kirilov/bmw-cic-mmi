#!/usr/bin/env python3
"""Builds the volume bar and its USB stick with GCC for SH4 Linux (Debian / Ubuntu: gcc-sh4-linux-gnu); no QNX SDK needed.

usage: build.py [VERSION]      -> out/usb/ (the stick's root) and out/volbar-VERSION.zip
"""
import struct
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT.parents[1] / 'aa/tools'))
from encdec_sh import transform  # noqa: E402

CC, STRIP, READELF = ('sh4-linux-gnu-' + t for t in ('gcc', 'strip', 'readelf'))
FLAGS = ('-m4 -ml -mdiv=call-div1 -O2 -std=gnu99 -Wall -Wextra -Werror -ffreestanding -fno-stack-protector -fno-exceptions '
         '-fno-asynchronous-unwind-tables -fno-unwind-tables -fno-tree-loop-distribute-patterns -fno-strict-aliasing '
         '-fvisibility=hidden').split()
LINK = ('-m4 -ml -nostdlib -Wl,--hash-style=sysv -Wl,-z,norelro -Wl,--build-id=none -Wl,-z,noseparate-code '
        '-Wl,-z,max-page-size=0x1000 -Wl,-z,nocombreloc -Wl,--no-undefined').split()
LIBC = ('open close read write lseek fsync access unlink rename getpid usleep ftruncate shm_open mmap dlopen dlsym clock_gettime '
        'spawnl waitpid pthread_create pthread_detach devctl _init_libc exit __set_fpscr').split()
GF = ('gf_dev_attach gf_display_attach gf_layer_attach gf_layer_detach gf_layer_query_state gf_layer_enable gf_layer_disable '
      'gf_layer_set_surfaces gf_layer_set_src_viewport gf_layer_set_dst_viewport gf_layer_set_blending gf_layer_set_chroma '
      'gf_layer_update gf_display_get_layer_order gf_display_set_layer_order gf_surface_create_layer gf_surface_free '
      'gf_context_create gf_context_free gf_context_set_surface gf_context_set_fgcolor gf_draw_begin gf_draw_end gf_draw_rect '
      'gf_draw_flush').split()


def run(*a):
    subprocess.run([str(x) for x in a], check=True)


def stub(out, soname, names):
    """An empty library with the CIC library's name, only to link against."""
    c = out / (soname + '.c')
    c.write_text(''.join(f'void {n}(void) {{}}\n' for n in names) + ('char **environ;\n' if 'exit' in names else ''))
    run(CC, '-shared', '-nostdlib', '-fPIC', '-fno-builtin', '-w', f'-Wl,-soname,{soname}', '-Wl,--hash-style=sysv',
        '-o', out / soname, c)
    return out / soname


def finish(path, exe):
    """Strips, drops what QNX's loader does not know (GNU program headers) and checks the rest."""
    run(STRIP, '--strip-unneeded', path)
    d = bytearray(path.read_bytes())
    struct.pack_into('<I', d, 36, 1)
    phoff, = struct.unpack_from('<I', d, 28)
    size, n = struct.unpack_from('<HH', d, 42)
    for i in range(n):
        if struct.unpack_from('<I', d, phoff + i * size)[0] & 0xffff0000 == 0x64740000:
            struct.pack_into('<I', d, phoff + i * size, 0)
    path.write_bytes(d)
    text = subprocess.run([READELF, '-W', '-d', '-r', '--dyn-syms', path], check=True, capture_output=True, text=True).stdout
    relocs = {w for ln in text.splitlines() for w in ln.split() if w.startswith('R_SH_')}
    allowed = {'R_SH_GLOB_DAT', 'R_SH_JMP_SLOT', 'R_SH_RELATIVE'} | ({'R_SH_COPY'} if exe else set())
    bad = relocs - allowed
    if bad or 'TEXTREL' in text or 'GNU_HASH' in text or 'VERNEED' in text or 'INIT_ARRAY' in text:
        raise SystemExit(f'{path.name}: not for QNX\'s loader: {bad}\n{text}')
    known = set(LIBC) | set(GF)
    for ln in text.splitlines():
        f = ln.split()
        if len(f) >= 8 and f[6] == 'UND' and f[7] not in known:
            raise SystemExit(f'{path.name}: imports {f[7]}')
    return path


def compile_(out, src, version, *more):
    o = out / (Path(src).stem + '.o')
    run(CC, *FLAGS, *more, f'-DVB_VERSION="{version}"', '-c', ROOT / 'src' / src, '-o', o)
    return o


def main():
    version = sys.argv[1] if len(sys.argv) > 1 else 'dev'
    out = ROOT / 'out'
    usb = out / 'usb'
    pay = usb / 'VOLBAR'
    (pay / 'set').mkdir(parents=True, exist_ok=True)
    obj = out / 'obj'
    obj.mkdir(exist_ok=True)
    libc, gf = stub(obj, 'libc.so.2', LIBC), stub(obj, 'libgf.so.1', GF)
    for src, name in (('shim.c', 'VolBar.so'), ('volhook.c', 'libvolhook.so')):
        o = compile_(obj, src, version, '-fPIC')
        run(CC, '-shared', *LINK, f'-Wl,-soname,{name}', '-Wl,-init,on_load', '-Wl,-z,text', '-o', pay / name, o, libc, '-lgcc')
        finish(pay / name, False)
    o = compile_(obj, 'volbar.c', version, '-fno-pic', '-fno-pie')
    s = compile_(obj, 'start.S', version)
    run(CC, '-no-pie', *LINK, '-Wl,--dynamic-linker=/usr/lib/ldqnx.so.2', '-Wl,-z,now', '-Wl,-Ttext-segment=0x08040000',
        '-Wl,-e,_start', '-o', pay / 'volbar', s, o, gf, libc, '-lgcc')
    finish(pay / 'volbar', True)
    if (pay / 'VolBar.so').stat().st_size > 8192:
        raise SystemExit('VolBar.so is too big for the flash')
    for f in ('start.sh', 'VolBar.xml', 'VolBar.manifest'):
        (pay / f).write_bytes((ROOT / 'installer' / f).read_bytes())
    script = (ROOT / 'installer/copie_scr.plain.sh').read_text().replace('@VERSION@', version).encode()
    (usb / 'copie_scr.sh').write_bytes(transform(script))
    (usb / 'README.txt').write_bytes((ROOT / 'installer/README.txt').read_bytes().replace(b'\r\n', b'\n').replace(b'\n', b'\r\n'))
    for f in (pay / 'set').iterdir():          # no switch set
        f.unlink()
    (pay / 'set/README.txt').write_bytes(b'See README.txt\r\n')
    z = out / f'volbar-{version}.zip'
    with zipfile.ZipFile(z, 'w', zipfile.ZIP_DEFLATED) as a:
        for p in sorted(usb.rglob('*')):
            if p.is_file():
                a.write(p, p.relative_to(usb))
    for p in sorted(pay.iterdir()):
        if p.is_file():
            print(f'{p.stat().st_size:7} {p.name}')
    print(z)


if __name__ == '__main__':
    main()
