#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Package the MS-DOS window: build/Neo-DOS.app, or on Linux
build/Neo-DOS.AppDir with its archive and, with --appimage, its AppImage.
On macOS --pkg makes build/Neo-DOS.pkg of the app, for the Installer.

    python3 build.py app

The package starts on a computer without this checkout, Homebrew or Python:

    the window and the setup       tools/neo_dos.cpp, tools/msdos_setup.cpp
    libdosbox-pure, SDL            the machine and the window library

No file of MS-DOS is in it: the first start downloads the installation
CD, or asks for it (tools/msdos_first_start.h).
docs/MSDOS.md.
"""
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import app_bundle    # noqa: E402

BUILD = ROOT / 'build'
IDENTIFIER = 'io.github.sergev.neo-dos'
DESCRIPTION = 'MS-DOS 7.1 in a window'
# The prompt on a black screen, the letters on a grid of 5x7.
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
    canvas, unit = app_bundle.Canvas(size), size / 1024
    canvas.rounded(100 * unit, 100 * unit, 924 * unit, 924 * unit, 185 * unit, (190, 186, 172), (140, 137, 126))
    canvas.rounded(180 * unit, 210 * unit, 844 * unit, 760 * unit, 50 * unit, (0, 0, 0), (0, 0, 0))
    for x, y, width, height in marks(222, 415, 20):
        canvas.rect(x * unit, y * unit, (x + width) * unit + 1, (y + height) * unit + 1, (200, 200, 200, 255))
    canvas.png(path)


def binary(build):
    from native_app import build_dos_host
    if build:
        build_dos_host()
    path = BUILD / 'neo-dos'
    if not path.is_file():
        raise RuntimeError(f'{path} is missing; run python3 build.py first')
    return path


def copy_licenses(folder):
    for name in ('COPYING', 'THIRD_PARTY.md'):
        shutil.copyfile(ROOT / name, folder / name)
    shutil.copytree(ROOT / 'LICENSES', folder / 'LICENSES')
    shutil.copyfile(ROOT / 'third_party/dosbox-pure/LICENSE', folder / 'DOSBox-Pure-LICENSE')


def info_plist(version, revision, minimum):
    folders = 'Neo-DOS shows MS-DOS the folder you share with it, and reads the disk images you choose.'
    return {
        'CFBundleName': 'Neo-DOS', 'CFBundleDisplayName': 'Neo-DOS', 'CFBundleIdentifier': IDENTIFIER,
        'CFBundleExecutable': 'neo-dos', 'CFBundlePackageType': 'APPL', 'CFBundleInfoDictionaryVersion': '6.0',
        'CFBundleShortVersionString': version, 'CFBundleVersion': revision, 'CFBundleIconFile': 'Neo-DOS',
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
    identity = app_bundle.signing_identity()
    options = [] if identity == '-' else ['--options', 'runtime', '--timestamp']
    if program:
        options += ['--entitlements', str(ROOT / 'tools/neo_dos.entitlements')]
    result = subprocess.run(['codesign', '--force', '--sign', identity, *options, str(path)], capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError(f'codesign {path}: {result.stderr.strip()}')


def build_mac(build=True, target=BUILD / 'Neo-DOS.app'):
    from build_dosbox_pure import core_dylib
    built = binary(build)
    staging = target.with_name(target.name + '.new')
    shutil.rmtree(staging, ignore_errors=True)
    contents = staging / 'Contents'
    macos, frameworks, resources = contents / 'MacOS', contents / 'Frameworks', contents / 'Resources'
    for folder in (macos, frameworks, resources):
        folder.mkdir(parents=True)
    program = macos / built.name
    shutil.copyfile(built, program)
    program.chmod(0o755)
    # The machine is opened with dlopen, so otool does not name it.
    _, renames = app_bundle.collect_libraries(built, frameworks, extra=[(core_dylib(), 'libdosbox-pure.dylib')])
    renames = {(program if consumer == built else consumer): changes for consumer, changes in renames.items()}
    app_bundle.fix_install_names(program, frameworks, renames)
    copy_licenses(resources)
    app_bundle.build_icon(resources / 'Neo-DOS.icns', target.with_name(target.name + '.icon'), draw=draw_icon)
    with (contents / 'Info.plist').open('wb') as output:
        plistlib.dump(info_plist(app_bundle.release_version(), app_bundle.revision(), app_bundle.app_minimum(contents)), output)
    (contents / 'PkgInfo').write_bytes(b'APPL????')
    subprocess.run(['strip', '-S', '-x', str(program)], check=True, capture_output=True)
    outside = [f'{path.name}: {name}' for path in [program, *frameworks.iterdir()] for name in app_bundle.dependencies(path)
               if not name.startswith((*app_bundle.SYSTEM_PREFIXES, '@rpath/'))]
    if outside:
        raise RuntimeError('Libraries outside the bundle: ' + ', '.join(outside))
    for path in sorted(resources.rglob('*')) + sorted(frameworks.iterdir()):
        if path.is_file() and not path.is_symlink() and path.read_bytes()[:4] in (b'\xcf\xfa\xed\xfe', b'\xca\xfe\xba\xbe'):
            sign(path)
    sign(staging, program=True)
    subprocess.run(['codesign', '--verify', '--deep', '--strict', str(staging)], check=True)
    shutil.rmtree(target, ignore_errors=True)
    staging.rename(target)
    size = sum(path.stat().st_size for path in target.rglob('*') if path.is_file() and not path.is_symlink()) / 2**20
    print(f'{target}: {size:.0f} MB')
    return target


DISTRIBUTION = '''<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
    <title>Neo-DOS</title>
    <license file="COPYING.txt" mime-type="text/plain"/>
    <options customize="never" require-scripts="false" hostArchitectures="arm64"/>
    <domains enable_anywhere="false" enable_currentUserHome="false" enable_localSystem="true"/>
    <volume-check><allowed-os-versions><os-version min="{minimum}"/></allowed-os-versions></volume-check>
    <choices-outline><line choice="app"/></choices-outline>
    <choice id="app" title="Neo-DOS"><pkg-ref id="{identifier}"/></choice>
    <pkg-ref id="{identifier}" version="{version}">app.pkg</pkg-ref>
</installer-gui-script>
'''


def build_pkg(app, target=BUILD / 'Neo-DOS.pkg'):
    """`app` as a package that the Installer puts into /Applications. Unsigned
    unless NEODOS_INSTALLER_IDENTITY names a certificate; Apple has other ones
    for packages than for apps (NEODOS_SIGN_IDENTITY)."""
    with (app / 'Contents/Info.plist').open('rb') as stream:
        info = plistlib.load(stream)
    version, minimum = info['CFBundleShortVersionString'], info['LSMinimumSystemVersion']
    identity = os.environ.get('NEODOS_INSTALLER_IDENTITY')

    def run(*command):
        result = subprocess.run([str(item) for item in command], capture_output=True, text=True)
        if result.returncode:
            raise RuntimeError(f'{command[0]}: {(result.stderr or result.stdout).strip()}')

    staging = target.with_name(target.name + '.new')
    with tempfile.TemporaryDirectory(prefix='neo-dos-pkg-') as folder:
        folder = Path(folder)
        root, resources, components = folder / 'root', folder / 'resources', folder / 'components.plist'
        root.mkdir()
        resources.mkdir()
        run('ditto', app, root / 'Neo-DOS.app')
        # Not relocatable: the Installer would otherwise look for another copy,
        # such as the one in build/, and replace that instead.
        with components.open('wb') as output:
            plistlib.dump([{'RootRelativeBundlePath': 'Neo-DOS.app', 'BundleIsRelocatable': False,
                            'BundleIsVersionChecked': False, 'BundleHasStrictIdentifier': True,
                            'BundleOverwriteAction': 'upgrade'}], output)
        run('pkgbuild', '--root', root, '--component-plist', components, '--identifier', IDENTIFIER, '--version', version,
            '--install-location', '/Applications', folder / 'app.pkg')
        shutil.copyfile(ROOT / 'COPYING', resources / 'COPYING.txt')
        distribution = folder / 'distribution.xml'
        distribution.write_text(DISTRIBUTION.format(identifier=IDENTIFIER, version=version, minimum=minimum))
        run('productbuild', '--distribution', distribution, '--package-path', folder, '--resources', resources,
            *(['--sign', identity, '--timestamp'] if identity else []), staging)
    staging.replace(target)
    print(f'{target}: {target.stat().st_size / 2**20:.0f} MB, for macOS {minimum} or newer, {"signed" if identity else "not signed"}')
    return target


README = '''Neo-DOS, for MS-DOS 7.1, Linux x86_64

Run ./AppRun. The first start downloads the installation CD of MS-DOS 7.1 from
winworldpc.com; this package contains nothing of MS-DOS. When the site does not
answer it asks for an image of the CD, or of the two installation disks, with
zenity or kdialog. Without a desktop dialog: ./AppRun --setup dos71cd.iso

The disk is ~/.msdos/c.vhd, its saved states are beside it.
Drive H: is your home folder; Ctrl+Alt+H chooses another one, Ctrl+Alt+O inserts a floppy disk,
Ctrl+Alt+S and L save and load a state, Ctrl+Alt+Enter is full screen.
./AppRun --help lists the options.

Neo-DOS is licensed under the GPL version 2 or later (COPYING); THIRD_PARTY.md
names the other parts.
'''


def build_linux(build=True, image=False, target=BUILD / 'Neo-DOS.AppDir'):
    from build_dosbox_pure import core_dylib
    from native_app import native_x64
    if not native_x64():
        raise RuntimeError('The Linux package requires Linux x86_64.')
    built = binary(build)
    staging = target.with_name(target.name + '.new')
    shutil.rmtree(staging, ignore_errors=True)
    folder, libraries = staging / 'usr/bin', staging / 'usr/lib/neo-dos'
    for path in (folder, libraries):
        path.mkdir(parents=True)
    program = folder / built.name
    shutil.copy2(built, program)
    subprocess.run(['strip', '--strip-unneeded', str(program)], check=True)
    core = libraries / 'libdosbox-pure.so'
    shutil.copy2(core_dylib(), core)
    app_bundle.bundle_libraries([program, core], libraries)
    copy_licenses(staging)
    launcher = staging / 'AppRun'
    launcher.write_text('#!/bin/sh\nset -eu\nbundle=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)\n'
                        'exec "$bundle/usr/bin/neo-dos" "$@"\n')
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
        app_bundle.appimage(target, BUILD / 'Neo-DOS-x86_64.AppImage')
    return target


def package(build=True, image=False, pkg=False):
    if sys.platform != 'darwin':
        if pkg:
            raise RuntimeError('--pkg makes a package for the Installer of macOS, and only there.')
        return build_linux(build, image)
    app = build_mac(build)
    return build_pkg(app) if pkg else app
