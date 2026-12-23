# Exercise the Debian installer on a throwaway checkout. Its PATH contains
# local test doubles and only the utilities needed to handle local files.
cmake_minimum_required(VERSION 3.22)
if(NOT JH_ROOT OR NOT WORK_DIR OR NOT PYTHON)
    message(FATAL_ERROR "Specify JH_ROOT, WORK_DIR and PYTHON")
endif()
include("${JH_ROOT}/cmake/jh_version_pins.cmake")
include("${JH_ROOT}/tools/jh/tests/cli_helpers.cmake")
set(fixture "${CMAKE_CURRENT_LIST_DIR}/scanner_fixtures.cmake")
include("${fixture}")
find_program(bash bash REQUIRED)
find_program(env env REQUIRED)
set(work "${WORK_DIR}/fixture")
set(repo "${work}/repo")
set(fake "${work}/fake")
set(bin "${fake}/bin")
set(home "${fake}/home")
set(osv "${fake}/usr-local-bin/osv-scanner")
set(cve "${home}/.local/bin/cve-bin-tool")
set(mpp "${home}/.local/bin/metrix++")
set(osv_conf third_party/osv_scanner_version.conf)
set(cve_conf third_party/cve_bin_tool_version.conf)
set(mpp_conf third_party/metrixpp_version.conf)
foreach(key IN ITEMS OSV_SCANNER_VERSION OSV_SCANNER_URL_AMD64 OSV_SCANNER_URL_ARM64)
    jh_read_version_pin("${JH_ROOT}/${osv_conf}" "${key}" "${key}")
endforeach()
foreach(key IN ITEMS CVE_BIN_TOOL_VERSION CVE_BIN_TOOL_COMMIT CVE_BIN_TOOL_URL CVE_BIN_TOOL_SHA256)
    jh_read_version_pin("${JH_ROOT}/${cve_conf}" "${key}" "${key}")
endforeach()
foreach(key IN ITEMS METRIXPP_VERSION METRIXPP_COMMIT METRIXPP_URL METRIXPP_SHA256)
    jh_read_version_pin("${JH_ROOT}/${mpp_conf}" "${key}" "${key}")
endforeach()
string(CONFIGURE "${CVE_BIN_TOOL_URL}" CVE_BIN_TOOL_URL)
string(CONFIGURE "${METRIXPP_URL}" METRIXPP_URL)
string(REPEAT "0" 64 wrong_hash)

file(REMOVE_RECURSE "${work}")
file(COPY "${JH_ROOT}/scripts/install_host_tools.sh" "${JH_ROOT}/scripts/scanner_pins.sh"
    DESTINATION "${repo}/scripts")
scanner_script("${repo}/scripts/run_sanitizer_fuzz.sh" "exit 0")
scanner_script("${repo}/third_party/update_components.sh" "exit 0")
file(READ "${repo}/scripts/install_host_tools.sh" installer)
if(NOT installer MATCHES "\nCOMMANDS=\\(([^)]*)\n\\)")
    message(FATAL_ERROR "Cannot find COMMANDS in install_host_tools.sh")
endif()
string(REGEX REPLACE "#[^\n]*" "" commands "${CMAKE_MATCH_1}")
separate_arguments(commands UNIX_COMMAND "${commands}")
foreach(command IN ITEMS ${commands} pkg-config)
    if(NOT command MATCHES "^(python3|osv-scanner|cve-bin-tool)$")
        scanner_script("${work}/tools/${command}" "exit 0")
    endif()
endforeach()
# The system copies: a wrapper found on the caller's PATH may look its command
# up again on the PATH below, find the double in tools/ and loop.
foreach(command IN ITEMS dirname readlink mktemp rm sha256sum sed tail cp chmod)
    find_program(program_${command} "${command}" PATHS /usr/bin /bin NO_DEFAULT_PATH REQUIRED)
    scanner_script("${work}/tools/${command}" "exec \"${program_${command}}\" \"$@\"")
endforeach()

