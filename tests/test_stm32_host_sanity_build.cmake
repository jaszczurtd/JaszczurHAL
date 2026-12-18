# The STM32 project must distinguish host analysis from firmware builds.
# Check source selection and link applications using only installed headers.
cmake_minimum_required(VERSION 3.22)
if(NOT ROOT OR NOT WORK)
  message(FATAL_ERROR "Pass ROOT and WORK")
endif()
file(REAL_PATH "${ROOT}" ROOT)
if(CMAKE_HOST_WIN32)
  # Only the portable script checks run on Windows.
  include("${ROOT}/tools/jh/tests/cli_helpers.cmake")
else()
  include("${CMAKE_CURRENT_LIST_DIR}/stm32_library.cmake")
endif()
set(sanity -DJH_STM32_HOST_SANITY=ON)
file(READ "${ROOT}/link_libraries/stm32_lib/CMakeLists.txt" recipe)
contains("${recipe}" "option(JH_STM32_HOST_SANITY" "host option")
contains("${recipe}" [[set(CMAKE_TOOLCHAIN_FILE "${CMAKE_TOOLCHAIN_FILE}" CACHE FILEPATH]] "cached toolchain")
contains("${recipe}" "${sanity} for the host-compiler analysis build." "toolchain diagnostic")

# Follow shell and PowerShell continuations before checking each invocation.
string(ASCII 96 backtick)
foreach(path IN ITEMS runalltests.sh .github/workflows/ci.yml)
  file(READ "${ROOT}/${path}" source)
  string(REGEX REPLACE "(\\\\|${backtick})[ \t]*\n" " " joined "${source}")
  string(REGEX MATCHALL "[^\n]*-S link_libraries/stm32_lib[^\n]*" commands "${joined}")
  foreach(command IN LISTS commands)
    if(NOT command MATCHES "-DCMAKE_TOOLCHAIN_FILE|-DJH_STM32_HOST_SANITY=ON")
      message(FATAL_ERROR "${path} configures STM32 without declaring a mode: ${command}")
    endif()
  endforeach()
endforeach()
file(READ "${ROOT}/scripts/install_host_tools.sh" installer)
foreach(package IN ITEMS gcc-arm-none-eabi libnewlib-arm-none-eabi libstdc++-arm-none-eabi-dev)
  contains("${installer}" "${package}" "provisioning host tools")
endforeach()
contains("${installer}" [["${REPO_ROOT}/third_party/update_components.sh"]] "source components")
file(READ "${ROOT}/.github/workflows/ci.yml" workflow)
string(FIND "${workflow}" "\n  windows-tooling:\n" start)
if(start EQUAL -1)
  message(FATAL_ERROR "The windows-tooling CI job is missing")
endif()
math(EXPR start "${start} + 1")
string(SUBSTRING "${workflow}" ${start} -1 job)
string(REGEX MATCH "\n  [a-zA-Z0-9_-]+:\n" next "${job}")
if(next)
  string(FIND "${job}" "${next}" end)
  string(SUBSTRING "${job}" 0 ${end} job)
endif()
foreach(fragment IN ITEMS "$previousErrorActionPreference = $ErrorActionPreference"
    "$ErrorActionPreference = 'Continue'" "$ErrorActionPreference = $previousErrorActionPreference")
  contains("${job}" "${fragment}" "Windows FreeRTOS configure diagnostics")
endforeach()
if(CMAKE_HOST_WIN32)
  message(STATUS "Skipping native STM32 configure probes on Windows")
  return()
endif()

stm32_work(stm32-host-sanity)
set(tree "${fixtures}/hal/library/device_tree.json")
set(host "${CMAKE_COMMAND}" -S "${stm}" "${sanity}" -DCMAKE_EXPORT_COMPILE_COMMANDS=ON)
unset(ENV{CMAKE_TOOLCHAIN_FILE})

function(radio_project directory header)
  file(MAKE_DIRECTORY "${directory}")
  file(COPY "${tree}" DESTINATION "${directory}")
  file(WRITE "${directory}/hal_project_config.h" "${header}")
endfunction()

function(host_project name)
  set(dir "${work}/${name}")
  run(success ${host} -B "${dir}" ${ARGN})
  contains("${stdout}" "host-compiler sanity build" "host mode")
  file(READ "${dir}/compile_commands.json" db)
  # Parse just the file fields once. Asking string(JSON) about every item in
  # a large compile database repeatedly reparses the entire database.
  string(JSON count LENGTH "${db}")
  string(REGEX MATCHALL "\"file\"[ \t]*:[ \t]*\"[^\"\n]+\"" fields "${db}")
  list(LENGTH fields loaded)
  if(NOT loaded EQUAL count OR NOT count)
    message(FATAL_ERROR "${name}: read ${loaded} source paths for ${count} commands")
  endif()
  set(files "")
  foreach(field IN LISTS fields)
    string(JSON path GET "{${field}}" file)
    file(REAL_PATH "${path}" path)
    list(APPEND files "${path}")
  endforeach()
  set(files "${files}" PARENT_SCOPE)
  set(db "${db}" PARENT_SCOPE)
endfunction()

function(check_sources expected)
  list(JOIN files "\n" paths)
  foreach(suffix IN LISTS ARGN)
    string(FIND "${paths}\n" "${suffix}\n" index)
    if(expected AND index EQUAL -1)
      message(FATAL_ERROR "STM32 feature did not select ${suffix}")
    elseif(NOT expected AND NOT index EQUAL -1)
      message(FATAL_ERROR "Disabled feature selected ${suffix}")
    endif()
  endforeach()
endfunction()
set(littlefs /third_party/littlefs/lfs.c /third_party/littlefs/lfs_util.c)
host_project(with-flag)
check_sources(FALSE ${littlefs})

# The nucleo-pim730 assembly supplies the radio required by MQTT, TLS and BLE.
set(config "${work}/project-config")
radio_project("${config}" [=[#define HAL_ENABLE_MQTT 1
#define HAL_ENABLE_TLS 1
#define HAL_ENABLE_BLE 1
#define HAL_ENABLE_FREERTOS 1
#define HAL_ENABLE_LITTLEFS 1
#define HAL_ENABLE_UNITY 1
#define HAL_STM32_FLASH_EEPROM_SIZE 16384u
#define HAL_STM32_FLASH_LITTLEFS_SIZE (96 * 1024)
]=])
file(WRITE "${config}/link_probe.cmake" [=[function(jh_record_link_options)
  get_target_property(_options JaszczurHAL INTERFACE_LINK_OPTIONS)
  file(WRITE "${CMAKE_BINARY_DIR}/link_options.txt" "${_options}")
endfunction()
cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL jh_record_link_options)
]=])
host_project(project-features "-DHAL_PROJECT_CONFIG_DIR=${config}" "-DCMAKE_PROJECT_INCLUDE=${config}/link_probe.cmake")
file(READ "${work}/project-features/link_options.txt" options)
foreach(option IN ITEMS -Wl,--defsym=HAL_STM32_FLASH_EEPROM_SIZE=16384
    -Wl,--defsym=HAL_STM32_FLASH_LITTLEFS_SIZE=98304)
  if(NOT option IN_LIST options)
    message(FATAL_ERROR "Missing ${option} in ${options}")
  endif()
