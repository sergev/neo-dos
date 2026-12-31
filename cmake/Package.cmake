# SPDX-License-Identifier: GPL-2.0-or-later
# The packages: app makes build/Neo-DOS.app, or on Linux build/Neo-DOS.AppDir
# and its archive; pkg makes build/Neo-DOS.pkg of the app, for the Installer;
# appimage makes build/Neo-DOS-x86_64.AppImage. The program and the machine
# are in them and nothing of MS-DOS: the first start downloads the
# installation CD, or asks for it. docs/Building.md.
set(scripts "${CMAKE_CURRENT_LIST_DIR}/scripts")
set(arguments "-DSOURCE=${PROJECT_SOURCE_DIR}" "-DBUILD=${PROJECT_BINARY_DIR}"
    "-DPROGRAM=$<TARGET_FILE:neo-dos>" "-DDOSBOX_PURE=${dosbox-pure_SOURCE_DIR}")

if(APPLE)
    set(app "${PROJECT_BINARY_DIR}/Neo-DOS.app")
    add_custom_target(app
        COMMAND "${CMAKE_COMMAND}" ${arguments} "-DCORE=$<TARGET_FILE:dosbox-pure>"
            "-DMINIMUM=${CMAKE_OSX_DEPLOYMENT_TARGET}" "-DTARGET=${app}" -P "${scripts}/mac_app.cmake"
        DEPENDS neo-dos dosbox-pure USES_TERMINAL VERBATIM)
    add_custom_target(pkg
        COMMAND "${CMAKE_COMMAND}" ${arguments} "-DAPP=${app}"
            "-DTARGET=${PROJECT_BINARY_DIR}/Neo-DOS.pkg" -P "${scripts}/mac_pkg.cmake"
        USES_TERMINAL VERBATIM)
    add_dependencies(pkg app)
else()
    find_program(NEODOS_OBJDUMP llvm-objdump HINTS "${NEODOS_COMPILER_DIR}" REQUIRED)
    set(app "${PROJECT_BINARY_DIR}/Neo-DOS.AppDir")
    add_custom_target(app
        COMMAND "${CMAKE_COMMAND}" ${arguments} "-DOBJDUMP=${NEODOS_OBJDUMP}" "-DTARGET=${app}"
            -P "${scripts}/linux_app.cmake"
        DEPENDS neo-dos USES_TERMINAL VERBATIM)
    add_custom_target(appimage
        COMMAND "${CMAKE_COMMAND}" ${arguments} "-DAPP=${app}" "-DDOWNLOADS=${NEODOS_DOWNLOADS}"
            "-DTARGET=${PROJECT_BINARY_DIR}/Neo-DOS-x86_64.AppImage" -P "${scripts}/linux_appimage.cmake"
        USES_TERMINAL VERBATIM)
    add_dependencies(appimage app)
endif()
