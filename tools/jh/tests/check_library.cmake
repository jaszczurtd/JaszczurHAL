cmake_minimum_required(VERSION 3.22)
# The library commands of jh: target list and facts against the tracked
# board registry (read here with string(JSON), independent of jh), the build
# directory key of a device tree library, the selection and output errors of
# library build that stop before any process or write, library install
# without CMake install rules and library inspect of a package fixture,
# Credentials setup and builds with a fixture recipe and dummy compilers, and
# the library profiles of jh ide library with fixture library projects;
# JH_COMPONENT_STUB stands in for the component manager. Building real
# libraries needs the SDKs: the library-* stages of the gate.
if(NOT EXISTS "${JH}" OR NOT IS_DIRECTORY "${JH_HAL_SOURCE}/boards" OR
   NOT EXISTS "${JH_COMPONENT_STUB}")
  message(FATAL_ERROR "jh_library needs JH, JH_HAL_SOURCE and JH_COMPONENT_STUB")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/cli_helpers.cmake")
# contains() for messages that name paths: jh writes \ on Windows.
function(contains_path text fragment what)
  slashed(text "${text}")
  slashed(fragment "${fragment}")
  contains("${text}" "${fragment}" "${what}")
endfunction()
file(REMOVE_RECURSE "${JH_WORK}")
file(MAKE_DIRECTORY "${JH_WORK}/cwd")
# The checkout the runners named with cd .. && pwd: no . or .. segments.
get_filename_component(root "${JH_HAL_SOURCE}" ABSOLUTE)

# The registry facts the library runners read, from the target descriptors.
file(GLOB descriptors LIST_DIRECTORIES false "${root}/boards/targets/*.json")
list(SORT descriptors)
set(expected_list "")
set(ids "")
foreach(descriptor IN LISTS descriptors)
  file(READ "${descriptor}" json)
  string(JSON id GET "${json}" id)
  string(JSON provider GET "${json}" build provider)
  string(JSON state GET "${json}" status)
  string(JSON board GET "${json}" defaultBoard)
  string(JSON isa GET "${json}" architecture isa)
  list(APPEND ids "${id}")
  if(provider MATCHES "^(pico-sdk|jh-stm32-baremetal|esp-idf)$")
    string(APPEND expected_list "${id} ${provider} ${state}\n")
  endif()
  set(features "")
  string(JSON count ERROR_VARIABLE missing LENGTH "${json}" supportedFeatures)
  if(NOT missing AND count GREATER 0)
    math(EXPR last "${count} - 1")
    foreach(index RANGE ${last})
      string(JSON feature GET "${json}" supportedFeatures ${index})
      string(REGEX REPLACE "=1$" "" feature "${feature}")
      list(APPEND features "${feature}")
    endforeach()
  endif()
  string(REPLACE ";" " " features "${features}")
  invoke(0 target facts --root "${root}" --target "${id}")
  set(expected "provider=${provider}\ndefaultBoard=${board}\nisa=${isa}\nstatus=${state}\nsupportedFeatures=${features}\n")
  if(NOT stdout STREQUAL expected)
    message(FATAL_ERROR "target facts ${id}:\n${stdout}\nexpected:\n${expected}")
  endif()
  invoke(0 target facts --root "${root}" --target "${id}" --json)
  status(HAL_OK)
  string(JSON value GET "${stdout}" provider)
  if(NOT value STREQUAL provider)
    message(FATAL_ERROR "target facts --json ${id}: provider ${value}")
  endif()
endforeach()
list(SORT ids)
string(REPLACE ";" ", " known "${ids}")
invoke(0 target list --root "${root}")
if(NOT stdout STREQUAL expected_list)
  message(FATAL_ERROR "target list:\n${stdout}\nexpected:\n${expected_list}")
endif()
lacks("${stdout}" "mock" "target list without the host provider")
invoke(2 target facts --root "${root}" --target nope)
contains("${stderr}" "unknown target 'nope'; known targets: ${known}" "unknown target")
invoke(2 target facts --root "${root}" --target=)
contains("${stderr}" "unknown target ''; known targets: " "empty target")
invoke(2 target facts --root "${root}")
contains("${stderr}" "target facts requires --target" "missing target")

# The build directory key: requests in any order give one key; the
# directory names one resolved path, also through . and .. and a trailing
# separator; every request and the assembly change it.
set(config "${JH_WORK}/configs/a b ż")
file(MAKE_DIRECTORY "${config}/inner")
invoke(0 library key --config-dir "${config}" --request=variant= --request=all=1 --request=freertos=1)
set(base "${stdout}")
if(NOT base MATCHES "^auto/[0-9a-f]+\n$")
  message(FATAL_ERROR "library key format: ${base}")
endif()
string(LENGTH "${base}" length)
if(NOT length EQUAL 22)
  message(FATAL_ERROR "library key length: ${base}")
endif()
invoke(0 library key --config-dir "${config}/inner/.." --request=freertos=1 --request=variant= --request=all=1)
if(NOT stdout STREQUAL base)
  message(FATAL_ERROR "library key of an alias: ${stdout} vs ${base}")
endif()
invoke(0 library key --config-dir "${config}/" --request=all=1 --request=freertos=1 --request=variant=)
if(NOT stdout STREQUAL base)
  message(FATAL_ERROR "library key with a trailing separator: ${stdout} vs ${base}")
endif()
file(RELATIVE_PATH relative "${JH_WORK}/cwd" "${config}")
invoke(0 library key --config-dir "${relative}" --request=variant= --request=all=1 --request=freertos=1)
if(NOT stdout STREQUAL base)
  message(FATAL_ERROR "library key of a relative directory: ${stdout} vs ${base}")
endif()
foreach(change "--request=variant=X;--request=all=1;--request=freertos=1"
               "--request=variant=;--request=all=0;--request=freertos=1"
               "--request=variant=;--request=all=1;--request=freertos=1;--request=HAL_ENABLE_CRC=1")
  invoke(0 library key --config-dir "${config}" ${change})
  if(stdout STREQUAL base)
    message(FATAL_ERROR "library key ignores a request: ${change}")
  endif()
endforeach()
invoke(0 library key --config-dir "${config}" --assembly picow --request=variant= --request=all=1 --request=freertos=1)
if(NOT stdout MATCHES "^picow/[0-9a-f]+\n$" OR stdout STREQUAL base)
  message(FATAL_ERROR "library key of an assembly: ${stdout}")
