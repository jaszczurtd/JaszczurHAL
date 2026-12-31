cmake_minimum_required(VERSION 3.22)
# jh compile --dry-run: the model and plan of a VS Code firmware build on a
# board path fixture (target profile, tokens, CMake cache arguments, USB
# identity, variant, debug tree, recorded cache keys, stale cache, Windows
# buildRoot and the Python3_EXECUTABLE policy), its configuration errors and
# the device tree and ESP-IDF builds of examples/01_core_runtime. Expected
# values come from the fixture and the tracked registry, read here with
# string(JSON). jh compile --configure-only then runs this CMake with the
# test's generator on a source tree without languages: environment and
# arguments of the configure, whole lines of its interleaved output, the key
# record, forgotten keys, the reset of a stale cache and the failures of the
# step. A build then runs the fixture's firmware target: publication from
# the CMake tree also after a build without work, invalidated artifacts and
# the linker diagnostics of a failed build, the build lock between two runs,
# and the preflight that stops an STM32G474 network build before CMake.
if(NOT EXISTS "${JH}" OR NOT IS_DIRECTORY "${JH_HAL_SOURCE}/boards" OR
   NOT JH_GENERATOR)
  message(FATAL_ERROR "jh_compile needs JH, JH_HAL_SOURCE and JH_GENERATOR")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/cli_helpers.cmake")
file(REMOVE_RECURSE "${JH_WORK}")
file(MAKE_DIRECTORY "${JH_WORK}/cwd")
get_filename_component(root "${JH_HAL_SOURCE}" REALPATH)
get_filename_component(work "${JH_WORK}" REALPATH)
set(project "${work}/proj")
# No host environment unless a check gives one: a missing file reads as {}.
unset(ENV{JH_TEST_WINDOWS_HOST})
set(ENV{JH_WINDOWS_HOST_ENVIRONMENT} "${work}/no-host-environment.json")
unset(ENV{JH_COMPONENT_PYTHON})
unset(ENV{JH_PICOTOOL_EXECUTABLE})
unset(ENV{CMAKE_C_COMPILER_LAUNCHER})
unset(ENV{CMAKE_CXX_COMPILER_LAUNCHER})
# jh passes itself to the configure as JH_EXECUTABLE.
unset(ENV{JH_EXECUTABLE})
unset(ENV{JH_EXECUTABLE_ROOT})
set(ENV{NO_COLOR} 1)
unset(ENV{FORCE_COLOR})
# The fixtures build no ELF objdump could read.
set(ENV{JH_VSCODE_MEMORY_OVERVIEW} 0)

# A Python executable reached through a link resolves to its target.
file(MAKE_DIRECTORY "${work}/bin")
if(CMAKE_HOST_WIN32)
  set(python "${work}/bin/python-real.exe")
  file(WRITE "${python}" "")
  set(python_given "${python}")