endforeach()
check_sources(TRUE ${littlefs} /hal/network/mqtt/PubSubClient/src/PubSubClient.cpp
  /third_party/BearSSL/src/aead/ccm.c /third_party/BTstack/src/ble/att_db.c
  /third_party/FreeRTOS-Kernel/tasks.c /src/hal/storage/hal_littlefs.cpp
  /src/hal/storage/jh_littlefs_lfs_provider.cpp /src/hal/impl/stm32g474/hal_littlefs.cpp
  /src/utils/unity.c)

set(classic "${work}/classic-config")
radio_project("${classic}" "#pragma once\n")
host_project(classic-features "-DHAL_PROJECT_CONFIG_DIR=${classic}" -DEXTRA_HAL_DEFINES=HAL_ENABLE_BLUETOOTH_GAMEPAD)
check_sources(TRUE /src/hal/bluetooth/jh_bluetooth_classic_btstack_backend.c
  /third_party/BTstack/src/classic/hid_host.c /cybt_shared_bus.c /cybt_shared_bus_driver.c)
if(NOT db MATCHES "\"(command|arguments)\"[^\n]*JH_CYW43_BLUETOOTH=1")
  message(FATAL_ERROR "Classic Bluetooth did not enable the radio firmware")
endif()

set(bad "${work}/invalid-cyw43-keyword-source")
file(WRITE "${bad}/CMakeLists.txt"
  "cmake_minimum_required(VERSION 3.22)\nproject(jh_invalid_cyw43_keyword NONE)\n"
  "include(\"${ROOT}/cmake/jh_cyw43_driver.cmake\")\n"
  "jh_target_enable_cyw43_feature_stack(probe GAMEPAD TRUE)\n")
run("Unknown CYW43 feature-stack arguments" "${CMAKE_COMMAND}" -S "${bad}" -B "${work}/invalid-cyw43-keyword-build")
contains("${stderr}" GAMEPAD "unknown keyword")