endif()
if(NOT CMAKE_HOST_WIN32)
  # Frozen compatibility values for the root directory from the former runner.
  invoke(0 library key --config-dir / --request=variant=)
  if(NOT stdout STREQUAL "auto/6323f4961fe826fe\n")
    message(FATAL_ERROR "library key of /: ${stdout}")
  endif()
  invoke(0 library key --config-dir / --assembly picow --request=variant= --request=freertos=1 --request=all=1)
  if(NOT stdout STREQUAL "picow/c696efb8e941046f\n")
    message(FATAL_ERROR "library key of / with picow: ${stdout}")
  endif()
endif()
invoke(0 library key --config-dir "${config}" --json)
status(HAL_OK)
invoke(2 library key)
contains("${stderr}" "library key requires --config-dir" "missing config dir")

# Errors library build reports before it starts a process or writes.
set(fixture "${root}/tests/fixtures/device_tree/hal/library")
invoke(2 library build --root "${root}")
contains("${stderr}" "library build requires --target" "missing target")
invoke(1 library build --root "${root}" --target nope)
contains("${stderr}" "Unknown target 'nope'" "unknown target")
invoke(1 library build --root "${root}" --target mock)
contains("${stderr}" "Target 'mock' (provider 'host') has no linkable-library runner" "host target")
invoke(2 library build --root "${root}" --target rp2040 --board picow --project-config "${fixture}")
contains_path("${stderr}" "[JH-HW-BOARD] ${fixture}/device_tree.json selects the board" "board with a device tree")
invoke(2 library build --root "${root}" --target stm32g474 --assembly x)
contains("${stderr}" "[JH-HW-ASSEMBLY] --assembly and --variant need -p DIR with device_tree.json" "assembly without a device tree")
invoke(2 library build --root "${root}" --target rp2040 --variant X)
contains("${stderr}" "[JH-HW-ASSEMBLY]" "variant without a device tree")
# Reject an invalid Pico output before looking for its build tools.
if(CMAKE_HOST_WIN32)
  set(saved_path "$ENV{PATH}")
  set(ENV{PATH} "${JH_WORK}/cwd")
endif()
invoke(1 library build --root "${root}" --target rp2040 --output "${root}/tests/outside")
contains_path("${stderr}" "Build output must be inside ${root}/.build" "output outside .build")
if(CMAKE_HOST_WIN32)
  set(ENV{PATH} "${saved_path}")
endif()
invoke(1 library build --root "${root}" --target stm32g474 --output ../outside)
contains_path("${stderr}" "Build output must be inside ${root}/.build" "relative output outside .build")
# A relative output resolves below the checkout: inside .build it passes, so
# the STM32 build stops later at its missing toolchain file; elsewhere it
# fails first.
invoke(1 library build --root "${root}" --target stm32g474 --output .build/custom/test
  "--toolchain=${JH_WORK}/missing toolchain.cmake")
contains_path("${stderr}" "Toolchain file not found: ${JH_WORK}/missing toolchain.cmake" "accepted output")
invoke(1 library build --root "${root}" --target stm32g474 --output build_legacy
  "--toolchain=${JH_WORK}/missing toolchain.cmake")
contains_path("${stderr}" "Build output must be inside ${root}/.build" "output outside .build")
invoke(1 library build --root "${root}" --target rp2040 --define HAL_ENABLE_WIFI=0)
contains("${stderr}" "[JH-CFG-VALUE] HAL_ENABLE_WIFI=0 is unsupported; use a standalone bare symbol or an explicit value of 1" "define value")
invoke(1 library build --root "${root}" --target stm32g474 "--define=$<1:HAL_ENABLE_CRC>")
contains("${stderr}" "generator expressions are not accepted" "generator expression")
invoke(1 library build --root "${root}" --target rp2040 --example ../x)
contains("${stderr}" "Example must be a directory name under examples/: ../x" "example name")
invoke(1 library build --root "${root}" --target rp2040 --example 01_core_runtime --library-only)
contains("${stderr}" "--library-only cannot be combined with --example" "example with library-only")
invoke(1 library build --root "${root}" --target rp2040 --picotool-build-dir "${root}/tests/picotool")
contains_path("${stderr}" "picotool build output must be inside ${root}/.build" "picotool output")