else()
  set(python "${work}/bin/python-real")
  file(WRITE "${python}" "#!/bin/sh\nexit 0\n")
  file(CHMOD "${python}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  set(python_given "${work}/bin/python-link")
  file(CREATE_LINK "${python}" "${python_given}" SYMBOLIC)
endif()

function(write_project manifest settings)
  file(MAKE_DIRECTORY "${project}/.vscode")
  file(WRITE "${project}/.vscode/jaszczurhal.project.json" "${manifest}")
  file(WRITE "${project}/.vscode/settings.json" "${settings}")
endfunction()
set(settings "{\n  // JSONC, as VS Code writes it\n  \"jaszczurhal.root\": \"${root}\",\n  \"jaszczurhal.verbose\": false\n}\n")
set(manifest [=[{
  "project": "Fixture",
  "module": "app",
  "toolchain": "cmake",
  "target": "rp2040",
  "board": "pico",
  "buildDir": "${project}/.build",
  "cmakeBuildDir": "${buildDir}/cmake",
  "cmake": {
    "sourceDir": "${jhRoot}/cmake/jh_firmware_project",
    "targets": {"build": "project_firmware"},
    "cache": {
      "JH_PROJECT_DIR": "${project}",
      "JH_MODULE_NAME": "app",
      "FLAG_ON": true,
      "FLAG_OFF": false,
      "SKIPPED": null
    }
  },
  "identity": {"enabled": true, "usbManufacturer": "Maker", "usbProduct": "Fixture",
               "usbVid": "2E8A", "usbPid": 10}
}
]=])
write_project("${manifest}" "${settings}")
file(WRITE "${project}/hal_project_config.h"
  "#define JH_PROJECT_VARIANTS(X) X(EXTRA, \"Extra build\", FIXTURE_EXTRA = 1)\n")

# A plan array with the \\ separators of Windows paths turned into /.
function(plan_list variable)
  json_strings(items plan ${ARGN})
  slashed(items "${items}")
  set(${variable} "${items}" PARENT_SCOPE)
endfunction()
function(has item list what)
  if(NOT "${item}" IN_LIST list)
    message(FATAL_ERROR "${what}: missing ${item} in ${list}")
  endif()
endfunction()
function(text_at expected what)
  string(JSON actual GET "${stdout}" ${ARGN})
  slashed(actual "${actual}")
  if(NOT actual STREQUAL expected)
    message(FATAL_ERROR "${what}: got '${actual}', expected '${expected}'")
  endif()
endfunction()
set(base_args compile --root "${root}" --project "${project}" --python "${python_given}")

# The registry facts of the fixture's target.
file(READ "${root}/boards/targets/rp2040.json" target_json)
string(JSON registry_vid ERROR_VARIABLE no_usb GET "${target_json}" usbDevice vid)

# --- Board path ---
invoke(0 ${base_args} --dry-run --json)
status(HAL_OK)
text_at("rp2040" "target" config target)
text_at("pico" "board" config board)
text_at("${project}/.build" "buildDir" config buildDir)
text_at("${project}/.build/cmake" "cmakeBuildDir" config cmakeBuildDir)
text_at(".vscode/jaszczurhal.project.json" "target source" config _sources target)
text_at("registry:rp2040.build.provider" "toolchain source" config _sources toolchain)
text_at(".vscode/settings.json" "root source" config _sources root)
text_at("${project}" "project dir" config _projectDir)
text_at("${root}/cmake/jh_firmware_project" "source tree" plan sourceDir)
text_at("${project}/.build/cmake/rp2040/pico" "CMake tree" plan cmakeBuildDir)
text_at("${project}/.build" "artifacts" plan artifactDir)
text_at("${project}/.build/.jh-build.lock" "lock" plan lockFile)
text_at("${root}" "jh root" plan configureEnvironment JH_EXECUTABLE_ROOT)
string(JSON reset ERROR_VARIABLE no_reset GET "${stdout}" plan resetCache)
if(NOT no_reset)
  message(FATAL_ERROR "a fresh tree has no cache to reset: ${reset}")
endif()
plan_list(configure configure)
list(GET configure 0 program)
if(NOT program STREQUAL "cmake")
  message(FATAL_ERROR "configure runs ${program}")
endif()
foreach(item "-S" "-B" "-G" "Ninja" "-DFLAG_ON=ON" "-DFLAG_OFF=OFF" "-DJH_TARGET=rp2040"
             "-DJH_BOARD=pico" "-DJH_MODULE_NAME=app" "-DJH_ROOT=${root}"
             "-DJH_PROJECT_DIR=${project}" "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"
             "-DPython3_EXECUTABLE=${python}" "-DJH_CLI_PUBLISH=ON"
             "-DJH_PICOTOOL_EXECUTABLE=${root}/.build/tools/picotool/picotool")
  if(CMAKE_HOST_WIN32 AND item MATCHES "picotool")
    continue()
  endif()
  has("${item}" "${configure}" "configure")
endforeach()
foreach(item IN LISTS configure)
  if(item MATCHES "^-DSKIPPED")
    message(FATAL_ERROR "a null cache value reached the configure: ${item}")
  endif()
endforeach()
# A target with a USB device takes the identity of the manifest.
if(NOT no_usb)
  foreach(item "-DJH_USB_MANUFACTURER=Maker" "-DJH_USB_PRODUCT=Fixture" "-DJH_USB_VID=11914"
               "-DJH_USB_PID=10")
    has("${item}" "${configure}" "identity")
  endforeach()
endif()
# Without a key record every transient key is forgotten, in name order.
set(removed "")
foreach(item IN LISTS configure)
  if(item MATCHES "^-U")
    list(APPEND removed "${item}")
  endif()
endforeach()
set(transient JH_ARTIFACT_DIR JH_EXTRA_INCLUDES JH_EXTRA_LIBRARIES JH_EXTRA_SOURCES
  JH_LINK_LIBRARIES JH_OTA_GENERATION JH_OTA_VERSION JH_PROJECT_RECIPE JH_USB_MANUFACTURER
  JH_USB_PID JH_USB_PRODUCT JH_USB_VID JH_VARIANT)
list(TRANSFORM transient PREPEND "-U")
if(NOT removed STREQUAL transient)
  message(FATAL_ERROR "forgotten keys: ${removed}\nexpected: ${transient}")
endif()
plan_list(keys cacheKeys)
set(expected_keys FLAG_OFF FLAG_ON JH_BOARD JH_MODULE_NAME JH_PROJECT_DIR JH_TARGET
  PICO_SDK_PATH)
if(NOT keys STREQUAL expected_keys)
  message(FATAL_ERROR "recorded keys: ${keys}")
endif()
plan_list(build build)
slashed(build "${build}")
if(NOT build STREQUAL "cmake;--build;${project}/.build/cmake/rp2040/pico;--target;project_firmware")
  message(FATAL_ERROR "build: ${build}")
endif()
plan_list(artifacts artifacts)
if(NOT artifacts STREQUAL "firmware.elf;firmware.bin;firmware.hex;firmware.map;firmware.uf2")
  message(FATAL_ERROR "artifacts: ${artifacts}")
endif()
# The text form prints the commands as jh-vscode --verbose does.
invoke(0 ${base_args} --dry-run)
contains("${stdout}" "+ cmake -S " "text plan")
contains("${stdout}" "+ cmake --build " "text plan")

# --- Recorded keys and a stale cache ---
set(tree "${project}/.build/cmake/rp2040/pico")
file(MAKE_DIRECTORY "${tree}")
file(WRITE "${tree}/.jh-vscode-cache-keys.json" "[\"FLAG_ON\", \"OLD_KEY\", \"JH_VARIANT\"]\n")
file(WRITE "${tree}/CMakeCache.txt"
  "CMAKE_HOME_DIRECTORY:INTERNAL=${work}/elsewhere\nCMAKE_GENERATOR:INTERNAL=Unix Makefiles\n")
invoke(0 ${base_args} --dry-run --json)
plan_list(configure configure)
set(removed "")
foreach(item IN LISTS configure)
  if(item MATCHES "^-U")
    list(APPEND removed "${item}")
  endif()
endforeach()
if(NOT removed STREQUAL "-UJH_VARIANT;-UOLD_KEY")
  message(FATAL_ERROR "forgotten recorded keys: ${removed}")
endif()
text_at("Unix Makefiles" "cached generator" plan resetCache cachedGenerator)
text_at("${work}/elsewhere" "cached source" plan resetCache cachedSource)
text_at("ON" "reset in the project tree" plan resetCache allowed)
file(WRITE "${tree}/CMakeCache.txt"
  "CMAKE_HOME_DIRECTORY:INTERNAL=${root}/cmake/jh_firmware_project\nCMAKE_GENERATOR:INTERNAL=Ninja\n")
invoke(0 ${base_args} --dry-run --json)
string(JSON reset ERROR_VARIABLE no_reset GET "${stdout}" plan resetCache)
if(NOT no_reset)
  message(FATAL_ERROR "a current cache is kept: ${reset}")
endif()
file(REMOVE_RECURSE "${project}/.build")

# The Pico SDK caches the compiler even when PICO_TOOLCHAIN_PATH changes.
# Check that the plan resets the generated CMake tree on a toolchain move.
string(JSON riscv_manifest SET "${manifest}" cmake cache PICO_TOOLCHAIN_PATH
  "\"${project}/new-riscv\"")
write_project("${riscv_manifest}" "${settings}")
invoke(0 ${base_args} --target rp2350-riscv --dry-run --json)
string(JSON riscv_build GET "${stdout}" plan cmakeBuildDir)
file(MAKE_DIRECTORY "${riscv_build}")
file(WRITE "${riscv_build}/CMakeCache.txt"
  "CMAKE_HOME_DIRECTORY:INTERNAL=${root}/cmake/jh_firmware_project\nCMAKE_GENERATOR:INTERNAL=Ninja\nPICO_TOOLCHAIN_PATH:PATH=${project}/old-riscv\n")
invoke(0 ${base_args} --target rp2350-riscv --dry-run --json)
text_at("${project}/old-riscv" "old RISC-V toolchain" plan resetCache cachedToolchain)
text_at("${project}/new-riscv" "new RISC-V toolchain" plan resetCache requestedToolchain)
plan_list(configure configure)
has("-DPICO_TOOLCHAIN_PATH=${project}/new-riscv" "${configure}" "RISC-V configure")
file(REMOVE_RECURSE "${riscv_build}")
write_project("${manifest}" "${settings}")

# --- Debug tree ---
invoke(0 ${base_args} --debug --dry-run --json)
text_at("${project}/.build/cmake/rp2040/pico/debug" "debug tree" plan cmakeBuildDir)
plan_list(configure configure)
has("-DCMAKE_BUILD_TYPE=Debug" "${configure}" "debug configure")
plan_list(build build)
list(GET build 4 target_name)
if(NOT target_name STREQUAL "firmware_debug")
  message(FATAL_ERROR "debug build target: ${target_name}")
endif()

# --- Variant ---
invoke(0 ${base_args} --variant EXTRA --dry-run --json)
text_at("app_EXTRA" "variant module" config module)
text_at("${project}/.build/variants/EXTRA" "variant buildDir" config buildDir)
text_at("${project}/.build/cmake/variants/EXTRA" "variant cmakeBuildDir" config cmakeBuildDir)
text_at("cli" "variant source" config _sources variant)
text_at("${project}/.build/cmake/variants/EXTRA/rp2040/pico" "variant tree" plan cmakeBuildDir)
plan_list(configure configure)
foreach(item "-DJH_VARIANT=EXTRA" "-DJH_MODULE_NAME=app_EXTRA"
             "-DJH_ARTIFACT_DIR=${project}/.build/variants/EXTRA")
  has("${item}" "${configure}" "variant configure")
endforeach()
invoke(0 ${base_args} --variant EXTRA --neutral-identity --dry-run --json)
set(neutral "${project}/.build/variants/EXTRA/neutral_identity")
text_at("${neutral}" "neutral artifact directory" plan artifactDir)
text_at("${project}/.build/variants/EXTRA/.jh-build.lock" "neutral lock" plan lockFile)
text_at("${root}/cmake/jh_firmware_project" "neutral source" plan sourceDir)
text_at("${neutral}/firmware.uf2" "neutral UF2" config artifacts uf2)
text_at("firmware" "neutral build ignores the project's target" plan build 4)
plan_list(configure configure)
foreach(item "-DJH_BOARD=pico" "-DJH_TARGET=rp2040"
             "-DJH_ASSEMBLY="
             "-DJH_PROJECT_DIR=${root}/vscode/neutral_fw/rp_pico"
             "-DJH_MODULE_NAME=neutral_identity")
  has("${item}" "${configure}" "neutral configure")
endforeach()
foreach(item "-DJH_VARIANT=" "-DJH_USB_PRODUCT=" "-DJH_USB_VID=")
  lacks("${configure}" "${item}" "neutral configure")
endforeach()
invoke(2 ${base_args} --variant NOPE --dry-run --json)
text_at("unknown variant 'NOPE'; known variants: EXTRA" "unknown variant" message)

# --- Python3_EXECUTABLE from JH_COMPONENT_PYTHON ---
set(ENV{JH_COMPONENT_PYTHON} "${python_given}")
invoke(0 compile --root "${root}" --project "${project}" --dry-run --json)
plan_list(configure configure)
has("-DPython3_EXECUTABLE=${python}" "${configure}" "JH_COMPONENT_PYTHON")
set(ENV{JH_COMPONENT_PYTHON} "${work}/bin/missing-python")
invoke(2 compile --root "${root}" --project "${project}" --dry-run --json)
string(JSON message GET "${stdout}" message)
contains("${message}" "Python3_EXECUTABLE" "missing interpreter")
unset(ENV{JH_COMPONENT_PYTHON})

# --- Windows buildRoot: the variant has its own tree there ---
file(MAKE_DIRECTORY "${work}/tools/cmake/bin" "${work}/tools/ninja"
  "${work}/tools/pico tool")
file(WRITE "${work}/host-environment.json" "{\"buildRoot\": \"${work}/winroot\", \"tools\": {\"cmake\": \"${work}/tools/cmake/bin/cmake\", \"ninja\": \"${work}/tools/ninja/ninja\", \"picotool\": \"${work}/tools/pico tool/picotool\", \"git\": \"\"}}\n")
set(ENV{JH_TEST_WINDOWS_HOST} 1)
set(ENV{JH_WINDOWS_HOST_ENVIRONMENT} "${work}/host-environment.json")
# The tree key hashes the project path in ntpath.normcase form on Windows.
set(normalized "${project}")
set(separator ":")
if(CMAKE_HOST_WIN32)
  execute_process(
    COMMAND "${JH_TEST_PYTHON}" -X utf8 -c
      "import os, sys; print(os.path.normcase(sys.argv[1]))" "${project}"
    OUTPUT_VARIABLE normalized OUTPUT_STRIP_TRAILING_WHITESPACE
    ENCODING UTF-8 COMMAND_ERROR_IS_FATAL ANY)
  set(separator ";")
endif()
string(SHA256 digest "${normalized}")
string(SUBSTRING "${digest}" 0 12 digest)
set(key "proj-${digest}")
invoke(0 ${base_args} --dry-run --json)
text_at("${work}/winroot/${key}/cmake/rp2040/pico" "buildRoot tree" plan cmakeBuildDir)
text_at("${work}/winroot" "managed root" plan configureEnvironment JH_MANAGED_BUILD_ROOT)

# The data uploader must validate the completed managed build rather than
# a stale cache under the project's .build. An explicit path still wins.
set(managed_tree "${work}/winroot/${key}/cmake/rp2040/pico")
set(local_tree "${project}/.build/stale-flash-data")
function(flash_data_build directory address)
  file(MAKE_DIRECTORY "${directory}")
  file(WRITE "${directory}/CMakeCache.txt"
    "JH_PROJECT_DIR:PATH=${project}\nJH_ASSEMBLY:STRING=pico\nJH_TARGET:STRING=rp2040\n")
  file(WRITE "${directory}/firmware.elf.map" [=[Memory Configuration
FLASH 0x10000000 0x3fe000 xr
Linker script and memory map
0x10000000 __jh_flash_device_start = __flash_binary_start
0x00400000 __jh_flash_device_size = 0x400000
0x10080020 PROVIDE (__flash_binary_end = .)
]=])
  file(WRITE "${directory}/jh_flash_data.json"
    "{\"file\":\"fixture.whx\",\"address\":${address},\"flashSize\":4194304,\"reservedTailSize\":8192}\n")
endfunction()
flash_data_build("${managed_tree}" 270536704)
flash_data_build("${local_tree}" 270532608)
file(WRITE "${project}/fixture.whx" "flash data fixture")
set(write_args firmware write --root "${root}" --project "${project}"
  --assembly pico --tool "${JH}" --dry-run --json)
invoke(0 ${write_args})
text_at(270536704 "flash data address from managed build" address)
invoke(0 ${write_args} --build-dir "${local_tree}")
text_at(270532608 "flash data address from explicit build" address)
file(REMOVE_RECURSE "${managed_tree}")
invoke(2 ${write_args})
text_at("HAL_ENOENT" "missing managed build does not use a stale project build" status)
file(REMOVE_RECURSE "${local_tree}")
file(REMOVE "${project}/fixture.whx")

invoke(0 ${base_args} --variant EXTRA --neutral-identity --dry-run --json)
text_at("${work}/winroot/${key}/cmake/neutral_identity/variants/EXTRA/rp2040/pico"
  "neutral managed tree" plan cmakeBuildDir)
text_at("${work}/winroot/${key}/cmake/rp2040/pico"
  "ordinary tree protected during the neutral build" plan projectBuildDirs cmake)
invoke(0 ${base_args} --dry-run --json)
string(JSON path GET "${stdout}" plan configureEnvironment PATH)
slashed(path "${path}")
string(FIND "${path}" "${work}/tools/cmake/bin${separator}${work}/tools/ninja${separator}" at)
if(NOT at EQUAL 0)
  message(FATAL_ERROR "tool directories lead PATH: ${path}")
endif()
plan_list(configure configure)
list(GET configure 0 program)
if(NOT program STREQUAL "${work}/tools/cmake/bin/cmake")
  message(FATAL_ERROR "configure runs ${program}")
endif()
has("-DCMAKE_MAKE_PROGRAM=${work}/tools/ninja/ninja" "${configure}" "managed Ninja")
has("-DJH_PICOTOOL_EXECUTABLE=${work}/tools/pico tool/picotool" "${configure}" "managed picotool")

string(JSON windows_manifest SET "${manifest}" cmake generator "\"Unix Makefiles\"")
string(JSON windows_manifest SET "${windows_manifest}" cmake cache JH_EXTRA_INCLUDES
  [=["include one;include two"]=])
string(JSON windows_manifest SET "${windows_manifest}" cmake cache JH_EXTRA_SOURCES
  [=["C:\\development\\fixture.cpp;D:\\consumer path\\extra.cpp"]=])
string(JSON windows_manifest SET "${windows_manifest}" identity usbProduct "\"Fixture with spaces\"")
string(JSON windows_manifest SET "${windows_manifest}" identity usbVid "\"cafe\"")
string(JSON windows_manifest SET "${windows_manifest}" identity usbPid 4660)
write_project("${windows_manifest}" "${settings}")
set(ENV{CMAKE_C_COMPILER_LAUNCHER} "C:/cache tools/ccache.exe")
set(ENV{CMAKE_CXX_COMPILER_LAUNCHER} "C:/cache tools/ccache.exe")
invoke(0 ${base_args} --port "COM17" --dry-run --json)
text_at("COM17" "resolved upload port" config upload port)
text_at("Unix Makefiles" "explicit generator" plan configure 6)
plan_list(configure configure)
if(NOT no_usb)
  has("-DJH_USB_PRODUCT=Fixture with spaces" "${configure}" "USB product")
  has("-DJH_USB_VID=51966" "${configure}" "explicit USB VID")
  has("-DJH_USB_PID=4660" "${configure}" "explicit USB PID")
endif()
foreach(language C CXX)
  has("-DCMAKE_${language}_COMPILER_LAUNCHER=C:/cache tools/ccache.exe"
    "${configure}" "managed compiler launcher")
endforeach()
string(JSON count LENGTH "${stdout}" plan configure)
math(EXPR last "${count} - 1")
set(includes_found FALSE)
set(sources_found FALSE)
foreach(index RANGE 0 ${last})
  string(JSON argument GET "${stdout}" plan configure ${index})
  if(argument STREQUAL "-DJH_EXTRA_INCLUDES=include one;include two")
    set(includes_found TRUE)
  elseif(argument STREQUAL "-DJH_EXTRA_SOURCES=C:/development/fixture.cpp;D:/consumer path/extra.cpp")
    set(sources_found TRUE)
  endif()
endforeach()
if(NOT includes_found OR NOT sources_found)
  message(FATAL_ERROR "Windows cache paths with semicolons must be normalized and stay in a single argument: ${configure}")
endif()
unset(ENV{CMAKE_C_COMPILER_LAUNCHER})
unset(ENV{CMAKE_CXX_COMPILER_LAUNCHER})
write_project("${manifest}" "${settings}")
invoke(0 ${base_args} --target stm32g474 --board nucleo-g474re --dry-run --json)
plan_list(stm32_configure configure)
has("-DPython3_EXECUTABLE=${python}" "${stm32_configure}" "STM32 Python interpreter")
foreach(rp_only [=["-DJH_USB_]=] [=["-DJH_PICOTOOL_EXECUTABLE=]=] [=["-DJH_CLI_PUBLISH=]=])
  lacks("${stdout}" "${rp_only}" "RP-only cache argument in the STM32 recipe")
endforeach()
invoke(0 ${base_args} --variant EXTRA --dry-run --json)
text_at("${work}/winroot/${key}/cmake/variants/EXTRA/rp2040/pico" "buildRoot variant tree"
  plan cmakeBuildDir)
unset(ENV{JH_TEST_WINDOWS_HOST})
set(ENV{JH_WINDOWS_HOST_ENVIRONMENT} "${work}/no-host-environment.json")

# Path.relative_to ignores case on Windows: a variant moves an artifact whose
# buildDir prefix differs only in case and keeps the rest as written. Other
# hosts compare case.
string(JSON case_manifest SET "${manifest}" artifacts
  "{\"elf\": \"${project}/.BUILD/Variant.elf\"}")
write_project("${case_manifest}" "${settings}")
set(ENV{JH_TEST_WINDOWS_HOST} 1)
invoke(0 ${base_args} --variant EXTRA --dry-run --json)
text_at("${project}/.build/variants/EXTRA/Variant.elf" "variant artifact in another case"
  config artifacts elf)
unset(ENV{JH_TEST_WINDOWS_HOST})
if(NOT CMAKE_HOST_WIN32)
  invoke(0 ${base_args} --variant EXTRA --dry-run --json)
  text_at("${project}/.BUILD/Variant.elf" "variant artifact on a case-sensitive host"
    config artifacts elf)
endif()
write_project("${manifest}" "${settings}")

# --- Configuration errors ---
invoke(2 ${base_args} --dry-run --configure-only --json)
text_at("compile takes --dry-run or --configure-only, not both" "both modes" message)
invoke(2 ${base_args} --board nucleo-g474re --dry-run --json)
string(JSON message GET "${stdout}" message)
contains("${message}" "[JH-CFG-BOARD] cli: board 'nucleo-g474re' belongs to stm32g474, not to target rp2040; rp2040 boards: "
  "board of another target")
invoke(2 ${base_args} --assembly pico --dry-run --json)
string(JSON message GET "${stdout}" message)
slashed(message "${message}")
contains("${message}" "[JH-HW-ASSEMBLY] --assembly: assembly 'pico' needs ${project}/device_tree.json"
  "assembly without a device tree")
string(REPLACE "\"SKIPPED\": null" "\"HAL_ENABLE_WIFI\": \"1\"" with_feature "${manifest}")
write_project("${with_feature}" "${settings}")
invoke(2 ${base_args} --dry-run --json)
string(JSON message GET "${stdout}" message)
contains("${message}" "[JH-CFG-MANIFEST]" "feature in the manifest")
string(REPLACE "\"2E8A\"" "\"zzzz\"" bad_vid "${manifest}")
write_project("${bad_vid}" "${settings}")
invoke(2 ${base_args} --dry-run --json)
text_at("invalid USB identity configuration: usbVid must be an integer or a USB hexadecimal identifier"
  "invalid USB ID" message)
write_project("${manifest}" "{\"jaszczurhal.root\": \"${work}\"}\n")
invoke(2 ${base_args} --dry-run --json)
string(JSON message GET "${stdout}" message)
contains("${message}" "[JH-HAL-ROOT] .vscode/settings.json: jaszczurhal.root is " "foreign root")
invoke(2 compile --root "${root}" --project "${work}/missing" --dry-run --json)
string(JSON message GET "${stdout}" message)
contains("${message}" "project directory does not exist: " "missing project")
foreach(action IN ITEMS config-dump ota-discover)
  invoke(2 ide ${action} --root "${root}" --json)
  invoke(3 ide ${action} --root "${root}" --project "${work}/missing" --json)
endforeach()
foreach(action IN ITEMS build build-debug debug refresh-intellisense)
  invoke(2 ide ${action} --root "${root}" --json)
  invoke(3 ide ${action} --root "${root}" --project "${work}/missing" --json)
  string(JSON message GET "${stdout}" message)
  contains("${message}" "project directory does not exist: " "missing project for IDE action")
endforeach()

# The editor model does not resolve an SDK or a build interpreter. The
# board on the ESP-IDF path supplies USB identity and the required feature.
set(dump_project "${work}/ESP configuration")
file(MAKE_DIRECTORY "${dump_project}/.vscode")
file(WRITE "${dump_project}/.vscode/jaszczurhal.project.json" [=[{
  "schemaVersion": 1,
  "project": "ESP32-S3 config dump test",
  "module": "esp32s3_config_dump_test",
  "target": "esp32s3",
  "board": "waveshare-esp32-s3-zero",
  "espIdf": {"runner": "tools/flash.py"}
}]=])
set(ENV{JH_COMPONENT_PYTHON} "${work}/missing/python")
invoke(0 ide config-dump --root "${root}" --project "${dump_project}" --json)
unset(ENV{JH_COMPONENT_PYTHON})
text_at("esp-idf" "ESP editor toolchain" toolchain)
text_at("registry:esp32s3.build.provider" "ESP provider" _sources espIdf)
text_at("jh" "ESP default builder" espIdf builder)
text_at("tools/flash.py" "ESP configured runner" espIdf runner)
text_at("registry:esp32s3.boards.waveshare-esp32-s3-zero.programming.usb"
  "ESP identity source" _sources identity)
json_equals("${stdout}" [=[{"enabled":true,"usbVid":12346,"usbPid":4097}]=] "ESP identity" identity)
json_equals("${stdout}" "[]" "ESP requested features" featureResolution requestedFeatures)
json_equals("${stdout}" [=[["HAL_ENABLE_FREERTOS"]]=] "ESP required features"
  featureResolution resolvedFeatures)
json_equals("${stdout}" [=[{"HAL_ENABLE_FREERTOS":["target:esp32s3:requiredFeatures[0]"]}]=]
  "ESP feature provenance" featureResolution provenance)

invoke(0 ide config-dump --root "${root}" --project "${dump_project}")
contains("${stdout}" "toolchain: esp-idf" "human project model")
contains("${stdout}" "registry:esp32s3.build.provider" "human model provenance")
lacks("${stdout}" "_sources:" "human model omits internal metadata")

invoke(0 ide resolve-selection --root "${root}" --project "${dump_project}"
  --target esp32s3 --json)
status(HAL_OK)
text_at("waveshare-esp32-s3-zero" "default board of the selected target" board)
invoke(3 ide resolve-selection --root "${root}" --project "${dump_project}"
  --target esp32s3 --board removed-board --json)
contains("${stderr}" "removed-board" "reject an unknown selection")
invoke(3 ide resolve-selection --root "${root}" --project "${dump_project}"
  --target nosuch --json)
status(HAL_ECONFIG)
text_at("[JH-CFG-TARGET] unknown target 'nosuch'" "unknown target in the resolver" message)

set(picker "${work}/terminal picker")
file(MAKE_DIRECTORY "${picker}/.vscode")
file(WRITE "${picker}/.vscode/jaszczurhal.project.json" [=[{
  "module":"picker", "toolchain":"cmake",
  "cmake":{"sourceDir":"${project}", "targets":{"compileDb":"picker_db"}},
  "target": "rp2040", "board": "pico",
  "targetProfiles": {"rp2350-arm": {"board": "pico2w"}}
}]=])
file(WRITE "${picker}/hal_project_config.h" "#pragma once\n")
file(WRITE "${picker}/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.22)
project(picker NONE)
if(JH_ASSEMBLY)
  set(JH_BOARD "${JH_ASSEMBLY}")
endif()
file(WRITE "${CMAKE_BINARY_DIR}/compile_commands.json"
  "[{\"file\":\"${JH_TARGET}-${JH_BOARD}.c\"}]\n")
add_custom_target(picker_db COMMAND "${CMAKE_COMMAND}" -E touch "${CMAKE_SOURCE_DIR}/refreshed")
]=])
set(ENV{JH_COMPONENT_PYTHON} "${python_given}")
set(picker_cpp "${picker}/.vscode/c_cpp_properties.json")
function(check_picker_database_path path)
  file(READ "${picker_cpp}" cpp)
  string(JSON selected GET "${cpp}" configurations 0 compileCommands)
  slashed(selected "${selected}")
  if(NOT selected STREQUAL "${picker}/.build/${path}compile_commands.json")
    message(FATAL_ERROR "The editor uses another database: ${cpp}")
  endif()
endfunction()
function(check_picker_database path file)
  check_picker_database_path("${path}")
  if(NOT EXISTS "${picker}/refreshed")
    message(FATAL_ERROR "The picker did not refresh the database")
  endif()
  file(REMOVE "${picker}/refreshed")
  file(READ "${picker}/.build/${path}compile_commands.json" db)
  string(JSON actual GET "${db}" 0 file)
  if(NOT actual STREQUAL file)
    message(FATAL_ERROR "Unexpected compiler selection: ${actual} instead of ${file}")
  endif()
endfunction()
set(picker_state "${picker}/.vscode/jaszczurhal.local.json")
set(picker_args ide select-board --root "${root}" --project "${picker}")
# The local settings without the checksum that belongs to the C/C++ file.
function(read_picker_state result)
  file(READ "${picker_state}" local)
  file(SHA256 "${picker_cpp}" written)
  string(JSON recorded GET "${local}" intelliSenseSha256)
  if(NOT recorded STREQUAL written)
    message(FATAL_ERROR "The checksum ${recorded} does not belong to the C/C++ file")
  endif()
  string(JSON local REMOVE "${local}" intelliSenseSha256)
  set(${result} "${local}" PARENT_SCOPE)
endfunction()
function(interactive_picker input expected)
  file(WRITE "${work}/picker-input" "${input}\n")
  execute_process(COMMAND "${JH}" ${picker_args} --interactive
    WORKING_DIRECTORY "${work}/cwd" INPUT_FILE "${work}/picker-input"
    OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE code)
  if(NOT code STREQUAL "${expected}")
    message(FATAL_ERROR "Interactive board selection '${input}': expected ${expected}, got ${code}\n${out}\n${err}")
  endif()
  set(stderr "${err}" PARENT_SCOPE)
endfunction()
invoke(3 ${picker_args} --selection "nosuch:pico")
contains("${stderr}" "unknown target 'nosuch'" "invalid picker target")
invoke(3 ${picker_args} --selection " - Label")
contains("${stderr}" "unknown target '-'" "picker label without a valid target")
invoke(3 ${picker_args} --target rp2350)
contains("${stderr}" "unknown target 'rp2350'" "incomplete RP2350 target")
interactive_picker("rp240:pico" 3)
contains("${stderr}" "unknown target 'rp240'" "invalid interactive target")
if(EXISTS "${picker_state}" OR EXISTS "${picker}/.gitignore")
  message(FATAL_ERROR "An unknown target created local settings or an ignore rule")
endif()
file(WRITE "${picker_state}" [=[{"uploadPort":"COM8","editorNote":"päst"}]=])
invoke(0 ${picker_args} --selection "rp2350-arm - Raspberry Pi RP2350")
contains("${stdout}" "board=pico2w" "target-only selection follows targetProfiles")
check_picker_database("" "rp2350-arm-pico2w.c")
read_picker_state(local)
json_equals("${local}" [=[{"uploadPort":"COM8","editorNote":"päst","target":"rp2350-arm"}]=]
  "target selection keeps local settings without pinning a board")
file(SHA256 "${picker_state}" before_picker)
invoke(3 ${picker_args} --selection "rp2040:removed-board - Invalid")
invoke(3 ${picker_args} --target nosuch --board pico)
invoke(2 ${picker_args} --interactive --json)
invoke(0 ${picker_args} --json)
interactive_picker("q" 0)
if(EXISTS "${picker}/refreshed")
  message(FATAL_ERROR "The picker ran the build without making a selection")
endif()
file(SHA256 "${picker_state}" after_picker)
if(NOT before_picker STREQUAL after_picker)
  message(FATAL_ERROR "A rejected board selection changed the local state")
endif()
interactive_picker("rp2040:picow" 0)
check_picker_database("" "rp2040-picow.c")
read_picker_state(local)
json_equals("${local}" [=[{"uploadPort":"COM8","editorNote":"päst","target":"rp2040","board":"picow"}]=]
  "interactive selection saved the chosen board")
invoke(2 ide monitor --root "${root}" --project "${picker}" --baud invalid)
contains("${stderr}" "--baud requires an integer" "editor monitor usage error")

file(COPY "${root}/examples/01_core_runtime/device_tree.json" DESTINATION "${picker}")
file(WRITE "${picker}/.vscode/jaszczurhal.project.json" [=[{
  "module":"picker", "toolchain":"cmake", "assembly":"pico",
  "buildDir":"${project}/.build", "cmakeBuildDir":"${buildDir}/cmake",
  "cmake":{"sourceDir":"${project}", "targets":{"compileDb":"picker_db"}}
}]=])
invoke(0 vscode --root "${root}" select-board --project "${picker}"
  --selection "pico2-arm - rp2350-arm/pico2" --json)
status(HAL_OK)
text_at("ide.select-board" "selection result" command)
text_at("ON" "successful automatic refresh" intelliSenseRefreshed)
check_picker_database("rp2350-arm/pico2-arm/" "rp2350-arm-pico2-arm.c")
interactive_picker("pico" 0)
check_picker_database("rp2040/pico/" "rp2040-pico.c")
file(SHA256 "${picker_cpp}" before_refresh)
set(ENV{JH_COMPONENT_PYTHON} "${work}/missing-interpreter")
invoke(0 ${picker_args} --assembly pico2-arm --json)
status(HAL_OK)
text_at("pico2-arm" "board saved without build tools" assembly)
text_at("OFF" "failed automatic refresh" intelliSenseRefreshed)
file(SHA256 "${picker_cpp}" after_refresh)
if(NOT before_refresh STREQUAL after_refresh OR EXISTS "${picker}/refreshed")
  message(FATAL_ERROR "A failed refresh changed the last working editor settings")
endif()
set(ENV{JH_COMPONENT_PYTHON} "${python_given}")

# An automatic refresh replaces the file of the last refresh and nothing else.
function(picker_keeps_settings description)
  file(SHA256 "${picker_cpp}" before)
  invoke(0 ${picker_args} --assembly pico2-arm --json)
  status(HAL_OK)
  text_at("OFF" "${description}" intelliSenseRefreshed)
  contains("${stderr}" "kept a .vscode/c_cpp_properties.json" "${description}")
  contains("${stderr}" "it replaces .vscode/c_cpp_properties.json" "${description}")
  file(SHA256 "${picker_cpp}" after)
  if(NOT before STREQUAL after)
    message(FATAL_ERROR "The picker changed the ${description}")
  endif()
endfunction()
function(picker_replaces_settings description)
  invoke(0 ${picker_args} --assembly pico2-arm --json)
  status(HAL_OK)
  text_at("ON" "${description}" intelliSenseRefreshed)
  file(REMOVE "${picker}/refreshed")
  check_picker_database_path("rp2350-arm/pico2-arm/")
endfunction()
file(READ "${picker_cpp}" generated)
file(COPY_FILE "${picker_cpp}" "${picker}/generated.json")
file(WRITE "${picker}/own_commands.json" "[]\n")
string(REGEX REPLACE "(\"compileCommands\": *)\"[^\"]*\"" "\\1\"${picker}/own_commands.json\""
  edited "${generated}")
if(edited STREQUAL generated)
  message(FATAL_ERROR "The test did not change the compile database: ${generated}")
endif()
file(WRITE "${picker_cpp}" "${edited}")
picker_keeps_settings("settings with one changed path")
file(WRITE "${picker_cpp}" [[{"configurations":[],"custom":true}]])
picker_keeps_settings("settings of the user")
file(COPY_FILE "${picker}/generated.json" "${picker_cpp}")
picker_replaces_settings("settings changed back")
invoke(0 ide refresh-intellisense --root "${root}" --project "${picker}" --assembly pico --json)
picker_replaces_settings("settings of a manual refresh")
file(REMOVE "${picker_cpp}")
picker_replaces_settings("missing settings")
file(READ "${picker_state}" local)
string(JSON local REMOVE "${local}" intelliSenseSha256)
file(WRITE "${picker_state}" "${local}")
file(COPY_FILE "${picker}/generated.json" "${picker_cpp}")
picker_keeps_settings("settings without a checksum")
invoke(0 ${picker_args} --assembly pico --json)
text_at("ON" "settings that are already right" intelliSenseRefreshed)
unset(ENV{JH_COMPONENT_PYTHON})

# --- Device tree: buildDir of targetProfiles and the local assembly ---
set(dt "${work}/dt")
file(MAKE_DIRECTORY "${dt}/.vscode")
file(COPY "${root}/examples/01_core_runtime/device_tree.json"
  "${root}/examples/01_core_runtime/hal_project_config.h" DESTINATION "${dt}")
file(WRITE "${dt}/.vscode/settings.json" "${settings}")
file(WRITE "${dt}/.vscode/jaszczurhal.project.json" [=[{
  "project": "Fixture", "module": "dt", "toolchain": "cmake", "assembly": "pico",
  "buildDir": "${project}/.build", "cmakeBuildDir": "${buildDir}/cmake",
  "targetProfiles": {"rp2040": {"buildDir": "${project}/custom"}},
  "cmake": {"sourceDir": "${jhRoot}/cmake/jh_firmware_project",
            "cache": {"JH_PROJECT_DIR": "${project}"}}
}
]=])
set(dt_args compile --root "${root}" --project "${dt}" --python "${python_given}")
invoke(0 ${dt_args} --dry-run --json)
text_at("${dt}/custom/rp2040/pico" "targetProfiles buildDir" config buildDir)
text_at("${dt}/custom/rp2040/pico" "assembly root" config _assemblyBuildDir)
text_at("${dt}/custom/rp2040/pico/cmake" "tree in the assembly directory" plan cmakeBuildDir)
string(JSON kept ERROR_VARIABLE dropped GET "${stdout}" config targetProfiles rp2040 buildDir)
if(NOT dropped)
  message(FATAL_ERROR "the targetProfiles buildDir stays in the model: ${kept}")
endif()
text_at("device_tree.json assemblies.pico (.vscode/jaszczurhal.project.json)"
  "manifest assembly" config _sources assembly)
file(WRITE "${dt}/.vscode/jaszczurhal.local.json" "{\"assembly\": \"pico2-arm\"}\n")
invoke(0 ${dt_args} --dry-run --json)
text_at("rp2350-arm" "local assembly target" config target)
text_at("device_tree.json assemblies.pico2-arm (.vscode/jaszczurhal.local.json)"
  "local assembly" config _sources assembly)
text_at("${dt}/.build/rp2350-arm/pico2-arm" "default base" config buildDir)
file(WRITE "${dt}/.vscode/jaszczurhal.local.json" "{\"assembly\": \"ghost\"}\n")
invoke(2 ${dt_args} --dry-run --json)
string(JSON message GET "${stdout}" message)
slashed(message "${message}")
contains("${message}" "[JH-HW-ASSEMBLY] ${dt}/device_tree.json:/: .vscode/jaszczurhal.local.json selects assembly 'ghost', which the device tree does not declare; known: ["
  "undeclared stored assembly")
invoke(0 ${dt_args} --assembly nucleo --dry-run --json)
text_at("stm32g474" "explicit assembly over the local one" config target)

# --- Device tree and ESP-IDF builds of an example ---
set(example "${root}/examples/01_core_runtime")
set(example_build "${root}/.build/examples/01_core_runtime")
invoke(0 compile --root "${root}" --project "${example}" --assembly pico --python "${python_given}"
  --dry-run --json)
text_at("pico" "assembly" config assembly)
text_at("rp2040" "assembly target" config target)
text_at("device_tree.json assemblies.pico (cli)" "assembly source" config _sources assembly)
text_at("${example_build}/rp2040/pico/cmake" "assembly tree" plan cmakeBuildDir)
plan_list(configure configure)
has("-DJH_ASSEMBLY=pico" "${configure}" "assembly configure")
foreach(item IN LISTS configure)
  if(item MATCHES "^-DJH_BOARD=")
    message(FATAL_ERROR "a device tree build names no board: ${item}")
  endif()
endforeach()
invoke(0 compile --root "${root}" --project "${example}" --assembly esp32s3-zero --dry-run --json)
text_at("esp-idf" "ESP toolchain" plan toolchain)
plan_list(esp build)
list(SUBLIST esp 1 -1 esp)
slashed(esp "${esp}")
set(expected esp build --root "${root}" --project "${example}" --target esp32s3 --assembly
  esp32s3-zero --output "${example_build}/esp32s3/esp32s3-zero")
if(NOT esp STREQUAL expected)
  message(FATAL_ERROR "jh esp build: ${esp}\nexpected: ${expected}")
endif()
# The Windows launcher can supply its interpreter without python on PATH.
# --python replaces JH_COMPONENT_PYTHON with its links resolved, as for
# Python3_EXECUTABLE of a CMake build.
# A variant must be passed by name exactly once, with its expansion left to jh esp.
file(WRITE "${work}/bin/component-python" "")
set(ENV{JH_COMPONENT_PYTHON} "${work}/bin/component-python")
invoke(0 compile --root "${root}" --project "${example}" --assembly esp32s3-zero
  --variant CAPTURE --python "${python_given}" --compile-db --dry-run --json)
unset(ENV{JH_COMPONENT_PYTHON})
text_at("${python}" "ESP host interpreter" plan buildEnvironment JH_COMPONENT_PYTHON)
text_at("${example_build}/esp32s3/esp32s3-zero/variants/CAPTURE/compile_commands.json"
  "ESP compile database path" plan compileDatabase)
set(variant_manifest "${example_build}/esp32s3/esp32s3-zero/variants/CAPTURE/jh_esp_idf_artifacts.json")
text_at("${variant_manifest}" "ESP variant manifest path" config espIdf artifactManifest)
text_at("${variant_manifest}" "ESP planned artifact manifest" plan artifactManifest)
foreach(step build artifacts flash)
  plan_list(esp ${step})
  list(SUBLIST esp 1 -1 esp)
  set(expected esp ${step} --root "${root}" --project "${example}" --target esp32s3
    --assembly esp32s3-zero --output "${example_build}/esp32s3/esp32s3-zero/variants/CAPTURE"
    --variant CAPTURE)
  if(NOT esp STREQUAL expected)
    message(FATAL_ERROR "jh esp ${step}: ${esp}\nexpected: ${expected}")
  endif()
endforeach()
# Feed the same inputs to the native backend and the equivalent dry-run
# command. Empty entries and surrounding whitespace are stripped once.
set(dt_manifest "${dt}/.vscode/jaszczurhal.project.json")
file(READ "${dt_manifest}" dt_json)
string(JSON dt_json SET "${dt_json}" cmake cache JH_EXTRA_INCLUDES
  "\" ; include one ; include-two ;\"")
string(JSON dt_json SET "${dt_json}" cmake cache JH_LINK_LIBRARIES
  "\" ; lib/sample.a ;\"")
file(WRITE "${dt_manifest}" "${dt_json}")
invoke(0 ${dt_args} --assembly esp32s3-zero --dry-run --json)
text_at("include one" "first ESP include directory" plan espInputs includeDirs 0)
text_at("include-two" "second ESP include directory" plan espInputs includeDirs 1)
text_at("lib/sample.a" "ESP link library" plan espInputs linkLibraries 0)
foreach(step IN ITEMS build flash)
  plan_list(esp ${step})
  list(LENGTH esp esp_length)
  math(EXPR extra_start "${esp_length} - 6")
  list(SUBLIST esp ${extra_start} 6 extra_inputs)
  if(NOT extra_inputs STREQUAL "--include-dir;include one;--include-dir;include-two;--link-library;lib/sample.a")
    message(FATAL_ERROR "standalone ESP ${step} command lost its project inputs")
  endif()
endforeach()
foreach(key IN ITEMS JH_EXTRA_SOURCES JH_EXTRA_LIBRARIES)
  string(JSON unsupported SET "${dt_json}" cmake cache ${key} "\"external input\"")
  file(WRITE "${dt_manifest}" "${unsupported}")
  invoke(2 ${dt_args} --assembly esp32s3-zero --dry-run --json)
  string(JSON message GET "${stdout}" message)
  contains("${message}" "${key} is not supported by ESP-IDF" "unsupported ESP project inputs")
endforeach()
file(WRITE "${dt_manifest}" "${dt_json}")
# EXIT_UNSUPPORTED of jh-vscode, which its adapter passes on.
invoke(8 compile --root "${root}" --project "${example}" --assembly esp32s3-zero --debug --dry-run
  --json)
text_at("ESP-IDF debug builds are not implemented by jh-vscode" "ESP debug" message)
invoke(2 compile --root "${root}" --project "${example}" --assembly esp32s3-zero --configure-only
  --json)
string(JSON message GET "${stdout}" message)
contains("${message}" "--configure-only applies to CMake projects" "ESP configure")
invoke(2 compile --root "${root}" --project "${example}" --assembly esp32s3-zero
  --uf2-copy "${work}" --json)
text_at("--uf2-copy applies to the firmware build of a CMake project" "ESP UF2 copy" message)

# Stop in the native feature dependency before the SDK is needed. The
# selected interpreter must reach the environment, but only the SDK uses it.
if(NOT CMAKE_HOST_WIN32)
  set(esp_project "${work}/esp")
  file(MAKE_DIRECTORY "${esp_project}/.vscode")
  file(WRITE "${esp_project}/.vscode/jaszczurhal.project.json" [=[{
    "project": "ESP fixture", "module": "app", "target": "esp32s3",
    "board": "waveshare-esp32-s3-zero", "toolchain": "esp-idf",
    "buildDir": "${project}/.build/firmware"
  }]=])
  file(WRITE "${esp_project}/app.c" "void app_main(void) {}\n")
  file(WRITE "${esp_project}/hal_project_config.h" "#define HAL_ENABLE_CJSON\n")
  set(esp_python "${work}/bin/esp-python")
  set(fallback_python "${work}/bin/python3")
  set(component_stub "${work}/bin/component-installer")
  file(WRITE "${esp_python}" "#!/bin/sh\necho '[ERROR] unexpected Python' >&2\nexit 1\n")
  file(WRITE "${fallback_python}" "#!/bin/sh\necho '[ERROR] fallback interpreter' >&2\nexit 1\n")
  file(WRITE "${component_stub}" [=[#!/bin/sh
[ "$1 $2 $3 $5" = "components ensure --root --name" ] || exit 64
[ "$JH_COMPONENT_PYTHON" = "$JH_TEST_ESP_PYTHON" ] || exit 65
printf '[ERROR] selected interpreter: %s\n' "$6" >&2
exit 1
]=])
  file(CHMOD "${esp_python}" "${fallback_python}" "${component_stub}"
    PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  foreach(key IN ITEMS JH_WITH_INSTALLER JH_COMPONENT_EXECUTABLE JH_COMPONENT_EXECUTABLE_ROOT)
    set(saved_${key} "$ENV{${key}}")
  endforeach()
  file(REAL_PATH "${esp_python}" esp_python_real)
  set(ENV{JH_TEST_ESP_PYTHON} "${esp_python_real}")
  set(ENV{JH_WITH_INSTALLER} ON)
  set(ENV{JH_COMPONENT_EXECUTABLE} "${component_stub}")
  set(ENV{JH_COMPONENT_EXECUTABLE_ROOT} "${root}")
  set(saved_path "$ENV{PATH}")
  set(ENV{PATH} "${work}/bin:${saved_path}")
  invoke(5 compile --root "${root}" --project "${esp_project}" --python "${esp_python}"
    --verbose --json)
  set(ENV{PATH} "${saved_path}")
  string(JSON message GET "${stdout}" message)
  contains("${message}" "stage=prepare-feature-dependencies failed: selected interpreter: cjson"
    "ESP component interpreter")
  contains("${stderr}" "+ " "ESP verbose logs the dependency command")
  contains("${stderr}" "'--repo-root'" "ESP verbose quotes command arguments")

  set(esp_manifest "${esp_project}/.vscode/jaszczurhal.project.json")
  file(READ "${esp_manifest}" esp_json)
  # The registry owns the ESP-IDF contract, but an explicit project flash
  # runner stays for jh-vscode upload.
  string(JSON runner_json SET "${esp_json}" espIdf "{\"runner\":\"tools/flash.py\"}")
  file(WRITE "${esp_manifest}" "${runner_json}")
  invoke(0 compile --root "${root}" --project "${esp_project}" --dry-run --json)
  text_at("tools/flash.py" "ESP project flash runner" config espIdf runner)
  text_at("jh" "registry ESP-IDF builder" config espIdf builder)
  string(JSON esp_json SET "${esp_json}" buildDir "\"${work}/winroot/esp\"")
  file(WRITE "${esp_manifest}" "${esp_json}")
  set(ENV{JH_TEST_WINDOWS_HOST} 1)
  set(ENV{JH_WINDOWS_HOST_ENVIRONMENT} "${work}/host-environment.json")
  unset(ENV{JH_MANAGED_BUILD_ROOT})
  invoke(5 compile --root "${root}" --project "${esp_project}" --python "${esp_python}"
    --json)
  string(JSON message GET "${stdout}" message)
  contains("${message}" "stage=prepare-feature-dependencies failed: selected interpreter: cjson"
    "ESP backend accepts the buildRoot from the Windows host configuration")
  unset(ENV{JH_TEST_ESP_PYTHON})
  foreach(key IN ITEMS JH_WITH_INSTALLER JH_COMPONENT_EXECUTABLE JH_COMPONENT_EXECUTABLE_ROOT)
    set(ENV{${key}} "${saved_${key}}")
  endforeach()
  invoke(0 compile --root "${root}" --project "${esp_project}" --dry-run --json)
  text_at("${work}/winroot" "ESP managed root" plan buildEnvironment JH_MANAGED_BUILD_ROOT)
  file(WRITE "${work}/host-without-tools.json" "{\"buildRoot\":\"${work}/winroot\",\"tools\":{}}")
  set(ENV{JH_WINDOWS_HOST_ENVIRONMENT} "${work}/host-without-tools.json")
  invoke(0 compile --root "${root}" --project "${esp_project}" --dry-run --json)
  text_at("${work}/winroot" "ESP root without host tools" plan buildEnvironment JH_MANAGED_BUILD_ROOT)
  string(JSON no_tools_env GET "${stdout}" plan buildEnvironment)
  lacks("${no_tools_env}" "\"PATH\"" "ESP host record without tools leaves PATH alone")
  unset(ENV{JH_TEST_WINDOWS_HOST})
  set(ENV{JH_WINDOWS_HOST_ENVIRONMENT} "${work}/no-host-environment.json")
endif()

invoke(0 compile --root "${root}" --project "${example}" --assembly pico --python
  "${python_given}" --neutral-identity --dry-run --json)
plan_list(configure configure)
has("-DJH_ASSEMBLY=" "${configure}" "neutral firmware disables the assembly")
has("-DJH_BOARD=pico" "${configure}" "neutral firmware keeps the selected board")
lacks("${configure}" "-DJH_ASSEMBLY=pico" "neutral firmware uses the board profile")

# --- Configure ---
# The configure runs this CMake; the source tree records what it receives.
set(source "${work}/cfgsrc")
file(MAKE_DIRECTORY "${source}")
foreach(image IN ITEMS rp2040 rp2350 factory)
  execute_process(COMMAND "${JH_COMPILE_COPIES}" --uf2 "${image}.uf2" "${image}" WORKING_DIRECTORY "${source}"
    COMMAND_ERROR_IS_FATAL ANY)
endforeach()
function(require_uf2 path image)
  file(SHA256 "${source}/${image}.uf2" expected)
  file(SHA256 "${path}" actual)
  if(NOT actual STREQUAL expected)
    message(FATAL_ERROR "${path} differs from the ${image} image")
  endif()
endfunction()
# The model switches between RP and STM32 below, but the fixture has no
# languages. Its toolchain keeps the test independent of installed compilers.
file(WRITE "${source}/toolchain.cmake" "# No languages in this fixture.\n")
file(WRITE "${source}/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.22)
project(compile_fixture NONE)
if(DEFINED ENV{FIXTURE_FAIL})
  message(FATAL_ERROR "fixture configure failure")
endif()
if(DEFINED ENV{FIXTURE_DB_LINK})
  file(CREATE_LINK "${CMAKE_CURRENT_LIST_DIR}/database.cmake"
    "$ENV{FIXTURE_DB_LINK}" SYMBOLIC)
  message(FATAL_ERROR "fixture configure failed after making a link")
endif()
if(DEFINED ENV{FIXTURE_DB_CONFIGURE})
  file(GENERATE OUTPUT "$ENV{FIXTURE_DB_CONFIGURE}"
    CONTENT "[ { \"file\": \"configured.c\" } ]\n")
endif()
if(DEFINED ENV{FIXTURE_WITHDRAWN} AND EXISTS "$ENV{FIXTURE_WITHDRAWN}")
  message(FATAL_ERROR "configure saw an abandoned withdrawn artifact")
endif()
if(DEFINED ENV{FIXTURE_INTERLEAVE})
  foreach(i RANGE 1 200)
    message(STATUS "fixture out ${i}")
    message(NOTICE "fixture err ${i}")
  endforeach()
endif()
file(WRITE "${CMAKE_BINARY_DIR}/seen.txt"
  "JH_EXECUTABLE=$ENV{JH_EXECUTABLE}\nJH_EXECUTABLE_ROOT=$ENV{JH_EXECUTABLE_ROOT}\n"
  "Python3_EXECUTABLE=${Python3_EXECUTABLE}\nFLAG_ON=${FLAG_ON}\nSTALE_KEY=${STALE_KEY}\n"
  "JH_BOARD=${JH_BOARD}\nCMAKE_BUILD_PARALLEL_LEVEL=$ENV{CMAKE_BUILD_PARALLEL_LEVEL}\n"
  "JH_VSCODE_MEMORY_OVERVIEW=$ENV{JH_VSCODE_MEMORY_OVERVIEW}\n")
message(STATUS "fixture configured")
# The firmware target writes its artifacts once; the map as the ARM linker
# names it.
set(outputs firmware.elf firmware.bin firmware.hex firmware.uf2 firmware.elf.map)
add_custom_command(OUTPUT ${outputs}
  COMMAND "${CMAKE_COMMAND}" "-DOUT=${CMAKE_BINARY_DIR}"
    -P "${CMAKE_CURRENT_LIST_DIR}/firmware.cmake"
  VERBATIM)
add_custom_target(firmware DEPENDS ${outputs})
add_custom_target(firmware_debug DEPENDS ${outputs})
foreach(action IN ITEMS firmware_upload explicit_upload)
  add_custom_target(${action}
    COMMAND "${CMAKE_COMMAND}" -E touch "${CMAKE_BINARY_DIR}/${action}.ran")
endforeach()
if(DEFINED ENV{FIXTURE_CHANGE_ON_CONFIGURE})
  file(APPEND "$ENV{FIXTURE_CHANGE_ON_CONFIGURE}" " invalid")
endif()
add_custom_target(fixture_db
  COMMAND "${CMAKE_COMMAND}" "-DOUT=${CMAKE_BINARY_DIR}"
    -P "${CMAKE_CURRENT_LIST_DIR}/database.cmake")
add_custom_target(firmware_compile_db)
]=])
file(WRITE "${source}/database.cmake" [=[
file(TOUCH "${OUT}/db-target-ran")
if(DEFINED ENV{FIXTURE_DB_OUTPUT})
  file(WRITE "$ENV{FIXTURE_DB_OUTPUT}" "[ { \"file\": \"custom.c\" } ]\n")
endif()
]=])
file(WRITE "${source}/firmware.cmake" [=[
if(DEFINED ENV{FIXTURE_LOG})
  file(APPEND "$ENV{FIXTURE_LOG}" "start\n")
  execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 2)
  file(APPEND "$ENV{FIXTURE_LOG}" "end\n")
endif()
if(DEFINED ENV{FIXTURE_OVERFLOW})
  message("ld: section `.text' will not fit in region `FLASH'")
  message("ld: region `FLASH' overflowed by 1234 bytes")
  message("ld: section `.data' will not fit in region `RAM'")
  message("ld: region `FLASH' overflowed by 1234 bytes")
  message(FATAL_ERROR "fixture link failure")
endif()
foreach(name elf bin hex)
  file(WRITE "${OUT}/firmware.${name}" "fixture ${name}\n")
endforeach()
if(DEFINED ENV{FIXTURE_INVALID_UF2})
  file(WRITE "${OUT}/firmware.uf2" "truncated")
else()
  file(COPY_FILE "${CMAKE_CURRENT_LIST_DIR}/rp2040.uf2" "${OUT}/firmware.uf2")
endif()
if(DEFINED ENV{FIXTURE_CHANGE_MANIFEST})
  file(READ "$ENV{FIXTURE_CHANGE_MANIFEST}" manifest)
  string(JSON manifest SET "${manifest}" upload "{\"bootselVolume\":\"changed volume\"}")
  file(WRITE "$ENV{FIXTURE_CHANGE_MANIFEST}" "${manifest}")
endif()
file(WRITE "${OUT}/firmware.elf.map" "fixture map\n")
# This legacy project does not declare its extra image as a CMake OUTPUT.
if(DEFINED ENV{FIXTURE_FACTORY_UF2})
  file(COPY_FILE "${CMAKE_CURRENT_LIST_DIR}/factory.uf2" "$ENV{FIXTURE_FACTORY_UF2}")
endif()
]=])
set(cfg "${work}/cfg")
function(write_configure_project executable build_dir)
  file(MAKE_DIRECTORY "${cfg}/.vscode")
  file(WRITE "${cfg}/hal_project_config.h" "")
  file(WRITE "${cfg}/.vscode/settings.json" "${settings}")
  file(WRITE "${cfg}/.vscode/jaszczurhal.project.json" "{
  \"project\": \"Fixture\", \"module\": \"app\", \"toolchain\": \"cmake\",
  \"target\": \"rp2040\", \"board\": \"pico\",
  \"buildDir\": \"\${project}/.build\", \"cmakeBuildDir\": \"${build_dir}\",
  \"cmake\": {\"executable\": \"${executable}\", \"generator\": \"${JH_GENERATOR}\",
            \"sourceDir\": \"${source}\",
            \"targets\": {\"compileDb\": \"fixture_db\"},
            \"cache\": {\"JH_PROJECT_DIR\": \"\${project}\", \"FLAG_ON\": true,
                        \"CMAKE_TOOLCHAIN_FILE\": \"${source}/toolchain.cmake\"}}
}
")
endfunction()
write_configure_project("${CMAKE_COMMAND}" "\${buildDir}/cmake")
set(cfg_args compile --root "${root}" --project "${cfg}" --python "${python_given}")
set(cfg_tree "${cfg}/.build/cmake/rp2040/pico")
invoke(0 ${cfg_args} --dry-run --json)
plan_list(cfg_keys cacheKeys)
# json.dumps(keys, indent=2) and a newline, in text mode.
set(newline "\n")
if(CMAKE_HOST_WIN32)
  set(newline "\r\n")
