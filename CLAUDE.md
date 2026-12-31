# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

Neo-DOS runs the unofficial MS-DOS 7.1 in a window on Apple Silicon Macs and x64 Linux. The kernel, `COMMAND.COM`, the drivers and all programs are original code from its installation CD, which the setup downloads or the user gives; a patched DOSBox Pure provides the PC. "Guest" means MS-DOS and its programs, "host" means the Mac or Linux side.

The project grew out of Neo98, which runs Windows 98 programs; that part has been removed.

Read `docs/Architecture.md` for the overview, `docs/Manual.md` for what the program does, `docs/Installation.md` for the installation, `docs/Network.md` for the network and `docs/Building.md` for the build and test reference. Update them when behavior changes.

## Commands

The `Makefile` is the entry point; behind it everything is built by CMake, from `CMakeLists.txt` and `cmake/`. Python is only for the tests and the release check, without any package; the tests get their programs from CMake through `tests/build_env.py`.

```sh
make                                                # build/neo-dos and the app: build/Neo-DOS.app (Linux: build/Neo-DOS.AppDir and a .tar.gz)
make pkg                                            # macOS: also build/Neo-DOS.pkg, which installs the app into /Applications
make appimage                                       # Linux: also the AppImage
cmake --build build                                 # only build/neo-dos, after the first make
make run                                            # build and start build/neo-dos
build/neo-dos                                       # start it, the first time install it; options in docs/Manual.md
build/neo-dos --install                             # only install MS-DOS 7.1 into ~/.msdos/c.vhd; takes an own image as argument

make test                                           # every test, four at a time, with tests/test_public.py; what CI runs
python3 tests/test_public.py --only msdos           # those with this in their name
python3 tests/test_X.py                             # one test directly
python3 tools/check_release.py                      # release check of every tracked file
git config core.hooksPath .githooks                 # once per checkout: release check of staged files on commit
```

- On Linux set `NEODOS_LLVM_BIN=/usr/lib/llvm-18/bin`. The first build downloads the pinned DOSBox Pure and SDL 2, and on Linux libdecor (`cmake/Dependencies.cmake`), into `downloads`.
- `neo-dos` writes to the installed disk. To experiment, pass `--disk` a copy of `c.vhd`, or set `NEODOS_HOME` to another folder.
- There is no formatter or linter configuration; match the surrounding file.

## Tests

- Tests are standalone scripts, `tests/test_*.py`, not a pytest suite. Exit code 77 means skipped.
- `test_msdos_gate.py`, `test_msdos_setup.py` and `test_msdos_share.py` skip without the installation disks, and `test_msdos_window.py`, `test_msdos_states.py`, `test_msdos_network.py` and `test_msdos_app.py` then run only in part. The disks are `disk1.img` and `disk2.img`, and optionally `dos71cd.iso` and `vc49910.zip`, in `NEODOS_IMAGES`, by default `tmp/msdos7.1`. A green run without them says little about MS-DOS itself.
- `test_msdos_network.py` takes a folder with a packet driver and mTCP from `NEODOS_NET`.
- Tests work on copies of disks. Never let one write to the installed disk.
- `tests/neo_test.cpp` runs the machine without a window through a list of steps (`src/machine/script.h`); `NEODOS_SCRIPT` does the same with the window.

## Architecture

- **The folders:** `src/` is everything that goes into `neo-dos`, sorted into `window`, `machine`, `setup`, `dosbox` (added to the core) and `guest` (runs in MS-DOS). `tests/` has the tests and all they need, `tools/` only the release checks. Includes name the folder: `#include "machine/states.h"`.
- **The machine** is seen only through `src/machine/dos_vm.h`. `src/machine/host_dos_vm.cpp` implements it over the libretro API of DOSBox Pure. `Launch::boot_drive` starts it from a disk. The core is linked into the program, one session at a time.
- **DOSBox Pure** is patched, not forked. `cmake/DosboxPure.cmake` applies `cmake/patches/dosbox-pure/*.patch` to a copy of the pinned source, in the order of their numbers; larger additions are in `src/dosbox/*.inc`. To change a patch, edit it by hand or with `git diff --no-index`; never edit `build/dosbox-pure-host/source`, which is written anew. A new `.inc` file needs an entry in `additions` there.
- **SDL 2** is built from source and linked statically (`cmake/Sdl2.cmake`), on Linux with libdecor (`cmake/Libdecor.cmake`). The package is one program without libraries on both systems. `cmake/scripts/mac_app.cmake` refuses libraries that are not of macOS, `cmake/scripts/linux_app.cmake` those that are not of the desktop (`cmake/package/desktop-libraries.txt`).
- **The window** is `src/window/neo_dos.cpp`, with `src/window/menu*` and `src/window/dialogs*`.
- **The setup** is `src/setup/setup.cpp` with `src/setup/download.h`, `src/setup/unpack.h`, `src/setup/packages.h` and `src/setup/fat.h`. It is part of `neo-dos`, as `neo-dos --install`. The window starts that as a process of its own at the first start (`src/window/first_start.h`) and shows the lines it prints. mtools is only for the tests.
- **The shared folder** (its signature `NEO98DOS` stays: `NEOSHARE.COM` on installed disks looks for it) has a guest side, `src/guest/neoshare.asm`, and a host side, `src/machine/share.h`. After changing the `.asm`, rebuild `neoshare.com` beside it; `test_msdos_share.py` compares the two.
- **The disk** is a dynamic VHD. `src/machine/vhd.h` reads and writes it for the setup (`src/setup/fat.h`) and for the machine (`src/dosbox/boot.inc`), so it has to stay C++11; the VHD code of DOSBox Pure is not used. Raw images work too: the content decides. The tests check it against `unpack` and `pack` of `tests/msdos_images.py`, which also turn a VHD into a raw image for mtools.
- **Saved states** (`src/machine/states.h`) hold the machine and its disks together. A change of the emulated machine makes older states unloadable.
- `machine_sources` in `cmake/Programs.cmake` lists the files of `src/` the programs compile. A new source file goes there.

## Conventions

- **Nothing of MS-DOS in the repository or the app.** Never check in or embed files or disk images of it; the setup downloads the CD (`src/setup/download.h`) or takes the user's.
- Implicit switch fallthrough is an error.
- `tools/check_release.py` runs in CI and in the commit hook. It rejects, among other things:
  - new top-level entries, and images not listed in `tools/export_release.py`
  - German text (exceptions by line hash in `tools/release_language_exceptions.json`)
  - broken links in documents
  - product keys and home directory paths
  - comments that cite code addresses or say a finding came from reading the original machine code, and private issue numbers. Describe the observed behavior instead.