# The library launchers under scripts/ check the target's provider with jh
# target facts and start jh library build with the options their runner reads:
# the last value of an option wins, a repeated flag counts once, -D values keep
# their order and spaces, and options the runner ignores stay out. A stub jh
# records that command line instead of building.
if(NOT CMAKE_HOST_WIN32)
  set(launch_record "${JH_WORK}/launch argv.txt")
  set(launch_stub "${JH_WORK}/bin/jh launch stub")
  set(launch_out "${JH_WORK}/launch out ż")
  file(WRITE "${launch_stub}" [=[#!/bin/sh
if [ "$1" = library ]; then
  printf '%s\n' "$@" > "$JH_TEST_LAUNCH_RECORD"
  exit 0
fi
exec "$JH_TEST_LAUNCH_JH" "$@"
]=])
  file(CHMOD "${launch_stub}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  set(saved_executable "$ENV{JH_EXECUTABLE}")
  set(saved_executable_root "$ENV{JH_EXECUTABLE_ROOT}")
  set(ENV{JH_EXECUTABLE} "${launch_stub}")
  unset(ENV{JH_EXECUTABLE_ROOT})
  set(ENV{JH_TEST_LAUNCH_JH} "${JH}")
  set(ENV{JH_TEST_LAUNCH_RECORD} "${launch_record}")
  # launch(<script> <exit code> <target> <list of library build options>
  # <launcher arguments>...)
  function(launch script expected_code target expected)
    file(REMOVE "${launch_record}")
    execute_process(COMMAND "${root}/scripts/${script}" ${ARGN}
      WORKING_DIRECTORY "${JH_WORK}/cwd" RESULT_VARIABLE code
      OUTPUT_VARIABLE out ERROR_VARIABLE err ENCODING UTF-8)
    if(NOT code STREQUAL "${expected_code}")
      message(FATAL_ERROR "${script} ${ARGN}: expected exit ${expected_code}, got ${code}\n${out}\n${err}")
    endif()
    set(stderr "${err}" PARENT_SCOPE)
    if(NOT expected_code EQUAL 0)
      if(EXISTS "${launch_record}")
        message(FATAL_ERROR "${script} ${ARGN} started jh library build")
      endif()
      return()
    endif()
    set(wanted "library\nbuild\n--root\n${root}\n--target=${target}\n")
    foreach(option IN LISTS expected)
      string(APPEND wanted "${option}\n")
    endforeach()
    file(READ "${launch_record}" actual)
    if(NOT actual STREQUAL wanted)
      message(FATAL_ERROR "${script} ${ARGN} started:\n${actual}\nexpected:\n${wanted}")
    endif()
  endfunction()
  launch(build_link_library.sh 0 rp2040
    "--board=pico;--output=${launch_out};--jobs=3;--library-only;--define=HAL_TEST_TEXT=two words;--define=HAL_ENABLE_CRC"
    --target=rp2040 --board picow -D "HAL_TEST_TEXT=two words" --output "${launch_out}"
    --jobs 3 --library-only --library-only -D HAL_ENABLE_CRC --board pico)
  # ESP-IDF chooses its own jobs and always links the probe.
  launch(build_link_library.sh 0 esp32s3
    "--board=waveshare-esp32-s3-zero;--output=${launch_out};--all-features;--define=HAL_TEST_TEXT=a b"
    --target esp32s3 --board waveshare-esp32-s3-zero --library-only --jobs 4
    -D "HAL_TEST_TEXT=a b" -o "${launch_out}" --all-features)
  launch(build_esp32_lib.sh 0 esp32s3 "--clean" -j 2 --clean)
  launch(build_stm32_lib.sh 0 stm32g474
    "--toolchain=${JH_WORK}/tool chain.cmake;--jobs=5;--library-only;--freertos"
    -j 5 --library-only -t "${JH_WORK}/tool chain.cmake" --freertos)
  launch(build_esp32_lib.sh 1 rp2040 "" --target rp2040)
  contains("${stderr}" "Target 'rp2040' is not built with ESP-IDF" "ESP-IDF launcher of an RP target")
  set(ENV{JH_EXECUTABLE} "${saved_executable}")
  set(ENV{JH_EXECUTABLE_ROOT} "${saved_executable_root}")
  unset(ENV{JH_TEST_LAUNCH_JH})
  unset(ENV{JH_TEST_LAUNCH_RECORD})
endif()

# Install needs the CMake install rules of a configured build.
file(MAKE_DIRECTORY "${JH_WORK}/not-configured")
invoke(2 library install --build-dir "${JH_WORK}/not-configured" --prefix "${JH_WORK}/prefix")
contains("${stderr}" "has no CMake install rules" "install without rules")
invoke(2 library install --prefix "${JH_WORK}/prefix")
contains("${stderr}" "library install requires --build-dir" "install without build dir")

# Inspect lists the files of a package with their SHA-256 and the identity
# its device tree record states.
set(package "${JH_WORK}/package ż")
invoke(2 library inspect --prefix "${package}")
contains("${stderr}" "is not a library package: lib/libJaszczurHAL.a is missing" "inspect without archive")
file(WRITE "${package}/lib/libJaszczurHAL.a" "!<arch>\n")
file(WRITE "${package}/include/generated/jh_board_config.h" "#pragma once\n")
file(WRITE "${package}/share/JaszczurHAL/generated/jh_hardware_config.cmake"
  "set(JH_CONFIG_SHA256 \"c0ffee\")\nset(JH_HARDWARE_SHA256 \"beef\")\nset(JH_HARDWARE_ABI \"lp64\")\n")
invoke(0 library inspect --prefix "${package}")
set(expected "kind=device-tree\nJH_CONFIG_SHA256=c0ffee\nJH_HARDWARE_SHA256=beef\nJH_HARDWARE_ABI=lp64\n")
foreach(file IN ITEMS include/generated/jh_board_config.h lib/libJaszczurHAL.a
                      share/JaszczurHAL/generated/jh_hardware_config.cmake)
  file(SHA256 "${package}/${file}" digest)
  string(APPEND expected "${digest}  ${file}\n")
endforeach()
if(NOT stdout STREQUAL expected)
  message(FATAL_ERROR "library inspect:\n${stdout}\nexpected:\n${expected}")
endif()
invoke(0 library inspect --prefix "${package}" --json)
status(HAL_OK)
string(JSON kind GET "${stdout}" kind)
string(JSON count LENGTH "${stdout}" files)
if(NOT kind STREQUAL "device-tree" OR NOT count EQUAL 3)
  message(FATAL_ERROR "library inspect --json: ${stdout}")
endif()
# Credentials setup consumes only the public template, including when the
# source directory already contains a local configuration and a build. The
# Credentials checks control every variable that selects a tool or an SDK.
foreach(variable IN ITEMS JH_PICO_SDK_DIR JH_RISCV_TOOLCHAIN_DIR
    CREDENTIALS_TOOLCHAIN_BIN RP2040_TOOLCHAIN_BIN STM32_TOOLCHAIN_BIN
    JH_HOST_ENVIRONMENT JH_WINDOWS_HOST_ENVIRONMENT JH_COMPONENT_PYTHON
    JH_TEST_COMPONENT_LOG JH_TEST_COMPONENT_EXIT)
  unset(ENV{${variable}})
endforeach()
set(template "${JH_WORK}/Credentials template")
set(installed "${JH_WORK}/Credentials installation")
foreach(path IN ITEMS .gitignore Credentials.cpp Credentials.h MacHostMapping.h
    src/Credentials.h README.md config/CredentialsData.example.h
    config/CredentialsData.test.h config/MacHostMapping.example.cpp
    config/MacHostMapping.test.cpp)
  file(WRITE "${template}/${path}" "fixture ${path}\n")
endforeach()
file(WRITE "${template}/config/CredentialsData.local.h" "private placeholder\n")
file(WRITE "${template}/build/libCredentials.a" "private archive placeholder\n")

# The template check of consumer builds runs the installation of jh in a
# scratch directory that it removes again.
set(saved_executable "$ENV{JH_EXECUTABLE}")
set(saved_executable_root "$ENV{JH_EXECUTABLE_ROOT}")
set(ENV{JH_EXECUTABLE} "${JH}")
unset(ENV{JH_EXECUTABLE_ROOT})
function(check_template expected_code)
  execute_process(COMMAND "${CMAKE_COMMAND}" "-DCREDENTIALS_TEMPLATE=${template}"
      -P "${root}/cmake/jh_check_credentials_template.cmake"
    WORKING_DIRECTORY "${JH_WORK}/cwd" RESULT_VARIABLE result
    OUTPUT_VARIABLE out ERROR_VARIABLE err ENCODING UTF-8)
  if(NOT result STREQUAL "${expected_code}")
    message(FATAL_ERROR "Credentials template check: expected exit ${expected_code}, got ${result}\n${out}\n${err}")
  endif()
  file(GLOB leftovers LIST_DIRECTORIES true "${JH_WORK}/cwd/.jh-credentials-check-*")
  if(leftovers)
    message(FATAL_ERROR "The Credentials template check left ${leftovers}")
  endif()
  set(stderr "${err}" PARENT_SCOPE)
endfunction()

# A template without a file the installation copies installs nothing, not
# even the new parents of its destination, and fails the template check.
file(RENAME "${template}/README.md" "${template}/README.hidden")
invoke(1 credentials configure --project "${JH_WORK}/new parent/a b/Credentials"
  --template "${template}" --test)
contains("${stderr}" "Expected a regular Credentials template file: " "template without README.md")
contains("${stderr}" "README.md" "template without README.md")
if(EXISTS "${JH_WORK}/new parent")
  message(FATAL_ERROR "A failed Credentials installation left its new parent directories")
endif()
check_template(1)
contains("${stderr}" "jh credentials configure cannot install" "template check without README.md")
contains("${stderr}" "README.md" "template check without README.md")
file(RENAME "${template}/README.hidden" "${template}/README.md")
check_template(0)
set(ENV{JH_EXECUTABLE} "${saved_executable}")
set(ENV{JH_EXECUTABLE_ROOT} "${saved_executable_root}")

invoke(0 credentials configure --project "${installed}" --template "${template}" --test)
file(READ "${installed}/config/CredentialsData.local.h" config)
file(READ "${installed}/config/MacHostMapping.local.cpp" mapping)
if(NOT config STREQUAL "fixture config/CredentialsData.test.h\n" OR
   NOT mapping STREQUAL "fixture config/MacHostMapping.test.cpp\n" OR
   EXISTS "${installed}/build")
  message(FATAL_ERROR "Credentials install did not use only public fixtures")
endif()
invoke(2 credentials configure --project "${installed}" --template "${template}" --test)
contains("${stderr}" "refusing to overwrite existing Credentials" "existing installation")
# Local setup only needs to write to config, even when build is unavailable.
file(WRITE "${installed}/build" "unavailable for build output\n")
file(REMOVE "${installed}/config/MacHostMapping.local.cpp")
invoke(2 credentials configure --project "${installed}" --test)
contains("${stderr}" "refusing to replace existing local configuration" "existing local seed")
if(EXISTS "${installed}/config/MacHostMapping.local.cpp")
  message(FATAL_ERROR "--test changed a partially configured installation")
endif()
invoke(0 credentials configure --project "${installed}")
file(READ "${installed}/config/CredentialsData.local.h" current)
file(READ "${installed}/config/MacHostMapping.local.cpp" mapping)
if(NOT current STREQUAL config OR NOT mapping STREQUAL "fixture config/MacHostMapping.example.cpp\n")
  message(FATAL_ERROR "Credentials configure did not preserve partially configured data")
endif()
# Configure leaves no lock or staged file in the consumer's config.
file(GLOB entries RELATIVE "${installed}/config" LIST_DIRECTORIES true "${installed}/config/*")
list(SORT entries)
set(expected CredentialsData.example.h CredentialsData.local.h CredentialsData.test.h
  MacHostMapping.example.cpp MacHostMapping.local.cpp MacHostMapping.test.cpp)
if(NOT entries STREQUAL expected)
  message(FATAL_ERROR "Credentials configure left config with: ${entries}")
endif()
file(REMOVE "${installed}/build")

# Every source is read before the first local file is created.
file(REMOVE "${installed}/config/CredentialsData.local.h"
  "${installed}/config/MacHostMapping.local.cpp")
file(RENAME "${installed}/config/MacHostMapping.example.cpp"
  "${installed}/config/MacHostMapping.example.hidden")
invoke(1 credentials configure --project "${installed}")
contains("${stderr}" "Expected a regular Credentials template file: " "configure without an example")
contains("${stderr}" "MacHostMapping.example.cpp" "configure without an example")
if(EXISTS "${installed}/config/CredentialsData.local.h")
  message(FATAL_ERROR "Credentials configure created a local file before reading every example")
endif()
file(RENAME "${installed}/config/MacHostMapping.example.hidden"
  "${installed}/config/MacHostMapping.example.cpp")
invoke(0 credentials configure --project "${installed}" --test)

# A step that cannot create a directory names that directory.
file(WRITE "${JH_WORK}/parent file" "not a directory\n")
invoke(3 credentials configure --project "${JH_WORK}/parent file/sub/Credentials"
  --template "${template}" --test)
contains_path("${stderr}" "Cannot create Credentials parent directory: ${JH_WORK}/parent file/sub"
  "Credentials parent below a file")
if(UNIX)
  set(destination "${JH_WORK}/linked destination")
  set(absent "${JH_WORK}/absent destination")
  file(CREATE_LINK "${absent}" "${destination}" SYMBOLIC)
  invoke(2 credentials configure --project "${destination}/" --template "${template}" --test)
  contains("${stderr}" "refusing to overwrite existing Credentials" "linked destination")
  if(EXISTS "${absent}" OR NOT IS_SYMLINK "${destination}")
    message(FATAL_ERROR "Credentials installed through an existing destination link")
  endif()

  file(REMOVE "${installed}/config/CredentialsData.local.h")
  file(CREATE_LINK "missing.h" "${installed}/config/CredentialsData.local.h" SYMBOLIC)
  invoke(1 credentials configure --project "${installed}")
  contains("${stderr}" "Expected a regular Credentials local file" "dangling local configuration")
  if(NOT IS_SYMLINK "${installed}/config/CredentialsData.local.h" OR
     EXISTS "${installed}/config/missing.h")
    message(FATAL_ERROR "Credentials changed a dangling local configuration link")
  endif()
  file(REMOVE "${installed}/config/CredentialsData.local.h")
  invoke(0 credentials configure --project "${installed}")

  file(REMOVE "${template}/config/CredentialsData.test.h")
  file(CREATE_LINK "${template}/config/CredentialsData.local.h"
    "${template}/config/CredentialsData.test.h" SYMBOLIC)
  invoke(1 credentials configure --project "${JH_WORK}/rejected template"
    --template "${template}" --test)
  if(EXISTS "${JH_WORK}/rejected template")
    message(FATAL_ERROR "Credentials published a template with a linked configuration file")
  endif()
endif()

# A managed-tools record works even if the chosen tools are absent from PATH.
# Dummy Windows executables exercise space and slash handling without a SDK.
# Each tool family has its own directory, so every target shows the compiler,
# platform and toolchain file of its own family.
set(tooling "${JH_WORK}/managed tools")
set(arm "${JH_WORK}/managed arm")
set(riscv "${JH_WORK}/managed riscv")
foreach(program IN ITEMS "${tooling}/cmake.exe" "${tooling}/ninja.exe"
    "${arm}/arm-none-eabi-gcc.exe" "${arm}/arm-none-eabi-g++.exe"
    "${arm}/arm-none-eabi-ar.exe" "${arm}/arm-none-eabi-ranlib.exe"
    "${riscv}/riscv32-unknown-elf-gcc.exe")
  file(WRITE "${program}" "")
endforeach()
set(state "${JH_WORK}/managed host.json")
file(WRITE "${state}" "{\"tools\":{\"cmake\":\"${tooling}/cmake.exe\",\"ninja\":\"${tooling}/ninja.exe\",\"gnu-arm\":\"${arm}/arm-none-eabi-gcc.exe\",\"riscv\":\"${riscv}/riscv32-unknown-elf-gcc.exe\"}}")
# The configure arguments of the dry-run plan on stdout, with / separators.
function(configure_arguments variable)
  json_strings(items configure)
  set(result "")
  foreach(item IN LISTS items)
    slashed(item "${item}")
    list(APPEND result "${item}")
  endforeach()
  set(${variable} "${result}" PARENT_SCOPE)
endfunction()
# Fail unless the list arguments holds item, or if one of its items starts
# with prefix; what names the check.
function(has_argument arguments item what)
  if(NOT item IN_LIST arguments)
    message(FATAL_ERROR "${what}: missing ${item} in:\n${arguments}")
  endif()
endfunction()
function(lacks_argument arguments prefix what)
  foreach(item IN LISTS arguments)
    string(FIND "${item}" "${prefix}" at)
    if(at EQUAL 0)
      message(FATAL_ERROR "${what}: unexpected ${item}")
    endif()
  endforeach()
endfunction()
foreach(target IN ITEMS rp2040 rp2350-arm rp2350-riscv stm32g474 esp32 esp32s3)
  invoke(0 library build --root "${root}" --credentials "${installed}"
    --target "${target}" --host-environment "${state}" --dry-run)
  string(JSON archive GET "${stdout}" archive)
  string(JSON cmake GET "${stdout}" configure 0)
  string(JSON source GET "${stdout}" configure 2)
  string(JSON make_program GET "${stdout}" configure 7)
  slashed(archive "${archive}")
  slashed(cmake "${cmake}")
  slashed(source "${source}")
  if(NOT archive STREQUAL "${installed}/build/${target}/libCredentials.a" OR
     NOT cmake STREQUAL "${tooling}/cmake.exe" OR
     NOT source STREQUAL "${root}/link_libraries/credentials" OR
     NOT make_program STREQUAL "-DCMAKE_MAKE_PROGRAM=${tooling}/ninja.exe" OR
     EXISTS "${installed}/build/${target}")
    message(FATAL_ERROR "Unexpected Credentials plan for ${target}: ${stdout}")
  endif()
  configure_arguments(arguments)
  file(READ "${root}/boards/targets/${target}.json" json)
  string(JSON provider GET "${json}" build provider)
  if(provider STREQUAL "pico-sdk")
    string(JSON platform GET "${json}" build platform)
    string(JSON isa GET "${json}" architecture isa)
    set(compilers "${arm}")
    if(isa STREQUAL "riscv32")
      set(compilers "${riscv}")
    endif()
    has_argument("${arguments}" "-DPICO_PLATFORM=${platform}" "Pico platform of ${target}")
    has_argument("${arguments}" "-DPICO_SDK_PATH=${root}/third_party/pico-sdk" "Pico SDK of ${target}")
    has_argument("${arguments}" "-DPICO_TOOLCHAIN_PATH=${compilers}" "Pico compiler of ${target}")
    lacks_argument("${arguments}" "-DCMAKE_TOOLCHAIN_FILE=" "Pico SDK target ${target}")
    lacks_argument("${arguments}" "-DCMAKE_C_COMPILER=" "Pico SDK target ${target}")
    lacks_argument("${arguments}" "-DCREDENTIALS_IDF_TARGET=" "Pico SDK target ${target}")
  elseif(provider STREQUAL "jh-stm32-baremetal")
    has_argument("${arguments}"
      "-DCMAKE_TOOLCHAIN_FILE=${root}/link_libraries/stm32_lib/toolchain_stm32g474.cmake"
      "STM32 toolchain file")
    foreach(key_tool IN ITEMS C_COMPILER=gcc CXX_COMPILER=g++ AR=ar RANLIB=ranlib)
      string(REPLACE "=" "=${arm}/arm-none-eabi-" definition "-DCMAKE_${key_tool}.exe")
      has_argument("${arguments}" "${definition}" "STM32 compiler tools")
    endforeach()
    lacks_argument("${arguments}" "-DPICO_" "STM32 target")
    lacks_argument("${arguments}" "-DCREDENTIALS_IDF_TARGET=" "STM32 target")
  else()
    string(JSON chip GET "${json}" build idfTarget)
    has_argument("${arguments}" "-DCREDENTIALS_IDF_TARGET=${chip}" "ESP-IDF chip of ${target}")
    set(toolchain_file "")
    foreach(item IN LISTS arguments)
      if(item MATCHES "^-DCMAKE_TOOLCHAIN_FILE=(.*)$")
        set(toolchain_file "${CMAKE_MATCH_1}")
      endif()
    endforeach()
    if(NOT toolchain_file MATCHES "/tools/cmake/toolchain-${chip}\\.cmake$")
      message(FATAL_ERROR "ESP-IDF toolchain file of ${target}: ${arguments}")
    endif()
    lacks_argument("${arguments}" "-DPICO_" "ESP-IDF target ${target}")
    lacks_argument("${arguments}" "-DCMAKE_C_COMPILER=" "ESP-IDF target ${target}")
  endif()
endforeach()

# The Pico SDK and the RISC-V toolchain are those of a HAL library build:
# JH_PICO_SDK_DIR and JH_RISCV_TOOLCHAIN_DIR, relative to the checkout. A
# record without a RISC-V compiler leaves the library build's toolchain.
set(rp_plan library build --root "${root}" --credentials "${installed}" --dry-run)
set(ENV{JH_PICO_SDK_DIR} "${JH_WORK}/pico sdk")
invoke(0 ${rp_plan} --target rp2040 --host-environment "${state}")
configure_arguments(arguments)
has_argument("${arguments}" "-DPICO_SDK_PATH=${JH_WORK}/pico sdk" "JH_PICO_SDK_DIR")
set(ENV{JH_PICO_SDK_DIR} "relative sdk")
invoke(0 ${rp_plan} --target rp2040 --host-environment "${state}")
configure_arguments(arguments)
has_argument("${arguments}" "-DPICO_SDK_PATH=${root}/relative sdk" "relative JH_PICO_SDK_DIR")
unset(ENV{JH_PICO_SDK_DIR})
set(arm_state "${JH_WORK}/arm host.json")
file(WRITE "${arm_state}" "{\"tools\":{\"cmake\":\"${tooling}/cmake.exe\",\"ninja\":\"${tooling}/ninja.exe\",\"gnu-arm\":\"${arm}/arm-none-eabi-gcc.exe\"}}")
set(library_riscv "${JH_WORK}/library riscv")
file(WRITE "${library_riscv}/bin/riscv32-unknown-elf-gcc.exe" "")
set(ENV{JH_RISCV_TOOLCHAIN_DIR} "${library_riscv}")
invoke(0 ${rp_plan} --target rp2350-riscv --host-environment "${arm_state}")
configure_arguments(arguments)
has_argument("${arguments}" "-DPICO_TOOLCHAIN_PATH=${library_riscv}/bin" "JH_RISCV_TOOLCHAIN_DIR")
unset(ENV{JH_RISCV_TOOLCHAIN_DIR})

# A given tool option must name an existing tool, and an empty output option
# selects the default output, as for a HAL library.
set(absent_tool "${JH_WORK}/absent tool")
file(MAKE_DIRECTORY "${JH_WORK}/empty compilers")
foreach(case IN ITEMS "--cmake|--cmake executable not found: "
    "--ninja|--ninja executable not found: "
    "--host-environment|--host-environment file not found: "
    "--toolchain-bin|--toolchain-bin directory not found: ")
  string(REPLACE "|" ";" case "${case}")
  list(GET case 0 option)
  list(GET case 1 message)
  set(host --host-environment "${state}")
  if(option STREQUAL "--host-environment")
    set(host "")
  endif()
  invoke(1 ${rp_plan} --target rp2040 ${host} ${option} "${absent_tool}")
  contains_path("${stderr}" "${message}${absent_tool}" "missing ${option}")
endforeach()
invoke(1 ${rp_plan} --target rp2040 --host-environment "${state}"
  --toolchain-bin "${JH_WORK}/empty compilers")
contains_path("${stderr}" "--toolchain-bin has no arm-none-eabi-gcc: ${JH_WORK}/empty compilers"
  "--toolchain-bin without a compiler")
foreach(option IN ITEMS --build-dir= --output=)
  invoke(0 ${rp_plan} --target rp2040 --host-environment "${state}" ${option})
  string(JSON archive GET "${stdout}" archive)
  slashed(archive "${archive}")
  if(NOT archive STREQUAL "${installed}/build/rp2040/libCredentials.a")
    message(FATAL_ERROR "Credentials output of an empty ${option}: ${archive}")
  endif()
endforeach()

file(WRITE "${JH_WORK}/empty host.json" "{}")
if(UNIX)
  file(MAKE_DIRECTORY "${JH_WORK}/cwd/relative tools")
  foreach(program IN ITEMS cmake ninja arm-none-eabi-gcc)
    set(executable "${JH_WORK}/cwd/relative tools/${program}")
    file(TOUCH "${executable}")
    file(CHMOD "${executable}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  endforeach()
  set(saved_path "$ENV{PATH}")
  set(ENV{PATH} "relative tools")
  invoke(0 library build --root "${root}" --credentials "${installed}" --target rp2040
    --host-environment "${JH_WORK}/empty host.json" --dry-run)
  set(ENV{PATH} "${saved_path}")
  contains("${stdout}" "${JH_WORK}/cwd/relative tools/cmake" "relative CMake")
  contains("${stdout}" "-DCMAKE_MAKE_PROGRAM=${JH_WORK}/cwd/relative tools/ninja" "relative Ninja")
  contains("${stdout}" "-DPICO_TOOLCHAIN_PATH=${JH_WORK}/cwd/relative tools" "relative ARM compiler")
endif()

# Exercise the real configure/build entry point with a recipe that needs
# no cross compiler. Run the same configuration again after each rejection.
# jh_library_test stands in for the component manager behind the ensure
# scripts of the Pico SDK and the RISC-V toolchain and records each request.
set(checkout "${JH_WORK}/fixture checkout")
file(COPY "${root}/boards" "${root}/config" DESTINATION "${checkout}")
file(COPY "${root}/scripts/ensure_pico_sdk.sh" "${root}/scripts/ensure_riscv_toolchain.sh"
  DESTINATION "${checkout}/scripts")
find_program(ninja NAMES ninja)
if(NOT ninja AND EXISTS "${root}/.build/windows/host-environment.json")
  file(READ "${root}/.build/windows/host-environment.json" host)
  string(JSON ninja ERROR_VARIABLE missing GET "${host}" tools ninja)
  string(REPLACE "\\" "/" ninja "${ninja}")
endif()
if(NOT ninja OR NOT EXISTS "${ninja}")
  message(FATAL_ERROR "The Credentials build check needs Ninja on PATH or in .build/windows/host-environment.json")
endif()
set(component_log "${JH_WORK}/component requests.txt")
set(ENV{JH_BOOTSTRAP_CMAKE} "${JH_COMPONENT_STUB}")
set(ENV{JH_TEST_COMPONENT_LOG} "${component_log}")
# Require the component requests since the last call: the regular expression
# matches their tab-separated lines. Windows passes the arguments in the ANSI
# code page, so the expressions match only the ASCII ends of the paths.
function(component_requests expression what)
  file(READ "${component_log}" requests)
  file(REMOVE "${component_log}")
  if(NOT requests MATCHES "${expression}")
    message(FATAL_ERROR "${what}: component requests:\n${requests}")
  endif()
endfunction()
set(any_path "[^\t\n]*")
set(sdk_request "component\tpico-sdk\t--enable\t--repo-root\t${any_path}fixture checkout\t--sdk-dir\t")
set(output "${JH_WORK}/shared archive")
file(WRITE "${checkout}/link_libraries/credentials/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.22)
project(Credentials NONE)
add_custom_target(Credentials COMMAND "${CMAKE_COMMAND}" -E touch
  "${CREDENTIALS_ARCHIVE_DIR}/libCredentials.a")
]=])
set(arguments library build --root "${checkout}" --credentials "${installed}"
  --host-environment "${state}" --cmake "${CMAKE_COMMAND}" --ninja "${ninja}")
