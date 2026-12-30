#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Saved states of MS-DOS: the machine and its disk go back together.

Without MS-DOS: a boot sector of our own counts in memory and on its hard
disk; after a load both counts are those of the state, and what the new
machine did before the state was in has not reached the disk, a raw one or a
VHD, also when it was in a new block of the VHD. With the
installation disks: a half typed command, a file deleted and one written
since, EDIT with an unsaved text, a graphics mode, a program in the middle of
a file on the shared folder, on both processor cores; a second process loads;
the disk has no errors afterwards. A damaged state, one of another version
and a disk in use change nothing.

    build/analysis-venv/bin/python tools/test_msdos_states.py
"""
from concurrent.futures import ThreadPoolExecutor
import fcntl
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import msdos_images    # noqa: E402
from native_app import build_dos_tool    # noqa: E402

PROMPT = 'Now you are in MS-DOS 7.10 prompt'
# mov [counter],0; show it; for every key: add one, write it into sector 2 of
# the hard disk, show it. The number is the letter behind "COUNT ".
COUNTER = r'''
        org 7c00h
        xor ax,ax
        mov ds,ax
        mov es,ax
        mov ss,ax
        mov sp,7c00h
        inc byte [7e00h]        ; a write of its own before anything is typed
        mov byte [7e00h],'!'
        call save
next:   mov si,text
.char:  lodsb
        or al,al
        jz .key
        mov ah,0eh
        mov bx,7
        int 10h
        jmp .char
.key:   mov ah,0
        int 16h
        inc byte [count]
        mov al,[count]
        mov [7e00h],al
        call save
        jmp next
save:   mov ax,0301h
        mov bx,7e00h
        mov cx,2
        mov dx,80h
        int 13h
        ret
text:   db 13,10,'COUNT '
count:  db 'A',0
        times 510-($-$$) db 0
        dw 0aa55h
'''
COUNTER_BYTES = bytes.fromhex(
    '31c08ed88ec08ed0bc007cfe06007ec606007e21e82400be4a7cac08c07409b40ebb0700cd10ebf2b400cd16fe06527ca0527ca2007ee80200ebdcb8'
    '0103bb007eb90200ba8000cd13c30d0a434f554e542041').ljust(510, b'\0') + b'\x55\xaa'
# 256 colours, a pattern, a key, text mode and "PICTURE DONE".
PICTURE = bytes.fromhex('b81300cd10b800a08ec031ffb900fa89f830e0aae2f9b400cd16b80300cd10ba2701b409cd21c3') + b'PICTURE DONE\r\n$'


def main():
    plain = build_dos_tool(name='msdos-run-sanitized', sanitized=True)

    def run(binary, *arguments, code=0):
        result = subprocess.run([str(binary), '--seconds', '25', *map(str, arguments)], capture_output=True, text=True, errors='replace',
                                timeout=100, cwd=ROOT)
        output = result.stdout + result.stderr
        assert result.returncode == code and 'Sanitizer' not in output and 'runtime error' not in output, f'{result.returncode}\n{output}'
        return output

    with tempfile.TemporaryDirectory() as folder, ThreadPoolExecutor() as pool:
        folder = Path(folder)

        def own(kind, sector=2):
            # `sector` is where the counter goes: 2, or one of a block a VHD does not have yet.
            place = folder / f'own-{kind}-{sector}'
            place.mkdir()
            disk, raw = place / f'c.{kind}', place / 'c.raw'
            at = (sector - 1) * 512
            code = COUNTER_BYTES.replace(b'\xb9\x02\x00', bytes([0xb9, 1, (sector - 1) // (16 * 63)]) if sector != 2 else b'\xb9\x02\x00')
            raw.write_bytes(code + bytes(8 * 1024 * 1024 - 512))
            if kind == 'vhd':
                msdos_images.pack(raw, disk)
            else:
                raw.rename(disk)

            def content(path=disk):
                return (msdos_images.unpack(path, place / 'c.raw') if kind == 'vhd' else path).read_bytes()

            def count(path=disk):
                return content(path)[at:at + 1]
            run(plain, '--boot', 'C', '--disk', disk, '--expect', 'COUNT A', '--type', 'xx', '--expect', 'COUNT C', '--save', 'one',
                '--type', 'xx', '--expect', 'COUNT E', '--load', 'one', '--expect', 'COUNT C')
            assert count() == b'C', 'the disk is not that of the state'
            assert count(place / f'{disk.name}.before-load') == b'E', 'the disk before the load is lost'
            state = place / 'states/one'
            run(plain, '--state', state, '--expect', 'COUNT C', '--type', 'x', '--expect', 'COUNT D')
            assert count() == b'D'
            before = content()

            def refused(reason, change):
                bad = place / 'states/bad'
                shutil.rmtree(bad, ignore_errors=True)
                shutil.copytree(state, bad)
                change(bad)
                output = run(plain, '--boot', 'C', '--disk', disk, '--expect', 'COUNT A', '--load', 'bad', code=4)
                assert reason in output, output
                after = content()
                assert after[:at] + after[at + 512:] == before[:at] + before[at + 512:] and count() == b'!', f'{reason}: the disk changed'
            refused('another version', lambda bad: (bad / 'state.txt').write_text((bad / 'state.txt').read_text().replace('engine=dos-', 'engine=x')))
            refused('not complete', lambda bad: (bad / f'disk-C.{kind}').unlink())
            refused('damaged', lambda bad: (bad / 'machine.state').write_bytes((bad / 'machine.state').read_bytes()[:-1000]))
            with disk.open('rb') as holder:
                fcntl.flock(holder, fcntl.LOCK_EX)
                assert 'in use by another machine' in run(plain, '--state', state, code=3)

        jobs = {name: pool.submit(own, *arguments) for name, arguments in
                {'raw': ('img',), 'vhd': ('vhd',), 'new block': ('vhd', 5 * 16 * 63 + 1)}.items()}
        if all((msdos_images.FOLDER / f'disk{number}.img').is_file() for number in (1, 2)):
            binary = build_dos_tool()
            master = msdos_images.installed(folder / 'master', {'PIC.COM': PICTURE})

            def place(name):
                (folder / name / 'share').mkdir(parents=True)
                disk = folder / name / 'c.vhd'
                if subprocess.run(['cp', '-c', master, disk], capture_output=True).returncode:
                    subprocess.run(['cp', master, disk], check=True)
                return disk

            def work(core):
                disk = place(core)
                run(binary, '--boot', 'C', '--disk', disk, '--option', f'cpu_core={core}', '--expect', PROMPT,
                    '--type', 'cls{ENTER}echo kept>c:\\kept.txt{ENTER}echo half a li', '--wait', '400', '--save', 'line',
                    '--type', '{ESC}del c:\\kept.txt{ENTER}md c:\\later{ENTER}cls{ENTER}', '--wait', '400', '--load', 'line',
                    '--type', 'ne{ENTER}', '--expect', 'half a line', '--type', 'cls{ENTER}type c:\\kept.txt{ENTER}', '--expect', 'kept',
                    '--type', 'edit c:\\new.txt{ENTER}', '--expect', 'new.txt', '--type', 'typed before', '--wait', '300', '--save', 'edit',
                    '--type', '{ALT-F}xn', '--wait', '500', '--load', 'edit', '--type', ' and after{ALT-F}s', '--wait', '500',
                    '--type', '{ALT-F}x', '--wait', '500', '--type', 'cls{ENTER}pic{ENTER}', '--wait', '500', '--save', 'picture',
                    '--type', ' ', '--expect', 'PICTURE DONE', '--load', 'picture', '--wait', '300', '--type', ' ', '--expect', 'PICTURE DONE',
                    '--type', 'cls{ENTER}chkdsk c:{ENTER}', '--expect', 'bytes free', '--screen', 'check',
                    '--type', 'cls{ENTER}shutdown s{ENTER}', '--finish')
                volume = msdos_images.volume(msdos_images.unpack(disk))
                text = msdos_images.mtools('mcopy', '-n', '-i', volume, '::/NEW.TXT', '-')
                assert text.strip() == b'typed before and after', text
                assert b'later' not in msdos_images.mtools('mdir', '-b', '-i', volume, '::/').lower()
                output = run(binary, '--state', folder / core / 'states/line', '--wait', '300', '--type', 'ne two{ENTER}', '--expect', 'half a line two')
                assert 'state loaded' in output

            def share():
                disk = place('share')
                shared = folder / 'share/share'
                (shared / 'long name one.txt').write_text('one\r\n')
                (shared / 'pages.txt').write_text(''.join(f'line {i}\r\n' for i in range(200)), newline='')
                # MORE stands at its first page with the file open; TYPE
                # through the pipe has read it. The alias of the state must
                # hold although a name before it has come.
                arguments = ['--expect', PROMPT, '--type', 'cls{ENTER}dir h:{ENTER}more < h:\\pages.txt{ENTER}', '--expect', 'More', '--save', 'more']
                run(binary, '--boot', 'C', '--disk', disk, '--share', shared, *arguments)
                (shared / 'long name 0.txt').write_text('zero\r\n')
                run(binary, '--state', folder / 'share/states/more', '--wait', '300', '--type', '       ', '--wait', '1500', '--type', 'cls{ENTER}type h:\\longna~1.txt{ENTER}',
                    '--expect', 'one', '--type', 'echo new>h:\\new.txt{ENTER}', '--wait', '500')
                assert (shared / 'NEW.TXT').read_text().strip() == 'new'

            jobs.update({core: pool.submit(work, core) for core in ('dynamic', 'normal')})
            jobs['share'] = pool.submit(share)
        for name, job in jobs.items():
            try:
                job.result()
            except AssertionError as error:
                raise AssertionError(f'{name}: {error}') from None
    print('MSDOS STATES PASS' + ('' if len(jobs) > 3 else ' (without MS-DOS: no installation disks)'))


if __name__ == '__main__':
    main()
