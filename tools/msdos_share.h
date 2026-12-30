// SPDX-License-Identifier: GPL-2.0-or-later
// A folder of the host as a drive of MS-DOS: the host's end of
// NEOSHARE.COM (tools/dos_guest/neoshare.asm). It answers the calls of
// Neo98DbpFiles (tools/dosbox_pure_neo98.h), by which the core reaches files
// the host keeps; tools/dosbox_pure_share.inc makes them of what DOS asks.
//
// DOS knows a file by its 8.3 name. A name that is not one gets an alias as
// Windows makes them, LONGNA~1.TXT. The aliases live in memory only and
// nothing is written beside the files; a name keeps its alias until the
// machine ends. Programs that know long names use both. Names that begin with a dot do not exist for DOS.
#pragma once
#include "dosbox_pure_neo98.h"
#include "msdos_text.h"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <map>
#include <string>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <unistd.h>
#include <vector>

class MsdosShare
{
  public:
    // False when `folder` is no folder the host can read.
    bool Open(const std::string &folder)
    {
        Close();
        struct stat info = {};
        if (stat(folder.c_str(), &info) || !S_ISDIR(info.st_mode) || access(folder.c_str(), R_OK | X_OK)) return false;
        root = folder;
        files.owner = this;
        files.find = [](void *o, const char *path, Neo98DbpEntry &out) { return Self(o)->Find(path, out); };
        files.child = [](void *o, const char *path, unsigned index, Neo98DbpEntry &out) { return Self(o)->Child(path, index, out); };
        files.read = [](void *o, const char *path, unsigned at, void *data, unsigned size, unsigned &done) {
            return Self(o)->Transfer(path, at, data, size, done, false);
        };
        files.write = [](void *o, const char *path, unsigned at, const void *data, unsigned size, unsigned &done) {
            return Self(o)->Transfer(path, at, const_cast<void *>(data), size, done, true);
        };
        files.resize = [](void *o, const char *path, unsigned size) { return Self(o)->Resize(path, size); };
        files.create = [](void *o, const char *path, unsigned attributes, bool directory) {
            return Self(o)->Create(path, attributes, directory);
        };
        files.remove = [](void *o, const char *path, bool directory) { return Self(o)->Remove(path, directory); };
        files.rename = [](void *o, const char *from, const char *to) { return Self(o)->Rename(from, to); };
        files.set_time = [](void *o, const char *path, unsigned date, unsigned clock) { return Self(o)->SetTime(path, date, clock); };
        files.set_attributes = [](void *o, const char *path, unsigned attributes) { return Self(o)->SetAttributes(path, attributes); };
        files.retain = [](void *o, const char *path) { Self(o)->Retain(path); };
        files.release = [](void *o, const char *path) { Self(o)->Release(path); };
        files.space = [](void *o, unsigned long long &total, unsigned long long &available) { Self(o)->Space(total, available); };
        snprintf(files.label, sizeof files.label, "SHARED");
        return true;
    }
    void Close()
    {
        for (auto &file : open_files) close(file.second.descriptor);
        open_files.clear();
        aliases.clear();
        listed.clear();
        listed_path.clear();
        root.clear();
    }
    ~MsdosShare() { Close(); }
    const Neo98DbpFiles &Files() const { return files; }
    // The aliases given so far, for a saved state: the program in it knows its
    // files by them. A line for each: folder, name, alias.
    std::string SaveNames() const
    {
        std::string text;
        for (const auto &folder : aliases)
            for (const auto &entry : folder.second)
            {
                const std::string line = folder.first.substr(root.size()) + '\t' + entry.first + '\t' + entry.second;
                if (line.find('\n') == std::string::npos && std::count(line.begin(), line.end(), '\t') == 2) text += line + '\n';
            }
        return text;
    }
    void LoadNames(const std::string &text)
    {
        for (size_t at = 0; at < text.size();)
        {
            const size_t end = std::min(text.find('\n', at), text.size()), first = text.find('\t', at);
            const size_t second = first < end ? text.find('\t', first + 1) : std::string::npos;
            if (second < end) aliases[root + text.substr(at, first - at)][text.substr(first + 1, second - first - 1)] = text.substr(second + 1, end - second - 1);
            at = end + 1;
        }
    }

