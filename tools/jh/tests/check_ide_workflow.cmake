cmake_minimum_required(VERSION 3.22)
# Check the public editor workflow against both generated and repository projects.
if(NOT EXISTS "${JH}" OR NOT JH_WORK OR NOT IS_DIRECTORY "${JH_HAL_SOURCE}/boards")
  message(FATAL_ERROR "jh_ide_workflow needs JH, JH_WORK and JH_HAL_SOURCE")
endif()
get_filename_component(root "${JH_HAL_SOURCE}" REALPATH)
file(REMOVE_RECURSE "${JH_WORK}")
file(MAKE_DIRECTORY "${JH_WORK}/cwd")
get_filename_component(work "${JH_WORK}" REALPATH)
set(executable "${JH}")
include("${CMAKE_CURRENT_LIST_DIR}/cli_helpers.cmake")
unset(ENV{JH_TEST_WINDOWS_HOST})
unset(ENV{JH_RISCV_TOOLCHAIN_DIR})
unset(ENV{JH_COMPONENT_PYTHON})
set(ENV{JH_WINDOWS_HOST_ENVIRONMENT} "${work}/absent.json")
set(ide vscode --root "${root}")
set(dump ${ide} config-dump --json --project)
set(plan compile --root "${root}" --dry-run --json --python "${executable}" --project)
set(core "${root}/examples/01_core_runtime")
set(suite "${root}/examples/18_freertos_suite")
set(project "${work}/consumer")
set(manifest "${project}/.vscode/jaszczurhal.project.json")

function(expect expected)
  string(JSON actual GET "${stdout}" ${ARGN})
  slashed(actual "${actual}")
  if(NOT actual STREQUAL expected)
    message(FATAL_ERROR "${ARGN}: expected '${expected}', got '${actual}'")
  endif()
endfunction()

function(absent)
  string(JSON actual ERROR_VARIABLE error TYPE "${stdout}" ${ARGN})
  if(NOT error)
    message(FATAL_ERROR "Unexpected key ${ARGN} in ${stdout}")
  endif()
endfunction()

invoke(0 ide create-example --root "${root}" --name "Board path test" --output "${project}")
if(EXISTS "${project}/device_tree.json")
  message(FATAL_ERROR "Generated standalone project must exercise the board path")
endif()
file(READ "${manifest}" original)

function(check_target target board assembly pid)
  foreach(mode IN ITEMS board assembly)
    if(mode STREQUAL "board")
      invoke(0 ${dump} "${project}" --target "${target}" --board "${board}")
      expect("${project}/.build" buildDir)
      expect("${board}" cmake cache JH_BOARD)
      absent(cmake cache JH_ASSEMBLY)
    else()
      invoke(0 ${dump} "${core}" --assembly "${assembly}")
      set(base "${root}/.build/examples/01_core_runtime/${target}/${assembly}")
      expect("${base}" buildDir)
      expect("${base}" cmake cache JH_ARTIFACT_DIR)
      expect("${assembly}" cmake cache JH_ASSEMBLY)
      absent(cmake cache JH_BOARD)
    endif()
    expect("${target}" target)
    expect("${board}" board)
    expect("${target}" cmake cache JH_TARGET)
    if(target MATCHES "^rp")
      expect(11914 identity usbVid)
      expect("${pid}" identity usbPid)
      foreach(key IN ITEMS PICO_PLATFORM PICO_BOARD JH_PICOTOOL_EXECUTABLE)
        absent(cmake cache "${key}")
      endforeach()
      expect("${root}/third_party/pico-sdk" cmake cache PICO_SDK_PATH)
      if(target STREQUAL "rp2350-riscv")
        string(JSON toolchain GET "${stdout}" cmake cache PICO_TOOLCHAIN_PATH)
        slashed(toolchain "${toolchain}")
        if(NOT toolchain MATCHES "/riscv-toolchain$")
          message(FATAL_ERROR "Unexpected managed RISC-V toolchain ${toolchain}")
        endif()
      endif()
    else()
      absent(identity usbVid)
      absent(identity usbPid)
      expect("${root}/link_libraries/stm32_lib/toolchain_stm32g474.cmake" cmake cache CMAKE_TOOLCHAIN_FILE)
    endif()
  endforeach()
endfunction()
check_target(rp2040 pico pico 10)
check_target(rp2350-arm pico2 pico2-arm 9)
check_target(rp2350-riscv pico2 pico2-riscv 9)
check_target(stm32g474 nucleo-g474re nucleo "")

