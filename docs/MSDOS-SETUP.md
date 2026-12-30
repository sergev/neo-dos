# Installing MS-DOS 7.1

Neo-DOS starts the unofficial MS-DOS 7.1, the DOS under Windows 98, from a disk
image, which it makes from the installation CD. Neo-DOS contains nothing
of it; the setup downloads it. The app does all this at its first start
([MSDOS.md](MSDOS.md)), and so does `neo-dos` in a checkout. The program that does
it can also be started alone:

```sh
python3 neo.py build
cd build/native-app
./msdos-setup
./msdos-setup dos71cd.iso              # from your own image
./msdos-setup disk1.img disk2.img      # from the two installation disks, in any order
```

The result is `build/msdos71/c.vhd`, a FAT32 disk of 2 GB that takes a few
megabytes on the host until it fills. Your own images are only read. An
installed disk is replaced only with `--reset`, and every file on it is lost.
`--folder` names another folder for it.

## The disk image

`c.vhd` is a dynamic VHD: the file has only the parts of the disk that were
written, in blocks of 2 MB, so it stays small wherever it is copied. QEMU and
other virtual machines read the format. It does not shrink when files are deleted.

mtools and most programs that mount an image want a raw one. With Neo-DOS
closed, QEMU makes one, and the other way round:

```sh
qemu-img convert -f vpc -O raw c.vhd c.raw
qemu-img convert -f raw -O vpc -o subformat=dynamic,force_size=on c.raw c.vhd
```

`--disk` takes raw images as well as dynamic VHDs. Earlier versions installed a
raw `c.img`. It is not used any more and not changed either: MS-DOS is installed
anew beside it, and `neo-dos --disk c.img` still starts the old one.

## The download

`tools/msdos_download.h` gets the CD from
[WinWorld](https://winworldpc.com/download/40c2bd6b-6618-c39a-11c3-a4e284a2c3a5).
It tries the mirrors on that page one after the other and takes only the archive
with the pinned SHA-256. The image stays as `dos71cd.iso` in the folder
`images` of the app's data: `~/Library/Application Support/Neo-DOS`, on
Linux `~/.local/share/neo-dos`. The app and every checkout use it from there,
so the site is asked only once; a missing or damaged image is downloaded again.

When no mirror sends the archive, the app says why and asks for your image.
`msdos-setup` ends with the reason and exit code 3; give it an image then.

The libcurl of the system does the transfer, only over HTTPS and with the
certificates of the system. macOS has one, and so do most Linux desktops; without
it (`libcurl4` on Ubuntu) there is no download, and you give an image.

Volkov Commander is a second, small download, also with an image of your own. It
is `vc-4.05.zip` from the
[releases of ddanila/vc](https://github.com/ddanila/vc/releases/tag/latest-build)
and stays in `images` too. That release is made anew from time to time, so the
SHA-256 of each file in the archive is pinned, not that of the archive. When it
cannot be had, the setup says so and installs MS-DOS without it.

`NEO98_MSDOS_URL` and `NEO98_COMMANDER_URL` name other addresses, for tests.

## What the setup does

`tools/msdos_setup.cpp` makes the "Full installation" of the installer without
its questions:

1. It takes the files out of the packages on the CD and puts them where
   the installer puts them: the system in `C:\`, the rest in `C:\DOS71`.
2. It changes `CONFIG.SYS`, `AUTOEXEC.BAT` and `MSDOS.SYS` as the installer
   does with its default answers.
3. It starts MS-DOS from a changed copy of the CD's boot disk. The installer's programs
   `GDISK` and `BOOTPART` write the two boot records.
4. It puts Volkov Commander 4.05 into `C:\VC` and adds that to the `PATH` in
   `CONFIG.SYS`. The CD has version 4.99.08 as an add-on, but the editor inside
   4.99.08 and 4.99.09 is unfinished and switched off: it says "Can't find the
   file" for every file. Version 4.05 shows long file names in their short form.
5. It starts MS-DOS from the new disk and switches it off again. Only a disk
   that passed this takes its place in `build/msdos71`.

Differences from the installer's defaults:

- No start logo, and no delay before the start.
- The line for the country settings in `CONFIG.SYS` is active, for the USA.
- `NEOSHARE.COM` is loaded for the shared folder ([MSDOS.md](MSDOS.md)).
- `DRVSPACE.BIN` is in `C:\DOS71`, not in `C:\`. In the root MS-DOS would load
  it at every start, and the disk is not compressed.

The two installation disks have the same MS-DOS as the CD. With disk 1
alone there is no EDIT, SCANDISK, QBASIC, MSD, HELP, DOSSHELL, MEMMAKER and
ANSI.SYS.

## Tests

`tools/test_msdos_boot.py` needs no file of MS-DOS, nor do
`test_msdos_files.py`, which checks the archives and disks of the setup against
Python and mtools, and `test_msdos_download.py`, which has a server of its own. `test_msdos_window.py`
needs none for its first part, nor do `test_msdos_states.py` and
`test_msdos_network.py`; the latter also takes a folder with a packet driver and
mTCP from `NEO98_MSDOS_NET`. `test_msdos_gate.py`, `test_msdos_setup.py` and
`test_msdos_share.py` take the disks from the folder `NEO98_MSDOS_IMAGES`, by
default `tmp/msdos7.1` with `disk1.img` and `disk2.img`, and skip without them.
With `dos71cd.iso` and `vc-4.05.zip` beside them, `test_msdos_setup.py` and `test_msdos_app.py` also
install from the CD, and the first tries Volkov Commander.
`test_msdos_app.py` packages the app and starts it with an empty home; without
the disks it only checks the package.
`tools/msdos_run.cpp` starts the machine without a window and works through a
list of steps: wait for a text, type, change a disk.
