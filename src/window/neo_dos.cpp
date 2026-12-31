// SPDX-License-Identifier: GPL-2.0-or-later
// The window of MS-DOS: one machine that starts from a disk image, its
// picture, keyboard, mouse and sound, and the disks in its drives. No part of
// Windows is in this program; the machine is DOSBox Pure behind
// src/machine/dos_vm.h. docs/Manual.md.
#include "machine/host_dos_vm.h"
#include "window/dialogs.h"
#include "window/first_start.h"
#include "window/menu.h"
#include "machine/script.h"
#include "setup/setup.h"
#include "machine/text.h"
#include "window/sound_pacer.h"
#include "window/usb_keys.h"
#include <SDL.h>
#include <algorithm>
#include <fstream>
#include <unistd.h>

namespace
{
using MsdosMenu::Action;

const char usage[] =
    "neo-dos [--disk IMAGE] [--disk-read-only IMAGE] [--floppy IMAGE]... [--cdrom IMAGE] [--share FOLDER | --no-share]\n"
    "          [--boot A|C] [--memory MB] [--machine NAME=VALUE]... [--scale N] [--no-network] [--fullscreen] [--verbose]\n"
    "neo-dos --state FOLDER | NAME | latest\n"
    "neo-dos --install [--reset] [--folder FOLDER] [IMAGE [IMAGE]]\n"
    "Drive H: is the home folder, unless --share names another one.\n"
    "Without --disk it starts the installed disk; the first start downloads the installation CD and installs it.\n"
    "--setup IMAGE installs from an image of the CD instead, or twice from the two installation disks.\n"
    "--install only installs, without a window; --reset replaces the installed disk and everything on it.\n";

bool verbose = false;
void Log(const char *line)
{
    if (verbose) fprintf(stderr, "%s\n", line);
}

// A script has nobody who answers a dialog.
bool Scripted()
{
    const char *path = getenv("NEODOS_SCRIPT");
    return path && *path;
}

// The box of the desktop on Linux; -1 leaves it to SDL, which has the one of
// the Mac. Without a display, as in the tests, nobody would answer.
int DesktopBox(const std::string &title, const std::string &text, const char *yes = "", const char *no = "")
{
#ifndef __APPLE__
    const char *driver = SDL_GetCurrentVideoDriver();
    if (driver && (!strcmp(driver, "x11") || !strcmp(driver, "wayland"))) return MsdosDialogs::Box(title, text, yes, no);
#endif
    return -1;
}

void Tell(SDL_Window *window, const char *title, const std::string &text)
{
    fprintf(stderr, "Neo-DOS: %s\n", text.c_str());
    if (!Scripted() && DesktopBox(title, text) < 0) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, text.c_str(), window);
}