# Fixed programmers override the application's USB strings.
invoke(0 ${dump} "${project}" --target esp32s3)
expect(waveshare-esp32-s3-zero board)
expect(esp-idf toolchain)
expect(jh espIdf builder)
expect("${project}/.build/jh_esp_idf_artifacts.json" espIdf artifactManifest)
json_equals("${stdout}" [=[["HAL_ENABLE_FREERTOS"]]=] "ESP32-S3 target features" featureResolution resolvedFeatures)
json_equals("${stdout}" [[{"enabled":true,"usbVid":12346,"usbPid":4097}]] "ESP32-S3 identity" identity)
absent(cmake cache JH_TARGET)
absent(cmake cache JH_BOARD)
invoke(0 ${dump} "${project}" --target esp32 --board esp32-devkitc-v4)
json_equals("${stdout}" [[{"enabled":true,"usbVid":4292,"usbPid":60000}]] "ESP32 identity" identity)

foreach(identity IN ITEMS
    [[{"enabled":true,"usbVid":"0x2e8a","usbPid":"0x000a"}]]
    [[{"enabled":true,"usbVid":"0xcafe","usbPid":"0x1234"}]]
    [[{"enabled":false,"usbVid":"0x2e8a","usbPid":"0x000a"}]])
  string(JSON explicit SET "${original}" identity "${identity}")
  file(WRITE "${manifest}" "${explicit}")
  invoke(0 ${dump} "${project}" --target rp2350-arm --board pico2)
  json_equals("${stdout}" "${identity}" "explicit USB identity" identity)
endforeach()
file(WRITE "${manifest}" "${original}")

invoke(0 ${dump} "${suite}" --target rp2350-arm)
expect(pico2w board)
invoke(0 ${dump} "${suite}")
expect(rp2040 target)
expect(picow board)
invoke(0 ${dump} "${root}/examples/10_storage")
expect(pico board)
set(network "${suite}" --assembly nucleo-pim730 --variant NETWORK)
invoke(0 ${dump} ${network})
expect(nucleo-g474re board)
expect(nucleo-pim730 assembly)
expect(NETWORK cmake cache JH_VARIANT)
json_strings(features featureResolution requestedFeatures)
if(NOT HAL_ENABLE_WIFI IN_LIST features)
  message(FATAL_ERROR "NETWORK variant must request WiFi")
endif()
file(READ "${suite}/hal_project_config.h" header)
contains("${header}" "HAL_ENABLE_FREERTOS" "FreeRTOS configuration")
if(header MATCHES "#[ \t]*define[ \t]+HAL_CYW43_")
  message(FATAL_ERROR "PIM730 wiring duplicated in the project header")
endif()
invoke(0 ${plan} ${network})
json_equals("${stdout}" "[]" "PIM730 preflight" plan preflight)

invoke(0 ${dump} "${root}/examples/27_lora_point_to_point" --assembly rp2040-lora-lf --variant RESPONDER)
set(lora "${root}/.build/examples/27_lora_point_to_point/rp2040/rp2040-lora-lf")
set(responder "${lora}/variants/RESPONDER")
expect("${responder}" buildDir)
expect("${responder}" cmake cache JH_ARTIFACT_DIR)
expect("${responder}/firmware.uf2" artifacts uf2)
expect("${lora}/cmake/variants/RESPONDER" cmakeBuildDir)

function(find_item index array key name)
  string(JSON size LENGTH "${stdout}" "${array}")
  math(EXPR last "${size}-1")
  foreach(i RANGE 0 ${last})
    string(JSON value GET "${stdout}" "${array}" ${i} "${key}")
    if(value STREQUAL name)
      set(${index} "${i}" PARENT_SCOPE)
      return()
    endif()
  endforeach()
  message(FATAL_ERROR "${array} is missing ${name}")
endfunction()

set(tasks "${project}/.vscode/tasks.json")
set(launch "${project}/.vscode/launch.json")
foreach(path IN ITEMS "${root}/vscode/examples/tasks.json" "${core}/.vscode/tasks.json" "${tasks}")
  file(READ "${path}" stdout)
  foreach(label IN ITEMS Build Upload "Upload (OTA)" "Discover OTA devices" "Serial Monitor" Clean "Sync board picker")
    find_item(sync tasks label "Project: ${label}")
  endforeach()
  if(NOT path STREQUAL "${root}/vscode/examples/tasks.json")
    expect(folderOpen tasks ${sync} runOptions runOn)
  endif()
endforeach()
find_item(index tasks label "Project: Upload (OTA)")
json_equals("${stdout}" [=[["upload-ota","--project","${workspaceFolder}","--interactive"]]=] "OTA task" tasks ${index} args)
find_item(index tasks label "Project: Discover OTA devices")
json_equals("${stdout}" [=[["ota-discover","--project","${workspaceFolder}"]]=] "discovery task" tasks ${index} args)

