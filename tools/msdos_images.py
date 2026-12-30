# SPDX-License-Identifier: GPL-2.0-or-later
"""The installation CD and disks of MS-DOS 7.1 for the tests.

Nothing of them is in the repository or in a release. Tests look in
NEO98_MSDOS_IMAGES, by default tmp/msdos7.1, and work on copies, so the files
there are never written. The readers here are not those of the setup
(tools/msdos_packages.h, tools/msdos_fat.h), so that one checks the other.
"""
import io
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[1]
FOLDER = Path(os.environ.get('NEO98_MSDOS_IMAGES') or ROOT / 'tmp/msdos7.1')
# The packages on the disks are ZIP archives with this password; it stands in
# SETUP.BAT of disk 1, colon included.
PASSWORD = b':MSDOS'
PACKAGES = {1: 'DOS71_1S.PAK', 2: 'DOS71_2S.PAK'}
# On the CD: the disk it starts from, which has the programs of installation
# disk 1.
CD_BOOT = 'BOOT/DOS71INS.IMG'
BLOCK = 2048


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


def is_cd(image):
    with open(image, 'rb') as file:
        file.seek(16 * BLOCK)
        return file.read(6) == b'\x01CD001'


def read_cd(image, name):
    """A file of a CD image (ISO 9660), or None when it is not there."""
    with open(image, 'rb') as file:
        def content(record):
            block, size = struct.unpack_from('<I4xI', record, 2)
            file.seek(block * BLOCK)
            return file.read(size)

        file.seek(16 * BLOCK + 156)
        record = file.read(34)
        for part in name.split('/'):
            folder, at, record = content(record), 0, None
            while at < len(folder):
                length = folder[at]
                if not length:  # no record crosses the end of a block
                    at = (at // BLOCK + 1) * BLOCK
                    continue
                item = folder[at:at + length]
                if item[33:33 + item[32]].split(b';')[0].decode('latin-1').upper() == part:
                    record = item
                    break
                at += length
            if record is None:
                return None
        return content(record)


def volume(disk):
    """The partition of a disk of msdos-setup, for the -i of mtools."""
    return f'{disk}@@{2048 * 512}'


def installed(folder, extra=None):
    """The disk msdos-setup makes in `folder` from the two installation disks, without Volkov
    Commander; `extra` are more files for it, {'T.BAT': bytes}."""
    from native_app import build_dos_setup
    folder = Path(folder)
    result = subprocess.run([str(build_dos_setup()), '--folder', str(folder), *map(str, disks())], capture_output=True, text=True, timeout=200,
                            env={**os.environ, 'NEO98_DOS_HOME': str(folder / 'app'), 'NEO98_COMMANDER_URL': 'http://127.0.0.1:1/'})
    if result.returncode:
        raise RuntimeError(result.stdout + result.stderr)
    for name, data in (extra or {}).items():
        mtools('mcopy', '-o', '-i', volume(folder / 'c.img'), '-', '::/' + name, data=data)
    return folder / 'c.img'


def package(image, number):
    """The files of package `number` on its disk or on the CD: {'DOSGUI/EDIT.COM': bytes}."""
    try:
        data = read_cd(image, 'DOS71/' + PACKAGES[number]) if is_cd(image) else read(image, PACKAGES[number])
        if data is None:
            raise ValueError(f'{PACKAGES[number]} is missing')
        with zipfile.ZipFile(io.BytesIO(data)) as archive:
            return {item.filename.upper(): archive.read(item, pwd=PASSWORD)
                    for item in archive.infolist() if not item.is_dir()}
    except (zipfile.BadZipFile, RuntimeError, ValueError) as error:
        raise RuntimeError(f'{image} has no package {number} of the MS-DOS 7.1 installation: {error}') from None
