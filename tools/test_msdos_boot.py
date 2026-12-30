#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The machine starts an operating system from a disk image.

Without any file of MS-DOS: a boot sector of our own prints a line, counts
its starts on the disk, restarts the machine at the first and switches it off
at the second. It shows that the sector is loaded, that writes reach the
image, and that a restart and a power off are told apart. Then the refusals:
an image in use by another machine, a missing one, a read-only one that must
not change. The same sector starts from a VHD as drive C:.

    build/analysis-venv/bin/python tools/test_msdos_boot.py
"""
from concurrent.futures import ThreadPoolExecutor
import fcntl
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import msdos_images    # noqa: E402
from native_app import build_dos_tool    # noqa: E402

# start: print hello; read sector 2 to 7E00h; inc byte [7E00h]; write it back;
# wait for a key; at the first start jump to FFFF:0000, at the second
# APM connect (INT 15h AX=5301h) and power off (AX=5307h BX=1 CX=3).
SECTOR = bytes.fromhex(
    '31c08ed88ec08ed0bc007cbe6c7ce84c00b80102bb007eb9020031d2cd137235fe06007eb80103bb007eb9020031d2cd137222b400cd16'
    '803e007e017705ea0000ffffb8015331dbcd15b80753bb0100b90300cd15be7e7ce80200ebfeac08c07409b40ebb0700cd10ebf2c3'
    '4e454f393820424f4f5420534543544f52004641494c00')
HELLO = 'NEO98 BOOT SECTOR'


def floppy(path):
    path.write_bytes(SECTOR.ljust(510, b'\0') + b'\x55\xaa' + bytes(1474560 - 512))
    return path


def main():
    binary = build_dos_tool(name='msdos-run-sanitized', sanitized=True)

    def run(*arguments):
        result = subprocess.run([str(binary), '--seconds', '20', *map(str, arguments)], capture_output=True, text=True,
                                timeout=100, cwd=ROOT)
        return result.returncode, result.stdout + result.stderr

    with tempfile.TemporaryDirectory() as folder, ThreadPoolExecutor() as pool:
        folder = Path(folder)
        start = ('--boot', 'A')
        # The screen of the first start is gone when the machine starts again.
        twice = ('--expect', HELLO, '--type', ' ', '--wait', '1000', '--expect', HELLO)
        jobs = {}
        for core in ('dynamic', 'normal'):
            image = floppy(folder / f'{core}.img')
            jobs[core] = pool.submit(run, *start, '--option', f'cpu_core={core}', '--floppy', image,
                                     *twice, '--type', ' ', '--finish')
        kept = floppy(folder / 'kept.img')
        before = kept.read_bytes()
        jobs['read-only'] = pool.submit(run, *start, '--floppy-read-only', kept, '--expect', HELLO, '--type', ' ')
        # The sector reads and writes drive A:, now the first hard disk.
        raw = folder / 'hard.raw'
        raw.write_bytes(floppy(raw).read_bytes().replace(b'\x31\xd2\xcd\x13', b'\xb2\x80\xcd\x13').ljust(8 << 20, b'\0'))
        hard, locked = (msdos_images.pack(raw, folder / name) for name in ('hard.vhd', 'locked.vhd'))
        locked_before = locked.read_bytes()
        jobs['vhd'] = pool.submit(run, '--boot', 'C', '--disk', hard, *twice, '--type', ' ', '--finish')
        jobs['read-only vhd'] = pool.submit(run, '--boot', 'C', '--disk-read-only', locked, '--expect', HELLO, '--type', ' ')
        damaged = folder / 'damaged.vhd'
        damaged.write_bytes(locked_before[:600] + b'?' + locked_before[601:])
        code, output = run('--boot', 'C', '--disk', damaged, '--expect', HELLO)
        assert code and 'cannot be used' in output and damaged.read_bytes()[600:601] == b'?', output
        used = floppy(folder / 'used.img')
        with used.open('rb') as holder:
            fcntl.flock(holder, fcntl.LOCK_EX)
            code, output = run(*start, '--floppy', used)
        assert code == 3 and 'in use by another machine' in output, output
        code, output = run(*start, '--floppy', folder / 'none.img')
        assert code == 3 and 'cannot be opened' in output, output
        code, output = run('--boot', 'C', '--floppy', used)
        assert code == 3 and 'no disk to start from' in output, output
        for name, job in jobs.items():
            code, output = job.result()
            assert code == 0 and 'AddressSanitizer' not in output and 'runtime error' not in output, f'{name}:\n{output}'
        for core in ('dynamic', 'normal'):
            count = (folder / f'{core}.img').read_bytes()[512]
            assert count == 2, f'{core}: {count} starts on the disk instead of 2'
        assert msdos_images.unpack(hard).read_bytes()[512] == 2, 'the starts are not in the VHD'
        assert locked.read_bytes() == locked_before, 'a read-only VHD was written'
        assert kept.read_bytes() == before, 'a read-only image was written'
    print('MSDOS BOOT PASS')


if __name__ == '__main__':
    main()
