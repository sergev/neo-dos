# SPDX-License-Identifier: GPL-2.0-or-later
"""The programs of the CMake build for the tests, and where the tests work."""
import fcntl
import os
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
# Test results go here: a second checkout keeps its own with NEODOS_OUTPUT_DIR.
OUT = Path(os.environ.get("NEODOS_OUTPUT_DIR") or BUILD)


def output_directory(name):
    """A build directory that belongs to this working tree.

    build/ in a worktree may carry links into the main build. Test output must
    not be shared: two working trees that check at the same time overwrite each
    other. A link that leaves this tree is therefore replaced by a directory.
    """
    directory = OUT / name
    if directory.is_symlink():
        target = directory.resolve()
        if ROOT not in target.parents and target != ROOT:
            directory.unlink()
    directory.mkdir(parents=True, exist_ok=True)
    return directory


def build(target):
    """Builds a target of CMakeLists.txt. With NEODOS_NO_BUILD it is taken as
    built: tests/test_public.py builds everything once before it starts the tests.
    One build at a time, because two in the same folder disturb each other."""
    if os.environ.get("NEODOS_NO_BUILD"):
        return
    BUILD.mkdir(exist_ok=True)
    with (BUILD / ".lock").open("w") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        if not (BUILD / "CMakeCache.txt").is_file():
            generator = ["-G", "Ninja"] if shutil.which("ninja") else []
            subprocess.run(["cmake", "-S", str(ROOT), "-B", str(BUILD), *generator], check=True)
        jobs = str(os.cpu_count() or 4)
        subprocess.run(["cmake", "--build", str(BUILD), "--parallel", jobs, "--target", target], check=True)


def program(name):
    """build/<name>, or one of build/tests, up to date."""
    build(name)
    for path in (BUILD / name, BUILD / "tests" / name):
        if path.is_file():
            return path
    raise RuntimeError(f"{name} is not built")