endif()
set(record "[")
set(comma "")
foreach(item IN LISTS cfg_keys)
  string(APPEND record "${comma}${newline}  \"${item}\"")
  set(comma ",")
endforeach()
string(APPEND record "${newline}]${newline}")
# As bytes: file(READ) without HEX turns CRLF into LF on Windows.
string(HEX "${record}" record_hex)
function(require_record what)
  file(READ "${cfg_tree}/.jh-vscode-cache-keys.json" actual HEX)
  if(NOT actual STREQUAL record_hex)
    file(READ "${cfg_tree}/.jh-vscode-cache-keys.json" text)
    message(FATAL_ERROR "${what}: key record ${actual}\n${text}\nexpected ${record_hex}")
  endif()
endfunction()
function(seen key expected)
  file(STRINGS "${cfg_tree}/seen.txt" lines REGEX "^${key}=" ENCODING UTF-8)
  string(REPLACE "${key}=" "" actual "${lines}")
  slashed(actual "${actual}")
  if(NOT actual STREQUAL expected)
    message(FATAL_ERROR "configure saw ${key}='${actual}', expected '${expected}'")
  endif()
endfunction()

# A fresh tree: CMake's output on stdout, the plan's arguments and
# environment in the configure, then the key record.
invoke(0 ${cfg_args} --configure-only)
contains("${stdout}" "fixture configured" "CMake output on stdout")
lacks("${stdout}" "+ ${CMAKE_COMMAND}" "a quiet configure")
require_record("fresh tree")
seen(JH_EXECUTABLE_ROOT "${root}")
seen(Python3_EXECUTABLE "${python}")
seen(FLAG_ON "ON")
file(STRINGS "${cfg_tree}/seen.txt" jh_line REGEX "^JH_EXECUTABLE=" ENCODING UTF-8)
string(REPLACE "JH_EXECUTABLE=" "" jh_seen "${jh_line}")
if(NOT EXISTS "${jh_seen}")
  message(FATAL_ERROR "JH_EXECUTABLE of the configure is not a file: '${jh_seen}'")