# Stale and missing editor files, legacy managed profiles and custom content.
find_item(index inputs id boardSelection)
string(JSON picker GET "${stdout}" inputs ${index})
string(JSON damaged SET "${stdout}" inputs ${index} default [["stale:board - Stale board"]])
string(JSON damaged SET "${damaged}" inputs ${index} options [=[["stale:board - Stale board"]]=])
string(JSON damaged SET "${damaged}" tasks ${sync} [[{"label":"Project: Consumer custom task","type":"shell","command":"true"}]])
file(WRITE "${tasks}" "${damaged}")
file(READ "${launch}" profiles)
string(JSON legacy SET "${profiles}" configurations 0 name [["Debug: RP2040 (Pico/Pico W/Zero/Plus)"]])
string(JSON legacy GET "${legacy}" configurations 0)
set(custom [[{"name":"Consumer: Custom debugger","type":"cppdbg","request":"launch"}]])
string(JSON damaged SET "${profiles}" configurations "[${legacy},${custom}]")
file(WRITE "${launch}" "${damaged}")
set(sync_picker ${ide} sync-board-picker --project "${project}")
foreach(mode IN ITEMS stale missing)
  invoke(0 ${sync_picker})
  file(READ "${tasks}" stdout)
  find_item(index inputs id boardSelection)
  json_equals("${stdout}" "${picker}" "restored board picker" inputs ${index})
  find_item(index tasks label "Project: Consumer custom task")
  find_item(index tasks label "Project: Sync board picker")
  expect(folderOpen tasks ${index} runOptions runOn)
  string(JSON without_inputs REMOVE "${stdout}" inputs)
  file(READ "${launch}" stdout)
  string(JSON count LENGTH "${stdout}" configurations)
  foreach(name IN ITEMS "Debug Firmware" "Debug Firmware (RP2350 ARM)" "Debug Firmware (STM32G474 / ST-Link)")
    find_item(index configurations name "Project: ${name}")
    expect([[${workspaceFolder}/.build/firmware.elf]] configurations ${index} executable)
  endforeach()
  json_equals("${stdout}" [=[["board/st_nucleo_g4.cfg"]]=] "STM32 debugger" configurations ${index} configFiles)
  if(mode STREQUAL "stale")
    find_item(index configurations name "Consumer: Custom debugger")
    if(NOT count EQUAL 4)
      message(FATAL_ERROR "Legacy debug profile survived sync")
    endif()
    file(WRITE "${tasks}" "${without_inputs}")
    file(REMOVE "${launch}")
  elseif(NOT count EQUAL 3)
    message(FATAL_ERROR "Missing launch.json was not rebuilt from current profiles")
  endif()
endforeach()
file(SHA256 "${tasks}" tasks_hash)
file(SHA256 "${launch}" launch_hash)
invoke(0 ${sync_picker} --json)
expect(0 changed)
foreach(path IN ITEMS tasks launch)
  file(SHA256 "${${path}}" current)
  if(NOT current STREQUAL ${path}_hash)
    message(FATAL_ERROR "${path} changed on repeated sync")
  endif()
endforeach()

# Variants come from the project header. Neither default nor custom artifact
# roots may be shared by different variants.
file(APPEND "${project}/hal_project_config.h" [=[

#define JH_PROJECT_VARIANTS(X) X(BENCH, "Bench test build", BENCH=1)
]=])
invoke(0 ${dump} "${project}")
absent(cmake cache JH_ARTIFACT_DIR)
absent(cmake cache JH_VARIANT)
string(JSON module GET "${stdout}" module)
invoke(0 ${dump} "${project}" --variant BENCH)
expect("${project}/.build/variants/BENCH" buildDir)
expect("${project}/.build/variants/BENCH" cmake cache JH_ARTIFACT_DIR)
expect(BENCH cmake cache JH_VARIANT)
expect("${module}_BENCH" module)
expect("${module}_BENCH" cmake cache JH_MODULE_NAME)
string(JSON explicit SET "${original}" cmake cache JH_ARTIFACT_DIR "\"${work}/artifacts\"")
file(WRITE "${manifest}" "${explicit}")
invoke(0 ${dump} "${project}" --variant BENCH)
expect("${work}/artifacts/variants/BENCH" cmake cache JH_ARTIFACT_DIR)
invoke(3 ${dump} "${project}" --variant OTHER)
contains("${stderr}" "unknown variant 'OTHER'; known variants: BENCH" "unknown variant")
invoke(0 ide vscode sync --root "${root}" --project "${project}")
file(READ "${tasks}" stdout)
function(check_action action label)
  find_item(index tasks label "Project: ${label} variant: BENCH")
  set(args [=[["build","--project","${workspaceFolder}","--variant","BENCH"]]=])
  string(JSON args SET "${args}" 0 "\"${action}\"")
  json_equals("${stdout}" "${args}" "variant task ${action}" tasks ${index} args)
  if(action STREQUAL "upload")
    expect("Build and upload the BENCH variant: Bench test build." tasks ${index} detail)
  endif()
endfunction()
check_action(build Build)
check_action(upload Upload)
check_action(refresh-intellisense "Refresh IntelliSense")