invoke(0 ${arguments} --build-dir "${output}" --target rp2040)
component_requests("^${sdk_request}${any_path}fixture checkout[/\\\\]third_party/pico-sdk\n$"
  "Pico SDK of the Credentials build")
file(SHA256 "${output}/.jh-cmake/CMakeCache.txt" cache_before)
invoke(1 ${arguments} --build-dir "${output}" --target stm32g474)
contains("${stderr}" "Credentials build configuration does not match" "already built for another target")
file(MAKE_DIRECTORY "${JH_WORK}/other compiler")
file(TOUCH "${JH_WORK}/other compiler/arm-none-eabi-gcc.exe")
invoke(1 ${arguments} --build-dir "${output}" --target rp2040 --toolchain-bin "${JH_WORK}/other compiler")
contains("${stderr}" "Credentials build configuration does not match" "already built with another compiler")
set(ENV{JH_PICO_SDK_DIR} "${JH_WORK}/other sdk")
invoke(1 ${arguments} --build-dir "${output}" --target rp2040)
unset(ENV{JH_PICO_SDK_DIR})
contains("${stderr}" "Credentials build configuration does not match" "already built with another Pico SDK")
component_requests("^(${sdk_request}[^\n]*\n)+${sdk_request}${any_path}other sdk\n$"
  "Pico SDK of JH_PICO_SDK_DIR")
