#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Install MS-DOS 7.1 from its installation CD into a disk image.

    python3 neo.py setup
    python3 neo.py setup --iso dos71cd.iso
    python3 neo.py setup --floppy1 disk1.img --floppy2 disk2.img

Without an image it downloads the CD (tools/msdos_download.py) and keeps it in
the folder of the app, for the next setup. The two installation disks have the
same MS-DOS. Volkov Commander is a download of its own; the setup goes on
without it.

Makes the disk the "Full installation" of the installer makes, with its
default answers, but nobody has to answer: the files come out of the packages
on the CD, and MS-DOS itself, started once from a copy of its boot disk, writes
the boot records with the installer's own programs. Then the new disk starts
once as a check. The images are only read. The packaged app runs this
file too (tools/msdos_first_start.h). docs/MSDOS-SETUP.md.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import signal
import struct
import subprocess
import sys
import tempfile

import msdos_download
import msdos_images
from msdos_images import mtools

ROOT = Path(__file__).resolve().parents[1]
FOLDER = Path(os.environ.get('NEO98_OUTPUT_DIR') or ROOT / 'build') / 'msdos71'
SECTOR = 512
PARTITION_START = 2048
DISK_MEGABYTES = 2048
NO_DISKS = 3  # the exit code when the app has to ask for the images
# The images this was written with. Others may work: the files decide.
KNOWN = {'CD': {msdos_download.IMAGE},
         1: {'5b4244e7116acb1aeaba1ebc027e32836e111a7869adddc9bdd384bf53670793'},
         2: {'181dd50621b63742f525f7c8e8abe0b8ab473bf3b94578b0205d96432b335b12'}}
# What the disk needs to start, and what the setup runs from disk 1.
SYSTEM = ('IO.SYS', 'MSDOS.SYS', 'COMMAND.COM', 'CONFIG.SYS', 'AUTOEXEC.BAT', 'LOGO.SYS')
PROGRAMS = ('GDISK.EXE', 'BOOTPART.EXE', 'SHUTDOWN.COM', 'COMMAND.COM', 'HIMEM.SYS')
TARGET = 'C:\\DOS71\\'


def replace(text, old, new):
    """CHANGE.EXE /I of the installer: every place, in any case."""
    return re.sub(re.escape(old), lambda _: new, text, flags=re.I)


def edit(files, commander):
    """The changes SETUP.BAT makes to the files it copies, for a PC with a US
    keyboard. Three answers differ from its defaults: no logo and no delay
    at the start, and the country line is active."""
    def text(name, change):
        files[name] = change(files[name].decode('cp437')).encode('cp437')

    def config(data):
        data = replace(data, 'DEVICE=', 'DEVICE=' + TARGET)
        data = replace(data, 'DEVICEHIGH=', 'DEVICEHIGH=' + TARGET)
        data = replace(data, f'DEVICEHIGH={TARGET}POWER.EXE', f'REM DEVICEHIGH={TARGET}POWER.EXE')
        data = re.sub(r'(?im)^REM (COUNTRY=.*,)COUNTRY\.SYS', lambda m: f'{m[1]}{TARGET}COUNTRY.SYS', data)
        return data.rstrip('\r\n\x1a') + '\r\nSET PATH=C:\\DOS71;' + ('C:\\VC;' if commander else '') + '..;.\r\n'

    def autoexec(data):
        data = replace(data, 'DOSLFN /Z:CP437UNI.TBL', f'DOSLFN /Z:{TARGET}CP437UNI.TBL')
        for program in ('NLSFUNC', 'SMARTDRV'):
            data = replace(data, 'LH ' + program, 'REM LH ' + program)
        # The shared folder of the host, before the first message of the end.
        data = data.replace('\r\nECHO.\r\n', '\r\nLH NEOSHARE\r\nECHO.\r\n', 1)
        if 'LH NEOSHARE' not in data:
            raise RuntimeError('AUTOEXEC.BAT on disk 1 is not the one this setup knows')
        return replace(data, 'MS-DOS 7.10 prompt.', "MS-DOS 7.10 prompt. Type 'HELP' for help.")

    def msdos(data):
        for key, value in {'WinDir': 'C:\\', 'WinBootDir': '.', 'Logo': '0', 'BootDelay': '0', 'BootGUI': '0',
                           'BootMulti': '0', 'DisableLog': '1', 'SystemReg': '0'}.items():
            data, count = re.subn(rf'(?im)^{key}=[^\r\n]*', lambda _: f'{key}={value}', data)
            if count != 1:
                raise RuntimeError(f'MSDOS.SYS on disk 1 has no single line {key}=')
        return data

    text('CONFIG.SYS', config)
    text('AUTOEXEC.BAT', autoexec)
    text('MSDOS.SYS', msdos)
    for name, program in (('DOSSHELL.BAT', 'DOSSHELL'), ('ADOS.BAT', 'ADOS')):
        text(name, lambda data: replace(data, program + '.COM', f'{TARGET}{program}\\{program}.COM'))


