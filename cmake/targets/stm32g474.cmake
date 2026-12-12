# ─────────────────────────────────────────────────────────────────────────────
# JaszczurHAL stm32g474 firmware recipe.
#
# Included by cmake/jh_firmware_project after enable_language(C CXX ASM) with the
# STM32 cross toolchain (CMAKE_TOOLCHAIN_FILE=link_libraries/stm32_lib/toolchain_stm32g474.cmake,
# passed via the manifest cache). Delegates the link to the reusable L1 recipe
# and exposes the stable firmware* targets.
#
# Entry contract:
#   - Projects that define app_start/app_task0[/app_task1] directly
#     are built as-is; HAL_ENABLE_APP_TASK1 comes from their hal_project_config.h.
#   - Projects using the Fiesta initialization/looper convention (they ship a
#     firmware_entry.h) get a generated adapter (build dir only).
#     FIESTA_ENABLE_CORE1=1 additionally requires HAL_ENABLE_APP_TASK1 in the
#     normal project feature inputs so requested/resolved and the link contract
#     describe the compiled entry path.
#
# Optional manifest cache inputs (target-unaware, declared by the project):
#   JH_EXTRA_INCLUDES  extra include dirs (';'-separated)
#   OPENOCD_BIN / OPENOCD_INTERFACE / OPENOCD_TARGET / OPENOCD_SERIAL
# Compile definitions come only from hal_project_config.h and its variant.
# ─────────────────────────────────────────────────────────────────────────────

include("${JH_ROOT}/link_libraries/stm32_lib/jh_stm32g474_firmware.cmake")
include("${JH_ROOT}/link_libraries/stm32_lib/freertos_stm32g474.cmake")
include("${JH_ROOT}/cmake/jh_entry_adapter.cmake")
include("${JH_ROOT}/cmake/jh_cyw43_driver.cmake")

# A device tree build signs its configuration with the ABI of these flags.
if(JH_DEVICE_TREE_BUILD)
    jh_finalize_hardware_abi(FLAGS ${JH_STM32G474_ARCH_FLAGS})
endif()

set(JH_EXTRA_INCLUDES "" CACHE STRING "Extra include dirs for the firmware")
set(JH_EXTRA_LIBRARIES "" CACHE STRING "Extra flat library dirs to compile+include (';'-separated), e.g. Credentials")
set(JH_LINK_LIBRARIES "" CACHE STRING "Precompiled static archives or CMake library targets (';'-separated)")
set(OPENOCD_BIN "openocd" CACHE STRING "OpenOCD executable")
set(OPENOCD_INTERFACE "interface/stlink.cfg" CACHE STRING "OpenOCD interface script")
set(OPENOCD_TARGET "target/stm32g4x.cfg" CACHE STRING "OpenOCD target script")
set(OPENOCD_SERIAL "" CACHE STRING "Optional exact OpenOCD probe serial")

jh_resolve_project_sources(_sources)

# Extra flat libraries (the STM32 counterpart of the RP2040 recipe's
# --libraries): each dir's C/C++ sources are compiled and its root is added to
# the include path. This is how an external library like Credentials is linked
# into a bare-metal STM32 build.
set(_extra_lib_includes "")
foreach(_lib IN LISTS JH_EXTRA_LIBRARIES)
    if(_lib AND IS_DIRECTORY "${_lib}")
        file(GLOB _lib_sources CONFIGURE_DEPENDS
            "${_lib}/*.c" "${_lib}/*.cpp" "${_lib}/*.cc")
        list(APPEND _sources ${_lib_sources})
        list(APPEND _extra_lib_includes "${_lib}")
    elseif(_lib)
        message(WARNING "jh-firmware[stm32g474]: JH_EXTRA_LIBRARIES entry not a dir: ${_lib}")
    endif()
endforeach()

set(_defines
    HAL_PROVIDE_APP_ENTRY=1
    ${JH_BOARD_COMPILE_DEFINITIONS}
    ${_jh_project_plain_definitions})
# A device tree build names its jh_hardware.h for the hook in every unit.
if(JH_HARDWARE_DEFINITION)
    list(APPEND _defines "${JH_HARDWARE_DEFINITION}")