# A minimal project isolates manifest, header and selection diagnostics from the
# generated editor settings. It has no firmware sources or build products.
set(project "${work}/fixture")
file(MAKE_DIRECTORY "${project}/.vscode")
set(manifest_source ".vscode/jaszczurhal.project.json")
set(local_source ".vscode/jaszczurhal.local.json")
set(manifest "${project}/${manifest_source}")
set(local "${project}/${local_source}")
set(header "${project}/hal_project_config.h")
set(fixture [=[
{
  "project":"Feature value test", "module":"feature_value_test",
  "toolchain":"cmake", "target":"rp2040", "board":"pico",
  "buildDir":"${project}/.build", "cmakeBuildDir":"${project}/.build/cmake",
  "cmake":{
    "sourceDir":"${jhRoot}/cmake/jh_firmware_project",
    "cache":{"JH_PROJECT_DIR":"${project}","JH_MODULE_NAME":"feature_value_test"}
  }
}
]=])
set(config ${dump} "${project}")
set(select ${ide} select-board --project "${project}")
file(WRITE "${header}" "#pragma once\n")

function(check_rejection id)
  contains("${stderr}" "[${id}]" "diagnostic")
  foreach(item IN LISTS ARGN)
    contains("${stderr}" "${item}" "${id}")
  endforeach()
endfunction()

function(invalid_manifest location)
  string(JSON invalid SET "${fixture}" ${ARGN})
  file(WRITE "${manifest}" "${invalid}")
  invoke(3 ${config})
  check_rejection(JH-CFG-MANIFEST "${location}")
endfunction()

invalid_manifest(cmake.cache.JH_EXTRA_DEFINES cmake cache JH_EXTRA_DEFINES [["HAL_ENABLE_WIFI"]])
foreach(action IN ITEMS build upload)
  invoke(3 ${ide} ${action} --project "${project}")
  check_rejection(JH-CFG-MANIFEST cmake.cache.JH_EXTRA_DEFINES)
  if(EXISTS "${project}/.build")
    message(FATAL_ERROR "${action} started a build despite invalid metadata")
  endif()
endforeach()
invalid_manifest(cmake.cache.EXTRA_HAL_DEFINES cmake cache EXTRA_HAL_DEFINES [["HAL_ENABLE_UDP"]])
invalid_manifest(cmake.cache.JH_PROJECT_SOURCES cmake cache JH_PROJECT_SOURCES [["app.c"]])
invalid_manifest(cmake.cache.HAL_ENABLE_WIFI cmake cache HAL_ENABLE_WIFI 1)
invalid_manifest(cmake.cache.HAL_DISABLE_ASSERTS cmake cache HAL_DISABLE_ASSERTS 1)
invalid_manifest(cmake.cache.JH_VARIANT cmake cache JH_VARIANT [["BENCH"]])
invalid_manifest(targetProfiles.rp2350-arm.cmake.cache.EXTRA_HAL_DEFINES targetProfiles
  [[{"rp2350-arm":{"cmake":{"cache":{"EXTRA_HAL_DEFINES":"HAL_ENABLE_TLS"}}}}]])
invalid_manifest("'variants' is not a manifest field" variants [=[[{"id":"bench"}]]=])
invalid_manifest("'example' is not a manifest field" example [[{"targets":["rp2040"]}]])
file(WRITE "${manifest}" "${fixture}")
file(WRITE "${header}" [=[#pragma once
#define JH_PROJECT_VARIANTS(X) \
    X(INVALID, "Invalid", HAL_ENABLE_UDP, HAL_ENABLE_TCP=false)
]=])
invoke(3 ${config} --variant INVALID)
check_rejection(JH-CFG-VALUE HAL_ENABLE_TCP "JH_PROJECT_VARIANTS(INVALID)")
file(WRITE "${header}" [=[#pragma once
#define HAL_ENDPOINT "https://example.invalid/*"
// another marker /*
#define \
 HAL_ENABLE_MQTT /* value follows
the multiline comment */ 0
]=])
invoke(3 ${config})
check_rejection(JH-CFG-VALUE HAL_ENABLE_MQTT "hal_project_config.h:4")
file(WRITE "${header}" [=[#pragma once
#define JH_PROJECT_VARIANTS(X) \
    X(INACTIVE_INVALID, "Not built", HAL_ENABLE_HTTP_SERVER=0)
#define HAL_ENABLE_MQTT
#define HAL_ENABLE_TIME 1 // explicit enabled value
// hidden by a continued line comment \
#define HAL_ENABLE_WIFI 0
]=])
invoke(0 ${config})
json_equals("${stdout}" [=[["HAL_ENABLE_MQTT","HAL_ENABLE_TIME"]]=] "active features" featureResolution requestedFeatures)
file(WRITE "${header}" "#pragma once\n#define HAL_ENABLE_HTTP_CLIENT 1\n#define HAL_DISABLE_ASSERTS\n")
set(stm --target stm32g474 --board nucleo-g474re)
invoke(0 ${config} ${stm})
json_equals("${stdout}" [=[["HAL_DISABLE_ASSERTS","HAL_ENABLE_HTTP_CLIENT"]]=] "HTTP inputs" featureResolution requestedFeatures)
json_strings(features featureResolution resolvedFeatures)
foreach(feature IN ITEMS HAL_DISABLE_ASSERTS HAL_ENABLE_HTTP_CLIENT HAL_ENABLE_NETWORK_CORE HAL_ENABLE_TCP HAL_ENABLE_WIFI)
  if(NOT feature IN_LIST features)
    message(FATAL_ERROR "Missing HTTP dependency ${feature}")
  endif()
