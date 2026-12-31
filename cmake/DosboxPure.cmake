# SPDX-License-Identifier: GPL-2.0-or-later
# DOSBox Pure, the PC MS-DOS runs on: the pinned source, a copy of it with the
# patches of cmake/patches/dosbox-pure and the files src/dosbox/*, and
# the core built from the copy.
#
# The core is one object of native code, which is linked into every program: the
# link-time optimization is done here, once, and only the libretro entry points
# and the shared state stay visible. The core keeps its machine in globals, so a
# program runs one machine at a time.
FetchContent_MakeAvailable(dosbox-pure)
set(pristine "${dosbox-pure_SOURCE_DIR}")
set(core_dir "${PROJECT_BINARY_DIR}/dosbox-pure-host")
set(NEODOS_DOSBOX_PURE_SOURCE "${core_dir}/source")

# --- The patched copy ------------------------------------------------------
# It is made while configuring. Only files that differ are written, so a
# changed patch compiles again what it touches and nothing else.
find_package(Git REQUIRED)
file(GLOB patches CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/cmake/patches/dosbox-pure/*.patch")
list(SORT patches)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${patches})
set(patched_files)
foreach(patch IN LISTS patches)
    file(STRINGS "${patch}" lines REGEX "^\\+\\+\\+ b/")
    foreach(line IN LISTS lines)
        string(REGEX REPLACE "^\\+\\+\\+ b/([^\t]*).*" "\\1" name "${line}")
        list(APPEND patched_files "${name}")
    endforeach()
endforeach()
list(REMOVE_DUPLICATES patched_files)
list(SORT patched_files)

set(staging "${core_dir}/staging")
file(REMOVE_RECURSE "${staging}")
foreach(name IN LISTS patched_files)
    # Some files of the original have CRLF; the patches are made for LF.
    file(READ "${pristine}/${name}" text)
    string(REPLACE "\r\n" "\n" text "${text}")
    file(WRITE "${staging}/${name}" "${text}")
endforeach()
foreach(patch IN LISTS patches)
    # Without the ceiling git would take the paths as those of this repository,
    # and skip every file without an error.
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E env --unset=GIT_DIR --unset=GIT_WORK_TREE --unset=GIT_INDEX_FILE
            "GIT_CEILING_DIRECTORIES=${core_dir}" "${GIT_EXECUTABLE}" apply --whitespace=nowarn "${patch}"
        WORKING_DIRECTORY "${staging}" RESULT_VARIABLE failed ERROR_VARIABLE message)
    if(failed)
        message(FATAL_ERROR "${patch} does not apply to DOSBox Pure:\n${message}")
    endif()
endforeach()

# neo_dynrec_unwind.h describes the frames this file generates. Another
# register allocation or prologue needs a review of that description first.
file(SHA256 "${staging}/src/cpu/core_dynrec/risc_armv8le.h" emitter)
if(NOT emitter STREQUAL "01efccda33a3253c9203ecb1807f26874783481e14dbcdede59eab5e2027093f")
    message(FATAL_ERROR "The ARM64 code generator of DOSBox Pure has changed: review src/dosbox/dynrec_unwind.h, then the hash in cmake/DosboxPure.cmake.")
endif()

file(GLOB_RECURSE upstream RELATIVE "${pristine}" "${pristine}/*")
foreach(name IN LISTS upstream)
    set(origin "${pristine}/${name}")
    if(name IN_LIST patched_files)
        set(origin "${staging}/${name}")
    endif()
    get_filename_component(folder "${NEODOS_DOSBOX_PURE_SOURCE}/${name}" DIRECTORY)
    file(MAKE_DIRECTORY "${folder}")
    file(COPY_FILE "${origin}" "${NEODOS_DOSBOX_PURE_SOURCE}/${name}" ONLY_IF_DIFFERENT)
endforeach()

# The larger additions, under the names the patches include them by.
set(additions
    neo_dbp.h=src/dosbox/host.h
    neo_adc.inc=src/dosbox/adc.inc
    neo_boot.inc=src/dosbox/boot.inc
    neo_dynrec_unwind.h=src/dosbox/dynrec_unwind.h
    neo_lfn.inc=src/dosbox/lfn.inc
    neo_paste.inc=src/dosbox/paste.inc
    neo_resume.h=src/dosbox/resume.h
    neo_resume.inc=src/dosbox/resume.inc
    neo_serial.inc=src/dosbox/serial.inc
    neo_share.inc=src/dosbox/share.inc
    neo_vhd.h=src/machine/vhd.h)
set(added_files)
foreach(addition IN LISTS additions)
    string(REPLACE "=" ";" addition "${addition}")
    list(GET addition 0 name)
    list(GET addition 1 origin)
    configure_file("${PROJECT_SOURCE_DIR}/${origin}" "${NEODOS_DOSBOX_PURE_SOURCE}/${name}" COPYONLY)
    list(APPEND added_files "${name}")
endforeach()

# --- The core --------------------------------------------------------------
# The flags of the upstream Makefile for a macOS build, without the bits of a
# shared library. With -flto the interpreter runs 13 percent faster at
# cycles=max; -O3 did not measurably help.
set(core_flags -O2 -flto -DNDEBUG -fomit-frame-pointer -fexceptions
    -Wno-address-of-packed-member -Wno-format -Wno-switch -Wno-psabi
    -Wno-unknown-warning-option -Wno-deprecated-declarations -Wno-deprecated
    -D__LIBRETRO__ -D_FILE_OFFSET_BITS=64 -pthread -fno-ident -ffunction-sections)
if(NOT APPLE)
    list(APPEND core_flags -fPIC)
endif()
set(core_exports
    retro_set_environment retro_set_video_refresh retro_set_audio_sample
    retro_set_audio_sample_batch retro_set_input_poll retro_set_input_state retro_init
    retro_deinit retro_load_game retro_unload_game retro_run retro_get_system_av_info
    retro_serialize_size retro_serialize retro_unserialize # saved states
    _Z12DBP_NeoStatev # NeoDbpState *DBP_NeoState(), C++ linkage
    DBP_NeoResumeSize DBP_NeoResumeSave DBP_NeoResumeLoad)

# The translation units of the upstream Makefile.
set(core_sources)
foreach(pattern *.cpp src/*.cpp src/*/*.cpp src/*/*/*.cpp)
    file(GLOB found RELATIVE "${pristine}" "${pristine}/${pattern}")
    list(APPEND core_sources ${found})