std::string Name(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

class Window
{
  public:
    DosVm::Launch launch;
    std::string state; // the folder of a saved state to begin with
    std::vector<std::string> floppies; // of the command line; one is in the drive
    int scale = 0;
    bool fullscreen = false;
    MsdosApp::Package package;
    bool install = false;            // MS-DOS is not on the disk yet
    std::string warning;             // told once the window is there
    std::vector<std::string> images; // the installation CD or disks, when the command line names them

    int Run()
    {
        // The left button that takes the mouse also counts for DOS, and the
        // picture is scaled smoothly.
        SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
        if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO))
        {
            fprintf(stderr, "Neo-DOS: %s\n", SDL_GetError());
            return 1;
        }
        MsdosMenu::Install();
        HostDosVm::Install(Log);
        provider = DosVm::Current();
        const int height = scale ? 480 * scale : 720;
        window = SDL_CreateWindow("MS-DOS", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, height * 4 / 3, height,
                                  SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
        renderer = window ? SDL_CreateRenderer(window, -1, 0) : nullptr;
        if (!renderer)
        {
            Tell(window, "Neo-DOS", std::string("The window cannot be opened: ") + SDL_GetError());
            return 1;
        }
        SDL_SetWindowMinimumSize(window, 320, 240);
        if (fullscreen) SetFullscreen(true);
        OpenSound();
        if (!warning.empty()) Tell(window, "The shared folder is missing", warning);
        int result = install ? Install() : -1;
        if (result < 0 && !Start()) result = 1;
        if (result < 0)
        {
            LoadScript();
            result = Loop();
        }
        if (session) provider->Stop(provider->owner, session);
        if (sound) SDL_CloseAudioDevice(sound);
        HostDosVm::Uninstall();
        SDL_Quit();
        return result;
    }

  private:
    // The first start of the app: the installation CD becomes the disk C:.
    // The setup downloads it; when it cannot, the person chooses an image.
    // -1 to go on and start it, else the exit code.
    int Install()
    {
        const bool asked = images.empty();
        std::string missing; // why the person has to choose
        for (bool first = true;; first = false)
        {
            if (asked && !first && !ChooseDisks(missing)) return 0;
            MsdosApp::Setup setup;
            std::string step = "Preparing", shown;
            if (setup.Start(package, images))
                while (setup.Working(step))
                {
                    if (step != shown) SDL_SetWindowTitle(window, ("Installing MS-DOS - " + (shown = step)).c_str());
                    SDL_Event event;
                    for (bool more = SDL_WaitEventTimeout(&event, 50); more; more = SDL_PollEvent(&event))
                        if (event.type == SDL_QUIT) return 0; // ~Setup stops it
                    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
                    SDL_RenderClear(renderer);
                    SDL_RenderPresent(renderer);
                }
            if (setup.done) break;
            if (setup.no_disks)
            {
                missing = setup.error;
                continue;
            }
            Tell(window, "MS-DOS cannot be installed", setup.error);
            if (!asked) return 1;
        }
        auto &disk = launch.disks[2];
        disk.letter = 'C';
        snprintf(disk.path, sizeof disk.path, "%s", package.Disk().c_str());
        return -1;
    }
    bool ChooseDisks(const std::string &missing)
    {
        images.clear();
        if (Scripted()) return false;
        if (!MsdosDialogs::Available())
        {
            Tell(window, "MS-DOS is not installed yet",
                 (missing.empty() ? "" : missing + "\n\n") +
                 "To choose files here, Neo-DOS needs the program zenity or kdialog. Without them, install MS-DOS from a terminal: "
                 "start Neo-DOS with --setup dos71cd.iso.");
            return false;
        }
        if (!Ask("MS-DOS is not installed yet",
                 (missing.empty() ? "" : missing + "\n\n") +
                 "Neo-DOS needs the image of the installation CD of MS-DOS 7.1, usually dos71cd.iso, or those of its two installation disks. It "
                 "contains nothing of MS-DOS itself.\n\nImages are only read, and the installation takes a few seconds.", "Choose Image...", "Quit"))
            return false;
        images = MsdosDialogs::Choose(MsdosDialogs::Kind::Setup, "Choose the installation CD of MS-DOS 7.1, or both installation disks.", true);
        if (images.size() == 1 && !MsdosApp::IsCd(images[0]) &&
            Ask("Is there a second disk?",
                "You have chosen one image. Without installation disk 2 MS-DOS has no EDIT, SCANDISK, QBASIC, HELP and DOSSHELL.",
                "Choose Disk 2...", "Install Without It"))
            for (const auto &path : MsdosDialogs::Choose(MsdosDialogs::Kind::Floppy, "Choose the other installation disk.", false))
                images.push_back(path);
        if (images.size() > 2)
        {
            Tell(window, "Too many images", "Choose only the installation CD, or the two installation disks.");
            return ChooseDisks(missing);
        }
        return images.empty() ? ChooseDisks(missing) : true;
    }
    bool Start()
    {
        char error[1200] = {};
        if (state.empty()) session = provider->Start(provider->owner, launch, error, sizeof error);
        else
        {
            std::string reason;
            MsdosStates::Load(*provider, session, launch, state, reason);
            snprintf(error, sizeof error, "%s", reason.c_str());
            state.clear();
        }
        seen = 0;
        paused = false;
        if (!session) Tell(window, "MS-DOS cannot start", error);
        Show();
        return session != nullptr;
    }
    // The button at the front of the PC: also for a DOS that hangs.
    bool Restart()
    {
        ReleaseKeys();
        provider->Stop(provider->owner, session);
        session = nullptr;
        if (share_changed) snprintf(launch.share, sizeof launch.share, "%s", share.c_str());
        share_changed = false;
        return Start();
    }
    // Another shared folder, or none. MS-DOS looks for the drive when it starts.
    bool Share(const std::string &folder)
    {
        if (folder.size() >= sizeof launch.share)
        {
            Tell(window, "The folder cannot be shared", "Its path is too long.");
            return true;
        }
        if (package.Found() && !MsdosApp::RememberSharedFolder(package, folder))
            Tell(window, "The folder is not remembered", "Neo-DOS cannot write to " + package.home + ".");
        share = folder;
        share_changed = share != launch.share;
        if (!share_changed) return true;
        return Ask("Restart MS-DOS now?",
                   std::string("Drive H: ") + (folder.empty() ? "goes" : "changes") + " when the machine restarts. A program that still has files "
                   "open loses what it has not written.", "Restart", "Later") ? Restart() : true;
    }
    static std::string One(const std::vector<std::string> &paths) { return paths.empty() ? "" : paths[0]; }
    // The dialog takes the keyboard and the mouse.
    std::string Choose(MsdosDialogs::Kind kind, const char *message)
    {
        Capture(false);
        ReleaseKeys();
        if (Scripted()) return "";
        if (MsdosDialogs::Available()) return One(MsdosDialogs::Choose(kind, message, false));
        Tell(window, "Nothing to choose files with", "Install zenity or kdialog, or drop a disk image on the window.");
        return "";
    }

    int Loop()
    {
        for (;;)
        {
            SDL_Event event;
            bool more = SDL_WaitEventTimeout(&event, 4);
            for (; more; more = SDL_PollEvent(&event))
                if (!Handle(event)) return 0;
            for (auto request = MsdosMenu::Take(); request.action != Action::None; request = MsdosMenu::Take())
                if (!Do(request.action, request.path)) return session ? 0 : 1;
            if (!session) return 1;
            Sound();
            Picture();
            if (!note.empty() && SDL_GetTicks64() > note_end)
            {
                note.clear();
                Show();
            }
            if (script_at < script.size() && !ScriptStep()) return 1;
            bool crashed = false;
            char message[256] = {};
            if (provider->Finished(provider->owner, session, crashed, message, sizeof message))
            {
                if (!crashed) return 0; // DOS has switched the machine off
                Capture(false);
                Tell(window, "MS-DOS has stopped", message);
                return 1;
            }
        }
    }

    // --- The picture ---------------------------------------------------
    void Picture()
    {
        DosVm::Frame frame;
        const bool fresh = provider->NewFrame(provider->owner, session, seen, frame);
        if (fresh)
        {
            seen = frame.serial;
            if (!texture || (int)frame.width != texture_width || (int)frame.height != texture_height)
            {
                if (texture) SDL_DestroyTexture(texture);
                texture_width = (int)frame.width;
                texture_height = (int)frame.height;
                texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, texture_width, texture_height);
            }
            if (texture) SDL_UpdateTexture(texture, nullptr, frame.pixels, (int)frame.width * 4);
        }
        if (!fresh && !redraw) return;
        redraw = false;
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        const SDL_Rect place = Place();
        if (texture) SDL_RenderCopy(renderer, texture, nullptr, &place);
        SDL_RenderPresent(renderer);
    }
    // Every mode of a PC filled a screen of 4 to 3, whatever its pixels.
    SDL_Rect Place() const
    {
        int width = 0, height = 0;
        SDL_GetRendererOutputSize(renderer, &width, &height);
        const int fit = std::min(width, height * 4 / 3);
        return {(width - fit) / 2, (height - fit * 3 / 4) / 2, fit, fit * 3 / 4};
    }
    void SetFullscreen(bool on)
    {
        fullscreen = on;
        SDL_SetWindowFullscreen(window, on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
        redraw = true;
        Show();
    }

    // --- The sound -----------------------------------------------------
    void OpenSound()
    {
        SDL_AudioSpec want{}, have{};
        want.freq = DosVm::AudioRate;
        want.format = AUDIO_S16SYS;
        want.channels = 2;
        want.samples = 512;
        want.userdata = this;
        want.callback = [](void *owner, unsigned char *stream, int bytes) {
            static_cast<Window *>(owner)->pacer.Render((short *)stream, (unsigned)bytes / 4);
        };
        sound = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
        if (sound) SDL_PauseAudioDevice(sound, 0);
        else fprintf(stderr, "Neo-DOS: no sound: %s\n", SDL_GetError());
    }
    void Sound()
    {
        short samples[2048 * 2];
        while (const unsigned got = provider->Audio(provider->owner, session, samples, 2048))
        {
            if (!sound) continue;
            SDL_LockAudioDevice(sound);
            pacer.Push(samples, got);
            SDL_UnlockAudioDevice(sound);
        }
    }

    // --- The keyboard --------------------------------------------------
    static UsbKeys::Key Key(SDL_Scancode code)
    {
        // The keyboard of a PC; DOS has a layout of its own (KEYB).
        switch (code)
        {
        case SDL_SCANCODE_LCTRL: return {0x11, 0x1d, false};
        case SDL_SCANCODE_LSHIFT: return {0x10, 0x2a, false};
        case SDL_SCANCODE_LALT: return {0x12, 0x38, false};
        case SDL_SCANCODE_RCTRL: return {0x11, 0x1d, true};
        case SDL_SCANCODE_RSHIFT: return {0x10, 0x36, false};
        case SDL_SCANCODE_RALT: return {0x12, 0x38, true};
        default: return UsbKeys::Map((unsigned)code, 0x409, true);
        }
    }
    void Send(SDL_Scancode code, bool down)
    {
        const auto key = Key(code);
        if (!key.scan || code >= SDL_NUM_SCANCODES || held[code] == down) return;
        held[code] = down;
        provider->Key(provider->owner, session, key.vk, key.scan, key.extended, down);
    }
    // The window loses the keyboard: no key stays down in DOS.
    void ReleaseKeys()
    {
        for (int code = 0; code < SDL_NUM_SCANCODES; ++code)
            if (held[code]) Send((SDL_Scancode)code, false);
    }
    bool KeyEvent(const SDL_KeyboardEvent &event)
    {
        const auto code = event.keysym.scancode;
        const bool down = event.type == SDL_KEYDOWN;
        const bool both = (event.keysym.mod & KMOD_CTRL) && (event.keysym.mod & KMOD_ALT);
        if (!down)
        {
            // Ctrl and Alt pressed and let go, and nothing else between.
            if (chord && (code == SDL_SCANCODE_LCTRL || code == SDL_SCANCODE_RCTRL || code == SDL_SCANCODE_LALT || code == SDL_SCANCODE_RALT))
            {
                chord = false;
                Capture(false);
            }
            Send(code, false);
            return true;
        }
        if (event.repeat) return true; // the keyboard of the machine repeats by itself
        const bool modifier = code >= SDL_SCANCODE_LCTRL && code <= SDL_SCANCODE_RGUI;
        chord = both && modifier;
        if (event.keysym.mod & KMOD_GUI) return true; // the Mac's menu
        if (both && !modifier)
        {
            static const struct
            {
                SDL_Scancode code;
                Action action;
            } keys[] = {{SDL_SCANCODE_RETURN, Action::Fullscreen}, {SDL_SCANCODE_P, Action::Pause}, {SDL_SCANCODE_V, Action::Paste},
                        {SDL_SCANCODE_C, Action::CopyScreen},      {SDL_SCANCODE_N, Action::NextFloppy}, {SDL_SCANCODE_E, Action::EjectFloppy},
                        {SDL_SCANCODE_HOME, Action::Restart},     {SDL_SCANCODE_S, Action::SaveState},  {SDL_SCANCODE_L, Action::LoadState},
                        {SDL_SCANCODE_O, Action::InsertFloppy},   {SDL_SCANCODE_H, Action::ShareFolder}};
            for (const auto &key : keys)
                if (key.code == code) return Do(key.action, "");
        }
        Send(code, true);
        return true;
    }

    // --- The mouse -----------------------------------------------------
    // A PS/2 mouse only reports steps, so DOS cannot follow the pointer of
    // the host: a click gives it the mouse, Ctrl+Alt takes it back.
    void Capture(bool on)
    {
        if (captured == on) return;
        captured = on;
        SDL_SetRelativeMouseMode(on ? SDL_TRUE : SDL_FALSE);
        rest_x = rest_y = 0;
        if (!on && buttons)
        {
            buttons = 0;
            provider->Mouse(provider->owner, session, 0, 0, 32768, 32768, 0);
        }
        Show();
    }
    void MouseEvent(const SDL_Event &event)
    {
        int dx = 0, dy = 0;
        if (event.type == SDL_MOUSEMOTION)
        {
            // The steps in the pixels of the mode DOS shows; what the division
            // leaves counts for the next, so slow movement arrives.
            int width = 0, height = 0;
            SDL_GetWindowSize(window, &width, &height);
            const float shown = (float)std::min(width, height * 4 / 3);
            const float factor = texture_width && shown > 0 ? 640.0f / shown : 1.0f;
            rest_x += (float)event.motion.xrel * factor;
            rest_y += (float)event.motion.yrel * factor;
            dx = (int)rest_x;
            dy = (int)rest_y;
            rest_x -= (float)dx;
            rest_y -= (float)dy;
            if (!dx && !dy) return;
        }
        else
        {
            const unsigned bit = event.button.button == SDL_BUTTON_LEFT ? 1 : event.button.button == SDL_BUTTON_RIGHT ? 2
                               : event.button.button == SDL_BUTTON_MIDDLE ? 4 : 0;
            buttons = event.type == SDL_MOUSEBUTTONDOWN ? buttons | bit : buttons & ~bit;
        }
        provider->Mouse(provider->owner, session, dx, dy, 32768, 32768, buttons);
    }

    // --- The disks -----------------------------------------------------
    DosVm::Disk &Drive(char letter, bool cdrom)
    {
        for (auto &disk : launch.disks)
            if (disk.letter == letter && disk.cdrom == cdrom) return disk;
        return launch.disks[0]; // both drives are always there, main() sees to it
    }
    void Insert(char letter, bool cdrom, const std::string &path)
    {
        DosVm::Disk disk;
        disk.letter = letter;
        disk.cdrom = cdrom;
        disk.read_only = !path.empty() && (cdrom || access(path.c_str(), W_OK));
        snprintf(disk.path, sizeof disk.path, "%s", path.c_str());
        auto &drive = Drive(letter, cdrom);
        if (path == drive.path) return;
        char error[1200] = {};
        if (!provider->ChangeDisk(provider->owner, session, disk, error, sizeof error))
        {
            Capture(false);
            Tell(window, cdrom ? "The CD-ROM cannot be inserted" : "The floppy disk cannot be inserted", error);
            return;
        }
        drive = disk;
        Show();
    }
    void Dropped(const std::string &path)
    {
        const auto dot = path.rfind('.');
        std::string kind = dot == std::string::npos ? "" : path.substr(dot + 1);
        for (char &c : kind) c = (char)tolower(c);
        const bool cdrom = kind == "iso" || kind == "cue" || kind == "chd";
        Insert(cdrom ? 'D' : 'A', cdrom, path);
    }

    // --- What the person asks for --------------------------------------
    bool Do(Action action, const std::string &path)
    {
        switch (action)
        {
        case Action::None: break;
        case Action::InsertFloppy:
        case Action::InsertCdrom:
        {
            const bool cdrom = action == Action::InsertCdrom;
            const std::string chosen = Choose(cdrom ? MsdosDialogs::Kind::Cdrom : MsdosDialogs::Kind::Floppy,
                                              cdrom ? "Choose the image of a CD-ROM." : "Choose the image of a floppy disk.");
            if (!chosen.empty()) Insert(cdrom ? 'D' : 'A', cdrom, chosen);
            break;
        }
        case Action::ShareFolder:
        {
            const std::string folder = Choose(MsdosDialogs::Kind::Folder, "Choose the folder MS-DOS sees as drive H:");
            return folder.empty() ? true : Share(folder);
        }
        case Action::StopSharing: return Share("");
        case Action::EjectFloppy: Insert('A', false, ""); break;
        case Action::EjectCdrom: Insert('D', true, ""); break;
        case Action::NextFloppy:
        {
            if (floppies.empty()) break;
            const auto now = std::find(floppies.begin(), floppies.end(), Drive('A', false).path);
            const size_t next = now == floppies.end() ? 0 : size_t(now - floppies.begin() + 1) % floppies.size();
            Insert('A', false, floppies[next]);
            break;
        }
        case Action::Paste:
            if (char *text = SDL_GetClipboardText())
            {
                ReleaseKeys();
                provider->PasteText(provider->owner, session, MsdosText::ToKeyboard(text).c_str());
                SDL_free(text);
            }
            break;
        case Action::CopyScreen:
        {
            unsigned short cells[80 * 50];
            unsigned columns = 0, rows = 0;
            if (provider->ScreenText(provider->owner, session, columns, rows, cells, 80 * 50))
                SDL_SetClipboardText(MsdosText::FromScreen(cells, columns, rows).c_str());
            break;
        }
        case Action::Pause:
            paused = !paused;
            provider->Pause(provider->owner, session, paused);
            Show();
            break;
        case Action::Fullscreen: SetFullscreen(!fullscreen); break;
        case Action::ReleaseMouse: Capture(false); break;
        case Action::CtrlAltDelete:
            for (const bool down : {true, false})
                for (const auto code : {SDL_SCANCODE_LCTRL, SDL_SCANCODE_LALT, SDL_SCANCODE_DELETE}) Send(code, down);
            break;
        case Action::Restart: return Restart();
        case Action::SaveState:
        {
            std::string name, error;
            const bool saved = MsdosStates::Save(launch, MsdosStates::Folder(launch), name, error);
            if (!saved)
            {
                Capture(false);
                Tell(window, "The state cannot be saved", error);
            }
            else Note("State saved");
            break;
        }
        case Action::LoadState: LoadState(path); break;
        case Action::PowerOff: return !MayEnd();
        }
        return true;
    }
    void LoadState(std::string name)
    {
        const std::string folder = MsdosStates::Folder(launch);
        const auto states = MsdosStates::List(folder);
        Capture(false);
        if (states.empty()) return Tell(window, "There is no saved state", "Save one first; states are kept beside the hard disk image.");
        if (name.empty()) name = states.front();
        if (!Ask("Load the state " + name + "?",
                 "MS-DOS goes back to that moment, and so does its disk: files written since then are no longer on it. The disk as it is "
                 "now is kept beside it as NAME.before-load until you load a state again.", "Load"))
            return;
        ReleaseKeys();
        std::string error;
        const bool loaded = MsdosStates::Load(*provider, session, launch, folder + "/" + name, error);
        seen = 0;
        paused = false;
        if (!loaded) Tell(window, "The state cannot be loaded", error);
        else
        {
            share_changed = false; // the state has its own
            Note("State loaded");
        }
        Show();
    }
    // A word in the title for two seconds.
    void Note(const char *text)
    {
        note = text;
        note_end = SDL_GetTicks64() + 2000;
        Show();
    }
    // Everything DOS has written is in the image already, but not what a
    // program still holds in memory.
    bool MayEnd()
    {
        Capture(false);
        return Ask("Switch the machine off?",
                   "MS-DOS is running. A program that still has files open loses what it has not written.", "Switch Off");
    }
    bool Ask(const std::string &title, const std::string &text, const char *yes, const char *no = "Cancel")
    {
        if (Scripted()) return true;
        const int chosen = DesktopBox(title, text, yes, no);
        if (chosen >= 0) return chosen == 1;
        const SDL_MessageBoxButtonData choices[] = {{SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, no},
                                                    {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, yes}};
        const SDL_MessageBoxData box = {SDL_MESSAGEBOX_WARNING, window, title.c_str(), text.c_str(),
                                        2, choices, nullptr};
        int answer = 1;
        if (SDL_ShowMessageBox(&box, &answer)) return true;
        return answer == 1;
    }

    bool Handle(const SDL_Event &event)
    {
        switch (event.type)
        {
        case SDL_QUIT: return !MayEnd();
        case SDL_KEYDOWN:
        case SDL_KEYUP: return KeyEvent(event.key);
        case SDL_MOUSEBUTTONDOWN:
            if (!captured)
            {
                Capture(true);
                break;
            }
            MouseEvent(event);
            break;
        case SDL_MOUSEBUTTONUP:
        case SDL_MOUSEMOTION:
            if (captured) MouseEvent(event);
            break;
        case SDL_DROPFILE:
            Dropped(event.drop.file);
            SDL_free(event.drop.file);
            break;
        case SDL_WINDOWEVENT:
            redraw = true;
            if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST)
            {
                ReleaseKeys();
                Capture(false);
            }
            break;
        default: break;
        }
        return true;
    }
    void Show()
    {
        const char *floppy = Drive('A', false).path;
        std::string title = "MS-DOS";
        if (floppy[0]) title += " - A: " + Name(floppy);
        if (paused) title += " - Paused";
        if (!note.empty()) title += " - " + note;
        if (captured)
#ifdef __APPLE__
            title += " - Control+Option releases the mouse";
#else
            title += " - Ctrl+Alt releases the mouse";
#endif
        SDL_SetWindowTitle(window, title.c_str());
        MsdosMenu::Update({Name(floppy), Name(Drive('D', true).path), floppies.size() > 1, paused, captured, fullscreen,
                           MsdosStates::List(MsdosStates::Folder(launch)), Name(launch.share)});
    }

    // --- For tests/test_msdos_window.py --------------------------------
    // NEODOS_SCRIPT names a file of steps that go through the events of
    // SDL as those of a person do: `expect TEXT`, `down SCANCODE`,
    // `up SCANCODE`, `press SCANCODE...`, `move X Y`, `click`, `drop PATH`,
    // `do NUMBER` (an Action), `share FOLDER`, `clipboard TEXT`, `clipboard-has TEXT`,
    // `picture PATH` (a BMP of the window), `wait MILLISECONDS`, `quit`.
    void LoadScript()
    {
        if (!Scripted()) return;
        std::ifstream file(getenv("NEODOS_SCRIPT"));
        for (std::string line; std::getline(file, line);)
            if (!line.empty()) script.push_back(line);
        script_time = SDL_GetTicks64();
    }
    static void PushKey(SDL_Scancode code, bool down, unsigned mod)
    {
        SDL_Event event{};
        event.type = down ? SDL_KEYDOWN : SDL_KEYUP;
        event.key.keysym.scancode = code;
        event.key.keysym.mod = (Uint16)mod;
        SDL_PushEvent(&event);
    }
    bool ScriptStep()
    {
        const auto now = SDL_GetTicks64();
        if (now < script_next) return true;
        const std::string &line = script[script_at];
        const auto space = line.find(' ');
        const std::string verb = line.substr(0, space), value = space == std::string::npos ? "" : line.substr(space + 1);
        script_next = now + 60;
        bool done = true;
        SDL_Event event{};
        if (verb == "expect")
        {
            done = false;
            for (const auto &row : MsdosScript::Runner(*provider, session).Screen())
                done |= row.find(value) != std::string::npos;
        }
        else if (verb == "down" || verb == "up")
        {
            const int code = atoi(value.c_str());
            const unsigned bit = code == SDL_SCANCODE_LCTRL ? KMOD_LCTRL : code == SDL_SCANCODE_LALT ? KMOD_LALT : code == SDL_SCANCODE_LSHIFT ? KMOD_LSHIFT : 0u;
            script_mod = verb == "down" ? script_mod | bit : script_mod & ~bit;
            PushKey((SDL_Scancode)code, verb == "down", script_mod);
        }
        else if (verb == "move")
        {
            event.type = SDL_MOUSEMOTION;
            sscanf(value.c_str(), "%d %d", &event.motion.xrel, &event.motion.yrel);
            SDL_PushEvent(&event);
        }
        else if (verb == "click")
        {
            event.type = SDL_MOUSEBUTTONDOWN;
            event.button.button = SDL_BUTTON_LEFT;
            SDL_PushEvent(&event);
            event.type = SDL_MOUSEBUTTONUP;
            SDL_PushEvent(&event);
        }
        else if (verb == "drop") Dropped(value);
        else if (verb == "do") done = Do((Action)atoi(value.c_str()), "") || true;
        else if (verb == "share") done = Share(value) || true;
        else if (verb == "clipboard") SDL_SetClipboardText((value + "\n").c_str());
        else if (verb == "clipboard-has")
        {
            char *text = SDL_GetClipboardText();
            done = text && strstr(text, value.c_str());
            SDL_free(text);
        }
        else if (verb == "picture")
        {
            int width = 0, height = 0;
            SDL_GetRendererOutputSize(renderer, &width, &height);
            const SDL_Rect place = Place();
            if (texture) SDL_RenderCopy(renderer, texture, nullptr, &place);
            SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0, width, height, 32, SDL_PIXELFORMAT_ARGB8888);
            SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_ARGB8888, surface->pixels, surface->pitch);
            SDL_SaveBMP(surface, value.c_str());
            SDL_FreeSurface(surface);
        }
        else if (verb == "wait") script_next = now + (unsigned)atoi(value.c_str());
        else if (verb == "quit")
        {
            event.type = SDL_QUIT;
            SDL_PushEvent(&event);
        }
        if (done)
        {
            ++script_at;
            script_time = now;
        }
        else if (now - script_time > 25000)
        {
            fprintf(stderr, "Neo-DOS: the script waits in vain for: %s\n", line.c_str());
            MsdosScript::Runner(*provider, session).Print("window");
            return false;
        }
        return true;
    }

    const DosVm::Provider *provider = nullptr;
    DosVm::Session *session = nullptr;
    SDL_Window *window = nullptr;
    SDL_Renderer *renderer = nullptr;
    SDL_Texture *texture = nullptr;
    int texture_width = 0, texture_height = 0;
    unsigned seen = 0;
    bool redraw = true, paused = false, captured = false, chord = false;
    bool held[SDL_NUM_SCANCODES] = {};
    unsigned buttons = 0;
    std::string share; // for the next restart
    bool share_changed = false;
    std::string note;
    unsigned long long note_end = 0;
    float rest_x = 0, rest_y = 0;
    SDL_AudioDeviceID sound = 0;
    DosVm::SoundPacer pacer;
    std::vector<std::string> script;
    size_t script_at = 0;
    unsigned script_mod = 0;
    unsigned long long script_next = 0, script_time = 0;
};
} // namespace

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--install")) return MsdosSetup(argc - 1, argv + 1);
    static Window window; // the sound of half a second and the launch are large
    auto &launch = window.launch;
    launch.memory_mb = 32;
    std::string cdrom;
    unsigned disks = 2; // the floppy and the CD-ROM drive come first, also empty
    char next = 'C';
    bool network = true, sharing = true;
    const auto package = window.package = MsdosApp::Find();
    for (int i = 1; i < argc; ++i)
    {
        const std::string name = argv[i];
        if (name == "--fullscreen") window.fullscreen = true;
        else if (name == "--verbose") verbose = true;
        else if (name == "--no-network") network = false;
        else if (name == "--no-share") sharing = false;
        else if (++i >= argc)
        {
            fprintf(stderr, "%s", usage);
            return 2;
        }
        else if (name == "--floppy") window.floppies.push_back(argv[i]);
        else if (name == "--cdrom") cdrom = argv[i];
        else if (name == "--share") snprintf(launch.share, sizeof launch.share, "%s", argv[i]);
        else if (name == "--state") window.state = argv[i];
        else if (name == "--setup" && package.Found() && window.images.size() < 2) window.images.push_back(argv[i]);
        else if (name == "--boot") launch.boot_drive = (char)(argv[i][0] & 0x5f);
        else if (name == "--memory") launch.memory_mb = (unsigned)atoi(argv[i]);
        else if (name == "--scale") window.scale = std::clamp(atoi(argv[i]), 1, 8);
        else if (name == "--machine")
        {
            const size_t used = strlen(launch.options);
            snprintf(launch.options + used, sizeof launch.options - used, "%s\n", argv[i]);
        }
        else if ((name == "--disk" || name == "--disk-read-only") && next <= 'F')
        {
            auto &disk = launch.disks[disks++];
            disk.letter = next++;
            disk.read_only = name != "--disk";
            snprintf(disk.path, sizeof disk.path, "%s", argv[i]);
        }
        else
        {
            fprintf(stderr, "unknown argument %s\n%s", name.c_str(), usage);
            return 2;
        }
    }
    if (package.Found())
    {
        const bool installed = MsdosApp::Exists(package.Disk());
        if (installed && !window.images.empty())
        {
            fprintf(stderr, "Neo-DOS: MS-DOS is installed already, in %s\n", package.Disk().c_str());
            return 1;
        }
        if (next == 'C' && installed)
        {
            launch.disks[disks].letter = next++;
            snprintf(launch.disks[disks++].path, sizeof launch.disks[0].path, "%s", package.Disk().c_str());
        }
        else if (next == 'C' && window.state.empty() && window.floppies.empty() && launch.boot_drive != 'A')
        {
            window.install = true;
            launch.boot_drive = 'C';
        }
        if (window.state == "latest" || (!window.state.empty() && window.state.find('/') == std::string::npos))
        {
            const auto states = MsdosStates::List(package.home + "/states");
            if (window.state == "latest" && !states.empty()) window.state = states.front();
            window.state = package.home + "/states/" + window.state;
        }
    }
    if (sharing && !launch.share[0])
    {
        std::string share = MsdosApp::HomeFolder(), chosen;
        if (package.Found() && MsdosApp::SharedFolder(package, chosen))
        {
            // A folder that is gone, perhaps with its disk, must not keep MS-DOS from starting.
            if (chosen.empty() || MsdosApp::Readable(chosen)) share = chosen;
            else window.warning = "The folder " + chosen + " is not there. Drive H: is your home folder until it is back.";
        }
        if (share.size() < sizeof launch.share) snprintf(launch.share, sizeof launch.share, "%s", share.c_str());
    }
    if (network)
    {
        const size_t used = strlen(launch.options);
        snprintf(launch.options + used, sizeof launch.options - used, "network_card=ne2000\n");
    }
    launch.disks[0].letter = 'A';
    launch.disks[1].letter = 'D';
    launch.disks[1].cdrom = launch.disks[1].read_only = true;
    if (!window.floppies.empty())
    {
        snprintf(launch.disks[0].path, sizeof launch.disks[0].path, "%s", window.floppies[0].c_str());
        // An image without write permission is a disk with its tab open.
        launch.disks[0].read_only = access(launch.disks[0].path, W_OK) != 0;
    }
    snprintf(launch.disks[1].path, sizeof launch.disks[1].path, "%s", cdrom.c_str());
    if (!launch.boot_drive) launch.boot_drive = next > 'C' ? 'C' : 'A';
    return window.Run();
}