endforeach()
string(JSON digest GET "${stdout}" featureResolution resolvedFeaturesDigest)
string(LENGTH "${digest}" size)
if(NOT size EQUAL 64)
  message(FATAL_ERROR "Invalid resolved feature digest ${digest}")
endif()
string(JSON origins GET "${stdout}" featureResolution provenance HAL_DISABLE_ASSERTS)
string(JSON cache GET "${stdout}" cmake cache)
lacks("${cache}" HAL_ENABLE_TCP "computed features in requested inputs")
invoke(0 ${plan} "${project}" ${stm})
string(JSON diagnostics GET "${stdout}" plan preflight)
contains("${diagnostics}" "CYW43 gSPI/lwIP backend profile" "implied network preflight")
contains("${diagnostics}" HAL_ENABLE_TCP "implied network preflight")
file(WRITE "${header}" "#pragma once\n")

# Project, target profile, local selection, registry defaults and explicit CLI
# choices must agree with the cache and report their real source.
function(board_is board source)
  invoke(0 ${config} ${ARGN})
  expect("${board}" board)
  expect("${board}" cmake cache JH_BOARD)
  expect("${source}" _sources board)
  set(stdout "${stdout}" PARENT_SCOPE)
endfunction()

function(invalid_board board source)
  invoke(3 ${config} ${ARGN})
  check_rejection(JH-CFG-BOARD "'${board}'" "${source}")
endfunction()

string(JSON invalid SET "${fixture}" board [["pico-removed"]])
file(WRITE "${manifest}" "${invalid}")
invalid_board(pico-removed "${manifest_source}")
invoke(3 ${select})
invoke(3 ${select} --target rp2040 --board picow)
file(WRITE "${local}" [[{"target":"rp2040","board":"picow"}]])
invalid_board(pico-removed "${manifest_source}")
file(REMOVE "${local}")
string(JSON invalid SET "${fixture}" board [["pico2w"]])
file(WRITE "${manifest}" "${invalid}")
invalid_board(pico2w "${manifest_source}")
file(WRITE "${manifest}" "${fixture}")
board_is(pico "${manifest_source}")
board_is(pico2 "registry:rp2350-arm.defaultBoard" --target rp2350-arm)
invalid_board(pico-removed cli --board pico-removed)
invalid_board(pico2w cli --board pico2w)
file(WRITE "${local}" [[{"target":"rp2350-arm","board":"pico2w"}]])
board_is(pico "${manifest_source}" --target rp2040)
board_is(pico2w "${local_source}")
file(WRITE "${local}" [[{"target":"rp2040","board":"pico-removed"}]])
invalid_board(pico-removed "${local_source}")
invoke(3 ${select})
set(ENV{JH_COMPONENT_PYTHON} "${work}/missing-interpreter")
invoke(0 ${select} --target rp2040 --board picow)
contains("${stderr}" "IntelliSense was not refreshed" "selection without an SDK")
if(EXISTS "${project}/.vscode/c_cpp_properties.json")
  message(FATAL_ERROR "Failed automatic refresh published an editor configuration")
endif()
board_is(picow "${local_source}")
file(REMOVE "${local}")

string(JSON profile SET "${fixture}" targetProfiles
  [[{"rp2040":{"board":"rp2040-zero"},"rp2350-arm":{"board":"pico2w"}}]])
file(WRITE "${manifest}" "${profile}")
board_is(rp2040-zero "${manifest_source} targetProfiles.rp2040")
invoke(0 ${select} --target rp2350-arm)
unset(ENV{JH_COMPONENT_PYTHON})
contains("${stdout}" "board=pico2w" "effective board")
file(READ "${local}" stdout)
absent(board)
board_is(pico2w "${manifest_source} targetProfiles.rp2350-arm")
file(REMOVE "${local}")
string(JSON pinned SET "${profile}" cmake cache JH_BOARD [["pico"]])
string(JSON pinned SET "${pinned}" cmake cache JH_TARGET [["stm32g474"]])
file(WRITE "${manifest}" "${pinned}")
file(APPEND "${header}" "#define JH_PROJECT_VARIANTS(X) X(PINNED, \"Pinned\", PINNED=1)\n")
board_is(rp2040-zero "${manifest_source} targetProfiles.rp2040" --variant PINNED)
expect(rp2040 cmake cache JH_TARGET)
board_is(rp2040-zero "${manifest_source} targetProfiles.rp2040")
board_is(picow cli --board picow)
file(WRITE "${header}" "#pragma once\n")
string(JSON invalid SET "${fixture}" targetProfiles [[{"rp2350-arm":{"board":"pico"}}]])
file(WRITE "${manifest}" "${invalid}")
invalid_board(pico "${manifest_source} targetProfiles.rp2350-arm")
invoke(3 ${select} --target rp2040 --board picow)
check_rejection(JH-CFG-BOARD)
if(EXISTS "${local}")
  message(FATAL_ERROR "Saved a choice despite an incompatible target profile")
