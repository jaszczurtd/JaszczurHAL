# Common host setup and cross toolchain for the STM32 library tests.
include("${CMAKE_CURRENT_LIST_DIR}/hardware_cli.cmake")
set(ENV{JH_EXECUTABLE} "${JH}")
set(ENV{JH_EXECUTABLE_ROOT} "${ROOT}")
set(share share/JaszczurHAL/generated)
set(stm "${ROOT}/link_libraries/stm32_lib")
set(toolchain "-DCMAKE_TOOLCHAIN_FILE=${stm}/toolchain_stm32g474.cmake")
set(arch -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard)

# Board and library generation requires a managed directory. An external
# host build gets its own scratch location under the checkout's .build.
function(stm32_work name)
  set(managed "${ROOT}/.build")
  cmake_path(IS_PREFIX managed "${JH_WORK}" NORMALIZE local)
  if(local)
    set(dir "${JH_WORK}/${name}")
  else()
    string(SHA256 key "${JH_WORK}")
    string(SUBSTRING "${key}" 0 16 key)
    set(dir "${managed}/tests/${name} ${key}")
  endif()
  file(REMOVE_RECURSE "${dir}")
  set(work "${dir}" PARENT_SCOPE)
endfunction()

function(run expected)
  execute_process(COMMAND ${ARGN} WORKING_DIRECTORY "${JH_WORK}/cwd"
    RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 240)
  if(expected STREQUAL "success")
    if(NOT code STREQUAL "0")
      message(FATAL_ERROR "${ARGN} failed (${code}):\n${out}\n${err}")
    endif()
  else()
    if(code STREQUAL "0")
      message(FATAL_ERROR "${ARGN} succeeded, expected '${expected}'")
    endif()
    # CMake may wrap diagnostics within the sentence, depending on path length.
    string(REGEX REPLACE "[ \r\n\t]+" " " diagnostic "${out}\n${err}")
    contains("${diagnostic}" "${expected}" "expected rejection")
  endif()
  set(stdout "${out}" PARENT_SCOPE)
  set(stderr "${err}" PARENT_SCOPE)
endfunction()

function(build_stm32_package build prefix)
  run(success "${CMAKE_COMMAND}" -S "${stm}" -B "${build}" "${toolchain}" ${ARGN})
  run(success "${CMAKE_COMMAND}" --build "${build}" --parallel 3)
  run(success "${CMAKE_COMMAND}" --install "${build}" --prefix "${prefix}")
endfunction()

function(link_stm32_package expected prefix source reference output)
  run("${expected}" "${gcc}" ${arch} -std=c11 -Wall -Wextra -Werror
    -ffunction-sections -fdata-sections "-I${prefix}/include" "-I${prefix}/include/generated"
    -DHAL_TARGET_STM32G474=1 ${ARGN} "${source}" "${reference}" "${prefix}/lib/libJaszczurHAL.a"
    -nostdlib -Wl,-e,main -Wl,--gc-sections -o "${output}")
  set(stderr "${stderr}" PARENT_SCOPE)
endfunction()
