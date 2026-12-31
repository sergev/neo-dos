# SPDX-License-Identifier: GPL-2.0-or-later
# The AppDir as one file to download and start: a runtime, then the folder as
# a squashfs image. The same input gives the same bytes.
include("${CMAKE_CURRENT_LIST_DIR}/common.cmake")
find_program(mksquashfs mksquashfs)
if(NOT mksquashfs)
    message(FATAL_ERROR "The AppImage needs mksquashfs (squashfs-tools).")
endif()
# The program at the head of an AppImage (https://github.com/AppImage/type2-runtime,
# MIT): it mounts the image that follows it and starts AppRun. It is static and
# brings its own FUSE and squashfs code. Revision dd6cebedcbddde9c82f89b011e8e1d40b6e43868.
set(runtime "${DOWNLOADS}/appimage-runtime-20251108")
file(DOWNLOAD https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64 "${runtime}"
    EXPECTED_HASH SHA256=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d)
set(image "${TARGET}.squashfs")
file(REMOVE "${image}")
run("${mksquashfs}" "${APP}" "${image}" -root-owned -noappend -no-xattrs -comp zstd -Xcompression-level 19 -b 1M
    -mkfs-time 0 -all-time 0 -quiet -no-progress)
execute_process(COMMAND cat "${runtime}" "${image}" OUTPUT_FILE "${TARGET}.new" COMMAND_ERROR_IS_FATAL ANY)
file(CHMOD "${TARGET}.new" PERMISSIONS
    OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
file(RENAME "${TARGET}.new" "${TARGET}")
file(REMOVE "${image}")
message(STATUS "${TARGET}")
