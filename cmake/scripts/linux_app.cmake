# SPDX-License-Identifier: GPL-2.0-or-later
# Neo-DOS.AppDir and its archive: one program that needs only the libraries of
# the desktop.
include("${CMAKE_CURRENT_LIST_DIR}/common.cmake")
set(staging "${TARGET}.new")
file(REMOVE_RECURSE "${staging}")
file(MAKE_DIRECTORY "${staging}/usr/bin")
set(program "${staging}/usr/bin/neo-dos")
file(COPY_FILE "${PROGRAM}" "${program}")
run(strip --strip-unneeded "${program}")

# Those every desktop has. Linking them statically would tie the package to
# the graphics drivers of the machine that builds.
file(STRINGS "${PACKAGE}/desktop-libraries.txt" desktop)
execute_process(COMMAND "${OBJDUMP}" -p "${program}" OUTPUT_VARIABLE listing COMMAND_ERROR_IS_FATAL ANY)
string(REGEX MATCHALL "NEEDED +[^\n]+" needed "${listing}")
foreach(library IN LISTS needed)
    string(REGEX REPLACE "^NEEDED +" "" library "${library}")
    set(known OFF)
    foreach(prefix IN LISTS desktop)
        string(FIND "${library}" "${prefix}" position)
        if(position EQUAL 0)
            set(known ON)
        endif()
    endforeach()
    if(NOT known)
        message(FATAL_ERROR "neo-dos needs a library that not every desktop has: ${library}")
    endif()
endforeach()

copy_licenses("${staging}")
file(COPY "${PACKAGE}/AppRun" "${PACKAGE}/README.txt" "${PACKAGE}/neo-dos.desktop" "${PACKAGE}/neo-dos.svg"
    DESTINATION "${staging}")
file(CHMOD "${staging}/AppRun" "${program}" PERMISSIONS
    OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
file(CREATE_LINK neo-dos.svg "${staging}/.DirIcon" SYMBOLIC)
file(REMOVE_RECURSE "${TARGET}")
file(RENAME "${staging}" "${TARGET}")
get_filename_component(folder "${TARGET}" DIRECTORY)
get_filename_component(name "${TARGET}" NAME)
set(archive "${folder}/Neo-DOS-linux-x64.tar.gz")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar czf "${archive}" "${name}"
    WORKING_DIRECTORY "${folder}" COMMAND_ERROR_IS_FATAL ANY)
message(STATUS "${TARGET}\n-- ${archive}")
