#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A folder of the host as drive H: of MS-DOS, through NEOSHARE.COM.

A batch file works on H: as people do, with EMM386 and without: large files
there and back, FC, append, rename, wildcards, folders with XCOPY, a program
started from H:, attributes and times; then the same with long names, and the
times a search for them gives, as DOSLFN gives them on C:. The host looks at
the folder afterwards.
Also: the program in the repository is what its source makes; the prompt
leaves the processor of the host alone; no folder, no drive.

    python3 tools/test_msdos_share.py
"""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import random
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import msdos_images    # noqa: E402
from native_app import build_dos_tool    # noqa: E402

DRIVER = ROOT / 'tools/dos_guest/neoshare.com'
PROMPT = 'Now you are in MS-DOS 7.10 prompt'
BATCH = r'''@ECHO OFF
COPY /B H:\BIG.BIN C:\BIG.BIN
COPY /B C:\BIG.BIN H:\BACK.BIN
FC /B H:\BIG.BIN C:\BIG.BIN > H:\FC.TXT
ECHO appended>>H:\APPEND.TXT
REN H:\OLD.TXT NEW.TXT
REN H:\*.AAA *.BBB
ECHO Y|DEL H:\DEAD\*.*
RD H:\DEAD
XCOPY H:\TREE C:\TREE\ /S /E
XCOPY C:\TREE H:\TREE2\ /S /E
TYPE H:\ALONGN~1.TXT > H:\ALIAS.TXT
ATTRIB +R H:\LOCKED.TXT
ECHO no>H:\LOCKED.TXT
COPY C:\DOS71\MEM.EXE H:\MEM.EXE
H:
CD \TREE\ONE
MEM > NUL
\MEM > H:\MEM.TXT
CD > H:\CD.TXT
CD \
C:
IF EXIST H:\NONE.TXT COPY H:\NEW.TXT H:\WRONG.TXT
IF NOT EXIST H:\TREE\ONE\TWO\DEEP.TXT COPY H:\NEW.TXT H:\WRONG.TXT
COPY H:\TREE\ONE\TWO\DEEP.TXT+H:\NEW.TXT H:\SUM.TXT
MD H:\LONG
H:
CD \LONG
ECHO made> "Made by Echo.txt"
ECHO more>> "Made by Echo.txt"
MD "New Folder"
CD "New Folder"
CD > C:\LCD.TXT
COPY "..\Made by Echo.txt" "A longer copy.txt"
CD \
COPY "H:\A long name.txt" "C:\From the host.txt"
COPY "C:\From the host.txt" "H:\LONG\Back again.txt"
REN "LONG\Back again.txt" "Renamed too.txt"
COPY LONG\RENAME~1.TXT "LONG\by its alias.txt"
MOVE "H:\LONG\by its alias.txt" "H:\LONG\New Folder\Moved here.txt"
COPY LONG\*.txt "LONG\New Folder"
DEL "LONG\New Folder\Made*.txt"
MD "LONG\Not for long"
RD "LONG\Not for long"
IF EXIST "LONG\Not for long\NUL" COPY H:\NEW.TXT H:\WRONG.TXT
IF NOT EXIST "LONG\Renamed too.txt" COPY H:\NEW.TXT H:\WRONG.TXT
TYPE "LONG\No such file.txt"
DIR LONG > C:\LDIR.TXT
C:
COPY C:\LCD.TXT H:\LCD.TXT
COPY C:\LDIR.TXT H:\LDIR.TXT
MD C:\TIMES
COPY H:\TIMES\*.* C:\TIMES
CD \TIMES
IF EXIST C:\TIMES.COM C:\TIMES > H:\TIMES.C
H:
CD \TIMES
IF EXIST C:\TIMES.COM C:\TIMES > H:\TIMES.H
CD \
C:
CD \
DIR H:\ > C:\DIR.TXT
COPY C:\DIR.TXT H:\DIR.TXT
CLS
ECHO BATCH DONE
'''


def main():
    if shutil.which('nasm'):
        made = subprocess.run(['nasm', '-f', 'bin', str(DRIVER.with_suffix('.asm')), '-o', '/dev/stdout'], check=True,
                              capture_output=True).stdout
        assert made == DRIVER.read_bytes(), 'neoshare.com is not what neoshare.asm makes'
    msdos_images.disks()
    binary = build_dos_tool()

    def run(*arguments):
        before = os.times()
        result = subprocess.run([str(binary), '--boot', 'C', '--seconds', '40', *map(str, arguments)], capture_output=True, text=True,
                                timeout=100, cwd=ROOT)
        assert result.returncode == 0, result.stdout + result.stderr
        return result.stdout, before

    with tempfile.TemporaryDirectory() as folder, ThreadPoolExecutor() as pool:
        folder = Path(folder)
        files = {'T.BAT': BATCH.replace('\n', '\r\n').encode('ascii')}
        if shutil.which('nasm'):
            files['TIMES.COM'] = msdos_images.nasm('dos_long_times_fixture.asm', folder)
        disk, on_disk = msdos_images.installed(folder, files), set(files)
        big = random.Random(98).randbytes(3_000_001)

        def share(name, config=None):
            image, shared = folder / f'{name}.vhd', folder / name
            if subprocess.run(['cp', '-c', disk, image], capture_output=True).returncode:
                subprocess.run(['cp', disk, image], check=True)
            if config:
                msdos_images.add(image, {'CONFIG.SYS': config})
            for path in ('tree/one/two', 'tree/empty', 'dead', 'times'):
                (shared / path).mkdir(parents=True)
            for path, text in {'append.txt': 'first\r\n', 'old.txt': 'old', 'x1.aaa': '1', 'x2.aaa': '2', 'locked.txt': 'locked',
                               'tree/one/two/deep.txt': 'deep', 'tree/top.txt': 'top', 'A long name.txt': 'long',
                               '.hidden': 'hidden', **{f'dead/f{i}.txt': 'x' for i in range(60)}}.items():
                (shared / path).write_text(text, newline='')
            (shared / 'big.bin').write_bytes(big)
            os.utime(shared / 'tree/top.txt', (900000000, 900000000))
            for number, changed in enumerate((900000000, 1000000000), 1):
                (shared / f'times/time{number}.txt').write_text('time')
                os.utime(shared / f'times/time{number}.txt', (changed, changed))
            output, _ = run('--disk', image, '--share', shared, '--expect', PROMPT, '--type', 'c:\\t{ENTER}', '--expect', 'BATCH DONE')
            files = {path.name.upper(): path for path in shared.iterdir()}

            def text(file):
                return files[file].read_bytes().decode('cp437')
            listing = '\n'.join(sorted(files))
            assert files['BACK.BIN'].read_bytes() == big, f'{name}: 3 MB came back changed'
            assert 'no differences' in text('FC.TXT').lower(), text('FC.TXT')
            assert text('APPEND.TXT') == 'first\r\nappended\r\n'
            assert 'NEW.TXT' in files and 'OLD.TXT' not in files, listing
            assert {'X1.BBB', 'X2.BBB'} <= set(files) and 'X1.AAA' not in files, listing
            assert 'DEAD' not in files, listing
            assert text('ALIAS.TXT') == 'long' and text('LOCKED.TXT') == 'locked'
            assert not files['LOCKED.TXT'].stat().st_mode & 0o200, 'ATTRIB +R did not reach the host'
            tree = {str(path.relative_to(files['TREE2'])).upper() for path in files['TREE2'].rglob('*')}
            assert tree == {'TOP.TXT', 'EMPTY', 'ONE', 'ONE/TWO', 'ONE/TWO/DEEP.TXT'}, tree
            top = next(path for path in files['TREE2'].iterdir() if path.name.upper() == 'TOP.TXT')
            assert abs(top.stat().st_mtime - 900000000) <= 2, 'the time of a copied file is lost'
            assert text('CD.TXT').strip() == 'H:\\tree\\one' and 'Conventional' in text('MEM.TXT')
            assert text('SUM.TXT').rstrip('\x1a') == 'deepold', repr(text('SUM.TXT'))
            assert 'WRONG.TXT' not in files and '.HIDDEN' in files, listing
            assert 'A long name.txt' in {path.name for path in shared.iterdir()}
            assert 'HIDDEN' not in text('DIR.TXT') and re.search(r'ALONGN~1 TXT', text('DIR.TXT')), text('DIR.TXT')
            long = {str(path.relative_to(files['LONG'])): path for path in files['LONG'].rglob('*')}
            assert set(long) == {'Made by Echo.txt', 'New Folder', 'Renamed too.txt', 'New Folder/A longer copy.txt',
                                 'New Folder/Moved here.txt', 'New Folder/Renamed too.txt'}, sorted(long)
            assert long['New Folder/A longer copy.txt'].read_text().split() == ['made', 'more']
            assert long['Renamed too.txt'].read_text() == long['New Folder/Moved here.txt'].read_text() == 'long'
            assert text('LCD.TXT').strip() == 'H:\\LONG\\New Folder', text('LCD.TXT')
            if 'TIMES.COM' in on_disk:
                def dos_time(seconds):
                    t = time.localtime(seconds)
                    return (t.tm_year - 1980) << 25 | t.tm_mon << 21 | t.tm_mday << 16 | t.tm_hour << 11 | t.tm_min << 5 | t.tm_sec // 2
                first, second = dos_time(900000000), dos_time(1000000000)
                want = struct.pack('<8I', 0, first, 0, second, first, 0, second, 0)
                assert files['TIMES.C'].read_bytes() == want, 'DOSLFN gives other times: ' + files['TIMES.C'].read_bytes().hex(' ', 4)
                assert files['TIMES.H'].read_bytes() == want, 'times of H: ' + files['TIMES.H'].read_bytes().hex(' ', 4)
            today = time.strftime('%m[/-]%d[/-]%Y')
            assert re.search(rf'RENAME~1 TXT +4 +{today} .*Renamed too\.txt', text('LDIR.TXT')), text('LDIR.TXT')
            assert re.search(r'^\.\. +<DIR> .* \.\.\s*$', text('LDIR.TXT'), re.M), text('LDIR.TXT')
            return output

        def idle():
            result = subprocess.run(['/usr/bin/time', '-p', str(binary), '--boot', 'C', '--disk-read-only', str(disk), '--seconds', '30',
                                     '--expect', PROMPT, '--screen', 'without', '--type', 'cls{ENTER}dir h:{ENTER}', '--expect', 'Invalid drive',
                                     '--wait', '15000'], capture_output=True, text=True, timeout=90, cwd=ROOT)
            assert result.returncode == 0 and 'no shared folder' in result.stdout, result.stdout
            used = re.search(r'^user +([\d.]+)', result.stderr, re.M)
            assert used and float(used[1]) < 7, f'the prompt keeps the host busy: {used and used[1]} s of 15'
            return float(used[1])

        plain = b'DEVICE=C:\\DOS71\\HIMEM.SYS\r\nDOS=HIGH\r\nFILES=30\r\nLASTDRIVE=Z\r\nSET PATH=C:\\DOS71\r\n'
        jobs = [pool.submit(share, 'emm386'), pool.submit(share, 'plain', plain)]
        spent = pool.submit(idle)
        for job in jobs:
            job.result()
        print(f'idle: {spent.result():.1f} s of processor time for start and 15 s at the prompt')
    print('MSDOS SHARE PASS')


if __name__ == '__main__':
    main()
