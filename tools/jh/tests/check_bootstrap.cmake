cmake_minimum_required(VERSION 3.22)
# The bootstrap builds jh from an exported tree with the managed checkouts of
# another checkout, reuses an unchanged result, rebuilds a damaged or
# interrupted one, keys every input, keeps only the newest results without
# their work trees, refuses a pin without its checkout and fetches installer
# sources missing from the other checkout into it. The platform checks
# of the first configure are recorded, and a build with them gives the same
# executable as the fresh configure; on Linux, a record whose packages differ
# is replaced by fresh checks, and the managed ccache compiles.
# JH_VERIFY_ONLY, which firmware configure uses, returns a ready result built
# from the same sources and otherwise fails without building or creating
# anything. On Windows the Visual Studio developer environment of the Ninja
# build keeps non-ASCII directories, and the editor entries take the jh
# prepared by another CMake.
# Arguments: JH_HAL_SOURCE (this checkout), JH_WORK (scratch directory).
if(NOT IS_DIRECTORY "${JH_HAL_SOURCE}" OR JH_WORK STREQUAL "")
  message(FATAL_ERROR "JH_HAL_SOURCE and JH_WORK are required")
endif()
get_filename_component(JH_HAL_SOURCE "${JH_HAL_SOURCE}" ABSOLUTE)
get_filename_component(JH_WORK "${JH_WORK}" ABSOLUTE)
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
  # FindPkgConfig would otherwise bypass the test's PATH for some builds.
  unset(ENV{PKG_CONFIG})
endif()
file(REMOVE_RECURSE "${JH_WORK}")
set(copy "${JH_WORK}/exported tree ż")
# The published path reaches the launchers through a result file; a non-ASCII
# directory checks that the PowerShell launcher reads it as UTF-8.
set(output "${JH_WORK}/host-tools ż")
include("${JH_HAL_SOURCE}/scripts/jh_tool_inputs.cmake")
foreach(path tools/jh ${JH_TOOL_INPUTS} scripts/jh scripts/jh.ps1 LICENSE)
  get_filename_component(parent "${copy}/${path}" DIRECTORY)
  file(MAKE_DIRECTORY "${parent}")
  if(IS_DIRECTORY "${JH_HAL_SOURCE}/${path}")
    file(COPY "${JH_HAL_SOURCE}/${path}" DESTINATION "${parent}")
  else()
    file(COPY "${JH_HAL_SOURCE}/${path}" DESTINATION "${parent}" USE_SOURCE_PERMISSIONS)
  endif()
endforeach()
file(REMOVE_RECURSE "${copy}/tools/jh/.build")
# A configure output that reads a check before the check runs, as libarchive's
# config.h reads HAVE_FSETXATTR, which only curl checks: a record that kept
# the check would give it a value the fresh configure did not see. Like a
# config.h, the output names the check. A cache entry also reads it early: the
# entries of the cache reply form one bracketed JSON array, and only the line
# that names the probe may drop a check.
file(APPEND "${copy}/tools/jh/CMakeLists.txt" [=[
file(WRITE "${CMAKE_BINARY_DIR}/bootstrap_probe.h" "#define JH_BOOTSTRAP_PROBE \"${JH_BOOTSTRAP_PROBE}\"\n")
set(JH_BOOTSTRAP_PROBE_READ "JH_BOOTSTRAP_PROBE=${JH_BOOTSTRAP_PROBE}" CACHE INTERNAL "The probe before its check")
include(CheckSymbolExists)
check_symbol_exists(printf stdio.h JH_BOOTSTRAP_PROBE)
]=])
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
  set(exe_name jh.exe)
else()
  set(exe_name jh)
endif()

# bootstrap(<expected exit> <result variable prefix> [extra -D arguments...]):
# runs the bootstrap on the copy with this checkout's managed checkouts.
function(bootstrap expected prefix)
  set(result "${JH_WORK}/${prefix}-result.txt")
  file(REMOVE "${result}")
  execute_process(COMMAND "${CMAKE_COMMAND}" -E env "JH_DEPENDENCY_ROOT=${JH_HAL_SOURCE}" --unset=JH_JHBASE_DIR
      ${tools_environment} ${bootstrap_environment}
      "${CMAKE_COMMAND}" "-DJH_ROOT=${copy}" "-DJH_OUTPUT_ROOT=${output}" "-DJH_RESULT_FILE=${result}" ${ARGN}
      -P "${copy}/scripts/jh_bootstrap.cmake"
    RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT code STREQUAL "${expected}")
    message(FATAL_ERROR "bootstrap ${prefix}: expected exit ${expected}, got ${code}\n${out}\n${err}")
  endif()
  set(${prefix}_output "${out}${err}" PARENT_SCOPE)
  if(EXISTS "${result}")
    # Without the encoding, file(STRINGS) ends a string at a non-ASCII byte.
    file(STRINGS "${result}" lines LIMIT_COUNT 1 ENCODING UTF-8)
    set(${prefix}_exe "${lines}" PARENT_SCOPE)
  else()
    set(${prefix}_exe "" PARENT_SCOPE)
  endif()
