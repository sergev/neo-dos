# MS-DOS 7.1

`neo-dos` opens a window with a PC that starts MS-DOS 7.1 from a
disk image. [MSDOS-SETUP.md](MSDOS-SETUP.md) says how to make that image.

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

On Linux the dialogs for files need `zenity` or `kdialog`. The app is signed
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

A disk image dropped on the window goes into drive A:, an ISO or CUE file into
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
others. It hands every call to `tools/dosbox_pure_share.inc` in the machine,
and `tools/msdos_share.h` does the work on the host.

## Saved states

A state is the whole machine at one moment, in the middle of a game or of a
command line. Save State and Load State are in the menu Machine; the states are
folders in `states` beside the image of drive C:, and deleting such a folder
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

`tools/msdos_states.h` does all this.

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
[DOS-NETWORK.md](DOS-NETWORK.md) describes the modem and the router.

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

## How it fits together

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