endif()
# With --json the result takes stdout: the echo and CMake go to stderr.
invoke(0 ${cfg_args} --configure-only --verbose --json)
status(HAL_OK)
slashed(echoed "${stderr}")
contains("${echoed}" "+ ${CMAKE_COMMAND} -S ${source} -B ${cfg_tree} -G ${JH_GENERATOR}"
  "verbose echo")
contains("${stderr}" "fixture configured" "CMake output on stderr")

# CMake writes a message to stderr in pieces while stdout carries the next
# one; each line still arrives whole, as through one pipe (stderr=STDOUT).
set(ENV{FIXTURE_INTERLEAVE} 1)
invoke(0 ${cfg_args} --configure-only)
unset(ENV{FIXTURE_INTERLEAVE})
string(REGEX MATCHALL "(-- fixture out|fixture err) [0-9]+\r?\n" ended "${stdout}")
string(REGEX MATCHALL "\n(-- fixture out|fixture err) [0-9]+" started "\n${stdout}")
list(LENGTH ended ended_count)
list(LENGTH started started_count)
if(NOT ended_count EQUAL 400 OR NOT started_count EQUAL 400)
  message(FATAL_ERROR "interleaved CMake output split its lines (${ended_count} and "
    "${started_count} of 400 whole):\n${stdout}")
