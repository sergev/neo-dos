// SPDX-License-Identifier: GPL-2.0-or-later
// A person at the keyboard of a machine that runs MS-DOS, as a script: wait
// for a text on the screen, type, change a disk. The unattended setup
// (tools/msdos_setup.cpp) and the tests (tools/test_msdos_*.py) drive the
// machine with it through tools/msdos_run.cpp, without a window.
#pragma once
#include "msdos_states.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace MsdosScript
{
struct Step
{
    enum Kind { Expect, Type, Paste, Screen, Change, Wait, Save, Load, Finish } kind;
    std::string text;
    DosVm::Disk disk;
};
struct Key
{
    unsigned scan = 0;
    bool extended = false, shift = false, control = false, alt = false;
};

// The key of a character on a US keyboard, set 1.
inline bool CharacterKey(char c, Key &key)
{
    static const char plain[] = "\0\0331234567890-=\b\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
    static const char shifted[] = "\0\0!@#$%^&*()_+\0\0QWERTYUIOP{}\0\0ASDFGHJKL:\"~\0|ZXCVBNM<>?";
    if (c == '\n') c = '\r';
    for (unsigned i = 1; c && i < sizeof plain - 1; ++i)
        if (plain[i] == c && i != 0x37)
        {
            key.scan = i;
            return true;
        }
    for (unsigned i = 1; c && i < sizeof shifted - 1; ++i)
        if (shifted[i] == c)
        {
            key.scan = i;
            key.shift = true;
            return true;
        }
    return false;
}
// "{ENTER}", "{F8}", "{ALT-F}", "{CTRL-ALT-DEL}" or a character at `at`.
inline bool NextKey(const std::string &text, size_t &at, Key &key)
{
    key = Key();
    const size_t end = text[at] == '{' ? text.find('}', at) : std::string::npos;
    if (end == std::string::npos) return CharacterKey(text[at++], key);
    std::string name = text.substr(at + 1, end - at - 1);
    at = end + 1;
    const auto prefix = [&](const char *word, bool &flag) {
        if (name.size() <= strlen(word) || name.compare(0, strlen(word), word)) return false;
        name.erase(0, strlen(word));
        return flag = true;
    };
    while (prefix("CTRL-", key.control) || prefix("ALT-", key.alt) || prefix("SHIFT-", key.shift)) {}
    static const struct
    {
        const char *name;
        unsigned scan;
        bool extended;
    } names[] = {{"ENTER", 0x1c, false}, {"ESC", 1, false},    {"TAB", 0x0f, false},  {"SPACE", 0x39, false}, {"BACKSPACE", 0x0e, false},
                 {"UP", 0x48, true},     {"DOWN", 0x50, true}, {"LEFT", 0x4b, true},  {"RIGHT", 0x4d, true},  {"HOME", 0x47, true},
                 {"END", 0x4f, true},    {"PGUP", 0x49, true}, {"PGDN", 0x51, true},  {"INS", 0x52, true},    {"DEL", 0x53, true},
                 {"F11", 0x57, false},   {"F12", 0x58, false}, {"ALT", 0x38, false}};
    for (const auto &entry : names)
        if (name == entry.name)
        {
            key.scan = entry.scan;
            key.extended = entry.extended;
            return true;
        }
    if (name.size() >= 2 && name[0] == 'F' && atoi(name.c_str() + 1) >= 1 && atoi(name.c_str() + 1) <= 10)
    {
        key.scan = 0x3a + (unsigned)atoi(name.c_str() + 1);
        return true;
    }
    if (name.size() == 1)
    {
        const bool shift = key.shift;
        const bool found = CharacterKey(char(name[0] >= 'A' && name[0] <= 'Z' ? name[0] + 32 : name[0]), key);
        key.shift |= shift;
        return found;
    }
    return false;
}

class Runner
{
  public:
    Runner(const DosVm::Provider &p, DosVm::Session *s, const DosVm::Launch &l = {}) : session(s), launch(l), provider(p) {}
    // Loading a state makes a new machine.
    DosVm::Session *session;
    DosVm::Launch launch;
    // The text screen, a line per row without the blanks at its end; empty in
    // a graphics mode.
    std::vector<std::string> Screen() const
    {
        std::vector<unsigned short> cells(80 * 50);
        unsigned columns = 0, rows = 0;
        std::vector<std::string> lines;
        if (!provider.ScreenText(provider.owner, session, columns, rows, cells.data(), (unsigned)cells.size())) return lines;
        for (unsigned row = 0; row < rows; ++row)
        {
            std::string line;
            for (unsigned column = 0; column < columns; ++column)
            {
                const unsigned char c = cells[row * columns + column] & 0xff;
                line += c >= 32 && c < 127 ? char(c) : c ? '#' : ' ';
            }
            line.erase(line.find_last_not_of(' ') + 1);
            lines.push_back(line);
        }
        return lines;
    }
    void Print(const char *label) const
    {
        const auto lines = Screen();
        printf("MSDOS SCREEN %s rows=%zu\n", label, lines.size());
        for (const auto &line : lines)
            if (!line.empty()) printf("| %s\n", line.c_str());
        fflush(stdout);
    }
    bool Finished()
    {
        if (!finished) finished = provider.Finished(provider.owner, session, exit_code, crashed, message, sizeof message);
        return finished;
    }
    // Runs the script; false at the first step that does not come true within
    // `seconds`.
    bool Run(const std::vector<Step> &steps, unsigned seconds)
    {
        for (const auto &step : steps)
        {
            const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
            bool done = false;
            char error[1200] = {};
            switch (step.kind)
            {
            case Step::Expect:
                while (!(done = Shows(step.text)) && !Finished() && std::chrono::steady_clock::now() < end) Rest(10);
                break;
            case Step::Type: done = Type(step.text); break;
            case Step::Paste:
                provider.PasteText(provider.owner, session, step.text.c_str());
                done = true;
                break;
            case Step::Screen:
                Print(step.text.c_str());
                done = true;
                break;
            case Step::Change:
                done = provider.ChangeDisk(provider.owner, session, step.disk, error, sizeof error);
                if (done)
                    for (auto &disk : launch.disks)
                        if (disk.letter == step.disk.letter && !disk.cdrom) disk = step.disk;
                if (done) Rest(100);
                break;
            case Step::Wait:
                Rest((unsigned)atoi(step.text.c_str()));
                done = true;
                break;
            case Step::Save:
            case Step::Load:
            {
                std::string reason, name = step.text;
                const std::string folder = MsdosStates::Folder(launch);
                done = step.kind == Step::Save ? MsdosStates::Save(launch, folder, name, reason)
                                               : MsdosStates::Load(provider, session, launch, folder + "/" + name, reason);
                snprintf(error, sizeof error, "%s", reason.c_str());
                if (!session) return printf("MSDOS FAIL load: %s\n", error), false;
                break;
            }
            case Step::Finish:
                while (!(done = Finished()) && std::chrono::steady_clock::now() < end) Rest(10);
                break;
            }
            static const char *const names[] = {"expect", "type", "screen", "change", "wait", "save", "load", "finish"};
            if (done) continue;
            printf("MSDOS FAIL step=%s text=\"%s\" finished=%u crashed=%u %s%s\n", names[step.kind], step.text.c_str(),
                   finished ? 1u : 0u, crashed ? 1u : 0u, message, error);
            Print("at the failure");
            return false;
        }
        return true;
    }
    bool finished = false, crashed = false;
    unsigned exit_code = 0;
    char message[256] = {};

  private:
    bool Shows(const std::string &text) const
    {
        for (const auto &line : Screen())
            if (line.find(text) != std::string::npos) return true;
        return false;
    }
    void Send(const Key &key, bool down)
    {
        const auto send = [&](unsigned scan, bool extended) { provider.Key(provider.owner, session, 0, scan, extended, down); };
        if (down)
        {
            if (key.control) send(0x1d, false);
            if (key.alt) send(0x38, false);
            if (key.shift) send(0x2a, false);
            send(key.scan, key.extended);
            return;
        }
        send(key.scan, key.extended);
        if (key.shift) send(0x2a, false);
        if (key.alt) send(0x38, false);
        if (key.control) send(0x1d, false);
    }
    bool Type(const std::string &text)
    {
        for (size_t at = 0; at < text.size();)
        {
            Key key;
            if (!NextKey(text, at, key)) return false;
            Send(key, true);
            Rest(35);
            Send(key, false);
            Rest(35);
        }
        return true;
    }
    // Time passes: the picture and the sound of the machine are taken and
    // dropped, as a window would take them.
    void Rest(unsigned milliseconds)
    {
        short audio[4096];
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
        do
        {
            while (provider.Audio(provider.owner, session, audio, 2048)) {}
            std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds < 5 ? milliseconds : 5));
        } while (std::chrono::steady_clock::now() < end);
    }
    const DosVm::Provider &provider;
};
} // namespace MsdosScript
