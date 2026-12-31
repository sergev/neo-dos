Neo-DOS, for MS-DOS 7.1, Linux x86_64

Run ./AppRun. The first start downloads the installation CD of MS-DOS 7.1 from
winworldpc.com; this package contains nothing of MS-DOS. When the site does not
answer it asks for an image of the CD, or of the two installation disks, with
zenity or kdialog. Without a desktop dialog: ./AppRun --setup dos71cd.iso

The disk is ~/.msdos/c.vhd, its saved states are beside it.
Drive H: is your home folder; Ctrl+Alt+H chooses another one, Ctrl+Alt+O inserts a floppy disk,
Ctrl+Alt+S and L save and load a state, Ctrl+Alt+Enter is full screen.
./AppRun --help lists the options.

Neo-DOS is licensed under the GPL version 2 or later (COPYING); docs/Third-party.md
names the other parts.
