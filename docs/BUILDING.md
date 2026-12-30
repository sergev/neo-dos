# Building Neo-DOS

Everything goes through the `Makefile` in the top folder of the repository:

| Command | |
| --- | --- |
| `make` | builds `build/neo-dos` and the package |
| `make run` | builds `build/neo-dos` and starts it |
| `make test` | runs all tests |
| `make app` | the same as `make` |
| `make pkg` | on macOS: also makes `build/Neo-DOS.pkg`, which installs the app with the Installer |
| `make install` | makes the package and copies it to `/Applications`, on Linux to `/usr/local`; `APPLICATIONS=` and `PREFIX=` name other folders |
| `make clean` | removes `build`; the installed MS-DOS in `~/.msdos` stays |

Behind it is the script `build.py`, which fetches the dependencies, builds the
program and packages it.

## What you need

**macOS:** a Mac with Apple Silicon, the Xcode Command Line Tools
(`xcode-select --install`) and a few packages from [Homebrew](https://brew.sh):

```sh
brew install llvm lld sdl2
```

**Linux:** a 64-bit x86 PC. On Ubuntu 24.04:

```sh
sudo apt install git make clang-18 llvm-18 lld-18 libsdl2-dev libwayland-bin wayland-protocols zlib1g-dev python3
export NEODOS_LLVM_BIN=/usr/lib/llvm-18/bin
```

## Building and running

```sh
make                             # build/neo-dos and the app
build/neo-dos                    # the first start installs MS-DOS 7.1 into ~/.msdos
```

The first build downloads DOSBox Pure at a pinned version, on Linux also libdecor
and libsamplerate, checks their hashes and compiles them. Later builds only recompile what changed. The scripts need Python 3
and none of its packages.

Python only builds, packages and tests; the program does not need it.
[MSDOS-SETUP.md](MSDOS-SETUP.md) describes the setup and [MSDOS.md](MSDOS.md) the
options of `neo-dos`. `NEODOS_HOME` names another folder than `~/.msdos`
for the installed disk, its states and the downloaded images.

The variables began with `NEO98_` until December 2026. The old names have no
effect any more: `NEO98_LLVM_BIN` is `NEODOS_LLVM_BIN`, `NEO98_DOS_HOME` is
`NEODOS_HOME`, `NEO98_MSDOS_IMAGES` is `NEODOS_IMAGES`, `NEO98_MSDOS_NET` is
`NEODOS_NET`, `NEO98_SIGN_IDENTITY` is `NEODOS_SIGN_IDENTITY`. The options
`neo98_modem` and `neo98_network_card` are `modem` and `network_card`.

## The app

```sh
make app                # build/Neo-DOS.app; Linux: build/Neo-DOS.AppDir and Neo-DOS-linux-x64.tar.gz
```

The package carries the program, DOSBox Pure and SDL, and nothing of MS-DOS.
On Linux all of that is one file, `neo-dos`: DOSBox Pure, SDL 2 and the two
libraries SDL needs beyond the desktop, libdecor and libsamplerate, are linked
into it (`tools/build_static_libraries.py`). The libraries of the desktop stay
dynamic, such as those of X11, Wayland and PulseAudio. A fix to a library that is
linked in needs a new build. `make install` of an earlier version put libraries into
`/usr/local/lib/neo-dos`; nothing uses that folder any more.
`python3 build.py app --appimage` makes an AppImage as well.

A Mac app starts on the macOS its files were made for or a newer one. The
libraries of Homebrew are made for the macOS of the machine that builds, so an
app you build yourself needs your version of macOS. It is signed ad hoc unless
`NEODOS_SIGN_IDENTITY` names a certificate.

`make pkg` puts the app into `build/Neo-DOS.pkg`, which installs it into
`/Applications` for all users. The Installer refuses it on an Intel Mac and on
a macOS older than the one the app needs. The package is not signed unless
`NEODOS_INSTALLER_IDENTITY` names a "Developer ID Installer" certificate, which
is another one than that of the app. It is not notarized.
`python3 build.py app --no-build --pkg` packages the program that is built already.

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
make test                                    # all of them, four at a time
python3 tools/test_public.py --only states   # those with this in their name
python3 tools/test_msdos_boot.py             # one directly
NEODOS_IMAGES=/path/to/disks python3 tools/test_msdos_setup.py
```

Most of them need mtools (`brew install mtools`, `sudo apt install mtools`).
`NEODOS_IMAGES` is a folder with `disk1.img`, `disk2.img` and optionally `dos71cd.iso` and `vc49910.zip`, by default
`tmp/msdos7.1`. [MSDOS-SETUP.md](MSDOS-SETUP.md) has more about the tests.

`test_host_network_native.py` and the `test_dos_*` tests check parts of the
machine and its sound without MS-DOS; some build their guest programs with
`nasm` (`brew install nasm`, `sudo apt install nasm`) and skip without it. Exit
code 77 means skipped. The logs are in `build/public-tests`.

CI runs all tests on Linux x64 and macOS.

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

The releases are on [GitHub](https://github.com/sergev/neo-dos/releases). They are
made by hand; there is no workflow for them. Whoever passes on a package has to offer the source code with it: that of Neo-DOS at the same
revision, and that of DOSBox Pure, which is under the GPL too. Its archive is
named in `tools/dependencies.json`, and `tools/build_dosbox_pure.py` with the
`tools/dosbox_pure_*` files holds the changes.
