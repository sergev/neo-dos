# SPDX-License-Identifier: GPL-2.0-or-later
"""Where the build and the tests work, and the compiler they use."""
import os
from pathlib import Path
import shutil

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


def tool_environment():
    env = os.environ.copy()
    # Tests and tools play no sound; the user hears only neo-dos.
    env.setdefault("SDL_AUDIODRIVER", "dummy")
    candidates = []
    if env.get("NEODOS_LLVM_BIN"):
        candidates.append(env["NEODOS_LLVM_BIN"])
    local_llvm = BUILD / 'toolchain/usr/lib/llvm-18/bin'
    if local_llvm.is_dir():
        candidates.append(str(local_llvm))
    candidates += ["/opt/homebrew/opt/llvm/bin", "/opt/homebrew/opt/lld/bin",
                   "/usr/local/opt/llvm/bin", "/usr/local/opt/lld/bin"]
    # Repeated calls give the same PATH, so that native objects are reused.
    env["PATH"] = os.pathsep.join(dict.fromkeys(
        candidates + env.get("PATH", "").split(os.pathsep)))
    for tool in ["git", "make", "clang", "clang++", "ld.lld", "llvm-ar",
                 "llvm-objcopy", "llvm-objdump", "llvm-cxxfilt"]:
        if not shutil.which(tool, path=env["PATH"]):
            raise RuntimeError(f"Missing {tool}. On Linux install clang, llvm and lld, or set NEODOS_LLVM_BIN. On macOS: brew install llvm lld")
    return env
