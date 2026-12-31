// SPDX-License-Identifier: GPL-2.0-or-later
// DOSBox Pure as the machine of MS-DOS, over the libretro API.
// See host_dos_vm.h for the interface.
//
// Sessions. The core keeps its machine in globals (cmake/DosboxPure.cmake). On
// Linux it is linked into the program, which therefore runs one machine at a
// time. On macOS every session runs on an image of its own: the core is a
// dynamic library, LoadDosCore copies it to a private path per session slot and
// opens the copy, which gives the slot its own globals in the same process. The
// libretro callbacks carry no context, so each slot hands the core callbacks
// of its own that lead to its Machine.
// Threads. The core starts its own thread for the DOS machine inside
// retro_load_game and synchronises it with retro_run through two semaphores:
// every retro_run hands the machine one frame of time and collects the
// picture and the sound of the frame before. retro_run therefore has to be
// called at the frame rate of the emulated video mode, 70 times a second for
// 320x200, and it must not be called from a guest fiber, because it waits for
// the machine. The runner thread of this file does exactly that and nothing
// else. Everything the guest touches is a copy behind a mutex.
#include "host_dos_vm.h"
#include "../src/sound_synth.h"
#include "dosbox_pure_host.h"
#include "host_ethernet.h"
#include "host_modem.h"
#include "msdos_share.h"
#include "../third_party/dosbox-pure/libretro-common/include/libretro.h"
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <copyfile.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#endif
#include <filesystem>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <map>
#include <string>
#include <thread>
#include <vector>

#ifdef __APPLE__
#ifndef NEODOS_DOSBOX_CORE
#define NEODOS_DOSBOX_CORE "build/dosbox-pure-host/lib/libdosbox-pure.dylib"
#endif
#else
// tools/dosbox_pure_resume.inc
extern "C" size_t DBP_NeoResumeSize();
extern "C" bool DBP_NeoResumeSave(void *out, size_t size);
extern "C" int DBP_NeoResumeLoad(const void *data, size_t size, bool apply);
#if __has_feature(address_sanitizer)
// The core allocates the sector buffer of a disk with malloc and frees it with
// delete, which the sanitizer sees now that the core is part of the program. To
// correct that in the core would make every saved state unloadable.
extern "C" const char *__asan_default_options() { return "alloc_dealloc_mismatch=0"; }
#endif
#endif
#ifndef NEODOS_CORE_ID
#define NEODOS_CORE_ID "unknown"
#endif

