#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The package of cmake/Package.cmake as on a computer that has nothing else.

The package is moved to another folder and starts with an empty home and a
PATH of the system alone. It must hold no path of this machine and nothing of
MS-DOS, and no Python or mtools. On macOS the package for the Installer is
unpacked and must hold the same app, for /Applications. With the installation disks: a wrong image is refused, a setup that is
stopped leaves nothing behind, the first start installs from the disks in the
wrong order, the next ones start that disk, drive H: is the home
folder, and another shared folder or none is remembered.
Nothing is downloaded: the site does not answer here. With dos71cd.iso beside the
disks, it is taken as an earlier download and given as an image.

    python3 tests/test_msdos_app.py
"""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import xml.etree.ElementTree as ElementTree

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'tests'), str(ROOT / 'tools')]
import build_env    # noqa: E402
import msdos_images    # noqa: E402
from check_release_bundle import check    # noqa: E402
from test_msdos_window import typed    # noqa: E402

MAC = sys.platform == 'darwin'


def tree(app):
    """What is in an app: {path: (mode, link or contents)}."""
    return {path.relative_to(app).as_posix(): (path.lstat().st_mode, os.readlink(path) if path.is_symlink()
                                               else path.read_bytes() if path.is_file() else None)
            for path in app.rglob('*')}


def check_pkg(app, folder):
    """The package for the Installer, unpacked and not installed."""
    package = build_env.BUILD / 'Neo-DOS.pkg'
    unpacked = folder / 'unpacked'
    subprocess.run(['pkgutil', '--expand-full', str(package), str(unpacked)], check=True)
    payload = unpacked / 'app.pkg/Payload'
    assert [path.name for path in payload.iterdir()] == ['Neo-DOS.app'], list(payload.iterdir())
    assert tree(payload / 'Neo-DOS.app') == tree(app)
    subprocess.run(['codesign', '--verify', '--deep', '--strict', str(payload / 'Neo-DOS.app')], check=True)
    assert not list(unpacked.rglob('Scripts'))
    problems = check(unpacked)
    assert not problems, problems
    info = ElementTree.parse(unpacked / 'app.pkg/PackageInfo').getroot()
    assert info.get('install-location') == '/Applications' and info.get('auth') == 'root', info.attrib
    assert info.get('identifier') == 'io.github.sergev.neo-dos', info.attrib
    assert not info.findall('relocate/bundle'), 'the package is relocatable'
    distribution = ElementTree.parse(unpacked / 'Distribution').getroot()
    assert distribution.find('options').get('hostArchitectures') == 'arm64'
    minimum = subprocess.check_output(['plutil', '-extract', 'LSMinimumSystemVersion', 'raw',
                                       str(app / 'Contents/Info.plist')], text=True).strip()
    assert distribution.find('.//os-version').get('min') == minimum
    assert (unpacked / 'Resources' / distribution.find('license').get('file')).read_bytes() == (ROOT / 'COPYING').read_bytes()


def main():
    with tempfile.TemporaryDirectory(prefix='neo-dos app ') as folder, ThreadPoolExecutor() as pool:
        folder = Path(folder).resolve()
        build_env.build('pkg' if MAC else 'app')
        built = build_env.BUILD / ('Neo-DOS.app' if MAC else 'Neo-DOS.AppDir')
        assert not [*build_env.BUILD.glob('Neo-DOS*.new'), *build_env.BUILD.glob('Neo-DOS*.work')]
        app = folder / 'Another Folder' / built.name
        app.parent.mkdir()
        shutil.copytree(built, app, symlinks=True)
        problems = check(app)
        assert not problems, problems
        program = app / ('Contents/MacOS/neo-dos' if MAC else 'AppRun')
        foreign = [path for path in app.rglob('*') if path.suffix.lower() in ('.img', '.pak', '.sys', '.exe', '.com', '.py')
                   or path.name.startswith(('python', 'mtools', 'mcopy'))]
        assert not foreign, foreign
        if not MAC:
            # One program: SDL, its two libraries and the machine are linked in.
            libraries = [path for path in app.rglob('*') if '.so' in path.name]
            assert not libraries, libraries
            listing = subprocess.check_output(['readelf', '-d', str(app / 'usr/bin/neo-dos')], text=True)
            needed = [line.split('[')[1].rstrip(']') for line in listing.splitlines() if '(NEEDED)' in line]
            assert needed and not [name for name in needed if any(part in name.lower() for part in ('sdl', 'decor', 'samplerate', 'dosbox'))], needed
        if MAC:
            # One program: SDL and the machine are linked in.
            libraries = [path for path in app.rglob('*') if path.suffix == '.dylib' or path.name == 'Frameworks']
            assert not libraries, libraries
            (folder / 'pkg').mkdir()
            check_pkg(app, folder / 'pkg')

        def start(home, steps, *arguments, code=0, stop=None):
            home.mkdir(exist_ok=True)
            script = home.with_suffix('.txt')
            script.write_text('\n'.join(steps) + '\n')
            environment = {'HOME': str(home), 'PATH': '/usr/bin:/bin', 'TMPDIR': str(folder), 'SDL_VIDEODRIVER': 'dummy',
                           'SDL_AUDIODRIVER': 'dummy', 'NEODOS_SCRIPT': str(script),
                           'NEODOS_URL': 'http://127.0.0.1:1/', 'NEODOS_COMMANDER_URL': 'http://127.0.0.1:1/'}
            with subprocess.Popen([str(program), *map(str, arguments)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                                  errors='replace', cwd='/', env=environment) as process:
                if stop:
                    time.sleep(stop)
                    assert process.poll() is None, process.stdout.read()
                    process.send_signal(signal.SIGINT)  # SDL makes a quit event of it
                output, _ = process.communicate(timeout=90)
            assert process.returncode == code, f'{arguments}: {process.returncode}\n{output}'
            return output

        def data(home):
            return home / '.msdos'

        # No download, and nobody is there who could choose the disks.
        assert 'cannot be downloaded from 127.0.0.1' in start(folder / 'nobody', [])
        assert not data(folder / 'nobody').exists()
        dos = all((msdos_images.FOLDER / f'disk{number}.img').is_file() for number in (1, 2))
        if dos:
            first, second = msdos_images.disks()

            def refused():
                other = folder / 'other.img'
                other.write_bytes(bytes(1474560))
                home = folder / 'refused'
                for images, reason in (((first, other), 'other.img is not an installation CD or disk'), ((second,), 'disk 1 is missing'),
                                       ((first, first), 'are both installation disk 1')):
                    output = start(home, [], *(item for image in images for item in ('--setup', image)), code=1)
                    assert reason in output, output
                assert not (data(home) / 'c.vhd').exists()

            def stopped():
                home = folder / 'stopped'
                output = start(home, [], '--setup', first, '--setup', second, stop=2.5)
                assert 'Reading' in output and 'is installed' not in output, output
                assert not list(data(home).iterdir()), list(data(home).iterdir())

            def installed():
                home, shared = folder / 'home', folder / 'my files'
                shared.mkdir()
                (shared / 'HELLO.TXT').write_text('from the host\r\n')
                data(home).mkdir(parents=True)
                old = data(home) / 'c.img'  # of a version before the VHD
                old.write_bytes(b'not used')
                (home / 'HOME.TXT').write_text('from my home\r\n')
                at_home = [*typed('cls\ntype h:home.txt\n'), 'expect from my home', 'quit', 'wait 20000']
                prompt = 'expect Now you are in MS-DOS 7.10 prompt'
                start(home, [prompt, *typed('cls\nver\n'), 'expect Version 7.10', *at_home], '--setup', second, '--setup', first)
                assert (data(home) / 'c.vhd').is_file()
                assert old.read_bytes() == b'not used'
                assert 'installed already' in start(home, [], '--setup', first, code=1)
                start(home, [prompt, *at_home])
                start(home, [prompt, *typed('cls\ndir h:\n'), 'expect Invalid drive', 'quit', 'wait 20000'], '--no-share')
                start(home, [prompt, f'share {shared}', 'wait 500', prompt, *typed('cls\ntype h:hello.txt\n'),
                             'expect from the host', 'quit', 'wait 20000'])
                start(home, [prompt, *typed('cls\ntype h:hello.txt\n'), 'expect from the host', 'quit', 'wait 20000'])
                shutil.rmtree(shared)
                assert 'is not there' in start(home, [prompt, *at_home])
                start(home, [prompt, 'share ', 'wait 500', prompt, *typed('cls\ndir h:\n'), 'expect Invalid drive', 'quit', 'wait 20000'])
                start(home, [prompt, *typed('cls\ndir h:\n'), 'expect Invalid drive', 'quit', 'wait 20000'])

            def downloaded():
                home = folder / 'downloaded'
                images = data(home) / 'images'
                images.mkdir(parents=True)
                shutil.copyfile(cd, images / cd.name)
                start(home, ['expect Now you are in MS-DOS 7.10 prompt', 'quit', 'wait 20000'])
                assert (data(home) / 'c.vhd').is_file()

            def from_cd():
                home = folder / 'from cd'
                assert 'needs no second image' in start(home, [], '--setup', cd, '--setup', first, code=1)
                start(home, ['expect Now you are in MS-DOS 7.10 prompt', 'quit', 'wait 20000'], '--setup', cd)
                assert (data(home) / 'c.vhd').is_file() and not (data(home) / 'images').exists()

            cd = msdos_images.FOLDER / 'dos71cd.iso'
            for job in [pool.submit(item) for item in (refused, stopped, installed, *((downloaded, from_cd) if cd.is_file() else ()))]:
                job.result()
    print('MSDOS APP PASS' + ('' if dos else ' (without MS-DOS: no installation disks)'))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
