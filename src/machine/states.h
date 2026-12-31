// SPDX-License-Identifier: GPL-2.0-or-later
// Saved states of a machine that runs MS-DOS. A state is a folder:
//   machine.state  the machine (HostDosVm::StateSave)
//   disk-C.vhd     the disk in drive C: at that moment, and so for each drive
//                  MS-DOS can write to; .img when the image is not a .vhd
//   names          the 8.3 names of the shared folder
//   connections    the open connections of the network
//   state.txt      what the machine was started with, a line each
// The memory of MS-DOS knows what is on its disks, so the two are only right
// together: loading a state also puts its disks back. A disk that has changed
// since is not lost, it is kept beside the new one as NAME.before-load, until
// the next load. The files of a shared folder are the host's and stay as
// they are.
#pragma once
#include "machine/host_dos_vm.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <iterator>
#include <string>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>
#ifdef __APPLE__
#include <copyfile.h>
#include <sys/clonefile.h>
#else
#include <linux/fs.h>
#include <sys/ioctl.h>
#endif

namespace MsdosStates
{
// Where the states of a machine are: beside its first hard disk.
inline std::string Folder(const DosVm::Launch &launch)
{
    for (const auto &disk : launch.disks)
        if (disk.letter == 'C' && !disk.cdrom && disk.path[0])
        {
            const std::string path = disk.path;
            const auto slash = path.rfind('/');
            return (slash == std::string::npos ? "" : path.substr(0, slash + 1)) + "states";
        }
    return "";
}
// The states of a folder, the newest first.
inline std::vector<std::string> List(const std::string &folder)
{
    std::vector<std::string> names;
    if (DIR *directory = folder.empty() ? nullptr : opendir(folder.c_str()))
    {
        while (const dirent *entry = readdir(directory))
            if (entry->d_name[0] != '.' && !access((folder + "/" + entry->d_name + "/state.txt").c_str(), R_OK)) names.push_back(entry->d_name);
        closedir(directory);
    }
    std::sort(names.rbegin(), names.rend());
    return names;
}

// A copy that shares its blocks with the original where the file system can,
// and leaves the empty parts of the disk empty where it cannot.
inline bool Clone(const std::string &from, const std::string &to)
{
#ifdef __APPLE__
    if (!clonefile(from.c_str(), to.c_str(), 0)) return true;
    return !copyfile(from.c_str(), to.c_str(), nullptr, COPYFILE_DATA_SPARSE) || !copyfile(from.c_str(), to.c_str(), nullptr, COPYFILE_DATA);
#else
    const int in = open(from.c_str(), O_RDONLY | O_CLOEXEC), out = open(to.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    struct stat info = {};
    bool okay = in >= 0 && out >= 0 && !fstat(in, &info) && !ftruncate(out, info.st_size);
    if (okay && ioctl(out, FICLONE, in))
    {
        std::vector<char> block(1 << 20);
        for (off_t at = 0; okay && (at = lseek(in, at, SEEK_DATA)) >= 0;)
        {
            const off_t end = lseek(in, at, SEEK_HOLE);
            while (okay && at < end)
            {
                const ssize_t got = pread(in, block.data(), size_t(std::min<off_t>(end - at, off_t(block.size()))), at);
                okay = got > 0 && pwrite(out, block.data(), size_t(got), at) == got;
                at += got;
            }
        }
    }
    if (in >= 0) close(in);
    if (out >= 0) okay &= !close(out);
    return okay;
#endif
}
// Tells whether a file is still the one it was: its size and last change.
inline std::string Stamp(const std::string &path)
{
    struct stat info = {};
    if (stat(path.c_str(), &info)) return "none";
#ifdef __APPLE__
    const timespec changed = info.st_mtimespec;
#else
    const timespec changed = info.st_mtim;
#endif
    return std::to_string((long long)info.st_size) + ":" + std::to_string((long long)changed.tv_sec) + ":" + std::to_string(changed.tv_nsec);
}
inline void RemoveFolder(const std::string &folder)
{
    if (DIR *directory = opendir(folder.c_str()))
    {
        while (const dirent *entry = readdir(directory)) unlink((folder + "/" + entry->d_name).c_str());
        closedir(directory);
    }
    rmdir(folder.c_str());
}
inline bool Write(const std::string &path, const void *data, size_t size)
{
    std::ofstream file(path, std::ios::binary);
    file.write(static_cast<const char *>(data), (std::streamsize)size);
    file.close();
    return !file.fail();
}
// Waits for the machine to have done what StateSave or StateLoad asked.
inline bool Await(std::vector<unsigned char> *bytes, std::string &error)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    for (;;)
    {
        const int result = HostDosVm::StatePoll(bytes, error);
        if (result > 0) return true;
        if (result < 0) return false;
        if (std::chrono::steady_clock::now() > end)
        {
            error = "The machine did not come to a place where that is possible. Try again in a moment.";
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

inline std::string DiskFile(char letter, const std::string &path)
{
    const bool vhd = path.size() > 4 && !strcasecmp(path.c_str() + path.size() - 4, ".vhd");
    return std::string("disk-") + letter + (vhd ? ".vhd" : ".img");
}

// Saves the running machine into `folder`/`name`. The machine stands only as
// long as that takes.
inline bool Save(const DosVm::Launch &launch, const std::string &folder, std::string &name, std::string &error)
{
    error.clear();
    if (folder.empty()) return error = "States are kept beside the hard disk image, and this machine has no hard disk.", false;
    for (const auto &disk : launch.disks)
        if (disk.letter >= 'C' && !disk.cdrom && disk.path[0] && disk.read_only)
            return error = "This machine drops what MS-DOS writes to its hard disk, so a state would not be complete.", false;
    if (!HostDosVm::StateReady(error)) return false;
    if (mkdir(folder.c_str(), 0777) && errno != EEXIST) return error = "The folder " + folder + " cannot be made: " + strerror(errno), false;
    if (name.empty())
    {
        char text[32];
        const time_t now = time(nullptr);
        strftime(text, sizeof text, "%Y-%m-%d %H.%M.%S", localtime(&now));
        name = text;
        for (int again = 2; !access((folder + "/" + name).c_str(), F_OK); ++again) name = std::string(text) + " (" + std::to_string(again) + ")";
    }
    const std::string place = folder + "/" + name, fresh = folder + "/.new-" + std::to_string((long)getpid());
    if (!access(place.c_str(), F_OK)) return error = "There is a state " + name + " already.", false;
    RemoveFolder(fresh);
    std::vector<unsigned char> bytes;
    HostDosVm::StateSave();
    bool okay = Await(&bytes, error);
    if (okay && mkdir(fresh.c_str(), 0777)) okay = false;
    std::string text = "neo-dos-state 1\nengine=" + HostDosVm::StateEngine() + "\nboot=" + launch.boot_drive +
                       "\nmemory=" + std::to_string(launch.memory_mb) + "\nshare=" + launch.share + "\n";
    for (size_t at = 0, end; at < strlen(launch.options); at = end + 1)
    {
        const std::string options = launch.options;
        end = std::min(options.find('\n', at), options.size());
        text += "option=" + options.substr(at, end - at) + "\n";
    }
    for (const auto &disk : launch.disks)
    {
        if (!okay || !disk.letter) continue;
        const bool kept = !disk.cdrom && !disk.read_only && disk.path[0];
        char real[4096];
        const std::string path = disk.path[0] && realpath(disk.path, real) ? real : disk.path;
        if (kept) okay = Clone(disk.path, fresh + "/" + DiskFile(disk.letter, path));
        text += std::string("disk=") + disk.letter + " " + (disk.cdrom ? "cdrom" : disk.read_only ? "read-only" : "kept") + " " +
                (kept ? Stamp(disk.path) : "-") + " " + path + "\n";
    }
    if (okay)
    {
        const auto extras = HostDosVm::TakeStateExtras();
        okay = Write(fresh + "/machine.state", bytes.data(), bytes.size()) && Write(fresh + "/names", extras.names.data(), extras.names.size()) &&
               Write(fresh + "/connections", extras.connections.data(), extras.connections.size()) &&
               Write(fresh + "/state.txt", text.data(), text.size()) && !rename(fresh.c_str(), place.c_str());
    }
    if (!okay && error.empty()) error = std::string("The state cannot be written: ") + strerror(errno);
    HostDosVm::StateRelease();
    if (!okay) RemoveFolder(fresh);
    return okay;
}

struct Loaded
{
    DosVm::Launch launch;
    std::vector<unsigned char> bytes;
    HostDosVm::StateExtras extras;
    std::string folder;
    struct Disk
    {
        std::string path, stamp, copy;
    };
    std::vector<Disk> disks;
};
// Reads a state and checks it, and changes nothing yet.
inline bool Read(const std::string &folder, Loaded &out, std::string &error)
{
    std::ifstream text(folder + "/state.txt"), machine(folder + "/machine.state", std::ios::binary), names(folder + "/names", std::ios::binary),
        connections(folder + "/connections", std::ios::binary);
    std::string line;
    if (!std::getline(text, line) || line != "neo-dos-state 1" || !machine) return error = folder + " is no saved state.", false;
    out = Loaded();
    out.folder = folder;
    unsigned drives = 0;
    std::string engine, options;
    bool okay = true;
    while (std::getline(text, line))
    {
        const auto equal = line.find('=');
        const std::string key = line.substr(0, equal), value = equal == std::string::npos ? "" : line.substr(equal + 1);
        if (key == "engine") engine = value;
        else if (key == "boot") out.launch.boot_drive = value.empty() ? char(0) : value[0];
        else if (key == "memory") out.launch.memory_mb = (unsigned)atoi(value.c_str());
        else if (key == "share") okay &= (size_t)snprintf(out.launch.share, sizeof out.launch.share, "%s", value.c_str()) < sizeof out.launch.share;
        else if (key == "option") options += value + "\n";
        else if (key == "disk")
        {
            const auto first = value.find(' '), second = value.find(' ', first + 1), third = value.find(' ', second + 1);
            if (first != 1 || second == std::string::npos || third == std::string::npos || drives == DosVm::DiskCapacity) { okay = false; break; }
            const std::string kind = value.substr(2, second - 2), path = value.substr(third + 1);
            auto &disk = out.launch.disks[drives++];
            disk.letter = value[0];
            disk.cdrom = kind == "cdrom";
            disk.read_only = kind != "kept";
            okay &= (size_t)snprintf(disk.path, sizeof disk.path, "%s", path.c_str()) < sizeof disk.path;
            if (kind != "kept" || path.empty())
            {
                disk.read_only = !path.empty() || disk.cdrom;
                continue;
            }
            out.disks.push_back({path, value.substr(second + 1, third - second - 1), folder + "/" + DiskFile(disk.letter, path)});
            okay &= !access(out.disks.back().copy.c_str(), R_OK);
        }
    }
    okay &= (size_t)snprintf(out.launch.options, sizeof out.launch.options, "%s", options.c_str()) < sizeof out.launch.options;
    out.bytes.assign(std::istreambuf_iterator<char>(machine), {});
    out.extras.names.assign(std::istreambuf_iterator<char>(names), {});
    out.extras.connections.assign(std::istreambuf_iterator<char>(connections), {});
    if (!okay || out.bytes.empty() || !out.launch.boot_drive) return error = "The state " + folder + " is not complete.", false;
    if (engine != HostDosVm::StateEngine()) return error = "The state was saved by another version of this program, whose machine is not the same.", false;
    return true;
}

// Puts the disks of a state where they were. `undo` names those it replaced.
inline bool PlaceDisks(const Loaded &state, std::vector<std::string> &undo, std::string &error)
{
    for (const auto &disk : state.disks)
    {
        if (Stamp(disk.path) == disk.stamp) continue;
        const int lock = open(disk.path.c_str(), O_RDONLY | O_CLOEXEC);
        const bool busy = lock >= 0 && flock(lock, LOCK_EX | LOCK_NB);
        const std::string fresh = disk.path + ".loading", old = disk.path + ".before-load";
        unlink(fresh.c_str());
        const bool okay = !busy && Clone(disk.copy, fresh) && (lock < 0 || !rename(disk.path.c_str(), old.c_str()));
        if (okay && !rename(fresh.c_str(), disk.path.c_str())) undo.push_back(disk.path);
        else
        {
            error = busy ? "The disk image " + disk.path + " is in use by another machine."
                         : "The disk image " + disk.path + " cannot be replaced: " + strerror(errno);
            unlink(fresh.c_str());
            if (okay) rename(old.c_str(), disk.path.c_str());
        }
        if (lock >= 0) close(lock);
        if (!error.empty()) return false;
    }
    return true;
}

// Loads a state into a new machine. `session` and `launch` are those of the
// running one, if there is one; when the state cannot be loaded, its disks
// are back and it starts again, or `session` is null.
inline bool Load(const DosVm::Provider &provider, DosVm::Session *&session, DosVm::Launch &launch, const std::string &folder, std::string &error)
{
    Loaded state;
    error.clear();
    if (!Read(folder, state, error)) return false;
    const bool ran = session != nullptr;
    if (session) provider.Stop(provider.owner, session);
    session = nullptr;
    std::vector<std::string> undo;
    char reason[1200] = {};
    if (PlaceDisks(state, undo, error))
    {
        HostDosVm::GiveStateExtras(state.extras);
        HostDosVm::StateLoad(std::move(state.bytes));
        session = provider.Start(provider.owner, state.launch, reason, sizeof reason);
        HostDosVm::GiveStateExtras({});
        if (session && Await(nullptr, error))
        {
            HostDosVm::StateRelease();
            launch = state.launch;
            return true;
        }
        if (!session) error = reason;
        else provider.Stop(provider.owner, session);
        session = nullptr;
        HostDosVm::StateRelease();
    }
    for (const auto &path : undo) rename((path + ".before-load").c_str(), path.c_str());
    if (ran) session = provider.Start(provider.owner, launch, reason, sizeof reason);
    return false;
}
} // namespace MsdosStates
