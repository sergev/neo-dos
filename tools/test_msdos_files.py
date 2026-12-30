#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""How the setup of MS-DOS unpacks archives and writes disks, against other programs.

Python packs, tools/msdos_unpack.h and tools/msdos_packages.h unpack; mtools and
tools/msdos_fat.h read each other's disks; the VHDs of tools/msdos_vhd.h and those
of tools/msdos_images.py are the same disks, also when the process ends while it
writes. Then the same with archives and
disks that are cut off or damaged: an error, never a crash or a wrong
file. It needs no file of MS-DOS, and without mtools it leaves out that part.

    python3 tools/test_msdos_files.py
"""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import io
import lzma
import os
from pathlib import Path
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'tools'))
import msdos_images    # noqa: E402
import neo    # noqa: E402

FILTER = {'id': lzma.FILTER_LZMA1, 'lc': 3, 'lp': 0, 'pb': 2}
SECTORS = 600 * 2048  # of a hard disk: 600 MB, more than the smallest FAT32


def sha(data):
    return hashlib.sha256(data).hexdigest()


def build(folder):
    """The program of tools/test_msdos_files.cpp, with the sanitizers."""
    program = Path(folder) / 'test-msdos-files'
    subprocess.run(['clang++', '-std=c++17', '-g', '-O1', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    str(ROOT / 'tools/test_msdos_files.cpp'), '-lz', *(['-ldl', '-pthread'] if sys.platform.startswith('linux') else []),
                    '-o', str(program)], check=True, env=neo.tool_environment())
    return program


def call(program, *arguments, code=0, env=None):
    result = subprocess.run([str(program), *map(str, arguments)], capture_output=True, text=True, timeout=60, env=env)
    codes = code if isinstance(code, tuple) else (code,)
    assert result.returncode in codes and not result.stderr, f'{arguments}: {result.returncode}\n{result.stdout}{result.stderr}'
    return result.stdout


def encrypt(data, password):
    """The first encryption of PKZIP, which Python only reads."""
    keys = [0x12345678, 0x23456789, 0x34567890]

    def crc(value, byte):  # one step of CRC-32 without its inversions
        entry = (value ^ byte) & 0xff
        for _ in range(8):
            entry = entry >> 1 ^ (0xedb88320 if entry & 1 else 0)
        return entry ^ value >> 8

    def update(byte):
        keys[0] = crc(keys[0], byte)
        keys[1] = ((keys[1] + (keys[0] & 0xff)) * 134775813 + 1) & 0xffffffff
        keys[2] = crc(keys[2], keys[1] >> 24)
    for byte in password:
        update(byte)
    result = bytearray()
    for byte in data:
        mask = keys[2] & 0xffff | 2
        result.append(byte ^ (mask * (mask ^ 1) >> 8 & 0xff))
        update(byte)
    return bytes(result)


def packed(files, password):
    """A ZIP archive as on the installation disks: packed, then encrypted."""
    body, index = b'', b''
    for name, data in files.items():
        packer = zlib.compressobj(9, zlib.DEFLATED, -15)
        crc, content = zlib.crc32(data), packer.compress(data) + packer.flush()
        content = encrypt(bytes(11) + bytes([crc >> 24]) + content, password)
        fields = struct.pack('<HHHHIIIHH', 1, 8, 0, 0x21, crc, len(content), len(data), len(name), 0)
        index += b'PK\1\2' + struct.pack('<HH', 20, 20) + fields + struct.pack('<HHHII', 0, 0, 0, 0, len(body)) + name.encode()
        body += b'PK\3\4\x14\0' + fields + name.encode() + content
    return body + index + b'PK\5\6' + struct.pack('<HHHHIIH', 0, 0, len(files), len(files), len(index), len(body), 0)


def cd(data):
    """An ISO 9660 image with FOLDER/FILE.BIN; FOLDER takes two blocks."""
    def record(name, block, size, flags=0):
        size_of = 33 + len(name) + (len(name) + 1) % 2
        return (bytes([size_of, 0]) + struct.pack('<I', block) + struct.pack('>I', block) + struct.pack('<I', size) + struct.pack('>I', size)
                + bytes(7) + bytes([flags]) + bytes(2) + b'\1\0\0\1' + bytes([len(name)]) + name).ljust(size_of, b'\0')
    folder = b''.join(record(f'FILE{i:03}.TXT;1'.encode(), 21, 4) for i in range(43)).ljust(2048, b'\0') + record(b'FILE.BIN;1', 22, len(data))
    root = record(b'\0', 18, 2048, 2) + record(b'folder', 19, 4096, 2)
    blocks = {16: (b'\1CD001\1' + bytes(149) + record(b'\0', 18, 2048, 2)), 18: root, 19: folder[:2048], 20: folder[2048:], 21: b'text'}
    return b''.join(blocks.get(i, b'').ljust(2048, b'\0') for i in range(22)) + data


def archives(program, folder):
    rng = random.Random(7)
    text = b''.join(rng.choice((b'MS-DOS ', b'7.10 ', b'\r\n', bytes([rng.randrange(256)]))) for _ in range(60000))
    file, out = folder / 'data', folder / 'out'
    for size in (0, 1, 55, 56, 63, 64, 65, 119, 120, 1000):
        file.write_bytes(text[:size])
        assert call(program, 'sha256', file).strip() == sha(text[:size]), size
    for data in (text, rng.randbytes(50000), bytes(300000), text[:1], text * 3):
        for preset in (0, 6):
            stream = lzma.compress(data, lzma.FORMAT_RAW, filters=[{**FILTER, 'preset': preset, 'dict_size': 1 << 20}])
            file.write_bytes(stream)
            call(program, 'lzma', file, len(data), out)
            assert out.read_bytes() == data, (len(data), preset)
    file.write_bytes(lzma.compress(text, lzma.FORMAT_RAW, filters=[FILTER])[:-2000])
    assert 'damaged' in call(program, 'lzma', file, len(text), out, code=1)

    files = {'SETUP.EXE': text, 'DOSGUI/EDIT.COM': rng.randbytes(9000), 'EMPTY.TXT': b''}
    expected = sorted(f'{name} {sha(data)}' for name, data in files.items())
    good = packed(files, b':MSDOS')
    with zipfile.ZipFile(io.BytesIO(good)) as opened:  # the archive is right by another reader too
        assert all(opened.read(name, pwd=b':MSDOS') == data for name, data in files.items())
    file.write_bytes(good)
    assert call(program, 'unzip', file, ':MSDOS').split('\n')[:-1] == expected
    call(program, 'unzip', file, 'MSDOS', code=1)
    plain = io.BytesIO()
    with zipfile.ZipFile(plain, 'w') as opened:
        opened.mkdir('FOLDER') if hasattr(opened, 'mkdir') else None
        for number, (name, data) in enumerate(files.items()):
            opened.writestr(name.lower(), data, zipfile.ZIP_DEFLATED if number else zipfile.ZIP_STORED)
    file.write_bytes(plain.getvalue())
    assert call(program, 'unzip', file, '').split('\n')[:-1] == expected
    for size in (0, 3, 30, len(good) // 2, len(good) - 30):
        file.write_bytes(good[:size])
        call(program, 'unzip', file, ':MSDOS', code=1)
    for _ in range(40):  # a changed byte: an error, or a place that does not matter
        damaged = bytearray(good)
        damaged[rng.randrange(len(good) - 250, len(good))] ^= 1 << rng.randrange(8)
        file.write_bytes(damaged)
        call(program, 'unzip', file, ':MSDOS', code=(0, 1))

    image = cd(text)
    file.write_bytes(image)
    assert call(program, 'cd', file, 'FOLDER/FILE.BIN').strip() == sha(text)
    assert call(program, 'cd', file, 'FOLDER/NONE').strip() == call(program, 'cd', file, 'NONE/FILE.BIN').strip() == 'missing'
    file.write_bytes(image[:-1])
    assert 'cut off' in call(program, 'cd', file, 'FOLDER/FILE.BIN', code=1)
    file.write_bytes(image[:33000])
    call(program, 'cd', file, 'FOLDER/FILE.BIN', code=1)
    file.write_bytes(image[:32000])
    assert call(program, 'cd', file, 'X').strip() == 'no CD'


def make_disk(program, path):
    with path.open('wb') as disk:
        disk.truncate((2048 + SECTORS) * 512)
    call(program, 'format', path, SECTORS)


def disks(program, folder):
    """Without mtools: what the program writes, it reads, and errors are errors."""
    rng = random.Random(8)
    disk, file, offset = folder / 'own.img', folder / 'file', 2048 * 512
    make_disk(program, disk)
    data = rng.randbytes(4096 * 3)
    file.write_bytes(data)
    call(program, 'fat', disk, offset, *(word for i in range(140) for word in ('write', f'DEEP/ER/F{i}.X', file, 32)), 'remove', 'DEEP/ER/F7.X',
         'write', 'DEEP/ER/F8.X', '/dev/null', 1)
    listing = call(program, 'fat', disk, offset, 'list', 'DEEP/ER').splitlines()
    assert len(listing) == 139 and 'F8.X 1 0' in listing and f'F139.X 32 {len(data)}' in listing, listing
    assert call(program, 'fat', disk, offset, 'read', 'DEEP/ER/F139.X').strip() == sha(data)
    for steps in (('read', 'NONE'), ('read', 'DEEP'), ('list', 'NONE'), ('remove', 'DEEP'), ('write', 'too.long.name', file, 32),
                  ('write', 'lower', file, 32), ('write', 'NINECHARS', file, 32)):
        assert 'ERROR' in call(program, 'fat', disk, offset, *steps, code=1), steps
    for content in (b'', bytes(1474560), rng.randbytes(1474560)):
        file.write_bytes(content)
        call(program, 'fat', file, 0, 'list', '', code=1)


def vhd(program, folder):
    """A dynamic VHD holds what a raw image holds, whenever the process ends."""
    rng, block = random.Random(10), 1 << 21
    size = 9 * block + 512 * 77  # the last block is not whole
    disk, raw, model, file = folder / 'a.vhd', folder / 'a.raw', bytearray(size), folder / 'file'
    call(program, 'create', disk, size)
    assert not any(msdos_images.unpack(disk, raw).read_bytes())
    call(program, 'disk', disk, 'write', 5 * block, '/dev/null')
    file.write_bytes(bytes(3 * block))
    empty = disk.stat().st_size
    call(program, 'disk', disk, 'write', block, file)
    assert disk.stat().st_size == empty, 'zeros took a block'
    places = [(7 * block - 700, 1500), (0, 1), (size - 512, 512), (3 * block + 5, block), (0, 70000), (7 * block, 512)]
    for number, (at, count) in enumerate(places):
        data = rng.randbytes(count)
        file.write_bytes(data)
        call(program, 'disk', disk, 'write', at, file)
        model[at:at + count] = data
        assert msdos_images.unpack(disk, raw).read_bytes() == model, number
        assert call(program, 'disk', disk, 'read', 0, size).strip() == sha(model), number
    for at, count in ((size, 1), (size - 1, 2), (1 << 63, 1)):
        file.write_bytes(bytes(count))
        assert 'ERROR' in call(program, 'disk', disk, 'read', at, count, code=1) and 'ERROR' in call(program, 'disk', disk, 'write', at, file, code=1)
    if shutil.which('qemu-img'):
        subprocess.run(['qemu-img', 'convert', '-f', 'vpc', '-O', 'raw', str(disk), str(raw)], check=True)
        assert raw.read_bytes() == model, 'QEMU reads another disk'
    whole = disk.read_bytes()

    # Python's, with its blocks in another order and of another size, and one more block.
    raw.write_bytes(model)
    other = folder / 'other.vhd'
    file.write_bytes(b'more')
    model[5 * block:5 * block + 4] = b'more'
    for block_size in (1 << 19, block):
        msdos_images.pack(raw, other, block_size)
        assert call(program, 'disk', other, 'read', 0, size).strip() == sha(raw.read_bytes())
        call(program, 'disk', other, 'write', 5 * block, file)
        assert msdos_images.unpack(other).read_bytes() == model
    # A bitmap of another program with few sectors marked.
    first = struct.unpack_from('>I', whole, 1536)[0] * 512
    other.write_bytes(whole[:first] + b'\x80' + bytes(511) + whole[first + 512:])
    call(program, 'disk', other, 'write', 0, file)
    assert other.read_bytes()[first:first + 512] == b'\xff' * 512

    # The end of the process in the middle of each write to the file.
    before = msdos_images.unpack(disk, raw).read_bytes()
    file.write_bytes(b'\xee' * 1024)
    for cut in range(10):
        other.write_bytes(whole)
        result = subprocess.run([str(program), 'disk', str(other), 'write', str(5 * block), str(file)], env={**os.environ, 'VHD_WRITES': str(cut)})
        if result.returncode == 0:
            break
        assert result.returncode == 99
        after = [call(program, 'disk', other, 'read', at, count).strip() for at, count in ((0, 5 * block), (5 * block + 1024, size - 5 * block - 1024))]
        assert after == [sha(before[:5 * block]), sha(before[5 * block + 1024:])], f'write {cut} cut off'
        call(program, 'disk', other, 'write', 5 * block, file, 'write', 6 * block, file)
        expected = bytearray(before)
        expected[5 * block:5 * block + 1024] = expected[6 * block:6 * block + 1024] = b'\xee' * 1024
        assert msdos_images.unpack(other).read_bytes() == expected, f'after write {cut} cut off'
    assert cut == 4, cut  # the footer, the bitmap, the table, the data

    # Without its last footer it is whole; with other damage it is an error, never a raw disk.
    other.write_bytes(whole[:-512])
    assert call(program, 'disk', other, 'read', 0, size).strip() == sha(before)
    fixed = bytearray(before[:4096] + whole[-512:])
    fixed[-512 + 60:-512 + 64] = struct.pack('>I', 2)
    fixed[-512 + 64:-512 + 68] = bytes(4)
    fixed[-512 + 64:-512 + 68] = struct.pack('>I', 0xffffffff - sum(fixed[-512:]))
    other.write_bytes(fixed)
    assert call(program, 'disk', other, 'read', 0, 4096).strip() == sha(before[:4096])

    def bad(data):
        other.write_bytes(data)
        assert 'damaged' in call(program, 'disk', other, 'read', 0, 512, code=1)
    bad(whole[:700])
    bad(whole[:len(whole) // 2])
    bad(whole[:100] + b'?' + whole[101:-412] + b'?' + whole[-411:])
    bad(whole[:600] + b'?' + whole[601:])
    for entry in (0, 3, len(whole) // 512, 0xfffffffe, struct.unpack_from('>I', whole, 1536 + 12)[0]):
        bad(whole[:1536] + struct.pack('>I', entry) + whole[1540:])
    for _ in range(60):
        damaged = bytearray(whole)
        for _ in range(3):
            damaged[rng.randrange(1600)] = rng.randrange(256)
        other.write_bytes(damaged)
        call(program, 'disk', other, 'read', 0, 512, 'read', size - 512, 512, code=(0, 1))


def fat_on_vhd(program, folder):
    """The same files on a raw disk and on a VHD."""
    disk, plain, file, offset = folder / 'fat.vhd', folder / 'fat.img', folder / 'file', 2048 * 512
    file.write_bytes(random.Random(11).randbytes(300000))
    call(program, 'create', disk, (2048 + SECTORS) * 512)
    call(program, 'format', disk, SECTORS)
    make_disk(program, plain)
    steps = [word for i in range(20) for word in ('write', f'SUB/F{i}.X', file, 32)]
    for path in (disk, plain):
        call(program, 'fat', path, offset, *steps, 'remove', 'SUB/F3.X')
        assert call(program, 'fat', path, offset, 'read', 'SUB/F19.X').strip() == sha(file.read_bytes())
    assert call(program, 'fat', disk, offset, 'list', 'SUB') == call(program, 'fat', plain, offset, 'list', 'SUB')
    assert disk.stat().st_size < 16 << 20
    raw = msdos_images.unpack(disk)
    assert call(program, 'fat', raw, offset, 'list', 'SUB') == call(program, 'fat', disk, offset, 'list', 'SUB')


def with_mtools(program, folder):
    mtools, rng = msdos_images.mtools, random.Random(9)
    disk, file, offset = folder / 'both.img', folder / 'both', 2048 * 512
    place = f'{disk}@@{offset}'
    files = {'IO.SYS': (rng.randbytes(120000), 39), 'EMPTY': (b'', 32), 'DOS71/EDIT.COM': (rng.randbytes(4096), 32),
             'DOS71/SUB/A.B': (b'text', 33)}
    make_disk(program, disk)
    for number, (name, (data, attributes)) in enumerate(files.items()):
        (folder / f'part{number}').write_bytes(data)
        call(program, 'fat', disk, offset, 'write', name, folder / f'part{number}', attributes)
    for name, (data, _) in files.items():
        assert mtools('mcopy', '-n', '-i', place, '::/' + name, '-') == data, name
    assert b'A LABEL' in mtools('mdir', '-i', place, '::/')
    mtools('mcopy', '-i', place, '-', '::/DOS71/FROM.M', data=b'mtools')
    assert call(program, 'fat', disk, offset, 'read', 'DOS71/FROM.M', 'read', 'IO.SYS').split() == [sha(b'mtools'), sha(files['IO.SYS'][0])]
    checker = next((path for path in ('/sbin/fsck_msdos', shutil.which('fsck.fat') or '/sbin/fsck.fat') if Path(path).exists()), None)
    if checker:
        part = folder / 'part.img'
        with disk.open('rb') as source, part.open('wb') as target:
            source.seek(offset)
            target.write(source.read(8 << 20))
            target.truncate(SECTORS * 512)
        result = subprocess.run([checker, '-n', str(part)], capture_output=True, text=True)
        assert result.returncode == 0, result.stdout + result.stderr

    # A floppy, FAT12: odd and even clusters, a file removed for one that needs its room.
    floppy = folder / 'floppy.img'
    mtools('mformat', '-C', '-f', '1440', '-i', floppy, '::')
    for name, size in (('ONE.X', 700), ('BIG.X', 1300000), ('TWO.X', 5000)):
        mtools('mcopy', '-i', floppy, '-', '::' + name, data=rng.randbytes(size))
    kept, big = msdos_images.read(floppy, 'TWO.X'), rng.randbytes(1290000)
    file.write_bytes(big)
    assert 'full' in call(program, 'fat', shutil.copyfile(floppy, folder / 'full.img'), 0, 'write', 'NEW.X', file, 32, code=1)
    call(program, 'fat', floppy, 0, 'remove', 'BIG.X', 'write', 'NEW.X', file, 32, 'write', 'ONE.X', '/dev/null', 32)
    assert msdos_images.read(floppy, 'NEW.X') == big and msdos_images.read(floppy, 'TWO.X') == kept
    assert msdos_images.read(floppy, 'ONE.X') == b'' and call(program, 'fat', floppy, 0, 'read', 'TWO.X').strip() == sha(kept)
    whole = floppy.read_bytes()
    file.write_bytes(whole[:200000])
    assert 'cut off' in call(program, 'fat', file, 0, 'read', 'NEW.X', code=1)
    for _ in range(40):
        damaged = bytearray(whole)
        for _ in range(3):
            damaged[rng.randrange(0, 19 * 512 + 96)] = rng.randrange(256)
        file.write_bytes(damaged)
        call(program, 'fat', file, 0, 'read', 'NEW.X', code=(0, 1))


def main():
    with tempfile.TemporaryDirectory() as name, ThreadPoolExecutor() as pool:
        folder = Path(name)
        program = build(folder)
        tested = [archives, disks, vhd, fat_on_vhd, *([with_mtools] if shutil.which('mtools') else [])]
        jobs = []
        for item in tested:
            own = folder / item.__name__
            own.mkdir()
            jobs.append(pool.submit(item, program, own))
        for job in jobs:
            job.result()
    print('MSDOS FILES PASS' + ('' if len(tested) == 5 else ' (without mtools)'))


if __name__ == '__main__':
    main()
