# SPDX-License-Identifier: GPL-2.0-or-later
# SDL 2 as a static library, SDL2::SDL2-static.
function(sdl_option name value)
    set(${name} ${value} CACHE INTERNAL "")
endfunction()
sdl_option(SDL_SHARED OFF)
sdl_option(SDL_STATIC ON)
sdl_option(SDL_TEST OFF)
sdl_option(SDL2_DISABLE_INSTALL ON)
sdl_option(SDL2_DISABLE_UNINSTALL ON)
# SDL asks for it only when SDL_AUDIO_RESAMPLING_MODE is set.
sdl_option(SDL_LIBSAMPLERATE OFF)
if(NOT APPLE)
    sdl_option(SDL_STATIC_PIC ON)
    # SDL either opens all libraries of Wayland at run time or none; libdecor is
    # linked in, so the others are linked too. Those of X11 and of the sound
    # are opened at run time.
    sdl_option(SDL_WAYLAND_SHARED OFF)
    include("${CMAKE_CURRENT_LIST_DIR}/Libdecor.cmake")
endif()

# SDL supports versions of CMake so old that CMake warns about it.
set(CMAKE_WARN_DEPRECATED OFF)
FetchContent_MakeAvailable(sdl2)
unset(CMAKE_WARN_DEPRECATED)
target_compile_definitions(SDL2-static PRIVATE NDEBUG)
target_compile_options(SDL2-static PRIVATE -w)

if(NOT APPLE)
    # SDL leaves out what it finds no headers for, without an error.
    foreach(driver SDL_VIDEO_DRIVER_X11 SDL_VIDEO_DRIVER_WAYLAND SDL_AUDIO_DRIVER_PULSEAUDIO HAVE_LIBDECOR_H)
        get_directory_property(found DIRECTORY "${sdl2_SOURCE_DIR}" DEFINITION ${driver})
        if(NOT found)
            message(FATAL_ERROR "SDL would be built without ${driver}: a development package is missing. docs/BUILDING.md lists them.")
        endif()
    endforeach()
endif()