namespace HostDosVm
{
namespace
{
Logger logger = nullptr;
// The pause of the whole machine, HostDosVm::Pause.
std::atomic<bool> machine_pause{false};
// A state waits for a machine that has not started yet (HostDosVm::StateLoad).
std::mutex awaited_lock;
std::vector<unsigned char> awaited_state;
bool state_awaited = false;
StateExtras awaited_extras; // under awaited_lock

void Log(const char *text)
{
    if (logger) logger(text);
    else fprintf(stderr, "%s\n", text);
}

void Logf(const char *format, ...)
{
    char line[1024];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(line, sizeof line, format, arguments);
    va_end(arguments);
    for (char *p = line; *p; ++p)
        if (*p == '\n' || *p == '\r') *p = ' ';
    Log(line);
}

// The number of this provider's part of a saved state (Machine::ServeState).
constexpr unsigned StateFormat = 4;

// The entry points of one image of the core.
struct Core
{
    void *handle = nullptr; // macOS: of the library
    void (*set_environment)(retro_environment_t) = nullptr;
    void (*set_video_refresh)(retro_video_refresh_t) = nullptr;
    void (*set_audio_sample)(retro_audio_sample_t) = nullptr;
    void (*set_audio_sample_batch)(retro_audio_sample_batch_t) = nullptr;
    void (*set_input_poll)(retro_input_poll_t) = nullptr;
    void (*set_input_state)(retro_input_state_t) = nullptr;
    void (*init)() = nullptr;
    void (*deinit)() = nullptr;
    bool (*load_game)(const retro_game_info *) = nullptr;
    void (*unload_game)() = nullptr;
    void (*run)() = nullptr;
    size_t (*serialize_size)() = nullptr;
    bool (*serialize)(void *, size_t) = nullptr;
    bool (*unserialize)(const void *, size_t) = nullptr;
    size_t (*resume_size)() = nullptr;
    bool (*resume_save)(void *, size_t) = nullptr;
    int (*resume_load)(const void *, size_t, bool) = nullptr;
    void (*get_system_av_info)(retro_system_av_info *) = nullptr;
    NeoDbpState *(*state)() = nullptr;
};

#ifdef __APPLE__
// The seam of the sessions: an image of the core of its own for `slot`. The
// library is copied to a private file and opened from there, because dyld
// hands out the image it has already loaded for the same file; the copy is
// removed once it is open. NEODOS_DOSBOX_CORE in the environment names
// another library. The image stays loaded for the life of the process and
// the slot uses it again for its next session.
bool LoadDosCore(unsigned slot, Core &core, char *error, unsigned capacity)
{
    if (core.handle) return true;
    const char *library = getenv("NEODOS_DOSBOX_CORE");
    std::string packaged;
    if (!library || !*library) {
        char executable[4096] = {}; uint32_t size = sizeof executable;
        if (!_NSGetExecutablePath(executable, &size)) {
            // A game-machine restart executes its launcher symlink. Resolve it
            // before looking beside the host or inside the app bundle.
            std::error_code path_error;
            const auto resolved = std::filesystem::canonical(executable, path_error);
            const auto base = (path_error ? std::filesystem::path(executable) : resolved).parent_path();
            for (const char *relative : {"../Frameworks/libdosbox-pure.dylib", "dosbox-pure-host/lib/libdosbox-pure.dylib",
                                         "../dosbox-pure-host/lib/libdosbox-pure.dylib"}) {
                const auto candidate = base / relative;
                if (std::filesystem::is_regular_file(candidate)) { packaged = candidate.string(); break; }
            }
        }
    }
    if (!library || !*library) library = packaged.empty() ? NEODOS_DOSBOX_CORE : packaged.c_str();
    const char *temporary = getenv("TMPDIR");
    char copy[1024];
    snprintf(copy, sizeof copy, "%s/neo-dos-core-%d-%u.dylib", temporary && *temporary ? temporary : "/tmp", (int)getpid(), slot);
    for (char *p = copy; *p; ++p)
        if (p[0] == '/' && p[1] == '/') memmove(p, p + 1, strlen(p));
    unlink(copy);
    if (copyfile(library, copy, nullptr, COPYFILE_DATA))
    {
        snprintf(error, capacity, "the DOS machine %s could not be copied to %s: %s", library, copy, strerror(errno));
        return false;
    }
    core.handle = dlopen(copy, RTLD_NOW | RTLD_LOCAL);
    unlink(copy);
    if (!core.handle)
    {
        snprintf(error, capacity, "the DOS machine could not be loaded: %s", dlerror());
        return false;
    }
    bool okay = true;
    auto bind = [&](auto &field, const char *name) {
        field = reinterpret_cast<std::remove_reference_t<decltype(field)>>(dlsym(core.handle, name));
        if (!field) okay = false;
    };
    bind(core.set_environment, "retro_set_environment");
    bind(core.set_video_refresh, "retro_set_video_refresh");
    bind(core.set_audio_sample, "retro_set_audio_sample");
    bind(core.set_audio_sample_batch, "retro_set_audio_sample_batch");
    bind(core.set_input_poll, "retro_set_input_poll");
    bind(core.set_input_state, "retro_set_input_state");
    bind(core.init, "retro_init");
    bind(core.deinit, "retro_deinit");
    bind(core.load_game, "retro_load_game");
    bind(core.unload_game, "retro_unload_game");
    bind(core.run, "retro_run");
    bind(core.serialize_size, "retro_serialize_size");
    bind(core.serialize, "retro_serialize");
    bind(core.unserialize, "retro_unserialize");
    bind(core.resume_size, "DBP_NeoResumeSize");
    bind(core.resume_save, "DBP_NeoResumeSave");
    bind(core.resume_load, "DBP_NeoResumeLoad");
    bind(core.get_system_av_info, "retro_get_system_av_info");
    bind(core.state, "_Z12DBP_NeoStatev");
    if (!okay)
    {
        snprintf(error, capacity, "the DOS machine lacks an entry point");
        dlclose(core.handle);
        core = Core();
        return false;
    }
    Logf("DOSVM core image slot=%u", slot);
    return true;
}
#else
// The core is part of the program; there is one slot.
bool LoadDosCore(unsigned, Core &core, char *, unsigned)
{
    core.set_environment = retro_set_environment;
    core.set_video_refresh = retro_set_video_refresh;
    core.set_audio_sample = retro_set_audio_sample;
    core.set_audio_sample_batch = retro_set_audio_sample_batch;
    core.set_input_poll = retro_set_input_poll;
    core.set_input_state = retro_set_input_state;
    core.init = retro_init;
    core.deinit = retro_deinit;
    core.load_game = retro_load_game;
    core.unload_game = retro_unload_game;
    core.run = retro_run;
    core.serialize_size = retro_serialize_size;
    core.serialize = retro_serialize;
    core.unserialize = retro_unserialize;
    core.resume_size = DBP_NeoResumeSize;
    core.resume_save = DBP_NeoResumeSave;
    core.resume_load = DBP_NeoResumeLoad;
    core.get_system_av_info = retro_get_system_av_info;
    core.state = DBP_NeoState;
    return true;
}
#endif

// The core options this host answers. Everything not listed keeps the
// default of the core. The values are the ones core_options.h names; a wrong
// value falls back to the default there as well. These are fixed: they are
// about the frontend (menus, save states, on-screen keyboard, statistics),
// the window, or parts that are not built.
struct Option
{
    const char *key, *value;
};
const Option fixed_options[] = {
    // No start menu, and `exit` at the prompt ends the machine (DBP_WantAutoShutDown).
    {"dosbox_pure_menu_time", "0"},
    // The 3dfx Voodoo is drawn by the core at the resolution of the program,
    // in software on several threads.
    {"dosbox_pure_voodoo_scale", "1"},
    {"dosbox_pure_voodoo_perf", "1"},
    // The picture stays in the pixels of the DOS mode; the window scales it.
    {"dosbox_pure_aspect_correction", "false"},
    {"dosbox_pure_overscan", "0"},
    // MS-DOS has a PS/2 mouse, which knows steps and no place: the core must
    // not make them of the place.
    {"dosbox_pure_mouse_input", "virtual"},
    // The core's modem for netplay, not that of the launch (modem=com1).
    {"dosbox_pure_modem", "null"},
    {"dosbox_pure_on_screen_keyboard", "false"},
    {"dosbox_pure_perfstats", "none"},
    // States are taken and put in by the host; no rewind.
    {"dosbox_pure_savestate", "on"},
    {"dosbox_pure_auto_mapping", "false"},
    {"dosbox_pure_conf", "false"},
    {"dosbox_pure_strict_mode", "false"},
    {"dosbox_pure_audiorate", "44100"},
    {"dosbox_pure_force60fps", "false"},
    {"dosbox_pure_bootos_ramdisk", "false"},
};
// The defaults of the options a launch may set (--machine NAME=VALUE).
const Option default_options[] = {
    // A 3dfx Voodoo with one texture unit sits in every machine, as in the
    // core; a program that does not look for it never notices.
    {"dosbox_pure_voodoo", "8mb"},
    {"dosbox_pure_machine", "svga"},
    // The core's own choice is a slow 386 in real mode and everything the host
    // has in protected mode, so EMM386 in CONFIG.SYS would decide how fast
    // MS-DOS is. It gets a Pentium of 100 MHz, fast for its time and not too
    // fast for its programs.
    {"dosbox_pure_cycles", "77000"},
    {"dosbox_pure_keyboard_layout", "us"},
    // The processor core as in DOSBox: auto takes the interpreter for real
    // mode and the dynamic recompiler for protected mode and for maximum
    // speed; dynamic always, normal never.
    {"dosbox_pure_cpu_core", "auto"},
    {"dosbox_pure_midi", "frontend"},
    // IRQ 5; the core's own default is IRQ 7.
    {"dosbox_pure_sblaster_conf", "A220 I5 D1 H5"},
};

// A launch option by its name without the prefix of the core; null when the
// launch does not name it.
bool LaunchOption(const std::string &options, const char *key, std::string &value)
{
    const char *name = strncmp(key, "dosbox_pure_", 12) ? key : key + 12;
    const size_t length = strlen(name);
    size_t at = 0;
    while (at < options.size())
    {
        size_t end = options.find('\n', at);
        if (end == std::string::npos) end = options.size();
        if (end - at > length && !options.compare(at, length, name) && options[at + length] == '=')
        {
            value.assign(options, at + length + 1, end - at - length - 1);
            return true;
        }
        at = end + 1;
    }
    return false;
}

// The RETROK code of a PC scancode of set 1, the physical key.
unsigned RetroKeyFromScancode(unsigned scan, bool extended)
{
    if (extended)
        switch (scan)
        {
        case 0x1c: return RETROK_KP_ENTER;
        case 0x1d: return RETROK_RCTRL;
        case 0x35: return RETROK_KP_DIVIDE;
        case 0x38: return RETROK_RALT;
        case 0x47: return RETROK_HOME;
        case 0x48: return RETROK_UP;
        case 0x49: return RETROK_PAGEUP;
        case 0x4b: return RETROK_LEFT;
        case 0x4d: return RETROK_RIGHT;
        case 0x4f: return RETROK_END;
        case 0x50: return RETROK_DOWN;
        case 0x51: return RETROK_PAGEDOWN;
        case 0x52: return RETROK_INSERT;
        case 0x53: return RETROK_DELETE;
        case 0x5b: return RETROK_LSUPER;
        case 0x5c: return RETROK_RSUPER;
        case 0x5d: return RETROK_MENU;
        default: break;
        }
    static const unsigned short table[0x59] = {
        RETROK_UNKNOWN, RETROK_ESCAPE, RETROK_1, RETROK_2, RETROK_3, RETROK_4, RETROK_5, RETROK_6, RETROK_7, RETROK_8, RETROK_9, RETROK_0,
        RETROK_MINUS, RETROK_EQUALS, RETROK_BACKSPACE, RETROK_TAB, RETROK_q, RETROK_w, RETROK_e, RETROK_r, RETROK_t, RETROK_y, RETROK_u,
        RETROK_i, RETROK_o, RETROK_p, RETROK_LEFTBRACKET, RETROK_RIGHTBRACKET, RETROK_RETURN, RETROK_LCTRL, RETROK_a, RETROK_s, RETROK_d,
        RETROK_f, RETROK_g, RETROK_h, RETROK_j, RETROK_k, RETROK_l, RETROK_SEMICOLON, RETROK_QUOTE, RETROK_BACKQUOTE, RETROK_LSHIFT,
        RETROK_BACKSLASH, RETROK_z, RETROK_x, RETROK_c, RETROK_v, RETROK_b, RETROK_n, RETROK_m, RETROK_COMMA, RETROK_PERIOD, RETROK_SLASH,
        RETROK_RSHIFT, RETROK_KP_MULTIPLY, RETROK_LALT, RETROK_SPACE, RETROK_CAPSLOCK, RETROK_F1, RETROK_F2, RETROK_F3, RETROK_F4, RETROK_F5,
        RETROK_F6, RETROK_F7, RETROK_F8, RETROK_F9, RETROK_F10, RETROK_NUMLOCK, RETROK_SCROLLOCK, RETROK_KP7, RETROK_KP8, RETROK_KP9,
        RETROK_KP_MINUS, RETROK_KP4, RETROK_KP5, RETROK_KP6, RETROK_KP_PLUS, RETROK_KP1, RETROK_KP2, RETROK_KP3, RETROK_KP0, RETROK_KP_PERIOD,
        RETROK_UNKNOWN, RETROK_UNKNOWN, RETROK_OEM_102, RETROK_F11, RETROK_F12};
    return scan < 0x59 ? table[scan] : RETROK_UNKNOWN;
}

// The RETROK code of a key named by its virtual key, for one without a scancode.
unsigned RetroKey(unsigned vk, unsigned scan, bool extended)
{
    if (vk >= 'A' && vk <= 'Z') return RETROK_a + (vk - 'A');
    if (vk >= '0' && vk <= '9') return RETROK_0 + (vk - '0');
    if (vk >= 0x70 && vk <= 0x7b) return RETROK_F1 + (vk - 0x70);
    if (vk >= 0x60 && vk <= 0x69) return RETROK_KP0 + (vk - 0x60);
    switch (vk)
    {
    case 0x08: return RETROK_BACKSPACE;
    case 0x09: return RETROK_TAB;
    case 0x0d: return extended ? RETROK_KP_ENTER : RETROK_RETURN;
    case 0x10: return scan == 0x36 ? RETROK_RSHIFT : RETROK_LSHIFT;
    case 0x11: return extended ? RETROK_RCTRL : RETROK_LCTRL;
    case 0x12: return extended ? RETROK_RALT : RETROK_LALT;
    case 0x13: return RETROK_PAUSE;
    case 0x14: return RETROK_CAPSLOCK;
    case 0x1b: return RETROK_ESCAPE;
    case 0x20: return RETROK_SPACE;
    // The cursor block without the extended bit is the keypad with Num Lock off.
    case 0x21: return extended ? RETROK_PAGEUP : RETROK_KP9;
    case 0x22: return extended ? RETROK_PAGEDOWN : RETROK_KP3;
    case 0x23: return extended ? RETROK_END : RETROK_KP1;
    case 0x24: return extended ? RETROK_HOME : RETROK_KP7;
    case 0x25: return extended ? RETROK_LEFT : RETROK_KP4;
    case 0x26: return extended ? RETROK_UP : RETROK_KP8;
    case 0x27: return extended ? RETROK_RIGHT : RETROK_KP6;
    case 0x28: return extended ? RETROK_DOWN : RETROK_KP2;
    case 0x0c: return RETROK_KP5;
    case 0x2c: return RETROK_PRINT;
    case 0x2d: return extended ? RETROK_INSERT : RETROK_KP0;
    case 0x2e: return extended ? RETROK_DELETE : RETROK_KP_PERIOD;
    case 0x6a: return RETROK_KP_MULTIPLY;
    case 0x6b: return RETROK_KP_PLUS;
    case 0x6d: return RETROK_KP_MINUS;
    case 0x6e: return RETROK_KP_PERIOD;
    case 0x6f: return RETROK_KP_DIVIDE;
    case 0x90: return RETROK_NUMLOCK;
    case 0x91: return RETROK_SCROLLOCK;
    case 0xa0: return RETROK_LSHIFT;
    case 0xa1: return RETROK_RSHIFT;
    case 0xa2: return RETROK_LCTRL;
    case 0xa3: return RETROK_RCTRL;
    case 0xa4: return RETROK_LALT;
    case 0xa5: return RETROK_RALT;
    case 0xba: return RETROK_SEMICOLON;
    case 0xbb: return RETROK_EQUALS;
    case 0xbc: return RETROK_COMMA;
    case 0xbd: return RETROK_MINUS;
    case 0xbe: return RETROK_PERIOD;
    case 0xbf: return RETROK_SLASH;
    case 0xc0: return RETROK_BACKQUOTE;
    case 0xdb: return RETROK_LEFTBRACKET;
    case 0xdc: return RETROK_BACKSLASH;
    case 0xdd: return RETROK_RIGHTBRACKET;
    case 0xde: return RETROK_QUOTE;
    case 0xe2: return RETROK_OEM_102;
    default: return RETROK_UNKNOWN;
    }
}

struct KeyEvent
{
    unsigned key;
    bool down;
};
// Key events given to the machine in one frame (Machine::Loop): with the
// extended prefix two bytes each, they fit the keyboard controller's buffer.
constexpr size_t KeyEventsPerFrame = 8;
// The callbacks a slot hands to its image of the core; they lead to the
// Machine of the slot (Slot<N> below).
struct SlotCallbacks
{
    retro_environment_t environment;
    retro_video_refresh_t video;
    retro_audio_sample_batch_t audio;
    retro_input_state_t input;
    bool (*midi_write)(uint8_t, uint32_t);
};
#ifdef __APPLE__
constexpr unsigned MaxSessions = 8;
#else
constexpr unsigned MaxSessions = 1; // the core is linked in once
#endif
extern const SlotCallbacks slot_callbacks[MaxSessions];

// One machine: a slot with its own image of the core.
class Machine
{
  public:
    unsigned slot = 0;
    bool in_use = false;
    Core core;
    // A modem on a COM port that dials the internet (tools/host_modem.h) and a
    // network card whose frames go to a router of the host
    // (tools/host_ethernet.h). Both live from the start of the machine to its
    // end and are used on the DOS thread alone.
    int modem_port = -1;
    std::unique_ptr<HostModem::Modem> modem;
    std::unique_ptr<HostEthernet::Router> router;
    // The disk images of a machine that starts from a disk. Each one this
    // machine writes to is locked for as long as it is in a drive: two
    // machines on one file system destroy it.
    int disk_locks[DosVm::DiskCapacity] = {-1, -1, -1, -1, -1, -1, -1, -1};
    struct DiskChange
    {
        unsigned index;
        DosVm::Disk disk;
        int descriptor;
    };
    std::vector<DiskChange> disk_changes; // under `lock`
    MsdosShare share; // of the DOS thread while the machine runs
    // The image, checked and locked; -1 with the reason. A drive without a
    // disk has nothing to lock and answers -1 without a reason.
    static int LockDisk(const DosVm::Disk &disk, char *error, unsigned capacity)
    {
        error[0] = 0;
        if (!disk.path[0]) return -1;
        const bool write = !disk.read_only && !disk.cdrom;
        const int descriptor = open(disk.path, (write ? O_RDWR : O_RDONLY) | O_CLOEXEC);
        struct stat info = {};
        if (descriptor < 0 || fstat(descriptor, &info) || !S_ISREG(info.st_mode))
            snprintf(error, capacity, "The disk image %s cannot be opened: %s", disk.path,
                     descriptor < 0 ? strerror(errno) : "it is not a file");
        else if (!disk.cdrom && (info.st_size < 512 || info.st_size % 512))
            snprintf(error, capacity, "%s is not a disk image.", disk.path);
        else if (disk.letter < 'C' && !disk.cdrom && info.st_size > 2949120)
            snprintf(error, capacity, "%s is too large for a floppy disk.", disk.path);
        else if (write && flock(descriptor, LOCK_EX | LOCK_NB))
            snprintf(error, capacity, "The disk image %s is in use by another machine.", disk.path);
        else
            return descriptor;
        if (descriptor >= 0) close(descriptor);
        return -1;
    }
    void ReleaseDisks()
    {
        for (int &descriptor : disk_locks)
        {
            if (descriptor >= 0) close(descriptor);
            descriptor = -1;
        }
        std::lock_guard<std::mutex> guard(lock);
        for (const auto &change : disk_changes)
            if (change.descriptor >= 0) close(change.descriptor);
        disk_changes.clear();
    }
    static void CoreDisk(const DosVm::Disk &disk, NeoDbpDisk &out)
    {
        out.letter = disk.letter;
        out.read_only = disk.read_only;
        out.cdrom = disk.cdrom;
        snprintf(out.path, sizeof out.path, "%s", disk.path);
    }
    bool StartDisks(const DosVm::Launch &launch, char *error, unsigned capacity)
    {
        ReleaseDisks();
        if (!launch.boot_drive) return true;
        auto *state = core.state();
        bool found = false;
        for (unsigned i = 0; i < DosVm::DiskCapacity; ++i)
        {
            const auto &disk = launch.disks[i];
            if (!disk.letter) continue;
            disk_locks[i] = LockDisk(disk, error, capacity);
            if (error[0]) return false;
            CoreDisk(disk, state->disks[i]);
            if (disk.letter == launch.boot_drive && !disk.cdrom && disk.path[0]) found = true;
            Logf("DOSVM disk %c: %s%s%s", disk.letter, disk.path[0] ? disk.path : "(empty)", disk.read_only ? " read-only" : "",
                 disk.cdrom ? " cdrom" : "");
        }
        if (!found)
        {
            snprintf(error, capacity, "There is no disk to start from in drive %c:.", launch.boot_drive);
            return false;
        }
        state->boot_drive = launch.boot_drive;
        {
            std::lock_guard<std::mutex> guard(awaited_lock);
            state->hold_disk_writes = state_awaited;
        }
        if (launch.share[0])
        {
            if (!share.Open(launch.share))
            {
                snprintf(error, capacity, "The shared folder %s cannot be read.", launch.share);
                return false;
            }
            state->share = &share.Files();
            std::lock_guard<std::mutex> guard(awaited_lock);
            share.LoadNames(awaited_extras.names);
            Logf("DOSVM shared folder %s", launch.share);
        }
        return true;
    }
    bool ChangeDisk(const DosVm::Disk &disk, char *error, unsigned capacity)
    {
        auto *state = core.state();
        for (unsigned i = 0; i < DosVm::DiskCapacity; ++i)
        {
            // The letters are written before the machine starts and stay.
            if (!state->boot_drive || state->disks[i].letter != disk.letter || state->disks[i].cdrom != disk.cdrom ||
                (!disk.cdrom && disk.letter >= 'C'))
                continue;
            const int descriptor = LockDisk(disk, error, capacity);
            if (error[0]) return false;
            std::lock_guard<std::mutex> guard(lock);
            disk_changes.push_back({i, disk, descriptor});
            return true;
        }
        snprintf(error, capacity, "The machine has no drive %c: for this disk.", disk.letter);
        return false;
    }
    // Between two frames: the core takes the disks at the start of the next.
    std::vector<int> TakeDiskChanges()
    {
        std::vector<int> old;
        std::vector<DiskChange> changes;
        {
            std::lock_guard<std::mutex> guard(lock);
            changes.swap(disk_changes);
        }
        auto *state = core.state();
        for (const auto &change : changes)
        {
            CoreDisk(change.disk, state->disks[change.index]);
            state->disks[change.index].changed = true;
            state->disks_changed = true;
            old.push_back(disk_locks[change.index]);
            disk_locks[change.index] = change.descriptor;
            Logf("DOSVM disk %c: %s", change.disk.letter, change.disk.path[0] ? change.disk.path : "(empty)");
        }
        return old;
    }