file(SHA256 "${output}/.jh-cmake/CMakeCache.txt" cache_after)
if(NOT cache_before STREQUAL cache_after)
  message(FATAL_ERROR "A rejected Credentials build changed the CMake cache")
endif()
invoke(0 ${arguments} --build-dir "${output}" --target rp2040)

file(REMOVE "${output}/.jh-cmake/.jh-build-signature")
invoke(1 ${arguments} --build-dir "${output}" --target rp2040)
contains("${stderr}" "Credentials build configuration does not match" "unverified legacy cache")

# A missing compiler or a failed SDK check stops the build before its
# output directory exists.
set(unbuilt "${JH_WORK}/unbuilt archive")
file(MAKE_DIRECTORY "${JH_WORK}/empty path")
set(saved_path "$ENV{PATH}")
set(ENV{PATH} "${JH_WORK}/empty path")
invoke(1 library build --root "${checkout}" --credentials "${installed}"
  --host-environment "${JH_WORK}/empty host.json" --cmake "${CMAKE_COMMAND}"
  --ninja "${ninja}" --build-dir "${unbuilt}" --target stm32g474)
set(ENV{PATH} "${saved_path}")
contains("${stderr}" "ARM toolchain was not found for stm32g474" "Credentials build without a compiler")
if(EXISTS "${unbuilt}")
  message(FATAL_ERROR "A Credentials build without a compiler created its output")
