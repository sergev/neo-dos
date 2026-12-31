#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The pacer of a DOS machine's sound never cracks (tools/test_dos_sound_pacer.cpp),
under ASan/UBSan."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_env  # noqa: E402

subprocess.run([str(build_env.program('test-dos-sound-pacer'))], check=True, stdin=subprocess.DEVNULL)
