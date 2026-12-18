# scanner_pins.sh resolves the pipx symlink and runs that environment's
# interpreter. Give it real distribution metadata without installing a package.
cmake_minimum_required(VERSION 3.22)

function(scanner_script path body)
    file(WRITE "${path}" "#!/bin/bash\nset -eu\n${body}\n")
    file(CHMOD "${path}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
endfunction()

function(install_cve path version digest)
    get_filename_component(bin "${path}" DIRECTORY)
    get_filename_component(base "${bin}" DIRECTORY)
    set(venv "${base}/share/pipx/venvs/cve-bin-tool")
    if(NOT EXISTS "${venv}/bin/python")
        execute_process(COMMAND "${PYTHON}" -I -m venv --without-pip --copies "${venv}"
            COMMAND_ERROR_IS_FATAL ANY)
    endif()
    file(GLOB sites "${venv}/lib/python*/site-packages")
    list(LENGTH sites count)
    if(NOT count EQUAL 1)
        message(FATAL_ERROR "Expected one site-packages directory in ${venv}")
    endif()
    set(dist "${sites}/cve_bin_tool.dist-info")
    file(WRITE "${dist}/METADATA" "Metadata-Version: 2.1\nName: cve-bin-tool\nVersion: ${version}\n")
    file(WRITE "${dist}/direct_url.json"
        "{\"url\":\"file:///removed-download/source.tar.gz\","
        "\"archive_info\":{\"hashes\":{\"sha256\":\"${digest}\"}}}\n")
    if(ARGC GREATER 3)
        scanner_script("${venv}/bin/cve-bin-tool" "${ARGV3}")
    else()
        scanner_script("${venv}/bin/cve-bin-tool" "echo '${version}'")
    endif()
    file(MAKE_DIRECTORY "${bin}")
    file(REMOVE "${path}")
    file(CREATE_LINK "${venv}/bin/cve-bin-tool" "${path}" SYMBOLIC)
    set(metadata "${dist}" PARENT_SCOPE)
endfunction()

# The fake pipx receives a local archive containing only the version string.
if(CMAKE_CURRENT_LIST_FILE STREQUAL CMAKE_SCRIPT_MODE_FILE)
    if(NOT ARCHIVE OR NOT DEST OR NOT PYTHON)
        message(FATAL_ERROR "The pipx fixture requires ARCHIVE, DEST and PYTHON")
    endif()
    file(READ "${ARCHIVE}" version)
    file(SHA256 "${ARCHIVE}" hash)
    install_cve("${DEST}/cve-bin-tool" "${version}" "${hash}")
endif()
