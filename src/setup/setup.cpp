// SPDX-License-Identifier: GPL-2.0-or-later
// Install MS-DOS 7.1 from its installation CD into a disk image.
//
//   neo-dos --install
//   neo-dos --install dos71cd.iso
//   neo-dos --install disk1.img disk2.img
//
// Without an image it downloads the CD (src/setup/download.h) and keeps it in
// ~/.msdos/images, for the next setup. The two installation disks have the
// same MS-DOS. Volkov Commander is a download of its own; the setup goes on
// without it.
//
// Makes the disk the "Full installation" of the installer makes, with its
// default answers, but nobody has to answer: the files come out of the packages
// on the CD, and MS-DOS itself, started once from a copy of its boot disk, writes
// the boot records with the installer's own programs. Then the new disk starts
// once as a check. The images are only read. At its first start
// the window runs this as a process of its own (src/window/first_start.h) and
// reads the lines it prints.
// docs/Installation.md.
//
// Exit code: 0 installed, 1 not, 2 wrong options, 3 the download failed.
#include "machine/host_dos_vm.h"
#include "setup/download.h"
#include "setup/fat.h"
#include "window/first_start.h"
#include "machine/script.h"
#include "setup/setup.h"
#include <random>
#include <thread>

namespace
{
using MsdosPackages::Files;
using MsdosScript::Step;
using std::string;
namespace fs = std::filesystem;

const unsigned char neoshare[] = {
#include "neoshare.inc"
};
const char usage[] = "neo-dos --install [--reset] [--folder FOLDER] [IMAGE [IMAGE]]\n"
                     "Installs MS-DOS 7.1 as c.vhd in FOLDER, by default where the window looks for it. IMAGE is the installation CD,\n"
                     "or its two installation disks; without one the CD is downloaded. --reset replaces the installed disk and\n"
                     "everything on it.\n";

constexpr uint32_t PartitionStart = 2048, DiskMegabytes = 2048;
// The packages on the disks are ZIP archives with this password; it stands in
// SETUP.BAT of disk 1, colon included.
const char password[] = ":MSDOS";
const char *const packages[] = {"DOS71_1S.PAK", "DOS71_2S.PAK"};
// On the CD: the disk it starts from, which has the programs of disk 1.
const char cd_boot[] = "BOOT/DOS71INS.IMG";
// The images this was written with. Others may work: the files decide.
const char *const known_disks[] = {"5b4244e7116acb1aeaba1ebc027e32836e111a7869adddc9bdd384bf53670793",
                                   "181dd50621b63742f525f7c8e8abe0b8ab473bf3b94578b0205d96432b335b12"};
// What the disk needs to start, and what the setup runs from disk 1.
const char *const system_files[] = {"IO.SYS", "MSDOS.SYS", "COMMAND.COM", "CONFIG.SYS", "AUTOEXEC.BAT", "LOGO.SYS"};
const char *const programs[] = {"GDISK.EXE", "BOOTPART.EXE", "SHUTDOWN.COM", "COMMAND.COM", "HIMEM.SYS"};
const string target_folder = "C:\\DOS71\\";

[[noreturn]] void Fail(const string &reason) { throw std::runtime_error(reason); }
void Say(const string &text)
{
    printf("%s\n", text.c_str());
    fflush(stdout); // the window reads it from a pipe
}

// --- The files --------------------------------------------------------------

size_t FindText(const string &text, const string &part, size_t from = 0)
{
    return MsdosPackages::Upper(text).find(MsdosPackages::Upper(part), from);
}
// CHANGE.EXE /I of the installer: every place, in any case.
string Replace(const string &text, const string &old, const string &fresh)
{
    string result;
    const string upper = MsdosPackages::Upper(text), wanted = MsdosPackages::Upper(old);
    size_t at = 0;
    for (size_t found; (found = upper.find(wanted, at)) != string::npos; at = found + old.size())
        result += text.substr(at, found - at) + fresh;
    return result + text.substr(at);
}
// Every line, with its end, through `change`.
template <typename Change> string Lines(const string &text, const Change &change)
{
    string result;
    for (size_t at = 0; at < text.size();)
    {
        const size_t line = std::min(text.find('\n', at), text.size() - 1) + 1;
        const size_t end = std::min(text.find_first_of("\r\n", at), line);
        result += change(text.substr(at, end - at)) + text.substr(end, line - end);
        at = line;
    }
    return result;
}

string Config(string data, bool commander)
{
    data = Replace(data, "DEVICE=", "DEVICE=" + target_folder);
    data = Replace(data, "DEVICEHIGH=", "DEVICEHIGH=" + target_folder);
    data = Replace(data, "DEVICEHIGH=" + target_folder + "POWER.EXE", "REM DEVICEHIGH=" + target_folder + "POWER.EXE");
    data = Lines(data, [](const string &line) {
        const string upper = MsdosPackages::Upper(line);
        const size_t name = upper.rfind(",COUNTRY.SYS");
        if (upper.rfind("REM COUNTRY=", 0) || name == string::npos) return line;
        return line.substr(4, name - 3) + target_folder + "COUNTRY.SYS" + line.substr(name + 12);
    });
    data.erase(data.find_last_not_of("\r\n\x1a") + 1);
    return data + "\r\nSET PATH=C:\\DOS71;" + (commander ? "C:\\VC;" : "") + "..;.\r\n";
}
string Autoexec(string data)
{
    data = Replace(data, "DOSLFN /Z:CP437UNI.TBL", "DOSLFN /Z:" + target_folder + "CP437UNI.TBL");
    for (const char *program : {"NLSFUNC", "SMARTDRV"}) data = Replace(data, string("LH ") + program, string("REM LH ") + program);
    // The shared folder of the host, before the first message of the end.
    const string mark = "\r\nECHO.\r\n";
    const size_t at = data.find(mark);
    if (at == string::npos) Fail("AUTOEXEC.BAT on disk 1 is not the one this setup knows");
    data.insert(at, "\r\nLH NEOSHARE");
    return Replace(data, "MS-DOS 7.10 prompt.", "MS-DOS 7.10 prompt. Type 'HELP' for help.");
}
string Msdos(string data)
{
    static const char *const values[][2] = {{"WinDir", "C:\\"}, {"WinBootDir", "."}, {"Logo", "0"},       {"BootDelay", "0"},
                                            {"BootGUI", "0"},   {"BootMulti", "0"},  {"DisableLog", "1"}, {"SystemReg", "0"}};
    for (const auto &[key, value] : values)
    {
        unsigned count = 0;
        const string start = string(key) + "=";
        data = Lines(data, [&, value = value](const string &line) {
            if (FindText(line, start)) return line;
            ++count;
            return start + value;
        });
        if (count != 1) Fail("MSDOS.SYS on disk 1 has no single line " + start);
    }
    return data;
}

string &Need(Files &files, const string &name)
{
    const auto file = files.find(name);
    if (file == files.end()) Fail("Disk 1 lacks " + name);
    return file->second;
}

// Where every file goes: {"DOS71/EDIT.COM": contents}. Changes the files the
// installer's SETUP.BAT changes, for a PC with a US keyboard. Three answers
// differ from its defaults: no logo and no delay at the start, and the country
// line is active. `second` is empty without disk 2, `commander` without Volkov
// Commander.
Files Layout(Files files, const Files &second, const Files &commander)
{
    for (const char *name : system_files) Need(files, name);
    auto &config = Need(files, "CONFIG.SYS"), &autoexec = Need(files, "AUTOEXEC.BAT"), &msdos = Need(files, "MSDOS.SYS");
    config = Config(config, !commander.empty());
    autoexec = Autoexec(autoexec);
    msdos = Msdos(msdos);
    for (const char *program : {"DOSSHELL", "ADOS"})
    {
        const string name = program;
        auto &batch = Need(files, name + ".BAT");
        batch = Replace(batch, name + ".COM", target_folder + name + "\\" + name + ".COM");
    }
    if (second.empty())
        for (const char *name : {"DOSSHELL.BAT", "ADOS.BAT"}) files.erase(name);
    else
    {
        files.erase("DOSHELP.BAT"); // DOSHELP.COM of disk 2 takes its place
        for (const auto &[name, data] : second)
        {
            const size_t slash = name.rfind('/');
            const string folder = slash == string::npos ? "" : name.substr(0, slash);
            files[folder == "DOSGUI" || folder == "MEMMAKER" ? name.substr(slash + 1) : name] = data;
        }
    }
    files["NEOSHARE.COM"] = string(reinterpret_cast<const char *>(neoshare), sizeof neoshare);
    Files placed;
    for (const char *name : system_files) placed[name] = Need(files, name);
    for (const char *name : {"IFSHLP.SYS", "DBLBUFF.SYS"}) placed[name] = Need(files, name);
    // DRVSPACE.BIN stays out of the root, where MS-DOS would load it at every
    // start: the disk is not compressed.
    for (const auto &[name, data] : files)
        if (name != "IO.SYS" && name != "MSDOS.SYS" && name != "LOGO.SYS") placed["DOS71/" + name] = data;
    for (const auto &[name, data] : commander) placed["VC/" + name] = data;
    return placed;
}

// --- The images -------------------------------------------------------------

string Name(const string &path) { return path.substr(path.rfind('/') + 1); }

// 1 or 2 for an installation disk, 0 for any other file.
unsigned Number(const string &path)
{
    try
    {
        MsdosFat::Volume disk(path);
        for (unsigned i = 0; i < 2; ++i)
            if (disk.Exists(packages[i])) return i + 1;
    }
    catch (const std::runtime_error &)
    {
    }
    return 0;
}

struct Images
{
    string cd, disks[2];
};
// Which installation disk an image is, by the package on it, in whatever order
// they come.
Images Identify(const std::vector<string> &paths)
{
    Images images;
    for (const auto &path : paths)
    {
        if (!fs::is_regular_file(path)) Fail("There is no disk image " + path);
        if (MsdosPackages::IsCd(path))
        {
            if (paths.size() > 1) Fail(Name(path) + " is a CD, which needs no second image");
            images.cd = path;
            return images;
        }
        const unsigned number = Number(path);
        if (!number) Fail(Name(path) + " is not an installation CD or disk of MS-DOS 7.1");
        auto &place = images.disks[number - 1];
        if (!place.empty()) Fail(Name(place) + " and " + Name(path) + " are both installation disk " + std::to_string(number));
        place = path;
    }
    if (images.disks[0].empty()) Fail("Installation disk 1 is missing");
    return images;
}

// The files of a package on its disk or on the CD.
Files Package(const string &path, bool cd, unsigned number)
{
    const string name = packages[number - 1];
    try
    {
        string data;
        if (!cd) data = MsdosFat::Volume(path).Read(name);
        else if (!MsdosPackages::ReadCd(path, "DOS71/" + name, data)) Fail(name + " is missing");
        return MsdosPackages::Unzip(data, password);
    }
    catch (const std::runtime_error &error)
    {
        Fail(path + " has no package " + std::to_string(number) + " of the MS-DOS 7.1 installation: " + error.what());
    }
}

// --- The disk ---------------------------------------------------------------

// A dynamic VHD with one active FAT32 partition, without boot code.
void MakeDisk(const string &path)
{
    const uint32_t sectors = DiskMegabytes * 2048;
    unsigned char record[MsdosFat::Sector] = {};
    const unsigned char partition[] = {0x80, 0, 1, 0, 0x0c, 0xfe, 0xff, 0xff};
    memcpy(record + 446, partition, sizeof partition);
    MsdosFat::Put(record, 454, 4, PartitionStart);
    MsdosFat::Put(record, 458, 4, sectors - PartitionStart);
    record[510] = 0x55, record[511] = 0xaa;
    if (!MsdosVhd::Disk::Create(path.c_str(), uint64_t(sectors) * MsdosFat::Sector)) Fail(path + " cannot be written: " + strerror(errno));
    MsdosFat::Image(path, true).Write(0, record, sizeof record);
    MsdosFat::Format(path, PartitionStart, sectors - PartitionStart, "MSDOS710", std::random_device()());
}
void CopyFiles(const string &path, const Files &placed)
{
    MsdosFat::Volume disk(path, uint64_t(PartitionStart) * MsdosFat::Sector, true);
    const unsigned hidden = MsdosFat::ReadOnly | MsdosFat::Hidden | MsdosFat::System | MsdosFat::Archive;
    // IO.SYS is the first file, as after SYS and FORMAT.
    disk.Write("IO.SYS", placed.at("IO.SYS"), hidden);
    for (const bool root : {true, false}) // the root folder in one piece
        for (const auto &[name, data] : placed)
            if ((name.find('/') == string::npos) == root && name != "IO.SYS")
                disk.Write(name, data, name == "MSDOS.SYS" ? hidden : unsigned(MsdosFat::Archive));
}

// What the machine and the script print is for the message of a failure, not
// for the window: it goes to a file while the machine runs.
class Output
{
  public:
    explicit Output(const string &file) : path(file)
    {
        fflush(nullptr);
        for (int i = 0; i < 2; ++i) saved[i] = fcntl(i + 1, F_DUPFD_CLOEXEC, 3);
        const int log = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_CLOEXEC, 0600);
        if (log < 0 || saved[0] < 0 || saved[1] < 0) Fail(path + " cannot be written");
        dup2(log, 1);
        dup2(log, 2);
        close(log);
    }
    ~Output() { End(); }
    string End()
    {
        if (saved[0] < 0) return "";
        fflush(nullptr);
        for (int i = 0; i < 2; ++i)
        {
            dup2(saved[i], i + 1);
            close(saved[i]);
            saved[i] = -1;
        }
        const string text = MsdosDownload::Contents(path);
        return text.size() > 3000 ? text.substr(text.size() - 3000) : text;
    }

