#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Selector 0040h is the BIOS data in protected mode, as in Windows.

DOS/4GW answers INT 21h AH=2Ch from the timer ticks at 0040h:006Ch. The host
had its own stack at that selector: the time stood still, and SETUP.EXE of
Warcraft II, which waits for the seconds to change, never started.

tools/dos_dpmi_bios_fixture.s runs in the core alone (the probe of
tools/test_dosbox_pure_core.py).

    build/analysis-venv/bin/python tools/test_dos_dpmi_bios_native.py
"""
from __future__ import annotations

import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'tools'))
import neo  # noqa: E402
from test_dosbox_pure_core import build_probe  # noqa: E402

MEANINGS = {42: 'the ticks went on at 0040h and ES stayed', 1: 'no DPMI host', 2: 'no memory for the host',
            3: 'the switch to protected mode failed', 0x50: 'the ticks at 0040h stood still',
            0x51: 'ES was lost in an interrupt'}


def main():
    out = ROOT / 'build/dos-dpmi-bios'
    drive = out / 'drive-c'
    drive.mkdir(parents=True, exist_ok=True)
    env = neo.tool_environment()
    subprocess.run(['clang', '--target=i386-unknown-linux-gnu', '-c', str(ROOT / 'tools/dos_dpmi_bios_fixture.s'),
                    '-o', str(out / 'fixture.o')], env=env, check=True)
    subprocess.run(['ld.lld', '-m', 'elf_i386', '--image-base=0', '-Ttext=0', '--entry=start', '--oformat=binary',
                    '-o', str(out / 'fixture.bin'), str(out / 'fixture.o')], env=env, check=True)
    (drive / 'DPMIBIOS.COM').write_bytes((out / 'fixture.bin').read_bytes()[0x100:])
    (ROOT / 'build/native-app').mkdir(parents=True, exist_ok=True)
    binary, _ = build_probe(ROOT / 'build/native-app')
    result = subprocess.run([str(binary), '--drive', f'C={drive}', '--command', 'DPMIBIOS.COM', '--seconds', '20'],
                            capture_output=True, text=True, timeout=120, cwd=ROOT)
    (out / 'probe.log').write_text(result.stdout + result.stderr)
    run = re.search(r'^DOSBOX PROBE first .* finished=(\d) exit=(\d+) crashed=(\d)', result.stdout, re.M)
    if not run:
        print(f'DOS DPMI BIOS FAIL: no run reported (probe exit {result.returncode}, see {out})')
        return 1
    finished, code, crashed = run[1] == '1', int(run[2]), run[3] == '1'
    passed = finished and not crashed and code == 42
    print(f'DOS DPMI BIOS {"PASS" if passed else "FAIL"}: finished={int(finished)} crashed={int(crashed)} '
          + MEANINGS.get(code, f'exit code {code}'))
    return 0 if passed else 1


if __name__ == '__main__':
    sys.exit(main())
