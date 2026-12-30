# Third-party software

Neo-DOS builds on a lot of open source work. Thank you to everyone behind these
projects. The license texts are in [LICENSES](LICENSES), and the app carries a
copy of them.

## In Neo-DOS

| Project | What Neo-DOS uses it for | License |
| --- | --- | --- |
| [DOSBox Pure](https://github.com/schellingb/dosbox-pure) | The PC that MS-DOS runs on | GPL-2.0-or-later |
| [SDL](https://www.libsdl.org) (the version of the machine that builds: with Homebrew SDL 3 with sdl2-compat) | Window, input and sound | zlib |
| [libdecor](https://gitlab.freedesktop.org/libdecor/libdecor) (Linux) | The window's frame on Wayland, for SDL | MIT |
| [libsamplerate](https://libsndfile.github.io/libsamplerate/) (Linux) | Sample rates of the sound, for SDL | BSD-2-Clause |
| [tiltti](https://github.com/sergev/tiltti) | The VHD of drive C: (`tools/msdos_vhd.h`, which has the license text) | MIT |

Neo-DOS uses a patched build of DOSBox Pure. `tools/dependencies.json` pins its
version and checksum, and the patches are part of the source code of Neo-DOS
(`tools/build_dosbox_pure.py`, `tools/dosbox_pure_*.inc`). It also pins libdecor
and libsamplerate, which are not changed.

An AppImage of Neo-DOS begins with the runtime described
[below](#appimage).

## Microsoft software

Neo-DOS contains no Microsoft software. The setup downloads the
installation CD of MS-DOS from [WinWorld](https://winworldpc.com), a site
that has nothing to do with this project, or takes an image the user gives it.
Microsoft's license terms apply to it.

The setup also downloads Volkov Commander 4.99.10, by Vsevolod V. Volkov, from
[sergev/Volkov-Commander](https://github.com/sergev/Volkov-Commander). Its license is of the BSD kind; the
file `LICENSE.TXT` is in the archive. It is not part of Neo-DOS either.

## AppImage

`Neo-DOS-x86_64.AppImage` begins with the unchanged runtime of the
[AppImage project](https://github.com/AppImage/type2-runtime) (MIT), the
small program that mounts the package and starts it. It is linked statically
with [squashfuse](https://github.com/vasi/squashfuse) (BSD-2-Clause),
[libfuse](https://github.com/libfuse/libfuse) (LGPL-2.1),
[zstd](https://github.com/facebook/zstd) (BSD-3-Clause),
[zlib](https://zlib.net) (zlib), [mimalloc](https://github.com/microsoft/mimalloc)
(MIT) and [musl](https://musl.libc.org) (MIT).
`tools/app_bundle.py` pins its release, checksum and source revision; the
source code and the build recipe are in that repository at that revision.
`Neo-DOS-linux-x64.tar.gz` is the same package without the runtime.

## Source code for the GPL parts

DOSBox Pure is licensed under the GPL, like Neo-DOS itself. A package of Neo-DOS
is passed on together with the source code of both; [docs/BUILDING.md](docs/BUILDING.md#releases)
says where the changes of Neo-DOS to it are.
