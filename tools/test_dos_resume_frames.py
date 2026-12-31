#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Native DOS continuation validation, including a damaged later frame.

Compiles the actual frame reader with upstream DOSBox archive readers and
writers under ASan/UBSan. No drive image or running game is needed.

    python3 tools/test_dos_resume_frames.py
"""
from pathlib import Path
import os
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import build_env


def main():
    binary = build_env.program('test-dos-resume-frames')
    return subprocess.run([str(binary)], check=False,
                          env=dict(os.environ, ASAN_OPTIONS='halt_on_error=1',
                                   UBSAN_OPTIONS='halt_on_error=1')).returncode


if __name__ == '__main__':
    sys.exit(main())
