# How Neo-DOS works

Neo-DOS is a PC in a window with MS-DOS 7.1 on its hard disk. MS-DOS is the
original code and knows nothing of the host. Everything around it falls into
four parts: the machine, the window, the setup, and the helpers that connect
MS-DOS with the host.

```text
 neo-dos / Neo-DOS.app  -- first start -->  neo-dos --install
          |                                          |
 window: src/window                         no window: src/setup
          |                                          |
          +-------- src/machine/dos_vm.h ------------+
                              |
                 src/machine/host_dos_vm.cpp      shared folder, network, states
                              |
                  DOSBox Pure + src/dosbox
                              |
                    MS-DOS 7.1 on c.vhd
```

## The machine

DOSBox Pure provides the PC: processor, BIOS, VGA, Sound Blaster, IDE.
`cmake/DosboxPure.cmake` copies a pinned version of its source, applies the patches in
`cmake/patches/dosbox-pure` to the copy, and builds from it a dynamic library on macOS
and an object file on Linux. The original is never changed. The larger additions are in `src/dosbox/*.inc`.

The rest of the program sees the machine only through `src/machine/dos_vm.h`.
`src/machine/host_dos_vm.cpp` implements that interface over the libretro API of the
core. The core keeps its machine in global variables. On macOS every machine
therefore opens a copy of the library of its own; on Linux the core is linked into
the program, which runs one machine at a time.

`Launch::boot_drive` says that the machine starts from a disk.
`src/dosbox/boot.inc` then lets the DOS of the core run one command,
`BOOT`, which loads the boot sector. From there on only MS-DOS runs. When the
guest restarts, the machine is built anew and boots again; when it switches the
power off, the machine has ended.

## Disks

A disk is an image file on the host. The machine writes each sector straight
through to it, so nothing is lost however the program ends. An image is locked
while it is in a drive. The machine has a floppy drive, a CD-ROM drive
and up to four hard disks.

## The window

`src/window/neo_dos.cpp` shows the picture, plays the sound and passes on keyboard
and mouse, all with SDL. The menu bar and the dialogs of the Mac are in
`src/window/menu_mac.mm` and `src/window/dialogs_mac.mm`. Linux has the keys
instead of a menu, and `zenity` or `kdialog` for its dialogs. Without them,
questions and messages use the box of SDL, whose font on X11 does not follow
the scale of the display.

`tests/neo_test.cpp` is the same machine without a window. It works through a
list of steps, such as waiting for a text, typing, or changing a disk. Most
tests use it. The steps are in `src/machine/script.h`, and the setup uses them too.

## The setup

`src/setup/setup.cpp` takes the installation CD from
`src/setup/download.h`, which downloads it once and keeps it in the folder
of the app, or an image of it or of the two installation disks from the user.
It takes the files out of the packages there (`src/setup/packages.h`), writes
them into a FAT32 image (`src/setup/fat.h`), and changes the start files as
the installer would. MS-DOS itself, started from a copy of the boot disk there,
writes the boot records. The finished disk has to start once before it is used.
[Installation.md](Installation.md) describes each step.

`cmake/Package.cmake` packages the program as an app;
`src/window/first_start.h` finds the installed disk, in the app and in a checkout,
and at the first start runs the setup, `neo-dos --install`, as a process of its
own: it can be stopped or fail without the window. Exit code 3 means
that the download failed; the window then asks for an image. CMake builds and
packages; Python only tests.

## The shared folder

`NEOSHARE.COM` (`src/guest/neoshare.asm`) is a resident program in MS-DOS
that answers the network redirector interface, INT 2Fh AH=11h, and the calls
for long file names, INT 21h AH=71h, of its drive. It hands every call to the
machine (`src/dosbox/share.inc`), and `src/machine/share.h` does the
work on the host's folder. It also halts the processor while MS-DOS only waits
for a key.

## Saved states

A state holds the machine and a copy of every disk it can write to, because the
memory of MS-DOS knows what was on them. `src/machine/states.h` saves and
loads both together. Host connections and the shared folder are not part of it.

## Network

The machine has an NE2000 card. Behind it is a router in the program itself
(`src/machine/ethernet.h`) that answers DHCP, ARP and DNS and carries TCP and UDP
through ordinary sockets of the host, so it needs no special rights.
`src/machine/modem.h` is the modem. See
[Network.md](Network.md).

## Source files

| Folder | What's in it |
| --- | --- |
| `src/window`, `src/machine`, `src/setup` | The program. An include names the folder: `"machine/states.h"` |
| `src/dosbox` | What is added to DOSBox Pure; it is compiled into the core. `host.h` is the interface, which the host includes too |
| `src/guest` | The program of Neo-DOS that runs in MS-DOS |
| `cmake` | The build, the patches of DOSBox Pure and what the packages carry |
| `tests` | The tests; `tests/guest` has their programs for the machine |
| `tools` | The checks of a release |

The files to start with:

| File | What's in it |
| --- | --- |
| `src/window/neo_dos.cpp`, `src/window/menu*` | The window, keyboard, mouse, sound and the Mac's menu bar |
| `src/machine/dos_vm.h`, `src/machine/host_dos_vm.cpp` | The machine as the host sees it; `Launch::boot_drive` starts it from a disk |
| `src/dosbox/boot.inc` | The core's side: disks, IDE controllers, restart and power off |
| `tests/neo_test.cpp`, `src/machine/script.h` | The machine without a window, for the tests; the setup works through the same steps |
| `src/guest/neoshare.*`, `src/dosbox/share.inc`, `src/machine/share.h` | The shared folder |
| `src/machine/ethernet.h`, `src/machine/modem.h` | The router behind the network card, and the modem |
| `src/machine/states.h` | Saved states |
| `src/machine/vhd.h` | The VHD of drive C:, for the setup and the machine |
| `cmake/Package.cmake`, `src/window/first_start.h`, `src/window/dialogs*` | The app, its first start, and its dialogs |
| `src/setup/setup.cpp`, `src/setup/download.h`, `src/setup/unpack.h`, `src/setup/packages.h`, `src/setup/fat.h` | The setup: the download, the archives and the FAT disk |