  private:
    // DOS error codes.
    enum : unsigned { NoFile = 2, NoPath = 3, Denied = 5, ReadOnlyDisk = 19, Exists = 80, DiskFull = 112, NotEmpty = 145 };
    struct Opened
    {
        int descriptor = -1;
        unsigned count = 0;
        bool writable = false;
    };
    static MsdosShare *Self(void *owner) { return static_cast<MsdosShare *>(owner); }
    static unsigned Error()
    {
        switch (errno)
        {
        case ENOENT: return NoFile;
        case ENOTDIR: return NoPath;
        case EROFS: return ReadOnlyDisk;
        case EEXIST: return Exists;
        case ENOTEMPTY: return NotEmpty;
        case ENOSPC:
        case EDQUOT: return DiskFull;
        default: return Denied;
        }
    }
    static std::string Upper(std::string name)
    {
        for (char &c : name)
            if (c >= 'a' && c <= 'z') c = char(c - 32);
        return name;
    }
    static bool Allowed(unsigned char c) { return c > 32 && c != 127 && !strchr("+,;=[]\"*/:<>?\\|.", c); }
    static bool Short(const std::string &name)
    {
        const auto dot = name.find('.');
        const std::string base = name.substr(0, dot), extension = dot == std::string::npos ? "" : name.substr(dot + 1);
        if (base.empty() || base.size() > 8 || extension.size() > 3 || (dot != std::string::npos && extension.empty())) return false;
        const auto allowed = [](char c) { return Allowed((unsigned char)c); };
        return std::all_of(base.begin(), base.end(), allowed) && std::all_of(extension.begin(), extension.end(), allowed);
    }
    // The name of a file of the host as a long name of DOS, in its code page.
    static std::string LongName(const std::string &name)
    {
        std::string oem = MsdosText::ToKeyboard(name.c_str());
        for (char &c : oem)
            if (!LongAllowed((unsigned char)c)) c = '_';
        return oem;
    }
    static bool LongAllowed(unsigned char c) { return c >= 32 && c != 127 && !strchr("\"*/:<>?\\|", c); }
    // Can DOS make a file of this name? Not one it would not see then.
    static bool Possible(const std::string &name)
    {
        return Short(Upper(name)) || (!name.empty() && name.size() < 256 && name[0] != '.' && name.back() != '.' && name.back() != ' ' &&
                                      std::all_of(name.begin(), name.end(), [](char c) { return LongAllowed((unsigned char)c); }));
    }
    static std::string Host(const std::string &oem)
    {
        std::string name;
        for (const unsigned char c : oem) MsdosText::Append(name, c >= 0x80 ? MsdosText::High[c - 0x80] : c);
        return name;
    }
    // The 8.3 name of each file of a folder, by the host's name.
    using Names = std::map<std::string, std::string>;
    static std::string Alias(const std::string &name, const Names &taken)
    {
        const auto used = [&](const std::string &alias) {
            for (const auto &entry : taken)
                if (entry.second == alias) return true;
            return false;
        };
        const std::string oem = Upper(MsdosText::ToKeyboard(name.c_str()));
        if (Short(oem) && !used(oem)) return oem;
        std::string base, extension;
        const auto dot = oem.rfind('.');
        for (size_t i = 0; i < oem.size(); ++i)
        {
            if (oem[i] == ' ' || oem[i] == '.') continue;
            const char c = Allowed((unsigned char)oem[i]) ? oem[i] : '_';
            if (dot != std::string::npos && dot && i > dot) extension += extension.size() < 3 ? std::string(1, c) : "";
            else base += c;
        }
        if (base.empty()) base = "_";
        for (unsigned number = 1;; ++number)
        {
            const std::string tail = "~" + std::to_string(number);
            const std::string alias = base.substr(0, 8 - tail.size()) + tail + (extension.empty() ? "" : "." + extension);
            if (!used(alias)) return alias;
        }
    }
    struct Item
    {
        std::string name, alias;
    };
    // The files of a folder of the host in the order of their names.
    const std::vector<Item> &List(const std::string &folder)
    {
        struct stat info = {};
        stat(folder.c_str(), &info);
#ifdef __APPLE__
        const timespec changed = info.st_mtimespec;
#else
        const timespec changed = info.st_mtim;
#endif
        // The clock of a file system may be coarse: a folder that changed just
        // now can change again within the same moment, and is read again.
        if (folder == listed_path && changed.tv_sec == listed_time.tv_sec && changed.tv_nsec == listed_time.tv_nsec &&
            time(nullptr) > changed.tv_sec + 2)
            return listed;
        listed.clear();
        listed_path = folder;
        listed_time = changed;
        std::vector<std::string> names;
        if (DIR *directory = opendir(folder.c_str()))
        {
            while (const dirent *entry = readdir(directory))
                if (entry->d_name[0] != '.') names.push_back(entry->d_name);
            closedir(directory);
        }
        std::sort(names.begin(), names.end());
        auto &known = aliases[folder];
        for (auto entry = known.begin(); entry != known.end();)
            entry = std::binary_search(names.begin(), names.end(), entry->first) ? std::next(entry) : known.erase(entry);
        // Names that are 8.3 already come first, so that no alias takes one.
        for (const bool shorts : {true, false})
            for (const auto &name : names)
                if (!known.count(name) && Short(Upper(MsdosText::ToKeyboard(name.c_str()))) == shorts) known[name] = Alias(name, known);
        for (const auto &name : names) listed.push_back({name, known[name]});
        return listed;
    }
    // The file of the host behind a DOS path of 8.3 or long names. Zero, NoFile
    // when only the last name is missing (`host` is then where it would be),
    // NoPath otherwise. `alias` is the 8.3 name of the file.
    unsigned Resolve(const char *path, std::string &host, std::string *alias = nullptr)
    {
        host = root;
        std::string rest = path ? path : "";
        while (!rest.empty())
        {
            const auto slash = rest.find('\\');
            const std::string part = rest.substr(0, slash), upper = Upper(part);
            rest = slash == std::string::npos ? "" : rest.substr(slash + 1);
            if (part.empty()) continue;
            std::string found;
            for (const auto &item : List(host))
                if (item.alias == upper)
                {
                    found = item.name;
                    if (alias) *alias = item.alias;
                    break;
                }
                else if (found.empty() && Upper(LongName(item.name)) == upper)
                {
                    found = item.name;
                    if (alias) *alias = item.alias;
                }
            if (found.empty())
            {
                if (!rest.empty() || !Possible(part)) return NoPath;
                host += "/" + Host(part);
                struct stat info = {};
                return stat(root.c_str(), &info) ? NoPath : NoFile;
            }
            host += "/" + found;
        }
        return 0;
    }
    static bool Entry(const std::string &host, const std::string &alias, Neo98DbpEntry &out)
    {
        struct stat info = {};
        out = Neo98DbpEntry();
        // Pipes and devices are no files of DOS, and one of more than 4 GB is
        // more than its directory can say.
        if (stat(host.c_str(), &info) || !(S_ISREG(info.st_mode) || S_ISDIR(info.st_mode)) || info.st_size > 0xffffffffll) return false;
        snprintf(out.name, sizeof out.name, "%s", alias.c_str());
        const auto slash = host.rfind('/');
        snprintf(out.long_name, sizeof out.long_name, "%s", LongName(host.substr(slash + 1)).c_str());
        const bool directory = S_ISDIR(info.st_mode);
        out.attributes = directory ? 0x10 : info.st_mode & S_IWUSR ? 0x20 : 0x21;
        out.size = directory ? 0 : (unsigned)info.st_size;
        struct tm parts = {};
        localtime_r(&info.st_mtime, &parts);
        const int year = std::min(std::max(parts.tm_year - 80, 0), 127);
        out.date = unsigned(year << 9 | (parts.tm_mon + 1) << 5 | parts.tm_mday);
        out.time = unsigned(parts.tm_hour << 11 | parts.tm_min << 5 | std::min(parts.tm_sec, 59) / 2);
        return true;
    }
    bool Find(const char *path, Neo98DbpEntry &out)
    {
        std::string host, alias;
        return !Resolve(path, host, &alias) && Entry(host, alias, out);
    }
    // True with an empty name for a file DOS does not see; false at the end.
    bool Child(const char *path, unsigned index, Neo98DbpEntry &out)
    {
        std::string host;
        if (Resolve(path, host)) return false;
        const auto &items = List(host);
        if (index >= items.size()) return false;
        if (!Entry(host + "/" + items[index].name, items[index].alias, out)) out = Neo98DbpEntry();
        return true;
    }
    unsigned Transfer(const char *path, unsigned at, void *data, unsigned size, unsigned &done, bool write)
    {
        done = 0;
        auto known = open_files.find(Upper(path));
        Opened file;
        if (known != open_files.end()) file = known->second;
        else if (const unsigned error = OpenHost(path, file)) return error;
        unsigned result = write && !file.writable ? unsigned(Denied) : 0u;
        while (!result && done < size)
        {
            const ssize_t got = write ? pwrite(file.descriptor, (char *)data + done, size - done, (off_t)at + done)
                                      : pread(file.descriptor, (char *)data + done, size - done, (off_t)at + done);
            if (got < 0 && errno == EINTR) continue;
            if (got < 0) result = Error();
            if (got <= 0) break;
            done += (unsigned)got;
        }
        if (known == open_files.end()) close(file.descriptor);
        // DOS learns of a full disk by a short count.
        return result == DiskFull ? 0 : result;
    }
    unsigned OpenHost(const char *path, Opened &file)
    {
        std::string host;
        if (const unsigned error = Resolve(path, host)) return error;
        file.descriptor = open(host.c_str(), O_RDWR | O_CLOEXEC);
        file.writable = file.descriptor >= 0;
        if (!file.writable) file.descriptor = open(host.c_str(), O_RDONLY | O_CLOEXEC);
        return file.descriptor < 0 ? Error() : 0;
    }
    unsigned Resize(const char *path, unsigned size)
    {
        std::string host;
        if (const unsigned error = Resolve(path, host)) return error;
        return truncate(host.c_str(), size) ? Error() : 0;
    }
    unsigned Create(const char *path, unsigned attributes, bool directory)
    {
        std::string host;
        const unsigned found = Resolve(path, host);
        if (found == NoPath) return NoPath;
        if (!found && directory) return Denied;
        if (!found) return Resize(path, 0);
        listed_path.clear();
        if (directory) return mkdir(host.c_str(), 0777) ? Error() : 0;
        const int descriptor = open(host.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
        if (descriptor < 0) return Error();
        close(descriptor);
        // Read-only comes with the last close: DOS writes the new file yet.
        if (attributes & 1) read_only_later.push_back(host);
        return 0;
    }
    unsigned Remove(const char *path, bool directory)
    {
        std::string host;
        if (const unsigned error = Resolve(path, host)) return error;
        Neo98DbpEntry entry;
        if (open_files.count(Upper(path)) || !Entry(host, "", entry)) return Denied;
        if (!directory && (entry.attributes & 0x11)) return Denied;
        listed_path.clear();
        return (directory ? rmdir(host.c_str()) : unlink(host.c_str())) ? Error() : 0;
    }
    unsigned Rename(const char *from, const char *to)
    {
        std::string source, target;
        if (const unsigned error = Resolve(from, source)) return error;
        const unsigned found = Resolve(to, target);
        if (found == NoPath) return NoPath;
        if (open_files.count(Upper(from)) || (!found && target != source)) return Denied;
        if (!found) // the same file, spelled otherwise
        {
            const char *slash = strrchr(to, '\\');
            const std::string name = slash ? slash + 1 : to;
            if (!Possible(name)) return Denied;
            target = source.substr(0, source.rfind('/') + 1) + Host(name);
        }
        listed_path.clear();
        return ::rename(source.c_str(), target.c_str()) ? Error() : 0;
    }
    unsigned SetTime(const char *path, unsigned date, unsigned clock)
    {
        std::string host;
        if (const unsigned error = Resolve(path, host)) return error;
        struct tm parts = {};
        parts.tm_year = int(date >> 9) + 80;
        parts.tm_mon = int(date >> 5 & 15) - 1;
        parts.tm_mday = int(date & 31);
        parts.tm_hour = int(clock >> 11);
        parts.tm_min = int(clock >> 5 & 63);
        parts.tm_sec = int(clock & 31) * 2;
        parts.tm_isdst = -1;
        const timeval times[2] = {{mktime(&parts), 0}, {mktime(&parts), 0}};
        return utimes(host.c_str(), times) ? Error() : 0;
    }
    // The host only has the read-only attribute.
    unsigned SetAttributes(const char *path, unsigned attributes)
    {
        std::string host;
        if (const unsigned error = Resolve(path, host)) return error;
        struct stat info = {};
        if (stat(host.c_str(), &info)) return Error();
        if (S_ISDIR(info.st_mode)) return 0;
        const mode_t mode = attributes & 1 ? info.st_mode & ~mode_t(0222) : info.st_mode | S_IWUSR;
        return mode != info.st_mode && chmod(host.c_str(), mode & 07777) ? Error() : 0;
    }
    void Retain(const char *path)
    {
        auto &file = open_files[Upper(path)];
        if (!file.count && OpenHost(path, file)) open_files.erase(Upper(path));
        else ++file.count;
    }
    void Release(const char *path)
    {
        const std::string name = Upper(path);
        const auto file = open_files.find(name);
        if (file == open_files.end() || --file->second.count) return;
        close(file->second.descriptor);
        open_files.erase(file);
        std::string host;
        if (Resolve(path, host)) return;
        const auto later = std::find(read_only_later.begin(), read_only_later.end(), host);
        if (later == read_only_later.end()) return;
        read_only_later.erase(later);
        SetAttributes(path, 1);
    }
    void Space(unsigned long long &total, unsigned long long &available) const
    {
        struct statvfs info = {};
        if (statvfs(root.c_str(), &info)) info = {};
        total = (unsigned long long)info.f_blocks * info.f_frsize;
        available = (unsigned long long)info.f_bavail * info.f_frsize;
    }

    std::string root;
    Neo98DbpFiles files;
    std::map<std::string, Opened> open_files;
    std::map<std::string, Names> aliases;
    std::vector<std::string> read_only_later;
    std::vector<Item> listed; // the folder List read last
    std::string listed_path;
    timespec listed_time = {};
};