# The list-valued argument must reach the child as a single cache entry.
foreach(value IN ITEMS ON "1;APP_INJECTED=1")
  string(MAKE_C_IDENTIFIER "${value}" name)
  execute_process(COMMAND ${host} -B "${work}/invalid-unity-${name}" "-DHAL_ENABLE_UNITY=${value}"
    RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 90)
  if(code STREQUAL "0")
    message(FATAL_ERROR "Accepted HAL_ENABLE_UNITY=${value}")
  endif()
  contains("${err}" "[JH-CFG-VALUE]" "invalid direct Unity option")
endforeach()
host_project(direct-unity -DHAL_ENABLE_UNITY=1)
list(FIND files "${ROOT}/src/utils/unity.c" index)
if(index LESS 0)
  message(FATAL_ERROR "Unity was enabled but is missing from STM32 sources")
endif()
string(JSON command ERROR_VARIABLE error GET "${db}" ${index} command)
if(error)
  string(JSON command GET "${db}" ${index} arguments)
endif()
contains("${command}" "HAL_ENABLE_UNITY=1" "Unity compile flags")
file(READ "${work}/direct-unity/generated/boards/stm32g474/nucleo-g474re/jh_board_resolved.json" resolved)
string(JSON features GET "${resolved}" resolvedFeatures)
contains("${features}" [["HAL_ENABLE_UNITY"]] "Unity board feature hash input")

# Both installed packages must link with only the assembler and linker on
# PATH. Use the consumer's absolute compiler path, without checkout headers.
find_program(gcc arm-none-eabi-gcc REQUIRED)
set(tools "${work}/compiler-tools")
file(MAKE_DIRECTORY "${tools}")
foreach(name IN ITEMS as ld)
  find_program(arm_${name} "arm-none-eabi-${name}" REQUIRED)
  file(CREATE_LINK "${arm_${name}}" "${tools}/arm-none-eabi-${name}" SYMBOLIC)
endforeach()

function(installed prefix)
  foreach(name IN LISTS ARGN)
    if(NOT EXISTS "${prefix}/${name}" OR IS_DIRECTORY "${prefix}/${name}")
      message(FATAL_ERROR "Missing installed file: ${prefix}/${name}")
    endif()
  endforeach()
endfunction()
function(consumer name prefix source)
  set(dir "${work}/${name}")
  file(WRITE "${dir}/consumer.c" "${source}")
  set(defines "${ARGN}")
  list(TRANSFORM defines PREPEND -D)
  set(path "$ENV{PATH}")
  set(ENV{PATH} "${tools}")
  link_stm32_package(success "${prefix}" "${dir}/consumer.c"
    "${prefix}/${share}/jh_link_contract_reference.c" "${dir}/consumer" ${defines})
  set(ENV{PATH} "${path}")
endfunction()

# The base board replaces two obsolete headers when upgrading an existing
# installation. Its requested DS18B20 support also requires OneWire and CRC.
set(prefix "${work}/install-prefix")
set(stale_registry "${prefix}/include/generated/jh_board_registry.h")
set(stale_hash "${prefix}/include/hal/security/jh_sha256.h")
file(WRITE "${stale_registry}" "stale installed registry\n")
file(WRITE "${stale_hash}" "void jh_sha256_init(void *context);\n")
build_stm32_package("${work}/board-package" "${prefix}" -DJH_BOARD=nucleo-g474re)
installed("${prefix}"
  include/hal/generated/jh_hal_features.h include/hal/generated/jh_board_registry.h
  include/hal/generated/jh_board_fallback_config.h include/generated/jh_board_config.h
  include/generated/jh_link_contract.h include/hal/security/hal_crypto.h
  "${share}/jh_link_contract_reference.c" "${share}/jh_board_resolved.json" lib/libJaszczurHAL.a)
if(EXISTS "${stale_registry}" OR EXISTS "${stale_hash}")
  message(FATAL_ERROR "STM32 upgrade retained a stale registry or SHA-256 header")
endif()
file(READ "${prefix}/${share}/jh_board_resolved.json" stdout)
expect(stdout nucleo-g474re board)
json_strings(requested requestedFeatures)
json_strings(resolved resolvedFeatures)
if(NOT HAL_ENABLE_DS18B20 IN_LIST requested OR NOT HAL_ENABLE_ONEWIRE IN_LIST resolved
   OR NOT HAL_ENABLE_CRC IN_LIST resolved)
  message(FATAL_ERROR "Incomplete DS18B20 feature resolution: ${requested}, ${resolved}")
endif()
list(TRANSFORM requested APPEND "=1")
consumer(direct-consumer "${prefix}" [=[#include <hal/core/hal_config.h>
#include <hal/generated/jh_board_registry.h>
#ifndef HAL_ENABLE_DS18B20
#error "missing requested DS18B20"
#endif
#if !defined(HAL_ENABLE_ONEWIRE) || !defined(HAL_ENABLE_CRC)
#error "missing generated DS18B20 closure"
#endif
int main(void) { return 0; }
]=] ${requested})

