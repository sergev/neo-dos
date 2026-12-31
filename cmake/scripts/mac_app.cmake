# SPDX-License-Identifier: GPL-2.0-or-later
# Neo-DOS.app: starts on a Mac without this checkout or Homebrew.
include("${CMAKE_CURRENT_LIST_DIR}/common.cmake")
set(staging "${TARGET}.new")
set(contents "${staging}/Contents")
file(REMOVE_RECURSE "${staging}")
file(MAKE_DIRECTORY "${contents}/MacOS" "${contents}/Frameworks" "${contents}/Resources")
set(program "${contents}/MacOS/neo-dos")
# The machine is opened at run time, from this folder.
set(core "${contents}/Frameworks/libdosbox-pure.dylib")
file(COPY_FILE "${PROGRAM}" "${program}")
file(COPY_FILE "${CORE}" "${core}")
file(CHMOD "${program}" "${core}" PERMISSIONS
    OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
copy_licenses("${contents}/Resources")
file(COPY "${PACKAGE}/Neo-DOS.icns" DESTINATION "${contents}/Resources")
file(WRITE "${contents}/PkgInfo" "APPL????")

# The newest release tag reachable from HEAD (v0.2.0 gives 0.2.0); 0.0 without one.
execute_process(COMMAND git describe --tags --abbrev=0 --match "v[0-9]*" WORKING_DIRECTORY "${SOURCE}"
    OUTPUT_VARIABLE VERSION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
string(REGEX REPLACE "^v" "" VERSION "${VERSION}")
if(NOT VERSION)
    set(VERSION 0.0)
endif()
execute_process(COMMAND git rev-parse --short HEAD WORKING_DIRECTORY "${SOURCE}"
    OUTPUT_VARIABLE REVISION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT REVISION)
    set(REVISION unknown)
endif()
configure_file("${PACKAGE}/Info.plist.in" "${contents}/Info.plist" @ONLY)

run(strip -S -x "${program}")
foreach(file "${program}" "${core}")
    execute_process(COMMAND otool -L "${file}" OUTPUT_VARIABLE listing COMMAND_ERROR_IS_FATAL ANY)
    string(REGEX MATCHALL "\n\t[^\n]+ \\(" libraries "${listing}")
    foreach(library IN LISTS libraries)
        if(NOT library MATCHES "^\n\t(/usr/lib/|/System/|@rpath/libdosbox-pure\\.dylib )")
            message(FATAL_ERROR "A library outside the bundle: ${library}")
        endif()
    endforeach()
    execute_process(COMMAND otool -l "${file}" OUTPUT_VARIABLE listing COMMAND_ERROR_IS_FATAL ANY)
    if(NOT listing MATCHES "\n +minos ([0-9.]+)" OR CMAKE_MATCH_1 VERSION_GREATER MINIMUM)
        message(FATAL_ERROR "${file} needs macOS ${CMAKE_MATCH_1}, the app says ${MINIMUM}")
    endif()
endforeach()

# Ad hoc unless the builder names an identity: a personal certificate is not
# used merely because it is in the keychain.
set(identity "-")
set(options)
if(NOT "$ENV{NEODOS_SIGN_IDENTITY}" STREQUAL "")
    set(identity "$ENV{NEODOS_SIGN_IDENTITY}")
    set(options --options runtime --timestamp)
endif()
run(codesign --force --sign "${identity}" ${options} "${core}")
run(codesign --force --sign "${identity}" ${options} --entitlements "${SOURCE}/cmake/package/neo_dos.entitlements" "${staging}")
run(codesign --verify --deep --strict "${staging}")
file(REMOVE_RECURSE "${TARGET}")
file(RENAME "${staging}" "${TARGET}")
message(STATUS "${TARGET}, version ${VERSION}, for macOS ${MINIMUM} or newer")
