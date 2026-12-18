# Freeze one STM32 assembly in an installed library. The consumer derives its
# own expected configuration, including its compiler ABI, before linking.
cmake_minimum_required(VERSION 3.22)
find_program(gcc arm-none-eabi-gcc)
if(NOT gcc)
  message(STATUS "Skipping hardware package: arm-none-eabi-gcc unavailable")
  return()
endif()
include("${CMAKE_CURRENT_LIST_DIR}/stm32_library.cmake")
stm32_work("hardware package")
set(build "${work}/library")
set(soft "${work}/soft library")
set(prefix "${work}/package prefix")
set(soft_prefix "${work}/soft prefix")
list(JOIN arch " " flags)
set(compiler --compiler "${gcc}")
foreach(flag IN LISTS arch)
  list(APPEND compiler "--compiler-flag=${flag}")
endforeach()
set(app [=[#include <hal/core/hal_config.h>
#include <hal/can/hal_can.h>

static const hal_can_config_t can1 = JH_HW_NODE_HAT_CAN1_CONFIG_INIT;

int main(void) { return (int)sizeof(can1) - (int)sizeof(hal_can_config_t); }
]=])
function(configuration path pin)
  file(READ "${fixtures}/hal/nucleo-canhat/device_tree.json" data)
  string(JSON data SET "${data}" assemblies canhat nodes hat.relay1 pins out "\"${pin}\"")
  file(MAKE_DIRECTORY "${path}")
  file(WRITE "${path}/device_tree.json" "${data}")
  file(WRITE "${path}/hal_project_config.h" "#pragma once\n#define HAL_ENABLE_STM32G474_FDCAN\n${ARGN}")
endfunction()

set(config "${work}/config a")
configuration("${config}" PC3)
set(selection --target stm32g474 --assembly canhat --library-only)
if(CMAKE_HOST_WIN32)
  set(library "${JH}" library build --root "${ROOT}" ${selection}
    --project-config "${config}" --output "${build}" --jobs 3)
else()
  set(library "${ROOT}/scripts/build_link_library.sh" ${selection}
    -p "${config}" -o "${build}" -j 3)
endif()
run(success ${library} --clean)
run(success "${CMAKE_COMMAND}" --install "${build}" --prefix "${prefix}")
build_stm32_package("${soft}" "${soft_prefix}" "-DHAL_PROJECT_CONFIG_DIR=${config}"
  -DJH_ASSEMBLY=canhat -DSTM32_FLOAT_ABI=soft)

foreach(relative IN ITEMS lib/libJaszczurHAL.a include/generated/jh_hardware.h
    include/generated/jh_board_config.h include/generated/jh_link_contract.h
    "${share}/jh_hardware_resolved.json" "${share}/jh_hardware_config.json"
    "${share}/jh_link_contract_reference.c")
  if(NOT EXISTS "${prefix}/${relative}" OR IS_DIRECTORY "${prefix}/${relative}")
    message(FATAL_ERROR "Missing installed file: ${relative}")
  endif()
endforeach()
if(EXISTS "${prefix}/${share}/jh_board_resolved.json")
  message(FATAL_ERROR "Stale board record in device tree package")
endif()
include("${soft_prefix}/${share}/jh_hardware_config.cmake")
contains("${JH_HARDWARE_ABI}" "__SOFTFP__=1" "soft-float archive")
set(soft_hash "${JH_CONFIG_SHA256}")
include("${prefix}/${share}/jh_hardware_config.cmake")
contains("${JH_HARDWARE_ABI}" "__ARM_PCS_VFP=1" "hard-float archive")
if(soft_hash STREQUAL JH_CONFIG_SHA256 OR NOT JH_TARGET_SELECTOR STREQUAL "HAL_TARGET_STM32G474")
  message(FATAL_ERROR "Incorrect ABI hash or target selector")
endif()
set(identity hardware identity --root "${ROOT}" --assembly canhat ${compiler} --config-dir)
invoke(0 ${identity} "${config}")
expect(stdout "${JH_CONFIG_SHA256}" configSha256)
if(EXISTS "${build}/CMakeFiles/JaszczurHAL.dir/flags.make")
  file(READ "${build}/CMakeFiles/JaszczurHAL.dir/flags.make" options)
else()
  # The native library runner also exports the commands with Ninja.
  file(READ "${build}/compile_commands.json" options)
endif()
foreach(key IN ITEMS HAL_ENABLE_I2C_SLAVE HAL_STM32G474_CLOCK_HSE_160MHZ)
  lacks("${options}" "${key}" "unexpected preset")
endforeach()

# Repair a partial installation, then relocate it and compile status consumers.
file(STRINGS "${ROOT}/third_party/jhbase_version.conf" revision REGEX "^JHBASE_REF=[A-Za-z0-9_]+$")
string(REPLACE "JHBASE_REF=" "" revision "${revision}")
run(success "${CMAKE_COMMAND}" "-DJH_PACKAGE_BUILD=${build}"
  "-DJH_PACKAGE_WORK=${work}/status consumer" "-DJH_PACKAGE_JHBASE_REF=${revision}"
  -P "${ROOT}/tests/check_library_package.cmake")