endif()

# Expand the target after all selection sources have been considered.
string(JSON linked SET "${fixture}" cmake cache JH_LINK_LIBRARIES
  [["${project}/../Credentials/build/${target}/libCredentials.a"]])
file(WRITE "${manifest}" "${linked}")
function(check_archive target)
  invoke(0 ${config} ${ARGN})
  string(JSON library GET "${stdout}" cmake cache JH_LINK_LIBRARIES)
  slashed(library "${library}")
  cmake_path(NORMAL_PATH library)
  if(NOT library STREQUAL "${work}/Credentials/build/${target}/libCredentials.a")
    message(FATAL_ERROR "${target} expanded to ${library}")
  endif()
endfunction()
check_archive(rp2040)
check_archive(stm32g474 --target stm32g474)
check_archive(esp32s3 --target esp32s3)
file(WRITE "${local}" [[{"target":"rp2350-arm","board":"pico2w"}]])
check_archive(rp2350-arm)
file(REMOVE "${local}")

# A project must consistently refer to one HAL checkout, even when its old
# dispatcher path no longer exists.
set(other "${work}/OtherHAL")
set(settings "${project}/.vscode/settings.json")
file(MAKE_DIRECTORY "${other}/cmake/jh_firmware_project")
file(RELATIVE_PATH own "${project}" "${root}")
file(WRITE "${manifest}" "${fixture}")
file(WRITE "${settings}" "{\"jaszczurhal.root\":\"${own}\"}")
invoke(0 ${config})
file(WRITE "${settings}" [[{"jaszczurhal.root":"../OtherHAL"}]])
invoke(3 ${config})
slashed(stderr "${stderr}")
check_rejection(JH-HAL-ROOT jaszczurhal.root "${other}")
file(REMOVE "${settings}")
function(check_foreign path expected)
  string(JSON foreign SET "${fixture}" cmake sourceDir "\"${path}/cmake/jh_firmware_project\"")
  file(WRITE "${manifest}" "${foreign}")
  invoke(3 ${config})
  slashed(stderr "${stderr}")
  check_rejection(JH-HAL-ROOT cmake.sourceDir "${expected}")
endfunction()
check_foreign("${other}" "${other}")
check_foreign([[${project}/../libraries/JaszczurHAL]] "${work}/libraries/JaszczurHAL")

# The default USB ID is metadata, including for a normally non-USB target.
file(COPY "${root}/boards" "${root}/config" DESTINATION "${other}")
set(target_file "${other}/boards/targets/stm32g474.json")
file(READ "${target_file}" descriptor)
string(JSON descriptor SET "${descriptor}" usbDevice [[{"vid":"0x1234","pid":"0x5678"}]])
file(WRITE "${target_file}" "${descriptor}")
file(WRITE "${manifest}" "${fixture}")
invoke(0 vscode --root "${other}" config-dump --project "${project}" --json ${stm})
expect(4660 identity usbVid)
expect(22136 identity usbPid)

# Resolve each architecture's objdump beside the recorded compiler. Do not
# let a toolchain installed on the developer's host satisfy either lookup.
set(arm "${work}/tools/arm/bin/arm-none-eabi")
set(rv "${work}/tools/riscv/bin/riscv32-unknown-elf")
foreach(stem IN ITEMS "${arm}" "${rv}")
  file(WRITE "${stem}-gcc.exe" "")
  file(WRITE "${stem}-objdump.exe" "")
endforeach()
set(ENV{JH_TEST_WINDOWS_HOST} 1)
set(ENV{JH_WINDOWS_HOST_ENVIRONMENT} "${work}/host.json")
set(ENV{JH_RISCV_TOOLCHAIN_DIR} "${work}/tools/riscv")
file(WRITE "${work}/host.json"
  "{\"buildRoot\":\"${work}/b\",\"tools\":{\"gnu-arm\":\"${arm}-gcc.exe\",\"riscv\":\"${rv}-gcc.exe\"}}")
invoke(0 ${plan} "${project}")
expect("${arm}-objdump.exe" plan objdump)
expect("${work}/b" plan configureEnvironment JH_MANAGED_BUILD_ROOT)
string(JSON tree GET "${stdout}" plan cmakeBuildDir)
slashed(tree "${tree}")
string(FIND "${tree}" "${work}/b/" offset)
if(NOT offset EQUAL 0)
  message(FATAL_ERROR "CMake escaped the managed build root: ${tree}")
