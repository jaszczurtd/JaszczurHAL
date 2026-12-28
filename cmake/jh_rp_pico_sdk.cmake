include_guard(GLOBAL)

if(NOT DEFINED JH_ROOT OR NOT IS_DIRECTORY "${JH_ROOT}/src")
    message(FATAL_ERROR "JH_ROOT must point to the JaszczurHAL repository")
endif()
if(NOT DEFINED JH_RP_TARGET_DEFINE OR "${JH_RP_TARGET_DEFINE}" STREQUAL "")
    message(FATAL_ERROR "JH_RP_TARGET_DEFINE must select an RP target")
endif()
if(JH_RP_TARGET_DEFINE STREQUAL "HAL_TARGET_RP2040")
    set(JH_RP_TARGET_NAME "rp2040")
elseif(JH_RP_TARGET_DEFINE STREQUAL "HAL_TARGET_RP2350_ARM")
    set(JH_RP_TARGET_NAME "rp2350-arm")
elseif(JH_RP_TARGET_DEFINE STREQUAL "HAL_TARGET_RP2350_RISCV")
    set(JH_RP_TARGET_NAME "rp2350-riscv")
else()
    message(FATAL_ERROR
        "Unknown native RP target define: ${JH_RP_TARGET_DEFINE}")
endif()

include("${JH_ROOT}/cmake/jh_rp_sdk_support.cmake")
include("${JH_ROOT}/cmake/jh_project_config.cmake")
jh_rp_check_pico_sdk_version()
jh_rp_remove_stale_flash_region()
jh_rp_import_picotool()

pico_sdk_init()

set(SRC "${JH_ROOT}/src")
include("${JH_ROOT}/cmake/jh_cyw43_driver.cmake")
include("${JH_ROOT}/cmake/jh_rp_hal_sources.cmake")
include("${JH_ROOT}/cmake/jh_bearssl.cmake")
include("${JH_ROOT}/cmake/jh_feature_build_effects.cmake")
include("${JH_ROOT}/cmake/jh_managed_frameworks.cmake")
include("${JH_ROOT}/cmake/jh_jhbase.cmake")
include("${JH_ROOT}/cmake/jh_stack_protector.cmake")
jh_add_jhbase()
jh_managed_framework_include_dirs(_jh_rp_framework_include_dirs)
jh_managed_framework_configure_sources()

jh_hal_define_enabled(_jh_rp_eeprom HAL_ENABLE_EEPROM)
jh_hal_define_enabled(_jh_rp_kv HAL_ENABLE_KV)
jh_hal_define_enabled(_jh_rp_internal_rtc HAL_ENABLE_INTERNAL_RTC)
jh_feature_build_dependency_enabled(_jh_rp_littlefs littlefs
    FEATURES ${JH_RESOLVED_FEATURES})
jh_hal_define_enabled(_jh_rp_ota HAL_ENABLE_OTA)
jh_hal_define_enabled(_jh_rp_stack_guard HAL_ENABLE_STACK_GUARD)
jh_hal_define_enabled(_jh_rp_stack_protector HAL_ENABLE_STACK_PROTECTOR)
if(_jh_rp_ota AND JH_RP_TARGET_NAME STREQUAL "rp2350-riscv")
    message(FATAL_ERROR
        "HAL_ENABLE_OTA is not supported for rp2350-riscv; "
        "use rp2040 or rp2350-arm")
endif()
jh_hal_define_value(_jh_rp_eeprom_size HAL_RP_FLASH_EEPROM_SIZE)
jh_hal_define_value(_jh_rp_littlefs_size HAL_RP_FLASH_LITTLEFS_SIZE)

if(NOT _jh_rp_eeprom_size)
    if(_jh_rp_kv)
        set(_jh_rp_eeprom_size 8192)
    else()
        set(_jh_rp_eeprom_size 4096)
    endif()
endif()
if(_jh_rp_littlefs AND NOT _jh_rp_littlefs_size)
    set(_jh_rp_littlefs_size 65536)
