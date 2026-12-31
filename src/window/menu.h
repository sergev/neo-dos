// SPDX-License-Identifier: GPL-2.0-or-later
// The menu bar of the MS-DOS window (src/window/neo_dos.cpp). On the Mac it is
// the menu bar of the system (src/window/menu_mac.mm); elsewhere there is
// none yet, and the keys of the window do the same (docs/Manual.md). The menu
// only queues what was chosen; the main loop takes it from there.
#pragma once
#include <string>
#include <vector>

namespace MsdosMenu
{
enum class Action
{
    None,
    InsertFloppy,
    NextFloppy,   // the next of the images given at the start
    EjectFloppy,
    InsertCdrom,
    EjectCdrom,
    Paste,
    CopyScreen,
    Pause,
    Restart,
    CtrlAltDelete,
    ReleaseMouse,
    Fullscreen,
    PowerOff,
    SaveState,
    LoadState, // path the name of a state, empty for the newest
    ShareFolder,
    StopSharing,
};
struct Request
{
    Action action = Action::None;
    std::string path;
};
struct State
{
    std::string floppy, cdrom; // the names shown; empty without a disk
    bool several_floppies = false, paused = false, captured = false, fullscreen = false;
    std::vector<std::string> states; // the newest first
    std::string share; // the name of the shared folder
};
#ifdef __APPLE__
void Install();
void Update(const State &state);
Request Take();
#else
inline void Install() {}
inline void Update(const State &) {}
inline Request Take() { return {}; }
#endif
} // namespace MsdosMenu
