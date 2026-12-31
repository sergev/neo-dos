# Building Neo-DOS

Everything goes through the `Makefile` in the top folder of the repository:

| Command | |
| --- | --- |
| `make` | builds `build/neo-dos` and the package |
| `make run` | builds `build/neo-dos` and starts it |
| `make test` | runs all tests |
| `make app` | the same as `make` |
| `make pkg` | on macOS: also makes `build/Neo-DOS.pkg`, which installs the app with the Installer |
| `make appimage` | on Linux: also makes `build/Neo-DOS-x86_64.AppImage`, the app as one file; needs `squashfs-tools` |
| `make install` | makes the package and copies it to `/Applications`, on Linux to `/usr/local`; `APPLICATIONS=` and `PREFIX=` name other folders |
| `make clean` | removes `build`; `downloads` and the installed MS-DOS in `~/.msdos` stay |

Behind it is CMake, which fetches the dependencies, builds the program and
packages it. Without the `Makefile`:

```sh
cmake -B build                   # configure into build/; add -G Ninja if it is installed
cmake --build build -j 8         # build/neo-dos
cmake --build build -t app       # the package; also pkg, appimage
```

| File | |
| --- | --- |
| `CMakeLists.txt` | the compiler and its flags |
| `cmake/Dependencies.cmake` | the pinned sources and their hashes |
| `cmake/DosboxPure.cmake`, `cmake/patches/dosbox-pure` | the PC: DOSBox Pure and its changes |
| `cmake/Sdl2.cmake`, `cmake/Libdecor.cmake` | the window library, and on Linux its frame on Wayland |
| `cmake/Programs.cmake` | `neo-dos` and the programs of the tests |
| `cmake/Package.cmake`, `cmake/scripts`, `cmake/package` | the packages |

## What you need

**macOS:** a Mac with Apple Silicon, the Xcode Command Line Tools
(`xcode-select --install`) and CMake 3.28 or newer, for example from [Homebrew](https://brew.sh):

```sh
brew install cmake ninja
```

The compiler is the one of Apple; Ninja is optional.

**Linux:** a 64-bit x86 PC. On Ubuntu 24.04:

```sh
sudo apt install git make cmake ninja-build pkg-config clang-18 llvm-18 lld-18 zlib1g-dev \
    libx11-dev libxext-dev libxcursor-dev libxi-dev libxrandr-dev libxfixes-dev libxss-dev \
    libwayland-dev libwayland-bin wayland-protocols libxkbcommon-dev libegl-dev libgl-dev libgles-dev \
    libasound2-dev libpulse-dev libpipewire-0.3-dev libdbus-1-dev libudev-dev
export NEODOS_LLVM_BIN=/usr/lib/llvm-18/bin
```

## Building and running

```sh
make                             # build/neo-dos and the app
build/neo-dos                    # the first start installs MS-DOS 7.1 into ~/.msdos
```

The first build downloads DOSBox Pure and SDL 2 at pinned versions, on Linux also
libdecor, checks their hashes and compiles them. The archives stay in
`downloads`. Later builds only recompile what changed.

The build needs no Python. The tests and the release check do, and none of its
packages.
[Installation.md](Installation.md) describes the setup and [Manual.md](Manual.md) the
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
SDL and DOSBox Pure are linked into `neo-dos`, on Linux libdecor too, so that
the package has one program and no libraries. The libraries of the desktop stay
dynamic, such as those of X11, Wayland and PulseAudio. SDL leaves out what it finds
no headers for; the build stops when X11, Wayland or PulseAudio would be missing. A fix to a library that is
linked in needs a new build. `make install` of an earlier version put libraries into
`/usr/local/lib/neo-dos`; nothing uses that folder any more.

The Mac app is made for macOS 13 or newer, whatever the version of the machine
that builds; `CMAKE_OSX_DEPLOYMENT_TARGET` names another one. It is signed ad hoc unless
`NEODOS_SIGN_IDENTITY` names a certificate.

`make pkg` puts the app into `build/Neo-DOS.pkg`, which installs it into
`/Applications` for all users. The Installer refuses it on an Intel Mac and on
a macOS older than the one the app needs. The package is not signed unless
`NEODOS_INSTALLER_IDENTITY` names a "Developer ID Installer" certificate, which
is another one than that of the app. It is not notarized.

## Tests

The tests are scripts of their own, `tests/test_*.py`. Those of MS-DOS:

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
python3 tests/test_public.py --only states   # those with this in their name
python3 tests/test_msdos_boot.py             # one directly
NEODOS_IMAGES=/path/to/disks python3 tests/test_msdos_setup.py
```

Most of them need mtools (`brew install mtools`, `sudo apt install mtools`), and
`test_msdos_files.py` also tries `qemu-img` when it is there.
`NEODOS_IMAGES` is a folder with `disk1.img` and `disk2.img`, by default
`tmp/msdos7.1`. With `dos71cd.iso` and `vc49910.zip` beside them,
`test_msdos_setup.py` and `test_msdos_app.py` also install from the CD, and the
first tries Volkov Commander. `NEODOS_NET` is a folder with a packet driver and
mTCP for the last part of `test_msdos_network.py`.

`tests/neo_test.cpp` starts the machine without a window and works through a
list of steps: wait for a text, type, change a disk. Most of the tests use it.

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
made by hand; there is no workflow for them. The Mac app takes its version from
the newest tag, such as `v1.0`. The Mac package of 1.0 needs macOS 27; one built
now needs macOS 13.

Whoever passes on a package has to offer the source code with it: that of Neo-DOS at the same
revision, and that of DOSBox Pure, which is under the GPL too. Its archive is
named in `cmake/Dependencies.cmake`, and `cmake/patches/dosbox-pure` with the
`src/dosbox/*` files holds the changes.

The first release after 1.0 cannot load the saved states of 1.0: the version of
the machine they carry is worked out differently since the build uses CMake. The
installed disks are not affected.
