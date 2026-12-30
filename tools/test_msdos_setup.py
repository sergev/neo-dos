#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The unattended installation of MS-DOS 7.1 and the disk it makes.

Installs from the two disks into a folder of its own, then uses copies of the
new disk: the version, the memory and CHKDSK; the programs of disk 2; a file
written before a restart of the machine and read on the host after it is
switched off. The two disks must not change, and a second setup must not
replace the disk. Without images the setup takes the ones it has downloaded.

    build/analysis-venv/bin/python tools/test_msdos_setup.py
"""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import msdos_images    # noqa: E402
import setup_msdos    # noqa: E402
from native_app import build_dos_tool    # noqa: E402

PROMPT = 'Now you are in MS-DOS 7.10 prompt'


def copy(source, target):
    """A sparse copy: the disk is 2 GB, nearly all of it empty."""
    if sys.platform != 'darwin' or subprocess.run(['cp', '-c', source, target], capture_output=True).returncode:
        if sys.platform == 'darwin':
            shutil.copyfile(source, target)
        else:
            subprocess.run(['cp', '--sparse=always', '--reflink=auto', source, target], check=True)
    return target


def main():
    originals = msdos_images.disks()
    hashes = [hashlib.sha256(path.read_bytes()).hexdigest() for path in originals]
    binary = build_dos_tool()
    with tempfile.TemporaryDirectory() as folder, ThreadPoolExecutor() as pool:
        folder = Path(folder)
        command = [sys.executable, str(ROOT / 'tools/setup_msdos.py'), '--runner', str(binary),
                   '--floppy1', str(originals[0]), '--floppy2', str(originals[1])]
        environment = {**os.environ, 'NEO98_OUTPUT_DIR': str(folder)}
        first = subprocess.run(command, env=environment, capture_output=True, text=True, timeout=200)
        assert first.returncode == 0, first.stdout + first.stderr
        disk = folder / 'msdos71/c.img'
        assert sorted(path.name for path in disk.parent.iterdir()) == ['c.img', 'setup.json']
        second = subprocess.run(command, env=environment, capture_output=True, text=True, timeout=200)
        assert second.returncode == 1 and '--reset' in second.stderr, 'a second setup replaced the disk'
        kept = folder / 'app/images'
        kept.mkdir(parents=True)
        for number, path in enumerate(originals, 1):
            shutil.copyfile(path, kept / f'disk{number}.img')
        again = subprocess.run(command[:4], env={**environment, 'NEO98_OUTPUT_DIR': str(folder / 'again'), 'NEO98_DOS_HOME': str(kept.parent),
                                                 'NEO98_MSDOS_URL': 'http://127.0.0.1:1/'}, capture_output=True, text=True, timeout=200)
        assert again.returncode == 0 and (folder / 'again/msdos71/c.img').is_file(), again.stdout + again.stderr

        def run(name, *steps):
            image = copy(disk, folder / f'{name}.img')
            result = subprocess.run([str(binary), '--boot', 'C', '--disk', str(image), '--seconds', '25', '--expect', PROMPT,
                                     *steps], capture_output=True, text=True, timeout=100, cwd=ROOT)
            assert result.returncode == 0, f'{name}:\n{result.stdout}{result.stderr}'
            return result.stdout

        off = ('--type', 'cls{ENTER}shutdown s{ENTER}', '--finish')
        jobs = {
            'system': pool.submit(
                run, 'system', '--type', 'cls{ENTER}ver{ENTER}', '--expect', 'Version 7.10',
                '--type', 'mem{ENTER}', '--expect', 'resident in the high memory area',
                '--type', 'cls{ENTER}chkdsk c:{ENTER}', '--expect', 'bytes free', '--screen', 'chkdsk', *off),
            'files': pool.submit(
                run, 'files', '--type', 'cls{ENTER}md c:\\work{ENTER}xcopy c:\\dos71\\*.exe c:\\work{ENTER}',
                '--expect', 'File(s) copied', '--type', 'cls{ENTER}shutdown r{ENTER}', '--wait', '700', '--expect', PROMPT,
                '--type', 'echo after the restart > c:\\work\\note.txt{ENTER}', '--wait', '300', *off),
            'edit': pool.submit(run, 'edit', '--type', 'edit c:\\config.sys{ENTER}', '--expect', 'DEVICE=C:\\DOS71\\HIMEM.SYS',
                                '--type', '{ALT-F}x', '--wait', '500', *off),
            # ScanDisk leaves 0 when the disk has no errors; VER answers for it.
            'scandisk': pool.submit(run, 'scandisk', '--type', 'echo scandisk c: /checkonly /nosummary>s.bat{ENTER}'
                                    'echo if not errorlevel 1 ver>>s.bat{ENTER}cls{ENTER}s{ENTER}', '--expect', 'Version 7.10'),
            'shell': pool.submit(run, 'shell', '--type', 'dosshell{ENTER}', '--expect', 'MS-DOS Shell', '--screen', 'shell'),
        }
        outputs = {name: job.result() for name, job in jobs.items()}
        assert 'Errors found' not in outputs['system'] and 'errors found' not in outputs['system'], outputs['system']
        volume = setup_msdos.volume(folder / 'files.img')
        note = msdos_images.mtools('mcopy', '-n', '-i', volume, '::/WORK/NOTE.TXT', '-')
        assert note.strip() == b'after the restart', note
        for name in ('EMM386.EXE', 'QBASIC.EXE', 'MSD.EXE'):
            written = msdos_images.mtools('mcopy', '-n', '-i', volume, '::/WORK/' + name, '-')
            source = msdos_images.mtools('mcopy', '-n', '-i', volume, '::/DOS71/' + name, '-')
            assert written == source and len(source) > 100000, f'{name} differs after XCOPY'
        without = setup_msdos.layout(msdos_images.package(originals[0], 1), None)
        assert '/DOS71/DOSHELP.BAT' in without and '/DOS71/DOSSHELL.BAT' not in without
    assert hashes == [hashlib.sha256(path.read_bytes()).hexdigest() for path in originals], 'an original disk was written'
    if '-v' in sys.argv:
        print(outputs['system'], outputs['shell'])
    print('MSDOS SETUP PASS')


if __name__ == '__main__':
    main()