endfunction()

# verify_fails(<prefix> <message part>): JH_VERIFY_ONLY fails with the part.
function(verify_fails prefix part)
  bootstrap(1 ${prefix} -DJH_VERIFY_ONLY=ON)
  string(REGEX REPLACE "[ \t\r\n]+" " " text "${${prefix}_output}")
  if(NOT text MATCHES "${part}" OR text MATCHES "Building jh")
    message(FATAL_ERROR "verify-only ${prefix}: expected '${part}' without a build:\n${${prefix}_output}")
  endif()
endfunction()

# expect_checks(<prefix> <fresh|recorded> <compiler cache>): the build of
# <prefix> configured with those platform checks and compiler cache.
function(expect_checks prefix checks cache)
  string(REGEX REPLACE "[ \t\r\n]+" " " text "${${prefix}_output}")
  if(NOT text MATCHES "Building jh [^ ]+ [0-9a-f]+ with [^;]+; platform checks: ${checks}, compiler cache: ${cache}")
    message(FATAL_ERROR "bootstrap ${prefix}: expected ${checks} platform checks and compiler cache ${cache}:\n${${prefix}_output}")
  endif()
endfunction()

function(expect_runs exe)
  execute_process(COMMAND "${exe}" --version --json RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT code EQUAL 0 OR NOT out MATCHES "\"status\":\"HAL_OK\"")
    message(FATAL_ERROR "${exe} does not run: ${code} ${out} ${err}")
  endif()
endfunction()

# Without a managed ccache unless a case installs one. An inherited compiler
# launcher, such as the one the gate's compiler cache exports, is not used.
set(tools_environment "JHBASE_TOOLS_ROOT=${JH_WORK}/no tools"
  "CMAKE_C_COMPILER_LAUNCHER=${JH_WORK}/missing launcher"
  "CMAKE_CXX_COMPILER_LAUNCHER=${JH_WORK}/missing launcher")

# 1. Empty cache: verify-only refuses and creates nothing; the tree without
# checkouts builds with the dependency root, with fresh platform checks that
# it records.
verify_fails(verify_empty "jh is not prepared for this checkout and host")
if(EXISTS "${output}")
  message(FATAL_ERROR "verify-only created ${output}")
endif()
bootstrap(0 first)
expect_checks(first fresh none)
if(NOT first_exe MATCHES "^${output}/[a-z0-9-]+-[^/]+/[0-9a-f]+/bin/${exe_name}$")
  message(FATAL_ERROR "Unexpected executable location: ${first_exe}")
endif()
expect_runs("${first_exe}")
get_filename_component(first_bin "${first_exe}" DIRECTORY)
get_filename_component(first_key_dir "${first_bin}" DIRECTORY)
get_filename_component(variant_dir "${first_key_dir}" DIRECTORY)
file(READ "${first_bin}/manifest.json" manifest)
string(JSON recorded_root GET "${manifest}" root)
string(JSON recorded_dependency_root GET "${manifest}" dependencyRoot)
string(JSON recorded_inputs LENGTH "${manifest}" inputs)
string(JSON recorded_pointer GET "${manifest}" pointerSize)
if(NOT recorded_root STREQUAL copy OR NOT recorded_dependency_root STREQUAL JH_HAL_SOURCE
    OR recorded_inputs LESS 10 OR NOT recorded_pointer MATCHES "^(4|8)$")
  message(FATAL_ERROR "The manifest does not record the build: ${manifest}")
endif()
if(EXISTS "${first_key_dir}/work.inprogress" OR EXISTS "${first_key_dir}/work")
  message(FATAL_ERROR "The in-progress marker or the work tree survived a successful build")
endif()
file(SHA256 "${first_exe}" first_sha)
file(GLOB records "${variant_dir}/checks/*.cmake")
list(LENGTH records record_count)
if(NOT record_count EQUAL 1)
  message(FATAL_ERROR "The fresh configure did not record its platform checks once: ${records}")
