# SPDX-License-Identifier: GPL-2.0-or-later
# Neo-DOS.pkg, which the Installer puts into /Applications. Unsigned unless
# NEODOS_INSTALLER_IDENTITY names a certificate; Apple has other ones for
# packages than for apps (NEODOS_SIGN_IDENTITY).
include("${CMAKE_CURRENT_LIST_DIR}/common.cmake")
foreach(pair VERSION=CFBundleShortVersionString MINIMUM=LSMinimumSystemVersion)
    string(REPLACE "=" ";" pair "${pair}")
    list(GET pair 0 name)
    list(GET pair 1 key)
    execute_process(COMMAND plutil -extract ${key} raw "${APP}/Contents/Info.plist"
        OUTPUT_VARIABLE ${name} OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
endforeach()
set(work "${TARGET}.work")
file(REMOVE_RECURSE "${work}")
file(MAKE_DIRECTORY "${work}/root" "${work}/resources")
run(ditto "${APP}" "${work}/root/Neo-DOS.app")
# components.plist: not relocatable. The Installer would otherwise look for
# another copy, such as the one in build/, and replace that instead.
run(pkgbuild --root "${work}/root" --component-plist "${PACKAGE}/components.plist" --identifier ${IDENTIFIER}
    --version "${VERSION}" --install-location /Applications "${work}/app.pkg")
file(COPY_FILE "${SOURCE}/COPYING" "${work}/resources/COPYING.txt")
configure_file("${PACKAGE}/distribution.xml.in" "${work}/distribution.xml" @ONLY)
set(sign)
set(signed "not signed")
if(NOT "$ENV{NEODOS_INSTALLER_IDENTITY}" STREQUAL "")
    set(sign --sign "$ENV{NEODOS_INSTALLER_IDENTITY}" --timestamp)
    set(signed "signed")
endif()
run(productbuild --distribution "${work}/distribution.xml" --package-path "${work}" --resources "${work}/resources"
    ${sign} "${work}/Neo-DOS.pkg")
file(RENAME "${work}/Neo-DOS.pkg" "${TARGET}")
file(REMOVE_RECURSE "${work}")
message(STATUS "${TARGET}, for macOS ${MINIMUM} or newer, ${signed}")