endif()
set(ENV{JH_TEST_COMPONENT_EXIT} 3)
invoke(3 ${arguments} --build-dir "${unbuilt}" --target rp2040)
unset(ENV{JH_TEST_COMPONENT_EXIT})
contains("${stderr}" "failed with exit code 3" "failed Pico SDK check")
if(EXISTS "${unbuilt}")
  message(FATAL_ERROR "A Credentials build with a failed Pico SDK check created its output")
endif()
file(REMOVE "${component_log}")

# Without a RISC-V compiler in the record, the build installs the library
# build's toolchain.
set(ENV{JH_RISCV_TOOLCHAIN_DIR} "${library_riscv}")
invoke(0 library build --root "${checkout}" --credentials "${installed}"
  --host-environment "${arm_state}" --cmake "${CMAKE_COMMAND}" --ninja "${ninja}"
  --build-dir "${JH_WORK}/riscv archive" --target rp2350-riscv)
unset(ENV{JH_RISCV_TOOLCHAIN_DIR})
component_requests("^${sdk_request}[^\n]*\ncomponent\triscv-toolchain\t--enable\t--repo-root\t${any_path}fixture checkout\t--dir\t${any_path}library riscv\n$"
  "RISC-V toolchain of the Credentials build")
if(NOT EXISTS "${JH_WORK}/riscv archive/libCredentials.a")
  message(FATAL_ERROR "The RISC-V Credentials build did not produce its archive")