endforeach()
list(SORT core_sources)

# What a saved state of the machine depends on: not the version of the
# compiler. The host writes it into every state. A change of any of it makes
# older states unloadable.
set(identity "${NEODOS_DOSBOX_PURE_SHA256};${core_flags};${core_sources}")
foreach(name IN LISTS patched_files added_files)
    file(SHA256 "${NEODOS_DOSBOX_PURE_SOURCE}/${name}" digest)
    string(APPEND identity ";${name}=${digest}")
endforeach()
string(SHA256 identity "${identity}")
string(SUBSTRING "${identity}" 0 12 NEODOS_CORE_ID)

list(TRANSFORM core_sources PREPEND "${NEODOS_DOSBOX_PURE_SOURCE}/")
add_library(dosbox-pure-objects OBJECT ${core_sources})
set(NEODOS_CORE_OBJECT "${core_dir}/lib/dosbox-pure.o")
file(MAKE_DIRECTORY "${core_dir}/lib")
if(APPLE)
    # The object is what the linker keeps of the link-time optimization of a
    # library, which itself is not used. Not `clang++ -r -flto`, with the merged
    # bitcode compiled or linked afterwards: the interpreter ran 24 percent
    # slower and the dynamic core 7 percent.
    set(exports_file "${core_dir}/exports.txt")
    list(TRANSFORM core_exports PREPEND "_" OUTPUT_VARIABLE exports_text)
    list(JOIN exports_text "\n" exports_text)
    file(CONFIGURE OUTPUT "${exports_file}" CONTENT "${exports_text}\n" @ONLY)
    set(unused "${core_dir}/lib/unused.dylib")
    add_custom_command(OUTPUT "${NEODOS_CORE_OBJECT}"
        COMMAND "${CMAKE_CXX_COMPILER}" -arch arm64 "-mmacosx-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET}"
            -dynamiclib -flto -O2 "-Wl,-exported_symbols_list,${exports_file}"
            "-Wl,-object_path_lto,${NEODOS_CORE_OBJECT}" -o "${unused}" "$<TARGET_OBJECTS:dosbox-pure-objects>"
        COMMAND "${CMAKE_COMMAND}" -E rm -f "${unused}"
        DEPENDS dosbox-pure-objects "$<TARGET_OBJECTS:dosbox-pure-objects>" "${exports_file}"
        COMMENT "Optimizing DOSBox Pure" COMMAND_EXPAND_LISTS VERBATIM)
else()
    # Not `clang++ -r -flto`: that keeps every function visible, and the
    # interpreter ran 5 percent slower. llvm-lto belongs to the compiler that
    # wrote the bitcode.
    find_program(NEODOS_LLVM_LTO llvm-lto HINTS "${NEODOS_COMPILER_DIR}" NO_DEFAULT_PATH)
    if(NOT NEODOS_LLVM_LTO)
        message(FATAL_ERROR "Missing llvm-lto beside ${CMAKE_CXX_COMPILER}. On Ubuntu it is in the package llvm of the version of clang.")
    endif()
    list(TRANSFORM core_exports PREPEND "--exported-symbol=")
    add_custom_command(OUTPUT "${NEODOS_CORE_OBJECT}"
        COMMAND "${NEODOS_LLVM_LTO}" -O2 --relocation-model=pic --function-sections --data-sections
            ${core_exports} -o "${NEODOS_CORE_OBJECT}" "$<TARGET_OBJECTS:dosbox-pure-objects>"
        DEPENDS dosbox-pure-objects "$<TARGET_OBJECTS:dosbox-pure-objects>"
        COMMENT "Optimizing DOSBox Pure" COMMAND_EXPAND_LISTS VERBATIM)
endif()
add_custom_target(dosbox-pure DEPENDS "${NEODOS_CORE_OBJECT}")
target_include_directories(dosbox-pure-objects PRIVATE "${NEODOS_DOSBOX_PURE_SOURCE}/include" "${NEODOS_DOSBOX_PURE_SOURCE}")
target_compile_options(dosbox-pure-objects PRIVATE ${core_flags})
set_target_properties(dosbox-pure-objects PROPERTIES CXX_STANDARD 11 CXX_EXTENSIONS ON DEFINE_SYMBOL "")
