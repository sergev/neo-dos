#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The kernel of MS-DOS 7.1 on the machine, from installation disk 1.

Disk 1 reaches its setup program. A second floppy, disk 1 without the
package, loads HIMEM, EMM386 and a mouse driver, writes a file, sees another
disk come and go, restarts by a program and by Ctrl+Alt+Del and switches the
machine off; on the recompiler and on the interpreter.

    build/analysis-venv/bin/python tools/test_msdos_gate.py
"""
from concurrent.futures import ThreadPoolExecutor
import hashlib
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import msdos_images    # noqa: E402
from native_app import build_dos_tool    # noqa: E402

CONFIG = b'DEVICE=HIMEM.SYS\r\nDEVICE=EMM386.EXE NOEMS\r\nDOS=HIGH,UMB\r\nFILES=30\r\nLASTDRIVE=26\r\nSTACKS=9,256\r\n'
AUTOEXEC = b'@ECHO OFF\r\nMEM\r\nCTMOUSE\r\nECHO GATE READY\r\n'


def main():
    originals = msdos_images.disks()
    hashes = [hashlib.sha256(path.read_bytes()).hexdigest() for path in originals]
    binary = build_dos_tool()

    def run(*arguments):
        result = subprocess.run([str(binary), '--boot', 'A', '--seconds', '25', *map(str, arguments)],
                                capture_output=True, text=True, timeout=100, cwd=ROOT)
        assert result.returncode == 0, result.stdout + result.stderr
        return result.stdout

    with tempfile.TemporaryDirectory() as folder, ThreadPoolExecutor() as pool:
        folder = Path(folder)
        files = msdos_images.package(originals[0], 1)
        gate = folder / 'gate.img'
        shutil.copyfile(originals[0], gate)
        msdos_images.mtools('mdel', '-i', gate, '::' + msdos_images.PACKAGES[1])
        for name, data in {'CONFIG.SYS': CONFIG, 'AUTOEXEC.BAT': AUTOEXEC,
                           **{item: files[item] for item in ('EMM386.EXE', 'MEM.EXE', 'HIMEM.SYS', 'SHUTDOWN.COM')}}.items():
            msdos_images.mtools('mcopy', '-o', '-i', gate, '-', '::' + name, data=data)
        jobs = [pool.submit(run, '--floppy-read-only', originals[0], '--expect', 'Welcome to MS-DOS 7.10 Setup')]
        for core in ('dynamic', 'normal'):
            disk, other = folder / f'{core}.img', folder / f'{core}-2.img'
            shutil.copyfile(gate, disk)
            shutil.copyfile(originals[1], other)
            jobs.append(pool.submit(
                run, '--option', f'cpu_core={core}', '--floppy', disk,
                '--expect', 'GATE READY', '--screen', 'ready',
                '--type', 'echo written by dos > out.txt{ENTER}cls{ENTER}', '--wait', '300',
                '--change', other, '--wait', '2500', '--type', 'dir{ENTER}', '--expect', 'DOS71_2S PAK',
                '--change', disk, '--wait', '2500', '--type', 'cls{ENTER}shutdown r{ENTER}', '--wait', '700',
                '--expect', 'GATE READY', '--type', 'type out.txt{ENTER}', '--expect', 'written by dos',
                '--type', '{CTRL-ALT-DEL}', '--wait', '700', '--expect', 'GATE READY',
                '--type', 'shutdown s{ENTER}', '--finish'))
        outputs = [job.result() for job in jobs]
        for output in outputs[1:]:
            for line in ('MS-DOS is resident in the high memory area.', 'Installed at PS/2 port', 'Largest free upper memory block'):
                assert line in output, f'{line!r} is missing:\n{output}'
        for core in ('dynamic', 'normal'):
            assert msdos_images.read(folder / f'{core}.img', 'OUT.TXT').strip() == b'written by dos'
    assert hashes == [hashlib.sha256(path.read_bytes()).hexdigest() for path in originals], 'an original disk was written'
    print('MSDOS GATE PASS')


if __name__ == '__main__':
    main()
