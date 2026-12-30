# Building Neo-DOS

Everything goes through one script, `neo.py`, in the top folder of the
repository. It fetches the dependencies, builds the program, installs MS-DOS
and starts it.

## What you need

**macOS:** a Mac with Apple Silicon, the Xcode Command Line Tools
(`xcode-select --install`) and a few packages from [Homebrew](https://brew.sh):

```sh
brew install llvm lld sdl2
```

**Linux:** a 64-bit x86 PC. On Ubuntu 24.04:

```sh
sudo apt install git make clang-18 llvm-18 lld-18 libsdl2-dev zlib1g-dev python3-venv
export NEO98_LLVM_BIN=/usr/lib/llvm-18/bin
```

## Building and running

```sh
python3 neo.py build             # build/native-app/neo-dos and msdos-setup
build/native-app/msdos-setup     # MS-DOS 7.1 into build/msdos71; neo-dos also does it at its first start
build/native-app/neo-dos
```

The first build downloads DOSBox Pure at a pinned version, checks its hash and
compiles it. It also creates `build/analysis-venv`, a Python environment for the
build scripts and tests. Later builds only recompile what changed.

Python only builds, packages and tests; the two programs do not need it.
[MSDOS-SETUP.md](MSDOS-SETUP.md) describes the setup and [MSDOS.md](MSDOS.md) the
options of `neo-dos`. `NEO98_DOS_HOME` names another folder than `build/msdos71`
for the installed disk, its states and the downloaded images.

## The app

```sh
python3 neo.py dos-app    # build/Neo-DOS.app; Linux: build/Neo-DOS.AppDir and Neo-DOS-linux-x64.tar.gz
```

The package carries the two programs, DOSBox Pure and SDL, and nothing of MS-DOS.
On Linux making it needs `patchelf`, and
`build/analysis-venv/bin/python tools/msdos_app.py --appimage` makes an AppImage
as well.

A Mac app starts on the macOS its files were made for or a newer one. The
libraries of Homebrew are made for the macOS of the machine that builds, so an
app you build yourself needs your version of macOS. It is signed ad hoc unless
`NEO98_SIGN_IDENTITY` names a certificate.

## Tests

The tests are scripts of their own, `tools/test_*.py`. Those of MS-DOS:

| Test | Without the disks of MS-DOS |
| --- | --- |
| `test_msdos_boot.py`: start from an image, restart, power off, locked images | runs |
| `test_msdos_files.py`: the archives and disks of the setup, against Python and mtools | runs; without mtools in part |
| `test_msdos_download.py`: the download of the CD, from a server of its own | runs |
| `test_msdos_window.py`: keyboard, mouse, clipboard, disks and menu | first part |
| `test_msdos_states.py`: saved states | first part |
| `test_msdos_network.py`: the network card and the modem | first part, with `nasm` |
| `test_msdos_app.py`: the package, its first start and the next ones | checks the package |
| `test_msdos_gate.py`: the kernel, HIMEM, EMM386 and a mouse driver | skipped |
| `test_msdos_setup.py`: the installation and the disk it makes | skipped |
| `test_msdos_share.py`: the shared folder | skipped |

```sh
python3 neo.py build                                            # once: makes build/analysis-venv
build/analysis-venv/bin/python tools/test_msdos_boot.py
NEO98_MSDOS_IMAGES=/path/to/disks build/analysis-venv/bin/python tools/test_msdos_setup.py
```

Most of them need mtools (`brew install mtools`, `sudo apt install mtools`).
`NEO98_MSDOS_IMAGES` is a folder with `disk1.img`, `disk2.img` and optionally `dos71cd.iso` and `vc-4.05.zip`, by default
`tmp/msdos7.1`. [MSDOS-SETUP.md](MSDOS-SETUP.md) has more about the tests.

`python3 tools/test_public.py --jobs 4` runs every test in the repository that
can run without a Windows installation, and prints one table; `--only msdos`
runs those above. CI runs all of them on Linux x64 and macOS. Most of the tests
still belong to the Windows part.

Some tests build their guest programs with `nasm` or with the MinGW cross
compiler (`i686-w64-mingw32-gcc`), and skip without them. On macOS:
`brew install mingw-w64 nasm`; on Ubuntu:
`sudo apt install gcc-mingw-w64-i686 nasm`.

## Checks before every commit

`tools/check_release.py` checks that every tracked file may be published: no
product keys, private paths, broken document links or untranslated prose, among
others. CI runs it on every push and pull request. Let it run before each
commit with the hook in `.githooks`, once per checkout:

```sh
git config core.hooksPath .githooks
```

The hook checks only the staged changes; `python3 tools/check_release.py` checks
the whole tree. A finding names the file and the rule, never the matched text.

## Releases

There is no release of Neo-DOS yet. The release workflow
(`.github/workflows/release.yml`) and `tools/make_release_assets.py` still build
the packages of Neo98.

[WINDOWS-98-BUILDING.md](WINDOWS-98-BUILDING.md) has the build reference of the
Windows part.
