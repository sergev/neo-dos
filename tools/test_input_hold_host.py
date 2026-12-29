#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A click nobody takes does not hold back the input behind it.

USER routes a button or key only when the one before it has been read
(User::HardwareInputUnread). A thread that has seen the press and waits for new
input, or that Close Program holds, does not read it: every later click and key
of the process then waited for ever, and the desktop stood still.

    python3 tools/test_input_hold_host.py [--host PROGRAM] [--drive FOLDER]
"""
from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import neo  # noqa: E402
import win98_c  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
IMPORTS = {'KERNEL32': {'ExitProcess': 4, 'GetCommandLineA': 0, 'GetModuleHandleA': 4, 'Sleep': 4},
           'USER32': {'RegisterClassA': 4, 'DefWindowProcA': 16, 'DispatchMessageA': 4, 'CreateWindowExA': 48,
                      'PeekMessageA': 20, 'WaitMessage': 0, 'SetCapture': 4}}
CLOSE_PROGRAM = ['3:menu=ctrl-alt-delete', '4:wait=|Close Program', '5:click=261,254@#32770|Close Program']
STEPS = {
    'wait': ['0:wait=InputHold', '1:down=150,120', '3:up=150,120', '5:click=150,120'],
    # Enter, typed before Ctrl+Alt+Del, is not for End Task.
    'sleep': ['0:wait=InputHold', '1:click=150,120', '2:key=13', *CLOSE_PROGRAM],
    'mouse': ['0:wait=InputHold', '1:click=150,120', *CLOSE_PROGRAM],
}


def build_fixture(out):
    env, libs = neo.tool_environment(), []

    def run(*args):
        subprocess.run(list(map(str, args)), env=env, check=True)
    for dll, entries in IMPORTS.items():
        definition, lib = out / f'{dll}.def', out / f'{dll}.lib'
        definition.write_text(f'LIBRARY {dll}.DLL\nEXPORTS\n' + ''.join(f'{n}@{b}\n' for n, b in entries.items()))
        run('llvm-dlltool', '-m', 'i386', '-k', '-d', definition, '-l', lib)
        libs.append(lib)
    obj, exe = out / 'fixture.obj', out / 'HOLD.EXE'
    run('clang', '--target=i686-pc-windows-msvc', '-O1', '-ffreestanding', '-fno-builtin', '-fno-stack-protector',
        '-c', ROOT / 'tools/input_hold_fixture.c', '-o', obj)
    run('lld-link', '/entry:mainCRTStartup', '/subsystem:windows', '/timestamp:0', '/nodefaultlib', '/machine:x86',
        f'/out:{exe}', obj, *libs)
    return exe


def play(host, drive, exe, out, mode):
    run = out / mode
    run.mkdir()
    subprocess.run([*(['/bin/cp', '-c'] if sys.platform == 'darwin' else ['cp', '--reflink=auto']), '-R', str(drive), str(run / 'c')], check=True)
    if win98_c.journal(drive).is_file():
        shutil.copyfile(win98_c.journal(drive), run / 'c.registry')
    shutil.copyfile(exe, run / 'c/HOLD.EXE')
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', NEO98_HOST_SCREEN='1280x960',
               NEO98_HOST_DEADLINE='12', NEO98_HOST_INPUT=';'.join(STEPS[mode]), NEO98_SETTINGS_DIR=str(run / 'settings'),
               NEO98_LOG_DIR=str(run / 'logs'))
    result = subprocess.run([str(host), '-', 'C:\\WINDOWS\\FONTS\\VGAFIX.FON', '--system-tree', str(run / 'c'), '--drive-c',
                             str(run / 'c'), '--offline', '--no-microphone', '--quiet', '--exe', 'C:\\HOLD.EXE', '--command',
                             f'C:\\HOLD.EXE {mode}'], cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace', timeout=60)
    (run / 'log').write_text(result.stdout)
    shutil.rmtree(run / 'c')
    (run / 'c.registry').unlink(missing_ok=True)
    return result.stdout


def cancelled(log):
    """The box goes with the click on Cancel, not before it and not with the shutdown."""
    before, _, after = log.partition('HOST input click 500,414')
    return 'modal dialog end' not in before and 'modal dialog end' in after.split('HOST deadline')[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--host', type=Path, default=ROOT / 'build/native-app/neo98-host')
    parser.add_argument('--drive', type=Path, help='an installed drive C:, copied for the test')
    args = parser.parse_args()
    drive = args.drive or win98_c.use_pristine()
    out = neo.output_directory('input-hold-host')
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    exe = build_fixture(out)
    with ThreadPoolExecutor() as pool:
        logs = dict(zip(STEPS, pool.map(lambda mode: play(args.host, drive, exe, out, mode), STEPS)))
    checks = {
        'the release ends WaitMessage behind a press that was only looked at': 'HOST exited code=0' in logs['wait'],
        'Close Program opens': 'modal dialog begin' in logs['sleep'],
        'Close Program answers while a program does not read its click': cancelled(logs['sleep']),
        'Close Program answers while such a program holds the mouse': cancelled(logs['mouse']),
    }
    for name, passed in checks.items():
        print('ok  ' if passed else 'FAIL', name)
    print(f'{sum(checks.values())}/{len(checks)} checks pass; logs in {out}')
    return 0 if all(checks.values()) else 1


if __name__ == '__main__':
    sys.exit(main())