endif()
set(_feature_defines ${JH_RESOLVED_FEATURES})
list(APPEND _sources "${JH_BOARD_GENERATED_DIR}/jh_link_contract_reference.c")
list(APPEND _sources "${JH_BOARD_GENERATED_DIR}/jh_link_contract_definition.c")
jh_build_define_value(_stm32_main_stack_size HAL_STM32_MAIN_STACK_SIZE
    ${JH_BOARD_COMPILE_DEFINITIONS})
jh_build_define_value(_stm32_littlefs_size HAL_STM32_FLASH_LITTLEFS_SIZE
    ${JH_BOARD_COMPILE_DEFINITIONS})
jh_build_define_value(_stm32_eeprom_size HAL_STM32_FLASH_EEPROM_SIZE
    ${JH_BOARD_COMPILE_DEFINITIONS})
jh_cmake_defines_contain(
    _stm32_has_littlefs HAL_ENABLE_LITTLEFS ${_feature_defines})
if(_stm32_has_littlefs AND "${_stm32_littlefs_size}" STREQUAL "")
    list(APPEND _defines HAL_STM32_FLASH_LITTLEFS_SIZE=65536u)
    set(_stm32_littlefs_size "65536")
endif()

# Fiesta-convention projects: bridge initialization/looper -> app_* via the
# shared generated adapter. Direct-entry projects define app_start directly.
jh_generate_entry_adapter("${JH_PROJECT_DIR}" "${CMAKE_BINARY_DIR}/generated" _adapter _core1)
if(_adapter)
    jh_validate_entry_adapter_features(
        "${_core1}" ${JH_RESOLVED_FEATURES})
    list(APPEND _sources "${_adapter}")
endif()

# HAL_RAM_CODE_SOURCES: project files whose code runs from CCM SRAM.
include("${JH_ROOT}/cmake/jh_ram_code.cmake")
jh_ram_code_from_project(_jh_ram_code_sources
    BASE_DIR "${JH_PROJECT_DIR}" SOURCES ${_sources})

jh_add_stm32g474_firmware(firmware
    JH_ROOT "${JH_ROOT}"
    SOURCES ${_sources}
    RAM_CODE_SOURCES ${_jh_ram_code_sources}
    INCLUDES "${JH_PROJECT_DIR}" "${JH_BOARD_GENERATED_DIR}"
        ${JH_EXTRA_INCLUDES} ${_extra_lib_includes}
    DEFINES ${_defines}
    FEATURES ${JH_PROJECT_FEATURES}
    RESOLVED_FEATURES ${JH_RESOLVED_FEATURES}
    LIBRARIES ${JH_LINK_LIBRARIES}
)
# Feature definitions of the variant reach the compiler before the header,
# like any definition; the features come from JH_PROJECT_FEATURES above.
target_compile_definitions(firmware PRIVATE ${_jh_project_feature_definitions})

jh_build_defined(_stm32_has_bluetooth_classic_hid
    JH_BLUETOOTH_CLASSIC_HID_PROBE ${JH_BOARD_COMPILE_DEFINITIONS})
jh_build_defined(_stm32_has_cyw43_gspi HAL_CYW43_BUS_STM32_GSPI
    ${JH_BOARD_COMPILE_DEFINITIONS})
if(_stm32_has_bluetooth_classic_hid AND NOT _stm32_has_cyw43_gspi)
    message(FATAL_ERROR
        "JH_BLUETOOTH_CLASSIC_HID_PROBE requires a CYW43 board profile")