    bool Start(const DosVm::Launch &launch, char *error, unsigned capacity)
    {
        auto *state = core.state();
        *state = NeoDbpState();
        state->active = true;
        if (!StartDisks(launch, error, capacity)) return false;
        {
            std::lock_guard<std::mutex> guard(lock);
            paste_pending.clear();
            paste_offset = 0;
        }
        options = launch.options;
        // "modem" names the COM port of the modem.
        modem.reset();
        router.reset();
        modem_port = -1;
        std::string network;
        if (LaunchOption(options, "modem", network) && network.size() == 4 && !strncmp(network.c_str(), "com", 3) &&
            network[3] >= '1' && network[3] <= '4')
        {
            modem_port = network[3] - '1';
            modem = std::make_unique<HostModem::Modem>();
            Logf("DOSVM modem COM%d", modem_port + 1);
        }
        if (LaunchOption(options, "network_card", network) && network == "ne2000")
        {
            static const unsigned char mac[6] = {0x52, 0x54, 0x00, 0x12, 0x34, 0x56};
            router = std::make_unique<HostEthernet::Router>(mac);
            {
                // They wait here until the card of the state is there.
                std::lock_guard<std::mutex> guard(awaited_lock);
                router->ResetConnections(awaited_extras.connections);
            }
            state->network_card = true;
            memcpy(state->packet_mac, mac, sizeof mac);
            state->packet_owner = this;
            state->packet_send = [](void *o, const unsigned char *frame, unsigned length) {
                static_cast<Machine *>(o)->router->Send(frame, length);
            };
            state->packet_receive = [](void *o, unsigned char *out, unsigned capacity) {
                return static_cast<Machine *>(o)->router->Receive(out, capacity);
            };
            Logf("DOSVM network card NE2000 at 300h IRQ 10");
        }
        if (modem) // the line of its port, a 16550
        {
            state->serial_owner = this;
            state->serial_attached = [](void *o, unsigned port) { return (int)port == static_cast<Machine *>(o)->modem_port; };
            state->serial_read = [](void *o, unsigned, unsigned char *out, unsigned capacity) {
                return static_cast<Machine *>(o)->modem->Read(out, capacity);
            };
            state->serial_write = [](void *o, unsigned, const unsigned char *data, unsigned count) {
                static_cast<Machine *>(o)->modem->Write(data, count);
            };
            state->serial_lines = [](void *o, unsigned) { return static_cast<Machine *>(o)->modem->Lines(); };
            state->serial_control = [](void *o, unsigned, bool dtr, bool rts, bool line_break) {
                static_cast<Machine *>(o)->modem->Control(dtr, rts, line_break);
            };
            state->serial_configure = [](void *o, unsigned, unsigned baud, unsigned, unsigned, unsigned) {
                static_cast<Machine *>(o)->modem->Configure(baud);
            };
        }
        snprintf(memory_option, sizeof memory_option, "%u", launch.memory_mb ? launch.memory_mb : 16);
        // Only sizes the core supports.
        std::string requested_memory;
        if (LaunchOption(options, "dosbox_pure_memory_size", requested_memory))
        {
            static const char *sizes[] = {"4", "8", "16", "24", "32", "48", "64", "96", "128", "224", "256", "512", "1024"};
            for (const char *size : sizes)
                if (requested_memory == size) snprintf(memory_option, sizeof memory_option, "%s", size);
        }
        Logf("DOSVM start drive %c: memory=%s", state->boot_drive, memory_option);
        for (size_t at = 0; at < options.size();)
        {
            size_t end = options.find('\n', at);
            if (end == std::string::npos) end = options.size();
            if (end > at) Logf("DOSVM option %.*s", (int)(end - at), options.c_str() + at);
            at = end + 1;
        }
        // The machine of the session before: its end, its last picture,
        // its keys and its sound must not reach this one.
        {
            std::lock_guard<std::mutex> guard(lock);
            finished = false;
            crashed = false;
            crash_text.clear();
            newest = -1;
            width = height = serial = 0;
            ring_head = ring_count = 0;
            keys.clear();
            memset(held, 0, sizeof held);
            mouse_dx = mouse_dy = 0;
            pointer_x = pointer_y = 0;
            mouse_buttons = mouse_pressed = mouse_shown = 0;
            program[0] = 0;
            keyboard = nullptr;
            text_columns = text_rows = 0;
            paused = false;
            frames_run = 0;
        }
        {
            std::lock_guard<std::mutex> guard(midi_lock);
            synth.Reset();
            midi_length = midi_expected = 0;
            midi_status = 0;
            midi_messages = 0;
            MidiForget();
        }
        {
            std::lock_guard<std::mutex> guard(state_lock);
            ++state_generation;
            state_job = 0;
            state_result = 0;
            state_bytes.clear();
            state_error.clear();
            state_hold = false;
            state_loading = false;
        }
        {
            // A state that waits for this machine (HostDosVm::StateLoad).
            std::lock_guard<std::mutex> guard(awaited_lock);
            if (state_awaited)
            {
                state_awaited = false;
                state_loading = true;
                StateAsk(true, std::move(awaited_state));
                awaited_state.clear();
            }
        }
        const auto &callbacks = slot_callbacks[slot];
        core.set_environment(callbacks.environment);
        core.set_video_refresh(callbacks.video);
        core.set_audio_sample(AudioSample);
        core.set_audio_sample_batch(callbacks.audio);
        core.set_input_poll(InputPoll);
        core.set_input_state(callbacks.input);
        core.init();
        retro_game_info info = {};
        info.path = "";
        if (!core.load_game(&info))
        {
            snprintf(error, capacity, "DOSBox Pure does not start");
            core.deinit();
            return false;
        }
        retro_system_av_info av = {};
        core.get_system_av_info(&av);
        fps = av.timing.fps > 1 ? av.timing.fps : 60;
        Logf("DOSVM machine up fps=%.3f rate=%.0f size=%ux%u", av.timing.fps, av.timing.sample_rate,
             av.geometry.base_width, av.geometry.base_height);
        stop = false;
        thread = std::thread([this] { Loop(); });
        return true;
    }
    void Stop()
    {
        stop = true;
        if (thread.joinable()) thread.join();
        core.unload_game();
        core.deinit();
        core.state()->active = false;
        core.state()->share = nullptr;
        share.Close();
        ReleaseDisks();
        // The DOS thread has ended: the network goes with the machine.
        modem.reset();
        router.reset();
        modem_port = -1;
        Logf("DOSVM stopped pictures=%u runs=%u", serial, frames_run);
    }
    bool NewFrame(unsigned seen, DosVm::Frame &out)
    {
        std::lock_guard<std::mutex> guard(lock);
        if (newest < 0 || serial == seen) return false;
        presented = back[newest];
        out.pixels = presented.data();
        out.width = width;
        out.height = height;
        out.serial = serial;
        return true;
    }
    void Key(unsigned vk, unsigned scan, bool extended, bool down)
    {
        unsigned key = scan ? RetroKeyFromScancode(scan, extended) : RETROK_UNKNOWN;
        if (key == RETROK_UNKNOWN) key = RetroKey(vk, scan, extended);
        if (key == RETROK_UNKNOWN || state_loading) return;
        std::lock_guard<std::mutex> guard(lock);
        if (keys.size() < 256) keys.push_back({key, down});
    }
    void Mouse(int dx, int dy, unsigned x, unsigned y, unsigned buttons)
    {
        if (state_loading) return;
        std::lock_guard<std::mutex> guard(lock);
        mouse_dx += dx;
        mouse_dy += dy;
        // libretro's pointer runs from -0x7fff to 0x7fff over the screen.
        pointer_x = (int)((long long)x * 0xfffe / 65535) - 0x7fff;
        pointer_y = (int)((long long)y * 0xfffe / 65535) - 0x7fff;
        mouse_buttons = buttons;
        mouse_pressed |= buttons;
    }
    unsigned Audio(short *out, unsigned frames)
    {
        std::lock_guard<std::mutex> guard(lock);
        unsigned n = 0;
        while (n < frames && ring_count)
        {
            out[n * 2] = ring[ring_head * 2];
            out[n * 2 + 1] = ring[ring_head * 2 + 1];
            ring_head = (ring_head + 1) % RingFrames;
            --ring_count;
            ++n;
        }
        return n;
    }
    // Paste: the text waits here and goes into the ring of the core before
    // every frame (FeedPaste), as much as fits; the core types it. CR LF is
    // one carriage return; a lone CR and a lone LF stay (Enter and Ctrl+Enter).
    std::string paste_pending;
    size_t paste_offset = 0;
    bool paste_after_cr = false;
    static constexpr size_t PasteLimit = 1u << 20;
    void PasteText(const char *text)
    {
        std::lock_guard<std::mutex> guard(lock);
        if (paste_offset >= paste_pending.size()) { paste_pending.clear(); paste_offset = 0; paste_after_cr = false; }
        for (const char *p = text; *p && paste_pending.size() - paste_offset < PasteLimit; ++p)
        {
            const bool lf_after_cr = *p == '\n' && paste_after_cr;
            paste_after_cr = *p == '\r';
            if (lf_after_cr) continue;
            paste_pending.push_back(*p);
        }
    }
    void FeedPaste()
    {
        auto *state = core.state();
        std::lock_guard<std::mutex> guard(lock);
        unsigned tail = state->paste_tail;
        const unsigned head = __atomic_load_n(&state->paste_head, __ATOMIC_ACQUIRE);
        while (paste_offset < paste_pending.size() && tail - head < sizeof state->paste_text)
            state->paste_text[tail++ % sizeof state->paste_text] = paste_pending[paste_offset++];
        __atomic_store_n(&state->paste_tail, tail, __ATOMIC_RELEASE);
        if (paste_offset >= paste_pending.size() && paste_offset) { paste_pending.clear(); paste_offset = 0; }
    }
    bool ScreenText(unsigned &columns, unsigned &rows, unsigned short *cells, unsigned capacity)
    {
        std::lock_guard<std::mutex> guard(lock);
        if (!text_columns || text_columns * text_rows > capacity) return false;
        columns = text_columns;
        rows = text_rows;
        memcpy(cells, text_cells, text_columns * text_rows * 2);
        return true;
    }
    void Pause(bool on) { paused = on; }
    // The runner thread is not inside a frame of the machine.
    bool Standing() const { return !looping || parked; }
    bool Loading() const { return state_loading; }
    unsigned AudioQueued()
    {
        std::lock_guard<std::mutex> guard(lock);
        return ring_count;
    }
    bool Finished(bool &crash, char *message, unsigned capacity)
    {
        if (!finished) return false;
        crash = crashed;
        snprintf(message, capacity, "%s", crash_text.c_str());
        return true;
    }
    // --- Saved states -------------------------------
    bool StateReady(std::string &reason)
    {
        char name[9];
        {
            std::lock_guard<std::mutex> guard(lock);
            memcpy(name, program, sizeof name);
        }
        if (finished) reason = "The machine has stopped.";
        else if (state_loading) reason = "A state is being loaded.";
        else if (!frames_run || !name[0] || !strcmp(name, "DOSBOX"))
            reason = "The machine is still starting.";
        else return true;
        return false;
    }
    void StateAsk(bool load, std::vector<unsigned char> bytes)
    {
        std::lock_guard<std::mutex> guard(state_lock);
        ++state_generation;
        state_bytes = std::move(bytes);
        state_error.clear();
        state_result = 0;
        state_job = load ? 2 : 1;
    }
    int StatePoll(std::vector<unsigned char> *bytes, std::string &error)
    {
        std::lock_guard<std::mutex> guard(state_lock);
        if (!state_result && finished && state_job)
        {
            // The machine ended before it came to the frame boundary.
            ++state_generation;
            state_job = 0;
            state_loading = false;
            state_result = -1;
            state_error = "The machine has stopped.";
        }
        if (state_result > 0 && bytes) *bytes = std::move(state_bytes);
        if (state_result) state_bytes.clear();
        error = state_error;
        return state_result;
    }
    void StateRelease()
    {
        std::lock_guard<std::mutex> guard(state_lock);
        ++state_generation;
        state_job = 0;
        state_result = 0;
        state_bytes.clear();
        state_error.clear();
        state_loading = false;
        state_hold = false;
    }
  private:
    // The state of the machine as bytes: a head of this provider, then what
    // the core serializes.
    // "NEODOS01", version, the program the core runs, the pointer and its
    // buttons, the last picture, the channels and notes of the MIDI
    // synthesizer, the calls the core waits in, the length of the core's part,
    // the core's part.
    // Whoever changes what is written here, or its order or sizes, raises
    // StateFormat (above).
    static constexpr unsigned StateVersion = StateFormat;
    struct Bytes
    {
        std::vector<unsigned char> &out;
        void Raw(const void *data, size_t size)
        {
            const auto *bytes = static_cast<const unsigned char *>(data);
            out.insert(out.end(), bytes, bytes + size);
        }
        void Word(unsigned long long value) { Raw(&value, 8); }
    };
    struct Reader
    {
        const unsigned char *at, *end;
        bool okay = true;
        bool Raw(void *data, size_t size)
        {
            if (!okay || size_t(end - at) < size) return okay = false;
            memcpy(data, at, size);
            at += size;
            return true;
        }
        unsigned long long Word()
        {
            unsigned long long value = 0;
            Raw(&value, 8);
            return value;
        }
    };
    // On the runner thread, between two frames.
    void ServeState()
    {
        int job;
        uint64_t generation;
        {
            std::lock_guard<std::mutex> guard(state_lock);
            job = state_job;
            generation = state_generation;
            if (job == 2 && load_generation != generation)
            {
                load_bytes = std::move(state_bytes);
                load_generation = generation;
            }
        }
        if (!job) return;
        std::vector<unsigned char> saved_bytes;
        auto *state = core.state();
        std::string error;
        bool done = false;
        if (job == 1)
        {
            std::vector<unsigned char> bytes;
            // The DOS thread comes to the end of its frame first and stays
            // there. retro_run starts the next frame before it returns, so
            // between two calls of it the DOS thread is in the middle of
            // one; the core's serialize stops it where it is and lets it go
            // on afterwards, to the end of that frame. What the program
            // writes to its disk in that rest (the swap file of a DOS
            // extender, all the time) is then newer than the memory in the
            // state, and the state crashes whenever it is loaded.
            // retro_get_system_av_info is the core's entry that waits for
            // the end of the frame.
            if (!finished && !state->finished)
            {
                retro_system_av_info settled = {};
                core.get_system_av_info(&settled);
            }
            state->state_busy = 0;
            const size_t size = finished || state->finished ? 0 : core.serialize_size();
            std::vector<unsigned char> machine(size);
            const bool written = size && core.serialize(machine.data(), size);
            const size_t resume_size = written ? core.resume_size() : 0;
            std::vector<unsigned char> resume(resume_size);
            const bool continued = written && resume_size && core.resume_save(resume.data(), resume.size());
            if (!written && state->state_busy && !finished && !state->finished)
            {
                // The machine stands inside a call of its DOS that waits
                // for the program (a page fault of a DOS extender while it
                // reads its swap file): not here. The next frame asks again;
                // a paused machine is let go for it by the host.
                if (!(state_busy_count++ % 50)) Logf("DOSVM state save waits: the machine is inside a call of its own (%u)", state_busy_count);
                return;
            }
            state_busy_count = 0;
            if (!written)
                error = StateErrorText(state, false);
            else if (!continued)
                error = "The machine cannot be saved at this moment. Try again.";
            else
            {
                Bytes out{bytes};
                out.Raw("NEODOS01", 8);
                out.Word(StateVersion);
                char name[16] = {};
                memcpy(name, state->running_program, sizeof state->running_program);
                out.Raw(name, sizeof name);
                {
                    std::lock_guard<std::mutex> guard(lock);
                    out.Word((unsigned long long)(long long)pointer_x);
                    out.Word((unsigned long long)(long long)pointer_y);
                    out.Word(mouse_buttons);
                    const bool picture = newest >= 0 && width && height;
                    out.Word(picture ? width : 0);
                    out.Word(picture ? height : 0);
                    if (picture) out.Raw(back[newest].data(), (size_t)width * height * 4);
                }
                {
                    std::lock_guard<std::mutex> guard(midi_lock);
                    out.Raw(midi_setup, sizeof midi_setup);
                    out.Raw(midi_notes, sizeof midi_notes);
                }
                out.Word(resume.size());
                out.Raw(resume.data(), resume.size());
                out.Word(machine.size());
                out.Raw(machine.data(), machine.size());
                Logf("DOSVM state saved program=%s bytes=%zu core=%zu frame=%u", name, bytes.size(), machine.size(), frames_run);
                saved_bytes = std::move(bytes);
                done = true;
            }
        }
        else
        {
            // The state goes into a machine that has come to BOOT; one that has just started is not there yet.
            const auto &bytes = load_bytes;
            Reader in{bytes.data(), bytes.data() + bytes.size()};
            char magic[8] = {}, name[16] = {};
            in.Raw(magic, 8);
            const unsigned long long version = in.Word();
            in.Raw(name, sizeof name);
            name[8] = 0;
            const long long x = (long long)in.Word(), y = (long long)in.Word();
            const unsigned buttons = (unsigned)in.Word();
            const unsigned long long w = in.Word(), h = in.Word();
            // The picture is copied when the state goes in, not while it waits.
            const unsigned char *picture_at = in.at;
            const bool has_picture = in.okay && w && h && w <= 4096 && h <= 4096;
            if (has_picture && (size_t)(in.end - in.at) >= (size_t)(w * h * 4)) in.at += (size_t)(w * h * 4);
            else if (w || h) in.okay = false;
            short setup[16][MidiSetupSize];
            unsigned char notes[16][128];
            in.Raw(setup, sizeof setup);
            in.Raw(notes, sizeof notes);
            const unsigned long long resume_size = in.Word();
            const unsigned char *resume_at = in.at;
            if (resume_size < 8 || resume_size > 1048576 || resume_size > (unsigned long long)(in.end - in.at)) in.okay = false;
            else in.at += resume_size;
            const unsigned long long size = in.Word();
            if (!in.okay || memcmp(magic, "NEODOS01", 8) || version != StateVersion || size != (unsigned long long)(in.end - in.at))
                error = "The machine state is damaged.";
            else if (finished || state->finished)
                error = "The machine stopped before the state was restored.";
            else if (!frames_run || strcasecmp(name, state->running_program))
                return; // not yet
            else
            {
                // The calls the core waits in have to be those of the state
                // before anything of it is put in.
                retro_system_av_info settled = {};
                core.get_system_av_info(&settled);
                const int match = core.resume_load(resume_at, (size_t)resume_size, false);
                if (!match) return;
                if (match < 0) error = "The machine state is damaged.";
                state->hold_disk_writes = false;
                const bool okay = error.empty() && core.unserialize(in.at, (size_t)size);
                if (!okay && error.empty() && (state->state_error == 3 || state->state_error == 4) && state_loading)
                {
                    // DOS or the program is not up yet after all.
                    std::lock_guard<std::mutex> guard(state_lock);
                    if (generation == state_generation) state->hold_disk_writes = true;
                    return;
                }
                if (!okay && error.empty()) error = StateErrorText(state, true);
                if (okay && core.resume_load(resume_at, (size_t)resume_size, true) != 1)
                    error = "The machine state is damaged.";
                if (okay && error.empty())
                {
                    if (state->state_warnings)
                        Logf("DOSVM state warnings=%u%s%s%s", state->state_warnings, state->state_warnings & 1 ? " drives" : "",
                             state->state_warnings & 2 ? " devices" : "", state->state_warnings & 4 ? " program" : "");
                    {
                        std::lock_guard<std::mutex> guard(lock);
                        pointer_x = (int)x;
                        pointer_y = (int)y;
                        mouse_buttons = buttons;
                        mouse_dx = mouse_dy = 0;
                        keys.clear();
                        memset(held, 0, sizeof held);
                        ring_head = ring_count = 0;
                        // What the machine that started said about its text
                        // screen is not true of this one; its first frame says it anew.
                        text_columns = text_rows = 0;
                        if (has_picture)
                        {
                            const int slot = newest < 0 ? 0 : 1 - newest;
                            back[slot].resize((size_t)(w * h));
                            memcpy(back[slot].data(), picture_at, (size_t)(w * h * 4));
                            width = (unsigned)w;
                            height = (unsigned)h;
                            newest = slot;
                            ++serial;
                        }
                    }
                    {
                        // The synthesizer as the program had set it: every
                        // channel's instrument and controllers, then the
                        // notes that sounded.
                        std::lock_guard<std::mutex> guard(midi_lock);
                        synth.Reset();
                        memcpy(midi_setup, setup, sizeof midi_setup);
                        memcpy(midi_notes, notes, sizeof midi_notes);
                        midi_length = midi_expected = 0;
                        midi_status = 0;
                        for (unsigned channel = 0; channel < 16; ++channel)
                        {
                            for (unsigned controller = 0; controller < 128; ++controller)
                                if (setup[channel][controller] >= 0)
                                    synth.ShortMessage(0xb0 | channel | controller << 8 | (unsigned)setup[channel][controller] << 16);
                            if (setup[channel][128] >= 0) synth.ShortMessage(0xc0 | channel | (unsigned)setup[channel][128] << 8);
                            if (setup[channel][129] >= 0)
                                synth.ShortMessage(0xe0 | channel | ((unsigned)setup[channel][129] & 0x7f) << 8 |
                                                   ((unsigned)setup[channel][129] >> 7 & 0x7f) << 16);
                            for (unsigned note = 0; note < 128; ++note)
                                if (notes[channel][note])
                                {
                                    synth.ShortMessage(0x90 | channel | note << 8 | (unsigned)notes[channel][note] << 16);
                                    ++midi_messages;
                                }
                        }
                    }
                    Logf("DOSVM state loaded program=%s core=%llu frame=%u", name, size, frames_run);
                    done = true;
                }
            }
        }
        // A host-only fault injection exercises a real five-second timeout
        // after the runner captured the request, before it publishes a hold.
        if (job == 1 && !state_test_delayed)
            if (const char *value = getenv("NEODOS_STATE_TEST_DELAY_MS"))
            {
                const unsigned delay = (unsigned)strtoul(value, nullptr, 10);
                if (delay && delay <= 10000)
                {
                    state_test_delayed = true;
                    Logf("DOSVM state test delays publication %u ms", delay);
                    std::this_thread::sleep_for(std::chrono::milliseconds(delay));
                }
            }
        std::lock_guard<std::mutex> guard(state_lock);
        if (generation != state_generation)
        {
            // Release or a newer request owns this machine now. In
            // particular, never recreate the hold after a timeout.
            if (job == 2) load_bytes.clear();
            Logf("DOSVM state cancelled before publication");
            return;
        }
        state_job = 0;
        state_loading = false;
        if (job == 1 && done) state_bytes = std::move(saved_bytes);
        if (job == 2)
        {
            load_bytes.clear();
            load_bytes.shrink_to_fit();
        }
        if (done)
        {
            // The machine stands here until the caller lets it go on.
            state_hold = true;
            state_result = 1;
        }
        else
        {
            Logf("DOSVM state %s refused: %s", job == 1 ? "save" : "load", error.c_str());
            state_error = error;
            state_result = -1;
            // A machine that refused a state may hold half of it: it stands
            // until the host starts it over.
            if (job == 2) state_hold = true;
        }
    }
    // What the archive of the core said, for the person.
    std::string StateErrorText(const NeoDbpState *state, bool load)
    {
        char text[256];
        switch (state->state_error)
        {
        case 3:
        case 4:
            return "The machine is still starting.";
        case 5:
            return "The state uses a different graphics card. Start the machine with the settings of the state.";
        case 6:
            snprintf(text, sizeof text,
                     "The state uses %u MB of memory; this machine has %s MB. Start the machine with the settings of the state.",
                     state->state_error_info < 225 ? state->state_error_info : (state->state_error_info - 223) * 128, memory_option);
            return text;
        case 7:
            return "The state uses a different amount of graphics memory than this machine.";
        case 2:
            return "This DOS machine does not support the state's format version.";
        default:
            return load ? "The machine state is damaged." : "The DOS machine could not write its state.";
        }
    }
    std::mutex state_lock;
    uint64_t state_generation = 0; // protected by state_lock, invalidated by Release
    uint64_t load_generation = 0;  // runner-owned load_bytes generation
    bool state_test_delayed = false;
    int state_job = 0;    // 1 save, 2 load
    int state_result = 0; // 1 done, -1 refused
    std::vector<unsigned char> state_bytes;
    // The state on its way in, the runner thread's own.
    std::vector<unsigned char> load_bytes;
    std::string state_error;
    // The machine stands after a state was taken or put in.
    std::atomic<bool> state_hold{false};
    unsigned state_busy_count = 0;
    // A state is on its way into this machine: no picture, no sound, no input.
    std::atomic<bool> state_loading{false};
    // What the program told the synthesizer, per channel: controllers 0 to
    // 127, the instrument, the pitch bend (-1: never set), and the velocity
    // of every note that sounds.
    static constexpr unsigned MidiSetupSize = 130;
    short midi_setup[16][MidiSetupSize];
    unsigned char midi_notes[16][128] = {};
    void MidiForget()
    {
        for (auto &channel : midi_setup)
            for (auto &value : channel) value = -1;
        memset(midi_notes, 0, sizeof midi_notes);
    }
    void MidiNoted(const unsigned char *message, unsigned length)
    {
        const unsigned kind = message[0] & 0xf0, channel = message[0] & 0x0f;
        if (kind == 0x80 && length > 1) midi_notes[channel][message[1] & 0x7f] = 0;
        else if (kind == 0x90 && length > 2) midi_notes[channel][message[1] & 0x7f] = message[2] & 0x7f;
        else if (kind == 0xb0 && length > 2)
        {
            const unsigned controller = message[1] & 0x7f;
            // All sound off, all notes off and the mode messages end the notes.
            if (controller == 120 || controller >= 123) memset(midi_notes[channel], 0, sizeof midi_notes[channel]);
            else midi_setup[channel][controller] = message[2] & 0x7f;
        }
        else if (kind == 0xc0 && length > 1) midi_setup[channel][128] = message[1] & 0x7f;
        else if (kind == 0xe0 && length > 2) midi_setup[channel][129] = short((message[1] & 0x7f) | (message[2] & 0x7f) << 7);
    }

