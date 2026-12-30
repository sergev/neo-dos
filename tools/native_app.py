#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Andreas Horvath
"""Compile and link the programs of Neo-DOS into build/native-app."""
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
    over the libretro API, which opens the DOSBox Pure core as a dynamic
    library, one image per session.
    The core is built by
    tools/build_dosbox_pure.py and reused while its stamp matches."""
    from build_dosbox_pure import core_dylib, state_identity
    from native_build import compile_objects
    # The core is a dynamic library the provider opens once per session;
    # the provider knows where it lies.
    core = core_dylib()
    objects = compile_objects(ROOT, [ROOT / 'tools/host_dos_vm.cpp'], [*flags, f'-DNEO98_DOSBOX_CORE="{core.relative_to(ROOT)}"', f'-DNEO98_DOS_CORE_ID="{state_identity()}"'],
                              build_env.tool_environment(), cache)
    return objects


# What the provider needs of src/. Every program links these.
DOS_SOURCES = ('dos_vm', 'sound_synth', 'sound_microphone', 'sound_mixer', 'pc_speaker', 'volume')


def build_dos_tool(source='msdos_run.cpp', name='msdos-run', *, sanitized=False, extra=(), compile_flags=(), link_flags=()):
    """build/native-app/<name> from tools/<source>, for MS-DOS from a disk
    image."""
    from native_build import compile_objects
    out = ROOT / 'build/native-app'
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
                        *(['-ldl'] if sys.platform.startswith('linux') else []), '-o', str(temporary)],
                       cwd=ROOT, env=env, check=True)
        os.replace(temporary, binary)
    finally:
        temporary.unlink(missing_ok=True)
    return binary


def build_dos_setup(*, sanitized=False):
    """build/native-app/msdos-setup (tools/msdos_setup.cpp), with NEOSHARE.COM in it."""
    generated = ROOT / 'build/generated/neoshare.inc'
    text = ','.join(map(str, (ROOT / 'tools/dos_guest/neoshare.com').read_bytes())) + '\n'
    if not generated.is_file() or generated.read_text() != text:
        generated.parent.mkdir(parents=True, exist_ok=True)
        temporary = generated.with_name(f'{generated.name}.{os.getpid()}.tmp')
        temporary.write_text(text)
        os.replace(temporary, generated)
    return build_dos_tool('msdos_setup.cpp', 'msdos-setup-sanitized' if sanitized else 'msdos-setup', sanitized=sanitized,
                          compile_flags=['-I', str(generated.parent)], link_flags=['-lz'])


def build_dos_host(*, sanitized=False):
    """build/native-app/neo-dos, the window of MS-DOS (tools/neo_dos.cpp)."""
    cflags = subprocess.check_output(['sdl2-config', '--cflags'], text=True).split()
    libs = subprocess.check_output(['sdl2-config', '--libs'], text=True).split()
    extra = ()
    if sys.platform == 'darwin':
        extra = ('msdos_menu_mac.mm', 'msdos_dialogs_mac.mm')
        cflags += ['-fobjc-arc']
        libs += ['-framework', 'AppKit', '-framework', 'UniformTypeIdentifiers']
    return build_dos_tool('neo_dos.cpp', 'neo-dos-sanitized' if sanitized else 'neo-dos', sanitized=sanitized,
                          extra=extra, compile_flags=cflags, link_flags=libs)
