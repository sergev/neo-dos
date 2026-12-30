# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

Neo-DOS runs the unofficial MS-DOS 7.1 in a window on Apple Silicon Macs and x64 Linux. The kernel, `COMMAND.COM`, the drivers and all programs are original code from its installation CD, which the setup downloads or the user gives; a patched DOSBox Pure provides the PC. "Guest" means MS-DOS and its programs, "host" means the Mac or Linux side.

The project grew out of Neo98, which runs Windows 98 programs. **Windows 98 is no longer a goal.** Its code is still here until it is removed, and it is most of `src/` and `tools/`: do not extend it, and do not take it for part of MS-DOS. `docs/WINDOWS-98.md` says what belongs to it and lists its pages. Names with `neo98` or `NEO98_` are used by both parts.

Read `ARCHITECTURE.md` for the overview, `docs/MSDOS.md` for what the program does, `docs/MSDOS-SETUP.md` for the installation, `docs/DOS-NETWORK.md` for the network and `docs/BUILDING.md` for the build and test reference. Update them when behavior changes.

## Commands

Everything is built by Python, through `neo.py`. The programs themselves, also in the app, are C++ and use no Python. The top-level `CMakeLists.txt` only builds a few native tests of the Windows part.

```sh
python3 neo.py build                                # build/native-app/neo-dos and msdos-setup (the default command)
build/native-app/msdos-setup                        # MS-DOS 7.1 into build/msdos71/c.vhd; takes an own image as argument
build/native-app/neo-dos                            # start it; options in docs/MSDOS.md
python3 neo.py dos-app                              # build/Neo-DOS.app (Linux: build/Neo-DOS.AppDir and a .tar.gz)

python3 tools/test_public.py --only msdos           # the MS-DOS tests
python3 tools/test_public.py --jobs 4               # what CI runs, mostly tests of the Windows part
build/analysis-venv/bin/python tools/test_X.py      # one test directly
python3 tools/check_release.py                      # release check of every tracked file
git config core.hooksPath .githooks                 # once per checkout: release check of staged files on commit
```

- On Linux set `NEO98_LLVM_BIN=/usr/lib/llvm-18/bin`. The first build downloads pinned dependencies and creates `build/analysis-venv`, which many tests need.
- `neo-dos` writes to the installed disk. To experiment, pass `--disk` a copy of `c.vhd`, or set `NEO98_DOS_HOME` to another folder.
- The commands of the Windows part begin with `win98-`, except `app`, `dmg`, `cli`, `build-cli` and `sdk-build`. `neo.py test`, `test-host` and the `import-*` commands need private tools that are not in this repository.
- There is no formatter or linter configuration; match the surrounding file.

## Tests

- Tests are standalone scripts, `tools/test_*.py`, not a pytest suite. Exit code 77 means skipped.
- `test_msdos_gate.py`, `test_msdos_setup.py` and `test_msdos_share.py` skip without the installation disks, and the other `test_msdos_*` then run only in part. The disks are `disk1.img` and `disk2.img`, and optionally `dos71cd.iso` and `vc-4.05.zip`, in `NEO98_MSDOS_IMAGES`, by default `tmp/msdos7.1`. A green run without them says little about MS-DOS itself.
- `test_msdos_network.py` takes a folder with a packet driver and mTCP from `NEO98_MSDOS_NET`.
- Tests work on copies of disks. Never let one write to the installed disk.
- `tools/msdos_run.cpp` runs the machine without a window through a list of steps (`tools/msdos_script.h`); `NEO98_DOS_SCRIPT` does the same with the window.
- Tests of the Windows part report NEEDS-WIN98 without a Windows installation. `tools/public_tests.json` lists the known failures per platform.

## Architecture

- **The machine** is seen only through `src/dos_vm.h`. `tools/host_dos_vm.cpp` implements it over the libretro API of DOSBox Pure. `Launch::boot_drive` starts it from a disk; without it, it is a DOS box of the Windows part, on the DOS of DOSBox. Changes to the shared files have to hold for both while the Windows code exists.
- **DOSBox Pure** is patched, not forked. `tools/build_dosbox_pure.py` applies the patches to a copy of the pinned source; larger additions are in `tools/dosbox_pure_*.inc`. Never edit `third_party/`. A new `.inc` file needs an entry in `EXTRA` and `INCLUDED_BY` there.
- **The window** is `tools/neo_dos.cpp`, with `tools/msdos_menu*` and `tools/msdos_dialogs*`.
- **The setup** is `tools/msdos_setup.cpp` with `tools/msdos_download.h`, `msdos_unpack.h`, `msdos_packages.h` and `msdos_fat.h`. The window runs it at the first start (`tools/msdos_first_start.h`) and shows the lines it prints. mtools is only for the tests.
- **The shared folder** has a guest side, `tools/dos_guest/neoshare.asm`, and a host side, `tools/msdos_share.h`. After changing the `.asm`, rebuild `neoshare.com` beside it; `test_msdos_share.py` compares the two.
- **The disk** is a dynamic VHD. `tools/msdos_vhd.h` reads and writes it for the setup (`tools/msdos_fat.h`) and for the machine (`tools/dosbox_pure_boot.inc`), so it has to stay C++11; the VHD code of DOSBox Pure is not used. Raw images work too: the content decides. The tests check it against `unpack` and `pack` of `tools/msdos_images.py`, which also turn a VHD into a raw image for mtools.
- **Saved states** (`tools/msdos_states.h`) hold the machine and its disks together. A change of the emulated machine makes older states unloadable.
- `DOS_SOURCES` in `tools/native_app.py` lists the only files of `src/` that the MS-DOS program compiles. A new source file for it goes there, not into `sources`.

## Conventions

- **Nothing of MS-DOS in the repository or the app.** Never check in or embed files or disk images of it; the setup downloads the CD (`tools/msdos_download.h`) or takes the user's. The same goes for data of Windows.
- Implicit switch fallthrough is an error.
- `tools/check_release.py` runs in CI and in the commit hook. It rejects, among other things:
  - new top-level entries, and images not listed in `tools/export_release.py`
  - German text (exceptions by line hash in `tools/release_language_exceptions.json`)
  - broken links in documents
  - product keys and home directory paths
  - comments that cite code addresses or say a finding came from reading the original machine code, and private issue numbers. Describe the observed behavior instead.
- Imports of private tools listed in `tools/release_exclusions.json` are rejected too. Some comments mention files that are not public, such as `PLAN.md`.
