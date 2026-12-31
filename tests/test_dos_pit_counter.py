#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Timer 0's counter goes round together with its interrupt, and the interrupt
comes when the program lets it.

A program that keeps the time by the interrupts plus the counter (DJGPP's
uclock, HOLLER's fast timer) saw it go back by a whole period, two ways:
- DOSBox works the counter out from the time and raises the interrupt by an
  event. A read of the counter inside a block of the dynamic core found the
  period over while the event still waited for the end of the block: the
  counter round, nothing requested (x86 hosts).
- The dynamic recompiler of the other hosts (Apple silicon) did not take an
  interrupt that waited when STI or POPF turned interrupts on again, until
  the block chain ran out of cycles: the interrupt still requested when the
  counter was past half its period, where the program takes the request for
  one of the period to come.
HOLLER's wait for the retrace, timed that way, ended at once; after nine such
waits in a row it took the VGA for one without the bit and ran eight times too
fast, and its music by the timer stumbled.

tests/guest/dos_pit_counter_fixture.asm runs without MS-DOS (tests/guest/dos_program_loader.asm) on
the dynamic core, timer 0 at 291 Hz, and reads that time for 600 periods.

    python3 tests/test_dos_pit_counter.py
"""
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
from build_env import program    # noqa: E402
import msdos_images    # noqa: E402

MEANINGS = {0x2a: 'the time went on for 600 periods without going back',
            0x50: 'the time went back by a period: the counter went round apart from its interrupt',
            0x51: 'no interrupt of timer 0 came'}


def main():
    if not shutil.which('nasm'):
        print('SKIP: needs nasm')
        return 77
    with tempfile.TemporaryDirectory() as folder:
        disk = msdos_images.program_disk(Path(folder) / 'pit.img', msdos_images.nasm('dos_pit_counter_fixture.asm', folder), folder)
        result = subprocess.run([str(program('neo-test')), '--boot', 'A', '--floppy-read-only', str(disk), '--option', 'cpu_core=dynamic',
                                 '--expect', 'EXIT ', '--wait', '200', '--screen', 'end'], capture_output=True, text=True, timeout=100, cwd=ROOT)
    code = re.search(r'EXIT ([0-9A-F]{2})', result.stdout)
    code = int(code[1], 16) if code else None
    print(MEANINGS.get(code, result.stdout + result.stderr))
    print('DOS PIT COUNTER ' + ('PASS' if code == 0x2a and not result.returncode else 'FAIL'))
    return 0 if code == 0x2a and not result.returncode else 1


if __name__ == '__main__':
    sys.exit(main())
