// SPDX-License-Identifier: GPL-2.0-or-later
// The archives, disks and downloads of the setup, one operation per call, for
// tools/test_msdos_files.py and tools/test_msdos_download.py.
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
