cmake_minimum_required(VERSION 3.22)
include("${CMAKE_CURRENT_LIST_DIR}/esp_phase_helpers.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/source_assertions.cmake")

file(READ "${root}/boards/targets/esp32s3.json" target)
file(READ "${root}/boards/profiles/waveshare-esp32-s3-zero.json" board)
foreach(descriptor IN ITEMS target board)
    string(JSON state GET "${${descriptor}}" status)
    if(NOT state STREQUAL "supported")
        message(FATAL_ERROR "ESP32-S3 ${descriptor} is ${state}")
    endif()
endforeach()

# Keep an independent list so the public feature boundary cannot silently move.
set(expected
    HAL_ENABLE_A7670
    HAL_ENABLE_ADC_SCAN
    HAL_ENABLE_ADP5360
    HAL_ENABLE_APP_TASK1
    HAL_ENABLE_BH1750
    HAL_ENABLE_BLE
    HAL_ENABLE_BSD_SOCKETS
    HAL_ENABLE_CAN
    HAL_ENABLE_CELLULAR_MODEM
    HAL_ENABLE_CJSON
    HAL_ENABLE_COMMAND_ROUTER
    HAL_ENABLE_CRC
    HAL_ENABLE_CRYPTO
    HAL_ENABLE_DACLESS
    HAL_ENABLE_DHT
    HAL_ENABLE_DIGIPOT
    HAL_ENABLE_DISPLAY
    HAL_ENABLE_DMA_PWM_AUDIO
    HAL_ENABLE_DS18B20
    HAL_ENABLE_DS3231
    HAL_ENABLE_EXTERNAL_ADC
    HAL_ENABLE_FAT
    HAL_ENABLE_FREERTOS
    HAL_ENABLE_GC9A01
    HAL_ENABLE_GPS
    HAL_ENABLE_HC595
    HAL_ENABLE_HD44780
    HAL_ENABLE_HTTP_CLIENT
    HAL_ENABLE_HTTP_FILES
    HAL_ENABLE_HTTP_SERVER
    HAL_ENABLE_I2C
    HAL_ENABLE_I2C_10BIT
    HAL_ENABLE_I2C_SLAVE
    HAL_ENABLE_I2C_SLAVE_SNAPSHOT
    HAL_ENABLE_ILI9341
    HAL_ENABLE_IRSMALL_DECODER
    HAL_ENABLE_JPEG
    HAL_ENABLE_JPEG_AS_BASE64
    HAL_ENABLE_MAX5395
    HAL_ENABLE_MAX6675
    HAL_ENABLE_MCP23017
    HAL_ENABLE_MCP2515
    HAL_ENABLE_MCP251XFD
    HAL_ENABLE_MCP3221
    HAL_ENABLE_MCP401X
    HAL_ENABLE_MCP4725
    HAL_ENABLE_MCP9600
    HAL_ENABLE_MFRC522
    HAL_ENABLE_MQTT
    HAL_ENABLE_NETWORK_CORE
    HAL_ENABLE_NET_COMMANDS
    HAL_ENABLE_NET_CONSOLE
    HAL_ENABLE_NOTIFY
    HAL_ENABLE_NOTIFY_TELEGRAM
    HAL_ENABLE_ONEWIRE
    HAL_ENABLE_OTA
    HAL_ENABLE_PCA9654E
    HAL_ENABLE_PCF8563
    HAL_ENABLE_PCF8574
    HAL_ENABLE_PCNT
    HAL_ENABLE_PGA2311
    HAL_ENABLE_PN532
    HAL_ENABLE_PNG
    HAL_ENABLE_PNG_AS_BASE64
    HAL_ENABLE_PULSE_CAPTURE
    HAL_ENABLE_PWM_FREQ
    HAL_ENABLE_RGB_LED
    HAL_ENABLE_RTC
    HAL_ENABLE_SERIAL_COMMANDS
    HAL_ENABLE_SPI
    HAL_ENABLE_SSD1306
    HAL_ENABLE_SSD1331
    HAL_ENABLE_SSD135X
    HAL_ENABLE_SSD16XX
    HAL_ENABLE_ST7567
    HAL_ENABLE_ST7735
    HAL_ENABLE_ST7789
    HAL_ENABLE_ST7796S
    HAL_ENABLE_STACK_GUARD
    HAL_ENABLE_STMPE610
    HAL_ENABLE_SWSERIAL
    HAL_ENABLE_TCP
    HAL_ENABLE_TFT
    HAL_ENABLE_THERMOCOUPLE
    HAL_ENABLE_TIME
    HAL_ENABLE_TLS
    HAL_ENABLE_TSC2007
    HAL_ENABLE_UART
    HAL_ENABLE_UC81XX
    HAL_ENABLE_UDP
    HAL_ENABLE_WEBSOCKET
    HAL_ENABLE_WIFI
    HAL_ENABLE_WIREGUARD
)
set(stdout "${target}")
json_strings(features supportedFeatures)
if(NOT features STREQUAL expected)
    message(FATAL_ERROR "The ESP32-S3 feature boundary changed: ${features}")
endif()

# The host build (and RUNNER_TEMP on Windows) can live outside the checkout.
# The board generator accepts only output below the checkout's .build.
string(SHA256 work_id "${JH_WORK}")
string(SUBSTRING "${work_id}" 0 16 work_id)
set(generated "${root}/.build/tests/esp-phase2-${work_id}")
invoke(0 board config --root "${root}" --target esp32s3 --board waveshare-esp32-s3-zero
    --feature HAL_ENABLE_APP_TASK1 --feature HAL_ENABLE_I2C --feature HAL_ENABLE_SPI
    --feature HAL_ENABLE_UART --output-dir "${generated}")
file(READ "${generated}/jh_board_config.h" config)
file(REMOVE_RECURSE "${generated}")
function(check_mask name expected)
    contains("${config}" "#define ${name} UINT64_C(${expected})" "${name}")
endfunction()
check_mask(HAL_TARGET_GPIO_VALID_MASK 0x0001fffffc3fffff)
check_mask(HAL_TARGET_GPIO_INPUT_ONLY_MASK 0x0000400000000000)
check_mask(HAL_TARGET_GPIO_ADC_MASK 0x00000000001ffffe)
check_mask(HAL_BOARD_GPIO_EXPOSED_MASK 0x000027c00007fffe)
check_mask(HAL_BOARD_GPIO_HARD_RESERVED_MASK 0x0000003e00180000)
check_mask(HAL_BOARD_GPIO_SOFT_RESERVED_MASK 0x0000000000200001)

# The destructive link probe is inspected as source only.
file(READ "${root}/tests/fixtures/esp32s3_phase3/link_probe.cpp" link_probe)
require_fragments(link_probe "volatile bool s_run_link_probe;" "if (!s_run_link_probe)"
    "(void)hal_enter_bootloader();")