    static constexpr unsigned RingFrames = DosVm::AudioQueueFrames;
    std::thread thread;
    std::atomic<bool> stop{false};
    std::atomic<bool> finished{false};
    std::mutex lock;
    std::vector<unsigned> back[2], presented;
    int newest = -1;
    unsigned width = 0, height = 0, serial = 0;
    std::vector<short> ring = std::vector<short>(RingFrames * 2);
    unsigned ring_head = 0, ring_count = 0;
    unsigned long long audio_made = 0; // frames of sound since the last pace line
    std::vector<KeyEvent> keys;
    // The keys the machine was told are down, by RETROK code; written and
    // read on the runner thread.
    bool held[RETROK_LAST] = {};
    int mouse_dx = 0, mouse_dy = 0;
    int pointer_x = 0, pointer_y = 0;
    unsigned mouse_buttons = 0, mouse_pressed = 0, mouse_shown = 0; // the last two: see Loop
    double fps = 60;
    bool crashed = false;
    std::string crash_text;
    char memory_option[16] = "16";
    std::string answer; // the value GET_VARIABLE hands out last
    char program[9] = {};
    retro_keyboard_event_t keyboard = nullptr;
    unsigned text_columns = 0, text_rows = 0;
    unsigned short text_cells[80 * 50] = {};
    std::atomic<bool> paused{false};
    // The runner thread stands between two frames.
    std::atomic<bool> parked{false}, looping{false};
    unsigned frames_run = 0;
    std::string options; // of the launch, "name=value" lines
    // MIDI of the machine into the synthesizer of Neo-DOS (src/sound_synth.h),
    // the "frontend" MIDI of the core: the MPU-401 bytes come in from the DOS
    // thread, the notes go out mixed into the sound of the machine.
    std::mutex midi_lock;
    Sound::Synth synth;
    unsigned char midi_bytes[512] = {};
    unsigned midi_length = 0, midi_expected = 0, midi_status = 0, midi_messages = 0;
    std::vector<short> midi_mix;

