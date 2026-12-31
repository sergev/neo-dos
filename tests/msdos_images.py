# SPDX-License-Identifier: GPL-2.0-or-later
"""The installation CD and disks of MS-DOS 7.1 for the tests.

Nothing of them is in the repository or in a release. Tests look in
NEODOS_IMAGES, by default tmp/msdos7.1, and work on copies, so the files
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
FOLDER = Path(os.environ.get('NEODOS_IMAGES') or ROOT / 'tmp/msdos7.1')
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
        print(f'SKIP: no MS-DOS 7.1 installation disks in {FOLDER} (NEODOS_IMAGES)')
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


def unpack(disk, raw=None):
    """The disk in a dynamic VHD as a raw image, by default beside it as NAME.raw: mtools reads no
    VHD. By the specification, not with tools/msdos_vhd.h."""
    data, raw = Path(disk).read_bytes(), Path(raw or f'{disk}.raw')
    footer = data[-512:]
    assert footer == data[:512] and footer[:8] == b'conectix', f'{disk}: no footer at both ends'

    def summed(record, place):
        assert struct.unpack_from('>I', record, place)[0] == 0xffffffff - sum(record[:place] + record[place + 4:]), f'{disk}: a wrong checksum'
    summed(footer, 64)
    place, size, kind = *struct.unpack_from('>Q', footer, 16), *struct.unpack_from('>Q', footer, 48), *struct.unpack_from('>I', footer, 60)
    header = data[place:place + 1024]
    assert kind == 3 and header[:8] == b'cxsparse', f'{disk}: no dynamic VHD'
    summed(header, 36)
    table, entries, block = struct.unpack_from('>Q4xII', header, 16)
    assert entries * block >= size
    bitmap = (block // 4096 + 511) // 512 * 512
    with raw.open('wb') as out:
        out.truncate(size)
        for index, first in enumerate(struct.unpack_from(f'>{entries}I', data, table)):
            if first == 0xffffffff:
                continue
            at = first * 512
            assert data[at:at + bitmap] == b'\xff' * bitmap and at + bitmap + block <= len(data) - 512, f'{disk}: block {index}'
            _write_used(out, index * block, data[at + bitmap:at + bitmap + min(block, size - index * block)])
    return raw


def _write_used(out, at, data):
    """Without the zeros, so the file stays sparse."""
    for i in range(0, len(data), 65536):
        if any(data[i:i + 65536]):
            out.seek(at + i)
            out.write(data[i:i + 65536])


def pack(raw, disk, block=1 << 21):
    """The other way: a raw image as a dynamic VHD. Its blocks are in the reverse order, which is
    as good and is not what tools/msdos_vhd.h writes."""
    raw, size = Path(raw), Path(raw).stat().st_size
    entries, bitmap = -(-size // block), (block // 4096 + 511) // 512 * 512

    def summed(record, place):
        return record[:place] + struct.pack('>I', 0xffffffff - sum(record)) + record[place + 4:]
    footer = summed(struct.pack('>8sIIQI4sI4sQQHBBI4x16sx', b'conectix', 2, 0x10000, 512, 0, b'test', 0, b'Wi2k', size, size,
                                min(size // 512 // 1008, 65535), 16, 63, 3, os.urandom(16)).ljust(512, b'\0'), 64)
    header = summed(struct.pack('>8sQQIII', b'cxsparse', 0xffffffffffffffff, 1536, 0x10000, entries, block).ljust(1024, b'\0'), 36)
    table, blocks, at = [0xffffffff] * entries, [], 1536 + (entries * 4 + 511) // 512 * 512
    with raw.open('rb') as source:
        for index in reversed(range(entries)):
            source.seek(index * block)
            data = source.read(block)
            if data.count(0) != len(data):
                table[index] = at // 512
                blocks.append(b'\xff' * bitmap + data.ljust(block, b'\0'))
                at += bitmap + block
    start = footer + header + struct.pack(f'>{entries}I', *table)
    Path(disk).write_bytes(start.ljust(1536 + (entries * 4 + 511) // 512 * 512, b'\xff') + b''.join(blocks) + footer)
    return Path(disk)


def add(disk, files):
    """More files for the VHD of the setup, {'T.BAT': bytes}."""
    raw = unpack(disk)
    for name, data in files.items():
        mtools('mcopy', '-o', '-i', volume(raw), '-', '::/' + name, data=data)
    pack(raw, disk)
    raw.unlink()


def volume(disk):
    """The partition of a disk of the setup, unpacked, for the -i of mtools."""
    return f'{disk}@@{2048 * 512}'


def installed(folder, extra=None):
    """The disk neo-dos --install makes in `folder` from the two installation disks, without Volkov
    Commander; `extra` are more files for it, {'T.BAT': bytes}."""
    from build_env import program
    folder = Path(folder)
    result = subprocess.run([str(program('neo-dos')), '--install', '--folder', str(folder), *map(str, disks())],
                            capture_output=True, text=True, timeout=200,
                            env={**os.environ, 'NEODOS_HOME': str(folder / 'app'), 'NEODOS_COMMANDER_URL': 'http://127.0.0.1:1/'})
    if result.returncode:
        raise RuntimeError(result.stdout + result.stderr)
    if extra:
        add(folder / 'c.vhd', extra)
    return folder / 'c.vhd'


def nasm(source, folder):
    """The bytes of tests/guest/<source>, assembled in `folder`."""
    target = Path(folder) / (Path(source).stem + '.bin')
    subprocess.run(['nasm', '-f', 'bin', '-o', str(target), str(ROOT / 'tests/guest' / source)], check=True)
    return target.read_bytes()


def program_disk(path, program, folder):
    """A floppy that runs the .COM `program` without MS-DOS (tests/guest/dos_program_loader.asm)."""
    assert len(program) <= 16 * 512
    Path(path).write_bytes((nasm('dos_program_loader.asm', folder) + bytes(512) + program).ljust(1474560, b'\0'))
    return Path(path)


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