elseif(NOT _jh_rp_littlefs_size)
    set(_jh_rp_littlefs_size 0)
endif()

if(_jh_rp_eeprom OR _jh_rp_littlefs)
    set(_jh_rp_eeprom_reservation "${_jh_rp_eeprom_size}")
else()
    set(_jh_rp_eeprom_reservation 0)
endif()
math(EXPR _jh_rp_storage_reservation
    "${_jh_rp_eeprom_reservation} + ${_jh_rp_littlefs_size}")
math(EXPR _jh_rp_physical_flash_size "${PICO_FLASH_SIZE_BYTES}")
set(_jh_rp_ota_boot_size 0)
set(_jh_rp_ota_control_size 0)
set(_jh_rp_ota_slot_size 0)
set(_jh_rp_program_offset 0)
set(_jh_rp_staging_offset 0)
set(_jh_rp_ota_phase_offset 0)
set(_jh_rp_ota_scratch_offset 0)
set(_jh_rp_ota_state_a_offset 0)
set(_jh_rp_ota_state_b_offset 0)
if(_jh_rp_ota)
    set(_jh_rp_ota_boot_size 16384)
    set(_jh_rp_ota_control_size 16384)
    math(EXPR _jh_rp_ota_slots_available
        "${_jh_rp_physical_flash_size} - ${_jh_rp_storage_reservation} - ${_jh_rp_ota_boot_size} - ${_jh_rp_ota_control_size}")
    if(_jh_rp_ota_slots_available LESS 8192)
        message(FATAL_ERROR
            "RP flash is too small for OTA boot/control regions and two "
            "sector-aligned firmware slots")
    endif()
    math(EXPR _jh_rp_firmware_flash_size
        "(${_jh_rp_ota_slots_available} / 8192) * 4096")
    set(_jh_rp_ota_slot_size "${_jh_rp_firmware_flash_size}")
    set(_jh_rp_program_offset "${_jh_rp_ota_boot_size}")
    math(EXPR _jh_rp_staging_offset
        "${_jh_rp_program_offset} + ${_jh_rp_firmware_flash_size}")
    math(EXPR _jh_rp_ota_phase_offset
        "${_jh_rp_staging_offset} + ${_jh_rp_firmware_flash_size}")
    math(EXPR _jh_rp_ota_scratch_offset
        "${_jh_rp_ota_phase_offset} + 4096")
    math(EXPR _jh_rp_ota_state_a_offset
        "${_jh_rp_ota_scratch_offset} + 4096")
    math(EXPR _jh_rp_ota_state_b_offset
        "${_jh_rp_ota_state_a_offset} + 4096")
    math(EXPR _jh_rp_ota_control_end
        "${_jh_rp_ota_state_b_offset} + 4096")
    math(EXPR _jh_rp_storage_begin
        "${_jh_rp_physical_flash_size} - ${_jh_rp_storage_reservation}")
    if(_jh_rp_ota_control_end GREATER _jh_rp_storage_begin)
        message(FATAL_ERROR
            "RP OTA program/staging/control layout overlaps EEPROM/LittleFS")
    endif()
else()
    math(EXPR _jh_rp_firmware_flash_size
        "${_jh_rp_physical_flash_size} - ${_jh_rp_storage_reservation}")
endif()
if(_jh_rp_firmware_flash_size LESS_EQUAL 0)
    message(FATAL_ERROR
        "RP EEPROM/LittleFS reservations exceed physical flash")
endif()
foreach(_storage_size IN ITEMS
        _jh_rp_eeprom_reservation
        _jh_rp_littlefs_size)
    math(EXPR _storage_remainder "${${_storage_size}} % 4096")
    if(NOT _storage_remainder EQUAL 0)
        message(FATAL_ERROR
            "${_storage_size} must be a multiple of the RP flash sector size "
            "(4096 bytes)")
    endif()