# This package's CYW43 backend, transport and pins come from its assembly.
set(radio "${work}/radio-config")
set(prefix "${work}/radio-prefix")
radio_project("${radio}" "#define HAL_ENABLE_WIFI 1\n")
build_stm32_package("${work}/radio-package" "${prefix}" "-DHAL_PROJECT_CONFIG_DIR=${radio}")
installed("${prefix}" include/generated/jh_hardware.h include/generated/jh_board_config.h
  "${share}/jh_hardware_config.json")
file(READ "${prefix}/${share}/jh_hardware_config.json" stdout)
json_equals("${stdout}" [[{"assembly":"nucleo-pim730","board":"nucleo-g474re","target":"stm32g474"}]]
  "radio package selection" selection)
json_strings(requested software requestedFeatures)
if(NOT HAL_ENABLE_WIFI IN_LIST requested)
  message(FATAL_ERROR "Radio package did not request WiFi")
endif()
file(READ "${tree}" library)
foreach(signal IN ITEMS wlOn cs data clock)
  string(JSON pin GET "${library}" assemblies nucleo-pim730 nodes wifi pins "${signal}")
  if(NOT pin MATCHES "^P([A-Z])([0-9]|1[0-5])$")
    message(FATAL_ERROR "Invalid STM32 radio pin: ${pin}")
  endif()
  string(FIND "ABCDEFGHIJKLMNOPQRSTUVWXYZ" "${CMAKE_MATCH_1}" port)
  math(EXPR ${signal} "${port} * 16 + ${CMAKE_MATCH_2}")
endforeach()
string(CONFIGURE [=[#include <hal/core/hal_config.h>
#if !defined(HAL_NETWORK_BACKEND_CYW43) || !defined(HAL_CYW43_BUS_STM32_GSPI) || !defined(HAL_CYW43_STACK_LWIP)
#error "missing generated radio provider selection"
#endif
#if HAL_CYW43_PIN_WL_ON != @wlOn@u || HAL_CYW43_PIN_CHIP_SELECT != @cs@u || HAL_CYW43_PIN_DATA != @data@u || HAL_CYW43_PIN_CLOCK != @clock@u
#error "radio pins are not those of the nucleo-pim730 assembly"
#endif
int main(void) { return 0; }
]=] source @ONLY)
list(TRANSFORM requested APPEND "=1")
consumer(radio-consumer "${prefix}" "${source}" "JH_HARDWARE_HEADER=\"${prefix}/include/generated/jh_hardware.h\"" ${requested})

# An ordinary build must trigger reconfiguration after a header included
# by hal_project_config.h changes. Keep the project header itself untouched.
set(project "${work}/incremental-source")
set(config "${work}/incremental-config")
set(build "${work}/incremental-build")
file(WRITE "${config}/hal_project_config.h" "#define HAL_ENABLE_WIFI 1\n#include \"network.h\"\n")
file(WRITE "${config}/network.h" "#pragma once\n")
string(CONFIGURE [=[cmake_minimum_required(VERSION 3.22)
project(jh_project_config_dependency NONE)
include("@ROOT@/cmake/jh_project_config.cmake")
jh_read_project_config(ROOT "@ROOT@" CONFIG_DIR "@config@" TARGET rp2040
  OUTPUT_DIR "${CMAKE_BINARY_DIR}/project")
file(WRITE "${CMAKE_BINARY_DIR}/features.txt" "${JH_PROJECT_FEATURES}\n")
add_custom_target(config_dependency_probe ALL COMMAND "${CMAKE_COMMAND}" -E true)
]=] source @ONLY)
file(WRITE "${project}/CMakeLists.txt" "${source}")
run(success "${CMAKE_COMMAND}" -S "${project}" -B "${build}")
file(READ "${build}/features.txt" features)
string(STRIP "${features}" features)
if(NOT features STREQUAL "HAL_ENABLE_WIFI")
  message(FATAL_ERROR "Unexpected initial features: ${features}")
endif()
# Allow for filesystems with coarse timestamps before changing the input.
run(success "${CMAKE_COMMAND}" -E sleep 2)
file(WRITE "${config}/network.h" "#pragma once\n#define HAL_ENABLE_TLS 1\n")
run(success "${CMAKE_COMMAND}" --build "${build}")
file(READ "${build}/features.txt" features)
string(STRIP "${features}" features)
if(NOT features STREQUAL "HAL_ENABLE_WIFI;HAL_ENABLE_TLS")
  message(FATAL_ERROR "Included configuration change did not trigger a reconfigure: ${features}")
endif()
run("CMAKE_TOOLCHAIN_FILE is required for link_libraries/stm32_lib"
  "${CMAKE_COMMAND}" -S "${stm}" -B "${work}/without-flag")
file(REMOVE_RECURSE "${work}")
