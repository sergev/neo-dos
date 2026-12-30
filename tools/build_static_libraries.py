#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Build libdecor and libsamplerate for Linux, to link them into neo-dos.

libSDL2.a of the distribution needs both, and the distribution has them only
as dynamic libraries. The pinned sources (tools/dependencies.json) are compiled
as their own build files do it, without Meson or CMake, into
build/static-libraries. The build is skipped when the stamp matches: same
sources, protocols, flags and compiler.

libdecor needs wayland-scanner (libwayland-bin) and the package
wayland-protocols; NEODOS_WAYLAND_PROTOCOLS names another folder than
/usr/share/wayland-protocols.

    python3 tools/build_static_libraries.py
"""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import build_env    # noqa: E402
import dependencies    # noqa: E402

OUT = ROOT / 'build/static-libraries'
FLAGS = ['-O2', '-fPIC', '-fvisibility=hidden', '-ffunction-sections', '-fdata-sections', '-D_GNU_SOURCE', '-DHAVE_CONFIG_H',
         f'-ffile-prefix-map={ROOT}=.']  # assert names the file; no path of this machine in the program
# By the flag of sdl2-config that each file replaces.
PRODUCTS = {'-ldecor-0': 'libdecor.o', '-lsamplerate': 'libsamplerate.a'}
SAMPLERATE_SOURCES = ('samplerate', 'src_linear', 'src_sinc', 'src_zoh')
SAMPLERATE_CONFIG = '''#define PACKAGE "libsamplerate"
#define VERSION "0.2.2"
#define CPU_CLIPS_NEGATIVE 0
#define CPU_CLIPS_POSITIVE 0
#define HAVE_STDBOOL_H 1
#define HAVE_VISIBILITY 1
#define ENABLE_SINC_FAST_CONVERTER 1
#define ENABLE_SINC_MEDIUM_CONVERTER 1
#define ENABLE_SINC_BEST_CONVERTER 1
'''
# The other files of src/ are for its plugins.
DECOR_SOURCES = ('libdecor', 'libdecor-fallback')
# The plugins are those of the desktop, in the folder of Debian and Ubuntu.
DECOR_CONFIG = '''#define VERSION "0.2.5"
#define LIBDECOR_PLUGIN_DIR "/usr/lib/x86_64-linux-gnu/libdecor/plugins-1"
#define LIBDECOR_PLUGIN_API_VERSION 1
#define HAVE_XDG_SHELL_V6 1
'''
PROTOCOLS = {'xdg-shell': 'stable/xdg-shell/xdg-shell.xml',
             'xdg-decoration': 'unstable/xdg-decoration/xdg-decoration-unstable-v1.xml'}


def libraries():
    """{'-ldecor-0': file, '-lsamplerate': file}, built when the stamp no longer matches."""
    environment = build_env.tool_environment()
    scanner = shutil.which('wayland-scanner')
    folder = Path(os.environ.get('NEODOS_WAYLAND_PROTOCOLS') or '/usr/share/wayland-protocols')
    protocols = {name: folder / path for name, path in PROTOCOLS.items()}
    if not scanner or not all(path.is_file() for path in protocols.values()):
        raise RuntimeError('Missing wayland-scanner or the Wayland protocols. On Ubuntu: sudo apt install libwayland-bin wayland-protocols')
    imports = [dependencies.ensure(name) for name in ('libdecor', 'libsamplerate')]

    def run(*command):
        return subprocess.run([str(item) for item in command], env=environment, check=True, stdout=subprocess.PIPE, text=True).stdout

    identity = hashlib.sha256(json.dumps([
        Path(__file__).read_text(), [item['archive_sha256'] for item in imports],
        [path.read_text() for path in protocols.values()], run('clang', '--version'), hashlib.sha256(Path(scanner).read_bytes()).hexdigest()]).encode()).hexdigest()
    result = {flag: OUT / name for flag, name in PRODUCTS.items()}
    stamp = OUT / 'stamp'
    if stamp.is_file() and stamp.read_text() == identity and all(path.is_file() for path in result.values()):
        return result
    OUT.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='work-', dir=OUT) as directory:
        work = Path(directory)

        def objects(name, config, sources, *flags):
            place = work / name
            place.mkdir(exist_ok=True)
            (place / 'config.h').write_text(config)
            for source in sources:
                run('clang', *FLAGS, '-I', place, *flags, '-c', source, '-o', place / f'{source.stem}.o')
            return [place / f'{source.stem}.o' for source in sources]

        samplerate = ROOT / 'third_party/libsamplerate'
        run('llvm-ar', 'rcs', work / PRODUCTS['-lsamplerate'], *objects(
            'samplerate', SAMPLERATE_CONFIG, [samplerate / f'src/{name}.c' for name in SAMPLERATE_SOURCES], '-I', samplerate / 'include'))

        decor = ROOT / 'third_party/libdecor/src'
        generated = work / 'decor'
        generated.mkdir()
        for name, path in protocols.items():
            run(scanner, 'client-header', path, generated / f'{name}-client-protocol.h')
            run(scanner, 'private-code', path, generated / f'{name}-protocol.c')
        joined = work / 'joined.o'
        run('ld.lld', '-r', '-o', joined, *objects(
            'decor', DECOR_CONFIG, [*(decor / f'{name}.c' for name in DECOR_SOURCES), *(generated / f'{name}-protocol.c' for name in protocols)],
            '-I', decor))
        # SDL has the same Wayland protocols under the same names.
        run('llvm-objcopy', '--wildcard', '--keep-global-symbol=libdecor_*', joined, work / PRODUCTS['-ldecor-0'])
        stamp.unlink(missing_ok=True)
        for path in result.values():
            os.replace(work / path.name, path)
    stamp.write_text(identity)
    return result


if __name__ == '__main__':
    print(*libraries().values(), sep='\n')