  private:
    string path;
    int saved[2] = {-1, -1};
};

string RunDos(const string &scratch, char boot, const string &floppy, const string &disk, const std::vector<Step> &steps)
{
    static DosVm::Launch launch; // large
    launch = {};
    launch.memory_mb = 32;
    launch.boot_drive = boot;
    unsigned disks = 0;
    for (const auto &[letter, path] : {std::pair<char, string>('A', floppy), std::pair<char, string>('C', disk)})
    {
        if (path.empty()) continue;
        if (path.size() >= sizeof launch.disks[0].path) Fail("The path " + path + " is too long");
        launch.disks[disks].letter = letter;
        snprintf(launch.disks[disks++].path, sizeof launch.disks[0].path, "%s", path.c_str());
    }
    Output output(scratch + "/output.txt");
    const auto *provider = DosVm::Current();
    char error[1200] = {};
    auto *session = provider->Start(provider->owner, launch, error, sizeof error);
    bool passed = false;
    if (session)
    {
        MsdosScript::Runner runner(*provider, session, launch);
        passed = runner.Run(steps, 40);
        provider->Stop(provider->owner, session);
    }
    const string text = output.End();
    if (!session) Fail(string("The machine does not start: ") + error);
    if (!passed) Fail("MS-DOS did not do what the setup expects:\n" + text);
    return text;
}

