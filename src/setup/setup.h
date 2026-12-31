// SPDX-License-Identifier: GPL-2.0-or-later
// neo-dos --install: the setup of MS-DOS, without a window.
#pragma once

// `argv` begins with --install itself. Returns the exit code; the process ends
// with it, because the setup takes over its signals and its output.
int MsdosSetup(int argc, char **argv);