endif()

# The recipe of the checkout includes the Pico SDK that jh passes; this one
# stops its configure with a marker.
set(marker_sdk "${JH_WORK}/marker sdk")
file(WRITE "${marker_sdk}/pico_sdk_init.cmake" "message(FATAL_ERROR \"marker Pico SDK included\")\n")
set(ENV{JH_PICO_SDK_DIR} "${marker_sdk}")
invoke(1 library build --root "${root}" --credentials "${installed}"
  --host-environment "${state}" --cmake "${CMAKE_COMMAND}" --ninja "${ninja}"
  --build-dir "${JH_WORK}/recipe archive" --target rp2040)
unset(ENV{JH_PICO_SDK_DIR})
contains("${stdout}${stderr}" "marker Pico SDK included" "Pico SDK of the Credentials recipe")
file(REMOVE "${component_log}")
unset(ENV{JH_COMPONENT_PYTHON})
unset(ENV{JH_TEST_COMPONENT_LOG})

# The managed host root covers only its descendants outside the checkout.
# A missing toolchain stops an accepted path before configuring or cleaning.
set(managed "${JH_WORK}/host build root")
set(saved_managed "$ENV{JH_MANAGED_BUILD_ROOT}")
set(ENV{JH_MANAGED_BUILD_ROOT} "${managed}")
set(managed_build library build --root "${checkout}" --target stm32g474
  --toolchain "${JH_WORK}/missing toolchain.cmake" --clean)
invoke(1 ${managed_build} --output "${managed}/library")
contains("${stderr}" "Toolchain file not found" "managed host build subdirectory")
invoke(1 ${managed_build} --output "${managed}")
contains("${stderr}" "Build output must be inside" "managed host build root itself")

# The ESP-IDF library runner hands its output to the ESP-IDF backend. Omit
# the fixture's SDK pin so an accepted path stops before any SDK work.
file(COPY "${root}/link_libraries/esp32_lib" DESTINATION "${checkout}/link_libraries")
set(esp_build library build --root "${checkout}" --target esp32s3 --clean)
set(esp_artifacts esp artifacts --root "${checkout}"
  --project "${checkout}/link_libraries/esp32_lib")
set(esp_output "${managed}/esp library")
foreach(action esp_build esp_artifacts)
  invoke(1 ${${action}} --output "${esp_output}")
  contains("${stderr}" "stage=load-version-pin failed" "${action} in managed host subdirectory")
  if(NOT EXISTS "${esp_output}/jh_esp_idf_failure.txt")
    message(FATAL_ERROR "${action} did not record its failure in the managed output")
  endif()
  file(REMOVE "${esp_output}/jh_esp_idf_failure.txt")

  invoke(1 ${${action}} --output "${managed}")
  contains("${stderr}" "JH_MANAGED_BUILD_ROOT" "${action} at the managed host root itself")
  if(EXISTS "${managed}/jh_esp_idf_failure.txt")
    message(FATAL_ERROR "${action} wrote into the managed root itself")
  endif()
endforeach()