endforeach()
if(_jh_rp_kv)
    if(_jh_rp_eeprom_reservation LESS 8192)
        message(FATAL_ERROR
            "HAL_ENABLE_KV requires at least two RP flash sectors "
            "(HAL_RP_FLASH_EEPROM_SIZE >= 8192)")
    endif()
    math(EXPR _jh_rp_kv_bank_size
        "${_jh_rp_eeprom_reservation} / 2")
    math(EXPR _jh_rp_kv_bank_remainder
        "${_jh_rp_kv_bank_size} % 4096")
    if(NOT _jh_rp_kv_bank_remainder EQUAL 0)
        message(FATAL_ERROR
            "Each KV bank must contain complete RP flash sectors; "
            "HAL_RP_FLASH_EEPROM_SIZE / 2 must be a multiple of 4096")
    endif()
endif()
if(_jh_rp_ota)
    foreach(_ota_value IN ITEMS
            _jh_rp_ota_boot_size
            _jh_rp_program_offset
            _jh_rp_firmware_flash_size
            _jh_rp_staging_offset
            _jh_rp_ota_phase_offset
            _jh_rp_ota_scratch_offset
            _jh_rp_ota_state_a_offset
            _jh_rp_ota_state_b_offset)
        math(EXPR _ota_remainder "${${_ota_value}} % 4096")
        if(NOT _ota_remainder EQUAL 0)
            message(FATAL_ERROR
                "${_ota_value} must be aligned to the RP flash sector size "
                "(4096 bytes)")
        endif()
    endforeach()
endif()

jh_collect_feature_build_effects(_jh_rp_build_effects
    ROOT "${JH_ROOT}"
    FEATURES ${JH_RESOLVED_FEATURES})
jh_collect_rp_hal_sources(JH_RP_HAL_SOURCES "${SRC}" EXCLUDE_APP_ENTRY)
list(APPEND JH_RP_HAL_SOURCES
    ${_jh_rp_build_effects_FEATURE_SOURCES}
    ${_jh_rp_build_effects_PORTABLE_SOURCES}
    ${_jh_rp_build_effects_DEPENDENCY_SOURCES})
list(REMOVE_DUPLICATES JH_RP_HAL_SOURCES)
add_library(JaszczurHAL STATIC ${JH_RP_HAL_SOURCES})
if(_jh_rp_build_effects_SX126X_SOURCES)
    set_source_files_properties(${_jh_rp_build_effects_SX126X_SOURCES}
        PROPERTIES COMPILE_OPTIONS "-w")
endif()
if(_jh_rp_build_effects_LITTLEFS_SOURCES)
    set_source_files_properties(${_jh_rp_build_effects_LITTLEFS_SOURCES}
        PROPERTIES COMPILE_DEFINITIONS LFS_NO_ASSERT)
endif()

target_include_directories(JaszczurHAL PUBLIC
    "${SRC}"
    "${SRC}/hal/impl/rp2040/drivers/usb"
    ${_jh_rp_build_effects_INCLUDE_DIRS}
    ${_jh_rp_framework_include_dirs})
target_link_libraries(JaszczurHAL PUBLIC jb::status)
if(DEFINED HAL_PROJECT_CONFIG_DIR)
    target_include_directories(JaszczurHAL PUBLIC ${HAL_PROJECT_CONFIG_DIR})
endif()

