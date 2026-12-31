# SPDX-License-Identifier: GPL-2.0-or-later
# Neo-DOS, MS-DOS 7.1 on macOS ARM64 or Linux x64. docs/BUILDING.md.
#
#     cmake --preset default           configure into build/
#     cmake --build build              build/neo-dos
#     cmake --build build -t app       the package; also pkg (macOS), appimage (Linux)
#
# The Makefile does the same with shorter commands.
cmake_minimum_required(VERSION 3.28)

# clang builds everything. macOS: the compiler of the system. Its link-time
# optimization works with the linker of the system; the clang of Homebrew
# writes a newer bitcode, which that linker rejects.
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
    set(compiler_dir /usr/bin)
    set(CMAKE_OSX_DEPLOYMENT_TARGET 13.0 CACHE STRING "The oldest macOS the app starts on")
elseif(DEFINED ENV{NEODOS_LLVM_BIN})
    set(compiler_dir "$ENV{NEODOS_LLVM_BIN}")
else()
    find_program(NEODOS_CLANG clang++)
    if(NEODOS_CLANG)
        # The folder of the compiler itself has the tools of its version.
        file(REAL_PATH "${NEODOS_CLANG}" compiler_dir)
        get_filename_component(compiler_dir "${compiler_dir}" DIRECTORY)
    endif()
endif()
set(NEODOS_COMPILER_DIR "${compiler_dir}" CACHE PATH "The folder of clang and its tools")
if(NOT EXISTS "${NEODOS_COMPILER_DIR}/clang++")
    message(FATAL_ERROR "Missing clang++. On Linux install clang, llvm and lld, or set NEODOS_LLVM_BIN. On macOS: xcode-select --install")
endif()
foreach(language C CXX)
    set(name clang)
    if(language STREQUAL "CXX")
        set(name clang++)
    endif()
    if(NOT CMAKE_${language}_COMPILER)
        set(CMAKE_${language}_COMPILER "${NEODOS_COMPILER_DIR}/${name}")
    endif()
endforeach()
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Only Release: each target has its own flags" FORCE)
endif()
# Without NDEBUG: the programs keep their assertions.
foreach(language C CXX OBJC OBJCXX)
    set(CMAKE_${language}_FLAGS_RELEASE "-O2")
endforeach()

project(neo-dos LANGUAGES C CXX)
if(APPLE)
    enable_language(OBJC OBJCXX)
endif()
if(NOT ((APPLE AND CMAKE_SYSTEM_PROCESSOR STREQUAL "arm64") OR
        (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64")))
    message(FATAL_ERROR "Neo-DOS runs on macOS ARM64 and Linux x64, not on ${CMAKE_SYSTEM_NAME} ${CMAKE_SYSTEM_PROCESSOR}.")
endif()

# assert names the file: no path of this machine in the programs.
add_compile_options("-ffile-prefix-map=${PROJECT_BINARY_DIR}=build" "-ffile-prefix-map=${PROJECT_SOURCE_DIR}=.")

include(cmake/Dependencies.cmake)
include(cmake/DosboxPure.cmake)
include(cmake/Sdl2.cmake)
include(cmake/Programs.cmake)
include(cmake/Package.cmake)