set(esp_project_config "${esp_output}/consumer config")
file(MAKE_DIRECTORY "${esp_project_config}")
file(WRITE "${esp_project_config}/hal_project_config.h" "#pragma once\n")
invoke(1 ${esp_build} --output "${esp_output}" --project-config "${esp_project_config}")
contains("${stderr}" "Refusing to clean a build directory containing project configuration"
  "ESP-IDF output containing its project configuration")
if(NOT EXISTS "${esp_project_config}/hal_project_config.h" OR
   EXISTS "${esp_output}/jh_esp_idf_failure.txt")
  message(FATAL_ERROR "An unsafe ESP-IDF build changed its output directory")
endif()

set(ENV{JH_MANAGED_BUILD_ROOT} "${checkout}")
invoke(1 ${managed_build} --output "${checkout}/config")
contains("${stderr}" "Build output must be inside" "source directory as managed output")
invoke(1 ${esp_build} --output "${checkout}/config")
contains("${stderr}" "Build output must be inside" "source directory as ESP-IDF library output")
invoke(1 ${esp_artifacts} --output "${checkout}/config")
contains("${stderr}" "stage=resolve-build-directory failed" "source directory as ESP-IDF output")

set(ENV{JH_MANAGED_BUILD_ROOT} "../host build root")
invoke(1 ${esp_artifacts} --output "${esp_output}")
contains("${stderr}" "stage=resolve-build-directory failed" "relative managed host root")
set(ENV{JH_MANAGED_BUILD_ROOT} "${saved_managed}")

foreach(target IN ITEMS no-such-target mock)
  invoke(2 library build --root "${root}" --credentials "${installed}" --target "${target}" --dry-run)
  contains("${stderr}" "known targets: esp32, esp32s3, rp2040, rp2350-arm, rp2350-riscv, stm32g474"
    "unsupported Credentials target")
endforeach()

# The library profiles of the repository VS Code tasks (jh ide library) on
# the fixture checkout. The mock build passes the CMake and compiler output
# on to the problem matcher of the task.
set(saved_path "$ENV{PATH}")
set(path_separator ":")
if(CMAKE_HOST_WIN32)
  set(path_separator ";")
endif()
get_filename_component(cmake_dir "${CMAKE_COMMAND}" DIRECTORY)
get_filename_component(ninja_dir "${ninja}" DIRECTORY)
set(ENV{PATH} "${cmake_dir}${path_separator}${ninja_dir}${path_separator}${saved_path}")
set(ENV{CMAKE_GENERATOR} Ninja)
set(ENV{JH_TEST_COMPONENT_LOG} "${component_log}")
unset(ENV{JH_PICOTOOL_BUILD_DIR})
file(WRITE "${checkout}/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.22)
project(workspace NONE)
message(STATUS "fixture mock configure")
add_custom_target(hal_mock
  COMMAND "${CMAKE_COMMAND}" -E echo "src/fixture.c:12:3: error: fixture diagnostic"
  COMMAND "${CMAKE_COMMAND}" -E false)
]=])
set(ide ide library --root "${checkout}")
invoke(0 ${ide} --action select --selection mock:host-mock)
invoke(5 ${ide} --action build)
contains("${stdout}${stderr}" "fixture mock configure" "mock configure output")
contains("${stdout}${stderr}" "src/fixture.c:12:3: error: fixture diagnostic"
  "mock compiler diagnostic")
# A Pico SDK profile of a board other than the target's default builds only
# the library, installs it into a clean prefix and points IntelliSense at it.
file(WRITE "${checkout}/link_libraries/rp_pico_lib/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.22)
project(JaszczurHAL NONE)
set(probes "${JH_RP_PICO_BUILD_ARTIFACT_PROBE} ${JH_RP_PICO_BUILD_CORE1_PROBE}")
file(WRITE "${CMAKE_BINARY_DIR}/selection.txt" "${JH_TARGET}:${JH_BOARD} probes ${probes}\n")
set(headers "${CMAKE_BINARY_DIR}/generated/boards/${JH_TARGET}/${JH_BOARD}")
add_custom_target(JaszczurHAL ALL
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${headers}"
  COMMAND "${CMAKE_COMMAND}" -E touch "${CMAKE_BINARY_DIR}/libJaszczurHAL.a"
    "${CMAKE_BINARY_DIR}/compile_commands.json" "${headers}/jh_board_config.h"
    "${headers}/jh_link_contract.h")
add_custom_target(application_probes ALL COMMAND "${CMAKE_COMMAND}" -E false)
install(FILES "${CMAKE_BINARY_DIR}/libJaszczurHAL.a" DESTINATION lib)
]=])
file(COPY "${root}/scripts/ensure_picotool.sh" DESTINATION "${checkout}/scripts")
set(picotool "${checkout}/.build/tools/picotool/picotool")
if(CMAKE_HOST_WIN32)
  string(APPEND picotool ".exe")
endif()
file(WRITE "${picotool}" "")
file(CHMOD "${picotool}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
set(properties "${checkout}/.vscode/c_cpp_properties.json")
invoke(0 ${ide} --action select --selection rp2040:rp2040-zero)
invoke(0 ${ide} --action config-dump)
string(JSON build GET "${stdout}" buildDir)
string(JSON install GET "${stdout}" installDir)
file(WRITE "${install}/stale" "")
if(EXISTS "${properties}")
  message(FATAL_ERROR "selection kept IntelliSense settings: ${properties}")
endif()
invoke(0 ${ide} --action install)
contains("${stdout}" "Installed JaszczurHAL profile to " "install confirmation")
file(READ "${build}/selection.txt" selection)
if(NOT selection STREQUAL "rp2040:rp2040-zero probes OFF OFF\n")
  message(FATAL_ERROR "library build of the profile: ${selection}")
endif()
if(EXISTS "${install}/stale" OR NOT EXISTS "${install}/lib/libJaszczurHAL.a")
  message(FATAL_ERROR "install did not replace the previous installation")
endif()
file(READ "${properties}" intellisense)
string(JSON name GET "${intellisense}" configurations 0 name)
string(JSON database GET "${intellisense}" configurations 0 compileCommands)
if(NOT name STREQUAL "JaszczurHAL: rp2040:rp2040-zero" OR NOT database STREQUAL
   "\${workspaceFolder}/.build/vscode/library/rp2040/rp2040-zero/compile_commands.json")
  message(FATAL_ERROR "IntelliSense settings of the installed profile: ${intellisense}")
endif()
file(REMOVE "${component_log}")
unset(ENV{JH_TEST_COMPONENT_LOG})
unset(ENV{CMAKE_GENERATOR})
set(ENV{PATH} "${saved_path}")
message(STATUS "jh library commands passed")