target_compile_definitions(JaszczurHAL PUBLIC
    ${JH_RP_TARGET_DEFINE}=1
    HAL_RP_FLASH_EEPROM_SIZE=${_jh_rp_eeprom_reservation}u
    HAL_RP_FLASH_LITTLEFS_SIZE=${_jh_rp_littlefs_size}u
    HAL_RP_OTA_BOOT_SIZE=${_jh_rp_ota_boot_size}u
    HAL_RP_OTA_PROGRAM_OFFSET=${_jh_rp_program_offset}u
    HAL_RP_OTA_SLOT_SIZE=${_jh_rp_ota_slot_size}u
    HAL_RP_OTA_STAGING_OFFSET=${_jh_rp_staging_offset}u
    HAL_RP_OTA_PHASE_OFFSET=${_jh_rp_ota_phase_offset}u
    HAL_RP_OTA_SCRATCH_OFFSET=${_jh_rp_ota_scratch_offset}u
    HAL_RP_OTA_STATE_A_OFFSET=${_jh_rp_ota_state_a_offset}u
    HAL_RP_OTA_STATE_B_OFFSET=${_jh_rp_ota_state_b_offset}u
    PICO_FLASH_ASSERT_ON_UNSAFE=0
    ${JH_RP_BOARD_DEFINES}
)
if(DEFINED JH_USB_MANUFACTURER AND NOT "${JH_USB_MANUFACTURER}" STREQUAL "")
    target_compile_definitions(JaszczurHAL PRIVATE
        "JH_USB_MANUFACTURER=\"${JH_USB_MANUFACTURER}\"")
endif()
if(DEFINED JH_USB_PRODUCT AND NOT "${JH_USB_PRODUCT}" STREQUAL "")
    target_compile_definitions(JaszczurHAL PRIVATE
        "JH_USB_PRODUCT=\"${JH_USB_PRODUCT}\"")
endif()
foreach(_jh_usb_id JH_USB_VID JH_USB_PID)
    if(DEFINED ${_jh_usb_id} AND NOT "${${_jh_usb_id}}" STREQUAL "")
        target_compile_definitions(JaszczurHAL PRIVATE
            "${_jh_usb_id}=${${_jh_usb_id}}")
    endif()
endforeach()
if(DEFINED EXTRA_HAL_DEFINES)
    target_compile_definitions(JaszczurHAL PUBLIC ${EXTRA_HAL_DEFINES})
endif()
# A device tree build names its jh_hardware.h for the hook; the application
# gets it with the library.
if(JH_HARDWARE_DEFINITION)
    target_compile_definitions(JaszczurHAL PUBLIC "${JH_HARDWARE_DEFINITION}")
endif()
if(_jh_rp_stack_guard)
    target_compile_definitions(JaszczurHAL PUBLIC PICO_USE_STACK_GUARDS=1)
endif()
jh_hal_define_value(_jh_core0_stack_size HAL_RP_CORE0_STACK_SIZE)
if(_jh_core0_stack_size)
    target_compile_definitions(JaszczurHAL PUBLIC
        PICO_STACK_SIZE=${_jh_core0_stack_size})
endif()
jh_hal_define_value(_jh_core1_stack_size HAL_RP_CORE1_STACK_SIZE)
if(_jh_core1_stack_size)
    target_compile_definitions(JaszczurHAL PUBLIC
        PICO_CORE1_STACK_SIZE=${_jh_core1_stack_size})
endif()

target_compile_options(JaszczurHAL PRIVATE
    -ffunction-sections
    -fdata-sections
    -Wall
    -Wextra
    -Werror
    $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>
    $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>
)

if(_jh_rp_stack_protector)
    # PUBLIC is intentional: the firmware/app target linking JaszczurHAL must
    # receive the same compiler instrumentation as the HAL archive.
    jh_target_enable_stack_protector(JaszczurHAL PUBLIC)
    jh_stack_protector_disable_sources(
        "${SRC}/hal/system/jh_stack_protector.c"
        "${SRC}/hal/impl/rp2040/drivers/rp2040/rp2040_fault.cpp"
        "${SRC}/hal/impl/rp2040/freertos/freertos_hooks.c")
endif()

target_link_libraries(JaszczurHAL PUBLIC
    pico_stdlib
    pico_bootrom
    pico_flash
    pico_multicore
    pico_rand
    pico_unique_id
    hardware_adc
    hardware_clocks
    hardware_dma
    hardware_flash
    hardware_gpio
    hardware_i2c
    hardware_irq
    hardware_pio
    hardware_pwm
    hardware_spi
    hardware_sync
    hardware_timer
    hardware_uart
    hardware_watchdog
)
if(_jh_rp_internal_rtc)
    target_link_libraries(JaszczurHAL PUBLIC pico_aon_timer)
