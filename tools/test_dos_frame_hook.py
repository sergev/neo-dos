#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The host looks at the DOS machine only while its thread stands.

Between two frames the host types pasted text into the BIOS keyboard buffer
and reads the text screen (DBP_Neo98FrameHook, tools/build_dosbox_pure.py).
It did so while the machine ran, through the TLB the machine was rebuilding:
"No byte handler for read from 1048" (418h, the keyboard flags) ended a DOS
program after some minutes.

The program here (tools/dos_paging_fixture.asm) rebuilds the TLB and reads the BIOS
data without end for some seconds, a paste waits for room in the keyboard buffer, and
NEO98_DOS_FRAME_HOOKS repeats the look of the host, so the two meet within a second.

    python3 tools/test_dos_frame_hook.py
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
from native_app import build_dos_tool    # noqa: E402


def main():
    if not shutil.which('nasm'):
        print('SKIP: needs nasm')
        return 77
    binary = build_dos_tool()
    with tempfile.TemporaryDirectory() as folder, ThreadPoolExecutor() as pool:
        disk = msdos_images.program_disk(Path(folder) / 'paging.img', msdos_images.nasm('dos_paging_fixture.asm', folder), folder)

        def run(core):
            result = subprocess.run([str(binary), '--boot', 'A', '--floppy-read-only', str(disk), '--option', f'cpu_core={core}', '--seconds', '60',
                                     '--paste', 'more keys than the BIOS buffer holds', '--expect', 'EXIT 2A'], capture_output=True, text=True, timeout=100, cwd=ROOT,
                                    env={**os.environ, 'NEO98_DOS_FRAME_HOOKS': '200000'})
            assert result.returncode == 0, f'{core}:\n{result.stdout}{result.stderr}'
        for job in [pool.submit(run, core) for core in ('dynamic', 'normal')]:
            job.result()
    print('DOS FRAME HOOK PASS')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