endif()
file(READ "${records}" record_text)
if(NOT record_text MATCHES "\n# packages [0-9a-f]+\nset\\([A-Za-z_]" OR record_text MATCHES "\nset\\(JH_BOOTSTRAP_PROBE ")
  message(FATAL_ERROR "The record of the platform checks has no packages or checks, or keeps a check read before it runs:\n${record_text}")
endif()
# Results of earlier keys for case 4, older than the rebuild of case 3: a
# published one, an interrupted build, one another process holds, and a
# directory that is not a key.
set(stale_key "${variant_dir}/000000000000000000000001")
set(interrupted_key "${variant_dir}/000000000000000000000002")
set(held_key "${variant_dir}/000000000000000000000003")
set(not_a_key "${variant_dir}/notes")
foreach(dir IN ITEMS "${stale_key}" "${held_key}")
  file(WRITE "${dir}/bin/manifest.json" "{}\n")
  file(WRITE "${dir}/bin/${exe_name}" "stale\n")
endforeach()
file(WRITE "${interrupted_key}/work.inprogress" "stale\n")
file(WRITE "${interrupted_key}/work/junk.txt" "stale\n")
file(WRITE "${not_a_key}/keep.txt" "keep\n")

# 2. Unchanged inputs reuse the published executable without touching it.
file(TIMESTAMP "${first_exe}" before "%s")
file(READ "${first_bin}/manifest.json" manifest_before)
bootstrap(0 second)
file(TIMESTAMP "${first_exe}" after "%s")
file(READ "${first_bin}/manifest.json" manifest_after)
if(NOT second_exe STREQUAL first_exe OR NOT before STREQUAL after OR NOT manifest_before STREQUAL manifest_after
    OR second_output MATCHES "Building jh")
  message(FATAL_ERROR "A reusable executable was rebuilt or replaced: ${second_output}")
endif()
bootstrap(0 verify_ready -DJH_VERIFY_ONLY=ON)
if(NOT verify_ready_exe STREQUAL first_exe OR verify_ready_output MATCHES "Building jh")
  message(FATAL_ERROR "verify-only did not return the ready executable: ${verify_ready_output}")
endif()
# Another build configuration is another key, but the same sources: configure
# with another CMake or PATH than the preparation still finds the tool. It
# selects no compiler either, so a generator whose compiler is missing (Ninja
# outside a developer shell on Windows) does not stop it.
bootstrap(0 verify_other -DJH_VERIFY_ONLY=ON -DJH_BUILD_TYPE=Debug -DJH_GENERATOR=Ninja)
if(NOT verify_other_exe STREQUAL first_exe OR verify_other_output MATCHES "Building jh")
  message(FATAL_ERROR "verify-only did not match the sources of the ready executable: ${verify_other_output}")
endif()
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
  find_program(git_program NAMES git REQUIRED)
  set(verify_path "${JH_WORK}/git only")
  file(MAKE_DIRECTORY "${verify_path}")
  file(CREATE_LINK "${git_program}" "${verify_path}/git" SYMBOLIC)
  set(bootstrap_environment "PATH=${verify_path}")
  bootstrap(0 verify_no_compiler -DJH_VERIFY_ONLY=ON)
  unset(bootstrap_environment)
  if(NOT verify_no_compiler_exe STREQUAL first_exe OR verify_no_compiler_output MATCHES "Building jh")
    message(FATAL_ERROR "verify-only did not find the ready executable without a compiler: ${verify_no_compiler_output}")
  endif()
endif()

# 3. A damaged executable and an interrupted work tree are rebuilt cleanly,
# with the recorded platform checks: the executable is the one the fresh
# configure gave.
file(APPEND "${first_exe}" "x")
file(WRITE "${first_key_dir}/work.inprogress" "stale\n")
file(WRITE "${first_key_dir}/work/junk.txt" "stale\n")
verify_fails(verify_damaged "is incomplete or damaged")
bootstrap(0 third)
expect_checks(third recorded none)
file(SHA256 "${first_exe}" third_sha)
if(NOT third_exe STREQUAL first_exe OR NOT third_sha STREQUAL first_sha OR EXISTS "${first_key_dir}/work/junk.txt"
    OR NOT third_output MATCHES "Building jh")
  message(FATAL_ERROR "The damaged executable was not rebuilt from a clean tree: ${third_output}")
endif()
expect_runs("${third_exe}")

