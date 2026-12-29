# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

Neo98 runs Windows 98 programs on Apple Silicon Macs and x64 Linux without booting Windows: it reimplements the core of Windows (KERNEL32, USER32, GDI32, ...) in C++ and runs everything else as original x86 code from the user's own Windows 98 installation. "Guest" means the Windows program, "host" means the Mac or Linux side.

Read `ARCHITECTURE.md` for the overview and `docs/BUILDING.md` for the full build and test reference. Most subsystems with subtle behavior have a page in `docs/` (for example `WIN16-WINDOWS.md`, `MENU-LOOP.md`, `ACTIVATION-QUEUES.md`); check there before changing one. `docs/KNOWN-GAPS.md` lists what is missing; remove a line when you close its gap.

## Commands

Everything is built by Python, through `neo98.py`. The top-level `CMakeLists.txt` only builds a few native CPU, fiber and Vulkan tests on Linux x64; it is not the product build.

```sh
python3 neo98.py setup --floppy1 disk1.img --floppy2 disk2.img  # MS-DOS 7.1 into build/msdos71 (docs/MSDOS.md)
python3 neo98.py run                                      # start MS-DOS; build: only build the program; dos-app: package it

python3 neo98.py win98-build                              # build/native-app/neo98-host
python3 neo98.py app                                      # build/Neo98.app (Linux: add --target linux-x64, build/Neo98.AppDir)
python3 neo98.py win98-setup --iso '/path/to/Win98SE.iso' # install Windows into build/win98-c
python3 neo98.py win98-run --app mspaint                  # or --exe 'C:\WINDOWS\NOTEPAD.EXE'; no option: the desktop
python3 neo98.py build-cli                                # headless terminal runtime, Linux x64 only

python3 tools/test_public.py --jobs 4               # what CI runs; needs no Windows installation
python3 tools/test_public.py --only savestate       # tests whose file name contains the text (--list: only show them)
build/analysis-venv/bin/python tools/test_X.py      # one test directly
python3 tools/check_release.py                      # release check of every tracked file
git config core.hooksPath .githooks                 # once per checkout: release check of staged files on commit
```

- `neo98.py test`, `test-host` and the `import-*` commands need private tools that are not in this repository. Use `tools/test_public.py` or single tests.
- On Linux set `NEO98_LLVM_BIN=/usr/lib/llvm-18/bin`. The first build downloads pinned dependencies and creates `build/analysis-venv`, which many tests need.
- `win98-run` writes to the real drive C:. To experiment, pass `--drive-c` a copy.
- `NEO98_CPU=unicorn` on the Mac runs 32-bit code on the second backend, which helps to tell a CPU backend bug from a runtime bug.
- There is no formatter or linter configuration; match the surrounding file.

## Tests

- Tests are standalone scripts, `tools/test_*.py`, not a pytest suite. Many compile a C++ runner (`tools/test_*.cpp`) or a guest program (`tools/*_fixture.c`, `.asm`) that goes with them.
- `test_public.py` reports a test that needs drive C: as NEEDS-WIN98, not as a failure. A green run without Windows therefore says little about most guest-visible behavior; run the relevant tests with an installation in `build/win98-c` or `NEO98_WIN98_ROOT`.
- Exit code 77 means skipped. Fixtures need `i686-w64-mingw32-gcc` or `nasm`, and tests skip without them.
- `tools/public_tests.json` lists the known failures per platform.
- Tests start from a pristine snapshot of drive C: (`win98_c.use_pristine()` in `tools/win98_c.py`) and work on a copy. Never let a test write to the live folder.
- Shared helpers: `tools/test_support.py`, `tools/native_app.py` (`build_host`, `build_fast`, `build_test`) and `tools/runner_windows.py`. Most native runners are built with ASan and UBSan.

## Architecture

**Where a DLL's code comes from.** `src/dll_routes.h` is the one table that decides whether a DLL is Neo98's own or runs as original x86 code. MSVCRT, SHELL32, SHLWAPI, COMCTL32 and COMDLG32 run as originals; the native implementations of them still in `src/` (`x86_shell*`, `x86_toolbar.inc`, `win98_crt*`, ...) only serve their own tests. Fixing a bug there does not change what users see. `tools/dll_routes.py` parses the table, so keep each entry on one line.

**API calls.** `X86::Application` (`src/x86_app.h`) is one guest process. It is implemented across the `src/x86_*.cpp` files and `.inc` files included into them. Guest code runs through the `X86::Cpu` interface (`src/x86_cpu.h`) until it reaches an import gate; `Application::Step` and `Dispatch` (`src/x86_app.cpp`) then continue in C++. `src/interface_export_contract.h` holds the export contracts of the native DLLs. 16-bit programs enter through `src/ne_loader.cpp` and `src/win16_*.cpp` and share windows and classes with the 32-bit side.

**Layers in `src/`.** `user*` and `gdi*` hold the window and drawing engine, `win98_*` holds Windows behavior independent of the host, and `x86_*`/`win16_*` translate between guest calls and those. The host side is in `tools/`, not `src/`: `tools/neo98_host.cpp` (Mac), `tools/neo98_linux.cpp` (Linux), `tools/host_*` (window, input, sound, devices), and the renderers `host_metal.mm` and `host_vulkan.cpp` behind `Gpu::Backend` (`src/gpu_backend.h`).

**CPU backends.** On the Mac, FEX runs 32-bit code and Unicorn runs 16-bit code. On Linux x64 the code runs directly on the processor and Unicorn is not built (`NEO98_NO_UNICORN`), so a change to CPU-related code has to hold on both.

**Threads.** Guest threads are fibers on one host thread that switch at waits and messages. A host call that blocks stops every guest thread.

**Guest addresses** are always 32 bits wide. Never expose a host pointer in a handle or a guest structure.

**Save states** are written field by field from a table that `tools/state_layout.py` reads out of the debug information at build time. When you add state:

- A pointer the table cannot interpret needs a rule in `src/state_rules/*.rules`.
- A function that runs the guest, calls back into it or suspends a thread needs a line in `src/state_rules/frames.calls`. Its `sites=N` count must match, so an extra callback in an existing function also needs an update.
- A missing rule does not fail the build. It prints a warning, writes `build/native-app/<binary>.layout-problems`, and leaves a host that refuses to save Windows programs. Look for that warning after building.

**No Windows data in the repository.** Messages, icons, fonts and code pages are read from `C:\WINDOWS` at start (`tools/host_windows_data.h`); never check in or embed such data.

## Conventions

- A new `src/*.cpp` file must be added to the `sources` list at the top of `tools/native_app.py`, or it is not compiled.
- Implicit switch fallthrough is an error, because API dispatch is written as large switches.
- `tools/check_release.py` runs in CI and in the commit hook. It rejects, among other things:
  - new top-level entries, and images not listed in `tools/export_release.py`
  - German text (exceptions by line hash in `tools/release_language_exceptions.json`)
  - broken links in documents
  - product keys and home directory paths
  - comments that cite code addresses or say a finding came from reading the original machine code, and private issue numbers. Describe the observed behavior instead.
- Imports of private tools listed in `tools/release_exclusions.json` are rejected too. Some comments mention files that are not public, such as `PLAN.md`.