scanner_script("${work}/tools/uname" [=[echo "${MACHINE:-x86_64}"]=])
scanner_script("${work}/tools/sudo" [=[
echo "$*" >> "${FAKE_DIR}/sudo.log"
case "$1" in
    apt-get) exit 0 ;;
    install)
        [[ "$4" == "${TMPDIR}"/* && "$5" == "${JH_OSV_SCANNER_DIR}/osv-scanner" ]] || exit 1
        cp "$4" "$5"
        chmod "$3" "$5"
        ;;
    *) exit 1 ;;
esac
]=])
scanner_script("${work}/tools/curl" [=[
while (($#)); do
    case "$1" in
        -o) out="$2"; shift 2 ;;
        -*) shift ;;
        *) url="$1"; shift ;;
    esac
done
echo "${url}" >> "${FAKE_DIR}/curl.log"
[[ "${out}" == "${TMPDIR}"/* ]] || exit 1
cp "${FAKE_DIR}/downloads/${url##*/}" "${out}"
]=])
scanner_script("${work}/tools/python3" [=[
echo "$*" >> "${FAKE_DIR}/python3.log"
if [[ "$1 $2 ${3:-}" == "-m pipx install" ]]; then
    [[ "${FAKE_PIPX_FAIL:-}" != 1 ]] || exit 1
    archive="${@: -1}"
    dest="${PIPX_BIN_DIR:-${HOME}/.local/bin}"
    [[ "${archive}" == "${TMPDIR}"/*.tar.gz && "${dest}" == "${FAKE_DIR}"/* ]] || exit 1
    exec "$FAKE_CMAKE" "-DARCHIVE=$archive" "-DDEST=$dest" "-DPYTHON=$REAL_PYTHON" -P "$FIXTURE"
fi
]=])

# Reset all writable state. Neither installation directory is on PATH.
function(setup)
    file(REMOVE_RECURSE "${fake}")
    file(MAKE_DIRECTORY "${bin}" "${fake}/downloads" "${fake}/tmp" "${fake}/usr-local-bin")
    foreach(conf IN ITEMS "${osv_conf}" "${cve_conf}" "${mpp_conf}")
        file(COPY_FILE "${JH_ROOT}/${conf}" "${repo}/${conf}")
    endforeach()
    scanner_script("${osv}" "echo 'osv-scanner version: ${OSV_SCANNER_VERSION}'")
    install_metrixpp("${mpp}" "${METRIXPP_VERSION}" "${METRIXPP_SHA256}")
    set(mpp_record "${metadata}/direct_url.json" PARENT_SCOPE)
    install_cve("${cve}" "${CVE_BIN_TOOL_VERSION}" "${CVE_BIN_TOOL_SHA256}")
    set(record "${metadata}/direct_url.json" PARENT_SCOPE)
endfunction()

# Serve the appropriate file from fake curl. Only the checkout under test
# pins the hash of the supplied bytes.
function(offer tool)
    if(tool STREQUAL "cve")
        set(conf "${repo}/${cve_conf}")
        set(url "${CVE_BIN_TOOL_URL}")
        set(key CVE_BIN_TOOL_SHA256)
        set(content "${CVE_BIN_TOOL_VERSION}")
    elseif(tool STREQUAL "mpp")
        set(conf "${repo}/${mpp_conf}")
        set(url "${METRIXPP_URL}")
        set(key METRIXPP_SHA256)
        set(content "${METRIXPP_VERSION}")
    else()
        set(conf "${repo}/${osv_conf}")
        set(url "${OSV_SCANNER_URL_${tool}}")
        set(key OSV_SCANNER_SHA256_${tool})
        file(READ "${osv}" content)
    endif()
    get_filename_component(name "${url}" NAME)
    file(WRITE "${fake}/downloads/${name}" "${content}")
    if(NOT ARGV1 STREQUAL "BAD_SUM")
        string(SHA256 digest "${content}")
        file(READ "${conf}" pins)
        string(REGEX REPLACE "(^|\n)${key}=[^\n]*" "\\1${key}=${digest}" pins "${pins}")
        file(WRITE "${conf}" "${pins}")
    endif()
endfunction()

function(run expected)
    cmake_parse_arguments(RUN "CHECK" "" "ENV" ${ARGN})
    set(args "")
    if(RUN_CHECK)
        set(args --check)
    endif()
    execute_process(COMMAND "${env}" -i "PATH=${bin}:${work}/tools" "HOME=${home}"
        "FAKE_DIR=${fake}" "TMPDIR=${fake}/tmp" "JH_OSV_SCANNER_DIR=${fake}/usr-local-bin"
        "FAKE_CMAKE=${CMAKE_COMMAND}" "REAL_PYTHON=${PYTHON}" "FIXTURE=${fixture}" ${RUN_ENV}
        "${bash}" "${repo}/scripts/install_host_tools.sh" ${args}
        WORKING_DIRECTORY "${work}" INPUT_FILE /dev/null TIMEOUT 60
        RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT code STREQUAL "${expected}")
        message(FATAL_ERROR "Expected exit ${expected}, got ${code}\n${out}\n${err}")
    endif()
    if(code STREQUAL "0")
        contains("${out}" "All required tools present." "installer")
    endif()
    set(stdout "${out}" PARENT_SCOPE)
    set(stderr "${err}" PARENT_SCOPE)
    foreach(tool IN ITEMS sudo curl python3)
        set(${tool} "")
        if(EXISTS "${fake}/${tool}.log")
            file(STRINGS "${fake}/${tool}.log" ${tool})
        endif()
        set(${tool} "${${tool}}" PARENT_SCOPE)
    endforeach()
    list(FILTER sudo INCLUDE REGEX "^install ")
    list(FILTER python3 INCLUDE REGEX "^-m pipx ")
    set(osv_installs "${sudo}" PARENT_SCOPE)
    set(cve_installs "${python3}" PARENT_SCOPE)
endfunction()

function(expect_calls log count)
    list(LENGTH ${log} length)
    if(NOT length EQUAL count)
        message(FATAL_ERROR "Expected ${count} calls in ${log}, got '${${log}}'")
    endif()
endfunction()

function(expect_download url)
    if(NOT curl STREQUAL url)
        message(FATAL_ERROR "Expected one download of ${url}, got '${curl}'")
    endif()
endfunction()

# One pipx install, of the archive named $1 (cve-bin-tool by default).
function(expect_archive)
    set(expected "cve-bin-tool-${CVE_BIN_TOOL_COMMIT}.tar.gz")
    if(ARGC GREATER 0)
        set(expected "${ARGV0}")
    endif()
    expect_calls(cve_installs 1)
    if(NOT cve_installs MATCHES "^-m pipx install --force (.+)$")
        message(FATAL_ERROR "Unexpected pipx command: ${cve_installs}")
    endif()
    set(path "${CMAKE_MATCH_1}")
    get_filename_component(name "${path}" NAME)
    if(NOT name STREQUAL expected)
        message(FATAL_ERROR "Unexpected source archive: ${path}")
    endif()
    set(archive "${path}" PARENT_SCOPE)
endfunction()

# Both architectures fetch their own pinned tool.
foreach(arch IN ITEMS AMD64 ARM64)
    setup()
    offer("${arch}")
    file(REMOVE "${osv}")
    if(arch STREQUAL "ARM64")
        run(0 ENV MACHINE=aarch64)
    else()
        run(0)
    endif()
    expect_download("${OSV_SCANNER_URL_${arch}}")
    expect_calls(osv_installs 1)
endforeach()

# A missing or corrupt download cannot reach the install command.
foreach(tool IN ITEMS AMD64 cve)
    setup()
    offer("${tool}" BAD_SUM)
    if(tool STREQUAL "AMD64")
        file(REMOVE "${osv}")
    else()
        file(REMOVE "${cve}")
    endif()
    run(1)
    contains("${stderr}" "does not match its pinned SHA-256" "${tool} checksum")
    expect_calls(osv_installs 0)
    expect_calls(cve_installs 0)
endforeach()
setup()
file(REMOVE "${osv}")
run(1)
lacks("${stderr}" "SHA-256" "failed download")
expect_calls(osv_installs 0)

setup()
offer(AMD64)
scanner_script("${osv}" "echo 'osv-scanner version: 2.4.0'")
run(0)
expect_calls(osv_installs 1)

# A missing, old or incorrectly sourced cve-bin-tool must be replaced.
foreach(state IN ITEMS missing old wrong-source)
    setup()
    offer(cve)
    if(state STREQUAL "missing")
        file(REMOVE "${cve}")
    elseif(state STREQUAL "old")
        install_cve("${cve}" 3.3 "${CVE_BIN_TOOL_SHA256}")
    else()
        install_cve("${cve}" "${CVE_BIN_TOOL_VERSION}" "${wrong_hash}")
    endif()
    run(0)
    expect_download("${CVE_BIN_TOOL_URL}")
    expect_archive()
endforeach()

# The same holds for Metrix++, whose version only its environment reports.
foreach(state IN ITEMS missing old wrong-source)
    setup()
    offer(mpp)
    if(state STREQUAL "missing")
        file(REMOVE "${mpp}")
    elseif(state STREQUAL "old")
        install_metrixpp("${mpp}" 1.7.1 "${METRIXPP_SHA256}")
    else()
        install_metrixpp("${mpp}" "${METRIXPP_VERSION}" "${wrong_hash}")
    endif()
    run(0)
    expect_download("${METRIXPP_URL}")
    expect_archive("metrixpp-${METRIXPP_COMMIT}.tar.gz")
endforeach()

setup()
file(REMOVE "${mpp_record}")
run(1 CHECK)
contains("${stdout}" "VERSION  metrix++ ${METRIXPP_VERSION} at ${mpp}, pinned ${METRIXPP_VERSION}@${METRIXPP_COMMIT}"
    "Metrix++ without source record")
expect_calls(cve_installs 0)

setup()
file(REMOVE "${record}")
run(1 CHECK)
contains("${stdout}" "pinned ${CVE_BIN_TOOL_VERSION}@${CVE_BIN_TOOL_COMMIT}" "missing metadata")
expect_calls(cve_installs 0)

setup()
install_cve("${cve}" "${CVE_BIN_TOOL_VERSION}" "${wrong_hash}")
run(1 CHECK)
contains("${stdout}" "VERSION  cve-bin-tool" "incorrect source")

# A conflicting distribution on PYTHONPATH cannot change either decision.
foreach(expected IN ITEMS 0 1)
    setup()
    if(expected EQUAL 0)
        set(foreign "${wrong_hash}")
    else()
        install_cve("${cve}" "${CVE_BIN_TOOL_VERSION}" "${wrong_hash}")
        set(foreign "${CVE_BIN_TOOL_SHA256}")
    endif()
    install_cve("${fake}/elsewhere/bin/cve-bin-tool" "${CVE_BIN_TOOL_VERSION}" "${foreign}" "exit 0")
    get_filename_component(packages "${metadata}" DIRECTORY)
    run("${expected}" CHECK ENV "PYTHONPATH=${packages}:${JH_ROOT}/tests")
endforeach()

setup()
file(WRITE "${record}" "{")
run(1 CHECK)
contains("${stdout}" "VERSION  cve-bin-tool" "malformed metadata")
lacks("${stderr}" "Traceback" "malformed metadata")

setup()
file(WRITE "${record}" "{\"url\":\"file:///removed-download/source.tar.gz\","
    "\"archive_info\":{\"hash\":\"sha256=${CVE_BIN_TOOL_SHA256}\"}}\n")
run(0 CHECK)

# A failed pipx install must remove the temporary source directory.
setup()
file(REMOVE "${cve}")
offer(cve)
run(1 ENV FAKE_PIPX_FAIL=1)
expect_archive()
get_filename_component(dir "${archive}" DIRECTORY)
if(EXISTS "${dir}" OR EXISTS "${cve}")
    message(FATAL_ERROR "Failed pipx install left ${dir} or ${cve}")
endif()

# Existing copies on PATH neither supply nor shadow the pinned installations.
setup()
scanner_script("${bin}/osv-scanner" "echo 'osv-scanner version: 2.4.0'")
scanner_script("${bin}/cve-bin-tool" "echo 3.3")
offer(AMD64)
offer(cve)
file(REMOVE "${osv}" "${cve}")
run(0)
expect_calls(osv_installs 1)
expect_calls(cve_installs 1)
run(0)
expect_calls(curl 2)

setup()
file(REMOVE "${cve}")
offer(cve)
run(0 ENV "PIPX_BIN_DIR=${fake}/pipx-bin")
if(EXISTS "${fake}/pipx-bin/cve-bin-tool")
    message(FATAL_ERROR "Installed cve-bin-tool in the inherited PIPX_BIN_DIR")
endif()

setup()
file(RENAME "${osv}" "${bin}/osv-scanner")
run(1 CHECK)
contains("${stdout}" "MISSING  osv-scanner at ${osv}" "tool only on PATH")

setup()
run(0)
expect_calls(curl 0)
expect_calls(osv_installs 0)
expect_calls(cve_installs 0)

setup()
scanner_script("${osv}" "echo 'osv-scanner version: 2.4.0'")
install_cve("${cve}" 3.3 "${CVE_BIN_TOOL_SHA256}")
install_metrixpp("${mpp}" 1.7.1 "${METRIXPP_SHA256}")
run(1 CHECK)
contains("${stdout}" "VERSION  osv-scanner 2.4.0 at ${osv}, pinned ${OSV_SCANNER_VERSION}" "old OSV")
contains("${stdout}" "VERSION  cve-bin-tool 3.3 at ${cve}, pinned ${CVE_BIN_TOOL_VERSION}" "old CVE")
contains("${stdout}" "VERSION  metrix++ 1.7.1 at ${mpp}, pinned ${METRIXPP_VERSION}" "old Metrix++")
expect_calls(sudo 0)
expect_calls(curl 0)

setup()
run(0 CHECK)
lacks("${stdout}" "VERSION" "pinned tools")
file(REMOVE_RECURSE "${work}")
