// SPDX-License-Identifier: GPL-2.0-or-later
// Choosing files and folders in the MS-DOS window (src/window/neo_dos.cpp), and
// on Linux also its questions and messages. On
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
#include <sys/wait.h>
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
// A question, or without `yes` a message with one button. The box of SDL has a
// small font of fixed size on X11, whatever the scale of the display. Returns
// 1 for yes, 0 for no or a closed dialog, and -1 when no dialog was shown.
inline int Box(const std::string &title, const std::string &text, const std::string &yes = "", const std::string &no = "")
{
    const std::string program = Program();
    if (program.empty()) return -1;
    std::string command = program;
    if (program == "zenity")
    {
        command += yes.empty() ? " --error" : " --question --icon=dialog-warning --ok-label=" + Quote(yes) + " --cancel-label=" + Quote(no);
        command += " --no-markup --width=400 --title=" + Quote(title) + " --text=" + Quote(text);
    }
    else
    {
        command += " --title " + Quote(title);
        if (yes.empty()) command += " --error " + Quote(text);
        else command += " --yes-label " + Quote(yes) + " --no-label " + Quote(no) + " --warningyesno " + Quote(text);
    }
    const int status = system((command + " >/dev/null 2>&1").c_str());
    if (status == -1 || !WIFEXITED(status) || WEXITSTATUS(status) > 2) return -1;
    return WEXITSTATUS(status) == 0;
}
#endif
} // namespace MsdosDialogs