# Compile the application's own link signature against the frozen package
# headers. Additional compiler switches deliberately bypass finalization.
set(layout "another struct layout than the configuration")
set(unresolved "undefined reference to `jh_board_contract_")
function(direct_link name package pin expected)
  set(dir "${work}/direct ${name}")
  set(generated "${dir}/generated")
  set(inputs "${dir}/inputs")
  configuration("${inputs}" "${pin}")
  set(args --root "${ROOT}" --config-dir "${inputs}" --output-dir "${generated}")
  invoke(0 hardware resolve ${args} --assembly canhat)
  invoke(0 hardware finalize ${args} --hardware "${generated}/jh_hardware_resolved.json"
    --hardware-header "${generated}/jh_hardware.h" ${compiler})
  if(name STREQUAL "pragma")
    file(WRITE "${dir}/app.c" "#pragma pack(push, 1)\n${app}")
  else()
    file(WRITE "${dir}/app.c" "${app}")
  endif()
  set(defines "${JH_BOARD_COMPILE_DEFINITIONS}")
  list(TRANSFORM defines PREPEND -D)
  link_stm32_package("${expected}" "${package}" "${dir}/app.c" "${generated}/jh_link_contract_reference.c"
    "${dir}/app.elf" ${ARGN} "-I${inputs}"
    "-DJH_HARDWARE_HEADER=\"${package}/include/generated/jh_hardware.h\"" ${defines})
  if(name STREQUAL "mismatch")
    set(linker_error "${stderr}")
    invoke(0 ${identity} "${inputs}")
    string(JSON hash GET "${stdout}" configSha256)
    string(SUBSTRING "${hash}" 0 12 suffix)
    if(NOT linker_error MATCHES "${unresolved}[a-zA-Z0-9_]+_${suffix}'")
      message(FATAL_ERROR "Missing contract for ${hash}: ${linker_error}")
    endif()
  endif()
endfunction()
direct_link(match "${prefix}" PC3 success)
direct_link(mismatch "${prefix}" PC4 "${unresolved}")
direct_link(abi "${soft_prefix}" PC3 "${unresolved}")
direct_link(packed "${prefix}" PC3 "${layout}" -fpack-struct=1)
direct_link("short enums" "${prefix}" PC3 "${layout}" -fno-short-enums)
direct_link(pragma "${prefix}" PC3 "${layout}")

# Distinguish failures during configure from those only visible when a
# generator expression is evaluated while compiling an application unit.
function(consumer name package options stage expected)
  set(project "${work}/consumer ${name}/project")
  set(inputs "${work}/consumer ${name}/inputs")
  set(binary "${work}/consumer ${name}/build")
  if(name STREQUAL "pin")
    configuration("${inputs}" PC4)
  elseif(name STREQUAL "flags")
    configuration("${inputs}" PC3 "#define HAL_ENABLE_UART\n")
  else()
    configuration("${inputs}" PC3)
  endif()
  file(MAKE_DIRECTORY "${project}")
  file(WRITE "${project}/app.c" "${app}")
  string(CONFIGURE [=[
cmake_minimum_required(VERSION 3.22)
project(package_consumer C)
include("@ROOT@/cmake/jh_hal_package.cmake")
add_executable(app app.c)
target_compile_options(app PRIVATE @options@ -Wall -Wextra -Werror)
target_link_options(app PRIVATE @flags@ -nostdlib -Wl,-e,main -Wl,--gc-sections)
jh_link_hal_package(app PACKAGE "@package@" CONFIG_DIR "@inputs@" ASSEMBLY canhat)
]=] source @ONLY)
  file(WRITE "${project}/CMakeLists.txt" "${source}")
  set(configure "${CMAKE_COMMAND}" -S "${project}" -B "${binary}" "${toolchain}" ${ARGN})
  if(stage STREQUAL "configure")
    run("${expected}" ${configure})
    contains("${stderr}" "[JH-HW-PACKAGE]" "${name} rejected before linking")
  else()
    run(success ${configure})
    run("${expected}" "${CMAKE_COMMAND}" --build "${binary}")
    if(NOT expected STREQUAL "success" AND EXISTS "${binary}/app")
      message(FATAL_ERROR "Produced an incompatible executable in ${binary}")
    endif()
  endif()
endfunction()

consumer(match "${prefix}" "${flags}" build success)
consumer(pin "${prefix}" "${flags}" configure "another hardware")
consumer(flags "${prefix}" "${flags}" configure "program configuration")
consumer(abi "${soft_prefix}" "${flags}" configure "compiler ABI")
consumer(release "${prefix}" "-mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16" configure "compiler ABI"
  -DCMAKE_BUILD_TYPE=Release "-DCMAKE_C_FLAGS_RELEASE=-O2 -mfloat-abi=soft")
consumer(packed "${prefix}" "${flags} -fpack-struct=1" configure "compiler ABI")
consumer(genex "${prefix}" "${flags} $<$<COMPILE_LANGUAGE:C>:-mfloat-abi=soft>"
  build "compiled with another ABI than the configuration")
consumer("packed genex" "${prefix}" "${flags} $<$<COMPILE_LANGUAGE:C>:-fpack-struct=1>" build "${layout}")

# A no-op reconfigure must retain headers exported next to the archive.
run(success ${library})
if(NOT EXISTS "${build}/include/generated/jh_hardware.h")
  message(FATAL_ERROR "Library rebuild removed its exported hardware header")
endif()
file(REMOVE_RECURSE "${work}")