# 4. A changed source is a new key; the earlier result stays untouched. With
# two results kept, the build keeps the newest earlier one and deletes older
# keys, except one whose lock another process holds. The change is a comment
# and the record of the first configure serves the new key, so the executable
# is the first one again. On Linux the build uses the managed ccache, here a
# launcher that logs its environment, without the inherited CCACHE_* settings.
file(APPEND "${copy}/tools/jh/src/main.c" "\n// bootstrap check: changed input\n")
set(cache_expected none)
cmake_host_system_information(RESULT machine QUERY OS_PLATFORM)
set(ccache_host "")
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" AND machine STREQUAL "x86_64")
  set(ccache_host X86_64_LIN)
elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" AND machine MATCHES "^(aarch64|arm64)$")
  set(ccache_host AARCH64_LIN)
endif()
file(STRINGS "${copy}/third_party/jhbase_version.conf" jhbase_rel REGEX "^JHBASE_DIR=")
string(REGEX REPLACE "^JHBASE_DIR=" "" jhbase_rel "${jhbase_rel}")
if(NOT ccache_host STREQUAL "")
  file(STRINGS "${JH_HAL_SOURCE}/${jhbase_rel}/third_party/ccache_version.conf" pin_lines REGEX "^CCACHE_[A-Z0-9_]+=")
  foreach(line IN LISTS pin_lines)
    string(REGEX MATCH "^([A-Z0-9_]+)=(.*)$" ignored "${line}")
    set("pin_${CMAKE_MATCH_1}" "${CMAKE_MATCH_2}")
  endforeach()
  set(asset "${pin_CCACHE_ASSET_${ccache_host}}")
  string(REGEX REPLACE "\\.tar\\.gz$" "" stem "${asset}")
  set(launcher_log "${JH_WORK}/ccache calls.txt")
  file(WRITE "${JH_WORK}/tools/ccache/${stem}/ccache"
    "#!/bin/sh\nprintf '%s|%s|%s\\n' \"$CCACHE_CONFIGPATH\" \"$CCACHE_DIR\" \"$CCACHE_DISABLE\" >> '${launcher_log}'\nexec \"$@\"\n")
  file(CHMOD "${JH_WORK}/tools/ccache/${stem}/ccache" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  file(WRITE "${JH_WORK}/tools/ccache/.jhbase-component"
    "ccache|${pin_CCACHE_RELEASE_BASE}/v${pin_CCACHE_VERSION}/${asset}|${pin_CCACHE_SHA256_${ccache_host}}\n")
  set(bootstrap_environment "JHBASE_TOOLS_ROOT=${JH_WORK}/tools" "JH_COMPILER_CACHE_DIR=${JH_WORK}/compiler cache"
    CCACHE_DISABLE=1 "CCACHE_CONFIGPATH=${JH_WORK}/inherited.conf")
  set(cache_expected "ccache ${pin_CCACHE_VERSION}")
endif()
verify_fails(verify_stale "jh is not prepared for this checkout and host")
file(LOCK "${held_key}/lock" GUARD PROCESS RESULT_VARIABLE held)
if(NOT held EQUAL 0)
  message(FATAL_ERROR "Cannot lock ${held_key}: ${held}")
endif()
bootstrap(0 fourth -DJH_KEPT_RESULTS=2)
unset(bootstrap_environment)
file(LOCK "${held_key}/lock" RELEASE)
expect_checks(fourth recorded "${cache_expected}")
get_filename_component(fourth_bin "${fourth_exe}" DIRECTORY)
get_filename_component(fourth_key_dir "${fourth_bin}" DIRECTORY)
file(SHA256 "${first_exe}" first_sha_again)
if(fourth_key_dir STREQUAL first_key_dir OR NOT first_sha_again STREQUAL first_sha)
  message(FATAL_ERROR "A changed input did not produce a new key, or replaced the old result")
endif()
expect_runs("${fourth_exe}")
file(SHA256 "${fourth_exe}" fourth_sha)
if(NOT fourth_sha STREQUAL first_sha)
  message(FATAL_ERROR "The build with the recorded platform checks differs from the fresh configure's")
endif()
if(EXISTS "${fourth_key_dir}/work" OR EXISTS "${stale_key}" OR EXISTS "${interrupted_key}"
    OR NOT EXISTS "${held_key}/bin/manifest.json" OR NOT EXISTS "${not_a_key}/keep.txt"
    OR NOT EXISTS "${records}")
  file(GLOB left LIST_DIRECTORIES TRUE "${variant_dir}/*")
  message(FATAL_ERROR "The build did not keep exactly the newest results, the held key and the record: ${left}")
endif()
if(NOT ccache_host STREQUAL "")
  file(STRINGS "${launcher_log}" calls ENCODING UTF-8)
  list(REMOVE_DUPLICATES calls)
  file(READ "${fourth_key_dir}/ccache.conf" ccache_conf)
  if(NOT calls STREQUAL "${fourth_key_dir}/ccache.conf|${JH_WORK}/compiler cache|"
      OR NOT ccache_conf MATCHES "compiler_check = content\n"
      OR NOT ccache_conf MATCHES "direct_mode = false\n"
      OR NOT ccache_conf MATCHES "hash_dir = false\n")
    message(FATAL_ERROR "The managed ccache did not compile with its own settings: ${calls}\n${ccache_conf}")
  endif()

  # 4b. A record whose packages differ from those the configure finds is
  # replaced: the build repeats with fresh checks and records them anew.
  file(READ "${records}" record_text)
  string(REGEX REPLACE "\n# packages [0-9a-f]+\n" "\n# packages 0000\n" stale_record "${record_text}")
  file(WRITE "${records}" "${stale_record}")
  file(APPEND "${fourth_exe}" "x")
  bootstrap(0 repeated)
  string(REGEX REPLACE "[ \t\r\n]+" " " text "${repeated_output}")
  file(READ "${records}" repeated_record)
  file(SHA256 "${fourth_exe}" repeated_sha)
  if(NOT text MATCHES "platform checks: recorded, compiler cache: none"
      OR NOT text MATCHES "The build with the recorded platform checks found other packages; repeating it with fresh checks"
      OR NOT repeated_record STREQUAL record_text OR NOT repeated_sha STREQUAL first_sha
      OR NOT EXISTS "${fourth_key_dir}/configure.recorded-checks.log")
    message(FATAL_ERROR "A record with other packages was not replaced by fresh checks:\n${repeated_output}")
  endif()
endif()

# 4c. Linux: only a tool built with libdbus reaches BlueZ, so the libdbus
# pkg-config offers is part of the key. Without it the host gets another tool,
# which says what is missing, and with it again the earlier one.
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
  find_program(pkg_config_program NAMES pkg-config pkgconf)
  set(dbus_missing 1)
  if(pkg_config_program)
    execute_process(COMMAND "${pkg_config_program}" --exists dbus-1 RESULT_VARIABLE dbus_missing)
  endif()
  if(dbus_missing EQUAL 0)
    set(no_dbus "${JH_WORK}/no dbus")
    file(WRITE "${no_dbus}/pkg-config"
      "#!/bin/sh\ncase \" $* \" in *\" dbus-1 \"*) exit 1 ;; esac\nexec '${pkg_config_program}' \"$@\"\n")
    file(CHMOD "${no_dbus}/pkg-config" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
    set(bootstrap_environment "PATH=${no_dbus}:$ENV{PATH}")
    bootstrap(0 without_dbus)
    unset(bootstrap_environment)
    if(without_dbus_exe STREQUAL fourth_exe OR NOT without_dbus_output MATCHES "Building jh")
      message(FATAL_ERROR "A host without libdbus reused the tool built with it: ${without_dbus_output}")
    endif()
    # Resolve a synthetic assembly before opening the link. Even a build
    # with libdbus must never reach the system bus in this test.
    set(ble_root "${JH_WORK}/ble root")
    file(COPY "${JH_HAL_SOURCE}/config" "${JH_HAL_SOURCE}/boards" DESTINATION "${ble_root}")
    file(WRITE "${ble_root}/tests/hardware/bluetooth_stream/device_tree.json" [=[
      {"schemaVersion": 1, "nodes": {}, "assemblies": {"probe": {
        "target": "rp2040", "board": "picow", "clock": {"tree": "default"},
        "statusLed": {"node": "board.statusLed"}, "buses": {}, "nodes": {}
      }}}
]=])
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env DBUS_SYSTEM_BUS_ADDRESS=unix:abstract=/jh-test-no-such-bus
        "${without_dbus_exe}" fixture verify bluetooth_stream
        --root "${ble_root}" --assembly probe --runtime baremetal
      RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT code EQUAL 3 OR NOT err MATCHES "this jh was built without libdbus")
      message(FATAL_ERROR "The tool without libdbus does not say so: ${code} ${out} ${err}")
    endif()
    bootstrap(0 with_dbus)
    if(NOT with_dbus_exe STREQUAL fourth_exe OR with_dbus_output MATCHES "Building jh")
      message(FATAL_ERROR "The tool built with libdbus was not reused: ${with_dbus_output}")
    endif()
  endif()
endif()

# 5. A pin whose checkout is missing or different is refused before any build.
# The pin is an input of the key, so it comes back byte for byte: file(READ)
# and file(WRITE) would give it the host's line endings on Windows.
set(pin_file "${copy}/third_party/pcre2_version.conf")
file(COPY_FILE "${pin_file}" "${JH_WORK}/pcre2_version.conf.original")
file(READ "${pin_file}" pin)
string(REGEX REPLACE "PCRE2_REF=[0-9a-f]+" "PCRE2_REF=0123456789abcdef0123456789abcdef01234567" wrong_pin "${pin}")
file(WRITE "${pin_file}" "${wrong_pin}")
bootstrap(1 wrong_pin)
if(NOT wrong_pin_output MATCHES "Wrong revision" OR NOT wrong_pin_exe STREQUAL "")
  message(FATAL_ERROR "A wrong PCRE2 pin was not refused: ${wrong_pin_output}")
endif()
file(COPY_FILE "${JH_WORK}/pcre2_version.conf.original" "${pin_file}")
file(MAKE_DIRECTORY "${JH_WORK}/empty dependency root")
set(ENV{JH_DEPENDENCY_ROOT} "${JH_WORK}/empty dependency root")
execute_process(COMMAND "${CMAKE_COMMAND}" "-DJH_ROOT=${copy}" "-DJH_OUTPUT_ROOT=${output}"
    -P "${copy}/scripts/jh_bootstrap.cmake"
  RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err)
unset(ENV{JH_DEPENDENCY_ROOT})
if(code EQUAL 0 OR NOT "${out}${err}" MATCHES "jhbase is missing")
  message(FATAL_ERROR "Missing managed checkouts were not reported: ${out}${err}")
endif()

# 5b. A dependency root without its .build, as the hook's checkout after the
# directory was removed: the bootstrap fetches the pinned installer sources
# there before it reuses or builds the tool. Git may use only local
# transports here, so the fetch fails rather than the reuse succeeding.
find_program(git_program NAMES git REQUIRED)
set(deps "${JH_WORK}/dependency root")
file(READ "${copy}/config/tooling/managed_components.json" catalog)
string(JSON utf8proc_rel GET "${catalog}" jhbasePins utf8proc directory)
file(STRINGS "${copy}/third_party/pcre2_version.conf" pcre2_rel REGEX "^PCRE2_DIR=")
string(REGEX REPLACE "^PCRE2_DIR=" "" pcre2_rel "${pcre2_rel}")
file(STRINGS "${copy}/third_party/bearssl_version.conf" bearssl_rel REGEX "^BEARSSL_DIR=")
string(REGEX REPLACE "^BEARSSL_DIR=" "" bearssl_rel "${bearssl_rel}")
foreach(relative IN ITEMS "${jhbase_rel}" "${utf8proc_rel}" "${pcre2_rel}" "${bearssl_rel}")
  set(source "${JH_HAL_SOURCE}/${relative}")
  set(target "${deps}/${relative}")
  execute_process(COMMAND "${git_program}" -C "${source}" rev-parse HEAD
    OUTPUT_VARIABLE revision OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
  execute_process(COMMAND "${git_program}" -C "${source}" remote get-url origin
    OUTPUT_VARIABLE origin OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
  execute_process(COMMAND "${git_program}" clone -q --shared --no-checkout "${source}" "${target}"
    COMMAND_ERROR_IS_FATAL ANY)
  # The pinned bytes, whatever line endings the user's Git configuration asks for.
  file(WRITE "${target}/.git/info/attributes" "* -text -eol -filter -ident -working-tree-encoding\n")
  execute_process(COMMAND "${git_program}" -C "${target}" remote set-url origin "${origin}"
    COMMAND_ERROR_IS_FATAL ANY)
  execute_process(COMMAND "${git_program}" -C "${target}" checkout -q --detach "${revision}"
    COMMAND_ERROR_IS_FATAL ANY)
endforeach()
set(bootstrap_environment "JH_DEPENDENCY_ROOT=${deps}" GIT_ALLOW_PROTOCOL=file)
bootstrap(1 offline)
unset(bootstrap_environment)
if(offline_output MATCHES "Building jh" OR NOT EXISTS "${deps}/.build/installer-sources/locks"
    OR EXISTS "${copy}/.build/installer-sources")
  message(FATAL_ERROR "The bootstrap did not fetch the missing installer sources into the dependency root:\n${offline_output}")
endif()
file(REMOVE_RECURSE "${deps}")

# 6. The launcher of this host runs the tool through the same bootstrap, and
# JH_OUTPUT_ROOT in the environment (the hook's snapshot) reuses the result
# published above instead of building below the tree's own .build. The Git
# environment the hook exports for its snapshot names another repository;
# the checkouts are still verified as their own.
execute_process(COMMAND "${git_program}" init -q "${JH_WORK}/other repo" RESULT_VARIABLE code)
if(NOT code EQUAL 0)
  message(FATAL_ERROR "git init failed: ${code}")
endif()
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
  # Windows PowerShell 5.1, as the root VS Code tasks run the launcher.
  find_program(powershell NAMES powershell pwsh REQUIRED)
  set(launcher "${powershell}" -NoProfile -ExecutionPolicy Bypass -File "${copy}/scripts/jh.ps1")
else()
  set(launcher "${copy}/scripts/jh")
endif()
# The launcher must run the bootstrap with the CMake of this test: the CMake
# version is part of the key, so another cmake in PATH would build anew. Its
# result file must not stay in the temporary directory.
set(launcher_tmp "${JH_WORK}/launcher tmp")
file(MAKE_DIRECTORY "${launcher_tmp}")
set(launcher_environment "JH_DEPENDENCY_ROOT=${JH_HAL_SOURCE}" "JH_OUTPUT_ROOT=${output}" --unset=JH_JHBASE_DIR
  "JH_BOOTSTRAP_CMAKE=${CMAKE_COMMAND}" "TMPDIR=${launcher_tmp}"
  "GIT_DIR=${JH_WORK}/other repo/.git" "GIT_WORK_TREE=${JH_WORK}/other repo")
execute_process(COMMAND "${CMAKE_COMMAND}" -E env ${launcher_environment}
    ${launcher} --version --json
  RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT code EQUAL 0 OR NOT out MATCHES "^{\"formatVersion\":1,\"command\":\"version\",\"status\":\"HAL_OK\"")
  message(FATAL_ERROR "The launcher did not run jh with a clean stdout: ${code}\n${out}\n${err}")
endif()
if(err MATCHES "Building jh" OR EXISTS "${copy}/.build/host-tools")
  message(FATAL_ERROR "The launcher did not reuse the build below JH_OUTPUT_ROOT: ${err}")
endif()
# Command words and options reach jh unchanged; the exported tree has no
# type catalogue, so the generator reports the missing directory itself.
execute_process(COMMAND "${CMAKE_COMMAND}" -E env ${launcher_environment}
    ${launcher} generate device-defaults --root "${copy}" --check --json
  RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT code EQUAL 3 OR NOT out MATCHES "\"command\":\"generate.device-defaults\",\"status\":\"HAL_ENOENT\"")
  message(FATAL_ERROR "The launcher changed the command words: ${code}\n${out}\n${err}")
endif()
file(GLOB left "${launcher_tmp}/*")
if(left)
  message(FATAL_ERROR "The launcher left files in its temporary directory: ${left}")
endif()
# The tool's stdout preserves the NUL-separated names of `repository files`,
# which a PowerShell pipeline
# would decode and re-encode as text. Without the hook's Git environment, which
# would point Git at the other repository.
include("${CMAKE_CURRENT_LIST_DIR}/repository_fixture.cmake")
jh_repository_fixture("${git_program}" "${JH_WORK}/repository ż" "${JH_WORK}/git.raw")
execute_process(COMMAND "${CMAKE_COMMAND}" -E env "JH_DEPENDENCY_ROOT=${JH_HAL_SOURCE}" "JH_OUTPUT_ROOT=${output}"
    --unset=JH_JHBASE_DIR "JH_BOOTSTRAP_CMAKE=${CMAKE_COMMAND}"
    ${launcher} repository files --root "${JH_WORK}/repository ż" --git "${git_program}"
  RESULT_VARIABLE code OUTPUT_FILE "${JH_WORK}/launcher.raw" ERROR_VARIABLE err)
if(NOT code EQUAL 0)
  message(FATAL_ERROR "The launcher did not list the repository: ${code}\n${err}")
endif()
jh_expect_listing("${JH_WORK}/git.raw" "${JH_WORK}/launcher.raw" "The launcher changed the bytes of the tool's stdout")
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
  # The editor entries bootstrap with the CMake saved by runmefirst.ps1,
  # which is often not the one that prepared jh. A wrapper that changes the
  # build type gives the same change of key.
  file(TO_NATIVE_PATH "${CMAKE_COMMAND}" native_cmake)
  set(saved_cmake "${JH_WORK}/saved-cmake.cmd")
  file(WRITE "${saved_cmake}" "@\"${native_cmake}\" -DJH_BUILD_TYPE=Debug %*\r\n@exit /b %ERRORLEVEL%\r\n")
  set(host_environment "${JH_WORK}/host-environment.json")
  file(WRITE "${host_environment}" "{\"tools\":{\"cmake\":\"${saved_cmake}\"}}\n")
  execute_process(COMMAND "${CMAKE_COMMAND}" -E env "JH_DEPENDENCY_ROOT=${JH_HAL_SOURCE}"
      "JH_OUTPUT_ROOT=${output}" --unset=JH_JHBASE_DIR --unset=JH_BOOTSTRAP_CMAKE
      "JH_WINDOWS_HOST_ENVIRONMENT=${host_environment}"
      ${launcher} -ManagedEnvironment --version --json
    RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT code EQUAL 0 OR NOT out MATCHES "^{\"formatVersion\":1,\"command\":\"version\",\"status\":\"HAL_OK\""
     OR err MATCHES "Building jh")
    message(FATAL_ERROR "The editor entry did not reuse the prepared jh: ${code}\n${out}\n${err}")
  endif()
endif()

# 7. Windows: a CMake without the generator of the installed Visual Studio
# builds in the developer environment of that installation. Taking it keeps a
# non-ASCII directory of PATH and TEMP (a user profile) whatever the console
# code page, and selects the compiler of each process architecture.
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
  set(vswhere "$ENV{ProgramFiles\(x86\)}/Microsoft Visual Studio/Installer/vswhere.exe")
  execute_process(COMMAND "${vswhere}" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64
      -property installationPath
    RESULT_VARIABLE code OUTPUT_VARIABLE vs_path OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(NOT code EQUAL 0 OR vs_path STREQUAL "")
    message(FATAL_ERROR "No Visual Studio with the MSVC x64/x86 toolset: ${code}")
  endif()
  include("${copy}/scripts/jh_msvc_environment.cmake")
  set(profile "${JH_WORK}/profile ż")
  file(MAKE_DIRECTORY "${profile}")
  file(TO_NATIVE_PATH "${profile}" profile)
  foreach(arch x64 x86)
    set(ENV{PATH} "${profile};$ENV{PATH}")
    set(ENV{TEMP} "${profile}")
    jh_enter_msvc_environment("${vs_path}" ${arch})
    string(FIND "$ENV{PATH}" "${profile}" at)
    if(at EQUAL -1 OR NOT "$ENV{TEMP}" STREQUAL profile)
      message(FATAL_ERROR "The ${arch} developer environment lost ${profile}: TEMP=$ENV{TEMP}")
    endif()
    find_program(cl_${arch} NAMES cl NO_CACHE)
    execute_process(COMMAND "${cl_${arch}}" RESULT_VARIABLE code OUTPUT_QUIET ERROR_VARIABLE banner)
    if(NOT banner MATCHES "Version [0-9.]+ for ${arch}")
      message(FATAL_ERROR "The ${arch} developer environment runs another cl.exe: ${cl_${arch}}\n${banner}")
    endif()
  endforeach()
  # Redirected input belongs to the tool started after the bootstrap, e.g.
  # an answer piped to jh-vscode select-board --interactive.
  file(WRITE "${JH_WORK}/stdin answer.txt" "rp2040:picow\n")
  file(WRITE "${JH_WORK}/stdin_probe.cmake" [=[
include("${MODULE}")
jh_enter_msvc_environment("${VS_PATH}" x64)
execute_process(COMMAND findstr.exe "^" OUTPUT_VARIABLE rest)
message("remaining input: ${rest}")
]=])
  execute_process(COMMAND "${CMAKE_COMMAND}"
      "-DMODULE=${copy}/scripts/jh_msvc_environment.cmake" "-DVS_PATH=${vs_path}"
      -P "${JH_WORK}/stdin_probe.cmake"
    INPUT_FILE "${JH_WORK}/stdin answer.txt"
    RESULT_VARIABLE code OUTPUT_QUIET ERROR_VARIABLE probe)
  if(NOT code EQUAL 0 OR NOT probe MATCHES "remaining input: rp2040:picow")
    message(FATAL_ERROR "The developer environment drained the caller's input: ${code}\n${probe}")
  endif()
endif()
message(STATUS "jh bootstrap: PASS")
