# SPDX-License-Identifier: GPL-2.0-or-later
# neo-dos and the programs of the tests.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)

# The DOS machine: src/machine/host_dos_vm.cpp, the provider over the libretro API,
# what it needs of src/, and the core. Every program compiles them with flags
# of its own. A new file of src/ goes here.
set(machine_sources src/machine/host_dos_vm.cpp src/machine/dos_vm.cpp src/machine/sound_synth.cpp)

function(neodos_program name)
    cmake_parse_arguments(PARSE_ARGV 1 arg "SANITIZED;NO_MACHINE" "" "SOURCES")
    if(NOT arg_NO_MACHINE)
        list(APPEND arg_SOURCES ${machine_sources})
    endif()
    list(TRANSFORM arg_SOURCES PREPEND "${PROJECT_SOURCE_DIR}/")
    add_executable(${name} ${arg_SOURCES})
    set_target_properties(${name} PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF
        OBJCXX_STANDARD 17 OBJCXX_STANDARD_REQUIRED ON OBJCXX_EXTENSIONS OFF)
    target_include_directories(${name} PRIVATE src)
    target_compile_options(${name} PRIVATE -g -Wimplicit-fallthrough -Werror=implicit-fallthrough)
    target_link_libraries(${name} PRIVATE Threads::Threads)
    if(arg_SANITIZED)
        target_compile_options(${name} PRIVATE -O1 -fsanitize=address,undefined)
        target_link_options(${name} PRIVATE -fsanitize=address,undefined)
    endif()
    if(arg_NO_MACHINE)
        return()
    endif()
    add_dependencies(${name} dosbox-pure)
    target_include_directories(${name} PRIVATE "${dosbox-pure_SOURCE_DIR}/libretro-common/include")
    set(definitions "NEODOS_CORE_ID=\"${NEODOS_CORE_ID}\"")
    if(APPLE)
        # Opened once per session. Beside the program or in the app it is found first.
        file(RELATIVE_PATH core "${PROJECT_SOURCE_DIR}" "${PROJECT_BINARY_DIR}/dosbox-pure-host/lib/libdosbox-pure.dylib")
        list(APPEND definitions "NEODOS_DOSBOX_CORE=\"${core}\"")
    else()
        target_link_libraries(${name} PRIVATE "${NEODOS_CORE_OBJECT}" ${CMAKE_DL_LIBS})
        set_property(TARGET ${name} APPEND PROPERTY LINK_DEPENDS "${NEODOS_CORE_OBJECT}")
        target_link_options(${name} PRIVATE -fuse-ld=lld LINKER:--gc-sections LINKER:--as-needed)
    endif()
    set_property(SOURCE "${PROJECT_SOURCE_DIR}/src/machine/host_dos_vm.cpp" PROPERTY COMPILE_DEFINITIONS ${definitions})
endfunction()

# NEOSHARE.COM for src/setup/setup.cpp.
set(neoshare "${PROJECT_SOURCE_DIR}/src/guest/neoshare.com")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${neoshare}")
file(READ "${neoshare}" bytes HEX)
string(REGEX REPLACE "(..)" "0x\\1," bytes "${bytes}")
file(CONFIGURE OUTPUT "${PROJECT_BINARY_DIR}/generated/neoshare.inc" CONTENT "${bytes}\n" @ONLY)

# The window of MS-DOS and its setup.
foreach(name neo-dos neo-dos-sanitized)
    set(sources src/window/neo_dos.cpp src/setup/setup.cpp)
    if(APPLE)
        list(APPEND sources src/window/menu_mac.mm src/window/dialogs_mac.mm)
    endif()
    set(sanitized)
    if(name STREQUAL "neo-dos-sanitized")
        set(sanitized SANITIZED)
    endif()
    neodos_program(${name} SOURCES ${sources} ${sanitized})
    target_include_directories(${name} PRIVATE "${PROJECT_BINARY_DIR}/generated")
    target_link_libraries(${name} PRIVATE SDL2::SDL2-static ZLIB::ZLIB)
    if(APPLE)
        target_compile_options(${name} PRIVATE "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
        target_link_libraries(${name} PRIVATE "-framework AppKit" "-framework UniformTypeIdentifiers")
    else()
        target_link_libraries(${name} PRIVATE neodos-libdecor)
    endif()
endforeach()

# --- The tests, built on demand ---------------------------------------------
# tests/build_env.py builds and finds them for tests/test_*.py.
neodos_program(neo-test SOURCES tests/neo_test.cpp)
neodos_program(neo-test-sanitized SOURCES tests/neo_test.cpp SANITIZED)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/tests")
neodos_program(test-dos-audio-latency SOURCES tests/test_dos_audio_latency.cpp SANITIZED)
neodos_program(test-dos-sound-pacer SOURCES tests/test_dos_sound_pacer.cpp SANITIZED NO_MACHINE)
neodos_program(test-host-ethernet SOURCES tests/test_host_ethernet_native.cpp SANITIZED NO_MACHINE)
neodos_program(test-host-modem SOURCES tests/test_host_modem_native.cpp SANITIZED NO_MACHINE)
target_compile_options(test-host-ethernet PRIVATE -Wall)
target_compile_options(test-host-modem PRIVATE -Wall)
neodos_program(test-msdos-files SOURCES tests/test_msdos_files.cpp SANITIZED NO_MACHINE)
target_compile_options(test-msdos-files PRIVATE -Wall -fno-sanitize-recover=all)
target_link_libraries(test-msdos-files PRIVATE ZLIB::ZLIB ${CMAKE_DL_LIBS})
set(test_programs neo-dos neo-dos-sanitized neo-test neo-test-sanitized test-dos-audio-latency
    test-dos-sound-pacer test-host-ethernet test-host-modem test-msdos-files)

# Parts of the core alone, with the original source of DOSBox Pure.
function(core_test name)
    add_executable(${name} ${ARGN})
    set_target_properties(${name} PROPERTIES CXX_STANDARD 11 CXX_EXTENSIONS ON)
    target_include_directories(${name} PRIVATE src "${dosbox-pure_SOURCE_DIR}/include")
    target_compile_options(${name} PRIVATE -O1 -g -fsanitize=address,undefined)
    target_link_options(${name} PRIVATE -fsanitize=address,undefined)
endfunction()
core_test(test-dos-resume-frames tests/test_dos_resume_frames.cpp "${dosbox-pure_SOURCE_DIR}/src/dbp_serialize.cpp")
# Only the frame reader is linked: the linker drops the serializers of the
# machine parts this test does not have.
if(APPLE)
    target_link_options(test-dos-resume-frames PRIVATE LINKER:-dead_strip)
else()
    target_compile_options(test-dos-resume-frames PRIVATE -ffunction-sections -fdata-sections)
    target_link_options(test-dos-resume-frames PRIVATE LINKER:--gc-sections)
endif()
list(APPEND test_programs test-dos-resume-frames)
if(APPLE)
    # The generated frame is ARM64 code of the recompiler on macOS.
    core_test(test-dos-dynrec-unwind tests/test_dos_dynrec_unwind.cpp)
    target_compile_options(test-dos-dynrec-unwind PRIVATE -fomit-frame-pointer)
    list(APPEND test_programs test-dos-dynrec-unwind)
endif()

add_custom_target(test-programs DEPENDS ${test_programs})
list(REMOVE_ITEM test_programs neo-dos)
set_target_properties(${test_programs} PROPERTIES EXCLUDE_FROM_ALL ON)