  public:
    // A byte of the MPU-401 UART. Channel messages go to the synthesizer
    // whole, running status included; a system exclusive block as one; real
    // time bytes are dropped.
    void MidiByte(unsigned char b)
    {
        std::lock_guard<std::mutex> guard(midi_lock);
        if (b >= 0xf8) return;
        if (b & 0x80)
        {
            if (midi_status == 0xf0 && b == 0xf7)
            {
                if (midi_length < sizeof midi_bytes) midi_bytes[midi_length++] = b;
                synth.LongMessage(midi_bytes, midi_length);
                // A reset of General MIDI or of a Roland GS device.
                if ((midi_length == 6 && midi_bytes[1] == 0x7e && midi_bytes[3] == 0x09) ||
                    (midi_length == 11 && midi_bytes[1] == 0x41 && midi_bytes[5] == 0x40 && midi_bytes[6] == 0 && midi_bytes[7] == 0x7f))
                    MidiForget();
                ++midi_messages;
                midi_status = 0;
                midi_length = 0;
                return;
            }
            midi_status = b;
            midi_length = 0;
            midi_bytes[midi_length++] = b;
            const unsigned kind = b & 0xf0;
            midi_expected = b == 0xf0 ? ~0u : (kind == 0xc0 || kind == 0xd0 || b == 0xf1 || b == 0xf3) ? 2 : b >= 0xf4 ? 1 : 3;
            if (midi_expected == 1) { midi_status = 0; midi_length = 0; }
            return;
        }
        if (!midi_status) return;
        if (midi_status == 0xf0)
        {
            if (midi_length < sizeof midi_bytes) midi_bytes[midi_length++] = b;
            return;
        }
        if (midi_length == 0) midi_bytes[midi_length++] = (unsigned char)midi_status; // running status
        midi_bytes[midi_length++] = b;
        if (midi_length < midi_expected) return;
        if (midi_status < 0xf0)
        {
            synth.ShortMessage(midi_bytes[0] | (unsigned)midi_bytes[1] << 8 | (midi_length > 2 ? (unsigned)midi_bytes[2] << 16 : 0));
            MidiNoted(midi_bytes, midi_length);
            ++midi_messages;
        }
        midi_length = 0;
    }

