// SPDX-License-Identifier: GPL-2.0-or-later
// The machine of MS-DOS: DOSBox Pure behind the interface of src/machine/dos_vm.h, driven
// over the libretro API. This provider answers the environment of the core,
// takes its pictures and its sound, and hands it the keys and the mouse. The
// core runs the machine on a thread of its own; retro_run is driven from a
// second thread that belongs to this provider, paced at the frame rate the
// core announces. The caller asks for the newest picture and gets a copy; the
// sound waits in a ring until the caller takes it.
// Up to eight machines at a time: the core keeps its whole state in globals,
// so each session runs on an image of the core of its own (LoadDosCore in
// src/machine/host_dos_vm.cpp). A ninth Start is refused with a reason.
#pragma once
#include "machine/dos_vm.h"
#include <string>
#include <vector>

namespace HostDosVm
{
using Logger = void (*)(const char *);
// Registers the provider with src/machine/dos_vm.h. `logger` takes the lines of the
// core's log; null prints them to stderr.
void Install(Logger logger);
void Uninstall();
// The pause of the whole machine : every DOS machine stops at
// its next frame boundary and goes on from there. Pause(true) answers when
// the runner threads stand, or after half a second.
void Pause(bool on);
// Frames of sound the machines have made and nobody has taken, and how many
// machines run.
unsigned AudioQueued(unsigned *machines = nullptr);

// --- Saved states -------------------------------------
// The state is everything the core serializes (processor, memory, devices) and
// what this provider holds beside it: the last picture, the pointer, the
// instruments and notes of the MIDI synthesizer.
// Saving and loading happen on the runner thread between two frames. A
// request is served at the next frame boundary; the machine then stands until
// StateRelease, so the caller can stop the rest of the machine (machine_pause)
// and copy the disks at exactly that moment.
// What a state of the DOS machine is laid out by: the number of this
// provider's part and the identity of the core it was built
// with (cmake/DosboxPure.cmake, NEODOS_CORE_ID), "dos-4-0123456789ab". A
// state made by another one is not put in. NEODOS_CORE_ID in the
// environment stands in for the core's part in the tests.
std::string StateEngine();
// Whether the one machine can be saved right now; the reason when not.
bool StateReady(std::string &reason);
// Asks the machine for its state.
void StateSave();
// Hands the machine a state to put in. Before the machine starts: the next
// machine takes it once it has begun to start MS-DOS; until then it shows and
// plays nothing, takes no input, and what it writes to its disks is dropped,
// because they are those of the state already. While a machine runs: it takes
// it at the next frame.
void StateLoad(std::vector<unsigned char> bytes);
// 0: not served yet. 1: done, the machine stands; a save hands its bytes
// out. -1: refused, with the reason.
int StatePoll(std::vector<unsigned char> *bytes, std::string &error);
// The machine goes on (after machine_pause has taken over, or at once).
void StateRelease();
// What the host holds beside the state of a machine started from a disk: asked
// while the machine stands with its state, and given back before the start of
// the machine that takes the state.
struct StateExtras
{
    std::string names;       // the names of the shared folder, src/machine/share.h
    std::string connections; // the open ones of the network, src/machine/ethernet.h
};
StateExtras TakeStateExtras();
void GiveStateExtras(StateExtras extras);
} // namespace HostDosVm