endif()
invoke(0 ${plan} "${project}" --target rp2350-riscv)
expect("${rv}-objdump.exe" plan objdump)
unset(ENV{JH_TEST_WINDOWS_HOST})
unset(ENV{JH_RISCV_TOOLCHAIN_DIR})
set(ENV{JH_WINDOWS_HOST_ENVIRONMENT} "${work}/absent.json")

# Cross-check the enumerator against independently resolved configurations,
# board descriptors and bus bindings in all published examples.
set(targets rp2040 rp2350-arm rp2350-riscv stm32g474 esp32s3)
file(GLOB profiles "${root}/boards/profiles/*.json")
foreach(path IN LISTS profiles)
  file(READ "${path}" stdout)
  string(JSON board GET "${stdout}" id)
  json_strings(compatible compatibleTargets)
  foreach(target IN LISTS compatible)
    list(APPEND boards_${target} "${board}")
  endforeach()
endforeach()

function(check_binding feature macro)
  if(header MATCHES "#[ \t]*define[ \t]+HAL_ENABLE_${feature}([ \t\r\n]|$)"
      AND NOT header MATCHES "#[ \t]*define[ \t]+HAL_${macro}[ \t]+[^\r\n]*JH_HW_")
    message(FATAL_ERROR "${name} does not derive ${macro} from device_tree.json")
  endif()
endfunction()
file(GLOB entries RELATIVE "${root}/examples" "${root}/examples/*")
set(projects)
foreach(name IN LISTS entries)
  set(dir "${root}/examples/${name}")
  if(IS_DIRECTORY "${dir}")
    list(APPEND projects "${name}")
    file(READ "${dir}/.vscode/jaszczurhal.project.json" metadata)
    if(name STREQUAL "10_storage" OR name STREQUAL "18_freertos_suite")
      set(stdout "${metadata}")
      if(name STREQUAL "10_storage")
        expect(pico assembly)
      else()
        expect(picow assembly)
      endif()
    endif()
    file(READ "${dir}/hal_project_config.h" header)
    check_binding(GPS GPS_UART_PORT)
    check_binding(SDLOGGER SDLOGGER_SPI_BUS)
    file(READ "${dir}/device_tree.json" tree_${name})
  endif()
endforeach()
list(LENGTH projects count)
if(NOT count EQUAL 30)
  message(FATAL_ERROR "Expected 30 published examples, got ${projects}")
endif()

invoke(0 example list --root "${root}" --json)
set(listed "${stdout}")
invoke(0 feature lint --root "${root}" --input-root "${root}/examples" --effective --json)
json_equals("${stdout}" "[]" "example findings" findings)
string(JSON linted GET "${stdout}" effectiveReport configurations)
string(JSON count LENGTH "${linted}")
string(JSON listed_count LENGTH "${listed}" builds)
if(NOT count EQUAL 188 OR NOT listed_count EQUAL count)
  message(FATAL_ERROR "Expected 188 examples/variants, got ${count} resolved and ${listed_count} listed")
endif()

function(build_key result json field)
  string(JSON project GET "${json}" "${field}")
  string(JSON target GET "${json}" target)
  string(JSON assembly GET "${json}" assembly)
  string(JSON variant GET "${json}" variant)
  set(${result} "${project}:${target}:${assembly}:${variant}" PARENT_SCOPE)
endfunction()

set(surface)
math(EXPR last "${count}-1")
foreach(index RANGE ${last})
  string(JSON item GET "${listed}" builds ${index})
  build_key(key "${item}" example)
  list(APPEND listed_keys "${key}")
  string(JSON stdout GET "${linted}" ${index})
  build_key(key "${stdout}" project)
  list(APPEND resolved_keys "${key}")
  string(JSON name GET "${stdout}" project)
  string(JSON target GET "${stdout}" target)
  string(JSON assembly GET "${stdout}" assembly)
  string(JSON board GET "${stdout}" board)
  string(JSON variant GET "${stdout}" variant)
  if(NOT name IN_LIST projects OR NOT target IN_LIST targets OR NOT board IN_LIST boards_${target})
    message(FATAL_ERROR "Unsupported example, target or board in ${key}: ${board}")
  endif()
  string(JSON declared GET "${tree_${name}}" assemblies "${assembly}")
  json_strings(features resolvedFeatures)
  list(APPEND surface ${features})
  set(stdout "${declared}")
  expect("${board}" board)
  expect("${target}" target)
  list(APPEND builds_${target} "${key}")
  list(APPEND projects_${target} "${name}")
  list(APPEND available_${name}_${variant} "${target}")
endforeach()
list(SORT listed_keys)
list(SORT resolved_keys)
list(REMOVE_DUPLICATES resolved_keys)
if(NOT listed_keys STREQUAL resolved_keys)
  message(FATAL_ERROR "Example list disagrees with effective feature configurations")
endif()