endif()

jh_feature_build_dependency_enabled(_jh_rp_tls bearssl
    FEATURES ${JH_RESOLVED_FEATURES})
if(_jh_rp_tls)
    jh_add_bearssl_source_library(jh_bearssl_rp_pico)
    target_link_libraries(jh_bearssl_rp_pico PRIVATE pico_stdlib)
    target_link_libraries(JaszczurHAL PUBLIC jh_bearssl_rp_pico)
endif()

jh_hal_define_enabled(_jh_rp_freertos HAL_ENABLE_FREERTOS)
set(_jh_rp_core1_active FALSE)
if(_jh_rp_freertos)
    jh_hal_define_value(_jh_freertos_core_count HAL_FREERTOS_CORE_COUNT)
    if(NOT _jh_freertos_core_count)
        set(_jh_freertos_core_count "2")
    endif()
    if(NOT "${_jh_freertos_core_count}" MATCHES "^1[uUlL]*$")
        set(_jh_rp_core1_active TRUE)
    endif()
    include("${JH_ROOT}/cmake/freertos_rp.cmake")
    jh_rp_enable_freertos(JaszczurHAL)
else()
    jh_hal_define_enabled(_jh_rp_app_task1 HAL_ENABLE_APP_TASK1)
    if(_jh_rp_app_task1)
        set(_jh_rp_core1_active TRUE)
    endif()
endif()
if(NOT _jh_rp_core1_active)
    target_compile_definitions(JaszczurHAL PUBLIC
        PICO_FLASH_ASSUME_CORE1_SAFE=1)
endif()

if(NOT TARGET tinyusb_device)
    message(FATAL_ERROR
        "Native RP USB requires the Pico SDK TinyUSB device submodule")
endif()
target_link_libraries(JaszczurHAL PUBLIC tinyusb_device)

jh_hal_define_enabled(_jh_rp_cyw43_backend HAL_NETWORK_BACKEND_CYW43)
jh_hal_define_enabled(_jh_rp_bluetooth_classic_hid
    JH_BLUETOOTH_CLASSIC_HID_PROBE)
set(_jh_rp_bluetooth_classic_hid_device_fixture FALSE)
if(JH_BLUETOOTH_CLASSIC_HID_DEVICE_FIXTURE)
    set(_jh_rp_bluetooth_classic_hid_device_fixture TRUE)
endif()
jh_hal_define_enabled(_jh_rp_bluetooth_classic HAL_ENABLE_BLUETOOTH_CLASSIC)
jh_hal_define_enabled(_jh_rp_bluetooth_hid_host HAL_ENABLE_BLUETOOTH_HID_HOST)
jh_hal_define_enabled(_jh_rp_bluetooth_a2dp_sink
    HAL_ENABLE_BLUETOOTH_A2DP_SINK)
jh_hal_define_enabled(_jh_rp_bluetooth_avrcp_target
    HAL_ENABLE_BLUETOOTH_AVRCP_TARGET)
if((_jh_rp_bluetooth_classic_hid OR
    _jh_rp_bluetooth_classic_hid_device_fixture OR
    _jh_rp_bluetooth_classic) AND
   NOT _jh_rp_cyw43_backend)
    message(FATAL_ERROR
        "Bluetooth Classic HID requires a CYW43 network backend")
