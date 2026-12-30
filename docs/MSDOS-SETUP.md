# Installing MS-DOS 7.1

Neo-DOS starts the unofficial MS-DOS 7.1, the DOS under Windows 98, from a disk
image, which it makes from the two installation disks. Neo-DOS contains nothing
of them; the setup downloads them. The app does all this at its first start
([MSDOS.md](MSDOS.md)); in a checkout:

```sh
brew install mtools          # Linux: sudo apt install mtools
python3 neo.py setup
python3 neo.py setup --floppy1 disk1.img --floppy2 disk2.img   # from your own images
```

The result is `build/msdos71/c.img`, a FAT32 disk of 2 GB that takes a few
megabytes on the host until it fills. Your own images are only read. An
installed disk is replaced only with `--reset`, and every file on it is lost.

## The download

`tools/msdos_download.py` gets the disks from
[WinWorld](https://winworldpc.com/download/40c395e2-8093-c2a9-18c3-9a11c3a4efbf).
It tries the mirrors on that page one after the other and takes only the archive
with the pinned SHA-256. Both disks stay as `disk1.img` and `disk2.img` in the
folder `images` of the app's data: `~/Library/Application Support/Neo-DOS`, on
Linux `~/.local/share/neo-dos`. The app and every checkout use them from there,
so the site is asked only once; a missing or damaged image is downloaded again.

When no mirror sends the archive, the app says why and asks for your images.
`neo.py setup` ends with the reason and exit code 3; give it `--floppy1` and
`--floppy2` then. With images of your own nothing is downloaded.
`NEO98_MSDOS_URL` names another page, for tests.

## What the setup does

`tools/setup_msdos.py` makes the "Full installation" of the installer without
its questions:

1. It takes the files out of the packages on the disks and puts them where
   the installer puts them: the system in `C:\`, the rest in `C:\DOS71`.
2. It changes `CONFIG.SYS`, `AUTOEXEC.BAT` and `MSDOS.SYS` as the installer
   does with its default answers.
3. It starts MS-DOS from a changed copy of disk 1. The installer's programs
   `GDISK` and `BOOTPART` write the two boot records.
4. It starts MS-DOS from the new disk and switches it off again. Only a disk
   that passed this takes its place in `build/msdos71`.

Differences from the installer's defaults:

- No start logo, and no delay before the start.
- The line for the country settings in `CONFIG.SYS` is active, for the USA.
- `NEOSHARE.COM` is loaded for the shared folder ([MSDOS.md](MSDOS.md)).
- `DRVSPACE.BIN` is in `C:\DOS71`, not in `C:\`. In the root MS-DOS would load
  it at every start, and the disk is not compressed.

With `--floppy1` alone there is no EDIT, SCANDISK, QBASIC, MSD, HELP, DOSSHELL,
MEMMAKER and ANSI.SYS.

## Tests

`tools/test_msdos_boot.py` needs no file of MS-DOS, nor does
`test_msdos_download.py`, which has a server of its own. `test_msdos_window.py`
needs none for its first part, nor do `test_msdos_states.py` and
`test_msdos_network.py`; the latter also takes a folder with a packet driver and
mTCP from `NEO98_MSDOS_NET`. `test_msdos_gate.py`, `test_msdos_setup.py` and
`test_msdos_share.py` take the disks from the folder `NEO98_MSDOS_IMAGES`, by
default `tmp/msdos7.1` with `disk1.img` and `disk2.img`, and skip without them.
`test_msdos_app.py` packages the app and starts it with an empty home; without
the disks it only checks the package.
`tools/msdos_run.cpp` starts the machine without a window and works through a
list of steps: wait for a text, type, change a disk.
