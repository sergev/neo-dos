#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Real DOS speaker audio after 1.8 s without a consumer, under ASan/UBSan."""
import subprocess
from pathlib import Path
import sys
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
import build_env
import msdos_images
import shutil
if not shutil.which('nasm'):
    print('SKIP: needs nasm')
    raise SystemExit(77)
out = ROOT / 'build/dos-audio-latency'
out.mkdir(parents=True, exist_ok=True)
# Speaker on, wait for Enter, speaker off, wait again (keep producing silence).
TONE = bytes.fromhex('b0b6e643b8a904e64288e0e642e4610c03e661b400cd16e46124fce661b400cd16b8004ccd21')
disk = msdos_images.program_disk(out / 'tone.img', TONE, out)
binary = build_env.program('test-dos-audio-latency')
result = subprocess.run([str(binary), str(disk)], capture_output=True, text=True, timeout=30)
(out / 'native.log').write_text(result.stdout + result.stderr)
print(result.stdout)
if result.returncode:
    print(result.stderr[-6000:])
raise SystemExit(result.returncode)
