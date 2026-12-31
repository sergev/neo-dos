// SPDX-License-Identifier: GPL-2.0-or-later
// The archives, disks and downloads of the setup, one operation per call, for
// tests/test_msdos_files.py and tests/test_msdos_download.py.
#include <cstdlib>
#include <unistd.h>
// With VHD_WRITES=N the process ends in the middle of its write N to a VHD.
static ssize_t CutWrite(int file, const void *data, size_t count, off_t at)
{
    static const char *const limit = getenv("VHD_WRITES");
    static long left = limit ? atol(limit) : -1;
    if (left < 0 || left--) return pwrite(file, data, count, at);
    // Four bytes, an entry of the table, are never written in part.
    if (count > 4 && pwrite(file, data, count / 2, at) < 0) _exit(98);
    _exit(99);
}
#define MSDOS_VHD_PWRITE CutWrite
#include "msdos_download.h"
#include "msdos_fat.h"

static int Run(const std::vector<std::string> &a)
{
    using namespace MsdosDownload;
    const std::string &verb = a.at(0);
    if (verb == "sha256") printf("%s\n", MsdosUnpack::Sha256(Contents(a.at(1))).c_str());
    else if (verb == "lzma") Store(a.at(3), MsdosUnpack::Lzma::Decode(Contents(a.at(1)), std::stoul(a.at(2))));
    else if (verb == "unzip")
        for (const auto &[name, data] : MsdosPackages::Unzip(Contents(a.at(1)), a.at(2)))
            printf("%s %s\n", name.c_str(), MsdosUnpack::Sha256(data).c_str());
    else if (verb == "cd")
    {
        std::string data;
        if (!MsdosPackages::IsCd(a.at(1))) puts("no CD");
        else if (!MsdosPackages::ReadCd(a.at(1), a.at(2), data)) puts("missing");
        else printf("%s\n", MsdosUnpack::Sha256(data).c_str());
    }
    else if (verb == "format") MsdosFat::Format(a.at(1), 2048, (uint32_t)std::stoul(a.at(2)), "A LABEL", 0x12345678);
    else if (verb == "create")
    {
        if (!MsdosVhd::Disk::Create(a.at(1).c_str(), std::stoull(a.at(2)))) throw std::runtime_error("not created");
    }
    else if (verb == "disk") // IMAGE [write AT FILE | read AT COUNT]...
    {
        MsdosFat::Image disk(a.at(1), a.at(2) == "write");
        for (size_t i = 2; i < a.size(); i += 3)
        {
            std::string data = a[i] == "write" ? Contents(a.at(i + 2)) : std::string(std::stoul(a.at(i + 2)), 0);
            const uint64_t at = std::stoull(a.at(i + 1));
            if (a[i] == "write") disk.Write(at, data.data(), data.size());
            else disk.Read(at, &data[0], data.size()), printf("%s\n", MsdosUnpack::Sha256(data).c_str());
        }
    }
    else if (verb == "fat") // IMAGE OFFSET [write PATH FILE ATTRIBUTES | read PATH | remove PATH | list FOLDER]...
    {
        MsdosFat::Volume disk(a.at(1), std::stoull(a.at(2)), a.at(3) != "read" && a.at(3) != "list");
        for (size_t i = 3; i < a.size();)
        {
            const std::string &step = a[i++], &path = a.at(i++);
            if (step == "write")
            {
                disk.Write(path, Contents(a.at(i)), (unsigned)std::stoul(a.at(i + 1)));
                i += 2;
            }
            else if (step == "read") printf("%s\n", MsdosUnpack::Sha256(disk.Read(path)).c_str());
            else if (step == "remove") disk.Remove(path);
            else
                for (const auto &item : disk.List(path)) printf("%s %u %u\n", item.name.c_str(), item.attributes, item.size);
        }
    }
    else if (verb == "fetch" || verb == "commander") // FOLDER ARCHIVE-HASH IMAGE-HASH SIZE VC-HASH VCSETUP-HASH
    {
        Pins pins;
        pins.archive = a.at(2);
        pins.image = a.at(3);
        pins.size = std::stoul(a.at(4));
        pins.commander = {{"VC.COM", a.at(5)}, {"VCSETUP.COM", a.at(6)}};
        const Report report = [](const std::string &line) { printf("%s\n", line.c_str()); };
        if (verb == "fetch") printf("%s\n", Fetch(a.at(1), report, pins).c_str());
        else
            for (const auto &[name, data] : FetchCommander(a.at(1), report, pins)) printf("%s=%s\n", name.c_str(), data.c_str());
    }
    else return 2;
    return 0;
}

int main(int argc, char **argv)
{
    try
    {
        return Run({argv + 1, argv + argc});
    }
    catch (const MsdosDownload::Unavailable &error)
    {
        printf("ERROR %s\n", error.what());
        return 3;
    }
    catch (const std::runtime_error &error)
    {
        printf("ERROR %s\n", error.what());
        return 1;
    }
}
