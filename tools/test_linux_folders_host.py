#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Where the Linux app puts crash reports and print jobs.

Started from the desktop, the app got no folder on its command line and wrote
both below "build" in the folder it was started from: the report of "Write
crash report" was not in ~/.local/state/neo98/crash-reports, where the README
and the issue form look for it. The print jobs belong beside drive C:.

    build/analysis-venv/bin/python tools/test_linux_folders_host.py [--no-build] [--binary HOST]
"""
from __future__ import annotations
if __name__ == '__main__':
    import shutil as _shutil, sys as _sys
    if not _sys.platform.startswith('linux'):
        print('SKIP: tests the folders of the Linux app')  # Linux only; skipped elsewhere
        _sys.exit(77)
    if not _shutil.which('i686-w64-mingw32-gcc'):  # the fixture is built with it; docs/BUILDING.md
        print('SKIP: needs i686-w64-mingw32-gcc')
        _sys.exit(77)

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import neo  # noqa: E402
from native_app import ROOT, build_host  # noqa: E402
import plain_fixture  # noqa: E402


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--no-build', action='store_true')
    parser.add_argument('--binary', type=Path)
    args = parser.parse_args()
    out = neo.output_directory('linux-folders-host')
    shutil.rmtree(out, ignore_errors=True)
    start, home = out / 'start', out / 'home'
    start.mkdir(parents=True)
    home.mkdir()
    binary = (args.binary or (ROOT / 'build/native-app/neo98-host' if args.no_build
                              else build_host(name='neo98-host-vulkan', vulkan=True))).resolve()
    drive = plain_fixture.drive_for(out)
    plain_fixture.build('linux_folders_fixture.c', drive / 'PRINT.EXE', ('kernel32', 'user32'))
    env = dict(os.environ, HOME=str(home), SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', NEO98_HOST_DEADLINE='60',
               NEO98_HOST_INPUT='0:wait=|Printed;1:menu=report;3:menu=quit')
    for name in ('XDG_STATE_HOME', 'XDG_CONFIG_HOME', 'NEO98_LOG_DIR', 'NEO98_SETTINGS_DIR', 'NEO98_SETTINGS_FILE'):
        env.pop(name, None)
    with (out / 'log.txt').open('wb') as log:
        subprocess.run([str(binary), '-', 'C:\\WINDOWS\\FONTS\\VGAFIX.FON', '--exe', r'C:\PRINT.EXE', '--quiet', '--offline',
                        '--system-tree', str(drive), '--drive-c', str(drive), '--registry', str(out / 'c.registry')],
                       cwd=start, env=env, stdout=log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, timeout=120)
    reports = list((home / '.local/state/neo98/crash-reports').glob('*-host-request/report.md'))
    jobs = [path.read_bytes() for path in Path(f'{drive}.print-output').glob('lpt1-job*')]
    left = sorted(str(path.relative_to(start)) for path in start.rglob('*'))
    failures = []
    if len(reports) != 1 or not reports[0].stat().st_size:
        failures.append(f'crash reports in ~/.local/state/neo98: {reports}')
    if jobs != [b'printed\r\n']:
        failures.append(f'print jobs beside drive C:: {jobs}')
    if left:
        failures.append(f'files in the folder the app was started from: {left}')
    for failure in failures:
        print('FAIL', failure)
    print(f'LINUX FOLDERS {"FAIL" if failures else "PASS"}: crash report beside the log, print job beside drive C:')
    return 1 if failures else 0


if __name__ == '__main__':
    raise SystemExit(main())
