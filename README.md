<h1 align="center">Neo-DOS</h1>

<p align="center">MS-DOS 7.1 in a window on your Apple Silicon Mac or Linux PC.</p>

<p align="center"><a href="#getting-started">Getting started</a> · <a href="#using-neo-dos">Using Neo-DOS</a> · <a href="#building-the-app">Building the app</a> · <a href="docs/Manual.md">Manual</a></p>

<p align="center"><img src="docs/images/msdos-prompt.png" width="640" alt="The MS-DOS 7.1 prompt in Neo-DOS after the commands VER and DIR /W"></p>

Neo-DOS starts the unofficial MS-DOS 7.1, a standalone release of the DOS under
Windows 98, on an emulated PC. The first time it downloads the installation CD
and installs MS-DOS from it by itself, in a few seconds. From then on you are
at the `C:\>` prompt as soon as the window opens.

## Features

- **The real MS-DOS.** The kernel, `COMMAND.COM`, the drivers and all programs
  are the original code, on a FAT32 disk of 2 GB.
- **A PC to run it on.** [DOSBox Pure](https://github.com/schellingb/dosbox-pure)
  provides the processor, BIOS, VGA, Sound Blaster and disk controllers. Its
  own DOS only loads the boot sector.
- **A setup without questions.** It makes the installer's "Full installation".
- **A file manager.** [Volkov Commander](https://github.com/sergev/Volkov-Commander) 4.99.10 is in
  `C:\VC`; type `VC`.
- **A shared folder.** Your home folder is drive H: in MS-DOS, or any other
  folder you choose, and both sides see each other's changes at once.
- **Saved states.** Save the whole machine in the middle of a game or of a
  command line, and go on from there later. The disk goes back together with
  the memory.
- **A network.** An NE2000 card that reaches the internet through your
  computer, and a modem that dials hosts, for terminal programs.
- **Floppy disks and CD-ROMs** as image files, by menu, by key or dropped on the
  window.
- **Copy and paste** between the MS-DOS text screen and your other programs.
- **Easy on the host.** A machine that waits at its prompt costs next to nothing.

## Getting started

You need:

- A Mac with Apple Silicon and macOS 13 or later, or a 64-bit x86 PC with Linux
- An internet connection for the first setup. Neo-DOS contains nothing of
  MS-DOS; the setup downloads the installation CD (8 MB) from
  [WinWorld](https://winworldpc.com/download/40c2bd6b-6618-c39a-11c3-a4e284a2c3a5)
  and keeps it. If the site does not answer, you give it your own image.

### Download

The packages of version 1.0 are on the
[releases page](https://github.com/sergev/neo-dos/releases/latest):

| Package | For |
| --- | --- |
| `Neo-DOS.pkg` | a Mac with macOS 27 or later. It is not signed, so macOS blocks it at first: allow it in System Settings > Privacy & Security with "Open Anyway" |
| `Neo-DOS-x86_64.AppImage` | Linux, as new as Ubuntu 24.04. Make it executable with `chmod +x` and start it |
| `Neo-DOS-linux-x64.tar.gz` | the same without AppImage: unpack it and start `Neo-DOS.AppDir/AppRun` |

On an older macOS or Linux, or for the changes since then, build Neo-DOS from
this repository.

### Build

On the Mac, with the Xcode Command Line Tools (`xcode-select --install`) and
[Homebrew](https://brew.sh):

```sh
brew install cmake ninja
```

On Ubuntu 24.04:

```sh
sudo apt install git make cmake ninja-build pkg-config clang-18 llvm-18 lld-18 zlib1g-dev \
    libx11-dev libxext-dev libxcursor-dev libxi-dev libxrandr-dev libxfixes-dev libxss-dev \
    libwayland-dev libwayland-bin wayland-protocols libxkbcommon-dev libegl-dev libgl-dev libgles-dev \
    libasound2-dev libpulse-dev libpipewire-0.3-dev libdbus-1-dev libudev-dev
export NEODOS_LLVM_BIN=/usr/lib/llvm-18/bin
```

Then on both:

```sh
git clone https://github.com/sergev/neo-dos.git
cd neo-dos
make
make run
```

The build takes a while the first time. The first start of `neo-dos` installs
MS-DOS into `~/.msdos/c.vhd`. To install from your own image, start
it the first time with `build/neo-dos --setup dos71cd.iso`. [docs/Installation.md](docs/Installation.md)
says what the setup does.

## Using Neo-DOS

```sh
cd build
./neo-dos                                   # the installed disk
./neo-dos --share ~/dosfiles                # drive H: is this folder, not your home
./neo-dos --floppy disk1.img --floppy disk2.img
./neo-dos --cdrom game.iso
./neo-dos --state latest                    # go on from the last saved state
```

A click in the window gives the mouse to MS-DOS; Control+Option (Linux:
Ctrl+Alt) takes it back. On the Mac everything else is in the menu bar. These
keys work on both systems:

| Ctrl+Alt+ | |
| --- | --- |
| Enter | full screen |
| O, N, E | choose a floppy disk, take the next one, eject it |
| H | choose the shared folder |
| V, C | paste; copy the text on the screen |
| P | pause |
| S, L | save a state; load the newest one |
| Home | restart the machine |

`SHUTDOWN S` in MS-DOS switches the machine off and closes the window.

[docs/Manual.md](docs/Manual.md) is the manual: all options, the shared folder, saved states,
the network, the speed of the machine and disk images.

## Building the app

`make` also makes `build/Neo-DOS.app`, on Linux `build/Neo-DOS.AppDir` and a
`.tar.gz` of it. `make install` copies the app to
`/Applications`, on Linux the program to `/usr/local`; `make install PREFIX=~/.local`
needs no root there. On the Mac `make pkg` makes an installer, `build/Neo-DOS.pkg`
([docs/Manual.md](docs/Manual.md#the-app)). The app needs no Homebrew, no
Python and no checkout on the computer where it runs. Its first start
downloads the installation CD, or asks for an image of it when it cannot,
and installs MS-DOS.

[docs/Building.md](docs/Building.md) has the details and the tests (`make test`), and
[docs/Architecture.md](docs/Architecture.md) explains how Neo-DOS works inside.

## Limits

- Programs without support for long file names, `XCOPY` among them, see an alias
  such as `MYLONG~1.TXT`.
- The network card needs a packet driver in MS-DOS, which neither the
  installation disks nor Neo-DOS contain. Nothing outside can connect to the
  machine, and there is no IPv6.
- After an update of the emulated machine, older saved states cannot be loaded.
- The app is signed ad hoc and does not update itself.

If something doesn't work, please
[open an issue](https://github.com/sergev/neo-dos/issues). Say which program it
is and what happened, and don't attach files of MS-DOS.

## Where it comes from

Neo-DOS grew out of [Neo98](https://github.com/horvath456/neo98) by Andreas
Horvath, which runs Windows 98 programs. The Windows part has been removed here;
it goes on there, and is in the history of this repository.

## License

Neo-DOS is free software under the GNU General Public License, version 2 or (at
your option) any later version. See [COPYING](COPYING).
[docs/Third-party.md](docs/Third-party.md) lists the projects it builds on.

Neo-DOS is an independent project and isn't affiliated with Microsoft, which
owns the MS-DOS and Windows trademarks.