def layout(first, second, commander=None):
    """Where every file goes: {'/DOS71/EDIT.COM': bytes}. `second` is None
    without disk 2, `commander` without Volkov Commander."""
    files = dict(first)
    missing = [name for name in SYSTEM if name not in files]
    if missing:
        raise RuntimeError('Disk 1 lacks ' + ', '.join(missing))
    edit(files, commander)
    if second is None:
        for name in ('DOSSHELL.BAT', 'ADOS.BAT'):
            files.pop(name, None)
    else:
        files.pop('DOSHELP.BAT', None)  # DOSHELP.COM of disk 2 takes its place
        for name, data in second.items():
            folder, _, base = name.rpartition('/')
            files[base if folder in ('DOSGUI', 'MEMMAKER') else name] = data
    files['NEOSHARE.COM'] = (ROOT / 'tools/dos_guest/neoshare.com').read_bytes()
    placed = {'/' + name: files[name] for name in SYSTEM}
    for name in ('IFSHLP.SYS', 'DBLBUFF.SYS'):
        placed['/' + name] = files[name]
    # DRVSPACE.BIN stays out of the root, where MS-DOS would load it at every
    # start: the disk is not compressed.
    placed.update({'/DOS71/' + name: data for name, data in files.items() if name not in ('IO.SYS', 'MSDOS.SYS', 'LOGO.SYS')})
    placed.update({'/VC/' + name: data for name, data in (commander or {}).items()})
    return placed


def make_disk(path, megabytes=DISK_MEGABYTES):
    """A sparse disk with one active FAT32 partition, without boot code."""
    sectors = megabytes * 2048
    record = bytearray(SECTOR)
    record[446:462] = bytes((0x80, 0, 1, 0, 0x0c, 0xfe, 0xff, 0xff)) + struct.pack('<II', PARTITION_START,
                                                                                    sectors - PARTITION_START)
    record[510:512] = b'\x55\xaa'
    with path.open('wb') as disk:
        disk.write(record)
        disk.truncate(sectors * SECTOR)
    # -H: the boot sector finds the rest of the partition by this number.
    mtools('mformat', '-i', volume(path), '-F', '-H', PARTITION_START, '-v', 'MSDOS710', '::')


def volume(path):
    return f'{path}@@{PARTITION_START * SECTOR}'


def copy_files(path, placed, scratch):
    """All files at once: a folder on the host as it shall be on the disk."""
    stage = scratch / 'stage'
    for name, data in placed.items():
        target = stage / name[1:]
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
    # IO.SYS is the first file, as after SYS and FORMAT.
    rest = sorted(item for item in stage.iterdir() if item.name != 'IO.SYS')
    mtools('mcopy', '-s', '-i', volume(path), stage / 'IO.SYS', *rest, '::/')
    mtools('mattrib', '-i', volume(path), '+s', '+h', '+r', '::/IO.SYS', '::/MSDOS.SYS')