// MS-DOS from a copy of disk 1, or of the boot disk of the CD, writes the two
// boot records.
void BootRecords(const string &floppy, const string &path, const string &scratch)
{
    const string helper = scratch + "/helper.img";
    MsdosDownload::Store(helper, MsdosDownload::Contents(floppy));
    {
        MsdosFat::Volume disk(helper, 0, true);
        if (disk.Exists(packages[0])) disk.Remove(packages[0]); // room on disk 1
        disk.Write("CONFIG.SYS", "DEVICE=HIMEM.SYS\r\nFILES=30\r\nBUFFERS=30\r\n");
        disk.Write("AUTOEXEC.BAT", "@ECHO OFF\r\nGDISK 1 /MBR\r\nECHO Y|BOOTPART DOS71 BOOT:C:\r\nECHO Neo-DOS RECORDS WRITTEN\r\n");
    }
    string before(440, '\0'), code(MsdosFat::Sector, '\0'), boot = code;
    MsdosFat::Image(path, false).Read(0, &before[0], before.size());
    const string output = RunDos(scratch, 'A', helper, path,
                                 {{Step::Expect, "Neo-DOS RECORDS WRITTEN", {}}, {Step::Screen, "records", {}},
                                  {Step::Type, "shutdown s{ENTER}", {}}, {Step::Finish, "", {}}});
    const MsdosFat::Image disk(path, false);
    disk.Read(0, &code[0], code.size());
    disk.Read(uint64_t(PartitionStart) * MsdosFat::Sector, &boot[0], boot.size());
    if (!code.compare(0, 440, before) || code.compare(510, 2, "\x55\xaa") || boot.find("IO      SYS") == string::npos)
        Fail("The boot records of the disk were not written:\n" + output);
}

