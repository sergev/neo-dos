# SPDX-License-Identifier: GPL-2.0-or-later
# The pinned sources Neo-DOS is built with. The archives stay in
# third_party/downloads, so that removing build/ does not download them again.
include(FetchContent)
set(NEODOS_DOWNLOADS "${PROJECT_SOURCE_DIR}/third_party/downloads")

set(NEODOS_DOSBOX_PURE_REVISION 73e03aa145e0549ed4d5a20f8e65532714da33f5) # 2026-09
set(NEODOS_DOSBOX_PURE_SHA256 0fbc441291c71ea2c568e7b59d6243aa9b2adf093bac15292f02b8ca09701fe2)

# GPL-2.0-or-later. Not a subproject: cmake/DosboxPure.cmake patches and builds it.
FetchContent_Declare(dosbox-pure
    URL "https://codeload.github.com/schellingb/dosbox-pure/tar.gz/${NEODOS_DOSBOX_PURE_REVISION}"
    URL_HASH SHA256=${NEODOS_DOSBOX_PURE_SHA256}
    DOWNLOAD_DIR "${NEODOS_DOWNLOADS}" DOWNLOAD_NAME "dosbox-pure-${NEODOS_DOSBOX_PURE_REVISION}.tar.gz"
    SOURCE_SUBDIR no-cmake-here)

# zlib license.
FetchContent_Declare(sdl2
    URL https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz
    URL_HASH SHA256=5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165
    DOWNLOAD_DIR "${NEODOS_DOWNLOADS}"
    SYSTEM EXCLUDE_FROM_ALL)

# MIT. Linux only, see cmake/Libdecor.cmake.
FetchContent_Declare(libdecor
    URL https://gitlab.freedesktop.org/libdecor/libdecor/-/releases/0.2.5/downloads/libdecor-0.2.5.tar.xz
    URL_HASH SHA256=7fd50f780a4fee90a03f7b2c09055033e488654cbaff4a0c4bbae616bac9cd1c
    DOWNLOAD_DIR "${NEODOS_DOWNLOADS}"
    SOURCE_SUBDIR no-cmake-here)