  private:
    // The runner thread: keys in, one frame of the machine, paced at the
    // frame rate the core announced last.
    void Loop()
    {
        auto next = std::chrono::steady_clock::now();
        const bool trace_pace = getenv("NEODOS_TRACE_AUDIO") != nullptr;
        struct { unsigned frames = 0; double run_ms = 0, longest_ms = 0, skipped_ms = 0;
                 std::chrono::steady_clock::time_point since = std::chrono::steady_clock::now(); } pace;
        struct Looping
        {
            std::atomic<bool> &flag;
            explicit Looping(std::atomic<bool> &f) : flag(f) { flag = true; }
            ~Looping() { flag = false; }
        } looping_now(looping);
        while (!stop)
        {
            // A state is taken or put in between two frames, also while the
            // machine is paused; afterwards the machine stands until the
            // caller has stopped the rest and copied the disks.
            ServeState();
            if (state_hold)
            {
                parked = true;
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                next = std::chrono::steady_clock::now();
                continue;
            }
            // A load must bootstrap through the caller's pause. A save
            // whose serializer reported a transient DOS/paging call must
            // likewise reach its safe boundary. USER remains frozen; only
            // this existing save request allows the core to advance, and
            // Release's generation/job cancellation removes that allowance.
            const bool pause_requested = paused || machine_pause;
            bool busy_save = false;
            if (pause_requested && state_busy_count)
            {
                std::lock_guard<std::mutex> guard(state_lock);
                busy_save = state_job == 1;
            }
            if (pause_requested && !state_loading && !busy_save)
            {
                // Background off and the window not in front, or the whole
                // machine paused : the machine stands still,
                // the frame clock starts anew afterwards. The time of DOS
                // comes from the frames, so it stands with them.
                parked = true;
                std::this_thread::sleep_for(std::chrono::milliseconds(machine_pause ? 5 : 20));
                next = std::chrono::steady_clock::now();
                continue;
            }
            parked = false;
            // A few key events a frame: the core gives every event of a frame
            // to the keyboard controller at once, whose buffer of 32 bytes
            // drops what does not fit. Keys that came faster than that (the
            // keyboard of a touch screen, a macro) were lost; the rest waits for
            // the next frame.
            std::vector<KeyEvent> pending;
            {
                std::lock_guard<std::mutex> guard(lock);
                const size_t take = keys.size() < KeyEventsPerFrame ? keys.size() : KeyEventsPerFrame;
                pending.assign(keys.begin(), keys.begin() + (long)take);
                keys.erase(keys.begin(), keys.begin() + (long)take);
            }
            for (const auto &event : pending)
            {
                // The key stays held for the machine until its release is
                // delivered: DOSBox Pure asks the frontend every frame
                // whether a key it saw go down is still down, and releases
                // it at once when the answer is no.
                if (event.key < RETROK_LAST) held[event.key] = event.down;
                if (keyboard) keyboard(event.down, event.key, 0, 0);
            }
            FeedPaste();
            {
                // The core looks at the buttons once a frame. A press that
                // began and ended since the last frame counts for this one.
                std::lock_guard<std::mutex> guard(lock);
                mouse_shown = mouse_buttons | mouse_pressed;
                mouse_pressed = 0;
            }
            const auto disks_out = TakeDiskChanges();
            const auto run_start = std::chrono::steady_clock::now();
            core.run();
            for (const int descriptor : disks_out)
                if (descriptor >= 0) close(descriptor);
            const double run_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - run_start).count();
            auto *state = core.state();
            if (++frames_run == 1)
            {
                // The av info before the first frame of a second machine in
                // the same process names no rate; after the frame
                // the core knows its mode.
                retro_system_av_info av = {};
                core.get_system_av_info(&av);
                if (av.timing.fps > 1) fps = av.timing.fps;
                Logf("DOSVM first frame fps=%.3f size=%ux%u", av.timing.fps, av.geometry.base_width, av.geometry.base_height);
            }
            {
                std::lock_guard<std::mutex> guard(lock);
                memcpy(program, state->running_program, sizeof program);
                program[8] = 0;
                text_columns = state->text_columns;
                text_rows = state->text_rows;
                if (text_columns && text_columns * text_rows <= 80 * 50) memcpy(text_cells, state->text_cells, text_columns * text_rows * 2);
            }
            if (state->finished)
            {
                crashed = state->crashed;
                crash_text = state->crash_message;
                Logf("DOSVM finished crashed=%u %s", crashed ? 1u : 0u, crash_text.c_str());
                finished = true;
                break;
            }
            next += std::chrono::microseconds((long long)(1000000.0 / fps));
            const auto now = std::chrono::steady_clock::now();
            // Behind by more than a frame: do not try to catch up, the
            // machine has its own idea of time.
            double skipped_ms = 0;
            if (next < now - std::chrono::milliseconds(50))
            {
                skipped_ms = std::chrono::duration<double, std::milli>(now - next).count();
                next = now;
            }
            // NEODOS_TRACE_AUDIO: each second, how the machine kept up with
            // real time (the frames run, the longest, the time given up) and
            // the sound it made in that second.
            if (trace_pace)
            {
                ++pace.frames;
                pace.run_ms += run_ms;
                if (run_ms > pace.longest_ms) pace.longest_ms = run_ms;
                pace.skipped_ms += skipped_ms;
                if (now - pace.since >= std::chrono::seconds(1))
                {
                    unsigned long long made;
                    {
                        std::lock_guard<std::mutex> guard(lock);
                        made = audio_made;
                        audio_made = 0;
                    }
                    const double span = std::chrono::duration<double>(now - pace.since).count();
                    Logf("DOSVM pace frames=%u fps=%.1f run=%.1f ms longest=%.1f ms skipped=%.0f ms sound=%.1f%% of real time",
                         pace.frames, fps, pace.run_ms / pace.frames, pace.longest_ms, pace.skipped_ms,
                         made * 100.0 / (span * DosVm::AudioRate));
                    pace = {};
                    pace.since = now;
                }
            }
            std::this_thread::sleep_until(next);
        }
    }