endif()

# A recorded key the project no longer sets leaves the cache.
execute_process(COMMAND "${CMAKE_COMMAND}" -DSTALE_KEY=1 "${cfg_tree}"
  RESULT_VARIABLE code OUTPUT_QUIET ERROR_QUIET)
file(READ "${cfg_tree}/CMakeCache.txt" cache)
if(NOT code EQUAL 0 OR NOT cache MATCHES "STALE_KEY:")
  message(FATAL_ERROR "the fixture could not set STALE_KEY: ${code}")
endif()
file(WRITE "${cfg_tree}/.jh-vscode-cache-keys.json" "[\"FLAG_ON\", \"STALE_KEY\"]\n")
invoke(0 ${cfg_args} --configure-only)
file(READ "${cfg_tree}/CMakeCache.txt" cache)
if(cache MATCHES "STALE_KEY:")
  message(FATAL_ERROR "-USTALE_KEY left the key in the cache")
endif()
seen(STALE_KEY "")
require_record("rewritten record")

# A cache of another source tree is reset inside the project, with a
# warning.
string(REGEX REPLACE "CMAKE_HOME_DIRECTORY:INTERNAL=[^\n]*"
  "CMAKE_HOME_DIRECTORY:INTERNAL=${work}/elsewhere" cache "${cache}")
file(WRITE "${cfg_tree}/CMakeCache.txt" "${cache}")
file(WRITE "${cfg_tree}/CMakeFiles/stale-marker" "")
invoke(0 ${cfg_args} --configure-only)
slashed(warning "${stderr}")
contains("${warning}" "warning: stale CMake cache contract changed; resetting ${cfg_tree} (source ${work}/elsewhere -> ${source}, generator ${JH_GENERATOR} -> ${JH_GENERATOR})"
  "reset warning")
if(EXISTS "${cfg_tree}/CMakeFiles/stale-marker")
  message(FATAL_ERROR "the reset kept CMakeFiles")
endif()
file(READ "${cfg_tree}/CMakeCache.txt" cache)
if(NOT cache MATCHES "CMAKE_HOME_DIRECTORY:INTERNAL=${source}")
  message(FATAL_ERROR "the reset cache names another source")
endif()

# A failed configure leaves the record of the last good one.
file(WRITE "${cfg_tree}/.jh-vscode-cache-keys.json" "MARKER\n")
set(ENV{FIXTURE_FAIL} 1)
invoke(5 ${cfg_args} --configure-only --json)
unset(ENV{FIXTURE_FAIL})
string(JSON message GET "${stdout}" message)
contains("${message}" "CMake configure failed with exit code " "configure failure")
contains("${stderr}" "fixture configure failure" "CMake error on stderr")
file(READ "${cfg_tree}/.jh-vscode-cache-keys.json" kept)
if(NOT kept STREQUAL "MARKER\n")
  message(FATAL_ERROR "a failed configure wrote the record: ${kept}")
endif()

# --- Build ---
set(cfg_out "${cfg}/.build")
function(require_published what)
  require_uf2("${cfg_out}/firmware.uf2" rp2040)
  foreach(name elf bin hex map)
    set(expected "fixture ${name}\n")
    set(path "${cfg_out}/firmware.${name}")
    if(EXISTS "${path}")
      file(READ "${path}" actual)
    endif()
    if(NOT EXISTS "${path}" OR NOT actual STREQUAL expected)
      message(FATAL_ERROR "${what}: firmware.${name} is not the fixture's")
    endif()
  endforeach()
endfunction()
# A stale OTA image goes; every planned artifact comes from the tree.
file(WRITE "${cfg_out}/firmware.ota" "stale\n")
file(WRITE "${cfg_out}/compile_commands.json" "[]\n")
invoke(0 ${cfg_args})
require_published("build")
contains("${stdout}" "rp2040 / pico | ARM Cortex-M0+ | UF2 family verified: rp2040 (0xe48bff56)" "firmware target")
if(EXISTS "${cfg_out}/firmware.ota")
  message(FATAL_ERROR "a stale OTA image survived the build")
endif()
# A killed build can leave withdrawn files behind. The next build clears
# them and publishes the files of the CMake tree even without build work.
file(WRITE "${cfg_out}/.jh-withdrawn/firmware.bin" "abandoned\n")
file(REMOVE "${cfg_out}/firmware.bin" "${cfg_out}/firmware.uf2")
set(ENV{FIXTURE_WITHDRAWN} "${cfg_out}/.jh-withdrawn/firmware.bin")
invoke(0 ${cfg_args} --json)
unset(ENV{FIXTURE_WITHDRAWN})
status(HAL_OK)
require_published("build without work")
contains("${stderr}" "UF2 family verified: rp2040" "incremental build summary with JSON output")
file(COPY_FILE "${source}/rp2350.uf2" "${cfg_tree}/firmware.uf2")
invoke(5 ${cfg_args} --json)
contains("${stdout}" "UF2 family 0xe48bff59, expected 0xe48bff56" "reject another target's cached UF2")
if(EXISTS "${cfg_out}/firmware.uf2" OR EXISTS "${cfg_out}/firmware.elf" OR
   stderr MATCHES "UF2 family verified")
  message(FATAL_ERROR "an invalid build was published or reported as verified")
endif()
file(COPY_FILE "${source}/rp2040.uf2" "${cfg_tree}/firmware.uf2")
invoke(0 ${cfg_args} --json)
require_published("recovery after a family mismatch")
if(EXISTS "${cfg_out}/.jh-withdrawn")
  message(FATAL_ERROR "a successful build kept withdrawn artifacts")
endif()

# --uf2-copy keeps the UF2 image of this build in the caller's directory,
# copied before the build lock is released, under the image's own name.
set(uf2_copy "${work}/uf2 copy")
file(MAKE_DIRECTORY "${uf2_copy}")
invoke(0 ${cfg_args} --uf2-copy "${uf2_copy}" --json)
status(HAL_OK)
text_at("${uf2_copy}/firmware.uf2" "UF2 copy" uf2)
require_uf2("${uf2_copy}/firmware.uf2" rp2040)
invoke(0 ${cfg_args} --json)
string(JSON no_copy ERROR_VARIABLE no_copy_error GET "${stdout}" uf2)
if(no_copy_error STREQUAL "NOTFOUND")
  message(FATAL_ERROR "a build without --uf2-copy reported a UF2 copy")
endif()
# artifacts.uf2 of the project names the image, also one the artifact
# directory does not manage. Without it the build stops.
file(READ "${cfg}/.vscode/jaszczurhal.project.json" cfg_manifest)
string(REPLACE "\"board\": \"pico\","
  "\"board\": \"pico\", \"artifacts\": {\"uf2\": \"\${buildDir}/factory.uf2\"},"
  factory_manifest "${cfg_manifest}")
file(WRITE "${cfg}/.vscode/jaszczurhal.project.json" "${factory_manifest}")
set(ENV{FIXTURE_FACTORY_UF2} "${cfg_out}/factory.uf2")
# Link once to produce it, then repeat when CMake would do no work.
file(REMOVE "${cfg_tree}/firmware.elf")
invoke(0 ${cfg_args} --uf2-copy "${uf2_copy}" --json)
invoke(0 ${cfg_args} --uf2-copy "${uf2_copy}" --json)
text_at("${uf2_copy}/factory.uf2" "configured UF2 copy" uf2)
require_uf2("${uf2_copy}/factory.uf2" factory)
unset(ENV{FIXTURE_FACTORY_UF2})
invoke(5 ${cfg_args} --uf2-copy "${uf2_copy}" --json)
string(JSON message GET "${stdout}" message)
contains("${message}" "UF2 artifact not found after the build: " "abandoned configured UF2")
require_uf2("${cfg_out}/factory.uf2" factory)
file(REMOVE "${cfg_out}/factory.uf2")
file(WRITE "${cfg}/.vscode/jaszczurhal.project.json" "${cfg_manifest}")
invoke(2 ${cfg_args} --uf2-copy "${uf2_copy}" --dry-run --json)
text_at("incompatible compile options" "UF2 copy of a dry run" message)
invoke(2 ${cfg_args} --uf2-copy "${uf2_copy}" --compile-db --json)
text_at("incompatible compile options" "UF2 copy of the compile database" message)
invoke(2 ${cfg_args} --uf2-copy= --json)
text_at("--uf2-copy requires a directory" "empty UF2 copy directory" message)
# --ota-copy does the same for the OTA image: firmware.ota of the artifact
# directory, which this fixture does not publish, or artifacts.ota.
invoke(5 ${cfg_args} --ota-copy "${uf2_copy}" --json)
string(JSON message GET "${stdout}" message)
contains("${message}" "OTA artifact not found after the build: " "missing OTA image")
string(REPLACE "\"board\": \"pico\","
  "\"board\": \"pico\", \"artifacts\": {\"ota\": \"${work}/app.ota\"},"
  ota_manifest "${cfg_manifest}")
file(WRITE "${cfg}/.vscode/jaszczurhal.project.json" "${ota_manifest}")
file(WRITE "${work}/app.ota" "ota image\n")
file(REMOVE "${uf2_copy}/firmware.uf2")
invoke(0 ${cfg_args} --uf2-copy "${uf2_copy}" --ota-copy "${uf2_copy}" --json)
text_at("${uf2_copy}/firmware.uf2" "UF2 copy next to the OTA copy" uf2)
text_at("${uf2_copy}/app.ota" "configured OTA copy" ota)
file(READ "${uf2_copy}/app.ota" copied)
if(NOT copied STREQUAL "ota image\n")
  message(FATAL_ERROR "the copy is not the configured OTA image: ${copied}")
endif()
# Missing credentials must stop the IDE action before discovery or upload.
invoke(3 ide upload-ota --root "${root}" --project "${cfg}"
  --python "${python_given}")
contains("${stderr}" "OTA password is empty" "require an explicit OTA password policy")
file(MAKE_DIRECTORY "${cfg}/api-copies/blocked/app.ota")
execute_process(COMMAND "${CMAKE_COMMAND}" -E env "JH_EXECUTABLE=${jh_seen}"
  "JH_EXECUTABLE_ROOT=${root}" "${JH_COMPILE_COPIES}"
  WORKING_DIRECTORY "${cfg}" COMMAND_ERROR_IS_FATAL ANY)
