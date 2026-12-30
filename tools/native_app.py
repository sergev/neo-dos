#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Andreas Horvath
"""Compile and link the programs of Neo-DOS into build/."""
import os
from pathlib import Path
import platform
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import build_env    # noqa: E402


def native_x64():
    return sys.platform == 'linux' and platform.machine() == 'x86_64'


def dos_vm_objects(flags, cache):
    """The DOS machine: tools/host_dos_vm.cpp, the provider
    over the libretro API, and the DOSBox Pure core. On Linux the core is one
    of the objects; on macOS it is a dynamic library the provider opens once
    per session, and the provider knows where it lies.
    The core is built by
    tools/build_dosbox_pure.py and reused while its stamp matches."""
    from build_dosbox_pure import core_dylib, core_object, state_identity
    from native_build import compile_objects
    linux = sys.platform.startswith('linux')
    core = core_object() if linux else core_dylib()
    defines = [f'-DNEODOS_CORE_ID="{state_identity()}"']
    if not linux:
        defines.insert(0, f'-DNEODOS_DOSBOX_CORE="{core.relative_to(ROOT)}"')
    objects = compile_objects(ROOT, [ROOT / 'tools/host_dos_vm.cpp'], [*flags, *defines], build_env.tool_environment(), cache)
    return [*objects, core] if linux else objects


# What the provider needs of src/. Every program links these.
DOS_SOURCES = ('dos_vm', 'sound_synth')


def build_dos_tool(source='neo_test.cpp', name='neo-test', *, sanitized=False, extra=(), compile_flags=(), link_flags=()):
    """build/<name> from tools/<source>, for MS-DOS from a disk
    image."""
    from native_build import compile_objects
    out = ROOT / 'build'
    out.mkdir(parents=True, exist_ok=True)
    flags = ['-std=c++17', '-g', '-pthread', '-Wimplicit-fallthrough', '-Werror=implicit-fallthrough', *compile_flags,
             *(['-O1', '-fsanitize=address,undefined'] if sanitized else ['-O2'])]
    cache = out / 'object-cache-dos'
    env = build_env.tool_environment()
    objects = dos_vm_objects(flags, cache)
    objects += compile_objects(ROOT, [ROOT / 'tools' / source, *(ROOT / 'tools' / item for item in extra),
                                      *(ROOT / 'src' / f'{item}.cpp' for item in DOS_SOURCES)], flags, env, cache)
    binary = out / name
    temporary = out / f'{name}.{os.getpid()}.tmp'
    try:
        subprocess.run(['clang++', *flags, *map(str, objects), *link_flags,
                        *(['-fuse-ld=lld', '-Wl,--gc-sections', '-ldl'] if sys.platform.startswith('linux') else []), '-o', str(temporary)],
                       cwd=ROOT, env=env, check=True)
        os.replace(temporary, binary)
    finally:
        temporary.unlink(missing_ok=True)
    return binary


def neoshare_include():
    """The folder of neoshare.inc, NEOSHARE.COM for tools/msdos_setup.cpp."""
    generated = ROOT / 'build/generated/neoshare.inc'
    text = ','.join(map(str, (ROOT / 'tools/dos_guest/neoshare.com').read_bytes())) + '\n'
    if not generated.is_file() or generated.read_text() != text:
        generated.parent.mkdir(parents=True, exist_ok=True)
        temporary = generated.with_name(f'{generated.name}.{os.getpid()}.tmp')
        temporary.write_text(text)
        os.replace(temporary, generated)
    return generated.parent


def sdl_libraries():
    """The linker flags of SDL 2. On Linux its static library, and with it
    those of build_static_libraries.py; only the libraries of the desktop
    stay dynamic."""
    if not sys.platform.startswith('linux'):
        return subprocess.check_output(['sdl2-config', '--libs'], text=True).split()
    from build_static_libraries import libraries
    flags = subprocess.check_output(['sdl2-config', '--static-libs'], text=True).split()
    if not any(flag.endswith('/libSDL2.a') and Path(flag).is_file() for flag in flags):
        raise RuntimeError('sdl2-config --static-libs names no libSDL2.a. On Ubuntu it is in libsdl2-dev.')
    built = libraries()
    # The decorations of the window are a plugin of the desktop. It is linked
    # with the libdecor of the desktop, and has to call this one, which made the window.
    return ['-Wl,--as-needed', '-Wl,--export-dynamic-symbol=libdecor_*', *(str(built.get(flag, flag)) for flag in flags)]


def build_dos_host(*, sanitized=False):
    """build/neo-dos, the window of MS-DOS (tools/neo_dos.cpp) and its
    setup (tools/msdos_setup.cpp)."""
    cflags = subprocess.check_output(['sdl2-config', '--cflags'], text=True).split()
    libs = sdl_libraries()
    cflags += ['-I', str(neoshare_include())]
    libs += ['-lz']
    extra = ('msdos_setup.cpp',)
    if sys.platform == 'darwin':
        extra += ('msdos_menu_mac.mm', 'msdos_dialogs_mac.mm')
        cflags += ['-fobjc-arc']
        libs += ['-framework', 'AppKit', '-framework', 'UniformTypeIdentifiers']
    return build_dos_tool('neo_dos.cpp', 'neo-dos-sanitized' if sanitized else 'neo-dos', sanitized=sanitized,
                          extra=extra, compile_flags=cflags, link_flags=libs)
