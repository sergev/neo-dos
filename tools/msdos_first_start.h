// SPDX-License-Identifier: GPL-2.0-or-later
// The packaged MS-DOS window (tools/msdos_app.py): where its parts and its
// disk are, what it remembers, and the setup it runs at the first start. A
// program from the build folder has no package beside it; there the command
// line says everything (neo.py run).
#pragma once
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <signal.h>
#include <spawn.h>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
extern char **environ;

namespace MsdosApp
{
inline bool Exists(const std::string &path) { return access(path.c_str(), F_OK) == 0; }

struct Package
{
    std::string script, runner, toolkit; // the setup; empty without a package
    std::string home;                    // the folder of c.img, its states and the settings
    bool Found() const { return !script.empty(); }
    std::string Disk() const { return home + "/c.img"; }
};
inline Package Find()
{
    Package package;
    char path[PATH_MAX] = {}, real[PATH_MAX] = {};
#ifdef __APPLE__
    uint32_t size = sizeof path;
    if (_NSGetExecutablePath(path, &size) || !realpath(path, real)) return package;
    const std::string resources = "/../Resources/setup/tools/setup_msdos.py", tools = "/../Resources/toolkit";
#else
    if (readlink("/proc/self/exe", path, sizeof path - 1) <= 0 || !realpath(path, real)) return package;
    const std::string resources = "/../share/neo98/setup/tools/setup_msdos.py", tools = "/../lib/neo98/toolkit";
#endif
    std::string folder = real;
    folder.erase(folder.rfind('/'));
    if (!Exists(folder + resources)) return package;
    package.script = folder + resources;
    package.runner = folder + "/msdos-run";
    package.toolkit = folder + tools;
    const char *home = getenv("HOME"), *chosen = getenv("NEO98_DOS_HOME");
    if (chosen && *chosen) package.home = chosen;
    else
    {
#ifdef __APPLE__
        package.home = std::string(home ? home : "") + "/Library/Application Support/Neo-DOS";
#else
        const char *data = getenv("XDG_DATA_HOME");
        package.home = (data && *data ? std::string(data) : std::string(home ? home : "") + "/.local/share") + "/neo-dos";
#endif
    }
    return package;
}
inline void MakeFolders(const std::string &path)
{
    for (size_t at = 1; at != std::string::npos;)
    {
        at = path.find('/', at + 1);
        mkdir(path.substr(0, at).c_str(), 0755);
    }
}

// An ISO 9660 image, by its first descriptor.
inline bool IsCd(const std::string &path)
{
    std::ifstream file(path, std::ios::binary);
    char mark[6] = {};
    return file.seekg(32768) && file.read(mark, sizeof mark) && !memcmp(mark, "\1CD001", sizeof mark);
}

inline bool Readable(const std::string &folder) { return !folder.empty() && access(folder.c_str(), R_OK | X_OK) == 0; }
// What drive H: is unless the person says otherwise; empty when it cannot be read.
inline std::string HomeFolder()
{
    const char *home = getenv("HOME");
    return home && Readable(home) ? home : "";
}
// The file `settings`: one line, share=FOLDER, with no folder after Stop
// Sharing. False when the person has chosen neither.
inline bool SharedFolder(const Package &package, std::string &folder)
{
    std::ifstream file(package.home + "/settings");
    for (std::string line; std::getline(file, line);)
        if (line.rfind("share=", 0) == 0)
        {
            folder = line.substr(6);
            return true;
        }
    return false;
}
inline bool RememberSharedFolder(const Package &package, const std::string &folder)
{
    MakeFolders(package.home);
    const std::string path = package.home + "/settings";
    {
        std::ofstream file(path + ".new");
        file << "share=" << folder << "\n";
        if (!file.flush()) return false;
    }
    return rename((path + ".new").c_str(), path.c_str()) == 0;
}

// tools/setup_msdos.py on its way. Everything it needs is in the package, except
// the installation CD: without an image it downloads that.
class Setup
{
  public:
    ~Setup() { Stop(); }
    bool Start(const Package &package, const std::vector<std::string> &images)
    {
        std::vector<std::string> arguments = {package.toolkit + "/python/bin/python3", "-E", "-s", "-B", "-X", "utf8", package.script,
                                              "--runner", package.runner, "--folder", package.home};
        // The setup sees by itself whether an image is the CD or which disk.
        for (size_t i = 0; i < images.size() && i < 2; ++i)
        {
            arguments.push_back(i ? "--floppy2" : "--floppy1");
            arguments.push_back(images[i]);
        }
        const char *path = getenv("PATH");
        std::vector<std::string> variables = {"PATH=" + package.toolkit + "/bin:" + (path ? path : "/usr/bin:/bin")};
        for (char **item = environ; *item; ++item)
            if (strncmp(*item, "PATH=", 5)) variables.push_back(*item);
        std::vector<char *> argv, envp;
        for (auto &item : arguments) argv.push_back(item.data());
        for (auto &item : variables) envp.push_back(item.data());
        argv.push_back(nullptr);
        envp.push_back(nullptr);
        int ends[2];
        if (pipe(ends)) return false;
        for (const int end : ends) fcntl(end, F_SETFD, FD_CLOEXEC);
        fcntl(ends[0], F_SETFL, O_NONBLOCK);
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
        posix_spawn_file_actions_adddup2(&actions, ends[1], 1);
        posix_spawn_file_actions_adddup2(&actions, ends[1], 2);
        const int failed = posix_spawn(&child, argv[0], &actions, nullptr, argv.data(), envp.data());
        posix_spawn_file_actions_destroy(&actions);
        close(ends[1]);
        output = ends[0];
        if (failed)
        {
            child = -1;
            error = std::string("The setup cannot be started: ") + strerror(failed);
        }
        return !failed;
    }
    // True while it works; `step` is the last line it said.
    bool Working(std::string &step)
    {
        char data[4096];
        ssize_t got;
        while ((got = read(output, data, sizeof data)) > 0) rest.append(data, (size_t)got);
        const bool end = got == 0;
        for (size_t line; (line = rest.find('\n')) != std::string::npos; rest.erase(0, line + 1)) Line(rest.substr(0, line), step);
        if (!end) return true;
        if (!rest.empty()) Line(rest, step);
        rest.clear();
        int status = 0;
        while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
        child = -1;
        done = WIFEXITED(status) && WEXITSTATUS(status) == 0;
        no_disks = WIFEXITED(status) && WEXITSTATUS(status) == 3;
        if (!done && error.empty()) error = "The setup has ended without a reason. Its last step was: " + step;
        return false;
    }
    void Stop()
    {
        if (child > 0)
        {
            kill(child, SIGTERM); // it removes the unfinished disk
            while (waitpid(child, nullptr, 0) < 0 && errno == EINTR) {}
        }
        child = -1;
        if (output >= 0) close(output);
        output = -1;
    }
    bool done = false;
    bool no_disks = false; // the download failed (NO_DISKS in setup_msdos.py)
    std::string error;

  private:
    void Line(const std::string &line, std::string &step)
    {
        fprintf(stderr, "%s\n", line.c_str());
        if (line.rfind("NEO98: ", 0) == 0) error = line.substr(7);
        else if (!error.empty()) error += "\n" + line;
        else step = line;
    }
    pid_t child = -1;
    int output = -1;
    std::string rest;
};
} // namespace MsdosApp
