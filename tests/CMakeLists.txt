add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../tools/quality" "${CMAKE_CURRENT_BINARY_DIR}/quality")
# Every HAL header includes jhbase (hal_status.h, hal_array.h), so every test
# target below gets jb::status, also those that compile HAL sources directly.
link_libraries(jb::status)

# Helper: create a test executable linked against hal_mock
function(add_hal_test NAME)
    add_executable(${NAME} ${NAME}.cpp)
    target_link_libraries(${NAME} PRIVATE hal_mock)
    add_test(NAME ${NAME} COMMAND ${NAME})
endfunction()

function(add_hal_fuzzer NAME)
    add_executable(${NAME} fuzz/${NAME}.cpp)
    target_link_libraries(${NAME} PRIVATE hal_mock)
    target_compile_options(${NAME} PRIVATE -fsanitize=fuzzer)
    target_link_options(${NAME} PRIVATE -fsanitize=fuzzer)
    jh_enable_host_warnings(${NAME} ERRORS)
endfunction()

function(add_hal_freertos_posix_test NAME)
    add_executable(${NAME} ${NAME}.cpp)
    target_link_libraries(${NAME} PRIVATE hal_freertos_posix)
    add_test(NAME ${NAME} COMMAND ${NAME})
    set_tests_properties(${NAME} PROPERTIES
        LABELS "freertos_posix"
        TIMEOUT 20)
endfunction()

function(add_platform_disabled_test NAME REASON LABEL)
    add_test(NAME ${NAME}
        COMMAND ${CMAKE_COMMAND} -E echo "${NAME}: ${REASON}")
    set_tests_properties(${NAME} PROPERTIES
        DISABLED TRUE
        LABELS "${LABEL}")
endfunction()

add_test(NAME test_host_warning_profiles
    COMMAND ${CMAKE_COMMAND}
        "-DJH_ROOT=${CMAKE_SOURCE_DIR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/test_host_warning_profiles.cmake")

# Keep the native compiler gate independent from the monolithic mock backend.
# Windows firmware support does not imply that every GNU-oriented host mock is
# portable to MSVC; this target still compiles and runs real HAL code under the
# strict warning profile.
add_executable(test_host_compiler_smoke
    test_host_compiler_smoke.cpp
    test_host_compiler_atomic.c
    test_host_project_config.c
    test_host_compiler_portable.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/security/hal_crc.cpp)
target_compile_definitions(test_host_compiler_smoke PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_CRC)
# One translation unit forces the portable fallback, so the branch no real
# compiler selects is compiled and compared against this compiler's builtins.
set_source_files_properties(test_host_compiler_portable.cpp PROPERTIES
    COMPILE_DEFINITIONS "HAL_COMPILER_IS_GNU_LIKE=0;HAL_COMPILER_IS_MSVC=0")
target_include_directories(test_host_compiler_smoke PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/project_config/selected
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_host_compiler_smoke ERRORS)
add_test(NAME test_host_compiler_smoke COMMAND test_host_compiler_smoke)

add_subdirectory(weak_function)

add_executable(test_cpu_only_bss
    test_cpu_only_bss.c test_cpu_only_bss.cpp)
target_compile_definitions(test_cpu_only_bss PRIVATE HAL_TARGET_MOCK=1)
target_include_directories(test_cpu_only_bss PRIVATE ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_cpu_only_bss ERRORS)
add_test(NAME test_cpu_only_bss COMMAND test_cpu_only_bss)

add_test(NAME test_atomic_abstraction
    COMMAND ${CMAKE_COMMAND}
        "-DJH_ROOT=${CMAKE_SOURCE_DIR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/test_atomic_abstraction.cmake")

# These public headers must remain standalone in both supported source
# languages. They intentionally do not link the monolithic mock backend.
add_executable(test_hal_config_headers_c test_hal_config_headers_c.c)
target_include_directories(test_hal_config_headers_c PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_config_headers_c ERRORS)
add_test(NAME test_hal_config_headers_c COMMAND test_hal_config_headers_c)

add_executable(test_hal_config_headers_cpp test_hal_config_headers.cpp)
target_include_directories(test_hal_config_headers_cpp PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_config_headers_cpp ERRORS)
add_test(NAME test_hal_config_headers_cpp COMMAND test_hal_config_headers_cpp)

add_executable(test_hal_dacless_header_c test_hal_dacless_header.c)
target_compile_definitions(test_hal_dacless_header_c PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_DACLESS=1)
target_include_directories(test_hal_dacless_header_c PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_dacless_header_c ERRORS)
add_test(NAME test_hal_dacless_header_c COMMAND test_hal_dacless_header_c)

add_executable(test_hal_dacless_header_cpp test_hal_dacless_header.cpp)
target_compile_definitions(test_hal_dacless_header_cpp PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_DACLESS=1)
target_include_directories(test_hal_dacless_header_cpp PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_dacless_header_cpp ERRORS)
add_test(NAME test_hal_dacless_header_cpp COMMAND test_hal_dacless_header_cpp)

add_executable(test_hal_mfrc522_header_c test_hal_mfrc522_header.c)
target_compile_definitions(test_hal_mfrc522_header_c PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_MFRC522=1)
target_include_directories(test_hal_mfrc522_header_c PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_mfrc522_header_c ERRORS)
add_test(NAME test_hal_mfrc522_header_c COMMAND test_hal_mfrc522_header_c)

add_executable(test_hal_mfrc522_header_cpp test_hal_mfrc522_header.cpp)
target_compile_definitions(test_hal_mfrc522_header_cpp PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_MFRC522=1)
target_include_directories(test_hal_mfrc522_header_cpp PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_mfrc522_header_cpp ERRORS)
add_test(NAME test_hal_mfrc522_header_cpp COMMAND test_hal_mfrc522_header_cpp)

add_executable(test_hal_pn532_header_c test_hal_pn532_header.c)
target_compile_definitions(test_hal_pn532_header_c PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_PN532=1)
target_include_directories(test_hal_pn532_header_c PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_pn532_header_c ERRORS)
add_test(NAME test_hal_pn532_header_c COMMAND test_hal_pn532_header_c)

add_executable(test_hal_pn532_header_cpp test_hal_pn532_header.cpp)
target_compile_definitions(test_hal_pn532_header_cpp PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_PN532=1)
target_include_directories(test_hal_pn532_header_cpp PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_pn532_header_cpp ERRORS)
add_test(NAME test_hal_pn532_header_cpp COMMAND test_hal_pn532_header_cpp)

add_executable(test_hal_gamepad_header_c test_hal_gamepad_header.c)
target_compile_definitions(test_hal_gamepad_header_c PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_BLUETOOTH_GAMEPAD=1)
target_include_directories(test_hal_gamepad_header_c PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_gamepad_header_c ERRORS)
add_test(NAME test_hal_gamepad_header_c COMMAND test_hal_gamepad_header_c)

add_executable(test_hal_gamepad_header_cpp test_hal_gamepad_header.cpp)
target_compile_definitions(test_hal_gamepad_header_cpp PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_BLUETOOTH_GAMEPAD=1)
target_include_directories(test_hal_gamepad_header_cpp PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_gamepad_header_cpp ERRORS)
add_test(NAME test_hal_gamepad_header_cpp COMMAND test_hal_gamepad_header_cpp)

add_executable(test_hal_bluetooth_headers_c test_hal_bluetooth_headers.c)
target_compile_definitions(test_hal_bluetooth_headers_c PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_BLUETOOTH_HID_HOST=1
    HAL_ENABLE_BLUETOOTH_AVRCP_TARGET=1)
target_include_directories(test_hal_bluetooth_headers_c PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_bluetooth_headers_c ERRORS)
add_test(NAME test_hal_bluetooth_headers_c COMMAND test_hal_bluetooth_headers_c)

add_executable(test_hal_bluetooth_headers_cpp test_hal_bluetooth_headers.cpp)
target_compile_definitions(test_hal_bluetooth_headers_cpp PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_BLUETOOTH_HID_HOST=1
    HAL_ENABLE_BLUETOOTH_AVRCP_TARGET=1)
target_include_directories(test_hal_bluetooth_headers_cpp PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_bluetooth_headers_cpp ERRORS)
add_test(NAME test_hal_bluetooth_headers_cpp COMMAND test_hal_bluetooth_headers_cpp)

add_executable(test_hal_lora_radio_header_c test_hal_lora_radio_header_c.c)
target_compile_definitions(test_hal_lora_radio_header_c PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_SX126X=1)
target_include_directories(test_hal_lora_radio_header_c PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_lora_radio_header_c ERRORS)
add_test(NAME test_hal_lora_radio_header_c COMMAND test_hal_lora_radio_header_c)

add_executable(test_hal_lora_radio_header_cpp test_hal_lora_radio_header.cpp)
target_compile_definitions(test_hal_lora_radio_header_cpp PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_SX127X=1)
target_include_directories(test_hal_lora_radio_header_cpp PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_lora_radio_header_cpp ERRORS)
add_test(NAME test_hal_lora_radio_header_cpp
    COMMAND test_hal_lora_radio_header_cpp)

add_executable(test_hal_lora_link_header_c test_hal_lora_link_header.c)
target_compile_definitions(test_hal_lora_link_header_c PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_SX126X=1
    HAL_ENABLE_LORA_LINK=1)
target_include_directories(test_hal_lora_link_header_c PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_lora_link_header_c ERRORS)
add_test(NAME test_hal_lora_link_header_c COMMAND test_hal_lora_link_header_c)

add_executable(test_hal_lora_link_header_cpp test_hal_lora_link_header.cpp)
target_compile_definitions(test_hal_lora_link_header_cpp PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_SX126X=1
    HAL_ENABLE_LORA_LINK=1)
target_include_directories(test_hal_lora_link_header_cpp PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_lora_link_header_cpp ERRORS)
add_test(NAME test_hal_lora_link_header_cpp
    COMMAND test_hal_lora_link_header_cpp)

add_executable(test_hal_command_router_header_c
    test_hal_command_router_header.c)
target_compile_definitions(test_hal_command_router_header_c PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_COMMAND_ROUTER=1)
target_include_directories(test_hal_command_router_header_c PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_command_router_header_c ERRORS)
add_test(NAME test_hal_command_router_header_c
    COMMAND test_hal_command_router_header_c)

add_executable(test_hal_command_router_header_cpp
    test_hal_command_router_header.cpp)
target_compile_definitions(test_hal_command_router_header_cpp PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_COMMAND_ROUTER=1)
target_include_directories(test_hal_command_router_header_cpp PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_command_router_header_cpp ERRORS)
add_test(NAME test_hal_command_router_header_cpp
    COMMAND test_hal_command_router_header_cpp)

add_executable(test_hal_serial_commands_header_c
    test_hal_serial_commands_header.c)
target_compile_definitions(test_hal_serial_commands_header_c PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_SERIAL_COMMANDS=1)
target_include_directories(test_hal_serial_commands_header_c PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_serial_commands_header_c ERRORS)
add_test(NAME test_hal_serial_commands_header_c
    COMMAND test_hal_serial_commands_header_c)

add_executable(test_hal_serial_commands_header_cpp
    test_hal_serial_commands_header.cpp)
target_compile_definitions(test_hal_serial_commands_header_cpp PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_SERIAL_COMMANDS=1)
target_include_directories(test_hal_serial_commands_header_cpp PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_serial_commands_header_cpp ERRORS)
add_test(NAME test_hal_serial_commands_header_cpp
    COMMAND test_hal_serial_commands_header_cpp)

add_executable(test_hal_ble_commands_header_c
    test_hal_ble_commands_header.c)
target_compile_definitions(test_hal_ble_commands_header_c PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_BLE_COMMANDS=1)
target_include_directories(test_hal_ble_commands_header_c PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_ble_commands_header_c ERRORS)
add_test(NAME test_hal_ble_commands_header_c
    COMMAND test_hal_ble_commands_header_c)

add_executable(test_hal_ble_commands_header_cpp
    test_hal_ble_commands_header.cpp)
target_compile_definitions(test_hal_ble_commands_header_cpp PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_BLE_COMMANDS=1)
target_include_directories(test_hal_ble_commands_header_cpp PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_ble_commands_header_cpp ERRORS)
add_test(NAME test_hal_ble_commands_header_cpp
    COMMAND test_hal_ble_commands_header_cpp)

add_executable(test_hal_lora_commands_header_c
    test_hal_lora_commands_header.c)
target_compile_definitions(test_hal_lora_commands_header_c PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_SX126X=1
    HAL_ENABLE_LORA_COMMANDS=1)
target_include_directories(test_hal_lora_commands_header_c PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_lora_commands_header_c ERRORS)
add_test(NAME test_hal_lora_commands_header_c
    COMMAND test_hal_lora_commands_header_c)

add_executable(test_hal_lora_commands_header_cpp
    test_hal_lora_commands_header.cpp)
target_compile_definitions(test_hal_lora_commands_header_cpp PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_SX126X=1
    HAL_ENABLE_LORA_COMMANDS=1)
target_include_directories(test_hal_lora_commands_header_cpp PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_hal_lora_commands_header_cpp ERRORS)
add_test(NAME test_hal_lora_commands_header_cpp
    COMMAND test_hal_lora_commands_header_cpp)

# The reliable link must remain usable without the optional crypto module.
# Compile its implementation independently from the all-features mock library,
# whose public definitions intentionally enable HAL_ENABLE_CRYPTO.
add_library(test_lora_link_plain_compile OBJECT
    ${CMAKE_SOURCE_DIR}/src/hal/radio/hal_lora_link.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/radio/jh_lora_link_frame.cpp)
target_compile_definitions(test_lora_link_plain_compile PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_SX126X=1
    HAL_ENABLE_LORA_LINK=1)
target_include_directories(test_lora_link_plain_compile PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_lora_link_plain_compile ERRORS)

