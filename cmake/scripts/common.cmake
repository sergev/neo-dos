# SPDX-License-Identifier: GPL-2.0-or-later
# For the packaging scripts.
set(IDENTIFIER io.github.sergev.neo-dos)
set(PACKAGE "${SOURCE}/cmake/package")

# Runs a command and stops with what it said when it fails.
function(run)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE failed OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(failed)
        list(GET ARGN 0 name)
        message(FATAL_ERROR "${name}: ${output}")
    endif()
endfunction()

function(copy_licenses folder)
    file(COPY "${SOURCE}/COPYING" "${SOURCE}/LICENSES" DESTINATION "${folder}")
    # In docs as here: LICENSES/README.md and this file link to each other.
    file(COPY "${SOURCE}/docs/Third-party.md" DESTINATION "${folder}/docs")
    configure_file("${DOSBOX_PURE}/LICENSE" "${folder}/DOSBox-Pure-LICENSE" COPYONLY)
endfunction()