endif()
if(_stm32_has_cyw43_gspi)
    jh_build_defined(_stm32_has_cyw43_lwip HAL_CYW43_STACK_LWIP
        ${JH_BOARD_COMPILE_DEFINITIONS})
    jh_build_defined(_stm32_has_bluetooth_stage1
        JH_BLUETOOTH_STAGE1_PROBE ${JH_BOARD_COMPILE_DEFINITIONS})
    jh_cmake_defines_contain(_stm32_has_ble
        HAL_ENABLE_BLE ${_feature_defines})
    jh_cmake_defines_contain(_stm32_has_ble_stream
        HAL_ENABLE_BLE_STREAM ${_feature_defines})
    jh_cmake_defines_contain(_stm32_has_bluetooth_classic
        HAL_ENABLE_BLUETOOTH_CLASSIC ${_feature_defines})
    jh_cmake_defines_contain(_stm32_has_bluetooth_hid_host
        HAL_ENABLE_BLUETOOTH_HID_HOST ${_feature_defines})
    jh_cmake_defines_contain(_stm32_has_bluetooth_a2dp_sink
        HAL_ENABLE_BLUETOOTH_A2DP_SINK ${_feature_defines})
    jh_cmake_defines_contain(_stm32_has_bluetooth_avrcp_target
        HAL_ENABLE_BLUETOOTH_AVRCP_TARGET ${_feature_defines})
    jh_cmake_defines_contain(_stm32_has_ota
        HAL_ENABLE_OTA ${_feature_defines})
    jh_target_enable_cyw43_feature_stack(firmware
        LWIP "${_stm32_has_cyw43_lwip}"
        OTA "${_stm32_has_ota}"
        BLUETOOTH_STAGE1 "${_stm32_has_bluetooth_stage1}"
        BLUETOOTH_CLASSIC_HID "${_stm32_has_bluetooth_classic_hid}"
        CLASSIC "${_stm32_has_bluetooth_classic}"
        HID_HOST "${_stm32_has_bluetooth_hid_host}"
        A2DP_SINK "${_stm32_has_bluetooth_a2dp_sink}"
        AVRCP_TARGET "${_stm32_has_bluetooth_avrcp_target}"
        BLE "${_stm32_has_ble}"
        BLE_STREAM "${_stm32_has_ble_stream}")
endif()

if(NOT "${_stm32_main_stack_size}" STREQUAL "")
    target_link_options(firmware PRIVATE
        "-Wl,--defsym=HAL_STM32_MIN_STACK_SIZE=${_stm32_main_stack_size}"
    )
endif()
if(NOT "${_stm32_littlefs_size}" STREQUAL "")
    target_link_options(firmware PRIVATE
        "-Wl,--defsym=HAL_STM32_FLASH_LITTLEFS_SIZE=${_stm32_littlefs_size}"
    )
endif()
if(NOT "${_stm32_eeprom_size}" STREQUAL "")
    target_link_options(firmware PRIVATE
        "-Wl,--defsym=HAL_STM32_FLASH_EEPROM_SIZE=${_stm32_eeprom_size}"
    )
endif()
jh_cmake_defines_contain(
    _stm32_has_freertos HAL_ENABLE_FREERTOS ${_feature_defines})
if(_stm32_has_freertos)
    jh_stm32g474_enable_freertos(firmware)
endif()

add_custom_command(TARGET firmware POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${JH_ARTIFACT_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:firmware>" "${JH_ARTIFACT_DIR}/firmware.elf"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE_DIR:firmware>/firmware.bin"
            "${JH_ARTIFACT_DIR}/firmware.bin"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE_DIR:firmware>/firmware.hex"
            "${JH_ARTIFACT_DIR}/firmware.hex"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE_DIR:firmware>/firmware.map"
            "${JH_ARTIFACT_DIR}/firmware.map"
    VERBATIM
)

add_custom_target(firmware_debug DEPENDS firmware)
add_custom_target(firmware_compile_db COMMAND "${CMAKE_COMMAND}" -E true)
jh_stm32g474_add_openocd_upload(firmware_upload
    ELF_TARGET firmware
    OPENOCD_BIN "${OPENOCD_BIN}"
    OPENOCD_INTERFACE "${OPENOCD_INTERFACE}"
    OPENOCD_TARGET "${OPENOCD_TARGET}"
    OPENOCD_SERIAL "${OPENOCD_SERIAL}"
)

message(STATUS "jh-firmware[stm32g474]: sources=${JH_PROJECT_DIR} extra_inc=${JH_EXTRA_INCLUDES} link_libs=${JH_LINK_LIBRARIES}")