# The second destination has a directory where the new file belongs.
# A failed pair must restore the first file or leave its name unused.
set(pair "${work}/pair")
file(MAKE_DIRECTORY "${pair}/usb" "${pair}/ota/app.ota")
file(WRITE "${pair}/ota/app.ota/marker" "existing directory")
file(WRITE "${pair}/usb/firmware.uf2" "previous UF2")
file(CREATE_LINK "${pair}/usb/firmware.uf2" "${pair}/prior" RESULT linked)
foreach(prior IN ITEMS present missing)
  invoke(5 ${cfg_args} --uf2-copy "${pair}/usb" --ota-copy "${pair}/ota" --json)
  contains("${stdout}" "cannot copy the OTA artifact" "second copy failed")
  file(GLOB remaining RELATIVE "${pair}/usb" "${pair}/usb/*")
  if(prior STREQUAL "present")
    if(NOT remaining STREQUAL "firmware.uf2")
      message(FATAL_ERROR "rollback left unexpected files: ${remaining}")
    endif()
    file(READ "${pair}/usb/firmware.uf2" previous)
    if(NOT previous STREQUAL "previous UF2")
      message(FATAL_ERROR "a rejected pair replaced the previous UF2")
    endif()
    if(linked STREQUAL "0")
      file(WRITE "${pair}/prior" "same file")
      file(READ "${pair}/usb/firmware.uf2" previous)
      if(NOT previous STREQUAL "same file")
        message(FATAL_ERROR "rollback lost the original UF2 file identity")
      endif()
    endif()
    file(REMOVE "${pair}/usb/firmware.uf2")
  elseif(remaining)
    message(FATAL_ERROR "a rejected pair published a new UF2: ${remaining}")
  endif()
  file(GLOB remaining RELATIVE "${pair}/ota" "${pair}/ota/*")
  file(READ "${pair}/ota/app.ota/marker" marker)
  if(NOT remaining STREQUAL "app.ota" OR NOT marker STREQUAL "existing directory")
    message(FATAL_ERROR "the rejected OTA copy changed the destination")
  endif()
endforeach()
if(CMAKE_HOST_WIN32)
  file(REMOVE_RECURSE "${pair}/ota/app.ota")
  foreach(kind IN ITEMS uf2 ota)
    set(usb "${pair}/usb/firmware.uf2")
    set(ota "${pair}/ota/app.ota")
    if(kind STREQUAL "uf2")
      set(path "${usb}")
      set(readonly_source "${cfg_out}/firmware.uf2")
    else()
      set(path "${ota}")
      set(readonly_source "${work}/app.ota")
    endif()
    get_filename_component(directory "${path}" DIRECTORY)
    cmake_path(NATIVE_PATH path native)
    file(WRITE "${usb}" "previous UF2")
    file(WRITE "${ota}" "previous OTA")
    execute_process(COMMAND attrib +R "${native}" COMMAND_ERROR_IS_FATAL ANY)
    invoke(5 ${cfg_args} "--${kind}-copy" "${directory}" --json)
    contains("${stdout}" "HAL_EPERM" "single replacement of read-only ${kind}")
    invoke(5 ${cfg_args} --uf2-copy "${pair}/usb" --ota-copy "${pair}/ota" --json)
    contains("${stdout}" "HAL_EPERM" "read-only ${kind} in a pair")
    file(READ "${usb}" old_usb)
    file(READ "${ota}" old_ota)
    if(NOT old_usb STREQUAL "previous UF2" OR NOT old_ota STREQUAL "previous OTA")
      message(FATAL_ERROR "a rejected replacement of read-only ${kind} changed the pair")
    endif()
    execute_process(COMMAND attrib -R "${native}" COMMAND_ERROR_IS_FATAL ANY)
    file(COPY_FILE "${readonly_source}" "${path}")
    execute_process(COMMAND attrib +R "${native}" COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND attrib "${native}" OUTPUT_VARIABLE before COMMAND_ERROR_IS_FATAL ANY)
    invoke(0 ${cfg_args} "--${kind}-copy" "${directory}" --json)
    invoke(0 ${cfg_args} --uf2-copy "${pair}/usb" --ota-copy "${pair}/ota" --json)
    execute_process(COMMAND attrib "${native}" OUTPUT_VARIABLE after COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND attrib -R "${native}" COMMAND_ERROR_IS_FATAL ANY)
    file(GLOB remaining RELATIVE "${pair}/usb" "${pair}/usb/*")
    file(GLOB ota_remaining RELATIVE "${pair}/ota" "${pair}/ota/*")
    if(NOT before STREQUAL after OR NOT remaining STREQUAL "firmware.uf2"
       OR NOT ota_remaining STREQUAL "app.ota")
      message(FATAL_ERROR "copy of identical read-only ${kind} changed attributes or left temporary files")
    endif()
  endforeach()
