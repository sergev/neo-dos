# SPDX-License-Identifier: GPL-2.0-or-later
"""The installation disks of MS-DOS 7.1 for the setup and the tests.

The disks are the user's: nothing of them is in the repository or in a
release. Tests look in NEO98_MSDOS_IMAGES, by default tmp/msdos7.1, and work
on copies, so the files there are never written.
"""
import io
import os
from pathlib import Path
import shutil
import subprocess
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[1]
FOLDER = Path(os.environ.get('NEO98_MSDOS_IMAGES') or ROOT / 'tmp/msdos7.1')
# The packages on the disks are ZIP archives with this password; it stands in
# SETUP.BAT of disk 1, colon included.
PASSWORD = b':MSDOS'
PACKAGES = {1: 'DOS71_1S.PAK', 2: 'DOS71_2S.PAK'}


def disks():
    """Disk 1 and disk 2 of the tests; the script skips without them."""
    paths = [FOLDER / 'disk1.img', FOLDER / 'disk2.img']
    if not all(path.is_file() for path in paths):
        print(f'SKIP: no MS-DOS 7.1 installation disks in {FOLDER} (NEO98_MSDOS_IMAGES)')
        sys.exit(77)
    return paths


def mtools(*arguments, data=None):
    """One command of mtools; the reason in its own words when it fails."""
    environment = {**os.environ, 'MTOOLS_SKIP_CHECK': '1', 'MTOOLS_NO_VFAT': '1'}
    try:
        result = subprocess.run([str(item) for item in arguments], input=data, capture_output=True, env=environment,
                                **({} if data is not None else {'stdin': subprocess.DEVNULL}), timeout=120)
    except FileNotFoundError:
        raise RuntimeError(f'{arguments[0]} is missing. Install mtools '
                           '(brew install mtools, or sudo apt install mtools).') from None
    if result.returncode:
        raise RuntimeError(f'{arguments[0]} failed: {result.stderr.decode(errors="replace").strip()[:400]}')
    return result.stdout


def read(image, name):
    """A file of a floppy image."""
    return mtools('mcopy', '-n', '-i', image, '::' + name, '-')


def number(image):
    """1 or 2 for an installation disk, 0 for any other file."""
    try:
        names = mtools('mdir', '-b', '-i', image, '::').decode('cp437').upper()
    except RuntimeError:
        if not shutil.which('mdir'):
            raise
        return 0
    return next((disk for disk, name in PACKAGES.items() if '/' + name in names), 0)


def package(image, number):
    """The files of the package on disk `number`: {'DOSGUI/EDIT.COM': bytes}."""
    try:
        with zipfile.ZipFile(io.BytesIO(read(image, PACKAGES[number]))) as archive:
            return {item.filename.upper(): archive.read(item, pwd=PASSWORD)
                    for item in archive.infolist() if not item.is_dir()}
    except (zipfile.BadZipFile, RuntimeError, ValueError) as error:
        raise RuntimeError(f'{image} is not disk {number} of the MS-DOS 7.1 installation: {error}') from None