# The public socket declaration surface is portable and compiled by both MSVC
# and GNU-like host gates. The full adapter intentionally exports POSIX symbol
# names and remains a firmware/Linux-host contract rather than a Winsock ABI.
add_executable(test_bsd_socket_headers_c test_bsd_socket_headers_c.c)
target_include_directories(test_bsd_socket_headers_c PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
jh_enable_host_warnings(test_bsd_socket_headers_c ERRORS)
add_test(NAME test_bsd_socket_headers_c COMMAND test_bsd_socket_headers_c)

function(add_stm32_host_test NAME)
    set(SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../src")
    add_executable(${NAME}
        ${NAME}.cpp
        ${SRC_DIR}/hal/impl/stm32g474/hal_timer.cpp
        ${SRC_DIR}/hal/timers/hal_timer_ext.cpp
        ${SRC_DIR}/hal/impl/stm32g474/hal_sync.cpp
        ${SRC_DIR}/hal/impl/stm32g474/hal_system.cpp
        ${SRC_DIR}/hal/impl/stm32g474/drivers/stm32g474/stm32g474_system.cpp
        ${SRC_DIR}/hal/impl/stm32g474/drivers/stm32g474/stm32g474_fault.cpp
        ${SRC_DIR}/hal/system/hal_device_id.cpp
        ${SRC_DIR}/hal/core/hal_text.cpp
        ${SRC_DIR}/hal/core/hal_assert.cpp
        ${SRC_DIR}/hal/core/hal_config.cpp
        ${SRC_DIR}/utils/unity.c
    )
    target_include_directories(${NAME} PRIVATE
        ${SRC_DIR}
    )
    target_compile_definitions(${NAME} PRIVATE
        HAL_TARGET_STM32G474=1
        HAL_ENABLE_STACK_GUARD
        JH_STM32G474_SYSTEM_TESTING=1
        UNITY_INCLUDE_CONFIG_H
        HAL_ENABLE_UNITY
    )
    jh_enable_host_warnings(${NAME} ERRORS)
    add_test(NAME ${NAME} COMMAND ${NAME})
endfunction()

function(add_stm32_i2c_slave_host_test NAME)
    set(SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../src")
    add_executable(${NAME}
        ${NAME}.cpp
        ${SRC_DIR}/hal/impl/stm32g474/hal_i2c_slave.cpp
        ${SRC_DIR}/hal/impl/stm32g474/hal_sync.cpp
        ${SRC_DIR}/hal/core/hal_assert.cpp
        ${SRC_DIR}/hal/core/hal_config.cpp
        ${SRC_DIR}/utils/unity.c
    )
    target_include_directories(${NAME} PRIVATE
        ${SRC_DIR}
    )
    target_compile_definitions(${NAME} PRIVATE
        HAL_TARGET_STM32G474=1
        HAL_ENABLE_I2C_SLAVE
        UNITY_INCLUDE_CONFIG_H
        HAL_ENABLE_UNITY
    )
    jh_enable_host_warnings(${NAME} ERRORS)
    add_test(NAME ${NAME} COMMAND ${NAME})
endfunction()

function(add_stm32_gpio_host_test NAME)
    set(SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../src")
    add_executable(${NAME}
        ${NAME}.cpp
        ${SRC_DIR}/hal/impl/stm32g474/hal_gpio.cpp
        ${SRC_DIR}/hal/core/hal_assert.cpp
        ${SRC_DIR}/hal/core/hal_config.cpp
        ${SRC_DIR}/utils/unity.c
    )
    target_include_directories(${NAME} PRIVATE
        ${SRC_DIR}
    )
    target_compile_definitions(${NAME} PRIVATE
        HAL_TARGET_STM32G474=1
        UNITY_INCLUDE_CONFIG_H
        HAL_ENABLE_UNITY
    )
    jh_enable_host_warnings(${NAME})
    add_test(NAME ${NAME} COMMAND ${NAME})
endfunction()

add_executable(test_rp2040_adc_shared
    test_rp2040_adc_shared.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/impl/rp2040/rp2040_adc_shared.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_rp2040_adc_shared PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes/rp2040_adc_sdk
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_rp2040_adc_shared PRIVATE
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_rp2040_adc_shared ERRORS)
target_link_libraries(test_rp2040_adc_shared PRIVATE Threads::Threads)
add_test(NAME test_rp2040_adc_shared COMMAND test_rp2040_adc_shared)

# The RP ADC scan backend on a simulated DMA, its interrupt and the ADC FIFO:
# the ring, block publication under masked interrupts and the newest-frame
# reader against every interleaving the DMA can produce.
add_executable(test_rp_adc_scan_backend
    test_rp_adc_scan_backend.cpp
    adc_scan_notification.c
    fakes/host_sync/hal_sync_host.cpp
    fakes/rp2040_adc_sdk/rp2040_dma_fake.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/rp2040/hal_adc_scan.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/rp2040/rp2040_adc_shared.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_rp_adc_scan_backend PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes/rp2040_adc_sdk
    ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_rp_adc_scan_backend PRIVATE
    HAL_TARGET_RP2040=1 HAL_BOARD_PROFILE_RP_PICO=1 HAL_ENABLE_ADC_SCAN
    HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_rp_adc_scan_backend ERRORS)
target_link_libraries(test_rp_adc_scan_backend PRIVATE Threads::Threads)
add_test(NAME test_rp_adc_scan_backend COMMAND test_rp_adc_scan_backend)

# The pool IRQ can run before the SDK returns an alarm's allocated ID.
add_executable(test_rp_timer_publication test_rp_timer_publication.c
    ${CMAKE_SOURCE_DIR}/src/hal/impl/rp2040/hal_timer.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_rp_timer_publication PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes/rp_timer_sdk ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_rp_timer_publication PRIVATE
    HAL_TARGET_RP2040=1 HAL_BOARD_PROFILE_RP_PICO=1
    HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_rp_timer_publication ERRORS)
add_test(NAME test_rp_timer_publication COMMAND test_rp_timer_publication)
add_executable(test_rp_sync_rtos test_rp_sync_rtos.c
    ${CMAKE_SOURCE_DIR}/src/hal/impl/rp2040/hal_sync.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_rp_sync_rtos PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes/rp_sync_rtos
    ${CMAKE_SOURCE_DIR}/src/hal/impl/rp2040/freertos
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes/rp_timer_sdk ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_rp_sync_rtos PRIVATE
    HAL_TARGET_RP2040=1 HAL_BOARD_PROFILE_RP_PICO=1 HAL_ENABLE_FREERTOS __FREERTOS
    HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_rp_sync_rtos ERRORS)
add_test(NAME test_rp_sync_rtos COMMAND test_rp_sync_rtos)

# The flash safe zone's DMA rule on the same simulated registers.
add_executable(test_rp_flash_dma_guard
    test_rp_flash_dma_guard.cpp
    fakes/rp2040_adc_sdk/rp2040_dma_fake.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_rp_flash_dma_guard PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes/rp2040_adc_sdk
    ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_rp_flash_dma_guard PRIVATE
    HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_rp_flash_dma_guard ERRORS)
add_test(NAME test_rp_flash_dma_guard COMMAND test_rp_flash_dma_guard)

# The RP frequency PWM backend on simulated slices with buffered period and
# compare registers: unchanged creation, frequency changes and their pairing,
# and the output inversion bits of each channel.
add_executable(test_rp_pwm_freq_backend
    test_rp_pwm_freq_backend.cpp
    fakes/host_sync/hal_sync_host.cpp
    fakes/rp_pwm_sdk/rp_pwm_fake.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/rp2040/hal_pwm_freq.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/core/hal_config.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_rp_pwm_freq_backend PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes/host_sync
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes/rp_pwm_sdk
    ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_rp_pwm_freq_backend PRIVATE
    HAL_TARGET_RP2040=1 HAL_BOARD_PROFILE_RP_PICO=1 HAL_ENABLE_PWM_FREQ
    HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_rp_pwm_freq_backend ERRORS)
target_link_libraries(test_rp_pwm_freq_backend PRIVATE Threads::Threads)
add_test(NAME test_rp_pwm_freq_backend COMMAND test_rp_pwm_freq_backend)

# The STM32G474 frequency PWM backend on a register table: a frequency change
# through preloaded prescaler, period and compare registers, PWM audio as the
# other user of a timer, and the output polarity bit of each channel.
add_executable(test_stm32_pwm_freq_backend
    test_stm32_pwm_freq_backend.cpp
    fakes/host_sync/hal_sync_host.cpp
    fakes/stm32g474_regs/jh_stm32g474_host_regs.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/stm32g474/hal_dma_pwm_audio.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/stm32g474/hal_pwm_freq.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/stm32g474/hal_pwm_stm32g474.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/core/hal_config.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_stm32_pwm_freq_backend PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes/host_sync
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes/stm32g474_regs
    ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_stm32_pwm_freq_backend PRIVATE
    HAL_TARGET_STM32G474=1 JH_STM32G474_HW=1 JH_STM32G474_HOST_REGS=1
    HAL_ENABLE_PWM_FREQ HAL_ENABLE_DMA_PWM_AUDIO
    HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_stm32_pwm_freq_backend ERRORS)
target_link_libraries(test_stm32_pwm_freq_backend PRIVATE Threads::Threads)
add_test(NAME test_stm32_pwm_freq_backend
    COMMAND test_stm32_pwm_freq_backend)

# The RP software UART backend on simulated PIO and DMA, once per chip: the
# DMA transfer count differs (RP2350 keeps a MODE field in its top bits).
foreach(_jh_swserial_chip IN ITEMS rp2040 rp2350)
    set(_jh_swserial_test test_rp_swserial_backend_${_jh_swserial_chip})
    add_executable(${_jh_swserial_test}
        test_rp_swserial_backend.cpp
        fakes/host_sync/hal_sync_host.cpp
        fakes/rp_pio_sdk/rp_pio_fake.cpp
        ${CMAKE_SOURCE_DIR}/src/hal/core/hal_config.cpp
        ${CMAKE_SOURCE_DIR}/src/hal/impl/rp2040/hal_swserial.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
    target_include_directories(${_jh_swserial_test} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/fakes/rp_pio_sdk
        ${CMAKE_SOURCE_DIR}/src)
    if(_jh_swserial_chip STREQUAL "rp2040")
        target_compile_definitions(${_jh_swserial_test} PRIVATE
            HAL_TARGET_RP2040=1 HAL_BOARD_PROFILE_RP_PICO=1
            PICO_RP2040=1 PICO_PIO_VERSION=0)
    else()
        target_compile_definitions(${_jh_swserial_test} PRIVATE
            HAL_TARGET_RP2350_ARM=1 HAL_BOARD_PROFILE_RP_PICO_2=1
            PICO_RP2040=0 PICO_RP2350=1 PICO_PIO_VERSION=1)
    endif()
    target_compile_definitions(${_jh_swserial_test} PRIVATE
        PICO_NO_HARDWARE=0 HAL_ENABLE_SWSERIAL
        HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
    jh_enable_host_warnings(${_jh_swserial_test} ERRORS)
    target_link_libraries(${_jh_swserial_test} PRIVATE Threads::Threads)
    add_test(NAME ${_jh_swserial_test} COMMAND ${_jh_swserial_test})
endforeach()

# The RP debug serial port on a fake hal_usb CDC: a host holding DTR without
# reading costs one bounded write timeout, then debug writes drop until the
# host drains data or releases DTR.
add_executable(test_esp32_serial_tx
    test_esp32_serial_tx.c
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_esp32_serial_tx PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes/esp_serial
    ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_esp32_serial_tx PRIVATE
    HAL_TARGET_MOCK=1 HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_esp32_serial_tx ERRORS)
add_test(NAME test_esp32_serial_tx COMMAND test_esp32_serial_tx)

add_executable(test_rp_serial_cdc_congestion
    test_rp_serial_cdc_congestion.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/rp2040/hal_serial.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_rp_serial_cdc_congestion PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_rp_serial_cdc_congestion PRIVATE
    HAL_TARGET_RP2040=1 HAL_BOARD_PROFILE_RP_PICO=1
    HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_rp_serial_cdc_congestion ERRORS)
add_test(NAME test_rp_serial_cdc_congestion
    COMMAND test_rp_serial_cdc_congestion)

# The STM32G474 native FDCAN backend on a register table, checked against the
# G4 register offsets and message RAM layout written out in the test.
# The second build captures frame timestamps with TIM3.
foreach(_jh_fdcan_variant IN ITEMS "" _tim3)
    set(_jh_fdcan_test test_stm32_fdcan_backend${_jh_fdcan_variant})
    add_executable(${_jh_fdcan_test}
        test_stm32_fdcan_backend.cpp
        fakes/stm32g474_regs/jh_stm32g474_host_regs.cpp
        ${CMAKE_SOURCE_DIR}/src/hal/impl/stm32g474/hal_can_stm32g474_fdcan.cpp
        ${CMAKE_SOURCE_DIR}/src/hal/can/hal_can_util.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
    target_include_directories(${_jh_fdcan_test} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/fakes/stm32g474_regs
        ${CMAKE_SOURCE_DIR}/src)
    target_compile_definitions(${_jh_fdcan_test} PRIVATE
        HAL_TARGET_STM32G474=1 JH_STM32G474_HW=1 JH_STM32G474_HOST_REGS=1
        HAL_ENABLE_CAN HAL_ENABLE_STM32G474_FDCAN
        HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
    if(_jh_fdcan_variant)
        target_compile_definitions(${_jh_fdcan_test} PRIVATE
            HAL_CAN_STM32G474_TIMESTAMP_TIM3)
    endif()
    jh_enable_host_warnings(${_jh_fdcan_test} ERRORS)
    add_test(NAME ${_jh_fdcan_test} COMMAND ${_jh_fdcan_test})
endforeach()

# The ISR-to-task element queue in src/hal/core, with a two-thread run.
add_executable(test_spsc_ring
    test_spsc_ring.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_spsc_ring PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_spsc_ring PRIVATE
    HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_spsc_ring ERRORS)
target_link_libraries(test_spsc_ring PRIVATE Threads::Threads)
add_test(NAME test_spsc_ring COMMAND test_spsc_ring)

add_executable(test_debug_events
    test_debug_events.c
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_debug_events PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_debug_events PRIVATE
    HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_debug_events ERRORS)
add_test(NAME test_debug_events COMMAND test_debug_events)

add_executable(test_hal_serial_buffered test_hal_serial_buffered.c
    support/serial_mock_c.cpp)
target_link_libraries(test_hal_serial_buffered PRIVATE hal_mock)
add_test(NAME test_hal_serial_buffered COMMAND test_hal_serial_buffered)

# Initialization in the portable example must survive HAL_DISABLE_ASSERTS.
add_executable(test_core_runtime_noassert test_core_runtime_noassert.c
    support/serial_mock_c.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/control/hal_pid_controller.cpp)
target_compile_definitions(test_core_runtime_noassert PRIVATE HAL_DISABLE_ASSERTS)
target_link_libraries(test_core_runtime_noassert PRIVATE hal_mock)
jh_enable_host_warnings(test_core_runtime_noassert ERRORS)
add_test(NAME test_core_runtime_noassert COMMAND test_core_runtime_noassert)

add_executable(test_jh_spi_ticket
    test_jh_spi_ticket.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_jh_spi_ticket PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/third_party/jhbase/include)
target_compile_definitions(test_jh_spi_ticket PRIVATE
    HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_jh_spi_ticket ERRORS)
target_link_libraries(test_jh_spi_ticket PRIVATE Threads::Threads)
add_test(NAME test_jh_spi_ticket COMMAND test_jh_spi_ticket)
set_tests_properties(test_jh_spi_ticket PROPERTIES TIMEOUT 20)

# hal_can_board_config() over generated board facts: the host mock board
# declares no CAN channel, the canhat assembly of the nucleo-canhat device tree
# three.
include(${CMAKE_SOURCE_DIR}/cmake/jh_hardware_config.cmake)
set(_jh_canhat_dir ${CMAKE_CURRENT_BINARY_DIR}/hardware_config/can_board_canhat)
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/fixtures/device_tree/hal/nucleo-canhat/device_tree.json
    ${_jh_canhat_dir}/config/device_tree.json COPYONLY)
file(WRITE ${_jh_canhat_dir}/config/hal_project_config.h "#pragma once\n")
jh_generate_hardware_config(
    ROOT ${CMAKE_SOURCE_DIR}
    CONFIG_DIR ${_jh_canhat_dir}/config
    ASSEMBLY canhat
    OUTPUT_DIR ${_jh_canhat_dir}/generated
    OUTPUT_ROOT ${CMAKE_BINARY_DIR}
    DEFINES HAL_ENABLE_CAN HAL_ENABLE_STM32G474_FDCAN)
foreach(_jh_can_board IN ITEMS mock canhat)
    set(_jh_can_board_test test_can_board_config_${_jh_can_board})
    add_executable(${_jh_can_board_test}
        test_can_board_config.cpp
        ${CMAKE_SOURCE_DIR}/src/hal/can/hal_can_util.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
    target_include_directories(${_jh_can_board_test} PRIVATE
        ${CMAKE_SOURCE_DIR}/src)
    target_compile_definitions(${_jh_can_board_test} PRIVATE
        HAL_ENABLE_CAN HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
    if(_jh_can_board STREQUAL "canhat")
        target_include_directories(${_jh_can_board_test} PRIVATE
            ${JH_BOARD_GENERATED_DIR})
        target_compile_definitions(${_jh_can_board_test} PRIVATE
            HAL_TARGET_STM32G474=1 HAL_ENABLE_STM32G474_FDCAN
            JH_TEST_CANHAT_ASSEMBLY=1 "${JH_HARDWARE_DEFINITION}"
            ${JH_BOARD_COMPILE_DEFINITIONS})
    else()
        target_compile_definitions(${_jh_can_board_test} PRIVATE
            HAL_ENABLE_MCP2515)
    endif()
    jh_enable_host_warnings(${_jh_can_board_test} ERRORS)
    add_test(NAME ${_jh_can_board_test} COMMAND ${_jh_can_board_test})
endforeach()

# The STM32G474 clock tree bring-up on a modelled RCC, once per tree: the
# default HSI16 170 MHz tree and the HSE 160 MHz tree with FDCAN on PLL Q.
foreach(_jh_clock_tree IN ITEMS default hse160)
    set(_jh_clock_test test_stm32_clock_tree_${_jh_clock_tree})
    add_executable(${_jh_clock_test}
        test_stm32_clock_tree.cpp
        fakes/stm32g474_regs/jh_stm32g474_host_regs.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
    target_include_directories(${_jh_clock_test} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/fakes/stm32g474_regs
        ${CMAKE_SOURCE_DIR}/src)
    target_compile_definitions(${_jh_clock_test} PRIVATE
        HAL_TARGET_STM32G474=1 JH_STM32G474_HW=1 JH_STM32G474_HOST_REGS=1
        HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
    if(_jh_clock_tree STREQUAL "hse160")
        target_compile_definitions(${_jh_clock_test} PRIVATE
            HAL_STM32G474_CLOCK_HSE_160MHZ)
    endif()
    jh_enable_host_warnings(${_jh_clock_test} ERRORS)
    add_test(NAME ${_jh_clock_test} COMMAND ${_jh_clock_test})
endforeach()

# The STM32G474 ADC scan backend with its registers in a host table: ring
# programming, block publication and the newest half when the interrupt ran
# late. JH_STM32G474_HW selects the register-level code paths on the host.
add_executable(test_stm32_adc_scan_backend
    test_stm32_adc_scan_backend.cpp
    adc_scan_notification.c
    fakes/host_sync/hal_sync_host.cpp
    fakes/stm32g474_regs/jh_stm32g474_host_regs.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/stm32g474/hal_adc_scan.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_stm32_adc_scan_backend PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes/stm32g474_regs
    ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_stm32_adc_scan_backend PRIVATE
    HAL_TARGET_STM32G474=1 JH_STM32G474_HW=1 JH_STM32G474_HOST_REGS=1
    HAL_ENABLE_ADC_SCAN HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_stm32_adc_scan_backend ERRORS)
target_link_libraries(test_stm32_adc_scan_backend PRIVATE Threads::Threads)
add_test(NAME test_stm32_adc_scan_backend COMMAND test_stm32_adc_scan_backend)

# The STM32G474 UART backend on the same register table: circular DMA
# reception with lap counting, the DMA transmit queue, line errors, frame
# formats, pin tables and the debug console hand-over of USART2.
add_executable(test_stm32_uart_backend
    test_stm32_uart_backend.cpp
    fakes/host_sync/hal_sync_host.cpp
    fakes/stm32g474_regs/jh_stm32g474_host_regs.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/core/hal_config.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/serial/hal_uart.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/stm32g474/hal_uart.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_stm32_uart_backend PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes/stm32g474_regs
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/hal/impl/stm32g474)
target_compile_definitions(test_stm32_uart_backend PRIVATE
    HAL_TARGET_STM32G474=1 JH_STM32G474_HW=1 JH_STM32G474_HOST_REGS=1
    HAL_ENABLE_UART HAL_DISABLE_ASSERTS HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_stm32_uart_backend ERRORS)
target_link_libraries(test_stm32_uart_backend PRIVATE Threads::Threads)
add_test(NAME test_stm32_uart_backend COMMAND test_stm32_uart_backend)

# hal_kv over the real STM32G474 flash EEPROM backend on a flash model with
# ECC semantics (a double word takes one write per erase, 0xFF included).
add_executable(test_stm32_kv_flash
    test_stm32_kv_flash.cpp
    fakes/host_sync/hal_sync_host.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/storage/hal_eeprom.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/storage/hal_kv.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/storage/jh_eeprom_flash_provider.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/stm32g474/hal_eeprom.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/security/hal_crc.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_stm32_kv_flash PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_stm32_kv_flash PRIVATE
    HAL_TARGET_STM32G474=1 HAL_ENABLE_EEPROM HAL_ENABLE_KV
    HAL_STM32_FLASH_EEPROM_SIZE=16384u HAL_DISABLE_ASSERTS HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_stm32_kv_flash ERRORS)
target_link_libraries(test_stm32_kv_flash PRIVATE Threads::Threads)
add_test(NAME test_stm32_kv_flash COMMAND test_stm32_kv_flash)

# Lock-free reads of the same backend with a preemption injected between
# its atomic loads (the backend source is compiled into the test).
add_executable(test_stm32_uart_preemption
    test_stm32_uart_preemption.cpp
    fakes/host_sync/hal_sync_host.cpp
    fakes/stm32g474_regs/jh_stm32g474_host_regs.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/core/hal_config.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/serial/hal_uart.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_stm32_uart_preemption PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes/stm32g474_regs
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/hal/impl/stm32g474)
target_compile_definitions(test_stm32_uart_preemption PRIVATE
    HAL_TARGET_STM32G474=1 JH_STM32G474_HW=1 JH_STM32G474_HOST_REGS=1
    HAL_ENABLE_UART HAL_DISABLE_ASSERTS HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_stm32_uart_preemption ERRORS)
target_link_libraries(test_stm32_uart_preemption PRIVATE Threads::Threads)
add_test(NAME test_stm32_uart_preemption COMMAND test_stm32_uart_preemption)

# The USART2 debug console handing the port to hal_uart PORT_2 and back.
add_executable(test_stm32_debug_console
    test_stm32_debug_console.cpp
    fakes/stm32g474_regs/jh_stm32g474_host_regs.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/stm32g474/port/g474_debug_uart.c
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_stm32_debug_console PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes/stm32g474_regs
    ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_stm32_debug_console PRIVATE
    HAL_TARGET_STM32G474=1 JH_STM32G474_HW=1 JH_STM32G474_HOST_REGS=1
    HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_stm32_debug_console ERRORS)
add_test(NAME test_stm32_debug_console COMMAND test_stm32_debug_console)

# Exercise the real Fiesta-convention CMake generator, not a handwritten copy.
# The secondary initializer must execute on the first native core-1 task call.
include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/jh_entry_adapter.cmake")
set(_entry_fixture_dir
    "${CMAKE_CURRENT_BINARY_DIR}/jh_entry_adapter_fixture")
set(_entry_generated_dir
    "${CMAKE_CURRENT_BINARY_DIR}/jh_entry_adapter_generated")
file(MAKE_DIRECTORY "${_entry_fixture_dir}")
file(WRITE "${_entry_fixture_dir}/firmware_entry.h" [=[
#pragma once
#define FIESTA_ENABLE_CORE1 1

#ifdef __cplusplus
extern "C" {
#endif
void initialization(void);
void initialization1(void);
void looper(void);
void looper1(void);
#ifdef __cplusplus
}
#endif
]=])

jh_generate_entry_adapter(
    "${_entry_fixture_dir}"
    "${_entry_generated_dir}"
    _entry_adapter_source
    _entry_adapter_has_core1
)
if(NOT _entry_adapter_source OR NOT _entry_adapter_has_core1)
    message(FATAL_ERROR "Core-1 entry adapter fixture was not generated")
endif()
jh_validate_entry_adapter_features(
    "${_entry_adapter_has_core1}" HAL_ENABLE_APP_TASK1)

add_executable(test_jh_entry_adapter
    test_jh_entry_adapter.cpp
    "${_entry_adapter_source}"
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_jh_entry_adapter PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
    "${_entry_fixture_dir}"
)
target_compile_definitions(test_jh_entry_adapter PRIVATE
    HAL_TARGET_RP2040=1
    HAL_BOARD_PROFILE_RP_PICO=1
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_jh_entry_adapter)
add_test(NAME test_jh_entry_adapter COMMAND test_jh_entry_adapter)

add_executable(test_lwip_raw_engines
    test_lwip_raw_engines.cpp
    fakes/lwip_fake.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/jh_lwip_udp.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/jh_lwip_tcp.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_lwip_raw_engines PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_lwip_raw_engines PRIVATE
    HAL_TARGET_MOCK=1
    JH_LWIP_RAW_TEST=1
    HAL_LWIP_UDP_RX_QUEUE_DEPTH=2
    HAL_LWIP_UDP_MAX_PAYLOAD=8
    HAL_LWIP_TCP_RX_LIMIT=8
    HAL_LWIP_TCP_ACCEPT_QUEUE_DEPTH=2
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_lwip_raw_engines ERRORS)
add_test(NAME test_lwip_raw_engines COMMAND test_lwip_raw_engines)

# One test drives the socket backends of both CYW43 targets on the fake lwIP.
function(jh_add_cyw43_socket_backend_test NAME)
    cmake_parse_arguments(BACKEND "" "" "SOURCES;INCLUDES;DEFINITIONS" ${ARGN})
    add_executable(${NAME}
        test_cyw43_socket_backend.cpp
        fakes/cyw43_wifi_fake.cpp
        fakes/lwip_fake.cpp
        ${BACKEND_SOURCES}
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/jh_lwip_tcp.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/jh_lwip_udp.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
    )
    target_include_directories(${NAME} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/fakes
        ${CMAKE_CURRENT_SOURCE_DIR}/../src
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/cyw43
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/cyw43/vendor/src
        ${BACKEND_INCLUDES}
    )
    target_compile_definitions(${NAME} PRIVATE
        ${BACKEND_DEFINITIONS}
        HAL_ENABLE_WIFI=1
        HAL_ENABLE_TCP=1
        HAL_ENABLE_UDP=1
        HAL_ENABLE_UNITY
        UNITY_INCLUDE_CONFIG_H
    )
    jh_enable_host_warnings(${NAME} ERRORS)
    add_test(NAME ${NAME} COMMAND ${NAME})
endfunction()
jh_add_cyw43_socket_backend_test(test_rp2040_socket_backend
    SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/impl/rp2040/hal_tcp.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/impl/rp2040/hal_udp.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/impl/rp2040/rp2040_cyw43_network_backend.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/impl/rp2040/drivers/rp2040/rp2040_cyw43_provider.cpp
    DEFINITIONS
        HAL_TARGET_RP2040=1
        HAL_BOARD_PROFILE_RP_PICO_W=1
        HAL_NETWORK_BACKEND_CYW43=1
        HAL_CYW43_BUS_PICO_PIO=1
        HAL_CYW43_STACK_LWIP=1
        HAL_CYW43_MAX_TRANSACTION_BYTES=2048u
)

# The lookups of the lwIP backends, on a fake DNS client and on the one of
# ESP-IDF. The HAL reads the DNS table of the latter, so an SDK update that
# changes it fails here. The esp-idf stage of runalltests.sh runs the second
# test after it has installed the SDK, so it cannot be skipped there.
function(jh_add_lwip_dns_test TEST_NAME)
    add_executable(${TEST_NAME}
        test_lwip_dns.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
        ${ARGN}
    )
    target_include_directories(${TEST_NAME} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/../src
    )
    target_compile_definitions(${TEST_NAME} PRIVATE
        HAL_TARGET_MOCK=1
        HAL_ENABLE_UNITY
        UNITY_INCLUDE_CONFIG_H
    )
    target_link_libraries(${TEST_NAME} PRIVATE hal_mock)
    jh_enable_host_warnings(${TEST_NAME} ERRORS)
    add_test(NAME ${TEST_NAME} COMMAND ${TEST_NAME})
endfunction()
jh_add_lwip_dns_test(test_lwip_dns fakes/lwip_dns_fake.cpp)
target_include_directories(test_lwip_dns BEFORE PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes)
set(_jh_idf_dir "$ENV{JH_ESP_IDF_DIR}")
if(NOT _jh_idf_dir)
    set(_jh_idf_dir "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/esp-idf")
endif()
set(_jh_idf_lwip_src "${_jh_idf_dir}/components/lwip/lwip/src")
if(EXISTS "${_jh_idf_lwip_src}/core/dns.c")
    add_library(lwip_esp_idf_dns STATIC
        ${_jh_idf_lwip_src}/core/def.c
        ${_jh_idf_lwip_src}/core/dns.c
        ${_jh_idf_lwip_src}/core/ip.c
        ${_jh_idf_lwip_src}/core/mem.c
        ${_jh_idf_lwip_src}/core/memp.c
        ${_jh_idf_lwip_src}/core/pbuf.c
        ${_jh_idf_lwip_src}/core/ipv4/ip4_addr.c
        ${_jh_idf_lwip_src}/core/ipv6/ip6_addr.c
    )
    target_include_directories(lwip_esp_idf_dns PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/lwip_esp_idf
        ${CMAKE_CURRENT_SOURCE_DIR}/lwip_host
        ${_jh_idf_lwip_src}/include
    )
    jh_add_lwip_dns_test(test_lwip_dns_esp_idf fakes/lwip_dns_esp_idf.cpp)
    target_link_libraries(test_lwip_dns_esp_idf PRIVATE lwip_esp_idf_dns)
else()
    add_test(NAME test_lwip_dns_esp_idf COMMAND ${CMAKE_COMMAND} -E echo
        "Skipping the DNS client of ESP-IDF: its checkout is missing")
    set_tests_properties(test_lwip_dns_esp_idf PROPERTIES
        SKIP_REGULAR_EXPRESSION "Skipping the DNS client of ESP-IDF:")
endif()

add_executable(test_network_service
    test_network_service.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/jh_network_service.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_network_service PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_network_service PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_network_service ERRORS)
add_test(NAME test_network_service COMMAND test_network_service)

add_executable(test_cyw43_radio_runtime
    test_cyw43_radio_runtime.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/cyw43/jh_cyw43_radio_runtime.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/jh_network_service.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_cyw43_radio_runtime PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_cyw43_radio_runtime PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_cyw43_radio_runtime ERRORS)
add_test(NAME test_cyw43_radio_runtime COMMAND test_cyw43_radio_runtime)

add_executable(test_cyw43_hostname_mdns
    test_cyw43_hostname_mdns.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/cyw43/jh_cyw43_hostname.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/cyw43/jh_cyw43_mdns.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_cyw43_hostname_mdns PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_cyw43_hostname_mdns PRIVATE
    HAL_TARGET_MOCK=1
    JH_CYW43_HOSTNAME_TEST=1
    JH_CYW43_MDNS_TEST=1
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_cyw43_hostname_mdns ERRORS)
add_test(NAME test_cyw43_hostname_mdns COMMAND test_cyw43_hostname_mdns)

add_executable(test_lwip_mdns_teardown
    test_lwip_mdns_teardown.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_lwip_mdns_teardown PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/lwip/port
)
target_compile_definitions(test_lwip_mdns_teardown PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_lwip_mdns_teardown ERRORS)
add_test(NAME test_lwip_mdns_teardown COMMAND test_lwip_mdns_teardown)

add_executable(test_bluetooth_hci_transport
    test_bluetooth_hci_transport.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/bluetooth/jh_bluetooth_hci_transport.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_bluetooth_hci_transport PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_bluetooth_hci_transport PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_bluetooth_hci_transport ERRORS)
add_test(NAME test_bluetooth_hci_transport COMMAND test_bluetooth_hci_transport)

add_executable(test_bluetooth_host_runtime
    test_bluetooth_host_runtime.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/bluetooth/jh_bluetooth_host_runtime.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_bluetooth_host_runtime PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_bluetooth_host_runtime PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_bluetooth_host_runtime ERRORS)
add_test(NAME test_bluetooth_host_runtime COMMAND test_bluetooth_host_runtime)

add_executable(test_bluetooth_classic_hid_lifecycle
    test_bluetooth_classic_hid_lifecycle.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/bluetooth/jh_bluetooth_classic_hid_lifecycle.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_bluetooth_classic_hid_lifecycle PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_bluetooth_classic_hid_lifecycle PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_bluetooth_classic_hid_lifecycle ERRORS)
add_test(NAME test_bluetooth_classic_hid_lifecycle
    COMMAND test_bluetooth_classic_hid_lifecycle)

add_executable(test_bluetooth_classic_hid_probe_logic
    test_bluetooth_classic_hid_probe_logic.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/bluetooth/jh_bluetooth_classic_hid_probe_logic.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/bluetooth/jh_bluetooth_classic_bond_codec.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/bluetooth/jh_gamepad_bond_codec.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/security/hal_crc.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_bluetooth_classic_hid_probe_logic PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_bluetooth_classic_hid_probe_logic PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_BLUETOOTH_GAMEPAD=1
    HAL_ENABLE_CRC=1
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_bluetooth_classic_hid_probe_logic ERRORS)
add_test(NAME test_bluetooth_classic_hid_probe_logic
    COMMAND test_bluetooth_classic_hid_probe_logic)

add_executable(test_gamepad_bond_codec
    test_gamepad_bond_codec.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/bluetooth/jh_bluetooth_classic_bond_codec.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/bluetooth/jh_gamepad_bond_codec.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/security/hal_crc.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_gamepad_bond_codec PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_gamepad_bond_codec PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_BLUETOOTH_GAMEPAD=1
    HAL_ENABLE_CRC=1
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_gamepad_bond_codec ERRORS)
add_test(NAME test_gamepad_bond_codec COMMAND test_gamepad_bond_codec)

add_hal_test(test_gamepad_bond_kv_provider)

add_executable(test_bluetooth_gamepad_parser
    test_bluetooth_gamepad_parser.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/bluetooth/jh_bluetooth_gamepad_parser.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_bluetooth_gamepad_parser PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/bluetooth
)
target_compile_definitions(test_bluetooth_gamepad_parser PRIVATE
    HAL_TARGET_MOCK=1
    JH_BLUETOOTH_CLASSIC_HID_PROBE=1
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
    JH_ZERO2_FIXTURE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/bluetooth_gamepad/zero2_android_dinput.json"
)
target_link_options(test_bluetooth_gamepad_parser PRIVATE
    "-Wl,--wrap=malloc"
    "-Wl,--wrap=calloc"
    "-Wl,--wrap=realloc"
)
jh_enable_host_warnings(test_bluetooth_gamepad_parser ERRORS)
add_test(NAME test_bluetooth_gamepad_parser
    COMMAND test_bluetooth_gamepad_parser)

add_executable(test_network_backend
    test_network_backend.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/core/jh_handle_pool.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/jh_network_backend.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/jh_network_handle_pool.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_network_backend PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_network_backend PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_WIFI
    HAL_ENABLE_TCP
    HAL_ENABLE_UDP
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_network_backend ERRORS)
add_test(NAME test_network_backend COMMAND test_network_backend)

add_executable(test_network_backend_contract_host
    test_network_backend_contract.cpp
    fakes/network_contract_host_adapter.cpp
)
target_link_libraries(test_network_backend_contract_host PRIVATE hal_mock)
target_include_directories(test_network_backend_contract_host PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
jh_enable_host_warnings(test_network_backend_contract_host ERRORS)
add_test(NAME test_network_backend_contract_host
    COMMAND test_network_backend_contract_host
)

add_executable(test_network_backend_contract_offload
    test_network_backend_contract.cpp
    fakes/network_contract_offload_backend.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/core/jh_handle_pool.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/jh_network_backend.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/jh_network_handle_pool.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_network_backend_contract_offload PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_network_backend_contract_offload PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_WIFI
    HAL_ENABLE_TCP
    HAL_ENABLE_UDP
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_network_backend_contract_offload ERRORS)
add_test(NAME test_network_backend_contract_offload
    COMMAND test_network_backend_contract_offload
)

add_test(NAME test_target_selection
    COMMAND ${CMAKE_COMMAND}
        -DJH_CXX=${CMAKE_CXX_COMPILER}
        -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_target_selection.cmake
)

add_test(NAME test_board_config_dependencies
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
        -DJH_TEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_board_config_dependencies.cmake
)

add_test(NAME test_project_feature_defines
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
        -DJH_TEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_project_feature_defines.cmake
)

add_test(NAME test_rp_pico_build_contract
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_rp_pico_build_contract.cmake
)

add_test(NAME test_mqtt_dispatch_contract
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_mqtt_dispatch_contract.cmake
)

add_test(NAME test_stack_guard_contract
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_stack_guard_contract.cmake
)

add_test(NAME test_stack_protector_contract
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_stack_protector_contract.cmake
)

if(CMAKE_C_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
    include(${CMAKE_CURRENT_SOURCE_DIR}/../cmake/jh_stack_protector.cmake)
    add_library(test_stack_protector_compile_contract_library STATIC
        test_stack_protector_compile_contract_library.c)
    target_compile_definitions(test_stack_protector_compile_contract_library
        PUBLIC HAL_TARGET_MOCK=1 HAL_ENABLE_STACK_PROTECTOR=1)
    jh_target_enable_stack_protector(
        test_stack_protector_compile_contract_library PUBLIC)
    jh_enable_host_warnings(
        test_stack_protector_compile_contract_library ERRORS)

    add_executable(test_stack_protector_compile_contract
        test_stack_protector_compile_contract.c
        test_stack_protector_compile_contract_cpp.cpp
        ${CMAKE_SOURCE_DIR}/src/hal/system/jh_stack_protector.c)
    target_include_directories(test_stack_protector_compile_contract PRIVATE
        ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(test_stack_protector_compile_contract PRIVATE
        test_stack_protector_compile_contract_library)
    jh_stack_protector_disable_sources(
        ${CMAKE_SOURCE_DIR}/src/hal/system/jh_stack_protector.c)
    jh_enable_host_warnings(test_stack_protector_compile_contract ERRORS)
    add_test(NAME test_stack_protector_compile_contract
        COMMAND test_stack_protector_compile_contract)
endif()

add_test(NAME test_system_architecture_metadata_contract
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_system_architecture_metadata_contract.cmake
)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
if(UNIX AND NOT APPLE)
    # Link just the STM32 entropy provider and the public random API. Adding
    # hal_mock or network features would hide missing CRYPTO-only symbols.
    add_executable(test_stm32_crypto_entropy
        test_stm32_crypto_entropy.cpp
        ${CMAKE_SOURCE_DIR}/src/hal/security/jh_secure_random.cpp
        ${CMAKE_SOURCE_DIR}/src/hal/impl/stm32g474/stm32g474_tls_entropy.cpp)
    target_compile_definitions(test_stm32_crypto_entropy PRIVATE HAL_TARGET_STM32G474=1)
    # Keep this synthetic header out of the repository's firmware inventory.
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/crypto_entropy/hal_project_config.h"
        CONTENT "#pragma once\n#define HAL_ENABLE_CRYPTO\n")
    target_include_directories(test_stm32_crypto_entropy PRIVATE
        ${CMAKE_CURRENT_BINARY_DIR}/crypto_entropy
        ${CMAKE_SOURCE_DIR}/src)
    set_target_properties(test_stm32_crypto_entropy PROPERTIES CXX_EXTENSIONS OFF)
    jh_enable_host_warnings(test_stm32_crypto_entropy ERRORS)
    add_test(NAME test_stm32_crypto_entropy COMMAND test_stm32_crypto_entropy)
    add_test(NAME test_cpu_only_bss_placement
        COMMAND ${CMAKE_COMMAND}
            "-DJH_ROOT=${CMAKE_SOURCE_DIR}"
            "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/cpu_only_bss_placement"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_cpu_only_bss.cmake)
    add_test(NAME test_ram_functions
        COMMAND ${CMAKE_COMMAND}
            "-DJH_ROOT=${CMAKE_SOURCE_DIR}"
            "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/ram_functions"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_ram_functions.cmake)
    add_executable(rp_ram_binutils fixtures/memory/rp_ram_binutils.c)
    jh_enable_host_warnings(rp_ram_binutils ERRORS)
    add_test(NAME test_check_rp_ram_paths
        COMMAND ${CMAKE_COMMAND}
            "-DJH_ROOT=${CMAKE_SOURCE_DIR}"
            "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/check_rp_ram_paths"
            "-DBINUTILS=$<TARGET_FILE:rp_ram_binutils>"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_check_rp_ram_paths.cmake)
endif()
option(JH_ENABLE_HARDWARE_FIXTURE_CHECKS
    "Register host-side checks of manually invoked hardware fixtures" OFF)
add_test(NAME test_feature_registry
    COMMAND ${CMAKE_COMMAND}
        "-DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/feature_registry"
        "-DJH_CC=${CMAKE_C_COMPILER}"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_feature_registry_effective.cmake
)
add_test(NAME test_feature_registry_cmake
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
        -DJH_TEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_feature_registry.cmake
)
# GCC and Clang only: the probes read macro dumps (-dM).
if(NOT MSVC)
    add_test(NAME test_feature_preprocessor
        COMMAND ${CMAKE_COMMAND}
            -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
            -DJH_CC=${CMAKE_C_COMPILER}
            -DJH_TEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_feature_preprocessor.cmake
    )
endif()
add_test(NAME test_tooling_contract
    COMMAND ${CMAKE_COMMAND}
        "-DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/tooling-contract"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_tooling_contract.cmake
)
add_test(NAME test_generated_artifacts
    COMMAND ${CMAKE_COMMAND}
        "-DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/generated_artifacts"
        -DOP=generated -P ${CMAKE_CURRENT_SOURCE_DIR}/check_repository.cmake
)
add_test(NAME test_vscode_library_workspace
    COMMAND ${CMAKE_COMMAND}
        "-DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/vscode_library_workspace"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_vscode_library_workspace.cmake
)
add_test(NAME test_build_artifact_layout
    COMMAND ${CMAKE_COMMAND}
        "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/build_artifact_layout"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_build_artifact_layout.cmake
)
add_test(NAME test_link_libraries
    COMMAND ${CMAKE_COMMAND}
        "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/link_libraries"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_link_libraries.cmake
)
add_test(NAME test_esp32_audio_backend
    COMMAND ${CMAKE_COMMAND}
        "-DJH_ROOT=${CMAKE_SOURCE_DIR}"
        "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/esp32_audio_backend"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_esp32_audio_backend.cmake
)
include("${CMAKE_SOURCE_DIR}/cmake/jh_host_parsers.cmake")
jh_add_libyaml()
add_executable(ci_gate_workflow test_ci_gate_stages.c)
target_compile_features(ci_gate_workflow PRIVATE c_std_11)
target_link_libraries(ci_gate_workflow PRIVATE jh_libyaml)
if(MSVC)
    target_compile_definitions(ci_gate_workflow PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
jh_enable_host_warnings(ci_gate_workflow ERRORS)
add_test(NAME test_ci_gate_stages
    COMMAND ${CMAKE_COMMAND}
        "-DROOT=${CMAKE_SOURCE_DIR}"
        "-DCHECKER=$<TARGET_FILE:ci_gate_workflow>"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_ci_gate_stages.cmake
)
add_test(NAME test_stm32_host_sanity_build
    COMMAND ${CMAKE_COMMAND}
        "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/stm32_host_sanity"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_stm32_host_sanity_build.cmake
)
add_test(NAME test_rp_sdk_support
    COMMAND ${CMAKE_COMMAND}
        "-DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/rp-sdk-support"
        "-DHOST_CC=${CMAKE_C_COMPILER}"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_rp_sdk_support.cmake
)
add_test(NAME test_component_management
    COMMAND ${CMAKE_COMMAND}
        "-DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/component_management"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_component_management.cmake
)
add_test(NAME test_source_assertions
    COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/test_source_assertions.cmake
)
add_test(NAME test_bluetooth_stage1
    COMMAND ${CMAKE_COMMAND}
        "-DJH_ROOT=${CMAKE_SOURCE_DIR}"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_bluetooth_stage1.cmake
)
add_test(NAME test_bluetooth_classic_hid
    COMMAND ${CMAKE_COMMAND}
        "-DJH_ROOT=${CMAKE_SOURCE_DIR}"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_bluetooth_classic_hid.cmake
)
if(JH_ENABLE_HARDWARE_FIXTURE_CHECKS)
    add_test(NAME test_bluetooth_classic_hci_trace
        COMMAND ${CMAKE_COMMAND}
            "-DJH_HAL_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}/.."
            "-DJH_WORK=${CMAKE_CURRENT_BINARY_DIR}/hci-trace"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/test_bluetooth_classic_hci_trace.cmake"
    )
    add_test(NAME test_hardware_fixture_files
        COMMAND ${CMAKE_COMMAND}
            "-DJH_ROOT=${CMAKE_SOURCE_DIR}"
            "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/hardware_fixture_files"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_hardware_fixture_files.cmake
    )
endif()
foreach(_jh_phase IN ITEMS test_esp_idf_phase0 test_esp32s3_phase2 test_esp32s3_phase3 test_esp_ci_contract)
    add_test(NAME ${_jh_phase}
        COMMAND ${CMAKE_COMMAND}
            "-DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
            "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/${_jh_phase}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/${_jh_phase}.cmake"
    )
endforeach()
add_executable(test_cpd_scanner_fixture ../tools/jh/tests/cpd_scanner_fixture.c)
add_test(NAME test_cpd_gate
    COMMAND ${CMAKE_COMMAND}
        "-DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/cpd_gate"
        "-DJH_TEST_PMD=$<TARGET_FILE:test_cpd_scanner_fixture>"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_cpd_gate.cmake
)
# The complexity stage runs on Linux; the Metrix++ double is a bash script.
if(UNIX)
    add_test(NAME test_complexity_gate
        COMMAND ${CMAKE_COMMAND}
            "-DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
            "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/complexity_gate"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_complexity_gate.cmake
    )
endif()
# Default checks never read tests/hardware; the case runs on throwaway trees.
add_test(NAME test_hardware_isolation
    COMMAND ${CMAKE_COMMAND}
        "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/hardware_isolation"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_hardware_isolation.cmake
)
add_executable(test_vulnerability_log test_vulnerability_log.c)
target_link_libraries(test_vulnerability_log PRIVATE jh_tomlc17)
target_compile_features(test_vulnerability_log PRIVATE c_std_11)
jh_enable_host_warnings(test_vulnerability_log ERRORS)
if(MSVC)
    target_compile_definitions(test_vulnerability_log PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
add_test(NAME test_check_vulnerabilities
    COMMAND ${CMAKE_COMMAND}
        "-DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/check_vulnerabilities"
        "-DPYTHON=${Python3_EXECUTABLE}"
        "-DJH_TRIAGE_EXECUTABLE=$<TARGET_FILE:jh_triage>"
        "-DLOG_CHECK=$<TARGET_FILE:test_vulnerability_log>"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_check_vulnerabilities.cmake
)
add_test(NAME test_clock_registry
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
        -DJH_TEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_clock_registry.cmake
)
add_test(NAME test_hardware_data
    COMMAND ${CMAKE_COMMAND}
        "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/hardware_data"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_hardware_data.cmake
)
add_test(NAME test_hardware_config
    COMMAND ${CMAKE_COMMAND}
        "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/hardware_config"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_hardware_config.cmake
)
set_tests_properties(test_hardware_config PROPERTIES SKIP_REGULAR_EXPRESSION "Skipping compiler probes:")
add_test(NAME test_hardware_package
    COMMAND ${CMAKE_COMMAND}
        "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/hardware_package"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_hardware_package.cmake
)
set_tests_properties(test_hardware_package PROPERTIES SKIP_REGULAR_EXPRESSION "Skipping hardware package:")
add_test(NAME test_hardware_build
    COMMAND ${CMAKE_COMMAND}
        "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/firmware"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_hardware_build.cmake
)
set_tests_properties(test_hardware_build PROPERTIES SKIP_REGULAR_EXPRESSION "Skipping firmware build:")
add_test(NAME test_layout_check_headers
    COMMAND ${CMAKE_COMMAND}
        "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/layout_check_headers"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_layout_check_headers.cmake
)
add_test(NAME test_device_tree_tools
    COMMAND ${CMAKE_COMMAND}
        "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/device_tree_tools"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_device_tree_tools.cmake
)
add_test(NAME test_device_tree_matrix_build
    COMMAND ${CMAKE_COMMAND}
        "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/device_tree_matrix_build"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_device_tree_matrix_build.cmake
)
set_tests_properties(test_device_tree_matrix_build PROPERTIES
    SKIP_REGULAR_EXPRESSION "Skipping matrix compilation:")
# String and float/double literals of jb_c_literal built as C and C++
# with the host warning policy as errors (GCC, Clang and MSVC alike); each
# program checks the bytes and bit patterns its literals hold.
set(_jh_literal_probe ${CMAKE_CURRENT_BINARY_DIR}/c_literal_probe)
add_executable(write_c_literal_probe write_c_literal_probe.c)
target_link_libraries(write_c_literal_probe PRIVATE jb::base)
jh_enable_host_warnings(write_c_literal_probe ERRORS)
add_custom_command(
    OUTPUT ${_jh_literal_probe}.c ${_jh_literal_probe}.cpp
    COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:write_c_literal_probe>
        -DOUTPUT=${_jh_literal_probe} -P ${CMAKE_CURRENT_SOURCE_DIR}/write_c_literal_probe.cmake
    DEPENDS
        write_c_literal_probe ${CMAKE_CURRENT_SOURCE_DIR}/write_c_literal_probe.cmake
    VERBATIM)
# One target runs the generator; with the Makefile generator a rule listed by
# two targets would run twice in parallel and race on its outputs.
add_custom_target(test_device_defaults_literals_sources
    DEPENDS ${_jh_literal_probe}.c ${_jh_literal_probe}.cpp)
foreach(_jh_language c cpp)
    add_executable(test_device_defaults_literals_${_jh_language}
        ${_jh_literal_probe}.${_jh_language})
    add_dependencies(test_device_defaults_literals_${_jh_language}
        test_device_defaults_literals_sources)
    jh_enable_host_warnings(test_device_defaults_literals_${_jh_language} ERRORS)
    add_test(NAME test_device_defaults_literals_${_jh_language}
        COMMAND test_device_defaults_literals_${_jh_language})
endforeach()

# Device tree examples resolved by jh hardware; each probe
# fills the HAL types from the generated initializers as C and C++ with the
# host warning policy as errors and compares them with the pin macros.
file(GLOB _jh_hardware_inputs CONFIGURE_DEPENDS
    ${CMAKE_SOURCE_DIR}/config/hardware/*.json
    ${CMAKE_SOURCE_DIR}/config/hardware/bindings/*.json
    ${CMAKE_SOURCE_DIR}/config/hardware/clocks/*.json
    ${CMAKE_SOURCE_DIR}/boards/*.json
    ${CMAKE_SOURCE_DIR}/boards/*/*.json)
function(jh_hardware_config_probe NAME FIXTURE ASSEMBLY)
    cmake_parse_arguments(PROBE "FINALIZE" "" "DEFINITIONS" ${ARGN})
    set(_dir ${CMAKE_CURRENT_BINARY_DIR}/hardware_config/${NAME})
    set(_config ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/device_tree/hal/${FIXTURE})
    jh_project_config_tool(_jh_hw_tool "${CMAKE_SOURCE_DIR}" "${_dir}")
    set(_generator "${_jh_hw_tool}" hardware)
    set(_outputs ${_dir}/jh_hardware.h)
    set(_commands COMMAND ${_generator} resolve --root ${CMAKE_SOURCE_DIR} --config-dir ${_config} --assembly ${ASSEMBLY}
        --output-dir ${_dir} --output-root ${CMAKE_BINARY_DIR})
    if(PROBE_FINALIZE)
        list(APPEND _outputs ${_dir}/jh_board_config.h)
        list(APPEND _commands COMMAND ${_generator} finalize
            --root ${CMAKE_SOURCE_DIR}
            --hardware ${_dir}/jh_hardware_resolved.json --hardware-header ${_dir}/jh_hardware.h
            --config-dir ${_config} --output-dir ${_dir} --output-root ${CMAKE_BINARY_DIR})
    endif()
    add_custom_command(OUTPUT ${_outputs} ${_commands}
        DEPENDS ${_config}/device_tree.json ${_jh_hardware_inputs} "${_jh_hw_tool}" VERBATIM)
    # Only this target generates the headers; the probes wait for it.
    add_custom_target(test_hardware_config_${NAME}_headers DEPENDS ${_outputs})
    set(_source ${CMAKE_CURRENT_SOURCE_DIR}/hardware_config/probe_${NAME}.c)
    add_custom_command(OUTPUT ${_dir}/probe.cpp
        COMMAND ${CMAKE_COMMAND} -E copy ${_source} ${_dir}/probe.cpp
        DEPENDS ${_source} VERBATIM)
    foreach(_language c cpp)
        set(_target test_hardware_config_${NAME}_${_language})
        if(_language STREQUAL "c")
            add_executable(${_target} ${_source})
        else()
            add_executable(${_target} ${_dir}/probe.cpp)
        endif()
        add_dependencies(${_target} test_hardware_config_${NAME}_headers)
        target_include_directories(${_target} PRIVATE ${_dir} ${CMAKE_SOURCE_DIR}/src)
        target_compile_definitions(${_target} PRIVATE ${PROBE_DEFINITIONS})
        jh_enable_host_warnings(${_target} ERRORS)
        add_test(NAME ${_target} COMMAND ${_target})
    endforeach()
endfunction()
jh_hardware_config_probe(pico_lora pico-lora pico
    DEFINITIONS HAL_TARGET_MOCK=1 HAL_ENABLE_MCP2515=1 HAL_ENABLE_SX126X=1 HAL_ENABLE_UART=1)
jh_hardware_config_probe(lora_lf pico-lora lora-lf
    DEFINITIONS HAL_TARGET_MOCK=1 HAL_ENABLE_SX126X=1)
jh_hardware_config_probe(nucleo_canhat nucleo-canhat canhat
    DEFINITIONS HAL_TARGET_MOCK=1 HAL_ENABLE_MCP2515=1)
jh_hardware_config_probe(nucleo_canhat_board nucleo-canhat canhat FINALIZE)
jh_hardware_config_probe(nucleo_display nucleo-display display
    DEFINITIONS HAL_TARGET_MOCK=1 HAL_ENABLE_ILI9341=1 HAL_DISPLAY_ILI9341=1)

# A device tree configuration through the production build module: the probes
# compile the HAL headers in their real order with the definitions a firmware
# build passes, and check that the compiler sees the features the build tools
# read. hal_project_config.h.in chooses WiFi from an early hardware macro.
include(${CMAKE_SOURCE_DIR}/cmake/jh_hardware_config.cmake)
function(jh_hardware_order_probe NAME FIXTURE ASSEMBLY SELECTOR)
    cmake_parse_arguments(PROBE "" "" "SOURCES" ${ARGN})
    set(_dir ${CMAKE_CURRENT_BINARY_DIR}/hardware_config/${NAME})
    set(_config ${_dir}/config)
    configure_file(${CMAKE_CURRENT_SOURCE_DIR}/fixtures/device_tree/hal/${FIXTURE}/device_tree.json
        ${_config}/device_tree.json COPYONLY)
    configure_file(${CMAKE_CURRENT_SOURCE_DIR}/hardware_config/hal_project_config.h.in
        ${_config}/hal_project_config.h COPYONLY)
    jh_generate_hardware_config(
        ROOT ${CMAKE_SOURCE_DIR}
        CONFIG_DIR ${_config}
        ASSEMBLY ${ASSEMBLY}
        OUTPUT_DIR ${_dir}/generated
        OUTPUT_ROOT ${CMAKE_BINARY_DIR})
    set(_tool_features "")
    foreach(_feature IN LISTS JH_RESOLVED_FEATURES)
        list(APPEND _tool_features PROBE_TOOL_${_feature}=1)
    endforeach()
    foreach(_probe IN LISTS PROBE_SOURCES)
        set(_source ${CMAKE_CURRENT_SOURCE_DIR}/hardware_config/probe_${_probe}.c)
        configure_file(${_source} ${_dir}/probe_${_probe}.cpp COPYONLY)
        foreach(_language c cpp)
            set(_target test_hardware_config_${NAME}_${_probe}_${_language})
            if(_language STREQUAL "c")
                add_executable(${_target} ${_source})
            else()
                add_executable(${_target} ${_dir}/probe_${_probe}.cpp)
            endif()
            target_include_directories(${_target} PRIVATE
                ${JH_BOARD_GENERATED_DIR} ${_config} ${CMAKE_SOURCE_DIR}/src)
            target_compile_definitions(${_target} PRIVATE
                ${SELECTOR}=1 "${JH_HARDWARE_DEFINITION}"
                ${JH_BOARD_COMPILE_DEFINITIONS} ${_tool_features})
            jh_enable_host_warnings(${_target} ERRORS)
            add_test(NAME ${_target} COMMAND ${_target})
        endforeach()
    endforeach()
endfunction()
jh_hardware_order_probe(order_canhat nucleo-canhat canhat HAL_TARGET_STM32G474
    SOURCES hal_order clock_first)
jh_hardware_order_probe(order_pico pico-lora pico HAL_TARGET_RP2040
    SOURCES hal_order)

# The hal_config.h checks keep working with the capabilities of an assembly:
# the CAN-HAT assembly without its PIM730 has no CYW43, so selecting the CYW43
# network backend for the compiler must stop the build in hal_config.h.
function(jh_hardware_capability_probe)
    set(_jh_no_radio_dir ${CMAKE_CURRENT_BINARY_DIR}/hardware_config/no_radio)
    file(READ ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/device_tree/hal/nucleo-canhat/device_tree.json
        _jh_no_radio_tree)
    string(JSON _jh_no_radio_tree SET "${_jh_no_radio_tree}"
        assemblies canhat nodes wifi "{\"present\": false}")
    file(CONFIGURE OUTPUT ${_jh_no_radio_dir}/config/device_tree.json
        CONTENT "${_jh_no_radio_tree}" @ONLY)
    jh_generate_hardware_config(
        ROOT ${CMAKE_SOURCE_DIR}
        CONFIG_DIR ${_jh_no_radio_dir}/config
        ASSEMBLY canhat
        OUTPUT_DIR ${_jh_no_radio_dir}/generated
        OUTPUT_ROOT ${CMAKE_BINARY_DIR})
    add_executable(test_hardware_config_no_radio_backend EXCLUDE_FROM_ALL
        ${CMAKE_CURRENT_SOURCE_DIR}/hardware_config/probe_hal_order.c)
    target_include_directories(test_hardware_config_no_radio_backend PRIVATE
        ${JH_BOARD_GENERATED_DIR} ${_jh_no_radio_dir}/config ${CMAKE_SOURCE_DIR}/src)
    target_compile_definitions(test_hardware_config_no_radio_backend PRIVATE
        HAL_TARGET_STM32G474=1 "${JH_HARDWARE_DEFINITION}"
        HAL_NETWORK_BACKEND_CYW43 HAL_CYW43_BUS_STM32_GSPI HAL_CYW43_STACK_LWIP)
    add_test(NAME test_hardware_config_no_radio_backend
        COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR}
            --target test_hardware_config_no_radio_backend)
    set_tests_properties(test_hardware_config_no_radio_backend PROPERTIES
        PASS_REGULAR_EXPRESSION "requires a board profile with CYW43")
endfunction()
jh_hardware_capability_probe()

# Each backend's FreeRTOSConfig.h applies the HAL_FREERTOS_* tunables of the
# project configuration, which the kernel sources see only through it.
function(jh_freertos_config_probe NAME CONFIG_DIR)
    set(_target test_freertos_config_${NAME})
    add_executable(${_target}
        ${CMAKE_CURRENT_SOURCE_DIR}/freertos_config/probe_freertos_config.c)
    target_include_directories(${_target} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/freertos_config/project
        ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/freertos_config/sdk
        ${CMAKE_SOURCE_DIR}/src)
    target_compile_definitions(${_target} PRIVATE
        "FREERTOS_CONFIG_UNDER_TEST=\"${CONFIG_DIR}/FreeRTOSConfig.h\"" ${ARGN})
    jh_enable_host_warnings(${_target} ERRORS)
    add_test(NAME ${_target} COMMAND ${_target})
endfunction()
jh_freertos_config_probe(rp ${CMAKE_SOURCE_DIR}/src/hal/impl/rp2040/freertos
    PROBE_CORE_COUNT=1)
jh_freertos_config_probe(stm32 ${CMAKE_SOURCE_DIR}/src/hal/impl/stm32g474/freertos)
add_test(NAME test_install_host_tools
    COMMAND ${CMAKE_COMMAND}
        "-DJH_ROOT=${CMAKE_SOURCE_DIR}"
        "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/install host tools"
        "-DPYTHON=${Python3_EXECUTABLE}"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_install_host_tools.cmake
)
if(UNIX)
    add_test(NAME test_update_components
        COMMAND ${CMAKE_COMMAND}
            -DJH_ROOT=${CMAKE_SOURCE_DIR}
            "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/update components"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_update_components.cmake
    )
endif()
add_test(NAME test_board_registry
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
        -DJH_TEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}
        -DPYTHON=${Python3_EXECUTABLE}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_board_registry.cmake
)
add_test(NAME test_documentation_links
    COMMAND ${CMAKE_COMMAND}
        "-DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/documentation_links"
        -DOP=links -P ${CMAKE_CURRENT_SOURCE_DIR}/check_repository.cmake
)
# Files Git ignores (a local NOW.md) are left out; runs on throwaway trees.
add_test(NAME test_documentation_link_scope
    COMMAND ${CMAKE_COMMAND}
        "-DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/documentation_link_scope"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_documentation_link_scope.cmake
)
add_test(NAME test_documentation_i18n_parity
    COMMAND ${CMAKE_COMMAND}
        "-DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/documentation_i18n_parity"
        -DOP=parity -P ${CMAKE_CURRENT_SOURCE_DIR}/check_repository.cmake
)
add_test(NAME test_sbom_inventory
    COMMAND ${CMAKE_COMMAND}
        "-DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/.."
        "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/sbom_inventory"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_sbom_inventory.cmake
)

add_executable(test_hal_board_runtime
    test_hal_board_runtime.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/system/hal_board.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_hal_board_runtime PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_hal_board_runtime PRIVATE
    HAL_TARGET_RP2040=1
    HAL_BOARD_PROFILE_RP_PICO_W=1
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_hal_board_runtime ERRORS)
add_test(NAME test_hal_board_runtime COMMAND test_hal_board_runtime)

# The board, its CYW43 transport and the include directories come with each
# variant: a board profile for the Pico W radio, a generated device tree
# configuration for a module radio.
function(add_network_board_runtime_test NAME TEST_DEFINE)
    cmake_parse_arguments(_NBR "" "" "DEFINITIONS;INCLUDES" ${ARGN})
    set(SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../src")
    add_executable(${NAME}
        test_network_board_runtime.cpp
        ${SRC_DIR}/hal/system/hal_board.cpp
        ${SRC_DIR}/hal/network/hal_net.cpp
        ${SRC_DIR}/hal/network/hal_tcp.cpp
        ${SRC_DIR}/hal/network/hal_udp.cpp
        ${SRC_DIR}/hal/network/hal_wifi.cpp
        ${SRC_DIR}/hal/core/hal_text.cpp
        ${SRC_DIR}/hal/core/jh_handle_pool.cpp
        ${SRC_DIR}/hal/network/jh_network_backend.cpp
        ${SRC_DIR}/hal/network/jh_network_handle_pool.cpp
        ${SRC_DIR}/utils/unity.c
    )
    target_include_directories(${NAME} PRIVATE ${SRC_DIR} ${_NBR_INCLUDES})
    target_compile_definitions(${NAME} PRIVATE
        HAL_TARGET_RP2040=1
        ${TEST_DEFINE}=1
        HAL_ENABLE_WIFI=1
        HAL_ENABLE_TCP=1
        HAL_ENABLE_UDP=1
        JH_HAL_UDP_SOCKET_API_ONLY=1
        ${_NBR_DEFINITIONS}
        HAL_ENABLE_UNITY
        UNITY_INCLUDE_CONFIG_H
    )
    jh_enable_host_warnings(${NAME} ERRORS)
    add_test(NAME ${NAME} COMMAND ${NAME})
endfunction()

add_network_board_runtime_test(
    test_network_board_runtime_picow
    JH_TEST_NETWORK_BOARD_PICOW
    DEFINITIONS
        HAL_BOARD_PROFILE_RP_PICO_W=1
        HAL_NETWORK_BACKEND_CYW43=1
        HAL_CYW43_BUS_PICO_PIO=1
        HAL_CYW43_STACK_LWIP=1
        HAL_CYW43_MAX_TRANSACTION_BYTES=2048u
)
# A PIM730 on a plain Pico: the assembly brings the CYW43 and the external
# radio frontend, its transport and its pins.
set(_jh_pim730_dir ${CMAKE_CURRENT_BINARY_DIR}/hardware_config/network_pim730)
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/fixtures/device_tree/hal/pico-pim730/device_tree.json
    ${_jh_pim730_dir}/config/device_tree.json COPYONLY)
file(WRITE ${_jh_pim730_dir}/config/hal_project_config.h "#pragma once\n")
jh_generate_hardware_config(
    ROOT ${CMAKE_SOURCE_DIR}
    CONFIG_DIR ${_jh_pim730_dir}/config
    ASSEMBLY pico-pim730
    OUTPUT_DIR ${_jh_pim730_dir}/generated
    OUTPUT_ROOT ${CMAKE_BINARY_DIR}
    DEFINES HAL_ENABLE_WIFI HAL_ENABLE_TCP HAL_ENABLE_UDP)
add_network_board_runtime_test(
    test_network_board_runtime_pim730
    JH_TEST_NETWORK_BOARD_PIM730
    DEFINITIONS "${JH_HARDWARE_DEFINITION}" ${JH_BOARD_COMPILE_DEFINITIONS}
    INCLUDES ${JH_BOARD_GENERATED_DIR}
)

# The board and network selection cases of the PIM730 assemblies compile
# against their generated configuration with the definitions a firmware build
# of the assembly gets: pico-pim730 above, and nucleo-pim730 of the library
# device tree (no STM32 board carries a radio).
function(jh_pim730_assembly_arguments OUT)
    set(_arguments "-I${JH_BOARD_GENERATED_DIR}" "-D${JH_HARDWARE_DEFINITION}")
    foreach(_definition IN LISTS JH_BOARD_COMPILE_DEFINITIONS)
        list(APPEND _arguments "-D${_definition}")
    endforeach()
    set(${OUT} "${_arguments}" PARENT_SCOPE)
endfunction()
jh_pim730_assembly_arguments(_jh_pico_pim730_arguments)
set(_jh_nucleo_pim730_dir ${CMAKE_CURRENT_BINARY_DIR}/hardware_config/network_nucleo_pim730)
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/fixtures/device_tree/hal/library/device_tree.json
    ${_jh_nucleo_pim730_dir}/config/device_tree.json COPYONLY)
file(WRITE ${_jh_nucleo_pim730_dir}/config/hal_project_config.h "#pragma once\n")
jh_generate_hardware_config(
    ROOT ${CMAKE_SOURCE_DIR}
    CONFIG_DIR ${_jh_nucleo_pim730_dir}/config
    ASSEMBLY nucleo-pim730
    OUTPUT_DIR ${_jh_nucleo_pim730_dir}/generated
    OUTPUT_ROOT ${CMAKE_BINARY_DIR}
    DEFINES HAL_ENABLE_WIFI HAL_ENABLE_TCP HAL_ENABLE_UDP HAL_ENABLE_BSD_SOCKETS)
jh_pim730_assembly_arguments(_jh_nucleo_pim730_arguments)
jh_add_cyw43_socket_backend_test(test_stm32_socket_backend
    SOURCES
        ${CMAKE_SOURCE_DIR}/src/hal/impl/stm32g474/drivers/stm32g474/stm32g474_cyw43_network_backend.cpp
    INCLUDES
        ${JH_BOARD_GENERATED_DIR}
    DEFINITIONS
        HAL_TARGET_STM32G474=1
        "${JH_HARDWARE_DEFINITION}"
        ${JH_BOARD_COMPILE_DEFINITIONS}
)
set(_jh_pim730_assembly_file
    ${CMAKE_CURRENT_BINARY_DIR}/hardware_config/pim730_assembly_arguments.cmake)
file(WRITE ${_jh_pim730_assembly_file}
    "set(JH_PICO_PIM730_ARGUMENTS [==[${_jh_pico_pim730_arguments}]==])\n"
    "set(JH_NUCLEO_PIM730_ARGUMENTS [==[${_jh_nucleo_pim730_arguments}]==])\n")
foreach(_jh_selection_test IN ITEMS board_selection network_backend_selection)
    add_test(NAME test_${_jh_selection_test}
        COMMAND ${CMAKE_COMMAND}
            -DJH_CXX=${CMAKE_CXX_COMPILER}
            -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
            -DJH_ASSEMBLY_ARGUMENTS=${_jh_pim730_assembly_file}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_${_jh_selection_test}.cmake
    )
endforeach()

add_library(test_hal_http_client_plaintext_compile OBJECT
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/http/hal_http_client.cpp
)
target_include_directories(test_hal_http_client_plaintext_compile PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_hal_http_client_plaintext_compile PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_HTTP_CLIENT=1
)
jh_enable_host_warnings(test_hal_http_client_plaintext_compile ERRORS)

add_executable(test_pubsub_hal_client
    test_pubsub_hal_client.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/mqtt/jh_pubsub_hal_client.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/mqtt/PubSubClient/src/PubSubClient.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_pubsub_hal_client PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_pubsub_hal_client PRIVATE
    HAL_TARGET_RP2040=1
    HAL_NETWORK_BACKEND_CYW43=1
    HAL_CYW43_BUS_PICO_PIO=1
    HAL_CYW43_STACK_LWIP=1
    HAL_CYW43_PROFILE_PICOW=1
    HAL_CYW43_MAX_TRANSACTION_BYTES=2048u
    HAL_ENABLE_MQTT
    HAL_ENABLE_TLS
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_pubsub_hal_client ERRORS)
add_test(NAME test_pubsub_hal_client COMMAND test_pubsub_hal_client)

add_executable(test_wireguard_lwip_port
    test_wireguard_lwip_port.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/jh_lwip_extension.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/wireguard/core/jh_wireguard_client.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_wireguard_lwip_port BEFORE PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_wireguard_lwip_port PRIVATE
    HAL_TARGET_RP2040=1
    HAL_NETWORK_BACKEND_CYW43=1
    HAL_CYW43_BUS_PICO_PIO=1
    HAL_CYW43_STACK_LWIP=1
    HAL_CYW43_PROFILE_PICOW=1
    HAL_CYW43_MAX_TRANSACTION_BYTES=2048u
    HAL_ENABLE_WIREGUARD
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_wireguard_lwip_port ERRORS)
add_test(NAME test_wireguard_lwip_port COMMAND test_wireguard_lwip_port)

# RP2040 SoftwareSerial must stay on the native Pico SDK PIO backend.  This is a
# source-selection contract rather than a host runtime test: the regression it
# guards against is compiling the portable, GPIO-ISR bit-banger for RP2040.
add_test(NAME test_rp2040_swserial_backend
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_rp2040_swserial_backend.cmake
)

add_test(NAME test_cyw43_dependency_boundary
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_cyw43_dependency_boundary.cmake
)

add_test(NAME test_wireguard_dependency_boundary
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_wireguard_dependency_boundary.cmake
)

add_test(NAME test_lwip_dependency_boundary
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_lwip_dependency_boundary.cmake
)

add_test(NAME test_calendar_architecture
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_calendar_architecture.cmake
)

add_test(NAME test_utility_architecture
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_utility_architecture.cmake
)

add_test(NAME test_time_ntp_architecture
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_time_ntp_architecture.cmake
)

add_test(NAME test_rtc_architecture
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_rtc_architecture.cmake
)
add_test(NAME test_power_architecture
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_power_architecture.cmake
)
add_test(NAME test_eeprom_architecture
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_eeprom_architecture.cmake
)
add_test(NAME test_thermocouple_architecture
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_thermocouple_architecture.cmake
)

add_test(NAME test_littlefs_architecture
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_littlefs_architecture.cmake
)

add_test(NAME test_ram_code
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_ram_code.cmake
)

add_test(NAME test_gps_architecture
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/..
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_gps_architecture.cmake
)

add_test(NAME test_security_architecture
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_security_architecture.cmake
)

add_test(NAME test_serial_architecture
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_serial_architecture.cmake
)

add_test(NAME test_build_dir_guard
    COMMAND ${CMAKE_COMMAND}
        -DJH_ROOT=${CMAKE_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_build_dir_guard.cmake
)
# The gate runs CTest in parallel. The guard test configures briefly into
# jh-build-guard-probe/ in the repository root, which the artifact layout
# test reports as a CMake build tree outside .build/.
set_tests_properties(test_build_dir_guard test_build_artifact_layout
    PROPERTIES RESOURCE_LOCK repository_root)

# runalltests.sh is a Bash script; Windows runs the gate through CI jobs.
if(NOT WIN32)
    add_test(NAME test_clean_artifacts
        COMMAND ${CMAKE_COMMAND}
            -DJH_ROOT=${CMAKE_SOURCE_DIR}
            -DJH_TEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_clean_artifacts.cmake
    )
endif()

set(JH_CW43_FIXTURE_SETUP_SCRIPT "" CACHE FILEPATH
    "Optional external CW43 hardware-fixture setup script, set locally via -DJH_CW43_FIXTURE_SETUP_SCRIPT=/path/to/script.sh")
if(NOT "${JH_CW43_FIXTURE_SETUP_SCRIPT}" STREQUAL "" AND
   EXISTS "${JH_CW43_FIXTURE_SETUP_SCRIPT}")
    add_test(NAME test_cw43_fixture_build_identity
        COMMAND ${CMAKE_COMMAND}
            "-DJH_CW43_FIXTURE_SETUP_SCRIPT=${JH_CW43_FIXTURE_SETUP_SCRIPT}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_cw43_fixture_build_identity.cmake
    )
else()
    message(STATUS
        "External CW43 fixture not found; fixture identity test is not registered")
endif()

add_hal_test(test_hal_gpio)
add_hal_test(test_cyw43_config)
add_hal_test(test_rp2040_cyw43_gspi_clock)
add_hal_test(test_cyw43_driver)
add_hal_test(test_cyw43_gspi_transport)
add_hal_test(test_cyw43_lwip)
add_hal_test(test_hal_crc)
add_hal_test(test_hal_can)
# The status-returning CAN API through the facade: queued and synchronous.
add_hal_test(test_hal_can_queued)
jh_enable_host_warnings(test_hal_can_queued ERRORS)
# Without a transmit queue a queueing controller stays synchronous; the facade
# is compiled again with that length ahead of the copy in hal_mock.
add_executable(test_hal_can_without_tx_queue test_hal_can_without_tx_queue.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/can/hal_can.cpp)
target_compile_definitions(test_hal_can_without_tx_queue PRIVATE
    HAL_CAN_TX_QUEUE_LEN=0)
target_link_libraries(test_hal_can_without_tx_queue PRIVATE hal_mock)
add_test(NAME test_hal_can_without_tx_queue COMMAND test_hal_can_without_tx_queue)
jh_enable_host_warnings(test_hal_can_without_tx_queue ERRORS)
# The classic CAN API exactly as the Fiesta modules use it (C and C++).
add_executable(test_can_fiesta_compat test_can_fiesta_compat.cpp
    can_fiesta_usage.c)
target_link_libraries(test_can_fiesta_compat PRIVATE hal_mock)
jh_enable_host_warnings(test_can_fiesta_compat ERRORS)
add_test(NAME test_can_fiesta_compat COMMAND test_can_fiesta_compat)
add_hal_test(test_hal_thermocouple)
add_hal_test(test_hal_critical_section)
add_executable(test_pcf8563_driver
    test_pcf8563_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/rtc/pcf8563/pcf8563.cpp
)
target_link_libraries(test_pcf8563_driver PRIVATE hal_mock)
add_test(NAME test_pcf8563_driver COMMAND test_pcf8563_driver)
add_executable(test_ds3231_driver
    test_ds3231_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/rtc/ds3231/ds3231.cpp
)
target_link_libraries(test_ds3231_driver PRIVATE hal_mock)
add_test(NAME test_ds3231_driver COMMAND test_ds3231_driver)
add_executable(test_jh_rtc_i2c_provider
    test_jh_rtc_i2c_provider.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/rtc/jh_rtc_i2c_provider.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/rtc/pcf8563/pcf8563.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/rtc/ds3231/ds3231.cpp
)
target_link_libraries(test_jh_rtc_i2c_provider PRIVATE hal_mock)
add_test(NAME test_jh_rtc_i2c_provider COMMAND test_jh_rtc_i2c_provider)
add_executable(test_max6675_driver
    test_max6675_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/temperature/max6675/max6675_driver.cpp
)
target_link_libraries(test_max6675_driver PRIVATE hal_mock)
add_test(NAME test_max6675_driver COMMAND test_max6675_driver)
add_executable(test_mcp9600_driver
    test_mcp9600_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/temperature/mcp9600/mcp9600_driver.cpp
)
target_link_libraries(test_mcp9600_driver PRIVATE hal_mock)
add_test(NAME test_mcp9600_driver COMMAND test_mcp9600_driver)
add_executable(test_bh1750_driver
    test_bh1750_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/sensors/bh1750/hal_bh1750.cpp
)
target_link_libraries(test_bh1750_driver PRIVATE hal_mock)
add_test(NAME test_bh1750_driver COMMAND test_bh1750_driver)
add_executable(test_adp5360_driver
    test_adp5360_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/power/adp5360/hal_adp5360.cpp
)
target_compile_definitions(test_adp5360_driver PRIVATE HAL_ENABLE_ADP5360)
target_link_libraries(test_adp5360_driver PRIVATE hal_mock)
add_test(NAME test_adp5360_driver COMMAND test_adp5360_driver)
add_hal_test(test_simple_io_drivers)
add_executable(test_hd44780_driver
    test_hd44780_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/hd44780/hd44780.cpp
)
target_compile_definitions(test_hd44780_driver PRIVATE HAL_ENABLE_HD44780)
target_link_libraries(test_hd44780_driver PRIVATE hal_mock)
add_test(NAME test_hd44780_driver COMMAND test_hd44780_driver)
add_executable(test_hal_hd44780_c_api test_hal_hd44780_c_api.c)
target_link_libraries(test_hal_hd44780_c_api PRIVATE hal_mock)
set_target_properties(test_hal_hd44780_c_api PROPERTIES LINKER_LANGUAGE CXX)
jh_enable_host_warnings(test_hal_hd44780_c_api ERRORS)
add_test(NAME test_hal_hd44780_c_api COMMAND test_hal_hd44780_c_api)

add_executable(test_draw7_segment_c_abi test_draw7_segment_c_abi.c)
target_link_libraries(test_draw7_segment_c_abi PRIVATE hal_mock)
set_target_properties(test_draw7_segment_c_abi PROPERTIES LINKER_LANGUAGE CXX)
jh_enable_host_warnings(test_draw7_segment_c_abi ERRORS)
add_test(NAME test_draw7_segment_c_abi COMMAND test_draw7_segment_c_abi)

add_executable(test_draw7_segment_cpp_legacy test_draw7_segment_cpp_legacy.cpp)
target_link_libraries(test_draw7_segment_cpp_legacy PRIVATE hal_mock)
jh_enable_host_warnings(test_draw7_segment_cpp_legacy ERRORS)
add_test(NAME test_draw7_segment_cpp_legacy COMMAND test_draw7_segment_cpp_legacy)
add_executable(test_tsc2007_driver
    test_tsc2007_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/input/tsc2007/tsc2007.cpp
)
target_compile_definitions(test_tsc2007_driver PRIVATE HAL_ENABLE_TSC2007)
target_link_libraries(test_tsc2007_driver PRIVATE hal_mock)
add_test(NAME test_tsc2007_driver COMMAND test_tsc2007_driver)
add_executable(test_stmpe610_driver
    test_stmpe610_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/input/stmpe610/stmpe610.cpp
)
target_compile_definitions(test_stmpe610_driver PRIVATE HAL_ENABLE_STMPE610)
target_link_libraries(test_stmpe610_driver PRIVATE hal_mock)
add_test(NAME test_stmpe610_driver COMMAND test_stmpe610_driver)
add_executable(test_irsmall_decoder_driver
    test_irsmall_decoder_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/input/irsmall_decoder/irsmall_decoder.cpp
)
target_compile_definitions(test_irsmall_decoder_driver PRIVATE HAL_ENABLE_IRSMALL_DECODER)
target_link_libraries(test_irsmall_decoder_driver PRIVATE hal_mock)
add_test(NAME test_irsmall_decoder_driver COMMAND test_irsmall_decoder_driver)
add_executable(test_ads1x15_driver
    test_ads1x15_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/analog/ads1x15/ads1x15_driver.cpp
)
target_link_libraries(test_ads1x15_driver PRIVATE hal_mock)
add_test(NAME test_ads1x15_driver COMMAND test_ads1x15_driver)
add_hal_test(test_dacless_driver)
add_hal_test(test_hal_dacless)
add_executable(test_hal_internal_headers_c_link
    test_hal_internal_headers_c_link.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/rtc/jh_rtc_i2c_provider.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/rtc/pcf8563/pcf8563.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/rtc/ds3231/ds3231.cpp)
target_link_libraries(test_hal_internal_headers_c_link PRIVATE hal_mock)
set_target_properties(test_hal_internal_headers_c_link PROPERTIES LINKER_LANGUAGE CXX)
jh_enable_host_warnings(test_hal_internal_headers_c_link ERRORS)
add_test(NAME test_hal_internal_headers_c_link COMMAND test_hal_internal_headers_c_link)
add_executable(test_jh_eeprom_provider_c_link test_jh_eeprom_provider_c_link.c)
target_link_libraries(test_jh_eeprom_provider_c_link PRIVATE hal_mock)
set_target_properties(test_jh_eeprom_provider_c_link PROPERTIES LINKER_LANGUAGE CXX)
jh_enable_host_warnings(test_jh_eeprom_provider_c_link ERRORS)
add_test(NAME test_jh_eeprom_provider_c_link COMMAND test_jh_eeprom_provider_c_link)
add_executable(test_hal_dacless_c_link test_hal_dacless_c_link.c)
target_link_libraries(test_hal_dacless_c_link PRIVATE hal_mock)
set_target_properties(test_hal_dacless_c_link PROPERTIES LINKER_LANGUAGE CXX)
jh_enable_host_warnings(test_hal_dacless_c_link ERRORS)
add_test(NAME test_hal_dacless_c_link COMMAND test_hal_dacless_c_link)
add_executable(test_ili9341_driver
    test_ili9341_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/ili9341_driver.cpp
)
target_link_libraries(test_ili9341_driver PRIVATE hal_mock)
add_test(NAME test_ili9341_driver COMMAND test_ili9341_driver)
add_executable(test_st77xx_driver
    test_st77xx_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/st77xx_driver.cpp
)
target_compile_definitions(test_st77xx_driver PRIVATE
    HAL_ENABLE_ST7735
    HAL_ENABLE_ST7789
    HAL_ENABLE_ST7796S
    HAL_ENABLE_GC9A01
)
target_link_libraries(test_st77xx_driver PRIVATE hal_mock)
add_test(NAME test_st77xx_driver COMMAND test_st77xx_driver)
add_executable(test_display_spi_bands
    test_display_spi_bands.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/ili9341_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/st77xx_driver.cpp
)
target_compile_definitions(test_display_spi_bands PRIVATE
    HAL_DISPLAY_SPI_MAX_TRANSFER_BYTES=256u
    HAL_ENABLE_ST7735
    HAL_ENABLE_ST7789
    HAL_ENABLE_ST7796S
    HAL_ENABLE_GC9A01
)
target_link_libraries(test_display_spi_bands PRIVATE hal_mock)
add_test(NAME test_display_spi_bands COMMAND test_display_spi_bands)
add_executable(test_ssd1306_driver
    test_ssd1306_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/ssd1306_driver.cpp
)
target_link_libraries(test_ssd1306_driver PRIVATE hal_mock)
add_test(NAME test_ssd1306_driver COMMAND test_ssd1306_driver)
add_executable(test_rgb_oled_driver
    test_rgb_oled_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/rgb_oled_driver.cpp
)
target_compile_definitions(test_rgb_oled_driver PRIVATE
    HAL_ENABLE_SSD1331
    HAL_ENABLE_SSD135X
)
target_link_libraries(test_rgb_oled_driver PRIVATE hal_mock)
add_test(NAME test_rgb_oled_driver COMMAND test_rgb_oled_driver)
add_executable(test_st7567_driver
    test_st7567_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/st7567_driver.cpp
)
target_compile_definitions(test_st7567_driver PRIVATE HAL_ENABLE_ST7567)
target_link_libraries(test_st7567_driver PRIVATE hal_mock)
add_test(NAME test_st7567_driver COMMAND test_st7567_driver)

add_executable(test_epd_drivers
    test_epd_drivers.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/epd_spi_transport.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/ssd16xx_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/uc81xx_driver.cpp
)
target_compile_definitions(test_epd_drivers PRIVATE
    HAL_ENABLE_SSD16XX
    HAL_ENABLE_UC81XX
)
target_link_libraries(test_epd_drivers PRIVATE hal_mock)
add_test(NAME test_epd_drivers COMMAND test_epd_drivers)

add_executable(test_hal_display_ssd1306_facade
    test_hal_display_ssd1306_facade.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/hal_display.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/hal_display.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/ssd1306_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/jh_gfx.cpp
)
target_include_directories(test_hal_display_ssd1306_facade PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils
)
target_compile_definitions(test_hal_display_ssd1306_facade PRIVATE
    HAL_TARGET_RP2040=1
    HAL_BOARD_PROFILE_RP_PICO=1
    HAL_ENABLE_SSD1306
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_hal_display_ssd1306_facade)
target_link_libraries(test_hal_display_ssd1306_facade PRIVATE
    $<TARGET_FILE:hal_mock>
    Threads::Threads
)
if(UNIX AND NOT APPLE)
    target_link_options(test_hal_display_ssd1306_facade PRIVATE "-Wl,--wrap=malloc")
    target_compile_definitions(test_hal_display_ssd1306_facade PRIVATE JH_TEST_WRAP_MALLOC=1)
endif()
add_dependencies(test_hal_display_ssd1306_facade hal_mock)
add_test(NAME test_hal_display_ssd1306_facade
         COMMAND test_hal_display_ssd1306_facade)

add_executable(test_hal_display_ili9341_facade
    test_hal_display_ili9341_facade.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/hal_display.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/hal_display.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/ili9341_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/jh_gfx.cpp
)
target_include_directories(test_hal_display_ili9341_facade PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils
)
target_compile_definitions(test_hal_display_ili9341_facade PRIVATE
    HAL_TARGET_RP2040=1
    HAL_BOARD_PROFILE_RP_PICO=1
    HAL_ENABLE_ILI9341
    HAL_DISPLAY_ILI9341
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_hal_display_ili9341_facade)
target_link_libraries(test_hal_display_ili9341_facade PRIVATE
    $<TARGET_FILE:hal_mock>
    Threads::Threads
)
add_dependencies(test_hal_display_ili9341_facade hal_mock)
add_test(NAME test_hal_display_ili9341_facade
         COMMAND test_hal_display_ili9341_facade)

add_executable(test_hal_display_rgb_oled_facade
    test_hal_display_rgb_oled_facade.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/hal_display.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/hal_display.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/rgb_oled_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/jh_gfx.cpp
)
target_include_directories(test_hal_display_rgb_oled_facade PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils
)
target_compile_definitions(test_hal_display_rgb_oled_facade PRIVATE
    HAL_TARGET_RP2040=1
    HAL_BOARD_PROFILE_RP_PICO=1
    HAL_ENABLE_SSD1331
    HAL_ENABLE_SSD135X
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_hal_display_rgb_oled_facade)
target_link_libraries(test_hal_display_rgb_oled_facade PRIVATE
    $<TARGET_FILE:hal_mock>
    Threads::Threads
)
add_dependencies(test_hal_display_rgb_oled_facade hal_mock)
add_test(NAME test_hal_display_rgb_oled_facade
         COMMAND test_hal_display_rgb_oled_facade)

add_executable(test_hal_display_st7567_facade
    test_hal_display_st7567_facade.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/hal_display.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/hal_display.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/st7567_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/jh_gfx.cpp
)
target_include_directories(test_hal_display_st7567_facade PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils
)
target_compile_definitions(test_hal_display_st7567_facade PRIVATE
    HAL_TARGET_RP2040=1
    HAL_BOARD_PROFILE_RP_PICO=1
    HAL_ENABLE_ST7567
    HAL_ENABLE_SPI
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_hal_display_st7567_facade)
target_link_libraries(test_hal_display_st7567_facade PRIVATE
    $<TARGET_FILE:hal_mock>
    Threads::Threads
)
add_dependencies(test_hal_display_st7567_facade hal_mock)
add_test(NAME test_hal_display_st7567_facade
         COMMAND test_hal_display_st7567_facade)

add_executable(test_hal_display_epd_facade
    test_hal_display_epd_facade.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/hal_display.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/hal_display.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/epd_spi_transport.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/ssd16xx_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/uc81xx_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/jh_gfx.cpp
)
target_include_directories(test_hal_display_epd_facade PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils
)
target_compile_definitions(test_hal_display_epd_facade PRIVATE
    HAL_TARGET_RP2040=1
    HAL_BOARD_PROFILE_RP_PICO=1
    HAL_ENABLE_SSD16XX
    HAL_ENABLE_UC81XX
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_hal_display_epd_facade)
target_link_libraries(test_hal_display_epd_facade PRIVATE
    $<TARGET_FILE:hal_mock>
    Threads::Threads
)
add_dependencies(test_hal_display_epd_facade hal_mock)
add_test(NAME test_hal_display_epd_facade
         COMMAND test_hal_display_epd_facade)
add_executable(test_jh_gfx_geometry
    test_jh_gfx_geometry.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers/jh_gfx.cpp
)
target_include_directories(test_jh_gfx_geometry BEFORE PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/display/drivers
)
target_link_libraries(test_jh_gfx_geometry PRIVATE hal_mock)
add_test(NAME test_jh_gfx_geometry COMMAND test_jh_gfx_geometry)
add_executable(test_mcp2515_driver
    test_mcp2515_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/can/mcp2515/hal_can_mcp2515.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/can/mcp2515/mcp2515_driver.cpp
)
target_link_libraries(test_mcp2515_driver PRIVATE hal_mock)
add_test(NAME test_mcp2515_driver COMMAND test_mcp2515_driver)
# The MCP251XFD provider and driver against a model of the MCP2518FD.
add_executable(test_mcp251xfd_driver
    test_mcp251xfd_driver.cpp
    fakes/mcp251xfd/mcp251xfd_model.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/can/mcp251xfd/hal_can_mcp251xfd.cpp
)
target_include_directories(test_mcp251xfd_driver PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(test_mcp251xfd_driver PRIVATE hal_mock)
add_test(NAME test_mcp251xfd_driver COMMAND test_mcp251xfd_driver)
jh_enable_host_warnings(test_mcp251xfd_driver ERRORS)
add_executable(test_mfrc522_driver
    test_mfrc522_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/nfc/mfrc522/mfrc522.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/nfc/mfrc522/mfrc522_spi.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/nfc/mfrc522/mfrc522_i2c.cpp
)
target_compile_definitions(test_mfrc522_driver PRIVATE HAL_ENABLE_MFRC522)
target_link_libraries(test_mfrc522_driver PRIVATE hal_mock)
add_test(NAME test_mfrc522_driver COMMAND test_mfrc522_driver)

add_executable(test_hal_mfrc522_c_link test_hal_mfrc522_c_link.c)
target_link_libraries(test_hal_mfrc522_c_link PRIVATE hal_mock)
set_target_properties(test_hal_mfrc522_c_link PROPERTIES LINKER_LANGUAGE CXX)
jh_enable_host_warnings(test_hal_mfrc522_c_link ERRORS)
add_test(NAME test_hal_mfrc522_c_link COMMAND test_hal_mfrc522_c_link)

add_executable(test_pn532_driver
    test_pn532_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/nfc/pn532/pn532.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/nfc/pn532/pn532_spi.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/nfc/pn532/pn532_i2c.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/nfc/pn532/pn532_uart.cpp
)
target_compile_definitions(test_pn532_driver PRIVATE HAL_ENABLE_PN532)
target_link_libraries(test_pn532_driver PRIVATE hal_mock)
add_test(NAME test_pn532_driver COMMAND test_pn532_driver)

add_executable(test_hal_pn532_c_link test_hal_pn532_c_link.c)
target_link_libraries(test_hal_pn532_c_link PRIVATE hal_mock)
set_target_properties(test_hal_pn532_c_link PROPERTIES LINKER_LANGUAGE CXX)
jh_enable_host_warnings(test_hal_pn532_c_link ERRORS)
add_test(NAME test_hal_pn532_c_link COMMAND test_hal_pn532_c_link)
add_executable(test_wireguard_crypto_shared
    test_wireguard_crypto_shared.cpp
)
target_include_directories(test_wireguard_crypto_shared PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/wireguard/core/crypto
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/wireguard/core
)
target_link_libraries(test_wireguard_crypto_shared PRIVATE hal_mock)
add_test(NAME test_wireguard_crypto_shared COMMAND test_wireguard_crypto_shared)
add_executable(test_wireguard_pbuf
    test_wireguard_pbuf.cpp
    fakes/lwip_fake.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_wireguard_pbuf PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_wireguard_pbuf PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_wireguard_pbuf ERRORS)
add_test(NAME test_wireguard_pbuf COMMAND test_wireguard_pbuf)

# The real WireGuard engine on the real lwIP core (NO_SYS, tests/lwip_host):
# where wireguardif_init() keeps the device and what wireguardif_shutdown()
# gives back to lwIP.
set(_jh_lwip_host_src ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/lwip/src)
add_library(lwip_host_core STATIC
    ${_jh_lwip_host_src}/core/def.c
    ${_jh_lwip_host_src}/core/inet_chksum.c
    ${_jh_lwip_host_src}/core/init.c
    ${_jh_lwip_host_src}/core/ip.c
    ${_jh_lwip_host_src}/core/mem.c
    ${_jh_lwip_host_src}/core/memp.c
    ${_jh_lwip_host_src}/core/netif.c
    ${_jh_lwip_host_src}/core/pbuf.c
    ${_jh_lwip_host_src}/core/stats.c
    ${_jh_lwip_host_src}/core/timeouts.c
    ${_jh_lwip_host_src}/core/udp.c
    ${_jh_lwip_host_src}/core/ipv4/ip4.c
    ${_jh_lwip_host_src}/core/ipv4/ip4_addr.c
)
target_include_directories(lwip_host_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/lwip_host
    ${_jh_lwip_host_src}/include
)
add_executable(test_wireguardif_lwip_heap
    test_wireguardif_lwip_heap.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/wireguard/core/wireguardif.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/wireguard/core/wireguard.c
)
target_include_directories(test_wireguardif_lwip_heap BEFORE PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/lwip_host
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/wireguard/core
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_wireguardif_lwip_heap PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_WIREGUARD
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
target_link_libraries(test_wireguardif_lwip_heap PRIVATE lwip_host_core hal_mock)
jh_enable_host_warnings(test_wireguardif_lwip_heap ERRORS)
add_test(NAME test_wireguardif_lwip_heap COMMAND test_wireguardif_lwip_heap)
# Two real engines exchanging captured datagrams: replay, forged cookie,
# short plaintext, rate limit and session reset (GHSA-7grw-r329-8g8c).
add_executable(test_wireguardif_protocol
    test_wireguardif_protocol.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/wireguard/core/wireguardif.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/wireguard/core/wireguard.c
)
target_include_directories(test_wireguardif_protocol BEFORE PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/lwip_host
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/wireguard/core
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_wireguardif_protocol PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_WIREGUARD
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
target_link_libraries(test_wireguardif_protocol PRIVATE lwip_host_core hal_mock)
jh_enable_host_warnings(test_wireguardif_protocol ERRORS)
add_test(NAME test_wireguardif_protocol COMMAND test_wireguardif_protocol)
add_executable(test_ntp_client
    test_ntp_client.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_ntp_client PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_ntp_client PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_ntp_client ERRORS)
add_test(NAME test_ntp_client COMMAND test_ntp_client)
add_executable(test_ota_protocol
    test_ota_protocol.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/network/ota/jh_ota_protocol.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_ota_protocol PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_ota_protocol PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_CRYPTO
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_ota_protocol ERRORS)
target_link_libraries(test_ota_protocol PRIVATE hal_mock)
add_test(NAME test_ota_protocol COMMAND test_ota_protocol)
add_executable(test_ff16_memdisk
    test_ff16_memdisk.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/storage/filesystem/ff16/ff.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_ff16_memdisk PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
    ${JH_MANAGED_FRAMEWORK_INCLUDE_DIRS}
)
target_compile_definitions(test_ff16_memdisk PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_FAT
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_ff16_memdisk ERRORS)
add_test(NAME test_ff16_memdisk COMMAND test_ff16_memdisk)
# The SD SPI adapter on a scripted card model: the test defines hal_spi,
# hal_gpio and hal_millis itself, so it does not link hal_mock.
add_executable(test_hal_sd_spi_diskio
    test_hal_sd_spi_diskio.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/storage/filesystem/ff16/hal_sd_spi_diskio.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_hal_sd_spi_diskio PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
    ${JH_MANAGED_FRAMEWORK_INCLUDE_DIRS}
)
target_link_libraries(test_hal_sd_spi_diskio PRIVATE jb::status)
target_compile_definitions(test_hal_sd_spi_diskio PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_FAT
    HAL_ENABLE_SPI
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_hal_sd_spi_diskio ERRORS)
add_test(NAME test_hal_sd_spi_diskio COMMAND test_hal_sd_spi_diskio)
add_hal_test(test_hal_ds18b20)
add_hal_test(test_hal_dht)
add_hal_test(test_hal_eeprom)
add_hal_test(test_hal_timer)
add_hal_test(test_hal_power)
add_stm32_host_test(test_stm32_hal_timer)
add_stm32_host_test(test_stm32_hal_system)

add_executable(test_stm32_adc_shared
    test_stm32_adc_shared.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/impl/stm32g474/stm32g474_adc_shared.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/impl/stm32g474/hal_sync.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/core/hal_assert.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/core/hal_config.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_stm32_adc_shared PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_stm32_adc_shared PRIVATE
    HAL_TARGET_STM32G474=1
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_stm32_adc_shared ERRORS)
add_test(NAME test_stm32_adc_shared COMMAND test_stm32_adc_shared)

add_executable(test_stm32_rtc_codec
    test_stm32_rtc_codec.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c)
target_include_directories(test_stm32_rtc_codec PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_compile_definitions(test_stm32_rtc_codec PRIVATE
    HAL_TARGET_STM32G474=1
    HAL_ENABLE_INTERNAL_RTC=1
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_stm32_rtc_codec ERRORS)
add_test(NAME test_stm32_rtc_codec COMMAND test_stm32_rtc_codec)

add_executable(test_hal_power_header_c test_hal_power_header_c.c)
target_include_directories(test_hal_power_header_c PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_compile_definitions(test_hal_power_header_c PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_POWER_MANAGEMENT=1)
jh_enable_host_warnings(test_hal_power_header_c ERRORS)
add_test(NAME test_hal_power_header_c COMMAND test_hal_power_header_c)
add_stm32_i2c_slave_host_test(test_stm32_hal_i2c_slave)

foreach(I2C_TEST IN ITEMS test_rp_i2c_slave_snapshot test_rp_i2c_slave_live)
    add_executable(${I2C_TEST}
        test_rp_i2c_slave_snapshot.cpp
        ${CMAKE_SOURCE_DIR}/src/hal/impl/rp2040/hal_i2c_slave.cpp
        ${CMAKE_SOURCE_DIR}/src/hal/core/hal_assert.cpp
        ${CMAKE_SOURCE_DIR}/src/hal/core/hal_config.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
    target_include_directories(${I2C_TEST} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/fakes/rp2040_i2c_sdk
        ${CMAKE_SOURCE_DIR}/src)
    target_compile_definitions(${I2C_TEST} PRIVATE
        HAL_TARGET_RP2040=1 HAL_BOARD_PROFILE_RP_PICO=1 HAL_ENABLE_I2C_SLAVE
        HAL_I2C_SLAVE_REG_MAP_SIZE=64U HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
    jh_enable_host_warnings(${I2C_TEST} ERRORS)
    add_test(NAME ${I2C_TEST} COMMAND ${I2C_TEST})
endforeach()
target_compile_definitions(test_rp_i2c_slave_snapshot PRIVATE
    HAL_ENABLE_I2C_SLAVE_SNAPSHOT)

# hal_gps over SoftwareSerial with a second thread standing in for the other
# core: pause and update never wait for each other.
add_executable(test_gps_transport_handoff
    test_gps_transport_handoff.cpp
    fakes/host_sync/hal_sync_host.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/gps/hal_gps.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/gps/hal_gps_core.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/gps/gps_nmea_parser.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/gps/hal_gps_nmea_utils.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/time/jh_calendar.c
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_gps_transport_handoff PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_gps_transport_handoff PRIVATE
    HAL_TARGET_RP2040=1 HAL_BOARD_PROFILE_RP_PICO=1 HAL_ENABLE_GPS
    HAL_ENABLE_SWSERIAL HAL_GPS_TRANSPORT_SWSERIAL
    HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_gps_transport_handoff ERRORS)
target_link_libraries(test_gps_transport_handoff PRIVATE Threads::Threads)
add_test(NAME test_gps_transport_handoff COMMAND test_gps_transport_handoff)

# RP I2C master clock accessors from two threads standing in for the cores.
add_executable(test_rp_i2c_clock_sync
    test_rp_i2c_clock_sync.cpp
    fakes/host_sync/hal_sync_host.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/rp2040/hal_i2c.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/i2c/hal_i2c.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/core/hal_config.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_rp_i2c_clock_sync PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes/rp2040_i2c_sdk
    ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_rp_i2c_clock_sync PRIVATE
    HAL_TARGET_RP2040=1 HAL_BOARD_PROFILE_RP_PICO=1 HAL_ENABLE_I2C
    HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_rp_i2c_clock_sync ERRORS)
target_link_libraries(test_rp_i2c_clock_sync PRIVATE Threads::Threads)
add_test(NAME test_rp_i2c_clock_sync COMMAND test_rp_i2c_clock_sync)

# Real I2C master errors and legacy results on both addressing widths.
foreach(I2C_BACKEND IN ITEMS rp stm32)
    foreach(I2C_VARIANT IN ITEMS "" _10bit)
        set(I2C_TEST test_${I2C_BACKEND}_i2c_read_status${I2C_VARIANT})
        add_executable(${I2C_TEST}
            test_${I2C_BACKEND}_i2c_read_status.cpp
            fakes/host_sync/hal_sync_host.cpp
            ${CMAKE_SOURCE_DIR}/src/hal/i2c/hal_i2c.cpp
            ${CMAKE_SOURCE_DIR}/src/hal/core/hal_config.cpp
            ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
        target_include_directories(${I2C_TEST} PRIVATE ${CMAKE_SOURCE_DIR}/src)
        target_compile_definitions(${I2C_TEST} PRIVATE
            HAL_ENABLE_I2C HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
        if(I2C_VARIANT)
            target_compile_definitions(${I2C_TEST} PRIVATE HAL_ENABLE_I2C_10BIT)
        endif()
        if(I2C_BACKEND STREQUAL "rp")
            target_sources(${I2C_TEST} PRIVATE
                ${CMAKE_SOURCE_DIR}/src/hal/impl/rp2040/hal_i2c.cpp)
            target_include_directories(${I2C_TEST} PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/fakes/rp2040_i2c_sdk)
            target_compile_definitions(${I2C_TEST} PRIVATE
                HAL_TARGET_RP2040=1 HAL_BOARD_PROFILE_RP_PICO=1)
        else()
            target_sources(${I2C_TEST} PRIVATE
                fakes/stm32g474_regs/jh_stm32g474_host_regs.cpp
                ${CMAKE_SOURCE_DIR}/src/hal/impl/stm32g474/hal_i2c.cpp)
            target_include_directories(${I2C_TEST} PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/fakes/stm32g474_regs)
            target_compile_definitions(${I2C_TEST} PRIVATE
                HAL_TARGET_STM32G474=1 JH_STM32G474_HW=1
                JH_STM32G474_HOST_REGS=1)
        endif()
        jh_enable_host_warnings(${I2C_TEST} ERRORS)
        target_link_libraries(${I2C_TEST} PRIVATE Threads::Threads)
        add_test(NAME ${I2C_TEST} COMMAND ${I2C_TEST})
        if(I2C_BACKEND STREQUAL "stm32")
            # Exercise the real polling budget, including under Valgrind.
            # The 10-bit executable covers both addressing modes on each bus.
            if(I2C_VARIANT)
                set_tests_properties(${I2C_TEST} PROPERTIES TIMEOUT 480)
            else()
                set_tests_properties(${I2C_TEST} PROPERTIES TIMEOUT 240)
            endif()
        else()
            set_tests_properties(${I2C_TEST} PROPERTIES TIMEOUT 20)
        endif()
    endforeach()
endforeach()

# ESP32 I2C target, LEDC, RMT and fault backends against a fake ESP-IDF that
# records driver calls, injects failures and schedules FreeRTOS tasks.
set(_esp32_backend_dir ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/impl/esp32)
add_executable(test_esp32_backend_lifecycle
    test_esp32_backend_lifecycle.cpp
    esp32_headers_c_link_probe.c
    fakes/esp_idf/esp_idf_fake.cpp
    fakes/host_sync/hal_sync_host.cpp
    ${_esp32_backend_dir}/hal_i2c_slave.cpp
    ${_esp32_backend_dir}/hal_pwm.cpp
    ${_esp32_backend_dir}/hal_pwm_freq.cpp
    ${_esp32_backend_dir}/hal_rgb_led.cpp
    ${_esp32_backend_dir}/jh_esp32_fault.cpp
    ${_esp32_backend_dir}/jh_esp32_ledc.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/core/hal_config.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c)
target_include_directories(test_esp32_backend_lifecycle PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes/esp_idf
    ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_compile_definitions(test_esp32_backend_lifecycle PRIVATE
    HAL_TARGET_ESP32_S3=1 HAL_BOARD_PROFILE_WAVESHARE_ESP32_S3_ZERO=1
    HAL_ENABLE_I2C_SLAVE HAL_I2C_SLAVE_REG_MAP_SIZE=16U HAL_ENABLE_PWM_FREQ
    HAL_ENABLE_RGB_LED HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_esp32_backend_lifecycle ERRORS)
target_link_libraries(test_esp32_backend_lifecycle PRIVATE Threads::Threads)
add_test(NAME test_esp32_backend_lifecycle COMMAND test_esp32_backend_lifecycle)

# The ESP32-S3 ADC scan backend on the fake continuous driver: stream
# configuration, block decoding with resynchronisation, and a newest sample
# that stays fresh without anyone taking blocks.
add_executable(test_esp32_adc_scan_backend
    test_esp32_adc_scan_backend.cpp
    adc_scan_notification.c
    fakes/esp_idf/esp_idf_fake.cpp
    fakes/host_sync/hal_sync_host.cpp
    ${_esp32_backend_dir}/hal_adc_scan.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/core/hal_config.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c)
target_include_directories(test_esp32_adc_scan_backend PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes/esp_idf
    ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_compile_definitions(test_esp32_adc_scan_backend PRIVATE
    HAL_TARGET_ESP32_S3=1 HAL_BOARD_PROFILE_WAVESHARE_ESP32_S3_ZERO=1
    HAL_ENABLE_ADC_SCAN HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_esp32_adc_scan_backend ERRORS)
target_link_libraries(test_esp32_adc_scan_backend PRIVATE Threads::Threads)
add_test(NAME test_esp32_adc_scan_backend COMMAND test_esp32_adc_scan_backend)

# The ESP32 network backend on threads of the host, with and without core
# locking in lwIP.
set(_esp_idf_network ${CMAKE_CURRENT_BINARY_DIR}/esp_idf_network)
foreach(_header IN ITEMS esp_event esp_netif esp_netif_net_stack esp_wifi
        esp_wifi_default freertos/FreeRTOS freertos/event_groups freertos/semphr
        freertos/task lwip/netifapi lwip/sockets lwip/tcpip ping/ping_sock)
    file(CONFIGURE OUTPUT ${_esp_idf_network}/${_header}.h
        CONTENT "#include \"esp_idf_network.h\"\n" @ONLY)
endforeach()
foreach(_core_locking IN ITEMS 1 0)
    set(_test test_esp32_network_stack)
    if(NOT _core_locking)
        string(APPEND _test _without_core_locking)
    endif()
    add_executable(${_test}
        test_esp32_network_stack.cpp
        fakes/esp_idf_network/esp_idf_network.cpp
        fakes/host_sync/hal_sync_host.cpp
        fakes/lwip_dns_fake.cpp
        ${_esp32_backend_dir}/esp32_network_backend.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c)
    target_include_directories(${_test} PRIVATE
        ${_esp_idf_network}
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/fakes
        ${CMAKE_CURRENT_SOURCE_DIR}/fakes/esp_idf_network
        ${CMAKE_CURRENT_SOURCE_DIR}/fakes/esp_idf
        ${CMAKE_CURRENT_SOURCE_DIR}/../src)
    target_compile_definitions(${_test} PRIVATE
        HAL_TARGET_ESP32_S3=1 HAL_BOARD_PROFILE_WAVESHARE_ESP32_S3_ZERO=1
        HAL_ENABLE_WIFI LWIP_TCPIP_CORE_LOCKING=${_core_locking}
        HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
    jh_enable_host_warnings(${_test} ERRORS)
    target_link_libraries(${_test} PRIVATE Threads::Threads)
    add_test(NAME ${_test} COMMAND ${_test})
endforeach()
add_stm32_gpio_host_test(test_stm32_hal_gpio)
# PWM pin timing; the second build reserves TIM3 for FDCAN timestamps.
foreach(_jh_pwm_variant IN ITEMS "" _can_tim3)
    set(_jh_pwm_test test_stm32_pwm_clock${_jh_pwm_variant})
    add_executable(${_jh_pwm_test}
        test_stm32_pwm_clock.cpp
        stm32_pwm_c_link_probe.c
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/impl/stm32g474/hal_pwm_stm32g474.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
    )
    target_include_directories(${_jh_pwm_test} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../src
    )
    target_compile_definitions(${_jh_pwm_test} PRIVATE
        HAL_TARGET_STM32G474=1
        HAL_ENABLE_PWM_FREQ
        UNITY_INCLUDE_CONFIG_H
        HAL_ENABLE_UNITY
    )
    if(_jh_pwm_variant)
        target_compile_definitions(${_jh_pwm_test} PRIVATE
            HAL_CAN_STM32G474_TIMESTAMP_TIM3)
    endif()
    jh_enable_host_warnings(${_jh_pwm_test} ERRORS)
    add_test(NAME ${_jh_pwm_test} COMMAND ${_jh_pwm_test})
endforeach()
add_hal_test(test_hal_pwm)
add_hal_test(test_hal_adc)
add_hal_test(test_hal_dac)
add_hal_test(test_hal_dma_pwm_audio)
add_hal_test(test_hal_digipot)
add_hal_test(test_hal_pga2311)
add_hal_test(test_hal_pcnt)
add_hal_test(test_hal_adc_scan)
target_sources(test_hal_adc_scan PRIVATE adc_scan_notification.c)
add_executable(test_adc_scan_metadata test_adc_scan_metadata.c
    ${CMAKE_SOURCE_DIR}/src/hal/analog/hal_adc_scan.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_adc_scan_metadata PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_adc_scan_metadata PRIVATE
    HAL_TARGET_MOCK=1 HAL_ENABLE_ADC_SCAN HAL_ENABLE_UNITY UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_adc_scan_metadata ERRORS)
add_test(NAME test_adc_scan_metadata COMMAND test_adc_scan_metadata)
add_hal_test(test_adc_scan_ring)
add_hal_test(test_hal_pulse_capture)
add_hal_test(test_hal_pulse_capture_lifecycle)
add_hal_test(test_rp_pulse_capture_program)
add_hal_test(test_hal_spi)
add_hal_test(test_hal_spi_device)
add_hal_test(test_hal_lora_radio_lifecycle)
add_hal_test(test_hal_lora_radio)
add_hal_test(test_hal_lora_link)
add_hal_test(test_lora_link_frame)
add_hal_test(test_hal_command_router)
add_hal_test(test_hal_command_wire)
add_hal_test(test_hal_lora_commands)
add_hal_test(test_sx126x_adapter)

add_executable(test_sx127x_adapter
    test_sx127x_adapter.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/radio/sx127x/jh_sx127x_adapter.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/.mock/hal_gpio.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/.mock/hal_spi.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/spi/hal_spi.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/.mock/hal_system.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/.mock/hal_sync.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/core/hal_assert.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/core/hal_config.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_sx127x_adapter PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_sx127x_adapter PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_SX127X=1
    HAL_ENABLE_UNITY=1
    HAL_ENABLE_PWM_FREQ=1
    HAL_ENABLE_MCP2515=1
    HAL_ENABLE_RGB_LED=1
    HAL_ENABLE_WIFI=1
    UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_sx127x_adapter ERRORS)
add_test(NAME test_sx127x_adapter COMMAND test_sx127x_adapter)

add_executable(test_hal_lora_sx127x
    test_hal_lora_sx127x.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/radio/hal_lora_radio.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/radio/jh_lora_modem.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/.mock/hal_lora_radio.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/.mock/hal_system.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/.mock/hal_sync.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/core/jh_handle_pool.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/core/hal_assert.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/core/hal_config.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/system/hal_board.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_hal_lora_sx127x PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_hal_lora_sx127x PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_SX127X=1
    HAL_ENABLE_UNITY=1
    HAL_ENABLE_PWM_FREQ=1
    HAL_ENABLE_MCP2515=1
    HAL_ENABLE_RGB_LED=1
    HAL_ENABLE_WIFI=1
    UNITY_INCLUDE_CONFIG_H)
jh_enable_host_warnings(test_hal_lora_sx127x ERRORS)
add_test(NAME test_hal_lora_sx127x COMMAND test_hal_lora_sx127x)
add_hal_test(test_hal_i2c)
add_hal_test(test_hal_i2c_slave)
add_hal_test(test_i2c_recursive_lock)
add_hal_test(test_hal_rgb_led)
# The board status LED helper, once per description it reads.
foreach(_jh_source BOARD_RGB BOARD_GRB ASSEMBLY)
    add_executable(test_hal_rgb_led_board_status_${_jh_source}
        test_hal_rgb_led_board_status.cpp)
    target_link_libraries(test_hal_rgb_led_board_status_${_jh_source} PRIVATE hal_mock)
    target_compile_definitions(test_hal_rgb_led_board_status_${_jh_source} PRIVATE
        TEST_STATUS_LED_${_jh_source}=1)
    add_test(NAME test_hal_rgb_led_board_status_${_jh_source}
        COMMAND test_hal_rgb_led_board_status_${_jh_source})
endforeach()
add_hal_test(test_hal_serial)
add_hal_test(test_hal_sc_auth)
add_hal_test(test_hal_serial_session)
target_link_libraries(test_hal_serial_session PRIVATE Threads::Threads)
add_hal_test(test_hal_serial_commands)
add_hal_test(test_hal_serial_session_vocabulary)
add_hal_test(test_jh_security_primitives)
add_hal_test(test_hal_status)
add_hal_test(test_hal_usb)
add_hal_test(test_flash_transaction_engine)
add_hal_test(test_hal_swserial)
add_hal_test(test_hal_onewire)
# Real bit-banging driver (JHOneWire) compiled straight in, run against mock GPIO
# so the actual reset/read/write pin sequences are covered (the public hal_onewire
# is faked under MOCK). Guards the onewire_drive_high write-before-mode ordering.
add_executable(test_hal_onewire_driver
    test_hal_onewire_driver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/hal/onewire/onewire_driver.cpp
)
target_link_libraries(test_hal_onewire_driver PRIVATE hal_mock)
add_test(NAME test_hal_onewire_driver COMMAND test_hal_onewire_driver)
add_hal_test(test_hal_uart)
add_hal_test(test_hal_display)
add_hal_test(test_hal_wifi)
add_hal_test(test_hal_ble)
add_hal_test(test_hal_ble_stream)
add_hal_test(test_hal_ble_commands)
add_hal_test(test_hal_bluetooth_classic)
add_hal_test(test_hal_bluetooth_hid_host)
add_hal_test(test_bluetooth_a2dp_sbc)
add_hal_test(test_hal_bluetooth_a2dp_sink)
set(JH_BTSTACK_SBC_FIXTURE_SOURCES
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/src/btstack_util.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/src/classic/btstack_sbc_bluedroid.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/src/classic/btstack_sbc_plc.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/encoder/srce/sbc_analysis.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/encoder/srce/sbc_dct.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/encoder/srce/sbc_dct_coeffs.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/encoder/srce/sbc_enc_bit_alloc_mono.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/encoder/srce/sbc_enc_bit_alloc_ste.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/encoder/srce/sbc_enc_coeffs.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/encoder/srce/sbc_encoder.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/encoder/srce/sbc_packing.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/decoder/srce/alloc.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/decoder/srce/bitalloc.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/decoder/srce/bitalloc-sbc.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/decoder/srce/bitstream-decode.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/decoder/srce/decoder-oina.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/decoder/srce/decoder-private.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/decoder/srce/decoder-sbc.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/decoder/srce/dequant.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/decoder/srce/framing.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/decoder/srce/framing-sbc.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/decoder/srce/oi_codec_version.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/decoder/srce/synthesis-sbc.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/decoder/srce/synthesis-dct8.c
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/decoder/srce/synthesis-8-generated.c)
add_executable(test_bluetooth_a2dp_sbc_fixtures
    test_bluetooth_a2dp_sbc_fixtures.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/bluetooth/jh_bluetooth_a2dp_sbc.c
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c
    ${JH_BTSTACK_SBC_FIXTURE_SOURCES})
target_compile_definitions(test_bluetooth_a2dp_sbc_fixtures PRIVATE
    HAVE_BTSTACK_CONFIG_H=1
    HAL_TARGET_MOCK=1
    HAL_ENABLE_UNITY=1
    HAL_ENABLE_BLUETOOTH_A2DP_SINK=1)
target_include_directories(test_bluetooth_a2dp_sbc_fixtures PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/hal/bluetooth
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/src
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/encoder/include
    ${CMAKE_SOURCE_DIR}/third_party/BTstack/3rd-party/bluedroid/decoder/include)
set_source_files_properties(${JH_BTSTACK_SBC_FIXTURE_SOURCES} PROPERTIES
    COMPILE_OPTIONS "${JH_HOST_THIRD_PARTY_WARNING_OPTIONS}")
jh_enable_host_warnings(test_bluetooth_a2dp_sbc_fixtures ERRORS)
add_test(NAME test_bluetooth_a2dp_sbc_fixtures
    COMMAND test_bluetooth_a2dp_sbc_fixtures)
add_hal_test(test_hal_gamepad)
add_hal_test(test_hal_littlefs)
add_executable(test_jh_littlefs_lfs_provider
    test_jh_littlefs_lfs_provider.cpp
    littlefs_provider_c_link_probe.c
    ${CMAKE_SOURCE_DIR}/src/hal/storage/jh_littlefs_lfs_provider.cpp
    ${JH_LITTLEFS_TEST_SOURCES}
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c)
target_include_directories(test_jh_littlefs_lfs_provider PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${JH_LITTLEFS_TEST_INCLUDE_DIRS})
target_compile_definitions(test_jh_littlefs_lfs_provider PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_LITTLEFS=1
    HAL_ENABLE_UNITY=1
    LFS_NO_ASSERT=1
    UNITY_INCLUDE_CONFIG_H)
if(MSVC)
    set_source_files_properties(${JH_LITTLEFS_TEST_SOURCES}
        PROPERTIES COMPILE_OPTIONS "/w")
else()
    set_source_files_properties(${JH_LITTLEFS_TEST_SOURCES}
        PROPERTIES COMPILE_OPTIONS "-w")
endif()
jh_enable_host_warnings(test_jh_littlefs_lfs_provider ERRORS)
add_test(NAME test_jh_littlefs_lfs_provider
    COMMAND test_jh_littlefs_lfs_provider)
add_hal_test(test_hal_sdlogger)
add_hal_test(test_hal_net)
add_executable(test_hal_config_storage_flags
    test_hal_config_storage_flags.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/unity.c
)
target_include_directories(test_hal_config_storage_flags PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_definitions(test_hal_config_storage_flags PRIVATE
    HAL_TARGET_MOCK=1
    HAL_ENABLE_SDLOGGER
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_hal_config_storage_flags)
add_test(NAME test_hal_config_storage_flags COMMAND test_hal_config_storage_flags)
add_hal_test(test_hal_udp)
add_hal_test(test_hal_tcp)
# The mock with the clock of the host instead of the simulated one.
add_executable(test_hal_tcp_mock_real_time
    test_hal_tcp_mock_real_time.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/core/hal_assert.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/debug/hal_debug_format.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/.mock/hal_net.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/.mock/hal_serial.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/.mock/hal_sync.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/.mock/hal_system.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/.mock/hal_tcp.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/serial/hal_serial.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c
)
target_include_directories(test_hal_tcp_mock_real_time PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_hal_tcp_mock_real_time PRIVATE
    HAL_TARGET_MOCK=1
    HAL_HOST_REAL_TIME
    HAL_ENABLE_TCP
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
jh_enable_host_warnings(test_hal_tcp_mock_real_time ERRORS)
add_test(NAME test_hal_tcp_mock_real_time COMMAND test_hal_tcp_mock_real_time)
add_hal_test(test_hal_http_server)
add_hal_test(test_hal_http_files)
# The same tests with other limits, so that no two of them are equal.
add_executable(test_hal_http_server_limits
    test_hal_http_server.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/network/http/hal_http_server.c
)
target_compile_definitions(test_hal_http_server_limits PRIVATE
    HAL_HTTP_SERVER_MAX_ROUTES=4u
    HAL_HTTP_SERVER_MAX_CLIENTS=3u
    HAL_HTTP_SERVER_REQUEST_BUFFER_SIZE=128u
    HAL_HTTP_SERVER_RESPONSE_BUFFER_SIZE=60u
    HAL_HTTP_SERVER_MAX_REQUEST_HEADERS=5u
    HAL_HTTP_SERVER_MAX_RESPONSE_HEADERS=1u
    HAL_HTTP_SERVER_RESPONSE_HEADER_SIZE=150u
    HAL_HTTP_SERVER_RESPONSE_HEADER_NAME_MAX=12u
    HAL_HTTP_SERVER_RESPONSE_HEADER_VALUE_MAX=70u
    HAL_HTTP_SERVER_DEFAULT_BACKLOG=2u
    HAL_HTTP_SERVER_ROUTE_PATH_MAX=20u
    HAL_HTTP_SERVER_FIRST_BYTE_TIMEOUT_MS=900u
    HAL_HTTP_SERVER_REQUEST_TIMEOUT_MS=3000u
    HAL_HTTP_SERVER_IDLE_TIMEOUT_MS=1200u
    HAL_HTTP_SERVER_RESPONSE_TIMEOUT_MS=2600u
)
add_executable(test_hal_http_files_limits
    test_hal_http_files.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/network/http/hal_http_files.c
)
target_compile_definitions(test_hal_http_files_limits PRIVATE
    HAL_HTTP_FILES_MAX_MOUNTS=3u
    HAL_HTTP_FILES_PATH_MAX=30u
    HAL_HTTP_FILES_ETAG_MAX=31u
    HAL_HTTP_FILES_IO_BUFFER_SIZE=16u
    HAL_HTTP_FILES_DEFAULT_INDEX="start.htm"
)
foreach(_test IN ITEMS test_hal_http_server_limits test_hal_http_files_limits)
    target_link_libraries(${_test} PRIVATE hal_mock)
    add_test(NAME ${_test} COMMAND ${_test})
endforeach()
add_hal_test(test_hal_websocket)
# The host network backend over the build machine's loopback interface.
add_executable(test_hal_host_network
    test_hal_host_network.cpp
    test_hal_host_udp.c
    ${CMAKE_SOURCE_DIR}/src/utils/unity.c
)
target_compile_definitions(test_hal_host_network PRIVATE
    HAL_ENABLE_UNITY
    UNITY_INCLUDE_CONFIG_H
)
target_link_libraries(test_hal_host_network PRIVATE hal_host_network)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # The resolver tests hold getaddrinfo() back, answer test names and refuse
    # a worker thread; the listener test looks at the queue length.
    target_compile_definitions(test_hal_host_network PRIVATE
        JH_TEST_WRAPPED_SYSTEM_CALLS)
    target_link_options(test_hal_host_network PRIVATE
        "-Wl,--wrap=getaddrinfo" "-Wl,--wrap=freeaddrinfo"
        "-Wl,--wrap=jb_thread_start" "-Wl,--wrap=listen")
endif()
jh_enable_host_warnings(test_hal_host_network ERRORS)
add_test(NAME test_hal_host_network COMMAND test_hal_host_network)
set_tests_properties(test_hal_host_network PROPERTIES TIMEOUT 60)
add_hal_test(test_hal_net_console)
add_hal_test(test_hal_net_commands)
add_hal_test(test_hal_notify)
if(WIN32)
    add_platform_disabled_test(test_bsd_sockets
        "POSIX socket facade is pending a Winsock port"
        "posix_socket;windows_disabled")
else()
    add_hal_test(test_bsd_sockets)
endif()
add_hal_test(test_hal_tls)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # The deadline tests give the steps of the TLS engine themselves.
    target_compile_definitions(test_hal_tls PRIVATE JH_TEST_WRAPPED_TLS_ENGINE)
    target_link_options(test_hal_tls PRIVATE
        "-Wl,--wrap=jh_bearssl_engine_poll" "-Wl,--wrap=hal_mutex_lock")
endif()
add_hal_test(test_hal_http_client)
add_hal_test(test_bearssl_provider)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # An optimizing compiler drops a plain memset() before free(), so the test
    # builds the provider that way whatever the build type.
    target_sources(test_bearssl_provider PRIVATE
        ${CMAKE_SOURCE_DIR}/src/hal/network/tls/BearSSL/jh_bearssl_provider.cpp)
    target_compile_options(test_bearssl_provider PRIVATE -O2)
    target_compile_definitions(test_bearssl_provider PRIVATE
        JH_TEST_WRAPPED_FREE)
    target_link_options(test_bearssl_provider PRIVATE "-Wl,--wrap=free")
endif()

add_library(test_tls_without_bsd_compile OBJECT
    fixtures/tls_without_bsd_config_probe.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/network/tls/hal_tls.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/network/tls/BearSSL/jh_bearssl_engine.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/network/tls/BearSSL/jh_bearssl_hal_tcp_io.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/network/tls/BearSSL/jh_bearssl_provider.cpp)
target_compile_definitions(test_tls_without_bsd_compile PRIVATE
    HAL_TARGET_MOCK=1 HAL_ENABLE_TLS)
target_include_directories(test_tls_without_bsd_compile PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/third_party/BearSSL/inc)
jh_enable_host_warnings(test_tls_without_bsd_compile ERRORS)

if(NOT WIN32)
    add_library(test_bsd_without_tls_compile OBJECT
        fixtures/bsd_without_tls_config_probe.cpp
        ${CMAKE_SOURCE_DIR}/src/hal/network/adapters/bsd/hal_bsd_sockets.cpp)
    target_compile_definitions(test_bsd_without_tls_compile PRIVATE
        HAL_TARGET_MOCK=1 HAL_ENABLE_BSD_SOCKETS)
    target_include_directories(test_bsd_without_tls_compile PRIVATE
        ${CMAKE_SOURCE_DIR}/src)
    jh_enable_host_warnings(test_bsd_without_tls_compile ERRORS)
else()
    add_platform_disabled_test(test_bsd_without_tls_compile
        "POSIX socket facade is pending a Winsock port"
        "posix_socket;compile_probe;windows_disabled")
endif()

find_program(JH_OPENSSL_EXECUTABLE openssl)
if(JH_OPENSSL_EXECUTABLE AND NOT WIN32)
    add_executable(test_bearssl_native_client
        test_bearssl_native_client.cpp
        ${CMAKE_SOURCE_DIR}/src/hal/network/tls/BearSSL/jh_bearssl_bsd_io.cpp
        ${CMAKE_SOURCE_DIR}/src/hal/network/tls/BearSSL/jh_bearssl_engine.cpp
        ${CMAKE_SOURCE_DIR}/src/hal/network/tls/BearSSL/jh_bearssl_provider.cpp
        ${CMAKE_SOURCE_DIR}/src/hal/security/jh_secure_random.cpp)
    target_compile_definitions(test_bearssl_native_client PRIVATE
        HAL_ENABLE_TLS HAL_ENABLE_BSD_SOCKETS)
    target_include_directories(test_bearssl_native_client PRIVATE
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_SOURCE_DIR}/third_party/BearSSL/inc)
    target_link_libraries(test_bearssl_native_client PRIVATE jh_bearssl_host)
    add_test(NAME test_bearssl_native_integration
        COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/run_bearssl_native_integration.sh
                $<TARGET_FILE:test_bearssl_native_client>
                ${CMAKE_CURRENT_BINARY_DIR}/bearssl_native_integration)
elseif(WIN32)
    add_platform_disabled_test(test_bearssl_native_integration
        "native integration uses the POSIX socket transport and Bash harness"
        "bearssl;posix_socket;windows_disabled")
else()
    add_platform_disabled_test(test_bearssl_native_integration
        "OpenSSL executable is unavailable"
        "bearssl;dependency_disabled")
endif()
if(WIN32)
    add_platform_disabled_test(test_bsd_sockets_c_compile
        "POSIX socket C facade is pending a Winsock port"
        "posix_socket;windows_disabled")
else()
    add_executable(test_bsd_sockets_c_compile test_bsd_sockets_c_compile.c)
    target_link_libraries(test_bsd_sockets_c_compile PRIVATE hal_mock)
    set_target_properties(test_bsd_sockets_c_compile PROPERTIES
        LINKER_LANGUAGE CXX)
    add_test(NAME test_bsd_sockets_c_compile COMMAND test_bsd_sockets_c_compile)
endif()
add_executable(test_hal_tls_c_compile test_hal_tls_c_compile.c)
target_link_libraries(test_hal_tls_c_compile PRIVATE hal_mock)
set_target_properties(test_hal_tls_c_compile PROPERTIES LINKER_LANGUAGE CXX)
add_test(NAME test_hal_tls_c_compile COMMAND test_hal_tls_c_compile)
add_executable(test_hal_http_client_c_compile test_hal_http_client_c_compile.c)
target_link_libraries(test_hal_http_client_c_compile PRIVATE hal_mock)
set_target_properties(test_hal_http_client_c_compile PROPERTIES
    LINKER_LANGUAGE CXX)
add_test(NAME test_hal_http_client_c_compile
    COMMAND test_hal_http_client_c_compile)
add_executable(test_hal_notify_c_compile test_hal_notify_c_compile.c)
target_link_libraries(test_hal_notify_c_compile PRIVATE hal_mock)
set_target_properties(test_hal_notify_c_compile PROPERTIES LINKER_LANGUAGE CXX)
add_test(NAME test_hal_notify_c_compile COMMAND test_hal_notify_c_compile)
add_hal_test(test_hal_wireguard)
add_hal_test(test_hal_mqtt)
add_hal_test(test_hal_network_status)
add_hal_test(test_hal_modem_at)
add_hal_test(test_hal_simcom_a76xx)
add_hal_test(test_hal_ota)
add_hal_test(test_ota_image)
add_hal_test(test_ota_swap_engine)
add_hal_test(test_hal_time)
add_hal_test(test_at24c256_provider)
add_hal_test(test_hal_rtc)
add_hal_test(test_jh_calendar)
add_hal_test(test_hal_kv)

# Exercise production RP EEPROM/KV over RAM flash, without a device or SDK.
add_library(test_rp_kv_storage_backend OBJECT
    ${CMAKE_SOURCE_DIR}/src/hal/storage/hal_eeprom.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/storage/hal_kv.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/storage/jh_eeprom_flash_provider.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/rp2040/hal_eeprom.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/rp2040/drivers/flash/rp_flash_storage.cpp)
target_include_directories(test_rp_kv_storage_backend PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/rp_flash ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_rp_kv_storage_backend PRIVATE
    HAL_TARGET_RP2040=1 HAL_ENABLE_KV=1
    HAL_BOARD_PROFILE_RP2040_PLUS_4MB=1
    HAL_RP_FLASH_EEPROM_SIZE=32768 PICO_FLASH_SIZE_BYTES=4194304
    JH_RP_FLASH_FAULT_INJECTION=1)
jh_enable_host_warnings(test_rp_kv_storage_backend ERRORS)
add_hal_test(test_rp_kv_storage)
target_sources(test_rp_kv_storage PRIVATE
    $<TARGET_OBJECTS:test_rp_kv_storage_backend>)
target_include_directories(test_rp_kv_storage PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/rp_flash)
target_compile_definitions(test_rp_kv_storage PRIVATE JH_RP_FLASH_FAULT_INJECTION=1)
jh_enable_host_warnings(test_rp_kv_storage ERRORS)

# RP OTA staging over the host flash array: 16 KiB slots after a 16 KiB boot.
set(_rp_ota_storage_layout
    HAL_RP_OTA_PROGRAM_OFFSET=0x4000u HAL_RP_OTA_SLOT_SIZE=0x4000u
    HAL_RP_OTA_STAGING_OFFSET=0x8000u HAL_RP_OTA_PHASE_OFFSET=0xC000u
    HAL_RP_OTA_SCRATCH_OFFSET=0xD000u HAL_RP_OTA_STATE_A_OFFSET=0xE000u
    HAL_RP_OTA_STATE_B_OFFSET=0xF000u)
add_library(test_rp_ota_storage_backend OBJECT
    ${CMAKE_SOURCE_DIR}/src/hal/impl/rp2040/drivers/flash/rp_ota_storage.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/impl/rp2040/drivers/flash/rp_flash_storage.cpp
    ${CMAKE_SOURCE_DIR}/src/hal/network/ota/jh_ota_image.cpp)
target_include_directories(test_rp_ota_storage_backend PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/rp_flash ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_rp_ota_storage_backend PRIVATE
    HAL_TARGET_RP2040=1 HAL_BOARD_PROFILE_RP_PICO_W=1 HAL_ENABLE_OTA=1
    HAL_ENABLE_CRYPTO=1 HAL_ENABLE_CRC=1 PICO_FLASH_SIZE_BYTES=4194304
    ${_rp_ota_storage_layout})
jh_enable_host_warnings(test_rp_ota_storage_backend ERRORS)
add_hal_test(test_rp_ota_storage)
target_sources(test_rp_ota_storage PRIVATE
    $<TARGET_OBJECTS:test_rp_ota_storage_backend>)
target_include_directories(test_rp_ota_storage PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/rp_flash)
target_compile_definitions(test_rp_ota_storage PRIVATE
    ${_rp_ota_storage_layout})
jh_enable_host_warnings(test_rp_ota_storage ERRORS)
add_hal_test(test_hal_external_adc)
add_hal_test(test_hal_gps)
add_hal_test(test_hal_system)
add_hal_test(test_hal_bits)
add_hal_test(test_hal_crypto)
add_executable(test_jpeg
    test_jpeg.cpp
)
target_link_libraries(test_jpeg PRIVATE hal_mock)
add_test(NAME test_jpeg COMMAND test_jpeg)
add_executable(test_lodepng
    test_lodepng.cpp
)
target_link_libraries(test_lodepng PRIVATE hal_mock)
add_test(NAME test_lodepng COMMAND test_lodepng)
add_hal_test(test_SmartTimers)
add_hal_test(test_hal_soft_timer)
add_hal_test(test_pidController)
target_sources(test_pidController PRIVATE
    ${CMAKE_SOURCE_DIR}/src/hal/control/hal_pid_controller.cpp)

if(TARGET hal_freertos_posix)
    add_hal_freertos_posix_test(test_freertos_posix_runtime)
    add_hal_freertos_posix_test(test_lora_freertos_posix)
elseif(WIN32)
    add_platform_disabled_test(test_freertos_posix_runtime
        "upstream FreeRTOS GCC/Posix host port is unavailable on Windows"
        "freertos_posix;windows_disabled")
    add_platform_disabled_test(test_lora_freertos_posix
        "upstream FreeRTOS GCC/Posix host port is unavailable on Windows"
        "freertos_posix;windows_disabled")
endif()

# test_multicoreWatchdog: compiles multicoreWatchdog.cpp directly to validate
# watchdog behavior on host.
add_executable(test_multicoreWatchdog
    test_multicoreWatchdog.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/utils/multicoreWatchdog.cpp
)
target_link_libraries(test_multicoreWatchdog PRIVATE hal_mock)
add_test(NAME test_multicoreWatchdog COMMAND test_multicoreWatchdog)

# Exercise the parser API directly while linking its shared implementation
# through hal_mock.
add_executable(test_gps_nmea_parser
    test_gps_nmea_parser.cpp
)
target_link_libraries(test_gps_nmea_parser PRIVATE hal_mock)
add_test(NAME test_gps_nmea_parser COMMAND test_gps_nmea_parser)

# Compatibility names are linked through their thematic HAL modules.
add_executable(test_tools
    test_tools.cpp
)
target_link_libraries(test_tools PRIVATE hal_mock)
add_test(NAME test_tools COMMAND test_tools)

if(JH_ENABLE_FUZZING)
    add_hal_fuzzer(fuzz_websocket_adapter)
endif()

# Every executable of this directory tree gets the memory ceiling of
# cmake/jh_test_memory_limit.cmake; test_memory_limit shows that it stops a
# program that allocates without an end.
jh_test_memory_limit_active(_jh_test_memory_limited)
if(_jh_test_memory_limited)
    add_executable(test_memory_limit test_memory_limit.c)
    target_compile_definitions(test_memory_limit PRIVATE
        "JH_TEST_MEMORY_LIMIT_MB=${JH_TEST_MEMORY_LIMIT_MB}")
    jh_enable_host_warnings(test_memory_limit ERRORS)
    add_test(NAME test_memory_limit COMMAND test_memory_limit)
    set_tests_properties(test_memory_limit PROPERTIES TIMEOUT 120)
endif()
jh_limit_test_memory_in_directory("${CMAKE_CURRENT_SOURCE_DIR}")

# Memcheck direct native executables. Interpreter and script-mode tests exercise
# their respective host tools, while cross-compiled firmware cannot run under
# the host Valgrind process.
get_property(_jh_registered_tests DIRECTORY PROPERTY TESTS)
get_property(_jh_native_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(_jh_test IN LISTS _jh_registered_tests)
    if(_jh_test IN_LIST _jh_native_targets)
        set_property(TEST "${_jh_test}" APPEND PROPERTY LABELS memcheck)
    endif()
endforeach()
