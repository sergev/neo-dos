# How Neo-DOS works

Neo-DOS is a PC in a window with MS-DOS 7.1 on its hard disk. MS-DOS is the
original code and knows nothing of the host. Everything around it falls into
four parts: the machine, the window, the setup, and the helpers that connect
MS-DOS with the host.

```text
 neo-dos / Neo-DOS.app  -- first start -->  neo-dos --install
          |                                          |
 window: tools/neo_dos.cpp          no window: tools/msdos_setup.cpp
          |                                          |
          +------------- src/dos_vm.h ---------------+
                              |
                   tools/host_dos_vm.cpp     shared folder, network, states
                              |
              DOSBox Pure + tools/dosbox_pure_*.inc
                              |
                       MS-DOS 7.1 on c.vhd
```

## The machine

DOSBox Pure provides the PC: processor, BIOS, VGA, Sound Blaster, IDE.
`cmake/DosboxPure.cmake` copies a pinned version of its source, applies the patches in
`cmake/patches/dosbox-pure` to the copy, and builds from it a dynamic library on macOS
and an object file on Linux. The original is never changed. The larger additions are in `tools/dosbox_pure_*.inc`.

The rest of the program sees the machine only through `src/dos_vm.h`.
`tools/host_dos_vm.cpp` implements that interface over the libretro API of the
core. The core keeps its machine in global variables. On macOS every machine
therefore opens a copy of the library of its own; on Linux the core is linked into
the program, which runs one machine at a time.

`Launch::boot_drive` says that the machine starts from a disk.
`tools/dosbox_pure_boot.inc` then lets the DOS of the core run one command,
`BOOT`, which loads the boot sector. From there on only MS-DOS runs. When the
guest restarts, the machine is built anew and boots again; when it switches the
power off, the machine has ended.

## Disks

A disk is an image file on the host. The machine writes each sector straight
through to it, so nothing is lost however the program ends. An image is locked
while it is in a drive. The machine has a floppy drive, a CD-ROM drive
and up to four hard disks.

## The window

`tools/neo_dos.cpp` shows the picture, plays the sound and passes on keyboard
and mouse, all with SDL. The menu bar and the dialogs of the Mac are in
`tools/msdos_menu_mac.mm` and `tools/msdos_dialogs_mac.mm`. Linux has the keys
instead of a menu, and `zenity` or `kdialog` for its dialogs.

`tools/neo_test.cpp` is the same machine without a window. It works through a
list of steps, such as waiting for a text, typing, or changing a disk. Most
tests use it. The steps are in `tools/msdos_script.h`, and the setup uses them too.

## The setup

`tools/msdos_setup.cpp` takes the installation CD from
`tools/msdos_download.h`, which downloads it once and keeps it in the folder
of the app, or an image of it or of the two installation disks from the user.
It takes the files out of the packages there (`tools/msdos_packages.h`), writes
them into a FAT32 image (`tools/msdos_fat.h`), and changes the start files as
the installer would. MS-DOS itself, started from a copy of the boot disk there,
writes the boot records. The finished disk has to start once before it is used.
[Installation.md](Installation.md) describes each step.

`cmake/Package.cmake` packages the program as an app;
`tools/msdos_first_start.h` finds the installed disk, in the app and in a checkout,
and at the first start runs the setup, `neo-dos --install`, as a process of its
own: it can be stopped or fail without the window. Exit code 3 means
that the download failed; the window then asks for an image. CMake builds and
packages; Python only tests.

## The shared folder

`NEOSHARE.COM` (`tools/dos_guest/neoshare.asm`) is a resident program in MS-DOS
that answers the network redirector interface, INT 2Fh AH=11h, and the calls
for long file names, INT 21h AH=71h, of its drive. It hands every call to the
machine (`tools/dosbox_pure_share.inc`), and `tools/msdos_share.h` does the
work on the host's folder. It also halts the processor while MS-DOS only waits
for a key.

## Saved states

A state holds the machine and a copy of every disk it can write to, because the
memory of MS-DOS knows what was on them. `tools/msdos_states.h` saves and
loads both together. Host connections and the shared folder are not part of it.

## Network

The machine has an NE2000 card. Behind it is a router in the program itself
(`tools/host_ethernet.h`) that answers DHCP, ARP and DNS and carries TCP and UDP
through ordinary sockets of the host, so it needs no special rights.
`tools/host_modem.h` is the modem. See
[Network.md](Network.md).

## Source files

| File | What's in it |
| --- | --- |
| `tools/neo_dos.cpp`, `tools/msdos_menu*` | The window, keyboard, mouse, sound and the Mac's menu bar |
| `src/dos_vm.h`, `tools/host_dos_vm.cpp` | The machine as the host sees it; `Launch::boot_drive` starts it from a disk |
| `tools/dosbox_pure_boot.inc` | The core's side: disks, IDE controllers, restart and power off |
| `tools/neo_test.cpp`, `tools/msdos_script.h` | The machine without a window, for the tests; the setup works through the same steps |
| `tools/dos_guest/neoshare.*`, `tools/dosbox_pure_share.inc`, `tools/msdos_share.h` | The shared folder |
| `tools/host_ethernet.h`, `tools/host_modem.h` | The router behind the network card, and the modem |
| `tools/msdos_states.h` | Saved states |
| `tools/msdos_vhd.h` | The VHD of drive C:, for the setup and the machine |
| `cmake/Package.cmake`, `tools/msdos_first_start.h`, `tools/msdos_dialogs*` | The app, its first start, and its dialogs |
| `tools/msdos_setup.cpp`, `tools/msdos_download.h`, `tools/msdos_unpack.h`, `tools/msdos_packages.h`, `tools/msdos_fat.h` | The setup: the download, the archives and the FAT disk |
