# MS-DOS 7.1

`python3 neo98.py dos` opens a window with a PC that starts MS-DOS 7.1 from a
disk image. [MSDOS-SETUP.md](MSDOS-SETUP.md) says how to make that image.

```sh
python3 neo98.py dos                                  # the installed disk
python3 neo98.py dos --floppy game1.img --floppy game2.img
python3 neo98.py dos --cdrom game.iso
python3 neo98.py dos --boot a --floppy disk1.img --floppy disk2.img   # the original installer
```

The kernel, `COMMAND.COM`, the drivers and all programs are the original
code. DOSBox Pure provides the PC: processor, BIOS, VGA, Sound Blaster, IDE.
Its own DOS only loads the boot sector.

## Keys, mouse and disks

A click in the window gives the mouse to MS-DOS, because its PS/2 mouse only
knows steps, not places. Control+Option (Linux: Ctrl+Alt) takes it back.

On the Mac everything is in the menu bar. These keys work on both systems:

| Ctrl+Alt+ | |
| --- | --- |
| Enter | full screen |
| N | the next of the floppy disks given with `--floppy` |
| E | eject the floppy disk |
| V, C | paste the clipboard; copy the text on the screen |
| P | pause |
| Home | restart the machine, also when MS-DOS hangs |

A disk image dropped on the window goes into drive A:, an ISO or CUE file into
the CD-ROM drive. `SHUTDOWN S` in MS-DOS switches the machine off and closes
the window.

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
| `tools/neo98_dos.cpp`, `tools/msdos_menu*` | The window, keyboard, mouse, sound and the Mac's menu bar |
| `src/dos_vm.h`, `tools/host_dos_vm.cpp` | The machine as the host sees it; `Launch::boot_drive` starts it from a disk |
| `tools/dosbox_pure_boot.inc` | The core's side: disks, IDE controllers, restart and power off |
| `tools/msdos_run.cpp`, `tools/msdos_script.h` | The machine without a window, for the setup and the tests |
| `tools/setup_msdos.py`, `tools/msdos_images.py` | The setup and the installation disks |