    // --- libretro callbacks ------------------------------------------
  public:
    bool OnEnvironment(unsigned command, void *data)
    {
        auto *self = this;
        switch (command)
        {
        case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
            return *static_cast<const retro_pixel_format *>(data) == RETRO_PIXEL_FORMAT_XRGB8888;
        case RETRO_ENVIRONMENT_GET_VARIABLE:
        {
            auto *variable = static_cast<retro_variable *>(data);
            variable->value = nullptr;
            if (!variable->key) return false;
            // For a test that narrows a fault down: NEODOS_TEST_OPTIONS
            // "key=value;key=value" answers before everything else.
            if (const char *test = getenv("NEODOS_TEST_OPTIONS"))
            {
                static std::map<std::string, std::string> answers;
                if (answers.empty())
                {
                    std::string text = test;
                    for (size_t at = 0; at < text.size();)
                    {
                        const size_t end = text.find(';', at), cut = end == std::string::npos ? text.size() : end;
                        const std::string pair = text.substr(at, cut - at);
                        if (const size_t equal = pair.find('='); equal != std::string::npos)
                            answers[pair.substr(0, equal)] = pair.substr(equal + 1);
                        at = cut + 1;
                    }
                }
                if (auto found = answers.find(variable->key); found != answers.end())
                {
                    variable->value = found->second.c_str();
                    return true;
                }
            }
            // Fixed first, then the launch, then the defaults of this host.
            for (const auto &option : fixed_options)
                if (!strcmp(option.key, variable->key))
                {
                    variable->value = option.value;
                    return true;
                }
            if (self && !strcmp(variable->key, "dosbox_pure_memory_size"))
            {
                variable->value = self->memory_option;
                return true;
            }
            if (self && LaunchOption(self->options, variable->key, self->answer))
            {
                variable->value = self->answer.c_str();
                return true;
            }
            for (const auto &option : default_options)
                if (!strcmp(option.key, variable->key))
                {
                    variable->value = option.value;
                    return true;
                }
            return false;
        }
        case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
            *static_cast<bool *>(data) = false;
            return true;
        case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
            static_cast<retro_log_callback *>(data)->log = CoreLog;
            return true;
        case RETRO_ENVIRONMENT_SET_KEYBOARD_CALLBACK:
            if (self) self->keyboard = static_cast<const retro_keyboard_callback *>(data)->callback;
            return true;
        case RETRO_ENVIRONMENT_SET_MESSAGE_EXT:
        {
            const auto *message = static_cast<const retro_message_ext *>(data);
            Logf("DOSVM message level=%u %s", (unsigned)message->level, message->msg ? message->msg : "");
            return true;
        }
        case RETRO_ENVIRONMENT_SET_MESSAGE:
        {
            const auto *message = static_cast<const retro_message *>(data);
            Logf("DOSVM message %s", message->msg ? message->msg : "");
            return true;
        }
        case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
        case RETRO_ENVIRONMENT_SET_GEOMETRY:
        {
            const auto *av = static_cast<const retro_system_av_info *>(data);
            if (self && command == RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO && av->timing.fps > 1)
                self->fps = av->timing.fps;
            return true;
        }
        case RETRO_ENVIRONMENT_SHUTDOWN:
            // The core asks the frontend to end; the patched core reports the
            // end through NeoDbpState instead, so nothing happens here.
            return true;
        case RETRO_ENVIRONMENT_GET_MIDI_INTERFACE:
        {
            auto *midi = static_cast<retro_midi_interface *>(data);
            midi->input_enabled = MidiInputEnabled;
            midi->output_enabled = MidiOutputEnabled;
            midi->read = MidiRead;
            midi->write = slot_callbacks[slot].midi_write;
            midi->flush = MidiFlush;
            return true;
        }
        case RETRO_ENVIRONMENT_GET_CAN_DUPE:
            *static_cast<bool *>(data) = true;
            return true;
        default:
            // Core options, disk control, VFS, performance and hardware
            // rendering: not offered. The core takes its defaults.
            return false;
        }
    }
    static void CoreLog(retro_log_level level, const char *format, ...)
    {
        char line[1024];
        va_list arguments;
        va_start(arguments, format);
        vsnprintf(line, sizeof line, format, arguments);
        va_end(arguments);
        for (char *p = line; *p; ++p)
            if (*p == '\n' || *p == '\r') *p = ' ';
        Logf("DOSVM core level=%u %s", (unsigned)level, line);
    }
    void OnVideo(const void *data, unsigned w, unsigned h, size_t pitch)
    {
        auto *self = this;
        if (!self || !data || !w || !h || data == RETRO_HW_FRAME_BUFFER_VALID) return;
        // The pictures of a machine that starts only to take a state are not shown.
        if (self->state_loading) return;
        std::lock_guard<std::mutex> guard(self->lock);
        const auto *rows = static_cast<const unsigned char *>(data);
        // The core hands over every frame, also when nothing moved; a
        // picture like the last one is no new picture, so a machine that
        // waits at its prompt costs the window nothing.
        if (self->newest >= 0 && self->width == w && self->height == h)
        {
            const auto &last = self->back[self->newest];
            bool same = true;
            for (unsigned y = 0; y < h && same; ++y)
                same = !memcmp(last.data() + (size_t)y * w, rows + y * pitch, (size_t)w * 4);
            if (same) return;
        }
        const int slot = self->newest < 0 ? 0 : 1 - self->newest;
        auto &buffer = self->back[slot];
        buffer.resize((size_t)w * h);
        for (unsigned y = 0; y < h; ++y)
            memcpy(buffer.data() + (size_t)y * w, rows + y * pitch, (size_t)w * 4);
        self->width = w;
        self->height = h;
        self->newest = slot;
        ++self->serial;
    }
    static bool MidiInputEnabled() { return false; }
    static bool MidiOutputEnabled() { return true; }
    static bool MidiRead(uint8_t *) { return false; }
    static bool MidiFlush() { return true; }
    static void AudioSample(int16_t, int16_t) {}
    size_t OnAudioBatch(const int16_t *data, size_t frames)
    {
        auto *self = this;
        if (!self || self->state_loading) return frames;
        // The synthesizer plays along with the frames of the machine, so its
        // notes keep the timing the MPU-401 bytes had.
        auto &mix = self->midi_mix;
        if (mix.size() < frames * 2) mix.resize(frames * 2);
        bool midi = false;
        {
            std::lock_guard<std::mutex> guard(self->midi_lock);
            if (self->midi_messages || self->synth.Sounding())
            {
                self->synth.Render(mix.data(), (unsigned)frames);
                midi = true;
            }
        }
        std::lock_guard<std::mutex> guard(self->lock);
        self->audio_made += frames;
        for (size_t i = 0; i < frames; ++i)
        {
            // Keep the newest sound when the window cannot drain.
            // Keeping the old head instead leaves a permanent audio delay
            // once the producer and consumer return to the same rate.
            if (self->ring_count == RingFrames)
            {
                self->ring_head = (self->ring_head + 1) % RingFrames;
                --self->ring_count;
            }
            const unsigned tail = (self->ring_head + self->ring_count) % RingFrames;
            int left = data[i * 2], right = data[i * 2 + 1];
            if (midi)
            {
                left += mix[i * 2];
                right += mix[i * 2 + 1];
                left = left < -32768 ? -32768 : left > 32767 ? 32767 : left;
                right = right < -32768 ? -32768 : right > 32767 ? 32767 : right;
            }
            self->ring[tail * 2] = (short)left;
            self->ring[tail * 2 + 1] = (short)right;
            ++self->ring_count;
        }
        return frames;
    }
    static void InputPoll() {}
    int16_t OnInputState(unsigned port, unsigned device, unsigned, unsigned id)
    {
        auto *self = this;
        if (!self || port) return 0;
        // A key is down from its press to its release, as on the PC's
        // keyboard: make code, typematic, break code. The core's check for
        // "sticky" keys asks here every frame. Runner thread only.
        if (device == RETRO_DEVICE_KEYBOARD) return id < RETROK_LAST && held[id] ? 1 : 0;
        if (device == RETRO_DEVICE_POINTER)
        {
            // The place of the pointer: for the core's own menus.
            std::lock_guard<std::mutex> guard(self->lock);
            switch (id)
            {
            case RETRO_DEVICE_ID_POINTER_X: return (int16_t)self->pointer_x;
            case RETRO_DEVICE_ID_POINTER_Y: return (int16_t)self->pointer_y;
            default: return 0;
            }
        }
        if (device == RETRO_DEVICE_MOUSE)
        {
            std::lock_guard<std::mutex> guard(self->lock);
            switch (id)
            {
            case RETRO_DEVICE_ID_MOUSE_X:
            {
                const int dx = self->mouse_dx;
                self->mouse_dx = 0;
                return (int16_t)dx;
            }
            case RETRO_DEVICE_ID_MOUSE_Y:
            {
                const int dy = self->mouse_dy;
                self->mouse_dy = 0;
                return (int16_t)dy;
            }
            case RETRO_DEVICE_ID_MOUSE_LEFT: return (self->mouse_shown & 1) ? 1 : 0;
            case RETRO_DEVICE_ID_MOUSE_RIGHT: return (self->mouse_shown & 2) ? 1 : 0;
            case RETRO_DEVICE_ID_MOUSE_MIDDLE: return (self->mouse_shown & 4) ? 1 : 0;
            default: return 0;
            }
        }
        return 0;
    }
};
Machine machines[MaxSessions];

// The callbacks of slot N: the core calls them without a context, so each
// slot has its own set that knows its Machine.
template <unsigned N> struct Slot
{
    static bool Environment(unsigned command, void *data) { return machines[N].OnEnvironment(command, data); }
    static void Video(const void *data, unsigned w, unsigned h, size_t pitch) { machines[N].OnVideo(data, w, h, pitch); }
    static size_t Audio(const int16_t *data, size_t frames) { return machines[N].OnAudioBatch(data, frames); }
    static int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id)
    {
        return machines[N].OnInputState(port, device, index, id);
    }
    static bool MidiWrite(uint8_t byte, uint32_t)
    {
        machines[N].MidiByte(byte);
        return true;
    }
    static constexpr SlotCallbacks callbacks = {Environment, Video, Audio, Input, MidiWrite};
};
#ifdef __APPLE__
const SlotCallbacks slot_callbacks[MaxSessions] = {Slot<0>::callbacks, Slot<1>::callbacks, Slot<2>::callbacks, Slot<3>::callbacks,
                                                   Slot<4>::callbacks, Slot<5>::callbacks, Slot<6>::callbacks, Slot<7>::callbacks};
