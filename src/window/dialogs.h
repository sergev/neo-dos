// SPDX-License-Identifier: GPL-2.0-or-later
// Choosing files and folders in the MS-DOS window (src/window/neo_dos.cpp). On
// the Mac the panels of the system (src/window/dialogs_mac.mm); on Linux
// zenity or kdialog, one of which comes with nearly every desktop, so that
// the program needs no toolkit of its own. Every function returns nothing
// when the person cancels.
#pragma once
#include <string>
#include <vector>
#ifndef __APPLE__
#include <cstdio>
#include <cstdlib>
#include <unistd.h>
#endif

namespace MsdosDialogs
{
enum class Kind
{
    Floppy,
    Setup, // the installation CD or disks
    Cdrom,
    Folder,
};
#ifdef __APPLE__
inline bool Available() { return true; }
std::vector<std::string> Choose(Kind kind, const std::string &message, bool several);
#else
inline std::string Program()
{
    const char *path = getenv("PATH");
    // kdialog first on KDE: zenity may be there as well and look foreign.
    const char *desktop = getenv("XDG_CURRENT_DESKTOP");
    const bool kde = desktop && std::string(desktop).find("KDE") != std::string::npos;
    for (const char *name : {kde ? "kdialog" : "zenity", kde ? "zenity" : "kdialog"})
        for (std::string rest = path ? path : "/usr/bin"; !rest.empty();)
        {
            const auto colon = rest.find(':');
            if (access((rest.substr(0, colon) + "/" + name).c_str(), X_OK) == 0) return name;
            rest = colon == std::string::npos ? "" : rest.substr(colon + 1);
        }
    return "";
}
inline bool Available() { return !Program().empty(); }
inline std::string Quote(const std::string &text)
{
    std::string out = "'";
    for (const char c : text) out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return out + "'";
}
inline std::vector<std::string> Choose(Kind kind, const std::string &message, bool several)
{
    const std::string program = Program();
    if (program.empty()) return {};
    // File systems of Linux know capitals, and old images often have them.
    const std::string floppies = "*.img *.ima *.flp *.vfd *.IMG *.IMA *.FLP *.VFD";
    const std::string patterns = kind == Kind::Floppy ? floppies : kind == Kind::Setup ? "*.iso *.ISO " + floppies : "*.iso *.cue *.chd *.ISO *.CUE *.CHD";
    std::string command;
    if (program == "zenity")
    {
        command = "zenity --file-selection --title=" + Quote(message);
        if (kind == Kind::Folder) command += " --directory";
        else command += " --file-filter=" + Quote("Disk images | " + patterns) + " --file-filter=" + Quote("All files | *");
        if (several) command += " --multiple --separator=" + Quote("\n");
    }
    else
    {
        command = "kdialog --title " + Quote(message);
        if (kind == Kind::Folder) command += " --getexistingdirectory \"$HOME\"";
        else command += std::string(several ? " --multiple --separate-output" : "") + " --getopenfilename \"$HOME\" " +
                        Quote("Disk images (" + patterns + ");;All files (*)");
    }
    std::vector<std::string> paths;
    if (FILE *pipe = popen((command + " 2>/dev/null").c_str(), "r"))
    {
        std::string text;
        for (int c; (c = fgetc(pipe)) != EOF;)
            if (c != '\n') text += (char)c;
            else if (!text.empty()) paths.push_back(std::move(text)), text.clear();
        if (!text.empty()) paths.push_back(text);
        if (pclose(pipe)) paths.clear();
    }
    return paths;
}
#endif
} // namespace MsdosDialogs