// --- The unfinished disk ----------------------------------------------------

// Stopped by the window or with Ctrl+C: the folder of the unfinished disk goes
// too. The handler only wakes a thread, which may do that.
int stop_pipe[2] = {-1, -1};
void Stop(int)
{
    const char byte = 0;
    (void)!write(stop_pipe[1], &byte, 1);
}
class Scratch
{
  public:
    explicit Scratch(const string &parent)
    {
        fs::create_directories(parent);
        path = parent + "/setup-XXXXXX";
        if (!mkdtemp(&path[0])) Fail(parent + " cannot be written: " + strerror(errno));
        if (pipe(stop_pipe)) Fail("The setup cannot make a pipe");
        std::thread([path = path] {
            char byte;
            while (read(stop_pipe[0], &byte, 1) != 1) {}
            std::error_code ignored;
            for (int i = 0; i < 3 && fs::exists(path, ignored); ++i) fs::remove_all(path, ignored);
            _exit(1);
        }).detach();
        for (const int number : {SIGTERM, SIGINT, SIGHUP}) signal(number, Stop);
    }
    ~Scratch()
    {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
    string path;
};

// --- The setup --------------------------------------------------------------

void Install(const Images &images, const string &target, const Files &commander)
{
    const bool cd = !images.cd.empty();
    string boot, hashes;
    const auto check = [&](const string &path, const char *key, const string &known) {
        const string data = MsdosDownload::Contents(path), hash = MsdosUnpack::Sha256(data);
        if (hash != known) Say(Name(path) + " is not the version this setup was tested with; going on with its files.");
        hashes += (hashes.empty() ? "" : ",") + string("\n  \"") + key + "\": \"" + hash + "\"";
        return data;
    };
    if (cd)
    {
        check(images.cd, "CD", MsdosDownload::Pins().image);
        if (!MsdosPackages::ReadCd(images.cd, cd_boot, boot)) Fail(Name(images.cd) + " is not the installation CD of MS-DOS 7.1");
        Say("Reading the installation CD");
    }
    else
    {
        boot = check(images.disks[0], "1", known_disks[0]);
        if (!images.disks[1].empty()) check(images.disks[1], "2", known_disks[1]);
        Say("Reading the installation disks");
    }
    const auto &second = cd ? images.cd : images.disks[1];
    const Files first_files = Package(cd ? images.cd : images.disks[0], cd, 1);
    if (second.empty()) Say("Without disk 2 there is no EDIT, SCANDISK, QBASIC, MSD, HELP, DOSSHELL, MEMMAKER and ANSI.SYS.");
    const Files placed = Layout(first_files, second.empty() ? Files() : Package(second, cd, 2), commander);
    const string folder = fs::path(target).parent_path().string();
    {
        const Scratch scratch(folder);
        const string disk = scratch.path + "/c.vhd", floppy = scratch.path + "/boot.img";
        MsdosDownload::Store(floppy, boot);
        for (const char *name : programs) MsdosFat::Volume(floppy).Read(name);
        Say("Making a disk of " + std::to_string(DiskMegabytes) + " MB with " + std::to_string(placed.size()) + " files");
        MakeDisk(disk);
        CopyFiles(disk, placed);
        Say("Writing the boot records with MS-DOS");
        BootRecords(floppy, disk, scratch.path);
        Say("Starting MS-DOS from the new disk");
        RunDos(scratch.path, 'C', "", disk,
               {{Step::Expect, "Now you are in MS-DOS 7.10 prompt", {}}, {Step::Type, "cls{ENTER}ver{ENTER}", {}},
                {Step::Expect, "Version 7.10", {}}, {Step::Type, "shutdown s{ENTER}", {}}, {Step::Finish, "", {}}});
        fs::rename(disk, target);
    }
    MsdosDownload::Store(folder + "/setup.json",
                         "{\n \"image_sha256\": {" + hashes + "\n },\n \"files\": " + std::to_string(placed.size()) + "\n}\n");
    Say("MS-DOS 7.1 is installed: " + target);
}

void Setup(std::vector<string> paths, bool reset, const string &folder)
{
    const string target = folder + "/c.vhd", kept = MsdosApp::DataFolder() + "/images";
    if (fs::exists(target) && !reset) Fail(target + " exists. --reset replaces it, with every file on it.");
    if (paths.empty()) paths = {MsdosDownload::Fetch(kept, Say)};
    const Images images = Identify(paths); // before another download
    Files commander;
    try
    {
        commander = MsdosDownload::FetchCommander(kept, Say);
    }
    catch (const std::runtime_error &error) // MS-DOS does not need it
    {
        Say(string(error.what()) + ". Going on without it.");
    }
    Install(images, target, commander);
}
} // namespace

