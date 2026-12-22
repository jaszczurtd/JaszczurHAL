# Run the same private-layout adapter as runmefirst.ps1 against local ZIPs.
# System OpenOCD must provide all targets in a single scripts directory.
function(check_windows_tools)
  set(work "${JH_WORK}/windows")
  set(release "${base}/windows")
  set(tools "${work}/private tools")
  set(pkg "${work}/package")
  set(bin "${work}/system/bin")
  file(MAKE_DIRECTORY "${pkg}/bin" "${bin}")
  foreach(program IN ITEMS cmake ninja arm-none-eabi-gcc arm-none-eabi-g++ openocd picotool)
    file(COPY_FILE "${JH_WINDOWS_FIXTURE}" "${bin}/${program}.exe")
  endforeach()
  foreach(program IN ITEMS ar ranlib objdump objcopy gdb)
    file(WRITE "${bin}/arm-none-eabi-${program}.exe" "")
  endforeach()
  foreach(program IN ITEMS g++ ar ranlib objdump objcopy)
    file(WRITE "${pkg}/bin/riscv32-unknown-elf-${program}.exe" "")
  endforeach()
  file(COPY_FILE "${JH_WINDOWS_FIXTURE}" "${pkg}/bin/riscv32-unknown-elf-gcc.exe")
  file(COPY_FILE "${JH_WINDOWS_FIXTURE}" "${pkg}/bin/openocd.exe")
  set(scripts board/st_nucleo_g4.cfg interface/cmsis-dap.cfg interface/stlink.cfg
              target/rp2040.cfg target/rp2350.cfg target/stm32g4x.cfg)
  foreach(script IN LISTS scripts)
    file(WRITE "${pkg}/scripts/${script}" "")
  endforeach()
  set(exclude "scripts/target/other.cfg")
  file(WRITE "${pkg}/${exclude}" "omit\n")
  set(archive "${work}/v1/riscv-toolchain-14-x64-win.zip")
  file(MAKE_DIRECTORY "${work}/v1")
  execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${archive}" --format=zip bin scripts
                  WORKING_DIRECTORY "${pkg}" COMMAND_ERROR_IS_FATAL ANY)
  file(SHA256 "${archive}" digest)
  file(WRITE "${root}/third_party/jhbase/third_party/riscv_toolchain_version.conf"
       "RISCV_TOOLCHAIN_TAG=v1\nRISCV_TOOLCHAIN_ASSET_STEM=riscv-toolchain-14\n"
       "RISCV_TOOLCHAIN_TRIPLE=riscv32-unknown-elf\nRISCV_TOOLCHAIN_GCC_MAJOR=14\n"
       "RISCV_TOOLCHAIN_RELEASE_BASE=${release}\nRISCV_TOOLCHAIN_SHA256_X64_WIN=${digest}\n")
  set(pins "${root}/third_party/windows_tools_version.conf")
  file(WRITE "${pins}" "WINDOWS_OPENOCD_EXCLUDE=${exclude}\n")
  set(prefixes CMAKE NINJA GNU_ARM OPENOCD PICOTOOL)
  set(names cmake ninja arm-none-eabi-gcc openocd picotool)
  foreach(prefix name IN ZIP_LISTS prefixes names)
    file(APPEND "${pins}"
         "WINDOWS_${prefix}_VERSION=2.3.1\nWINDOWS_${prefix}_URL=${release}/v1/riscv-toolchain-14-x64-win.zip\n"
         "WINDOWS_${prefix}_SHA256=${digest}\nWINDOWS_${prefix}_EXECUTABLE=${name}.exe\n")
  endforeach()

  unset(ENV{JH_WINDOWS_TOOLS_PATH})
  unset(ENV{JH_TEST_FAIL_CSTDLIB})
  set(ENV{JH_WITH_INSTALLER} OFF)
  # Use the bootstrap supplied by check_component_manager for the helper.
  # Reusing the default CLI would run a version probe instead.
  set(ENV{JH_COMPONENT_EXECUTABLE} "${bin}/cmake.exe")
  set(previous "$ENV{PATH}")
  set(ENV{PATH} "${bin}")
  set(command "${CMAKE_COMMAND}" -P "${JH_HAL_SOURCE}/scripts/jh_components.cmake" -- windows-tools
              --repo-root "${root}" --tools-root "${tools}" --build-root "${work}/build dir")
  # Reuse the versioned folder left by the shared ON installer. This tool
  # is absent from the usable system PATH until the second iteration.
  set(managed "${tools}/openocd-2.3.1")
  file(WRITE "${managed}/.jhbase-component"
       "windows|1|${release}/v1/riscv-toolchain-14-x64-win.zip|${digest}|openocd.exe|${exclude}\n")
  file(WRITE "${managed}/old.exe" "shared\n")
  foreach(source IN ITEMS managed system)
    if(source STREQUAL "managed")
      set(expected "${tools}/openocd-2.3.1/bin/openocd.exe")
    else()
      file(COPY "${pkg}/scripts" DESTINATION "${work}/system/share/openocd")
      set(expected "${bin}/openocd.exe")
    endif()
    execute_process(COMMAND ${command} COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${tools}/resolved-tools.json" state)
    string(JSON actual GET "${state}" openocd)
    slashed(actual "${actual}")
    if(NOT actual STREQUAL expected)
      message(FATAL_ERROR "Expected ${source} OpenOCD at ${expected}, got ${actual}")
    endif()
    execute_process(COMMAND ${command} --verify-only COMMAND_ERROR_IS_FATAL ANY)
  endforeach()
  # A compiler that exists but cannot compile must fail the probe. This also
  # catches silently skipping the <cstdlib> check in verify-only mode.
  set(ENV{JH_TEST_FAIL_CSTDLIB} 1)
  execute_process(COMMAND ${command} --verify-only RESULT_VARIABLE rc
                  ERROR_VARIABLE diagnostic)
  if(rc EQUAL 0 OR NOT diagnostic MATCHES "GNU Arm self-check could not compile")
    message(FATAL_ERROR "The C++ probe did not reject a broken compiler: ${diagnostic}")
  endif()
  set(ENV{PATH} "${previous}")
  unset(ENV{JH_TEST_FAIL_CSTDLIB})
  if(EXISTS "${managed}/.jhbase-component" OR EXISTS "${managed}/old.exe")
    message(FATAL_ERROR "Private install did not replace the managed OpenOCD tree")
  endif()
  file(READ "${root}/config/tooling/artifacts.json" metadata)
  string(JSON version GET "${metadata}" archiveMetadata versionStamp)
  file(READ "${managed}/${version}" stamp)
  string(SHA256 excluded "${exclude}")
  if(EXISTS "${managed}/${exclude}" OR
     NOT stamp STREQUAL "openocd|2.3.1|${digest}|exclude-${excluded}\n")
    message(FATAL_ERROR "Windows archive exclusions or stamp changed: ${stamp}")
  endif()
endfunction()

check_windows_tools()