endif()
if(_jh_rp_cyw43_backend)
    jh_hal_define_enabled(_jh_rp_bluetooth_stage1
        JH_BLUETOOTH_STAGE1_PROBE)
    jh_hal_define_enabled(_jh_rp_ble HAL_ENABLE_BLE)
    jh_hal_define_enabled(_jh_rp_ble_stream HAL_ENABLE_BLE_STREAM)
    jh_target_enable_cyw43_feature_stack(JaszczurHAL
        LWIP TRUE
        OTA "${_jh_rp_ota}"
        BLUETOOTH_STAGE1 "${_jh_rp_bluetooth_stage1}"
        BLUETOOTH_CLASSIC_HID "${_jh_rp_bluetooth_classic_hid}"
        BLUETOOTH_CLASSIC_HID_DEVICE_FIXTURE
            "${_jh_rp_bluetooth_classic_hid_device_fixture}"
        CLASSIC "${_jh_rp_bluetooth_classic}"
        HID_HOST "${_jh_rp_bluetooth_hid_host}"
        A2DP_SINK "${_jh_rp_bluetooth_a2dp_sink}"
        AVRCP_TARGET "${_jh_rp_bluetooth_avrcp_target}"
        BLE "${_jh_rp_ble}"
        BLE_STREAM "${_jh_rp_ble_stream}")
elseif(_jh_pico_board_has_cyw43)
    target_compile_definitions(JaszczurHAL PUBLIC
        JH_RP_CYW43_LED_ONLY=1
        HAL_CYW43_BUS_PICO_PIO=1
        HAL_CYW43_MAX_TRANSACTION_BYTES=2048u)
    jh_target_enable_cyw43_driver(JaszczurHAL)
endif()

function(jh_add_rp_ota_boot_target BOOT_TARGET ARTIFACT_TOOL)
    jh_jhbase_sha256_sources(_jh_boot_sha256_sources)
    add_executable("${BOOT_TARGET}"
        "${SRC}/hal/impl/rp2040/ota/rp_ota_boot.cpp"
        "${SRC}/hal/network/ota/jh_ota_image.cpp"
        "${SRC}/hal/network/ota/jh_ota_swap_engine.cpp"
        "${SRC}/hal/security/hal_crypto.cpp"
        ${_jh_boot_sha256_sources}
        "${SRC}/hal/security/hal_crc.cpp")
    target_include_directories("${BOOT_TARGET}" PRIVATE
        "${SRC}"
        "${JH_BOARD_GENERATED_DIR}")
    target_link_libraries("${BOOT_TARGET}" PRIVATE jb::status)
    target_compile_definitions("${BOOT_TARGET}" PRIVATE
        ${JH_RP_TARGET_DEFINE}=1
        ${JH_RP_BOARD_DEFINES}
        ${JH_HARDWARE_DEFINITION}
        NDEBUG
        JH_RP_OTA_BOOT_IMAGE=1
        HAL_ENABLE_CRYPTO=1
        HAL_ENABLE_CRC=1
        HAL_RP_OTA_PROGRAM_OFFSET=${_jh_rp_program_offset}u
        HAL_RP_OTA_SLOT_SIZE=${_jh_rp_ota_slot_size}u
        HAL_RP_OTA_STAGING_OFFSET=${_jh_rp_staging_offset}u
        HAL_RP_OTA_PHASE_OFFSET=${_jh_rp_ota_phase_offset}u
        HAL_RP_OTA_SCRATCH_OFFSET=${_jh_rp_ota_scratch_offset}u
        HAL_RP_OTA_STATE_A_OFFSET=${_jh_rp_ota_state_a_offset}u
        HAL_RP_OTA_STATE_B_OFFSET=${_jh_rp_ota_state_b_offset}u)
    target_compile_options("${BOOT_TARGET}" PRIVATE
        -Os -ffunction-sections -fdata-sections
        -Wall -Wextra -Werror
        $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>
        $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>)
    target_link_options("${BOOT_TARGET}" PRIVATE
        -Wl,--gc-sections)
    target_link_libraries("${BOOT_TARGET}" PRIVATE
        pico_stdlib
        pico_bootrom
        hardware_flash
        hardware_sync
        hardware_watchdog)
    set_target_properties("${BOOT_TARGET}" PROPERTIES LINKER_LANGUAGE CXX)
    pico_set_binary_type("${BOOT_TARGET}" copy_to_ram)

    jh_rp_set_flash_region("${BOOT_TARGET}" 0 "${_jh_rp_ota_boot_size}")
    pico_enable_stdio_uart("${BOOT_TARGET}" 0)
    pico_enable_stdio_usb("${BOOT_TARGET}" 0)
    jh_rp_add_extra_outputs("${BOOT_TARGET}" 0)
    jh_rp_check_flash_range("${BOOT_TARGET}" 0 "${_jh_rp_ota_boot_size}"
        "${ARTIFACT_TOOL}")
