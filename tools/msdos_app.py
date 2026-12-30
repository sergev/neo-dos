#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Package the MS-DOS window: build/Neo-DOS.app, or on Linux
build/Neo-DOS.AppDir with its archive and, with --appimage, its AppImage.

    python3 neo.py dos-app

The package starts on a computer without this checkout, Homebrew or Python:

    the window and msdos-run       tools/neo98_dos.cpp, tools/msdos_run.cpp
    libdosbox-pure, SDL            the machine and the window library
    setup/tools/                   tools/setup_msdos.py and what it reads
    toolkit/                       mtools and Python for the setup
                                   (tools/setup_toolkit.py --dos)

No file of MS-DOS is in it: the first start downloads the installation
CD, or asks for it (tools/msdos_first_start.h). It stands beside tools/mac_app.py and
tools/linux_app.py, whose parts it uses, until those lose Windows.
docs/MSDOS.md.
"""
import argparse
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tarfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'tools'))
import mac_app    # noqa: E402

BUILD = ROOT / 'build'
IDENTIFIER = 'at.andreas-horvath.neo98.dos'
SETUP_FILES = ('setup_msdos.py', 'msdos_download.py', 'msdos_images.py', 'dos_guest/neoshare.com')
PROGRAMS = ('neo98-dos', 'msdos-run')
DESCRIPTION = 'MS-DOS 7.1 in a window'
# The prompt on a black screen, the letters on the grid of mac_app.DIGITS.
LETTERS = {'C': ('.####', '#....', '#....', '#....', '#....', '#....', '.####'),
           ':': ('.....', '..#..', '..#..', '.....', '..#..', '..#..', '.....'),
           '\\': ('#....', '#....', '.#...', '..#..', '...#.', '....#', '....#'),
           '>': ('#....', '.#...', '..#..', '...#.', '..#..', '.#...', '#....')}
SVG = '''<svg xmlns="http://www.w3.org/2000/svg" width="256" height="256" viewBox="0 0 256 256">
<rect x="12" y="12" width="232" height="232" rx="46" fill="#aaa89c"/>
<rect x="36" y="44" width="184" height="152" rx="14" fill="#000"/>
<path fill="#c8c8c8" d="{}"/>
</svg>
'''


def marks(left, top, cell):
    """The squares of "C:\\>" and the cursor: (x, y, width, height)."""
    for position, letter in enumerate('C:\\>'):
        for row, line in enumerate(LETTERS[letter]):
            for column, mark in enumerate(line):
                if mark == '#':
                    yield left + (position * 6 + column) * cell, top + row * cell, cell, cell
    yield left + 24 * cell, top + 6 * cell, 5 * cell, cell


def draw_icon(path, size=2048):
    canvas, unit = mac_app.Canvas(size), size / 1024
    canvas.rounded(100 * unit, 100 * unit, 924 * unit, 924 * unit, 185 * unit, (190, 186, 172), (140, 137, 126))
    canvas.rounded(180 * unit, 210 * unit, 844 * unit, 760 * unit, 50 * unit, (0, 0, 0), (0, 0, 0))
    for x, y, width, height in marks(222, 415, 20):
        canvas.rect(x * unit, y * unit, (x + width) * unit + 1, (y + height) * unit + 1, (200, 200, 200, 255))
    canvas.png(path)


def toolkit():
    """build/msdos-toolkit, made at the first call."""
    import setup_toolkit
    if not (setup_toolkit.DOS_OUT / 'manifest.json').is_file():
        setup_toolkit.build(dos=True)
    return setup_toolkit.DOS_OUT


def binaries(build):
    from native_app import build_dos_host, build_dos_tool
    if build:
        build_dos_host()
        build_dos_tool()
    paths = [BUILD / 'native-app' / name for name in PROGRAMS]
    for path in paths:
        if not path.is_file():
            raise RuntimeError(f'{path} is missing; run python3 neo.py build first')
    return paths


def copy_setup(folder):
    for name in SETUP_FILES:
        target = folder / 'setup/tools' / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / 'tools' / name, target)


def copy_licenses(folder):
    for name in ('COPYING', 'THIRD_PARTY.md'):
        shutil.copyfile(ROOT / name, folder / name)
    shutil.copytree(ROOT / 'LICENSES', folder / 'LICENSES')
    shutil.copyfile(ROOT / 'third_party/dosbox-pure/LICENSE', folder / 'DOSBox-Pure-LICENSE')


def info_plist(version, revision, minimum):
    folders = 'Neo-DOS shows MS-DOS the folder you share with it, and reads the disk images you choose.'
    return {
        'CFBundleName': 'Neo-DOS', 'CFBundleDisplayName': 'Neo-DOS', 'CFBundleIdentifier': IDENTIFIER,
        'CFBundleExecutable': 'neo98-dos', 'CFBundlePackageType': 'APPL', 'CFBundleInfoDictionaryVersion': '6.0',
        'CFBundleShortVersionString': version, 'CFBundleVersion': revision, 'CFBundleIconFile': 'Neo98',
        'CFBundleDevelopmentRegion': 'en', 'LSMinimumSystemVersion': minimum,
        'LSApplicationCategoryType': 'public.app-category.utilities', 'NSHighResolutionCapable': True,
        'NSPrincipalClass': 'NSApplication', 'NSSupportsAutomaticGraphicsSwitching': True,
        **{f'NS{name}UsageDescription': folders
           for name in ('DocumentsFolder', 'DesktopFolder', 'DownloadsFolder', 'RemovableVolumes', 'NetworkVolumes')},
        'NSLocalNetworkUsageDescription': 'MS-DOS programs reach the computers of your network through Neo-DOS.',
        'NSHumanReadableCopyright': 'Neo-DOS, GPL-2.0-or-later. MS-DOS is not included.',
        # Offered under "Open With"; a disk image still opens as before.
        'CFBundleDocumentTypes': [
            {'CFBundleTypeName': 'Disk image', 'CFBundleTypeRole': 'Viewer', 'LSHandlerRank': 'Alternate',
             'CFBundleTypeExtensions': ['img', 'ima', 'flp', 'vfd', 'iso', 'cue', 'chd']}],
    }


def sign(path, program=False):
    identity = mac_app.signing_identity()
    options = [] if identity == '-' else ['--options', 'runtime', '--timestamp']
    if program:
        options += ['--entitlements', str(ROOT / 'tools/neo98_dos.entitlements')]
    result = subprocess.run(['codesign', '--force', '--sign', identity, *options, str(path)], capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError(f'codesign {path}: {result.stderr.strip()}')


def build_mac(build=True, target=BUILD / 'Neo-DOS.app'):
    from build_dosbox_pure import core_dylib
    built = binaries(build)
    staging = target.with_name(target.name + '.new')
    shutil.rmtree(staging, ignore_errors=True)
    contents = staging / 'Contents'
    macos, frameworks, resources = contents / 'MacOS', contents / 'Frameworks', contents / 'Resources'
    for folder in (macos, frameworks, resources):
        folder.mkdir(parents=True)
    programs = [macos / path.name for path in built]
    for source, program in zip(built, programs):
        shutil.copyfile(source, program)
        program.chmod(0o755)
    # The machine is opened with dlopen, so otool does not name it. msdos-run needs no other library.
    _, renames = mac_app.collect_libraries(built[0], frameworks, extra=[(core_dylib(), 'libdosbox-pure.dylib')])
    renames = {(programs[0] if consumer == built[0] else consumer): changes for consumer, changes in renames.items()}
    mac_app.fix_install_names(programs[0], frameworks, renames)
    copy_setup(resources)
    copy_licenses(resources)
    shutil.copytree(toolkit(), resources / 'toolkit', symlinks=True)
    mac_app.build_icon(resources / 'Neo98.icns', target.with_name(target.name + '.icon'), draw=draw_icon)
    with (contents / 'Info.plist').open('wb') as output:
        plistlib.dump(info_plist(mac_app.release_version(), mac_app.revision(), mac_app.app_minimum(contents)), output)
    (contents / 'PkgInfo').write_bytes(b'APPL????')
    for program in programs:
        subprocess.run(['strip', '-S', '-x', str(program)], check=True, capture_output=True)
    outside = [f'{path.name}: {name}' for path in [*programs, *frameworks.iterdir()] for name in mac_app.dependencies(path)
               if not name.startswith((*mac_app.SYSTEM_PREFIXES, '@rpath/'))]
    if outside:
        raise RuntimeError('Libraries outside the bundle: ' + ', '.join(outside))
    for path in sorted(resources.rglob('*')) + sorted(frameworks.iterdir()):
        if path.is_file() and not path.is_symlink() and path.read_bytes()[:4] in (b'\xcf\xfa\xed\xfe', b'\xca\xfe\xba\xbe'):
            sign(path)
    sign(programs[1], program=True)
    sign(staging, program=True)
    subprocess.run(['codesign', '--verify', '--deep', '--strict', str(staging)], check=True)
    shutil.rmtree(target, ignore_errors=True)
    staging.rename(target)
    size = sum(path.stat().st_size for path in target.rglob('*') if path.is_file() and not path.is_symlink()) / 2**20
    print(f'{target}: {size:.0f} MB')
    return target


README = '''Neo-DOS, for MS-DOS 7.1, Linux x86_64

Run ./AppRun. The first start downloads the installation CD of MS-DOS 7.1 from
winworldpc.com; this package contains nothing of MS-DOS. When the site does not
answer it asks for an image of the CD, or of the two installation disks, with
zenity or kdialog. Without a desktop dialog: ./AppRun --setup dos71cd.iso

The disk is ~/.local/share/neo-dos/c.img, its saved states are beside it.
Drive H: is your home folder; Ctrl+Alt+H chooses another one, Ctrl+Alt+O inserts a floppy disk,
Ctrl+Alt+S and L save and load a state, Ctrl+Alt+Enter is full screen.
./AppRun --help lists the options.

Neo-DOS is licensed under the GPL version 2 or later (COPYING); THIRD_PARTY.md
and usr/lib/neo98/toolkit/licenses name the other parts.
'''


def build_linux(build=True, image=False, target=BUILD / 'Neo-DOS.AppDir'):
    from build_dosbox_pure import core_dylib
    import linux_app
    from native_app import native_x64
    if not native_x64():
        raise RuntimeError('The Linux package requires Linux x86_64.')
    built = binaries(build)
    staging = target.with_name(target.name + '.new')
    shutil.rmtree(staging, ignore_errors=True)
    folder, libraries, share = staging / 'usr/bin', staging / 'usr/lib/neo98', staging / 'usr/share/neo98'
    for path in (folder, libraries, share):
        path.mkdir(parents=True)
    programs = [folder / path.name for path in built]
    for source, program in zip(built, programs):
        shutil.copy2(source, program)
        subprocess.run(['strip', '--strip-unneeded', str(program)], check=True)
    core = libraries / 'libdosbox-pure.so'
    shutil.copy2(core_dylib(), core)
    linux_app.bundle_libraries([*programs, core], libraries)
    copy_setup(share)
    copy_licenses(staging)
    shutil.copytree(toolkit(), libraries / 'toolkit', symlinks=True)
    launcher = staging / 'AppRun'
    launcher.write_text('#!/bin/sh\nset -eu\nbundle=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)\n'
                        'exec "$bundle/usr/bin/neo98-dos" "$@"\n')
    launcher.chmod(0o755)
    squares = ''.join(f'M{x:g} {y:g}h{w:g}v{h:g}h{-w:g}z' for x, y, w, h in marks(49, 105, 5.5))
    (staging / 'neo-dos.svg').write_text(SVG.format(squares))
    (staging / '.DirIcon').symlink_to('neo-dos.svg')
    (staging / 'neo-dos.desktop').write_text(f'[Desktop Entry]\nType=Application\nName=Neo-DOS\nComment={DESCRIPTION}\n'
                                               'Exec=AppRun\nIcon=neo-dos\nTerminal=false\nCategories=Game;Emulator;\n')
    (staging / 'README.txt').write_text(README)
    shutil.rmtree(target, ignore_errors=True)
    staging.rename(target)
    archive = BUILD / 'Neo-DOS-linux-x64.tar.gz'
    with tarfile.open(archive, 'w:gz') as stream:
        stream.add(target, arcname=target.name)
    print(f'{target}\n{archive}')
    if image:
        linux_app.appimage(target, BUILD / 'Neo-DOS-x86_64.AppImage')
    return target


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--no-build', action='store_true', help='package the programs that are built already')
    parser.add_argument('--appimage', action='store_true', help='Linux: also build/Neo-DOS-x86_64.AppImage')
    arguments = parser.parse_args()
    try:
        if sys.platform == 'darwin':
            build_mac(not arguments.no_build)
        else:
            build_linux(not arguments.no_build, arguments.appimage)
    except (RuntimeError, OSError, subprocess.SubprocessError) as error:
        print(f'NEO98: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
