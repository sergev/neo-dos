// SPDX-License-Identifier: GPL-2.0-or-later
// The machine MS-DOS runs on, as the rest of the program sees it. It is DOSBox
// Pure behind the libretro API; src/machine/host_dos_vm.cpp implements this interface
// and needs no window, so the setup and the tests use it as well.
#pragma once
namespace DosVm
{
// A disk image in a drive: A and B floppies, C to F hard disks, or a CD image.
struct Disk
{
    char letter = 0;
    char path[1024] = {};
    // What the guest writes stays in memory and ends with the machine.
    bool read_only = false;
    bool cdrom = false;
};
constexpr unsigned DiskCapacity = 8;
struct Launch
{
    // Extended memory in megabytes; conventional memory is always 640 KB.
    unsigned memory_mb = 16;
    // "name=value" lines in the names of the machine (sblaster_type=sbpro2).
    char options[2048] = {};
    // 'A' or 'C': the machine starts from this disk, as a PC does.
    char boot_drive = 0;
    Disk disks[DiskCapacity];
    // A folder of the host MS-DOS sees as a drive once it has loaded
    // NEOSHARE.COM; empty for none.
    char share[1024] = {};
};
// A picture of the screen. XRGB8888 rows without padding; the pointer is
// the provider's and stays valid until the next NewFrame call of that session.
struct Frame
{
    const unsigned *pixels = nullptr;
    unsigned width = 0, height = 0;
    // Raised with every new picture; a caller compares it with the one it
    // last copied.
    unsigned serial = 0;
};
struct Session;
struct Provider
{
    void *owner = nullptr;
    // Starts a machine. Null on refusal, with the reason in `error`. Every
    // Start is a machine of its own; several run at once.
    Session *(*Start)(void *owner, const Launch &, char *error, unsigned capacity) = nullptr;
    void (*Stop)(void *owner, Session *) = nullptr;
    // The newest picture, when its serial differs from `seen`.
    bool (*NewFrame)(void *owner, Session *, unsigned seen, Frame &out) = nullptr;
    // A key pressed or released: the PC scancode of set 1 and the extended bit
    // name it; the virtual key is for a key without a scancode.
    void (*Key)(void *owner, Session *, unsigned virtual_key, unsigned scancode, bool extended,
                bool down) = nullptr;
    // A mouse step, a place on the picture in 1/65536 of its width and
    // height, and the button state, bit 0 left, bit 1 right, bit 2 middle. The
    // PS/2 mouse of the machine only knows the steps.
    void (*Mouse)(void *owner, Session *, int dx, int dy, unsigned x, unsigned y, unsigned buttons) = nullptr;
    // Mixed sound of the machine, 44100 stereo frames a second, signed 16
    // bit, into `out`; answers how many frames it wrote.
    unsigned (*Audio)(void *owner, Session *, short *out, unsigned frames) = nullptr;
    // Whether the machine has stopped, and whether it crashed, with the text.
    bool (*Finished)(void *owner, Session *, bool &crashed, char *message, unsigned capacity) = nullptr;
    // OEM text the machine types, any length: it fills the BIOS keyboard buffer
    // as the program reads. CR LF, LF and CR end a line alike.
    void (*PasteText)(void *owner, Session *, const char *text) = nullptr;
    // The text screen after the last frame: columns, rows and
    // character/attribute words of page 0; false in a graphics mode.
    bool (*ScreenText)(void *owner, Session *, unsigned &columns, unsigned &rows, unsigned short *cells,
                       unsigned capacity) = nullptr;
    void (*Pause)(void *owner, Session *, bool paused) = nullptr;
    // Another disk in a floppy or CD-ROM drive; an empty path takes the disk
    // out. False with the reason when the image cannot be used, and the drive
    // then keeps its disk.
    bool (*ChangeDisk)(void *owner, Session *, const Disk &, char *error, unsigned capacity) = nullptr;
};
void SetProvider(const Provider *);
const Provider *Current();
constexpr unsigned AudioRate = 44100;
// The machine produces sound beside its pictures. The provider keeps at most
// 250 ms for the window to take; after a stalled consumer, old sound must
// not trail the live picture. The window plays it at the sound card's pace
// with a short target of its own (src/window/sound_pacer.h).
constexpr unsigned AudioQueueFrames = AudioRate / 4;
} // namespace DosVm
