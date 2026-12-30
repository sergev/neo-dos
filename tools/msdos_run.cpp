// SPDX-License-Identifier: GPL-2.0-or-later
// MS-DOS without a window, for the setup and the tests: starts a machine from
// a disk image and runs a script (tools/msdos_script.h) at its keyboard.
//
// msdos-run --boot A|C [--floppy|--floppy-read-only IMAGE] [--disk|--disk-read-only IMAGE]
//   [--cdrom IMAGE] [--share FOLDER] [--option NAME=VALUE] [--memory MB] [--seconds N] [--output PPM] STEP...
//
// --state FOLDER loads a saved state (tools/msdos_states.h) instead of starting
// the machine from a disk; the other options are then those of the state.
// STEP, in their order: --save NAME, --load NAME (a state beside drive C:),
// --expect TEXT, --type TEXT ({ENTER}, {F3}, {CTRL-ALT-DEL}), --paste TEXT,
// --screen LABEL, --change IMAGE (floppy A:), --wait MILLISECONDS, --finish
// (the machine is switched off). --seconds is the patience of one step.
// Exit code: 0 when every step came true, 4 when one did not, 3 when the
// machine did not start.
#include "host_dos_vm.h"
#include "msdos_script.h"

static void Print(const char *line)
{
    puts(line);
    fflush(stdout);
}

static bool WritePicture(const char *path, const DosVm::Frame &frame)
{
    FILE *file = fopen(path, "wb");
    if (!file) return false;
    fprintf(file, "P6\n%u %u\n255\n", frame.width, frame.height);
    for (unsigned i = 0; i < frame.width * frame.height; ++i)
    {
        const unsigned p = frame.pixels[i];
        const unsigned char rgb[] = {(unsigned char)(p >> 16), (unsigned char)(p >> 8), (unsigned char)p};
        fwrite(rgb, 1, 3, file);
    }
    return !fclose(file);
}

int main(int argc, char **argv)
{
    using MsdosScript::Step;
    DosVm::Launch launch;
    launch.memory_mb = 32;
    std::vector<Step> steps;
    unsigned seconds = 30, disks = 0;
    const char *output = nullptr;
    std::string state;
    char next_hard_disk = 'C';
    const auto disk = [&](const char *path, char letter, bool read_only, bool cdrom) {
        DosVm::Disk entry;
        entry.letter = letter;
        entry.read_only = read_only;
        entry.cdrom = cdrom;
        snprintf(entry.path, sizeof entry.path, "%s", path);
        return entry;
    };
    for (int i = 1; i < argc; ++i)
    {
        const std::string name = argv[i];
        if (name == "--finish")
        {
            steps.push_back({Step::Finish, "", {}});
            continue;
        }
        if (++i >= argc)
        {
            fprintf(stderr, "%s needs a value\n", name.c_str());
            return 2;
        }
        const char *value = argv[i];
        if (name == "--expect") steps.push_back({Step::Expect, value, {}});
        else if (name == "--type") steps.push_back({Step::Type, value, {}});
        else if (name == "--paste") steps.push_back({Step::Paste, value, {}});
        else if (name == "--screen") steps.push_back({Step::Screen, value, {}});
        else if (name == "--wait") steps.push_back({Step::Wait, value, {}});
        else if (name == "--change") steps.push_back({Step::Change, value, disk(value, 'A', false, false)});
        else if (name == "--save") steps.push_back({Step::Save, value, {}});
        else if (name == "--load") steps.push_back({Step::Load, value, {}});
        else if (name == "--state") state = value;
        else if (name == "--boot") launch.boot_drive = char(value[0] & 0x5f);
        else if (name == "--seconds") seconds = (unsigned)atoi(value);
        else if (name == "--memory") launch.memory_mb = (unsigned)atoi(value);
        else if (name == "--output") output = value;
        else if (name == "--share") snprintf(launch.share, sizeof launch.share, "%s", value);
        else if (name == "--option")
        {
            const size_t used = strlen(launch.options);
            snprintf(launch.options + used, sizeof launch.options - used, "%s\n", value);
        }
        else if (disks < DosVm::DiskCapacity && (name == "--floppy" || name == "--floppy-read-only"))
            launch.disks[disks++] = disk(value, 'A', name != "--floppy", false);
        else if (disks < DosVm::DiskCapacity && next_hard_disk <= 'F' && (name == "--disk" || name == "--disk-read-only"))
            launch.disks[disks++] = disk(value, next_hard_disk++, name != "--disk", false);
        else if (disks < DosVm::DiskCapacity && name == "--cdrom") launch.disks[disks++] = disk(value, 'D', true, true);
        else
        {
            fprintf(stderr, "unknown argument %s\n", name.c_str());
            return 2;
        }
    }
    if (!launch.boot_drive && state.empty())
    {
        fprintf(stderr, "--boot A or --boot C is missing\n");
        return 2;
    }
    HostDosVm::Install(Print, nullptr, 0);
    const auto *provider = DosVm::Current();
    char error[1200] = {};
    DosVm::Session *session = nullptr;
    if (std::string reason; !state.empty() && !MsdosStates::Load(*provider, session, launch, state, reason))
        snprintf(error, sizeof error, "%s", reason.c_str());
    else if (state.empty()) session = provider->Start(provider->owner, launch, error, sizeof error);
    if (!session)
    {
        printf("MSDOS FAIL start: %s\n", error);
        HostDosVm::Uninstall();
        return 3;
    }
    MsdosScript::Runner runner(*provider, session, launch);
    const bool passed = runner.Run(steps, seconds);
    session = runner.session;
    if (!session)
    {
        HostDosVm::Uninstall();
        return 4;
    }
    DosVm::Frame frame;
    if (output && provider->NewFrame(provider->owner, session, 0, frame)) WritePicture(output, frame);
    runner.Finished();
    provider->Stop(provider->owner, session);
    HostDosVm::Uninstall();
    printf("MSDOS %s finished=%u crashed=%u %s\n", passed ? "PASS" : "FAIL", runner.finished ? 1u : 0u, runner.crashed ? 1u : 0u,
           runner.message);
    return passed ? 0 : 4;
}