#else
const SlotCallbacks slot_callbacks[MaxSessions] = {Slot<0>::callbacks};
#endif
std::mutex slots_lock;

DosVm::Session *ProviderStart(void *, const DosVm::Launch &launch, char *error, unsigned capacity)
{
    Machine *free_machine = nullptr;
    {
        std::lock_guard<std::mutex> guard(slots_lock);
        for (auto &m : machines)
            if (!m.in_use)
            {
                free_machine = &m;
                m.slot = unsigned(&m - machines);
                m.in_use = true;
                break;
            }
    }
    if (!free_machine)
    {
        snprintf(error, capacity, "no more than %u machine(s) at a time", MaxSessions);
        return nullptr;
    }
    if (!LoadDosCore(free_machine->slot, free_machine->core, error, capacity) || !free_machine->Start(launch, error, capacity))
    {
        free_machine->ReleaseDisks();
        free_machine->in_use = false;
        return nullptr;
    }
    return reinterpret_cast<DosVm::Session *>(free_machine);
}
void ProviderStop(void *, DosVm::Session *session)
{
    auto *m = reinterpret_cast<Machine *>(session);
    if (!m || !m->in_use) return;
    m->Stop();
    std::lock_guard<std::mutex> guard(slots_lock);
    m->in_use = false;
}
bool ProviderNewFrame(void *, DosVm::Session *session, unsigned seen, DosVm::Frame &out)
{
    return reinterpret_cast<Machine *>(session)->NewFrame(seen, out);
}
void ProviderKey(void *, DosVm::Session *session, unsigned vk, unsigned scan, bool extended, bool down)
{
    reinterpret_cast<Machine *>(session)->Key(vk, scan, extended, down);
}
void ProviderMouse(void *, DosVm::Session *session, int dx, int dy, unsigned x, unsigned y, unsigned buttons)
{
    reinterpret_cast<Machine *>(session)->Mouse(dx, dy, x, y, buttons);
}
unsigned ProviderAudio(void *, DosVm::Session *session, short *out, unsigned frames)
{
    return reinterpret_cast<Machine *>(session)->Audio(out, frames);
}
bool ProviderFinished(void *, DosVm::Session *session, bool &crashed, char *message, unsigned capacity)
{
    return reinterpret_cast<Machine *>(session)->Finished(crashed, message, capacity);
}
void ProviderPasteText(void *, DosVm::Session *session, const char *text) { reinterpret_cast<Machine *>(session)->PasteText(text); }
bool ProviderScreenText(void *, DosVm::Session *session, unsigned &columns, unsigned &rows, unsigned short *cells, unsigned capacity)
{
    return reinterpret_cast<Machine *>(session)->ScreenText(columns, rows, cells, capacity);
}
void ProviderPause(void *, DosVm::Session *session, bool on) { reinterpret_cast<Machine *>(session)->Pause(on); }
} // namespace

void Install(Logger log)
{
    logger = log;
    DosVm::Provider provider;
    provider.owner = machines;
    provider.Start = ProviderStart;
    provider.Stop = ProviderStop;
    provider.NewFrame = ProviderNewFrame;
    provider.Key = ProviderKey;
    provider.Mouse = ProviderMouse;
    provider.Audio = ProviderAudio;
    provider.Finished = ProviderFinished;
    provider.PasteText = ProviderPasteText;
    provider.ScreenText = ProviderScreenText;
    provider.Pause = ProviderPause;
    provider.ChangeDisk = [](void *, DosVm::Session *session, const DosVm::Disk &disk, char *error, unsigned capacity) {
        return reinterpret_cast<Machine *>(session)->ChangeDisk(disk, error, capacity);
    };
    DosVm::SetProvider(&provider);
}
void Uninstall()
{
    for (auto &m : machines)
        if (m.in_use)
        {
            m.Stop();
            m.in_use = false;
        }
    DosVm::SetProvider(nullptr);
}
unsigned AudioQueued(unsigned *count)
{
    unsigned frames = 0, running = 0;
    std::lock_guard<std::mutex> guard(slots_lock);
    for (auto &m : machines)
        if (m.in_use)
        {
            frames += m.AudioQueued();
            ++running;
        }
    if (count) *count = running;
    return frames;
}
namespace
{
// The one machine a state is about; null when none or several run.
Machine *StateMachine(std::string *reason)
{
    Machine *found = nullptr;
    unsigned count = 0;
    std::lock_guard<std::mutex> guard(slots_lock);
    for (auto &m : machines)
        if (m.in_use)
        {
            found = &m;
            ++count;
        }
    if (reason && !count) *reason = "No machine is running.";
    if (reason && count > 1) *reason = "Several machines are running. A state can hold only one.";
    return count == 1 ? found : nullptr;
}
} // namespace
std::string StateEngine()
{
    const char *core = getenv("NEODOS_CORE_ID");
    return "dos-" + std::to_string(StateFormat) + "-" + (core && *core ? core : NEODOS_CORE_ID);
}
bool StateReady(std::string &reason)
{
    Machine *m = StateMachine(&reason);
    return m && m->StateReady(reason);
}
void StateSave()
{
    if (Machine *m = StateMachine(nullptr)) m->StateAsk(false, {});
}
void StateLoad(std::vector<unsigned char> bytes)
{
    if (Machine *m = StateMachine(nullptr))
    {
        m->StateAsk(true, std::move(bytes));
        return;
    }
    std::lock_guard<std::mutex> guard(awaited_lock);
    awaited_state = std::move(bytes);
    state_awaited = true;
}
int StatePoll(std::vector<unsigned char> *bytes, std::string &error)
{
    {
        std::lock_guard<std::mutex> guard(awaited_lock);
        if (state_awaited) return 0;
    }
    Machine *m = StateMachine(&error);
    return m ? m->StatePoll(bytes, error) : -1;
}
void StateRelease()
{
    {
        // A state nobody took.
        std::lock_guard<std::mutex> guard(awaited_lock);
        if (state_awaited)
        {
            state_awaited = false;
            awaited_state.clear();
        }
    }
    std::lock_guard<std::mutex> guard(slots_lock);
    for (auto &m : machines)
        if (m.in_use) m.StateRelease();
}
StateExtras TakeStateExtras()
{
    Machine *m = StateMachine(nullptr);
    if (!m) return {};
    return {m->share.SaveNames(), m->router ? m->router->SaveConnections() : std::string()};
}
void GiveStateExtras(StateExtras extras)
{
    std::lock_guard<std::mutex> guard(awaited_lock);
    awaited_extras = std::move(extras);
}
void Pause(bool on)
{
    machine_pause = on;
    if (!on) return;
    const auto give_up = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    for (;;)
    {
        bool running = false;
        {
            std::lock_guard<std::mutex> guard(slots_lock);
            for (const auto &m : machines)
                if (!m.Standing()) running = true;
        }
        if (!running || std::chrono::steady_clock::now() >= give_up) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}
} // namespace HostDosVm
