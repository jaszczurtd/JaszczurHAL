# scanner_pins.sh resolves the pipx symlink and runs that environment's
# interpreter. Give it real distribution metadata without installing a package.
cmake_minimum_required(VERSION 3.22)

function(scanner_script path body)
    file(WRITE "${path}" "#!/bin/bash\nset -eu\n${body}\n")
    file(CHMOD "${path}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
endfunction()

# Installs a pipx tool double at path: its own environment, the metadata of
# distribution with the source-archive digest pip records, and the launcher
# symlink. The optional fifth argument is the launcher's script body.
function(install_pipx path distribution version digest)
    get_filename_component(tool "${path}" NAME)
    get_filename_component(bin "${path}" DIRECTORY)
    get_filename_component(base "${bin}" DIRECTORY)
    set(venv "${base}/share/pipx/venvs/${distribution}")
    if(NOT EXISTS "${venv}/bin/python")
        execute_process(COMMAND "${PYTHON}" -I -m venv --without-pip --copies "${venv}"
            COMMAND_ERROR_IS_FATAL ANY)
    endif()
    file(GLOB sites "${venv}/lib/python*/site-packages")
    list(LENGTH sites count)
    if(NOT count EQUAL 1)
        message(FATAL_ERROR "Expected one site-packages directory in ${venv}")
    endif()
    string(REPLACE "-" "_" dist_name "${distribution}")
    set(dist "${sites}/${dist_name}.dist-info")
    file(WRITE "${dist}/METADATA" "Metadata-Version: 2.1\nName: ${distribution}\nVersion: ${version}\n")
    file(WRITE "${dist}/direct_url.json"
        "{\"url\":\"file:///removed-download/source.tar.gz\","
        "\"archive_info\":{\"hashes\":{\"sha256\":\"${digest}\"}}}\n")
    if(ARGC GREATER 4)
        scanner_script("${venv}/bin/${tool}" "${ARGV4}")
    else()
        scanner_script("${venv}/bin/${tool}" "echo '${version}'")
    endif()
    file(MAKE_DIRECTORY "${bin}")
    file(REMOVE "${path}")
    file(CREATE_LINK "${venv}/bin/${tool}" "${path}" SYMBOLIC)
    set(metadata "${dist}" PARENT_SCOPE)
endfunction()

function(install_cve path version digest)
    if(ARGC GREATER 3)
        install_pipx("${path}" cve-bin-tool "${version}" "${digest}" "${ARGV3}")
    else()
        install_pipx("${path}" cve-bin-tool "${version}" "${digest}")
    endif()
    set(metadata "${metadata}" PARENT_SCOPE)
endfunction()

# Metrix++ has no version option: scanner_pins.sh asks its environment.
function(install_metrixpp path version digest)
    install_pipx("${path}" metrixpp "${version}" "${digest}" "exit 0")
    set(metadata "${metadata}" PARENT_SCOPE)
endfunction()

# The fake pipx receives a local archive containing only the version string;
# the archive name tells which tool it is.
if(CMAKE_CURRENT_LIST_FILE STREQUAL CMAKE_SCRIPT_MODE_FILE)
    if(NOT ARCHIVE OR NOT DEST OR NOT PYTHON)
        message(FATAL_ERROR "The pipx fixture requires ARCHIVE, DEST and PYTHON")
    endif()
    file(READ "${ARCHIVE}" version)
    file(SHA256 "${ARCHIVE}" hash)
    get_filename_component(name "${ARCHIVE}" NAME)
    if(name MATCHES "^metrixpp-")
        install_metrixpp("${DEST}/metrix++" "${version}" "${hash}")
    else()
        install_cve("${DEST}/cve-bin-tool" "${version}" "${hash}")
    endif()
endif()
