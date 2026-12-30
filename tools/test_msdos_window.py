#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The window of MS-DOS, tools/neo_dos.cpp, without a screen.

The steps of a script go through the events of SDL, as those of a person do
(NEODOS_SCRIPT). First the boot sector of tools/test_msdos_boot.py: a key,
a restart of the machine, a key, and the window ends when the machine is
switched off. A state saved and loaded from the menu. With the installation disks also MS-DOS itself: typing with
Shift, a paste and a copy of the screen, a dropped and an ejected disk, the
mouse in a program that shows where it is, a reset, and the end by closing.

    python3 tools/test_msdos_window.py
"""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import msdos_images    # noqa: E402
from native_app import build_dos_host    # noqa: E402
from test_msdos_boot import HELLO, floppy    # noqa: E402
from test_msdos_states import COUNTER_BYTES    # noqa: E402

# Numbers of SDL_Scancode (USB usages) and of MsdosMenu::Action.
KEYS = {**{chr(97 + i): 4 + i for i in range(26)}, **{str(i): 29 + i for i in range(1, 10)}, '0': 39,
        '\n': 40, ' ': 44, '\\': 49, '.': 55, '-': 45}
SHIFTED = {':': 51, '>': 55, '*': 37}
LEFT_SHIFT, LEFT_CONTROL, LEFT_ALT = 225, 224, 226
EJECT_FLOPPY, PASTE, COPY, RESTART, SAVE_STATE, LOAD_STATE = 3, 6, 7, 9, 14, 15
# A program that prints the mouse's place each time it changes: INT 33h
# AX=0, then AX=3 in a loop; "X" and "Y" in hex; ends with a key.
MOUSE = '''\
        org 100h
        xor ax,ax
        int 33h
        mov ax,4
        mov cx,100
        mov dx,100
        int 33h
        mov dx,ready
        mov ah,9
        int 21h
next:   mov ah,1
        int 16h
        jnz done
        mov ax,3
        int 33h
        cmp cx,120
        jb next
        cmp dx,110
        jb next
        test bx,1
        jz next
        mov dx,seen
        mov ah,9
        int 21h
done:   ret
ready:  db 'MOUSE READY',13,10,'$'
seen:   db 'MOVED AND PRESSED',13,10,'$'
'''
MOUSE_COM = bytes.fromhex(
    '31c0cd33b80400b96400ba6400cd33ba3901b409cd21b401cd16751cb80300cd3383f97872f083fa6e72ebf7c3010074e5ba4701b409'
    'cd21c34d4f5553452052454144590d0a244d4f56454420414e4420505245535345440d0a24')


def typed(text):
    steps = []
    for character in text:
        shift = character in SHIFTED or character.isupper()
        code = SHIFTED.get(character) or KEYS[character.lower()]
        steps += ([f'down {LEFT_SHIFT}'] if shift else []) + [f'down {code}', f'up {code}'] + ([f'up {LEFT_SHIFT}'] if shift else [])
    return steps


def main():
    host = build_dos_host(sanitized=True)

    environment = {**os.environ, 'SDL_VIDEODRIVER': 'dummy', 'SDL_AUDIODRIVER': 'dummy'}
    if sys.platform == 'darwin':
        # Homebrew's SDL2 opens SDL3 beside itself; under the sanitizer the
        # call comes from the sanitizer's library, and SDL would stop with a
        # dialog nobody answers.
        library = subprocess.check_output(['sdl2-config', '--libs'], text=True).split()[0][2:]
        environment['DYLD_LIBRARY_PATH'] = str((Path(library) / 'libSDL3.dylib').resolve().parent)

    def run(folder, name, steps, *arguments, code=0):
        script = folder / f'{name}.txt'
        script.write_text('\n'.join(steps) + '\n')
        result = subprocess.run([str(host), '--verbose', *map(str, arguments)], capture_output=True, text=True, timeout=60, cwd=ROOT,
                                env={**environment, 'NEODOS_SCRIPT': str(script)})
        output = result.stdout + result.stderr
        assert result.returncode == code and 'Sanitizer' not in output and 'runtime error' not in output, f'{name}: {result.returncode}\n{output}'
        return output

    with tempfile.TemporaryDirectory() as folder, ThreadPoolExecutor() as pool:
        folder = Path(folder)
        environment['HOME'] = str(folder)  # drive H:, not the folder of the person
        environment['NEODOS_HOME'] = str(folder / 'app')  # nor the installed disk
        person = folder / 'person'  # without NEODOS_HOME the disk is ~/.msdos/c.vhd
        (person / '.msdos').mkdir(parents=True)
        (person / '.msdos/c.vhd').touch()
        result = subprocess.run([str(host), '--setup', 'any.iso'], capture_output=True, text=True, timeout=60,
                                env={**{key: value for key, value in environment.items() if key != 'NEODOS_HOME'}, 'HOME': str(person)})
        assert result.returncode == 1 and f'installed already, in {person}/.msdos/c.vhd' in result.stderr, result.stderr
        disk = floppy(folder / 'own.img')
        space = typed(' ')
        jobs = [pool.submit(run, folder, 'own', [f'expect {HELLO}', *space, 'wait 1000', f'expect {HELLO}', *space, 'wait 20000'],
                            '--floppy', disk)]
        (folder / 'hard').mkdir()
        hard = folder / 'hard/c.vhd'
        raw = folder / 'hard/c.raw'
        raw.write_bytes(COUNTER_BYTES + bytes(4 * 1024 * 1024 - 512))
        msdos_images.pack(raw, hard)
        jobs.append(pool.submit(run, folder, 'states', [
            'expect COUNT A', *space, 'expect COUNT B', f'do {SAVE_STATE}', *space, 'expect COUNT C', f'do {LOAD_STATE}', 'wait 300',
            'expect COUNT B', *space, 'wait 200', 'expect COUNT C', 'quit', 'wait 20000'], '--disk', hard))
        output = run(folder, 'missing', [], '--floppy', folder / 'none.img', code=1)
        assert 'cannot be opened' in output, output
        dos = all((msdos_images.FOLDER / f'disk{number}.img').is_file() for number in (1, 2))
        if dos:
            first, second = msdos_images.disks()
            files = msdos_images.package(first, 1)
            start, other = folder / 'start.img', folder / 'other.img'
            shutil.copyfile(first, start)
            shutil.copyfile(second, other)
            msdos_images.mtools('mdel', '-i', start, '::' + msdos_images.PACKAGES[1])
            for name, data in {'CONFIG.SYS': b'DEVICE=HIMEM.SYS\r\nFILES=30\r\n', 'MOUSE.COM': MOUSE_COM,
                               'AUTOEXEC.BAT': b'@ECHO OFF\r\nCTMOUSE\r\nECHO DOS READY\r\n',
                               'SHUTDOWN.COM': files['SHUTDOWN.COM']}.items():
                msdos_images.mtools('mcopy', '-o', '-i', start, '-', '::' + name, data=data)
            jobs.append(pool.submit(run, folder, 'dos', [
                'expect DOS READY', *typed('echo Shift: Ab*>a:\\KEYS.TXT\n'), 'wait 500',
                'clipboard echo pasted é >a:\\paste.txt', f'do {PASTE}', 'wait 1500',
                *typed('cls\ntype keys.txt\n'), 'expect Shift: Ab*', f'do {COPY}', 'clipboard-has Shift: Ab*',
                f'drop {other}', 'wait 2500', *typed('dir a:\n'), 'expect DOS71_2S PAK',
                f'do {EJECT_FLOPPY}', 'wait 300', f'drop {start}', 'wait 2500',
                *typed('cls\nmouse\n'), 'expect MOUSE READY', 'click', *['move 40 40'] * 6, 'click', 'expect MOVED AND PRESSED',
                f'down {LEFT_CONTROL}', f'down {LEFT_ALT}', f'up {LEFT_ALT}', f'up {LEFT_CONTROL}',
                *typed('cls\n'), f'do {RESTART}', 'wait 800', 'expect DOS READY', 'quit', 'wait 20000'], '--floppy', start))
        for job in jobs:
            job.result()
        assert (folder / 'hard/c.vhd.before-load').exists() and msdos_images.unpack(hard).read_bytes()[512:513] == b'C'
        if dos:
            assert msdos_images.read(start, 'KEYS.TXT').strip() == b'Shift: Ab*'
            assert msdos_images.read(start, 'PASTE.TXT').strip() == 'pasted é'.encode('cp437')
    print('MSDOS WINDOW PASS' + ('' if dos else ' (without MS-DOS: no installation disks)'))


if __name__ == '__main__':
    main()
