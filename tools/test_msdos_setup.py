#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The unattended installation of MS-DOS 7.1 and the disk it makes.

Installs from the two disks into a folder of its own, then uses copies of the
new disk: the version, the memory and CHKDSK; the programs of disk 2; a file
written before a restart of the machine and read on the host after it is
switched off. The two disks must not change, and a second setup must not
replace the disk. With dos71cd.iso beside the two disks, the setup without an
image takes it as its earlier download; the CD has the same MS-DOS. With
vc49910.zip there too, Volkov Commander starts from the PATH and edits files.

    python3 tools/test_msdos_setup.py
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
from native_app import build_dos_host, build_dos_tool    # noqa: E402

PROMPT = 'Now you are in MS-DOS 7.10 prompt'


def copy(source, target):
    """A sparse copy: the disk is 2 GB, and a raw one nearly all empty."""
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
        setup = [str(build_dos_host()), '--install']
        command = [*setup, '--folder', str(folder / 'msdos71'), str(originals[1]), str(originals[0])]
        environment = {**os.environ, 'NEODOS_HOME': str(folder / 'app'),
                       'NEODOS_URL': 'http://127.0.0.1:1/', 'NEODOS_COMMANDER_URL': 'http://127.0.0.1:1/'}
        first = subprocess.run(command, env=environment, capture_output=True, text=True, timeout=200)
        assert first.returncode == 0 and 'Going on without it' in first.stdout, first.stdout + first.stderr
        disk = folder / 'msdos71/c.vhd'
        assert sorted(path.name for path in disk.parent.iterdir()) == ['c.vhd', 'setup.json']
        second = subprocess.run(command, env=environment, capture_output=True, text=True, timeout=200)
        assert second.returncode == 1 and '--reset' in second.stderr, 'a second setup replaced the disk'
        kept = folder / 'app/images'
        kept.mkdir(parents=True)
        cd, commander = msdos_images.FOLDER / 'dos71cd.iso', msdos_images.FOLDER / 'vc49910.zip'
        if cd.is_file():
            shutil.copyfile(cd, kept / cd.name)
            if commander.is_file():
                shutil.copyfile(commander, kept / commander.name)
            again = subprocess.run([*setup, '--folder', str(folder / 'cd')], env=environment, capture_output=True, text=True, timeout=200)
            assert again.returncode == 0 and 'not the version' not in again.stdout, again.stdout + again.stderr
            for number, path in enumerate(originals, 1):
                assert msdos_images.package(cd, number) == msdos_images.package(path, number), f'the CD differs from disk {number}'

        def run(name, *steps, disk=disk):
            image = copy(disk, folder / f'{name}.vhd')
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
        if cd.is_file() and commander.is_file():
            jobs['commander'] = pool.submit(run, 'commander', '--type', 'cls{ENTER}path{ENTER}', '--expect', 'C:\\DOS71;C:\\VC;',
                                            '--type', 'cls{ENTER}vc{ENTER}', '--expect', '10Quit', '--screen', 'commander',
                                            disk=folder / 'cd/c.vhd')
            # Shift+F4 makes a file, F4 on the only file of a folder changes it.
            jobs['edited'] = pool.submit(
                run, 'edited', '--type', 'cls{ENTER}md c:\\work{ENTER}cd c:\\work{ENTER}vc{ENTER}', '--expect', '10Quit', '--wait', '500',
                '--type', '{SHIFT-F4}', '--wait', '500', '--type', 'A long name.txt{ENTER}', '--expect', 'New-file', '--type', '{ENTER}',
                '--expect', 'Edit: A long name.txt', '--type', 'first{ENTER}{F2}', '--wait', '500', '--type', '{ESC}', '--expect', 'UP--DIR', '--wait', '500',
                '--type', '{END}{F4}', '--expect', 'Edit: A long name.txt', '--type', 'second{ENTER}{F2}', '--wait', '500',
                '--type', '{ESC}', '--expect', '10Quit', '--wait', '500', disk=folder / 'cd/c.vhd')
        outputs = {name: job.result() for name, job in jobs.items()}
        assert 'Errors found' not in outputs['system'] and 'errors found' not in outputs['system'], outputs['system']
        if 'edited' in jobs:
            text = msdos_images.mtools('mcopy', '-n', '-i', msdos_images.volume(msdos_images.unpack(folder / 'edited.vhd')), '::/WORK/ALONGN~1.TXT', '-')
            assert text.split() == [b'second', b'first'], text
        volume = msdos_images.volume(msdos_images.unpack(folder / 'files.vhd'))
        note = msdos_images.mtools('mcopy', '-n', '-i', volume, '::/WORK/NOTE.TXT', '-')
        assert note.strip() == b'after the restart', note
        for name in ('EMM386.EXE', 'QBASIC.EXE', 'MSD.EXE'):
            written = msdos_images.mtools('mcopy', '-n', '-i', volume, '::/WORK/' + name, '-')
            source = msdos_images.mtools('mcopy', '-n', '-i', volume, '::/DOS71/' + name, '-')
            assert written == source and len(source) > 100000, f'{name} differs after XCOPY'
        assert b'C:\\VC' not in msdos_images.mtools('mcopy', '-n', '-i', volume, '::/CONFIG.SYS', '-')
        # The files of the packages, as another reader sees them, are on the disk.
        fresh, second = msdos_images.volume(msdos_images.unpack(disk, folder / 'fresh.raw')), msdos_images.package(originals[1], 2)
        for name, data in {'COMMAND.COM': msdos_images.package(originals[0], 1)['COMMAND.COM'], 'EDIT.COM': second['DOSGUI/EDIT.COM'],
                           'DOSSHELL/DOSSHELL.COM': second['DOSSHELL/DOSSHELL.COM'],
                           'NEOSHARE.COM': (ROOT / 'tools/dos_guest/neoshare.com').read_bytes()}.items():
            assert msdos_images.mtools('mcopy', '-n', '-i', fresh, '::/DOS71/' + name, '-') == data, name
        alone = subprocess.run([*setup, '--folder', str(folder / 'alone'), str(originals[0])], env=environment, capture_output=True,
                               text=True, timeout=200)
        assert alone.returncode == 0 and 'Without disk 2' in alone.stdout, alone.stdout + alone.stderr
        without = msdos_images.mtools('mdir', '-b', '-i', msdos_images.volume(msdos_images.unpack(folder / 'alone/c.vhd')), '::/DOS71').decode('cp437')
        assert '/DOSHELP.BAT' in without and '/DOSSHELL.BAT' not in without
        # An older disk stays until a new one takes its place; a file that is no image changes nothing.
        (folder / 'other.img').write_bytes(bytes(1474560))
        before = disk.stat().st_ino
        for arguments, code in ((('--reset', str(folder / 'other.img')), 1), (('--reset', *command[4:]), 0)):
            result = subprocess.run([*command[:4], *arguments], env=environment, capture_output=True, text=True, timeout=200)
            assert result.returncode == code and (disk.stat().st_ino == before) == bool(code), result
    assert hashes == [hashlib.sha256(path.read_bytes()).hexdigest() for path in originals], 'an original disk was written'
    if '-v' in sys.argv:
        print(outputs['system'], outputs['shell'], outputs.get('commander'))
    print('MSDOS SETUP PASS' + ('' if 'commander' in jobs else ' (without Volkov Commander: no dos71cd.iso or vc49910.zip)'))


if __name__ == '__main__':
    main()
