// SPDX-License-Identifier: GPL-2.0-or-later
// What the host and the DOSBox Pure core say to each other beside the libretro
// API. tools/build_dosbox_pure.py copies this file into the patched clone of
// the core as neo98_dbp.h; tools/host_dos_vm.cpp includes it from here. It is
// plain C++ without a DOSBox or libretro type, so both sides can include it.
// Memory size, machine type and cycles go through the core options.
#pragma once

// The shared folder (tools/dosbox_pure_share.inc, tools/msdos_share.h). Every call
// comes on the DOS thread. Paths are DOS paths below the root of the drive,
// "GAMES\\OMF\\OMF.EXE"; the root itself is "". The numbers returned are DOS
// error codes (2, 3, 5, 32, 80, 145, 183), zero for success.
struct Neo98DbpEntry
{
    char name[13] = {};            // the 8.3 name
    char long_name[256] = {};      // the long name (INT 21h AX=71xxh)
    unsigned attributes = 0, size = 0, date = 0, time = 0;
};
struct Neo98DbpFiles
{
    void *owner = nullptr;
    bool (*find)(void *owner, const char *path, Neo98DbpEntry &out) = nullptr;
    bool (*child)(void *owner, const char *directory, unsigned index, Neo98DbpEntry &out) = nullptr;
    unsigned (*read)(void *owner, const char *path, unsigned offset, void *buffer, unsigned size, unsigned &done) = nullptr;
    unsigned (*write)(void *owner, const char *path, unsigned offset, const void *buffer, unsigned size, unsigned &done) = nullptr;
    unsigned (*resize)(void *owner, const char *path, unsigned size) = nullptr;
    unsigned (*create)(void *owner, const char *path, unsigned attributes, bool directory) = nullptr;
    unsigned (*remove)(void *owner, const char *path, bool directory) = nullptr;
    unsigned (*rename)(void *owner, const char *from, const char *to) = nullptr;
    unsigned (*set_time)(void *owner, const char *path, unsigned date, unsigned time) = nullptr;
    // A file is open, or closed again: nobody removes or renames it meanwhile.
    void (*retain)(void *owner, const char *path) = nullptr;
    void (*release)(void *owner, const char *path) = nullptr;
    void (*space)(void *owner, unsigned long long &total, unsigned long long &available) = nullptr;
    unsigned (*set_attributes)(void *owner, const char *path, unsigned attributes) = nullptr;
    char label[12] = {};
};

// A disk of a machine that starts an operating system of its own
// (tools/dosbox_pure_boot.inc): an image file in a drive. A and B are
// floppies, C to F hard disks; a CD image names the letter the core keeps it
// under, the guest's own CD-ROM driver gives it another.
struct Neo98DbpDisk
{
    char letter = 0;
    char path[1024] = {};          // empty: a floppy or CD-ROM drive without a disk
    bool read_only = false;        // writes stay in memory and end with the machine
    bool cdrom = false;
    bool changed = false;          // set by the host with disks_changed
};

struct Neo98DbpState
{
    static constexpr unsigned DiskCapacity = 8;
    // 'A' or 'C': the machine starts from this disk. A restart by the guest
    // boots again; a power off sets `finished`.
    char boot_drive = 0;
    Neo98DbpDisk disks[DiskCapacity];
    // Another disk in a floppy or CD-ROM drive while the machine runs: the
    // host writes `disks` between two frames and sets this last.
    volatile bool disks_changed = false;
    // Set by the host before the start of a machine that is to take a saved
    // state: its MS-DOS begins to start until the state is in, and what it
    // writes to the disks, which are the state's already, is dropped.
    volatile bool hold_disk_writes = false;
    // The machine has a network card, an NE2000 at 300h with IRQ 10. Its
    // frames go through packet_send and packet_receive below, with the
    // address packet_mac.
    bool network_card = false;
    // The shared folder, or null: called on the DOS thread, with paths below its root.
    const Neo98DbpFiles *share = nullptr;
    // Set by the host before retro_load_game. While it is clear the core
    // behaves as upstream.
    bool active = false;
    // Written by the core: the program its own DOS runs, eight characters,
    // "DOSBOX" until BOOT has started.
    char running_program[9] = {};
    // Written by the core: the machine has stopped, also after a crash.
    bool finished = false;
    bool crashed = false;
    char crash_message[256] = {};
    // Paste: OEM text with carriage returns for the line ends. The host
    // writes the characters and then `paste_tail`, the core reads them and
    // then `paste_head`, both with release and acquire; a longer text waits
    // in the host until there is room.
    char paste_text[4096] = {};
    volatile unsigned paste_head = 0, paste_tail = 0;
    // The text screen after each frame, when the machine is in a text mode:
    // columns, rows and the character/attribute words of page 0, for the
    // window's Copy. Zero columns in a graphics mode.
    unsigned text_columns = 0, text_rows = 0;
    unsigned short text_cells[80 * 50];
    // The serial ports (port 0 is COM1 at 3F8h). Set by the host before
    // retro_load_game. A port the host is attached to gets a 16550 whose
    // line is the host's (tools/dosbox_pure_serial.inc); the others stay as
    // the core has them. All are called on the DOS thread.
    bool (*serial_attached)(void *owner, unsigned port) = nullptr;
    unsigned (*serial_read)(void *owner, unsigned port, unsigned char *out, unsigned capacity) = nullptr;
    void (*serial_write)(void *owner, unsigned port, const unsigned char *data, unsigned count) = nullptr;
    unsigned (*serial_lines)(void *owner, unsigned port) = nullptr;
    void (*serial_control)(void *owner, unsigned port, bool dtr, bool rts, bool line_break) = nullptr;
    void (*serial_configure)(void *owner, unsigned port, unsigned baud, unsigned data_bits, unsigned parity,
                             unsigned stop_bits) = nullptr;
    void *serial_owner = nullptr;
    // The line of the network card. Set by the host before retro_load_game.
    // send hands the host a frame the program sends; receive answers the next
    // frame for the machine and its length, zero when none waits, and never
    // waits. Both are called on the DOS thread.
    unsigned char packet_mac[6] = {};
    void (*packet_send)(void *owner, const unsigned char *frame, unsigned length) = nullptr;
    unsigned (*packet_receive)(void *owner, unsigned char *out, unsigned capacity) = nullptr;
    void *packet_owner = nullptr;
    // Saved states. Written by the core after every
    // retro_serialize and retro_unserialize: the error of its archive
    // (DBPArchive::EError, zero for none), the number that goes with it
    // (the machine type or the megabytes of the state) and its warnings.
    unsigned state_error = 0, state_error_info = 0, state_warnings = 0;
    // A state was asked for while the machine stood inside a call of its own
    // DOS or BIOS that had to let the program run in between (a page fault
    // of a DOS extender in the middle of a read, an interrupt the BIOS
    // called): the frame of that call on the DOS thread's stack is no part
    // of a state, and a state taken there crashes when it is loaded. The core refuses it and says so here; the host asks again
    // at the next frame.
    unsigned state_busy = 0;
};
// Called by the patched retro_run before every frame, while the thread of the machine stands.
void DBP_Neo98FrameHook();
// Defined in the patched src/ints/int10.cpp: the text screen of page 0.
bool DBP_Neo98TextScreen(unsigned *columns, unsigned *rows, unsigned short *cells, unsigned capacity);

// The one state of the core. Defined in the patched dosbox_pure_libretro.cpp.
Neo98DbpState *DBP_Neo98State();
bool DBP_Neo98Active();
