# Installing MS-DOS 7.1

Neo-DOS starts the unofficial MS-DOS 7.1, the DOS under Windows 98, from a disk
image, which it makes from the installation CD. Neo-DOS contains nothing
of it; the setup downloads it. The app does all this at its first start
([MSDOS.md](MSDOS.md)); in a checkout:

```sh
brew install mtools          # Linux: sudo apt install mtools
python3 neo.py setup
python3 neo.py setup --iso dos71cd.iso                         # from your own image
python3 neo.py setup --floppy1 disk1.img --floppy2 disk2.img   # from the two installation disks
```

The result is `build/msdos71/c.img`, a FAT32 disk of 2 GB that takes a few
megabytes on the host until it fills. Your own images are only read. An
installed disk is replaced only with `--reset`, and every file on it is lost.

## The download

`tools/msdos_download.py` gets the CD from
[WinWorld](https://winworldpc.com/download/40c2bd6b-6618-c39a-11c3-a4e284a2c3a5).
It tries the mirrors on that page one after the other and takes only the archive
with the pinned SHA-256. The image stays as `dos71cd.iso` in the folder
`images` of the app's data: `~/Library/Application Support/Neo-DOS`, on
Linux `~/.local/share/neo-dos`. The app and every checkout use it from there,
so the site is asked only once; a missing or damaged image is downloaded again.

When no mirror sends the archive, the app says why and asks for your image.
`neo.py setup` ends with the reason and exit code 3; give it `--iso` then. With an image of your own nothing is downloaded.
`NEO98_MSDOS_URL` names another page, for tests.

## What the setup does

`tools/setup_msdos.py` makes the "Full installation" of the installer without
its questions:

1. It takes the files out of the packages on the CD and puts them where
   the installer puts them: the system in `C:\`, the rest in `C:\DOS71`.
2. It changes `CONFIG.SYS`, `AUTOEXEC.BAT` and `MSDOS.SYS` as the installer
   does with its default answers.
3. It starts MS-DOS from a changed copy of the CD's boot disk. The installer's programs
   `GDISK` and `BOOTPART` write the two boot records.
4. It puts Volkov Commander, an add-on on the CD, into `C:\VC` and adds that to
   the `PATH` in `CONFIG.SYS`. The editor inside this version, 4.99.08, is
   unfinished and switched off, and says "Can't find the file" for every file.
   `C:\VC\VCEDIT.EXT` therefore gives F4 and Shift+F4 to `EDIT`.
5. It starts MS-DOS from the new disk and switches it off again. Only a disk
   that passed this takes its place in `build/msdos71`.

Differences from the installer's defaults:

- No start logo, and no delay before the start.
- The line for the country settings in `CONFIG.SYS` is active, for the USA.
- `NEOSHARE.COM` is loaded for the shared folder ([MSDOS.md](MSDOS.md)).
- `DRVSPACE.BIN` is in `C:\DOS71`, not in `C:\`. In the root MS-DOS would load
  it at every start, and the disk is not compressed.

The two installation disks have the same MS-DOS but no add-ons, so with them
there is no Volkov Commander. With `--floppy1` alone there also is no EDIT,
SCANDISK, QBASIC, MSD, HELP, DOSSHELL, MEMMAKER and ANSI.SYS.

## Tests

`tools/test_msdos_boot.py` needs no file of MS-DOS, nor does
`test_msdos_download.py`, which has a server of its own. `test_msdos_window.py`
needs none for its first part, nor do `test_msdos_states.py` and
`test_msdos_network.py`; the latter also takes a folder with a packet driver and
mTCP from `NEO98_MSDOS_NET`. `test_msdos_gate.py`, `test_msdos_setup.py` and
`test_msdos_share.py` take the disks from the folder `NEO98_MSDOS_IMAGES`, by
default `tmp/msdos7.1` with `disk1.img` and `disk2.img`, and skip without them.
With `dos71cd.iso` beside them, `test_msdos_setup.py` and `test_msdos_app.py` also
install from the CD.
`test_msdos_app.py` packages the app and starts it with an empty home; without
the disks it only checks the package.
`tools/msdos_run.cpp` starts the machine without a window and works through a
list of steps: wait for a text, type, change a disk.