int MsdosSetup(int argc, char **argv)
{
    string folder = MsdosApp::Find().home;
    std::vector<string> images;
    bool reset = false;
    for (int i = 1; i < argc; ++i)
    {
        const string name = argv[i];
        if (name == "--reset") reset = true;
        else if (name == "--folder" && i + 1 < argc) folder = argv[++i];
        else if (name == "--help") return printf("%s", usage), 0;
        else if (name.rfind("-", 0) && images.size() < 2) images.push_back(name);
        else return fprintf(stderr, "%s", usage), 2;
    }
    if (folder.empty()) return fprintf(stderr, "--folder is missing\n%s", usage), 2;
    HostDosVm::Install([](const char *line) { fprintf(stderr, "%s\n", line); });
    int result = 0;
    try
    {
        Setup(images, reset, fs::absolute(folder).lexically_normal().string());
    }
    catch (const MsdosDownload::Unavailable &error)
    {
        fprintf(stderr, "Neo-DOS: %s\n", error.what());
        if (isatty(STDERR_FILENO)) // the window has a dialog for it
            fprintf(stderr, "Give the image of the CD, neo-dos --install dos71cd.iso, or those of the two disks, neo-dos --install disk1.img disk2.img\n");
        result = 3;
    }
    catch (const std::exception &error)
    {
        fprintf(stderr, "Neo-DOS: %s\n", error.what());
        result = 1;
    }
    HostDosVm::Uninstall();
    return result;
}