def run_dos(runner, *arguments, seconds=40):
    result = subprocess.run([str(runner), '--seconds', str(seconds), *map(str, arguments)], capture_output=True, text=True,
                            timeout=seconds * 4)
    if result.returncode:
        raise RuntimeError('MS-DOS did not do what the setup expects:\n' + result.stdout[-3000:] + result.stderr[-1000:])
    return result.stdout


def boot_records(runner, floppy, path, scratch):
    """MS-DOS from a copy of disk 1, or of the boot disk of the CD, writes the two boot records."""
    helper = scratch / 'helper.img'
    shutil.copyfile(floppy, helper)
    helper.chmod(0o600)
    if msdos_images.number(helper):  # room on disk 1
        mtools('mdel', '-i', helper, '::' + msdos_images.PACKAGES[1])
    for name, text in {'CONFIG.SYS': 'DEVICE=HIMEM.SYS\nFILES=30\nBUFFERS=30\n',
                       'AUTOEXEC.BAT': '@ECHO OFF\nGDISK 1 /MBR\nECHO Y|BOOTPART DOS71 BOOT:C:\n'
                                       'ECHO NEO98 RECORDS WRITTEN\n'}.items():
        mtools('mcopy', '-o', '-i', helper, '-', '::' + name, data=text.replace('\n', '\r\n').encode('ascii'))
    with path.open('rb') as disk:
        before = disk.read(440)
    output = run_dos(runner, '--boot', 'A', '--floppy', helper, '--disk', path, '--expect', 'NEO98 RECORDS WRITTEN',
                     '--screen', 'records', '--type', 'shutdown s{ENTER}', '--finish')
    with path.open('rb') as disk:
        code = disk.read(SECTOR)
        disk.seek(PARTITION_START * SECTOR)
        boot = disk.read(SECTOR)
    if code[:440] == before or code[510:] != b'\x55\xaa' or b'IO      SYS' not in boot:
        raise RuntimeError('The boot records of the disk were not written:\n' + output[-3000:])


def app_folder():
    """Where the packaged app has its data (tools/msdos_first_start.h)."""
    if os.environ.get('NEO98_DOS_HOME'):
        return Path(os.environ['NEO98_DOS_HOME'])
    if sys.platform == 'darwin':
        return Path.home() / 'Library/Application Support/Neo-DOS'
    return Path(os.environ.get('XDG_DATA_HOME') or Path.home() / '.local/share') / 'neo-dos'


def say(text):
    print(text, flush=True)  # the app reads it from a pipe


def identify(paths):
    """{'CD': path}, or {1: path, 2: path}: which installation disk an image
    is, by the package on it, in whatever order they come."""
    floppies = {}
    for path in map(Path, paths):
        if not path.is_file():
            raise RuntimeError(f'There is no disk image {path}')
        number = 'CD' if msdos_images.is_cd(path) else msdos_images.number(path)
        if not number:
            raise RuntimeError(f'{path.name} is not an installation CD or disk of MS-DOS 7.1')
        if number == 'CD' and len(paths) == 1:
            return {'CD': path}
        if number == 'CD':
            raise RuntimeError(f'{path.name} is a CD, which needs no second image')
        if number in floppies:
            raise RuntimeError(f'{floppies[number].name} and {path.name} are both installation disk {number}')
        floppies[number] = path
    if 1 not in floppies:
        raise RuntimeError('Installation disk 1 is missing')
    return floppies


