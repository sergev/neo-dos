#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Launch child processes with OEM paths, preserving the caller's inputs and mode."""
import argparse
from pathlib import Path
import shutil
import tempfile

from ui_clipboard_test_support import ROOT, fixture, host, machine, serial
import neo
import win98_c

IMPORTS = {'CreateProcessA': 40, 'WaitForSingleObject': 8, 'SetCurrentDirectoryA': 4, 'GetCurrentDirectoryA': 8,
           'GetModuleFileNameA': 12, 'CreateFileA': 28, 'SetFilePointer': 16, 'WriteFile': 20, 'CloseHandle': 4,
           'GetLastError': 0, 'ExitProcess': 4, 'SetFileApisToOEM': 0, 'SetFileApisToANSI': 0,
           'AreFileApisANSI': 0, 'GetCommandLineA': 0, 'WinExec': 8, 'LoadModule': 8}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--no-build', action='store_true')
    if not parser.parse_args().no_build:
        from native_app import build_host
        build_host()
    with serial(), tempfile.TemporaryDirectory(dir=neo.output_directory('process-oem')) as work:
        out = Path(work)
        exe = fixture(out / 'fixture', ROOT / 'tools/process_oem_fixture.c', {'KERNEL32': IMPORTS})
        media = out / 'e'
        media.mkdir()
        shutil.copyfile(exe, media / 'PARENT.EXE')
        # No CHILD.EXE next to the parent: LoadModule must resolve the bare
        # name against the current directory, not the executable directory.
        for name in ('CAF\xc9 DIR', '\xa3', '\xfa'):
            (media / name).mkdir()
            shutil.copyfile(exe, media / name / 'CHILD.EXE')
        with machine(out) as drive:
            host(out, drive, r'E:\PARENT.EXE', extra=('--offline', '--drive-readonly', 'E=' + str(media)))
            written = win98_c.path(r'C:\OEMCHILD.TXT', drive)
            got = written.read_text(encoding='cp1252').splitlines() if written else []
    folder = 'E:\\CAF\xc9 DIR'
    image = f'"{folder}\\CHILD.EXE"'
    commands = ['arg \xc9', image + ' retry \xc9', image, image + ' legacy \xc9']
    passed = (got[-1:] == ['OK'] and [line.upper() for line in got[:-1:2]] == [folder] * 4
              and got[1:-1:2] == commands)
    print(f'OEM process host: {"PASS" if passed else "FAIL"} {got} (!nnn: fixture error)')
    return 0 if passed else 1


if __name__ == '__main__':
    raise SystemExit(main())