endfunction()

# jh_rp_apply_ram_code(<target> [<ram source>...]): run the code of the given
# project sources of <target>, and of the kernel objects HAL_FREERTOS_RAM_CODE
# selects, from SRAM. The SDK linker script includes default_text_excludes.incl;
# the .text it excludes from flash lands in .data, which startup copies to
# SRAM. A map check after the link stops the build if any of it stayed in flash.
function(jh_rp_apply_ram_code TARGET_NAME)
    include("${JH_ROOT}/cmake/jh_ram_code.cmake")
    set(_jh_patterns "")
    if(TARGET JaszczurHAL)
        get_target_property(_jh_kernel JaszczurHAL JH_RP_RAM_CODE_PATTERNS)
        if(_jh_kernel)
            list(APPEND _jh_patterns ${_jh_kernel})
        endif()
    endif()
    if(ARGN)
        get_target_property(_jh_sources "${TARGET_NAME}" SOURCES)
        jh_ram_code_object_patterns(_jh_project
            RAM_SOURCES ${ARGN} SOURCES ${_jh_sources})
        list(APPEND _jh_patterns ${_jh_project})
    endif()
    if(NOT _jh_patterns)
        return()
    endif()
    set(_jh_sdk_excludes
        "${PICO_SDK_PATH}/src/rp2_common/pico_standard_link/script_include/default_text_excludes.incl")
    file(READ "${_jh_sdk_excludes}" _jh_excludes)
    if(NOT _jh_excludes MATCHES "EXCLUDE_FILE\\(")
        message(FATAL_ERROR "Pico SDK text exclusion hook has changed")
    endif()
    jh_ram_code_quoted_patterns(_jh_quoted ${_jh_patterns})
    string(REPLACE "EXCLUDE_FILE(" "EXCLUDE_FILE(${_jh_quoted} "
        _jh_excludes "${_jh_excludes}")
    set(_jh_dir "${CMAKE_CURRENT_BINARY_DIR}/jh_ram_code/${TARGET_NAME}")
    file(CONFIGURE OUTPUT "${_jh_dir}/default_text_excludes.incl"
        CONTENT "${_jh_excludes}")
    set_property(TARGET "${TARGET_NAME}" APPEND PROPERTY
        PICO_TARGET_LINKER_SCRIPT_OVERRIDE_PATHS "${_jh_dir}")
    set_property(TARGET "${TARGET_NAME}" APPEND PROPERTY LINK_DEPENDS
        "${_jh_dir}/default_text_excludes.incl")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${_jh_sdk_excludes}")
    set(_jh_objects "")
    foreach(_jh_pattern IN LISTS _jh_patterns)
        string(SUBSTRING "${_jh_pattern}" 1 -1 _jh_object)
        list(APPEND _jh_objects "${_jh_object}")
    endforeach()
    jh_ram_code_add_map_check(TARGET "${TARGET_NAME}"
        MAP "$<TARGET_FILE:${TARGET_NAME}>.map"
        OBJECTS ${_jh_objects}
        FLASH 0x10000000 0x20000000)
endfunction()

