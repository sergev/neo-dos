# SPDX-License-Identifier: GPL-2.0-or-later
# libdecor for Linux, linked into neo-dos: it draws the frame of the window on
# Wayland for SDL, and not every desktop has it. Compiled without its Meson
# files. It needs wayland-scanner (libwayland-bin) and the package
# wayland-protocols; NEODOS_WAYLAND_PROTOCOLS names another folder than
# /usr/share/wayland-protocols.
FetchContent_MakeAvailable(libdecor)
set(decor "${libdecor_SOURCE_DIR}/src")
set(decor_dir "${PROJECT_BINARY_DIR}/libdecor")

set(protocols /usr/share/wayland-protocols)
if(DEFINED ENV{NEODOS_WAYLAND_PROTOCOLS})
    set(protocols "$ENV{NEODOS_WAYLAND_PROTOCOLS}")
endif()
find_program(NEODOS_WAYLAND_SCANNER wayland-scanner)
set(xdg-shell_xml "${protocols}/stable/xdg-shell/xdg-shell.xml")
set(xdg-decoration_xml "${protocols}/unstable/xdg-decoration/xdg-decoration-unstable-v1.xml")
if(NOT NEODOS_WAYLAND_SCANNER OR NOT EXISTS "${xdg-shell_xml}" OR NOT EXISTS "${xdg-decoration_xml}")
    message(FATAL_ERROR "Missing wayland-scanner or the Wayland protocols. On Ubuntu: sudo apt install libwayland-bin wayland-protocols")
endif()
find_package(PkgConfig REQUIRED)
pkg_check_modules(NEODOS_WAYLAND REQUIRED IMPORTED_TARGET wayland-client)

# The plugins are those of the desktop, in the folder of Debian and Ubuntu.
file(CONFIGURE OUTPUT "${decor_dir}/config.h" @ONLY CONTENT [[
#define VERSION "0.2.5"
#define LIBDECOR_PLUGIN_DIR "/usr/lib/x86_64-linux-gnu/libdecor/plugins-1"
#define LIBDECOR_PLUGIN_API_VERSION 1
#define HAVE_XDG_SHELL_V6 1
]])
# The other files of src/ are for its plugins.
set(decor_sources "${decor}/libdecor.c" "${decor}/libdecor-fallback.c")
foreach(name xdg-shell xdg-decoration)
    add_custom_command(OUTPUT "${decor_dir}/${name}-client-protocol.h" "${decor_dir}/${name}-protocol.c"
        COMMAND "${NEODOS_WAYLAND_SCANNER}" client-header "${${name}_xml}" "${decor_dir}/${name}-client-protocol.h"
        COMMAND "${NEODOS_WAYLAND_SCANNER}" private-code "${${name}_xml}" "${decor_dir}/${name}-protocol.c"
        DEPENDS "${${name}_xml}" VERBATIM)
    list(APPEND decor_sources "${decor_dir}/${name}-protocol.c" "${decor_dir}/${name}-client-protocol.h")
endforeach()
add_library(libdecor-objects OBJECT ${decor_sources})
target_include_directories(libdecor-objects PRIVATE "${decor_dir}" "${decor}")
target_compile_definitions(libdecor-objects PRIVATE _GNU_SOURCE HAVE_CONFIG_H)
target_compile_options(libdecor-objects PRIVATE -fPIC -fvisibility=hidden -ffunction-sections -fdata-sections)
target_link_libraries(libdecor-objects PRIVATE PkgConfig::NEODOS_WAYLAND)

# SDL has the same Wayland protocols under the same names, so only the
# functions of libdecor stay visible.
find_program(NEODOS_LD_LLD ld.lld HINTS "${NEODOS_COMPILER_DIR}" REQUIRED)
find_program(NEODOS_OBJCOPY llvm-objcopy HINTS "${NEODOS_COMPILER_DIR}" REQUIRED)
set(decor_object "${decor_dir}/libdecor.o")
add_custom_command(OUTPUT "${decor_object}"
    COMMAND "${NEODOS_LD_LLD}" -r -o "${decor_dir}/joined.o" "$<TARGET_OBJECTS:libdecor-objects>"
    COMMAND "${NEODOS_OBJCOPY}" --wildcard "--keep-global-symbol=libdecor_*" "${decor_dir}/joined.o" "${decor_object}"
    DEPENDS libdecor-objects "$<TARGET_OBJECTS:libdecor-objects>" COMMAND_EXPAND_LISTS VERBATIM)
add_custom_target(libdecor-object DEPENDS "${decor_object}")
add_library(neodos-libdecor INTERFACE)
add_dependencies(neodos-libdecor libdecor-object)
target_link_libraries(neodos-libdecor INTERFACE "${decor_object}" PkgConfig::NEODOS_WAYLAND)
# The decorations of the window are a plugin of the desktop. It is linked with
# the libdecor of the desktop, and has to call this one, which made the window.
target_link_options(neodos-libdecor INTERFACE "LINKER:--export-dynamic-symbol=libdecor_*")

# How SDL finds it. It is not built yet while SDL looks, so the two functions
# SDL tests for are answered here.
file(CONFIGURE OUTPUT "${decor_dir}/pkgconfig/libdecor-0.pc" @ONLY CONTENT [[
Name: libdecor
Description: linked in by Neo-DOS
Version: 0.2.5
Cflags: -I@decor@
Libs:
]])
set(ENV{PKG_CONFIG_PATH} "${decor_dir}/pkgconfig:$ENV{PKG_CONFIG_PATH}")
set(HAVE_LIBDECOR_FRAME_GET_MAX_CONTENT_SIZE 1 CACHE INTERNAL "")
set(HAVE_LIBDECOR_FRAME_GET_MIN_CONTENT_SIZE 1 CACHE INTERNAL "")
