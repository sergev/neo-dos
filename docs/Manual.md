# Neo-DOS manual

`neo-dos` opens a window with a PC that starts MS-DOS 7.1 from a
disk image. [Installation.md](Installation.md) says how to make that image.

```sh
cd build                                   # after make
./neo-dos                                  # the installed disk; the first start installs it
./neo-dos --install                        # only install, without a window
./neo-dos --floppy game1.img --floppy game2.img
./neo-dos --cdrom game.iso
./neo-dos --share ~/dosfiles               # drive H: is this folder, not your home
./neo-dos --state latest                   # go on from the last saved state
./neo-dos --boot a --floppy disk1.img --floppy disk2.img   # the original installer
```

The kernel, `COMMAND.COM`, the drivers and all programs are the original
code. DOSBox Pure provides the PC: processor, BIOS, VGA, Sound Blaster, IDE.
Its own DOS only loads the boot sector.

## Options

| Option | |
| --- | --- |
| `--floppy IMAGE` | a floppy disk for drive A:; give it several times for a set of disks |
| `--cdrom IMAGE` | a CD-ROM for drive D: |
| `--disk IMAGE`, `--disk-read-only IMAGE` | a hard disk instead of the installed one; up to four, C: to F: |
| `--boot A`, `--boot C` | the drive MS-DOS starts from |
| `--share FOLDER`, `--no-share` | another folder as drive H:, or none ([below](#the-shared-folder)) |
| `--state latest`, `NAME` or `FOLDER` | go on from a saved state ([below](#saved-states)) |
| `--memory MB` | the memory of the machine, 32 MB without it |
| `--machine NAME=VALUE` | a setting of the machine, such as `cycles` ([Speed](#speed)) or `modem` ([Network](#network)) |
| `--no-network` | no network card |
| `--scale N` | a window of N times 480 lines, 1 to 8 |
| `--fullscreen` | start in full screen |
| `--verbose` | print what the machine reports |
| `--setup IMAGE` | at the first start: install from your own image of the CD, or given twice, of the two installation disks |
| `--install` | only install, without a window; [Installation.md](Installation.md) has its options |

## The app

`make` makes `build/Neo-DOS.app`, on Linux
`build/Neo-DOS.AppDir` and a `.tar.gz` of it. It needs no Homebrew, no Python
and no checkout on the computer where it runs. The first start
downloads the installation CD from WinWorld and installs MS-DOS from it
in a few seconds; the package itself contains nothing of MS-DOS. When the
download fails, it asks for an image of the CD, or of the two installation disks.

The disk, its saved states, the downloaded image and the choice of the shared folder are in
`~/.msdos`, which the app and the programs built in a checkout have in common.
Deleting `c.vhd` there, with everything on it, makes the next start install again,
without another download.
The options above work with the app too, after
`Neo-DOS.app/Contents/MacOS/neo-dos` or `AppRun`, and
`--setup dos71cd.iso` installs from your own image.

On Linux the dialogs for files need `zenity` or `kdialog`; without them, other
dialogs may have small text on a display with a high resolution. The app is signed
ad hoc and does not update itself.

On the Mac `make pkg` makes an installer of the app, `build/Neo-DOS.pkg`. Open it
to install Neo-DOS into `/Applications`; it asks for the password of an
administrator and replaces an older Neo-DOS there. It is not signed, so macOS
blocks a copy that was downloaded: after the first attempt, allow it in System
Settings > Privacy & Security with "Open Anyway". To remove Neo-DOS, delete
`/Applications/Neo-DOS.app`, and `~/.msdos` too if you no longer need the
installed disk and its saved states.

## Keys, mouse and disks

A click in the window gives the mouse to MS-DOS, because its PS/2 mouse only
knows steps, not places. Control+Option (Linux: Ctrl+Alt) takes it back.

On the Mac everything is in the menu bar. These keys work on both systems:

| Ctrl+Alt+ | |
| --- | --- |
| Enter | full screen |
| N | the next of the floppy disks given with `--floppy` |
| O | choose a floppy disk image |
| E | eject the floppy disk |
| H | choose the shared folder |
| V, C | paste the clipboard; copy the text on the screen |
| P | pause |
| S, L | save a state; load the newest one |
| Home | restart the machine, also when MS-DOS hangs |

A disk image dropped on the window goes into drive A:, an ISO, CUE or CHD file into
the CD-ROM drive. `SHUTDOWN S` in MS-DOS switches the machine off and closes
the window.

## The shared folder

Your home folder is drive H: in MS-DOS. MS-DOS programs can change and delete
what is in it, as any other program can; `--share FOLDER`, or Share a Folder in
the menu Disks, gives them another folder instead, and `--no-share` or Stop
Sharing none. The menu takes effect at the next start of MS-DOS, and the app
remembers it. Both sides see each other's changes at once. `NEOSHARE.COM`,
which the setup puts into `AUTOEXEC.BAT`, makes the drive; `NEOSHARE X:` takes
another letter. It also halts the processor while MS-DOS only waits for a key,
so that a machine at its prompt costs the host next to nothing.

- Long file names work as on C:, in `COMMAND.COM`, `EDIT` and every other program
  that knows them: `TYPE "H:\My long name.txt"`. Volkov Commander
  shows them too. Older programs, `XCOPY` among them, see the alias `MYLONG~1.TXT`, and a file they make
  has an 8.3 name in capitals.
- A character that MS-DOS or code page 437 does not have appears as `_`.
- A disk installed before long names were added needs the new `NEOSHARE.COM` in
  `C:\DOS71`; with the old one H: works with 8.3 names.
- Files whose name begins with a dot are hidden from MS-DOS, and so are files
  of more than 4 GB.
- Of the attributes only read-only exists.
- H: is no disk: FORMAT, CHKDSK, SCANDISK and disk editors do not work on it.

`NEOSHARE.COM` is a network redirector (INT 2Fh AH=11h), and answers the calls
for long names (INT 21h AH=71h) for its drive, before `DOSLFN` does for the
others. It hands every call to `src/dosbox/share.inc` in the machine,
and `src/machine/share.h` does the work on the host.

## Saved states

A state is the whole machine at one moment, in the middle of a game or of a
command line. Save State and Load State are in the menu Machine, and Ctrl+Alt+S and L do it
on both systems; the states are folders in `states` beside the image of drive C:, and deleting such a folder
deletes the state.

- **Loading a state also puts the disks back**, because the memory of MS-DOS
  knows what was on them. Files written to C: since then are gone from it. The
  disk as it was before the load is kept as `c.vhd.before-load`, until the next
  load. The same holds for a floppy MS-DOS can write to.
- The files of the shared folder belong to the host. They are not saved and
  not put back.
- Network connections do not outlive the machine that made them. After a load
  the programs of the state are told that theirs are closed.
- A state holds a copy of the disk. On APFS, and on Btrfs and XFS, it takes only
  the space of what changes; elsewhere it takes as much as the files on the disk.
- After an update of the emulated machine older states cannot be loaded. Neo-DOS
  says so and changes nothing.

`src/machine/states.h` does all this.

## Network

The machine has a network card, an NE2000 at port 300h with IRQ 10. MS-DOS needs
a packet driver for it, which neither the installation disks nor Neo-DOS contain;
the one of Crynwr works, and the programs of mTCP are a good start:

```bat
NE2000 0x60 10 0x300
SET MTCPCFG=C:\NET\TCP.CFG
DHCP
HTGET http://example.com/
```

`TCP.CFG` needs the line `PACKETINT 0x60`. DHCP gives the machine the address
10.0.2.15. It reaches the internet through the host, as behind a home router;
nothing outside can reach it. The host itself is 10.0.2.2, with every server
that listens there, also one that only listens on localhost. `--no-network`
leaves the card out.

A modem on a serial port is there for terminal programs:
`--machine modem=com1`, and `ATD"host:port"` dials.
[Network.md](Network.md) describes the modem and the router.

## Speed

The machine is a Pentium of 100 MHz, whatever `CONFIG.SYS` loads. For another
speed give DOSBox Pure's number of it: `--machine cycles=7800` is a 386 of
33 MHz, `--machine cycles=max` all the host can do.

## Disk images

- What MS-DOS writes is in the image at once. Closing the window loses only
  what a program has not written yet.
- An image is locked while it is in a drive. A second machine that wants to
  write to it is refused.
- An image file without write permission can be used, but what MS-DOS writes
  to it is gone when the machine ends.