function(check_matrix target expected_projects expected_builds)
  list(REMOVE_DUPLICATES projects_${target})
  list(LENGTH projects_${target} examples)
  list(LENGTH builds_${target} builds)
  if(NOT examples EQUAL expected_projects OR NOT builds EQUAL expected_builds)
    message(FATAL_ERROR "${target} matrix changed: ${examples} projects, ${builds} configurations")
  endif()
  if(target MATCHES "^rp")
    foreach(example IN ITEMS 01_core_runtime 10_storage 18_freertos_suite)
      if(NOT example IN_LIST projects_${target})
        message(FATAL_ERROR "${target} is missing ${example}")
      endif()
    endforeach()
  endif()
endfunction()
check_matrix(rp2040 29 56)
check_matrix(rp2350-arm 28 39)
check_matrix(rp2350-riscv 22 25)
check_matrix(stm32g474 27 42)
check_matrix(esp32s3 23 26)

function(check_targets variable)
  list(REMOVE_DUPLICATES ${variable})
  list(SORT ${variable})
  list(SORT ARGN)
  if(NOT "${${variable}}" STREQUAL "${ARGN}")
    message(FATAL_ERROR "${variable}: expected ${ARGN}, got ${${variable}}")
  endif()
endfunction()
check_targets(available_01_core_runtime_ ${targets})
check_targets(available_18_freertos_suite_NETWORK rp2040 rp2350-arm stm32g474 esp32s3)
check_targets(available_05_serial_gps_SWSERIAL rp2040 rp2350-arm rp2350-riscv)
check_targets(available_26_ble_stream_ rp2040 rp2350-arm stm32g474)

list(REMOVE_DUPLICATES surface)
set(required
  HAL_ENABLE_A7670
  HAL_ENABLE_ADP5360
  HAL_ENABLE_APP_TASK1
  HAL_ENABLE_BH1750
  HAL_ENABLE_BLE
  HAL_ENABLE_BLE_COMMANDS
  HAL_ENABLE_BLE_STREAM
  HAL_ENABLE_BLUETOOTH_A2DP_SINK
  HAL_ENABLE_BLUETOOTH_AVRCP_TARGET
  HAL_ENABLE_BLUETOOTH_CLASSIC
  HAL_ENABLE_BLUETOOTH_GAMEPAD
  HAL_ENABLE_BLUETOOTH_HID_HOST
  HAL_ENABLE_BSD_SOCKETS
  HAL_ENABLE_CJSON
  HAL_ENABLE_CRYPTO
  HAL_ENABLE_DACLESS
  HAL_ENABLE_DHT
  HAL_ENABLE_DISPLAY
  HAL_ENABLE_DS18B20
  HAL_ENABLE_DS3231
  HAL_ENABLE_EXTERNAL_ADC
  HAL_ENABLE_FREERTOS
  HAL_ENABLE_GPS
  HAL_ENABLE_HC595
  HAL_ENABLE_HD44780
  HAL_ENABLE_HTTP_CLIENT
  HAL_ENABLE_HTTP_FILES
  HAL_ENABLE_HTTP_SERVER
  HAL_ENABLE_I2C
  HAL_ENABLE_I2C_SLAVE
  HAL_ENABLE_ILI9341
  HAL_ENABLE_INTERNAL_RTC
  HAL_ENABLE_IRSMALL_DECODER
  HAL_ENABLE_JPEG_AS_BASE64
  HAL_ENABLE_KV
  HAL_ENABLE_LITTLEFS
  HAL_ENABLE_MAX6675
  HAL_ENABLE_MCP23017
  HAL_ENABLE_MCP2515
  HAL_ENABLE_MCP3221
  HAL_ENABLE_MCP4725
  HAL_ENABLE_MCP9600
  HAL_ENABLE_MFRC522
  HAL_ENABLE_MQTT
  HAL_ENABLE_NET_COMMANDS
  HAL_ENABLE_NET_CONSOLE
  HAL_ENABLE_OTA
  HAL_ENABLE_PCA9654E
  HAL_ENABLE_PCF8563
  HAL_ENABLE_PCF8574
  HAL_ENABLE_PGA2311
  HAL_ENABLE_PN532
  HAL_ENABLE_PNG_AS_BASE64
  HAL_ENABLE_RGB_LED
  HAL_ENABLE_RTC
  HAL_ENABLE_SDLOGGER
  HAL_ENABLE_SERIAL_COMMANDS
  HAL_ENABLE_SSD1306
  HAL_ENABLE_SSD16XX
  HAL_ENABLE_STM32G474_FDCAN
  HAL_ENABLE_STMPE610
  HAL_ENABLE_SWSERIAL
  HAL_ENABLE_TIME
  HAL_ENABLE_TLS
  HAL_ENABLE_TSC2007
  HAL_ENABLE_UART
  HAL_ENABLE_WEBSOCKET
  HAL_ENABLE_WIFI
  HAL_ENABLE_WIREGUARD
)
foreach(feature IN LISTS required)
  if(NOT feature IN_LIST surface)
    message(FATAL_ERROR "Active examples lost coverage for ${feature}")
  endif()
endforeach()