function(jh_add_rp_pico_firmware TARGET_NAME)
    cmake_parse_arguments(JH_NATIVE "CUSTOM_ENTRY" "" "RAM_CODE_SOURCES" ${ARGN})
    if(NOT TARGET "${TARGET_NAME}")
        message(FATAL_ERROR
            "jh_add_rp_pico_firmware: target '${TARGET_NAME}' does not exist")
    endif()
    target_link_libraries("${TARGET_NAME}" PRIVATE JaszczurHAL)
    # Describe the physical device in the map, including storage and OTA
    # reservations outside the application's FLASH region. No image bytes.
    target_link_options("${TARGET_NAME}" PRIVATE
        "LINKER:--defsym=__jh_flash_device_start=__flash_binary_start-${_jh_rp_program_offset}"
        "LINKER:--defsym=__jh_flash_device_size=${_jh_rp_physical_flash_size}")
    target_compile_options("${TARGET_NAME}" PRIVATE -Wall -Wextra -Werror)
    set_target_properties("${TARGET_NAME}" PROPERTIES LINKER_LANGUAGE CXX)
    if(NOT JH_NATIVE_CUSTOM_ENTRY)
        target_sources("${TARGET_NAME}" PRIVATE "${SRC}/hal_app_entry.cpp")
        target_compile_definitions("${TARGET_NAME}" PRIVATE
            HAL_PROVIDE_APP_ENTRY=1)
    endif()
    set(_jh_rp_reserved_flash FALSE)
    if(_jh_rp_storage_reservation GREATER 0 OR _jh_rp_ota)
        set(_jh_rp_reserved_flash TRUE)
        jh_rp_set_flash_region("${TARGET_NAME}"
            "${_jh_rp_program_offset}" "${_jh_rp_firmware_flash_size}")
    endif()
    pico_enable_stdio_uart("${TARGET_NAME}" 0)
    pico_enable_stdio_usb("${TARGET_NAME}" 0)
    # The Pico SDK derives the UF2 family from PICO_PLATFORM. The linked ELF
    # already carries the offset OTA application's absolute flash addresses.
    jh_rp_add_extra_outputs("${TARGET_NAME}" "${_jh_rp_program_offset}")
    if(_jh_rp_reserved_flash)
        jh_project_config_tool(_jh_artifact_tool "${JH_ROOT}"
            "${CMAKE_CURRENT_BINARY_DIR}")
        jh_rp_check_flash_range("${TARGET_NAME}"
            "${_jh_rp_program_offset}" "${_jh_rp_firmware_flash_size}"
            "${_jh_artifact_tool}")
    endif()
    if(_jh_rp_ota)
        set(_jh_boot_target "${TARGET_NAME}_ota_boot")
        jh_add_rp_ota_boot_target("${_jh_boot_target}" "${_jh_artifact_tool}")
        add_dependencies("${TARGET_NAME}" "${_jh_boot_target}")
        if(NOT DEFINED JH_OTA_GENERATION)
            set(JH_OTA_GENERATION 1)
        endif()
        if(NOT DEFINED JH_OTA_VERSION OR "${JH_OTA_VERSION}" STREQUAL "")
            set(JH_OTA_VERSION "dev")
        endif()
        # Names relative to the binary directory the post-build steps run
        # in: on Windows they share one cmd.exe line with the link.
        add_custom_command(TARGET "${TARGET_NAME}" POST_BUILD
            COMMAND "${_jh_artifact_tool}" artifact package-ota
                --file "${TARGET_NAME}.bin"
                --output "${TARGET_NAME}.ota"
                --target "${JH_RP_TARGET_NAME}"
                --program-offset "${_jh_rp_program_offset}"
                --generation "${JH_OTA_GENERATION}"
                "--image-version=${JH_OTA_VERSION}"
            COMMAND "${_jh_artifact_tool}" artifact merge-uf2
                --boot "${_jh_boot_target}.uf2"
                --application "${TARGET_NAME}.uf2"
                --output "${TARGET_NAME}.uf2"
            VERBATIM)
    endif()
    jh_rp_apply_ram_code("${TARGET_NAME}" ${JH_NATIVE_RAM_CODE_SOURCES})
endfunction()