def install(paths, runner, target, commander=None, report=say):
    images = identify(paths)
    hashes = {}
    for number, path in images.items():
        hashes[number] = hashlib.sha256(path.read_bytes()).hexdigest()
        if hashes[number] not in KNOWN[number]:
            report(f'{path.name} is not the version this setup was tested with; going on with its files.')
    cd = images.get('CD')
    if cd:
        boot = msdos_images.read_cd(cd, msdos_images.CD_BOOT)
        if not boot:
            raise RuntimeError(f'{cd.name} is not the installation CD of MS-DOS 7.1')
        report('Reading the installation CD')
        images = {1: cd, 2: cd}
    else:
        boot = images[1].read_bytes()
        report('Reading the installation disks')
    packages = {number: msdos_images.package(path, number) for number, path in images.items()}
    if 2 not in packages:
        report('Without disk 2 there is no EDIT, SCANDISK, QBASIC, MSD, HELP, DOSSHELL, MEMMAKER and ANSI.SYS.')
    placed = layout(packages[1], packages.get(2), commander)
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='setup-', dir=target.parent) as folder:
        scratch = Path(folder)
        disk, floppy = scratch / 'c.img', scratch / 'boot.img'
        floppy.write_bytes(boot)
        for name in PROGRAMS:
            msdos_images.read(floppy, name)
        report(f'Making a disk of {DISK_MEGABYTES} MB with {len(placed)} files')
        make_disk(disk)
        copy_files(disk, placed, scratch)
        report('Writing the boot records with MS-DOS')
        boot_records(runner, floppy, disk, scratch)
        report('Starting MS-DOS from the new disk')
        run_dos(runner, '--boot', 'C', '--disk', disk, '--expect', 'Now you are in MS-DOS 7.10 prompt',
                '--type', 'cls{ENTER}ver{ENTER}', '--expect', 'Version 7.10',
                '--type', 'shutdown s{ENTER}', '--finish')
        os.replace(disk, target)
    (target.parent / 'setup.json').write_text(json.dumps(
        {'image_sha256': {str(number): value for number, value in hashes.items()}, 'files': len(placed)}, indent=1) + '\n')
    report(f'MS-DOS 7.1 is installed: {target}')


def volkov_commander(folder):
    """Its files, or None: MS-DOS does not need them."""
    try:
        return msdos_download.fetch_commander(folder, say)
    except (msdos_download.Unavailable, OSError) as error:
        say(f'{error}. Going on without it.')
        return None


def setup(paths, reset=False, runner=None, folder=FOLDER):
    target = Path(folder) / 'c.img'
    if target.exists() and not reset:
        raise RuntimeError(f'{target} exists. --reset replaces it, with every file on it.')
    if not paths:
        paths = [msdos_download.fetch(app_folder() / 'images', say)]
    identify(paths)  # before another download
    commander = volkov_commander(app_folder() / 'images')
    # Stopped by the app: the folder of the unfinished disk goes too. Not
    # before the download, which would end only when the network answers.
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(1))
    if not runner:
        from native_app import build_dos_tool
        runner = build_dos_tool()
    install(paths, Path(runner), target, commander)
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--iso', help='the image of the installation CD; downloaded when no image is given')
    parser.add_argument('--floppy1', help='the image of installation disk 1, instead of the CD')
    parser.add_argument('--floppy2', help='the image of installation disk 2')
    parser.add_argument('--reset', action='store_true', help='replace the installed disk and everything on it')
    parser.add_argument('--folder', default=FOLDER, help='where c.img goes, by default build/msdos71')
    parser.add_argument('--runner', help='the msdos-run program; built from the sources by default')
    arguments = parser.parse_args()
    try:
        return setup([path for path in (arguments.iso, arguments.floppy1, arguments.floppy2) if path], arguments.reset,
                     arguments.runner, arguments.folder)
    except msdos_download.Unavailable as error:
        print(f'NEO98: {error}', file=sys.stderr)
        if not arguments.runner:  # the app has a dialog for it
            print('Give the image of the CD, python3 neo.py setup --iso dos71cd.iso, or those of the two disks, '
                  '--floppy1 disk1.img --floppy2 disk2.img', file=sys.stderr)
        return NO_DISKS
    except (RuntimeError, OSError, subprocess.SubprocessError) as error:
        print(f'NEO98: {error}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    raise SystemExit(main())