elseif(UNIX)
  file(REMOVE_RECURSE "${pair}/ota/app.ota")
  file(WRITE "${pair}/ota/app.ota" "previous OTA")
  file(WRITE "${pair}/usb/firmware.uf2" "previous UF2")
  file(CHMOD "${pair}/ota" PERMISSIONS OWNER_READ OWNER_EXECUTE)
  execute_process(COMMAND "${CMAKE_COMMAND}" -E touch "${pair}/ota/probe"
    RESULT_VARIABLE can_write ERROR_QUIET)
  if(NOT can_write EQUAL 0)
    invoke_unchecked(${cfg_args} --uf2-copy "${pair}/usb" --ota-copy "${pair}/ota" --json)
  endif()
  file(CHMOD "${pair}/ota" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  if(NOT can_write EQUAL 0)
    file(READ "${pair}/usb/firmware.uf2" previous_uf2)
    file(READ "${pair}/ota/app.ota" previous_ota)
    file(GLOB remaining RELATIVE "${pair}/usb" "${pair}/usb/*")
    file(GLOB ota_remaining RELATIVE "${pair}/ota" "${pair}/ota/*")
    if(NOT code EQUAL 5 OR NOT previous_uf2 STREQUAL "previous UF2"
       OR NOT previous_ota STREQUAL "previous OTA"
       OR NOT remaining STREQUAL "firmware.uf2" OR NOT ota_remaining STREQUAL "app.ota")
      message(FATAL_ERROR "a rejected replacement in a read-only directory changed the pair")
    endif()
  endif()
endif()
file(REMOVE "${work}/app.ota")
file(WRITE "${cfg}/.vscode/jaszczurhal.project.json" "${cfg_manifest}")
invoke(2 ${cfg_args} --ota-copy "${uf2_copy}" --configure-only --json)
text_at("incompatible compile options" "OTA copy of a configure" message)
invoke(2 ${cfg_args} --ota-copy= --json)
text_at("--ota-copy requires a directory" "empty OTA copy directory" message)

# A public artifact remains protected even if the configured source has a
# different path but the same basename. A following build owns that slot.
file(MAKE_DIRECTORY "${work}/external")
file(COPY_FILE "${source}/rp2350.uf2" "${work}/external/firmware.uf2")
string(REPLACE "\"board\": \"pico\","
  "\"board\": \"pico\", \"artifacts\": {\"uf2\":\"${work}/external/firmware.uf2\"},"
  external_manifest "${cfg_manifest}")
file(WRITE "${cfg}/.vscode/jaszczurhal.project.json" "${external_manifest}")
invoke(5 ${cfg_args} --uf2-copy "${cfg_out}" --json)
contains("${stdout}" "overlaps the managed build tree" "copy of custom UF2 onto public firmware")
require_uf2("${cfg_out}/firmware.uf2" rp2040)
invoke(5 ${cfg_args} --uf2-copy "${uf2_copy}" --json)
contains("${stdout}" "UF2 family 0xe48bff59, expected 0xe48bff56" "check the actual custom copy")
require_uf2("${uf2_copy}/firmware.uf2" rp2040)
if(NOT CMAKE_HOST_WIN32)
  file(MAKE_DIRECTORY "${cfg_out}/staged")
  file(CREATE_LINK "${cfg_out}/staged" "${work}/stage-link" SYMBOLIC)
  invoke(5 ${cfg_args} --uf2-copy "${work}/stage-link" --json)
  contains("${stdout}" "overlaps the managed build tree" "alias of a nested build directory")
  file(MAKE_DIRECTORY "${work}/hardlinks")
  file(CREATE_LINK "${work}/external/firmware.uf2" "${work}/hardlinks/firmware.uf2")
  invoke(5 ${cfg_args} --uf2-copy "${work}/hardlinks" --json)
  contains("${stdout}" "overlaps another image" "hard link to the configured source")
endif()
file(WRITE "${cfg}/.vscode/jaszczurhal.project.json" "${cfg_manifest}")

# Original OTA fallback prefers the sole file at the top level, ignores the
# signed transport container, and refuses an ambiguous set.
file(MAKE_DIRECTORY "${cfg_out}/extra")
file(WRITE "${cfg_out}/release.ota" "flat OTA")
file(WRITE "${cfg_out}/extra/other.ota" "nested OTA")
file(MAKE_DIRECTORY "${cfg_out}/extra/.jh-previous-uf2")
file(WRITE "${cfg_out}/extra/.jh-previous-uf2/abandoned.ota" "private backup")
file(MAKE_DIRECTORY "${cfg_out}/cmake/variants/EXTRA")
file(WRITE "${cfg_out}/cmake/variants/EXTRA/foreign.ota" "foreign CMake image")
file(WRITE "${cfg_out}/stale.signed.ota" "not a source")
invoke(0 ${cfg_args} --ota-copy "${uf2_copy}" --json)
text_at("${uf2_copy}/release.ota" "top-level OTA" ota)
file(REMOVE "${cfg_out}/release.ota")
invoke(0 ${cfg_args} --ota-copy "${uf2_copy}" --json)
text_at("${uf2_copy}/other.ota" "only nested OTA" ota)
file(WRITE "${cfg_out}/extra/second.ota" "second OTA")
invoke(5 ${cfg_args} --ota-copy "${uf2_copy}" --json)
contains("${stdout}" "multiple OTA artifacts" "ambiguous OTA")
file(REMOVE_RECURSE "${cfg_out}/extra")
file(REMOVE "${cfg_out}/stale.signed.ota")
file(REMOVE "${cfg_out}/cmake/variants/EXTRA/foreign.ota")

# Exercise the independent CMake tree and all three build selections. Give a
# missed directory check an invalid generator so it cannot start an SDK build.
function(check_separate_tree)
  set(cfg "${work}/split-project")
  set(cmake_base "${work}/incremental")
  set(tree "${cmake_base}/rp2040/pico")
  set(artifacts "${cfg}/.build")
  set(args compile --root "${root}" --project "${cfg}" --python "${python_given}")
  write_configure_project("${CMAKE_COMMAND}" "${cmake_base}")
  file(COPY_FILE "${project}/hal_project_config.h" "${cfg}/hal_project_config.h")
  # The only candidate belongs to a different build.
  foreach(foreign IN ITEMS variants/EXTRA neutral_identity)
    file(MAKE_DIRECTORY "${artifacts}/${foreign}")
    file(WRITE "${artifacts}/${foreign}/release.ota" "foreign OTA")
    invoke(5 ${args} --ota-copy "${uf2_copy}" --json)
    contains("${stdout}" "OTA artifact not found" "foreign OTA in ${foreign}")
    file(REMOVE "${artifacts}/${foreign}/release.ota")
  endforeach()
  # Preserve recursively discovered standalone vendor images.
  file(MAKE_DIRECTORY "${artifacts}/vendor/variants")
  file(WRITE "${artifacts}/vendor/variants/vendor.ota" "own OTA")
  invoke(0 ${args} --ota-copy "${uf2_copy}" --json)
  text_at("${uf2_copy}/vendor.ota" "own unsigned vendor image" ota)
  file(WRITE "${artifacts}/variants/EXTRA/extra.ota" "variant OTA")
  invoke(0 ${args} --variant EXTRA --ota-copy "${uf2_copy}" --json)
  text_at("${uf2_copy}/extra.ota" "selected variant image" ota)
  set(manifest "${cfg}/.vscode/jaszczurhal.project.json")
  file(READ "${manifest}" json)
  string(JSON json SET "${json}" cmake generator "\"No Such Generator\"")
  file(WRITE "${manifest}" "${json}")
  foreach(selection IN ITEMS ordinary neutral variant-neutral)
    set(options)
    if(selection MATCHES "neutral")
      list(APPEND options --neutral-identity)
    endif()
    if(selection MATCHES "variant")
      list(APPEND options --variant EXTRA)
    endif()
    foreach(destination IN ITEMS "${artifacts}" "${tree}")
      invoke(5 ${args} ${options} --uf2-copy "${destination}" --json)
      contains("${stdout}" "overlaps the managed build tree" "${selection} copy into ${destination}")
      require_uf2("${destination}/firmware.uf2" rp2040)
    endforeach()
  endforeach()
  invoke(5 ${args} --neutral-identity --ota-copy "${tree}" --json)
  contains("${stdout}" "overlaps the managed build tree" "OTA copy into the ordinary CMake tree")
endfunction()
check_separate_tree()

# A path returned as a private build image cannot refer back to the public
# firmware, to a different requested source, or to the other copy.
invoke(5 ${cfg_args} --uf2-copy "${cfg_out}" --json)
contains("${stdout}" "overlaps the managed build tree" "copy of published UF2 onto itself")
file(MAKE_DIRECTORY "${work}/usb" "${work}/ota")
file(COPY_FILE "${source}/factory.uf2" "${work}/usb/release.bin")
file(WRITE "${work}/ota/release.bin" "OTA source")
string(REPLACE "\"board\": \"pico\","
  "\"board\": \"pico\", \"artifacts\": {\"uf2\":\"${work}/usb/release.bin\",\"ota\":\"${work}/ota/release.bin\"},"
  collision_manifest "${cfg_manifest}")
file(WRITE "${cfg}/.vscode/jaszczurhal.project.json" "${collision_manifest}")
file(WRITE "${uf2_copy}/release.bin" "previous copy")
invoke(5 ${cfg_args} --uf2-copy "${uf2_copy}" --ota-copy "${uf2_copy}" --json)
contains("${stdout}" "overlaps another image" "UF2/OTA copy collision")
invoke(5 ${cfg_args} --uf2-copy "${work}/ota" --ota-copy "${uf2_copy}" --json)
file(READ "${uf2_copy}/release.bin" kept)
file(READ "${work}/ota/release.bin" kept_ota)
if(NOT kept STREQUAL "previous copy" OR NOT kept_ota STREQUAL "OTA source")
  message(FATAL_ERROR "a rejected copy collision changed the destination")
endif()

# Python previously applied expanduser to configured image paths. Use the
# standard test's build directory below the home directory when available.
if(CMAKE_HOST_WIN32)
  set(user_dir "$ENV{USERPROFILE}")
else()
  set(user_dir "$ENV{HOME}")
endif()
file(TO_CMAKE_PATH "${user_dir}" user_dir)
if(user_dir)
  file(RELATIVE_PATH rel_home "${user_dir}" "${work}/usb/release.bin")
  if(NOT IS_ABSOLUTE "${rel_home}")
    string(REPLACE "${work}/usb/release.bin" "~/${rel_home}"
      home_manifest "${collision_manifest}")
    file(WRITE "${cfg}/.vscode/jaszczurhal.project.json" "${home_manifest}")
    invoke(0 ${cfg_args} --uf2-copy "${uf2_copy}" --json)
    require_uf2("${uf2_copy}/release.bin" factory)
  endif()
endif()
if(CMAKE_HOST_WIN32 AND work MATCHES "^([A-Za-z]:)/")
  set(drive "${CMAKE_MATCH_1}")
  string(SUBSTRING "${work}/usb/release.bin" 2 -1 rooted)
  string(REPLACE "${work}/usb/release.bin" "${rooted}" rooted_manifest "${collision_manifest}")
  file(WRITE "${cfg}/.vscode/jaszczurhal.project.json" "${rooted_manifest}")
  string(SUBSTRING "${uf2_copy}" 2 -1 rooted_dir)
  invoke(0 ${cfg_args} --uf2-copy "${rooted_dir}" --json)
  text_at("${uf2_copy}/release.bin" "root-relative image directory" uf2)
  string(REPLACE "${work}/usb/release.bin" "${drive}../usb/release.bin" drive_manifest "${collision_manifest}")
  file(WRITE "${cfg}/.vscode/jaszczurhal.project.json" "${drive_manifest}")
  invoke(0 ${cfg_args} --uf2-copy "${drive}../uf2 copy" --json)
  text_at("${uf2_copy}/release.bin" "drive-relative image directory" uf2)
endif()
file(WRITE "${cfg}/.vscode/jaszczurhal.project.json" "${cfg_manifest}")

set(raw_database "${cfg_tree}/compile_commands.json")
set(published_database "${cfg_out}/compile_commands.json")
file(WRITE "${raw_database}" [=[
[{"file":"moduł-😀.c","directory":"C:\\Źródła","arguments":["cc","-DNAME=ł\\n"]}]
]=])
file(WRITE "${published_database}" "[]\n")
file(SHA256 "${published_database}" original_database)
execute_process(
  COMMAND "${JH_TEST_PYTHON}" -X utf8 -c
    "import json, sys; from pathlib import Path; Path(sys.argv[2]).write_text(json.dumps(json.loads(Path(sys.argv[1]).read_text(encoding='utf-8')), indent=2) + '\\n', encoding='utf-8')"
    "${raw_database}" "${work}/expected-database.json"
  COMMAND_ERROR_IS_FATAL ANY)
file(SHA256 "${work}/expected-database.json" expected_database)
invoke(0 ${cfg_args} --compile-db --dry-run --json)
text_at("${published_database}" "planned compile database path" plan compileDatabase)
file(SHA256 "${published_database}" dry_run_digest)
if(NOT original_database STREQUAL dry_run_digest)
  message(FATAL_ERROR "dry run changed the published compile database")
endif()
invoke(0 ${cfg_args} --compile-db --json)
status(HAL_OK)
text_at("${published_database}" "published compile database path" plan compileDatabase)
file(SHA256 "${published_database}" actual_database)
if(NOT actual_database STREQUAL expected_database)
  message(FATAL_ERROR "published compile database differs from Python json.dumps")
endif()
if(NOT EXISTS "${cfg_tree}/db-target-ran")
  message(FATAL_ERROR "The compile database target override did not run")
endif()
require_published("compile database target")

set(ide_args ide refresh-intellisense --root "${root}" --project "${cfg}"
  --python "${python_given}")
set(cpp_properties "${cfg}/.vscode/c_cpp_properties.json")
invoke(0 ${ide_args} --json)
status(HAL_OK)
text_at("${published_database}" "IDE compile database" compileDatabase)
file(READ "${cpp_properties}" cpp)
string(JSON cpp_version GET "${cpp}" version)
string(JSON db GET "${cpp}" configurations 0 compileCommands)
slashed(db "${db}")
string(JSON mode GET "${cpp}" configurations 0 intelliSenseMode)
string(JSON module GET "${cpp}" configurations 0 name)
if(NOT cpp_version EQUAL 4 OR NOT db STREQUAL published_database OR
   NOT module STREQUAL "app" OR NOT mode STREQUAL "gcc-arm" OR
   cpp MATCHES "configurationProvider")
  message(FATAL_ERROR "Unexpected IntelliSense configuration: ${cpp}")
endif()
file(SHA256 "${cpp_properties}" good_cpp)
foreach(action IN ITEMS build build-debug debug)
  invoke(0 ide ${action} --root "${root}" --project "${cfg}"
    --python "${python_given}" --json)
  status(HAL_OK)
  string(JSON debug GET "${stdout}" plan debug)
  if((action STREQUAL "build" AND debug) OR
     (NOT action STREQUAL "build" AND NOT debug))
    message(FATAL_ERROR "Unexpected debug selection for the IDE action ${action}")
  endif()
endforeach()
file(SHA256 "${cpp_properties}" after_build_cpp)
if(NOT after_build_cpp STREQUAL good_cpp)
  message(FATAL_ERROR "A build changed the IntelliSense configuration")
endif()
file(WRITE "${raw_database}" "{}\n")
invoke(1 ${ide_args})
file(SHA256 "${cpp_properties}" kept_cpp)
if(NOT kept_cpp STREQUAL good_cpp)
  message(FATAL_ERROR "A failed refresh changed the IntelliSense configuration")
endif()
invoke(1 ${cfg_args} --compile-db --json)
string(JSON message GET "${stdout}" message)
contains("${message}" "compile database root must be an array" "invalid compile database")
file(SHA256 "${published_database}" kept_database)
if(NOT kept_database STREQUAL expected_database)
  message(FATAL_ERROR "an invalid compile database replaced the previous one")
endif()
file(REMOVE "${raw_database}")
invoke(5 ${cfg_args} --compile-db --json)
string(JSON message GET "${stdout}" message)
contains("${message}" "compile database was not generated" "missing compile database")
file(SHA256 "${published_database}" kept_database)
if(NOT kept_database STREQUAL expected_database)
  message(FATAL_ERROR "a missing compile database replaced the previous one")
endif()
require_published("failed compile database target")

# A custom producer may use the artifact directory directly. Its newly
# generated database must be accepted even when the CMake tree has none.
set(ENV{FIXTURE_DB_OUTPUT} "${published_database}")
invoke(0 ${cfg_args} --compile-db --json)
unset(ENV{FIXTURE_DB_OUTPUT})
file(READ "${published_database}" actual_database)
string(JSON custom_file GET "${actual_database}" 0 file)
if(NOT custom_file STREQUAL "custom.c" OR
   EXISTS "${cfg_out}/.jh-previous-database")
  message(FATAL_ERROR "custom compile database was not published cleanly")
endif()

# A configure-produced fallback must also remain visible to the publish
# step, with either the custom target or the default one.
set(ENV{FIXTURE_DB_CONFIGURE} "${published_database}")
invoke(0 ${cfg_args} --compile-db --json)
file(READ "${published_database}" actual_database)
string(JSON configured_file GET "${actual_database}" 0 file)
if(NOT configured_file STREQUAL "configured.c")
  message(FATAL_ERROR "compile database from configure was not published")
endif()
string(JSON default_db_manifest REMOVE "${cfg_manifest}" cmake targets)
file(WRITE "${cfg}/.vscode/jaszczurhal.project.json" "${default_db_manifest}")
invoke(0 ${cfg_args} --compile-db --json)
unset(ENV{FIXTURE_DB_CONFIGURE})
file(READ "${published_database}" actual_database)
string(JSON configured_file GET "${actual_database}" 0 file)
if(NOT configured_file STREQUAL "configured.c")
  message(FATAL_ERROR "default target lost the compile database from configure")
endif()

if(NOT CMAKE_HOST_WIN32)
  file(SHA256 "${published_database}" good_database)
  set(ENV{FIXTURE_DB_LINK} "${published_database}")
  invoke(5 ${cfg_args} --compile-db --json)
  unset(ENV{FIXTURE_DB_LINK})
  file(SHA256 "${published_database}" restored_database)
  if(IS_SYMLINK "${published_database}" OR
     NOT restored_database STREQUAL good_database OR
     EXISTS "${cfg_out}/.jh-previous-database")
    message(FATAL_ERROR "failed configure did not restore the previous database")
  endif()
endif()

# Existing manifests may name the former database explicitly while their
# IDE and CI settings migrate independently of the HAL checkout.
string(JSON legacy_manifest SET "${cfg_manifest}" artifacts
  "{\"compileCommands\":\"\${buildDir}/compile_commands_patched.json\"}")
file(WRITE "${cfg}/.vscode/jaszczurhal.project.json" "${legacy_manifest}")
invoke(0 ${cfg_args} --compile-db --json)
text_at("${cfg_out}/compile_commands_patched.json" "legacy manifest database path"
  plan compileDatabase)
file(SHA256 "${cfg_out}/compile_commands_patched.json" legacy_database)
file(SHA256 "${published_database}" modern_database)
if(NOT legacy_database STREQUAL modern_database)
  message(FATAL_ERROR "legacy manifest received a different compile database")
endif()
file(WRITE "${cfg}/.vscode/jaszczurhal.project.json" "${cfg_manifest}")

# A failed link leaves no uploadable file and explains the overflow once,
# then the section of a region that did not overflow.
file(REMOVE "${cfg_tree}/firmware.elf")
set(ENV{FIXTURE_OVERFLOW} 1)
invoke(5 ide build --root "${root}" --project "${cfg}"
  --python "${python_given}" --json)
unset(ENV{FIXTURE_OVERFLOW})
string(JSON message GET "${stdout}" message)
contains("${message}" "CMake build failed with exit code " "build failure")
contains("${stderr}" "\nJaszczurHAL diagnostics:\n  - axis-3: firmware does not fit rp2040/pico region FLASH; linker reports overflow by 1.2 KiB (1234 bytes).\n  - axis-3: section .data will not fit rp2040/pico region RAM.\n"
  "linker diagnostics")
foreach(name elf bin hex uf2 map)
  if(EXISTS "${cfg_out}/firmware.${name}")
    message(FATAL_ERROR "a failed build kept firmware.${name}")
  endif()
endforeach()
if(EXISTS "${cfg_out}/.jh-withdrawn")
  message(FATAL_ERROR "a failed build kept withdrawn artifacts")
endif()
if(NOT EXISTS "${cfg_out}/compile_commands.json")
  message(FATAL_ERROR "A failed build removed the published compile database")
endif()

# RP and STM32 share the publication directory in this fixture. Changing
# the target must replace its ELF and remove the RP-only UF2.
invoke(0 ${cfg_args} --target stm32g474 --board nucleo-g474re)
if(EXISTS "${cfg_out}/firmware.uf2" OR NOT EXISTS "${cfg_out}/firmware.elf")
  message(FATAL_ERROR "The STM32 build did not replace the RP artifacts")
endif()
invoke(0 ${cfg_args})
require_published("switch back to RP")
file(REMOVE "${cfg_tree}/firmware.elf")

# Two builds of one artifact directory at once: the second waits for the
# lock, so the firmware step never overlaps, and plans again, so a stale cache
# both found is reset once. execute_process starts its commands together;
# each runner keeps the output of its jh, so neither writes into the other's
# input.
file(READ "${cfg_tree}/CMakeCache.txt" cache)
string(REGEX REPLACE "CMAKE_HOME_DIRECTORY:INTERNAL=[^\n]*"
  "CMAKE_HOME_DIRECTORY:INTERNAL=${work}/elsewhere" cache "${cache}")
file(WRITE "${cfg_tree}/CMakeCache.txt" "${cache}")
set(runner "execute_process(COMMAND")
foreach(item "${JH}" ${cfg_args})
  string(APPEND runner " [==[${item}]==]")
endforeach()
string(APPEND runner " WORKING_DIRECTORY [==[${JH_WORK}/cwd]==] RESULT_VARIABLE code"
  " OUTPUT_VARIABLE out ERROR_VARIABLE err)\n"
  "file(WRITE \"\${RESULT}\" \"\${code}\\n\${out}\\n\${err}\")\n")
file(WRITE "${work}/run-build.cmake" "${runner}")
set(ENV{FIXTURE_LOG} "${work}/build-log.txt")
execute_process(
  COMMAND "${CMAKE_COMMAND}" "-DRESULT=${work}/build-1.txt" -P "${work}/run-build.cmake"
  COMMAND "${CMAKE_COMMAND}" "-DRESULT=${work}/build-2.txt" -P "${work}/run-build.cmake"
  RESULTS_VARIABLE codes)
unset(ENV{FIXTURE_LOG})
file(READ "${work}/build-log.txt" log)
file(READ "${work}/build-1.txt" first)
file(READ "${work}/build-2.txt" second)
if(NOT codes STREQUAL "0;0" OR NOT first MATCHES "^0\n" OR NOT second MATCHES "^0\n" OR
   NOT log MATCHES "^(start\nend\n)+$")
  message(FATAL_ERROR "concurrent builds overlapped or failed:\n${log}\n${first}\n${second}")
endif()
string(REGEX MATCHALL "warning: stale CMake cache contract changed" resets "${first}${second}")
list(LENGTH resets reset_count)
if(NOT reset_count EQUAL 1)
  message(FATAL_ERROR "the stale cache was reset ${reset_count} times:\n${first}\n${second}")
endif()
require_published("concurrent builds")
if(JH_COMPILE_LOCK)
  # Hold the lock of path in mode while jh runs; jh must announce the wait,
  # then succeed after the holder releases the lock.
  function(lock_waits mode path waiting what)
    execute_process(COMMAND "${JH_COMPILE_LOCK}" ${mode} "${path}" "${waiting}"
      "${JH}" ${ARGN} WORKING_DIRECTORY "${JH_WORK}/cwd"
      RESULT_VARIABLE lock_result OUTPUT_VARIABLE lock_stdout ERROR_VARIABLE lock_stderr
      TIMEOUT 45)
    if(NOT lock_result STREQUAL "0")
      message(FATAL_ERROR "${what}: ${lock_result}\n${lock_stdout}\n${lock_stderr}")
    endif()
  endfunction()
  lock_waits(shared "${cfg}/.build/.jh-build.lock" "waiting for another build"
    "Shared artifact lock fixture failed" ${cfg_args} --configure-only)
  # A clean holds the project lock exclusively and every build shared, so a
  # build waits for a clean and a clean for every build.
  lock_waits(exclusive "${cfg}" "waiting for project lock"
    "A build did not wait for a project clean" ${cfg_args} --configure-only)
  lock_waits(shared "${cfg}" "waiting for project lock"
    "A project clean did not wait for a build"
    ide clean --root "${root}" --project "${cfg}")
  if(EXISTS "${cfg_tree}/CMakeCache.txt")
    message(FATAL_ERROR "The project clean kept the CMake tree after its wait")
  endif()
  lock_waits(shared "${picker}" "waiting for project lock"
    "A refresh changed the editor settings without the project lock"
    ide refresh-intellisense --root "${root}" --project "${picker}" --assembly pico
    --python "${python_given}")
endif()

# --- Build preflight: STM32G474 network modules need the CYW43 profile ---
set(pf "${work}/pf")
file(MAKE_DIRECTORY "${pf}/.vscode")
file(WRITE "${pf}/.vscode/settings.json" "${settings}")
file(WRITE "${pf}/.vscode/jaszczurhal.project.json" "{
  \"project\": \"Fixture\", \"module\": \"app\", \"toolchain\": \"cmake\",
  \"target\": \"stm32g474\", \"board\": \"nucleo-g474re\",
  \"buildDir\": \"\${project}/.build\", \"cmakeBuildDir\": \"\${buildDir}/cmake\",
  \"cmake\": {\"executable\": \"${CMAKE_COMMAND}\", \"generator\": \"${JH_GENERATOR}\",
            \"sourceDir\": \"${source}\", \"cache\": {\"JH_PROJECT_DIR\": \"\${project}\"}}
}
")
file(WRITE "${pf}/hal_project_config.h" "#define HAL_ENABLE_WIFI\n")
set(pf_args compile --root "${root}" --project "${pf}" --python "${python_given}")
set(preflight "axis-2: stm32g474 network modules require the explicit CYW43 gSPI/lwIP backend profile; enabled modules: HAL_ENABLE_WIFI. Define HAL_NETWORK_BACKEND_CYW43, HAL_CYW43_BUS_STM32_GSPI and HAL_CYW43_STACK_LWIP, or disable those modules.")
invoke(0 ${pf_args} --dry-run --json)
plan_list(found preflight)
if(NOT found STREQUAL preflight)
  message(FATAL_ERROR "preflight: ${found}")
endif()
invoke(5 ${pf_args})
contains("${stderr}" "\nJaszczurHAL diagnostics:\n  - ${preflight}\n" "preflight diagnostics")
set(flash_args --root "${root}" --project "${pf}" --python "${python_given}")
invoke(6 ide upload ${flash_args})
contains("${stderr}" "${preflight}" "upload preflight diagnostics")
if(EXISTS "${pf}/.build/cmake")
  message(FATAL_ERROR "the preflight let CMake configure")
endif()
file(WRITE "${pf}/hal_project_config.h" "#define HAL_ENABLE_WIFI\n#define HAL_NETWORK_BACKEND_CYW43\n#define HAL_CYW43_BUS_STM32_GSPI\n#define HAL_CYW43_STACK_LWIP\n")
invoke(0 ${pf_args} --dry-run --json)
string(JSON count LENGTH "${stdout}" plan preflight)
if(NOT count EQUAL 0)
  message(FATAL_ERROR "the CYW43 profile still stops the build: ${stdout}")
endif()

# SWD has no serial device. Only the requested upload target must run,
# and a selection change during configure must prevent even that.
set(flash_manifest "${pf}/.vscode/jaszczurhal.project.json")
file(READ "${flash_manifest}" flash_model)
string(JSON flash_model SET "${flash_model}" cmake cache CMAKE_TOOLCHAIN_FILE
       "\"${source}/toolchain.cmake\"")
string(JSON flash_model SET "${flash_model}" identity
       [=[{"enabled":true,"usbSerialNumber":"no-device"}]=])
file(WRITE "${flash_manifest}" "${flash_model}")
set(flash_tree "${pf}/.build/cmake/stm32g474/nucleo-g474re")
invoke(8 ide clear-identity ${flash_args})
set(ENV{FIXTURE_FAIL} 1)
invoke(6 ide upload ${flash_args})
unset(ENV{FIXTURE_FAIL})
invoke(0 ide upload ${flash_args} --port missing)
if(NOT EXISTS "${flash_tree}/firmware_upload.ran" OR EXISTS "${flash_tree}/firmware.elf")
  message(FATAL_ERROR "OpenOCD did not use only the default firmware_upload target")
endif()
string(JSON flash_model SET "${flash_model}" cmake targets [=[{"upload":"explicit_upload"}]=])
file(WRITE "${flash_manifest}" "${flash_model}")
set(ENV{FIXTURE_CHANGE_ON_CONFIGURE} "${flash_manifest}")
invoke(4 ide upload ${flash_args})
unset(ENV{FIXTURE_CHANGE_ON_CONFIGURE})
if(EXISTS "${flash_tree}/explicit_upload.ran")
  message(FATAL_ERROR "CMake uploaded after the project changed")
endif()
file(WRITE "${flash_manifest}" "${flash_model}")
invoke(0 ide upload ${flash_args})
if(NOT EXISTS "${flash_tree}/explicit_upload.ran")
  message(FATAL_ERROR "The project's upload target was not called")
endif()
string(JSON flash_model SET "${flash_model}" cmake targets upload "\"missing_upload\"")
file(WRITE "${flash_manifest}" "${flash_model}")
invoke(6 ide upload ${flash_args})

# A missing program.
write_configure_project("jh-no-such-cmake" "\${buildDir}/cmake")
invoke(5 ${cfg_args} --configure-only --json)
text_at("command not found: jh-no-such-cmake" "missing program" message)

# A stale cache outside the managed roots stays; the step stops. The tree
# lies in the temporary directory, which must be outside the project and the
# checkout's .build.
if(CMAKE_HOST_WIN32)
  set(temporary "$ENV{TEMP}")
elseif(DEFINED ENV{TMPDIR} AND IS_DIRECTORY "$ENV{TMPDIR}")
  set(temporary "$ENV{TMPDIR}")
else()
  set(temporary "/tmp")
endif()
file(TO_CMAKE_PATH "${temporary}" temporary)
get_filename_component(temporary "${temporary}" REALPATH)
string(RANDOM LENGTH 12 suffix)
set(outside "${temporary}/jh-compile-check-${suffix}")
string(FIND "${outside}/" "${root}/" in_root)
string(FIND "${outside}/" "${cfg}/" in_project)
if(in_root EQUAL 0 OR in_project EQUAL 0)
  message(FATAL_ERROR "the temporary directory ${outside} is not outside the managed roots")
endif()
write_configure_project("${CMAKE_COMMAND}" "${outside}")
set(outside_tree "${outside}/rp2040/pico")
file(MAKE_DIRECTORY "${outside_tree}")
set(foreign "CMAKE_HOME_DIRECTORY:INTERNAL=${work}/elsewhere\n")
file(WRITE "${outside_tree}/CMakeCache.txt" "${foreign}")
# The tree goes before the first check, so a failing check leaves nothing in
# the temporary directory.
invoke_unchecked(${cfg_args} --configure-only --json)
set(kept "")
if(EXISTS "${outside_tree}/CMakeCache.txt")
  file(READ "${outside_tree}/CMakeCache.txt" kept)
endif()
file(REMOVE_RECURSE "${outside}")
if(NOT code STREQUAL "5")
  message(FATAL_ERROR "refused reset: expected exit 5, got ${code}\n${stdout}\n${stderr}")
endif()
string(JSON message GET "${stdout}" message)
slashed(message "${message}")
contains("${message}" "refusing to reset stale CMake cache outside managed artifact roots: ${outside_tree}\n       cached source: ${work}/elsewhere\n       requested source: ${source}"
  "refused reset")
if(NOT kept STREQUAL foreign)
  message(FATAL_ERROR "the refused reset changed the cache")
endif()

# The example queue uses the manifest's board, runs every variant and shares
# the requested budget between workers. The fixture has no SDK requirements.
set(queue "${work}/example queue")
string(SHA256 queue_key "${work}")
string(SUBSTRING "${queue_key}" 0 12 queue_key)
set(queue_a "native_queue_fixture_${queue_key}_a")
set(queue_b "native_queue_fixture_${queue_key}_b")
set(queue_names "${queue_a}" "${queue_b}")
set(logs "${root}/.build/examples/logs")
foreach(name IN LISTS queue_names)
  file(MAKE_DIRECTORY "${queue}/${name}/.vscode")
  file(WRITE "${queue}/${name}/.vscode/jaszczurhal.project.json" "${cfg_manifest}")
  file(WRITE "${queue}/${name}/.vscode/settings.json" "${settings}")
  file(WRITE "${queue}/${name}/.vscode/jaszczurhal.local.json" "{\"board\":\"picow\"}\n")
  file(WRITE "${queue}/${name}/hal_project_config.h"
    "#define JH_PROJECT_VARIANTS(X) X(EXTRA, \"Extra build\", FIXTURE_EXTRA = 1)\n")
endforeach()
if(NOT CMAKE_HOST_WIN32)
  file(CREATE_LINK "${queue}/${queue_a}" "${queue}/linked" SYMBOLIC)
  file(CREATE_LINK "loop" "${queue}/loop" SYMBOLIC)
  file(CREATE_LINK "missing" "${queue}/dangling" SYMBOLIC)
  invoke(0 example list --root "${root}" --input-root "${queue}" --json)
  string(JSON name GET "${stdout}" builds 0 example)
  string(JSON size LENGTH "${stdout}" builds)
  if(NOT name STREQUAL "linked" OR NOT size EQUAL 6)
    message(FATAL_ERROR "directory links and unresolvable links were listed incorrectly: ${stdout}")
  endif()
endif()
set(ENV{CMAKE_BUILD_PARALLEL_LEVEL} 9)
set(ENV{JH_VSCODE_MEMORY_OVERVIEW} 1)
invoke(0 example build --root "${root}" --input-root "${queue}" --target rp2040
  --example "${queue_a}" --example "${queue_b}"
  --jobs 6 --python "${python_given}" --verbose --json)
status(HAL_OK)
string(JSON projects GET "${stdout}" projects)
string(JSON configs GET "${stdout}" configurations)
if(NOT projects EQUAL 2 OR NOT configs EQUAL 4)
  message(FATAL_ERROR "example build selected unexpected configurations: ${stdout}")
endif()
contains("${stderr}" "scheduler: 2 project worker(s), 3 compiler job(s) each" "example budget")
foreach(name IN LISTS queue_names)
  set(log "${logs}/jh_examples_dispatcher_rp2040_${name}.log")
  file(READ "${log}" report)
  file(REMOVE "${log}")
  contains("${report}" "--manifest-only" "manifest-only example build")
  contains("${report}" "--variant EXTRA" "example variant build")
  foreach(variant "" "/variants/EXTRA")
    set(example_out "${queue}/${name}/.build${variant}")
    file(READ "${queue}/${name}/.build/cmake${variant}/rp2040/pico/seen.txt" configured)
    contains("${configured}" "JH_BOARD=pico" "example ignores the local board")
    contains("${configured}" "CMAKE_BUILD_PARALLEL_LEVEL=3" "example child budget")
    contains("${configured}" "JH_VSCODE_MEMORY_OVERVIEW=0" "example child avoids memory overview")
    if(NOT EXISTS "${example_out}/firmware.elf")
      message(FATAL_ERROR "example build did not publish ${example_out}/firmware.elf")
    endif()
  endforeach()
endforeach()
unset(ENV{CMAKE_BUILD_PARALLEL_LEVEL})
unset(ENV{JH_VSCODE_MEMORY_OVERVIEW})

# A split build must be validated as a whole before withdrawing either tree.
set(project "${work}/clean project")
if(CMAKE_HOST_WIN32)
  file(TO_CMAKE_PATH "$ENV{TEMP}" parent)
elseif(DEFINED ENV{TMPDIR})
  set(parent "$ENV{TMPDIR}")
else()
  set(parent "/tmp")
endif()
string(RANDOM LENGTH 16 ALPHABET abcdef0123456789 token)
set(outside "${parent}/jh-clean-${token}")
string(JSON split SET "${manifest}" cmakeBuildDir "\"${project}/cmake-cache\"")
string(JSON unsafe SET "${split}" cmakeBuildDir "\"${outside}\"")
write_project("${unsafe}" "${settings}")
file(WRITE "${project}/hal_project_config.h" "")
file(MAKE_DIRECTORY "${project}/.build" "${outside}/rp2040/pico")
file(WRITE "${project}/.build/firmware.elf" "fixture")
file(WRITE "${outside}/rp2040/pico/CMakeCache.txt" "outside")
set(clean project clean --root "${root}" --project "${project}")
invoke_unchecked(${clean} --json)
if(NOT EXISTS "${project}/.build/firmware.elf" OR
   NOT EXISTS "${outside}/rp2040/pico/CMakeCache.txt")
  file(REMOVE_RECURSE "${outside}")
  message(FATAL_ERROR "Clean changed an output before refusing the unmanaged tree")
endif()
file(REMOVE_RECURSE "${outside}")
if(NOT code STREQUAL "4")
  message(FATAL_ERROR "Clean refusal returned ${code}: ${stderr}")
endif()
status(HAL_EPERM)
set(saved_project "${project}")
set(clean_hal "${work}/clean checkout")
file(MAKE_DIRECTORY "${clean_hal}")
file(COPY "${root}/boards" "${root}/config" DESTINATION "${clean_hal}")
set(project "${clean_hal}/.build/family/project")
string(JSON ancestor SET "${manifest}" buildDir "\"${clean_hal}/.build/family\"")
write_project("${ancestor}" "{}")
file(WRITE "${project}/hal_project_config.h" "")
invoke(4 project clean --root "${clean_hal}" --project "${project}" --json)
status(HAL_EPERM)
if(NOT EXISTS "${project}/hal_project_config.h" OR
   NOT EXISTS "${project}/.vscode/jaszczurhal.project.json")
  message(FATAL_ERROR "Clean removed the project under its artifact directory")
endif()
set(project "${saved_project}")
write_project("${split}" "${settings}")
file(MAKE_DIRECTORY "${project}/cmake-cache/rp2040/pico")
file(WRITE "${project}/cmake-cache/rp2040/pico/CMakeCache.txt" "inside")
invoke(0 ${clean})
invoke(0 ${clean})
if(EXISTS "${project}/.build/firmware.elf" OR
   EXISTS "${project}/cmake-cache/rp2040/pico" OR
   NOT EXISTS "${project}/.build/.jh-build.lock")
  message(FATAL_ERROR "Clean did not withdraw both managed outputs under a stable build lock")
endif()

# Reject a truncated image during the build, before opening a volume.
write_configure_project("${CMAKE_COMMAND}" "\${buildDir}/cmake")
set(uf2_args ide upload-uf2 --root "${root}" --project "${cfg}"
  --python "${python_given}")
file(REMOVE "${cfg_tree}/firmware.elf")
set(ENV{FIXTURE_INVALID_UF2} 1)
invoke(5 ${uf2_args})
unset(ENV{FIXTURE_INVALID_UF2})
contains("${stderr}" "UF2" "reject the fixture image before device access")
file(REMOVE "${cfg_tree}/firmware.elf")
set(ENV{FIXTURE_CHANGE_MANIFEST} "${cfg}/.vscode/jaszczurhal.project.json")
invoke(4 ${uf2_args})
unset(ENV{FIXTURE_CHANGE_MANIFEST})
contains("${stderr}" "project configuration changed before upload" "stop a changed selection")
if(CMAKE_HOST_WIN32)
  # A py-only installation, a configured interpreter, then a launcher
  # unable to locate Python 3. Inspect the value CMake actually received.
  write_configure_project("${CMAKE_COMMAND}" "\${buildDir}/cmake")
  set(saved_path "$ENV{PATH}")
  file(COPY_FILE "${JH_COMPILE_COPIES}" "${work}/bin/py.exe")
  set(ENV{PATH} "${work}/bin;${saved_path}")
  set(ENV{JH_TEST_PY_LAUNCHER} "${python}")
  set(editor_build ide build --root "${root}" --project "${cfg}")
  invoke(0 ${editor_build})
  seen(Python3_EXECUTABLE "${python}")
  file(WRITE "${work}/bin/python.exe" "")
  set(ENV{JH_COMPONENT_PYTHON} "${work}/bin/python.exe")
  invoke(0 ${editor_build})
  seen(Python3_EXECUTABLE "${work}/bin/python.exe")
  unset(ENV{JH_COMPONENT_PYTHON})
  unset(ENV{JH_TEST_PY_LAUNCHER})
  invoke(0 ${editor_build})
  seen(Python3_EXECUTABLE "${work}/bin/python.exe")
  set(ENV{PATH} "${saved_path}")
endif()
file(REMOVE_RECURSE "${JH_WORK}")
