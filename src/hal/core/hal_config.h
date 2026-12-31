#pragma once

/**
 * @file hal_config.h
 * @brief Compile-time configuration facade for JaszczurHAL.
 *
 * This file contains:
 *  1. Application-level feature toggles (formerly libConfig.h).
 *  2. Static-pool size defaults - override with project-level -D flags.
 *  3. Compatibility includes for runtime configuration, assertions and
 *     portable source helpers.
 *
 * Include this from any source that needs library configuration.
 */

#include "hal/core/hal_compiler.h" /* compiler attributes and builtins */
#include "hal/core/hal_target.h"   /* exact backend/target selection */
#include "hal/serial/hal_uart_config.h"
#include <stdint.h>

#if defined(HAL_ENABLE_STACK_PROTECTOR) && !HAL_COMPILER_IS_GNU_LIKE
#error                                                                         \
    "JaszczurHAL: HAL_ENABLE_STACK_PROTECTOR requires GCC or Clang-compatible stack-protector support."
#endif

/* ── Application feature toggles ─────────────────────────────────────── */
/* These were previously in libConfig.h.  Override with -D flags or edit
   directly as needed for your project.                                  */

#ifndef SUPPORT_TRANSACTIONS
#define SUPPORT_TRANSACTIONS
#endif

/* Supported EEPROM types */
#define EEPROM_TYPE_AT24C256 1
#define EEPROM_TYPE_RASPBERRY 2
#define EEPROM_TYPE_STM32_FLASH 3
#define EEPROM_TYPE_FLASH 4

#ifndef HAL_EEPROM_TYPE
#if HAL_TARGET_IS_STM32G474
#define HAL_EEPROM_TYPE EEPROM_TYPE_STM32_FLASH
#else
#define HAL_EEPROM_TYPE EEPROM_TYPE_AT24C256
#endif
#endif

#if HAL_EEPROM_TYPE == EEPROM_TYPE_AT24C256
#define AT24C256
#endif

#ifndef EEPROM_I2C_ADDRESS
#define EEPROM_I2C_ADDRESS 0x50
#endif

#ifndef HAL_AT24C256_PAGE_SIZE
#define HAL_AT24C256_PAGE_SIZE 64u
#endif

#ifndef HAL_AT24C256_WRITE_TIMEOUT_US
#define HAL_AT24C256_WRITE_TIMEOUT_US 20000u
#endif

#ifndef HAL_AT24C256_ACK_POLL_US
#define HAL_AT24C256_ACK_POLL_US 100u
#endif

/** @brief RP I2C controller timeout per read/write phase, in microseconds
 * (1..1000000). Override in hal_project_config.h; a combined write/read has two
 * phases. */
#ifndef HAL_RP_I2C_TIMEOUT_US
#define HAL_RP_I2C_TIMEOUT_US 100000u
#endif
#if HAL_RP_I2C_TIMEOUT_US < 1u || HAL_RP_I2C_TIMEOUT_US > 1000000u
#error "HAL_RP_I2C_TIMEOUT_US must be in 1..1000000"
#endif

/** @brief Largest pixel transfer, in bytes, that an ILI9341 or ST77xx/GC9A01
 * rectangle fill or bitmap sends before releasing the shared SPI bus; 0 sends
 * the whole area in one transaction. A nonzero limit splits the area into
 * bands of whole rows, splitting wide rows to respect the byte limit. Override
 * in hal_project_config.h; valid values are 0 and 64..1048576. */
#ifndef HAL_DISPLAY_SPI_MAX_TRANSFER_BYTES
#define HAL_DISPLAY_SPI_MAX_TRANSFER_BYTES 0u
#endif
#if HAL_DISPLAY_SPI_MAX_TRANSFER_BYTES != 0u &&                                \
    (HAL_DISPLAY_SPI_MAX_TRANSFER_BYTES < 64u ||                               \
     HAL_DISPLAY_SPI_MAX_TRANSFER_BYTES > 1048576u)
#error "HAL_DISPLAY_SPI_MAX_TRANSFER_BYTES must be 0 or in range 64..1048576"
#endif

#ifndef HAL_STM32_FLASH_PAGE_SIZE
#define HAL_STM32_FLASH_PAGE_SIZE 2048u
#endif

#ifndef HAL_STM32_FLASH_EEPROM_SIZE
#define HAL_STM32_FLASH_EEPROM_SIZE 4096u
#endif

#ifndef HAL_STM32_FLASH_LITTLEFS_SIZE
#define HAL_STM32_FLASH_LITTLEFS_SIZE 0u
#endif

#ifndef HAL_RP_FLASH_EEPROM_SIZE
#define HAL_RP_FLASH_EEPROM_SIZE 4096u
#endif

#ifndef HAL_RP_FLASH_LITTLEFS_SIZE
#define HAL_RP_FLASH_LITTLEFS_SIZE 0u
#endif

#ifndef HAL_RP_FLASH_TRANSACTION_TIMEOUT_MS
#define HAL_RP_FLASH_TRANSACTION_TIMEOUT_MS 10000u
#endif

#ifndef HAL_KV_MAX_BANK_SIZE
#if HAL_TARGET_IS_RP
#define HAL_KV_MAX_BANK_SIZE (HAL_RP_FLASH_EEPROM_SIZE / 2u)
#elif HAL_TARGET_IS_STM32G474
#define HAL_KV_MAX_BANK_SIZE (HAL_STM32_FLASH_EEPROM_SIZE / 2u)
#else
#define HAL_KV_MAX_BANK_SIZE 4096u
#endif
#endif

#ifndef HAL_KV_PUBLISH_SIZE
#define HAL_KV_PUBLISH_SIZE 256u
#endif

/* Distinct keys the key-value store indexes at once. The index is a static
 * table; a set() beyond it returns HAL_ENOMEM. Size it from the project's key
 * budget (hal_kv_stats_t.key_capacity reports the built-in value). */
#ifndef HAL_KV_MAX_KEYS
#define HAL_KV_MAX_KEYS 32u
#endif

#ifndef HAL_RP_OTA_BOOT_SIZE
#define HAL_RP_OTA_BOOT_SIZE 0u
#endif

#ifndef HAL_RP_OTA_PROGRAM_OFFSET
#define HAL_RP_OTA_PROGRAM_OFFSET 0u
#endif

#ifndef HAL_RP_OTA_SLOT_SIZE
#define HAL_RP_OTA_SLOT_SIZE 0u
#endif

#ifndef HAL_RP_OTA_STAGING_OFFSET
#define HAL_RP_OTA_STAGING_OFFSET 0u
#endif

#ifndef HAL_RP_OTA_PHASE_OFFSET
#define HAL_RP_OTA_PHASE_OFFSET 0u
#endif

#ifndef HAL_RP_OTA_SCRATCH_OFFSET
#define HAL_RP_OTA_SCRATCH_OFFSET 0u
#endif

#ifndef HAL_RP_OTA_STATE_A_OFFSET
#define HAL_RP_OTA_STATE_A_OFFSET 0u
#endif

#ifndef HAL_RP_OTA_STATE_B_OFFSET
#define HAL_RP_OTA_STATE_B_OFFSET 0u
#endif

#ifndef HAL_RP_OTA_MAX_BOOT_ATTEMPTS
#define HAL_RP_OTA_MAX_BOOT_ATTEMPTS 3u
#endif

/* Uncomment (or define via -D) to enable optional features:
 *   #define RESET_EEPROM
 *   #define PICO_W     // board/core define; HAL WiFi uses HAL_ENABLE_WIFI
 *   #define HAL_ENABLE_FREERTOS
 */

#include "hal/system/hal_board.h" /* physical board profile and runtime capabilities */
#define JH_HAL_FEATURE_VERBOSE_REPORT_DEFERRED 1
#include "hal/generated/jh_hal_features.h" /* generated feature closure */
#undef JH_HAL_FEATURE_VERBOSE_REPORT_DEFERRED

#if defined(HAL_ENABLE_BLE)
#if !HAL_BOARD_HAS_BLUETOOTH_LE_CONTROLLER
#error "HAL_ENABLE_BLE requires a board profile with a Bluetooth LE controller"
#endif
#if !(HAL_TARGET_IS_RP2040 || HAL_TARGET_IS_RP2350_ARM ||                      \
      HAL_TARGET_IS_STM32G474 || HAL_TARGET_IS_ESP32_S3 || HAL_TARGET_IS_MOCK)
#error                                                                         \
    "HAL_ENABLE_BLE is supported on RP2040, RP2350 ARM, STM32G474, ESP32-S3, and mock"
#endif
#endif

#if defined(HAL_ENABLE_BLE_STREAM) && HAL_TARGET_IS_ESP32_S3
#error "HAL_ENABLE_BLE_STREAM is not supported by the ESP32-S3 NimBLE backend"
#endif

#if defined(HAL_ENABLE_BLUETOOTH_CLASSIC)
#if !HAL_BOARD_HAS_BLUETOOTH_CLASSIC_CONTROLLER
#error                                                                         \
    "HAL_ENABLE_BLUETOOTH_CLASSIC requires a board profile with a Bluetooth Classic controller"
#endif
#if !(HAL_TARGET_IS_RP2040 || HAL_TARGET_IS_RP2350_ARM ||                      \
      HAL_TARGET_IS_STM32G474 || HAL_TARGET_IS_ESP32 || HAL_TARGET_IS_MOCK)
#error                                                                         \
    "HAL_ENABLE_BLUETOOTH_CLASSIC is supported on RP2040, RP2350 ARM, STM32G474, ESP32, and mock"
#endif
#endif

#if defined(HAL_ENABLE_BLUETOOTH_A2DP_SINK) &&                                 \
    !(HAL_TARGET_IS_RP2040 || HAL_TARGET_IS_RP2350_ARM || HAL_TARGET_IS_MOCK)
#error                                                                         \
    "HAL_ENABLE_BLUETOOTH_A2DP_SINK is supported on RP2040, RP2350 ARM, and mock"
#endif

#if defined(HAL_ENABLE_BLUETOOTH_AVRCP_TARGET) &&                              \
    !(HAL_TARGET_IS_RP2040 || HAL_TARGET_IS_RP2350_ARM || HAL_TARGET_IS_MOCK)
#error                                                                         \
    "HAL_ENABLE_BLUETOOTH_AVRCP_TARGET is supported on RP2040, RP2350 ARM, and mock"
#endif

/* -- Network backend transport configuration --------------------------- */
#if defined(HAL_CYW43_BUS_PICO_PIO) && defined(HAL_CYW43_BUS_STM32_GSPI)
#error "JaszczurHAL CYW43 requires exactly one transport"
#endif
#if defined(HAL_CYW43_BUS_STM32_GSPI) && !HAL_TARGET_IS_STM32G474
#error "HAL_CYW43_BUS_STM32_GSPI requires HAL_TARGET_STM32G474"
#endif
#if defined(HAL_CYW43_STACK_LWIP) && !defined(HAL_CYW43_BUS_PICO_PIO) &&       \
    !defined(HAL_CYW43_BUS_STM32_GSPI)
#error "HAL_CYW43_STACK_LWIP requires a JaszczurHAL CYW43 bus"
#endif
#if defined(HAL_NETWORK_BACKEND_CYW43)
#if HAL_TARGET_IS_STM32G474 && !HAL_BOARD_HAS_CYW43
#error                                                                         \
    "HAL_NETWORK_BACKEND_CYW43 on STM32G474 requires a board profile with CYW43"
#endif

#if (defined(HAL_CYW43_BUS_PICO_PIO) + defined(HAL_CYW43_BUS_STM32_GSPI)) != 1
#error                                                                         \
    "HAL_NETWORK_BACKEND_CYW43 requires exactly one HAL_CYW43_BUS_* transport"
#endif
#if HAL_TARGET_IS_RP
#if !defined(HAL_CYW43_BUS_PICO_PIO)
#error "HAL_NETWORK_BACKEND_CYW43 on RP targets requires HAL_CYW43_BUS_PICO_PIO"
#endif
#if !defined(HAL_CYW43_STACK_LWIP)
#error "HAL_NETWORK_BACKEND_CYW43 on RP targets requires HAL_CYW43_STACK_LWIP"
#endif
#elif HAL_TARGET_IS_STM32G474
#if !defined(HAL_CYW43_BUS_STM32_GSPI)
#error                                                                         \
    "HAL_NETWORK_BACKEND_CYW43 on STM32G474 requires HAL_CYW43_BUS_STM32_GSPI"
#endif
#if !defined(HAL_CYW43_STACK_LWIP)
#error "HAL_NETWORK_BACKEND_CYW43 on STM32G474 requires HAL_CYW43_STACK_LWIP"
#endif
#else
#error "HAL_NETWORK_BACKEND_CYW43 is unsupported on the selected target"
#endif
#endif

#if defined(HAL_CYW43_PROFILE_PICOW)
#ifndef HAL_CYW43_PIN_WL_ON
#define HAL_CYW43_PIN_WL_ON 23u
#endif
#ifndef HAL_CYW43_PIN_CHIP_SELECT
#define HAL_CYW43_PIN_CHIP_SELECT 25u
#endif
#ifndef HAL_CYW43_PIN_DATA
#define HAL_CYW43_PIN_DATA 24u
#endif
#ifndef HAL_CYW43_PIN_CLOCK
#define HAL_CYW43_PIN_CLOCK 29u
#endif
/* Keep the validated gSPI rate independent of RP2040/RP2350 clk_sys. */
#ifndef HAL_CYW43_GSPI_TARGET_HZ
#define HAL_CYW43_GSPI_TARGET_HZ 31250000u
#endif
#endif

#if defined(HAL_CYW43_PIO_CLOCK_DIV_INT) !=                                    \
    defined(HAL_CYW43_PIO_CLOCK_DIV_FRAC8)
#error                                                                         \
    "HAL_CYW43_PIO_CLOCK_DIV_INT and HAL_CYW43_PIO_CLOCK_DIV_FRAC8 must be set together"
#endif

#if defined(HAL_CYW43_PIO_CLOCK_DIV_OVERRIDE_X256) &&                          \
    defined(HAL_CYW43_PIO_CLOCK_DIV_INT)
#error                                                                         \
    "Select either HAL_CYW43_PIO_CLOCK_DIV_OVERRIDE_X256 or the legacy INT/FRAC8 pair"
#endif

#if defined(HAL_CYW43_PIO_CLOCK_DIV_INT)
#define HAL_CYW43_PIO_CLOCK_DIV_OVERRIDE_X256                                  \
  ((HAL_CYW43_PIO_CLOCK_DIV_INT) * 256u + (HAL_CYW43_PIO_CLOCK_DIV_FRAC8))
#elif !defined(HAL_CYW43_PIO_CLOCK_DIV_OVERRIDE_X256)
#define HAL_CYW43_PIO_CLOCK_DIV_OVERRIDE_X256 0u
#endif

#if defined(HAL_NETWORK_BACKEND_CYW43) && HAL_TARGET_IS_RP &&                  \
    HAL_BOARD_HAS_CYW43 &&                                                     \
    (!defined(HAL_CYW43_PIN_WL_ON) || !defined(HAL_CYW43_PIN_CHIP_SELECT) ||   \
     !defined(HAL_CYW43_PIN_DATA) || !defined(HAL_CYW43_PIN_CLOCK) ||          \
     !defined(HAL_CYW43_GSPI_TARGET_HZ) ||                                     \
     !defined(HAL_CYW43_PIO_CLOCK_DIV_OVERRIDE_X256) ||                        \
     !defined(HAL_CYW43_MAX_TRANSACTION_BYTES))
#error                                                                         \
    "HAL_NETWORK_BACKEND_CYW43 requires a complete CYW43 board pin/clock profile"
#endif

#if defined(HAL_NETWORK_BACKEND_CYW43) && HAL_TARGET_IS_STM32G474 &&           \
    (!defined(HAL_CYW43_PIN_WL_ON) || !defined(HAL_CYW43_PIN_CHIP_SELECT) ||   \
     !defined(HAL_CYW43_PIN_DATA) || !defined(HAL_CYW43_PIN_CLOCK) ||          \
     !defined(HAL_CYW43_MAX_TRANSACTION_BYTES))
#error                                                                         \
    "HAL_NETWORK_BACKEND_CYW43 on STM32G474 requires a complete CYW43 gSPI profile"
#endif

#ifndef HAL_CYW43_COUNTRY_CODE
#define HAL_CYW43_COUNTRY_CODE CYW43_COUNTRY_WORLDWIDE
#endif

/* -- Application entry opt-ins ----------------------------------------- */
/* HAL_ENABLE_APP_TASK1 controls the optional app_task1 dispatch path when
   HAL_PROVIDE_APP_ENTRY is enabled. On the RP family this starts the core-1
   path through Pico SDK multicore startup, so it is intentionally explicit. */

/* -- FreeRTOS opt-in ---------------------------------------------------- */
/* HAL_ENABLE_FREERTOS is a configuration flag for native FreeRTOS support.
   It does not add a public hal_rtos_* wrapper. Applications use the native
   FreeRTOS headers/API directly, while HAL internals select RTOS-safe paths
   where each target has implemented them.

   Current target status:
     - RP targets link the pinned local FreeRTOS-Kernel and the matching
       RP2040/RP2350 SMP port. HAL owns scheduler startup,
       app_task0 runs on core 0, and optional app_task1 runs on core 1.
     - STM32G474 must have the local FreeRTOS-Kernel include path configured.
       STM32 CMake builds compile the Cortex-M4F port, heap_4, and kernel
       source list when FreeRTOS mode is enabled. hal_mutex_*,
       hal_delay_ms(), and hal_idle() are FreeRTOS-aware; hard
       hal_critical_section_* still masks interrupts for timing-sensitive
       code. With HAL_PROVIDE_APP_ENTRY, app_task0() and optional app_task1()
       are created as FreeRTOS tasks before vTaskStartScheduler().
   HAL-provided native FreeRTOS entry defaults:
     - HAL_FREERTOS_TASK0_STACK, HAL_FREERTOS_TASK1_STACK: RP 512 words,
       STM32G474 768 words, ESP32 3072 bytes
     - HAL_FREERTOS_HEAP_SIZE: target-specific FreeRTOS heap size in bytes
     - HAL_FREERTOS_TASK0_PRIORITY: tskIDLE_PRIORITY + 1
     - HAL_FREERTOS_TASK1_PRIORITY: tskIDLE_PRIORITY + 1

   Platform stack-size override helpers:
     - HAL_STM32_MAIN_STACK_SIZE: bytes; overrides STM32 linker
       _Min_Stack_Size reserve (default 0x800)
     - HAL_RP_CORE0_STACK_SIZE: bytes; mapped to PICO_STACK_SIZE
     - HAL_RP_CORE1_STACK_SIZE: bytes; mapped to PICO_CORE1_STACK_SIZE

   HAL_ENABLE_STACK_GUARD enables synchronous system-stack protection on
   native RP and STM32G474 targets. FreeRTOS builds additionally enable the
   kernel task-stack overflow checker. Applications use the target-independent
   hal_stack_guard_* API and do not need periodic guard polling.

   HAL_ENABLE_STACK_PROTECTOR independently enables compiler-generated stack
   canaries with -fstack-protector-strong for HAL and application translation
   units built by the supported firmware recipes. A failed canary check uses
   the target retained stack-overflow reset path.

   No default runtime behavior changes when HAL_ENABLE_FREERTOS is undefined. */

#ifdef HAL_ENABLE_FREERTOS
#if HAL_TARGET_IS_RP
#ifndef __FREERTOS
#error                                                                         \
    "JaszczurHAL: HAL_ENABLE_FREERTOS on RP requires the local FreeRTOS port and __FREERTOS build definition."
#endif
#if defined(__has_include)
#if !__has_include(<FreeRTOS.h>)
#error                                                                         \
    "JaszczurHAL: native RP FreeRTOS requires the local third_party/FreeRTOS-Kernel include path."
#endif
#if !__has_include("FreeRTOSConfig.h")
#error "JaszczurHAL: native RP FreeRTOS requires its target FreeRTOSConfig.h."
#endif
#endif
#elif HAL_TARGET_IS_STM32G474
#if defined(__has_include)
#if !__has_include(<FreeRTOS.h>)
#error                                                                         \
    "JaszczurHAL: HAL_ENABLE_FREERTOS on STM32G474 requires the local third_party/FreeRTOS-Kernel include path to provide <FreeRTOS.h>."
#endif
#if !__has_include("FreeRTOSConfig.h")
#error                                                                         \
    "JaszczurHAL: HAL_ENABLE_FREERTOS on STM32G474 requires a target FreeRTOSConfig.h on the include path."
#endif
#else
#error                                                                         \
    "JaszczurHAL: HAL_ENABLE_FREERTOS on STM32G474 requires compiler support for __has_include so the FreeRTOS-Kernel and FreeRTOSConfig.h paths can be validated."
#endif
#elif HAL_TARGET_IS_ESP32_FAMILY
#if defined(__has_include)
#if !__has_include(<freertos/FreeRTOS.h>)
#error                                                                         \
    "JaszczurHAL: ESP32 FreeRTOS requires the ESP-IDF freertos component include path."
#endif
#else
#error                                                                         \
    "JaszczurHAL: ESP32 FreeRTOS requires compiler support for __has_include."
#endif
#else
#error                                                                         \
    "JaszczurHAL: HAL_ENABLE_FREERTOS is unsupported for the selected target."
#endif
#endif

/* ── Module enable flags (opt-in) ────────────────────────────────────── */
/* JaszczurHAL uses an opt-in model: only explicitly enabled modules and their
   propagated dependencies are compiled. The maintained public flag catalog is
   in doc/api/en/02_module_flags.md; doc/HAL_FLAGS.txt provides a concise
   summary. The generated feature registry resolves unconditional dependencies.
 */

/* Conditional residual outside feature registry v1. */
#if defined(HAL_ENABLE_EEPROM) && (HAL_EEPROM_TYPE == EEPROM_TYPE_AT24C256)
#ifndef HAL_ENABLE_I2C
#define HAL_ENABLE_I2C
#endif
#endif

/* -- Derived network core and exactly-one backend selection ------------ */
/* Feature flags request behavior.  They do not select a radio or socket
 * implementation.  A target may provide a compatibility default, but an
 * explicit HAL_NETWORK_BACKEND_* definition always remains authoritative. */
#if defined(HAL_ENABLE_NETWORK_CORE) && !defined(HAL_NETWORK_BACKEND_CYW43) && \
    !defined(HAL_NETWORK_BACKEND_ESP_IDF) &&                                   \
    !defined(HAL_NETWORK_BACKEND_MOCK) &&                                      \
    !defined(HAL_NETWORK_BACKEND_ESP_AT) && !defined(HAL_NETWORK_BACKEND_HOST)
#if HAL_TARGET_IS_ESP32_FAMILY
#define HAL_NETWORK_BACKEND_ESP_IDF 1
#elif HAL_TARGET_IS_MOCK
#define HAL_NETWORK_BACKEND_MOCK 1
#endif
#endif

#if defined(HAL_NETWORK_BACKEND_CYW43)
#define HAL_NETWORK_BACKEND_CYW43_SELECTED 1
#else
#define HAL_NETWORK_BACKEND_CYW43_SELECTED 0
#endif
#if defined(HAL_NETWORK_BACKEND_MOCK)
#define HAL_NETWORK_BACKEND_MOCK_SELECTED 1
#else
#define HAL_NETWORK_BACKEND_MOCK_SELECTED 0
#endif
#if defined(HAL_NETWORK_BACKEND_ESP_IDF)
#define HAL_NETWORK_BACKEND_ESP_IDF_SELECTED 1
#else
#define HAL_NETWORK_BACKEND_ESP_IDF_SELECTED 0
#endif
#if defined(HAL_NETWORK_BACKEND_ESP_AT)
#define HAL_NETWORK_BACKEND_ESP_AT_SELECTED 1
#else
#define HAL_NETWORK_BACKEND_ESP_AT_SELECTED 0
#endif
#if defined(HAL_NETWORK_BACKEND_HOST)
#define HAL_NETWORK_BACKEND_HOST_SELECTED 1
#else
#define HAL_NETWORK_BACKEND_HOST_SELECTED 0
#endif

#define HAL_NETWORK_BACKEND_SELECTION_COUNT                                    \
  (HAL_NETWORK_BACKEND_CYW43_SELECTED + HAL_NETWORK_BACKEND_ESP_IDF_SELECTED + \
   HAL_NETWORK_BACKEND_MOCK_SELECTED + HAL_NETWORK_BACKEND_ESP_AT_SELECTED +   \
   HAL_NETWORK_BACKEND_HOST_SELECTED)

#if defined(HAL_ENABLE_NETWORK_CORE) && HAL_NETWORK_BACKEND_SELECTION_COUNT == 0
#error "JaszczurHAL network core requires exactly one HAL_NETWORK_BACKEND_*"
#endif
#if HAL_NETWORK_BACKEND_SELECTION_COUNT > 1
#error "Select exactly one HAL_NETWORK_BACKEND_*"
#endif

#if defined(HAL_NETWORK_BACKEND_MOCK) && !HAL_TARGET_IS_MOCK
#error "HAL_NETWORK_BACKEND_MOCK requires HAL_TARGET_MOCK"
#endif
/* The host backend runs HAL network code over the operating system's sockets
 * (POSIX or Winsock) in host programs and tools; HAL_TARGET_MOCK provides the
 * remaining host runtime. */
#if defined(HAL_NETWORK_BACKEND_HOST) && !HAL_TARGET_IS_MOCK
#error "HAL_NETWORK_BACKEND_HOST requires HAL_TARGET_MOCK"
#endif
/* Host programs take hal_millis()/hal_delay_ms() from the host's monotonic
 * clock instead of the mock target's simulated one. */
#if defined(HAL_HOST_REAL_TIME) && !HAL_TARGET_IS_MOCK
#error "HAL_HOST_REAL_TIME requires HAL_TARGET_MOCK"
#endif
#if defined(HAL_NETWORK_BACKEND_HOST) && defined(HAL_ENABLE_BSD_SOCKETS)
#error                                                                         \
    "HAL_ENABLE_BSD_SOCKETS conflicts with HAL_NETWORK_BACKEND_HOST: the host system already provides the BSD socket API"
#endif
#if defined(HAL_NETWORK_BACKEND_ESP_IDF) && !HAL_TARGET_IS_ESP32_FAMILY
#error "HAL_NETWORK_BACKEND_ESP_IDF requires an ESP32-family target"
#endif
#if defined(HAL_NETWORK_BACKEND_ESP_IDF) && !HAL_BOARD_HAS_NATIVE_WIFI
#error "HAL_NETWORK_BACKEND_ESP_IDF requires a board profile with native WiFi"
#endif
#if defined(HAL_NETWORK_BACKEND_ESP_AT) && !defined(HAL_ESP_AT_PROFILE_ESP8266)
#error                                                                         \
    "HAL_NETWORK_BACKEND_ESP_AT requires an HAL_ESP_AT_PROFILE_* command profile"
#endif

/* Backend topology/capability flags consumed by common network code. */
#if defined(HAL_NETWORK_BACKEND_CYW43)
#define HAL_NETWORK_CORE_HAS_WIFI_CONTROL 1
#define HAL_NETWORK_CORE_HAS_RESOLVER 1
#define HAL_NETWORK_CORE_HAS_TCP_CLIENT 1
#define HAL_NETWORK_CORE_HAS_TCP_LISTENER 1
#define HAL_NETWORK_CORE_HAS_UDP 1
#define HAL_NETWORK_CORE_HAS_HOST_STACK_L3 1
#define HAL_NETWORK_CORE_HAS_VIRTUAL_NETIF_ROUTE 1
#define HAL_NETWORK_CORE_HAS_STACK_CONTEXT 1
#define HAL_NETWORK_CORE_HAS_SECURE_ENTROPY 1
#elif defined(HAL_NETWORK_BACKEND_ESP_IDF)
#define HAL_NETWORK_CORE_HAS_WIFI_CONTROL 1
#define HAL_NETWORK_CORE_HAS_RESOLVER 1
#define HAL_NETWORK_CORE_HAS_TCP_CLIENT 1
#define HAL_NETWORK_CORE_HAS_TCP_LISTENER 1
#define HAL_NETWORK_CORE_HAS_UDP 1
#define HAL_NETWORK_CORE_HAS_HOST_STACK_L3 1
#define HAL_NETWORK_CORE_HAS_VIRTUAL_NETIF_ROUTE 1
#define HAL_NETWORK_CORE_HAS_STACK_CONTEXT 1
#define HAL_NETWORK_CORE_HAS_SECURE_ENTROPY 1
#elif defined(HAL_NETWORK_BACKEND_MOCK)
#define HAL_NETWORK_CORE_HAS_WIFI_CONTROL 1
#define HAL_NETWORK_CORE_HAS_RESOLVER 1
#define HAL_NETWORK_CORE_HAS_TCP_CLIENT 1
#define HAL_NETWORK_CORE_HAS_TCP_LISTENER 1
#define HAL_NETWORK_CORE_HAS_UDP 1
#define HAL_NETWORK_CORE_HAS_HOST_STACK_L3 1
#define HAL_NETWORK_CORE_HAS_VIRTUAL_NETIF_ROUTE 1
#define HAL_NETWORK_CORE_HAS_STACK_CONTEXT 1
#define HAL_NETWORK_CORE_HAS_SECURE_ENTROPY 1
#elif defined(HAL_NETWORK_BACKEND_HOST)
/* The operating system controls the link; hal_wifi reports HAL_EUNSUPPORTED. */
#define HAL_NETWORK_CORE_HAS_WIFI_CONTROL 0
#define HAL_NETWORK_CORE_HAS_RESOLVER 1
#define HAL_NETWORK_CORE_HAS_TCP_CLIENT 1
#define HAL_NETWORK_CORE_HAS_TCP_LISTENER 1
#define HAL_NETWORK_CORE_HAS_UDP 1
#define HAL_NETWORK_CORE_HAS_HOST_STACK_L3 0
#define HAL_NETWORK_CORE_HAS_VIRTUAL_NETIF_ROUTE 0
#define HAL_NETWORK_CORE_HAS_STACK_CONTEXT 0
#define HAL_NETWORK_CORE_HAS_SECURE_ENTROPY 0
#elif defined(HAL_NETWORK_BACKEND_ESP_AT)
#define HAL_NETWORK_CORE_HAS_WIFI_CONTROL 1
#define HAL_NETWORK_CORE_HAS_RESOLVER 1
#define HAL_NETWORK_CORE_HAS_TCP_CLIENT 1
#define HAL_NETWORK_CORE_HAS_TCP_LISTENER 1
#define HAL_NETWORK_CORE_HAS_UDP 1
#define HAL_NETWORK_CORE_HAS_HOST_STACK_L3 0
#define HAL_NETWORK_CORE_HAS_VIRTUAL_NETIF_ROUTE 0
#define HAL_NETWORK_CORE_HAS_STACK_CONTEXT 0
#define HAL_NETWORK_CORE_HAS_SECURE_ENTROPY 0
#endif

/* Registry features such as TCP imply HAL_ENABLE_WIFI. The host backend keeps
 * the hal_wifi facade, whose link-control calls report HAL_EUNSUPPORTED. */
#if defined(HAL_ENABLE_WIFI) && !HAL_NETWORK_CORE_HAS_WIFI_CONTROL &&          \
    !defined(HAL_NETWORK_BACKEND_HOST)
#error "HAL_ENABLE_WIFI requires backend WiFi-control capability"
#endif
#if defined(HAL_ENABLE_TCP) &&                                                 \
    (!HAL_NETWORK_CORE_HAS_TCP_CLIENT || !HAL_NETWORK_CORE_HAS_TCP_LISTENER)
#error "HAL_ENABLE_TCP requires backend TCP client and listener capabilities"
#endif
#if defined(HAL_ENABLE_UDP) && !HAL_NETWORK_CORE_HAS_UDP
#error "HAL_ENABLE_UDP requires backend UDP capability"
#endif
#if defined(HAL_ENABLE_NETWORK_CORE) && !HAL_NETWORK_CORE_HAS_RESOLVER
#error "The selected network backend must provide resolver capability"
#endif
#if defined(HAL_ENABLE_WIREGUARD) &&                                           \
    (!HAL_NETWORK_CORE_HAS_HOST_STACK_L3 ||                                    \
     !HAL_NETWORK_CORE_HAS_VIRTUAL_NETIF_ROUTE ||                              \
     !HAL_NETWORK_CORE_HAS_STACK_CONTEXT ||                                    \
     !HAL_NETWORK_CORE_HAS_SECURE_ENTROPY)
#error                                                                         \
    "HAL_ENABLE_WIREGUARD requires a host-stack L3 backend with stack-context and virtual-netif/route capabilities"
#endif

/* GPS needs a serial transport but is not tied to a specific one: it can be
   fed from a hardware UART (hal_uart) or SoftwareSerial (hal_swserial). The
   caller enables whichever the wiring uses. If neither is selected, GPS
   defaults to the hardware UART, which exists on every target (RP2040,
   STM32G474, mock). We deliberately default to UART rather than SoftwareSerial
   so GPS never drags SoftwareSerial onto targets that lack it; a caller wiring
   GPS to SoftwareSerial simply enables HAL_ENABLE_SWSERIAL explicitly. */
/* Provider-default residual outside feature registry v1. */
#ifdef HAL_ENABLE_GPS
#if !defined(HAL_ENABLE_UART) && !defined(HAL_ENABLE_SWSERIAL)
#define HAL_ENABLE_UART
#endif
#endif

/* ── Contextual consistency checks outside feature registry v1 ──── */
/* The registry's simple conjunctive `requires` relation cannot express these
  provider/transport choices or the target-dependent FDCAN constraint. */
/* Standalone modules (WIFI, I2C, I2C_SLAVE, SPI, SWSERIAL, UART, EEPROM,
  KV, SDLOGGER, DACLESS, DMA_PWM_AUDIO, PWM_FREQ, RGB_LED, DS18B20, DHT,
  BH1750, TSC2007, STMPE610, ONEWIRE, EXTERNAL_ADC, MCP3221, MCP23017,
  PCA9654E, PCF8574, HC595, MCP4725, PGA2311, SSD1331, SSD135X, ST7567, TIME,
  UNITY, MQTT, UDP, TCP,
  HTTP_SERVER, HTTP_FILES, WEBSOCKET, NET_CONSOLE, NET_COMMANDS, OTA, WIREGUARD,
  LITTLEFS, CRYPTO, CJSON, PNG, PNG_AS_BASE64, JPEG, JPEG_AS_BASE64) do NOT need
  such checks - they can be enabled on their own. The checks below only catch
  generic-API modules enabled without any backend, which would otherwise leave
  the user with a non-functional binary. */

#if defined(HAL_ENABLE_RTC) && !defined(HAL_ENABLE_PCF8563) &&                 \
    !defined(HAL_ENABLE_DS3231) && !defined(HAL_ENABLE_INTERNAL_RTC)
#error                                                                         \
    "HAL_ENABLE_RTC requires HAL_ENABLE_PCF8563, HAL_ENABLE_DS3231, or HAL_ENABLE_INTERNAL_RTC"
#endif

#if defined(HAL_ENABLE_INTERNAL_RTC) && HAL_TARGET_IS_STM32G474
#ifndef HAL_STM32_RTC_LSE_STARTUP_TIMEOUT_MS
#define HAL_STM32_RTC_LSE_STARTUP_TIMEOUT_MS 2000u
#endif
#ifndef HAL_STM32_RTC_LSI_STARTUP_TIMEOUT_MS
#define HAL_STM32_RTC_LSI_STARTUP_TIMEOUT_MS 100u
#endif
#ifndef HAL_STM32_RTC_BACKUP_REGISTER_INDEX
#define HAL_STM32_RTC_BACKUP_REGISTER_INDEX 31u
#endif
#if HAL_STM32_RTC_LSE_STARTUP_TIMEOUT_MS == 0u ||                              \
    HAL_STM32_RTC_LSI_STARTUP_TIMEOUT_MS == 0u
#error "STM32G474 RTC oscillator startup timeouts must be non-zero"
#endif
#if HAL_STM32_RTC_BACKUP_REGISTER_INDEX > 31u
#error "HAL_STM32_RTC_BACKUP_REGISTER_INDEX must be in 0..31"
#endif
#ifdef HAL_ENABLE_POWER_MANAGEMENT
#ifndef HAL_STM32_POWER_BACKUP_REGISTER_INDEX
#define HAL_STM32_POWER_BACKUP_REGISTER_INDEX 30u
#endif
#ifndef HAL_STM32_POWER_TIMEOUT_BACKUP_REGISTER_INDEX
#define HAL_STM32_POWER_TIMEOUT_BACKUP_REGISTER_INDEX 29u
#endif
#if HAL_STM32_POWER_BACKUP_REGISTER_INDEX > 31u ||                             \
    HAL_STM32_POWER_TIMEOUT_BACKUP_REGISTER_INDEX > 31u
#error "STM32G474 power backup register indexes must be in 0..31"
#endif
#if HAL_STM32_POWER_BACKUP_REGISTER_INDEX ==                                   \
        HAL_STM32_POWER_TIMEOUT_BACKUP_REGISTER_INDEX ||                       \
    HAL_STM32_POWER_BACKUP_REGISTER_INDEX ==                                   \
        HAL_STM32_RTC_BACKUP_REGISTER_INDEX ||                                 \
    HAL_STM32_POWER_TIMEOUT_BACKUP_REGISTER_INDEX ==                           \
        HAL_STM32_RTC_BACKUP_REGISTER_INDEX
#error "STM32G474 RTC and power backup register indexes must be distinct"
#endif
#endif
#endif

#if defined(HAL_ENABLE_CELLULAR_MODEM) && !defined(HAL_ENABLE_A7670)
#error                                                                         \
    "HAL_ENABLE_CELLULAR_MODEM requires at least one backend: HAL_ENABLE_A7670"
#endif

#if defined(HAL_ENABLE_LORA) && !defined(HAL_ENABLE_SX126X) &&                 \
    !defined(HAL_ENABLE_SX127X)
#error                                                                         \
    "HAL_ENABLE_LORA requires exactly one provider; select HAL_ENABLE_SX126X or HAL_ENABLE_SX127X"
#endif

#if defined(HAL_ENABLE_THERMOCOUPLE) && !defined(HAL_ENABLE_MCP9600) &&        \
    !defined(HAL_ENABLE_MAX6675)
#error                                                                         \
    "HAL_ENABLE_THERMOCOUPLE requires at least one backend: HAL_ENABLE_MCP9600 or HAL_ENABLE_MAX6675"
#endif

#if defined(HAL_ENABLE_STM32G474_FDCAN) && !HAL_TARGET_IS_STM32G474
#error "HAL_ENABLE_STM32G474_FDCAN is only valid with HAL_TARGET_STM32G474"
#endif

#if defined(HAL_ENABLE_CAN) && !defined(HAL_ENABLE_MCP2515) &&                 \
    !defined(HAL_ENABLE_MCP251XFD) && !defined(HAL_ENABLE_STM32G474_FDCAN)
#error                                                                         \
    "HAL_ENABLE_CAN requires at least one backend: HAL_ENABLE_MCP2515, HAL_ENABLE_MCP251XFD, or HAL_ENABLE_STM32G474_FDCAN"
#endif

#if defined(HAL_ENABLE_DIGIPOT) && !defined(HAL_ENABLE_MCP401X) &&             \
    !defined(HAL_ENABLE_MAX5395)
#error                                                                         \
    "HAL_ENABLE_DIGIPOT requires at least one backend: HAL_ENABLE_MCP401X or HAL_ENABLE_MAX5395"
#endif

#if defined(HAL_ENABLE_GPS) && !defined(HAL_ENABLE_SWSERIAL) &&                \
    !defined(HAL_ENABLE_UART)
#error                                                                         \
    "HAL_ENABLE_GPS requires a serial transport: HAL_ENABLE_SWSERIAL or HAL_ENABLE_UART"
#endif

#if defined(HAL_ENABLE_DISPLAY) && !defined(HAL_ENABLE_TFT) &&                 \
    !defined(HAL_ENABLE_SSD1306) && !defined(HAL_ENABLE_SSD1331) &&            \
    !defined(HAL_ENABLE_SSD135X) && !defined(HAL_ENABLE_ST7567) &&             \
    !defined(HAL_ENABLE_SSD16XX) && !defined(HAL_ENABLE_UC81XX)
#error "HAL_ENABLE_DISPLAY requires a TFT, OLED, LCD, or EPD backend"
#endif

#if defined(HAL_ENABLE_TFT) && !defined(HAL_ENABLE_ILI9341) &&                 \
    !defined(HAL_ENABLE_ST7789) && !defined(HAL_ENABLE_ST7735) &&              \
    !defined(HAL_ENABLE_ST7796S) && !defined(HAL_ENABLE_GC9A01)
#error                                                                         \
    "HAL_ENABLE_TFT requires at least one driver: HAL_ENABLE_ILI9341 / HAL_ENABLE_ST7789 / HAL_ENABLE_ST7735 / HAL_ENABLE_ST7796S / HAL_ENABLE_GC9A01"
#endif

#include "hal/generated/jh_hal_features.h" /* final feature report */

/* Keep source-compatibility helpers available through hal_config.h. */
#include "hal/core/hal_compat.h"

/* ── GPS UART frame config ────────────────────────────────────────────── */

/**
 * @def HAL_GPS_DEFAULT_UART_CONFIG
 * @brief Default UART frame format passed to hal_gps_init().
 *
 * The NMEA 0183 standard specifies 8N1.  hal_gps_init() will automatically
 * try the alternate framing (8N1↔7N1) if all NMEA checksums fail after
 * the first ~500 received characters, so the default is safe for both
 * genuine and clone modules.
 *
 * Override this define to force a specific framing if needed:
 * @code
 *   #define HAL_GPS_DEFAULT_UART_CONFIG HAL_UART_CFG_7N1
 * @endcode
 */
#ifndef HAL_GPS_DEFAULT_UART_CONFIG
#define HAL_GPS_DEFAULT_UART_CONFIG HAL_UART_CFG_8N1
#endif

/* ── Pool-size compile-time defaults ─────────────────────────────────── */
/* These define the MAXIMUM static array size.  Runtime configuration
   (hal_setup) can lower the effective limit but never exceed it.         */

/**
 * @def HAL_PWM_FREQ_MAX_CHANNELS
 * Maximum number of frequency-controlled PWM channels that can exist
 * simultaneously.  Each slot occupies ~24 B.  RP2040 has 8 PWM slices
 * (16 channels total), so 8 is usually enough.
 */
#ifndef HAL_PWM_FREQ_MAX_CHANNELS
#define HAL_PWM_FREQ_MAX_CHANNELS 8
#endif

/**
 * @def HAL_DMA_PWM_AUDIO_MAX_CHANNELS
 * Maximum number of timer-paced PWM-audio DMA handles.
 */
#ifndef HAL_DMA_PWM_AUDIO_MAX_CHANNELS
#define HAL_DMA_PWM_AUDIO_MAX_CHANNELS 4
#endif

/**
 * @def HAL_COMMAND_ROUTER_MAX_INSTANCES
 * Maximum number of command-router instances, including the default router.
 */
#ifndef HAL_COMMAND_ROUTER_MAX_INSTANCES
#define HAL_COMMAND_ROUTER_MAX_INSTANCES 2u
#endif
#if HAL_COMMAND_ROUTER_MAX_INSTANCES < 1u ||                                   \
    HAL_COMMAND_ROUTER_MAX_INSTANCES > 16u
#error "HAL_COMMAND_ROUTER_MAX_INSTANCES must be in range 1..16"
#endif

/* Legacy net-command tunables select the shared router limits when present. */
#if defined(HAL_NET_COMMANDS_MAX_COMMANDS) &&                                  \
    defined(HAL_COMMAND_ROUTER_MAX_COMMANDS) &&                                \
    HAL_NET_COMMANDS_MAX_COMMANDS != HAL_COMMAND_ROUTER_MAX_COMMANDS
#error                                                                         \
    "HAL_NET_COMMANDS_MAX_COMMANDS must match HAL_COMMAND_ROUTER_MAX_COMMANDS"
#endif
#ifndef HAL_COMMAND_ROUTER_MAX_COMMANDS
#ifdef HAL_NET_COMMANDS_MAX_COMMANDS
#define HAL_COMMAND_ROUTER_MAX_COMMANDS HAL_NET_COMMANDS_MAX_COMMANDS
#else
#define HAL_COMMAND_ROUTER_MAX_COMMANDS 8u
#endif
#endif
#ifndef HAL_NET_COMMANDS_MAX_COMMANDS
#define HAL_NET_COMMANDS_MAX_COMMANDS HAL_COMMAND_ROUTER_MAX_COMMANDS
#endif
#if HAL_COMMAND_ROUTER_MAX_COMMANDS < 1u ||                                    \
    HAL_COMMAND_ROUTER_MAX_COMMANDS > 64u
#error "HAL_COMMAND_ROUTER_MAX_COMMANDS must be in range 1..64"
#endif

#if defined(HAL_NET_COMMANDS_NAME_MAX) &&                                      \
    defined(HAL_COMMAND_ROUTER_NAME_MAX) &&                                    \
    HAL_NET_COMMANDS_NAME_MAX != HAL_COMMAND_ROUTER_NAME_MAX
#error "HAL_NET_COMMANDS_NAME_MAX must match HAL_COMMAND_ROUTER_NAME_MAX"
#endif
#ifndef HAL_COMMAND_ROUTER_NAME_MAX
#ifdef HAL_NET_COMMANDS_NAME_MAX
#define HAL_COMMAND_ROUTER_NAME_MAX HAL_NET_COMMANDS_NAME_MAX
#else
#define HAL_COMMAND_ROUTER_NAME_MAX 32u
#endif
#endif
#ifndef HAL_NET_COMMANDS_NAME_MAX
#define HAL_NET_COMMANDS_NAME_MAX HAL_COMMAND_ROUTER_NAME_MAX
#endif
#if HAL_COMMAND_ROUTER_NAME_MAX < 2u || HAL_COMMAND_ROUTER_NAME_MAX > 256u
#error "HAL_COMMAND_ROUTER_NAME_MAX must be in range 2..256"
#endif

#if defined(HAL_NET_COMMANDS_RESPONSE_BUFFER_SIZE) &&                          \
    defined(HAL_COMMAND_RESPONSE_BUFFER_SIZE) &&                               \
    HAL_NET_COMMANDS_RESPONSE_BUFFER_SIZE != HAL_COMMAND_RESPONSE_BUFFER_SIZE
#error                                                                         \
    "HAL_NET_COMMANDS_RESPONSE_BUFFER_SIZE must match HAL_COMMAND_RESPONSE_BUFFER_SIZE"
#endif
#ifndef HAL_COMMAND_RESPONSE_BUFFER_SIZE
#ifdef HAL_NET_COMMANDS_RESPONSE_BUFFER_SIZE
#define HAL_COMMAND_RESPONSE_BUFFER_SIZE HAL_NET_COMMANDS_RESPONSE_BUFFER_SIZE
#else
#define HAL_COMMAND_RESPONSE_BUFFER_SIZE 512u
#endif
#endif
#ifndef HAL_NET_COMMANDS_RESPONSE_BUFFER_SIZE
#define HAL_NET_COMMANDS_RESPONSE_BUFFER_SIZE HAL_COMMAND_RESPONSE_BUFFER_SIZE
#endif
#if HAL_COMMAND_RESPONSE_BUFFER_SIZE < 32u ||                                  \
    HAL_COMMAND_RESPONSE_BUFFER_SIZE > 65535u
#error "HAL_COMMAND_RESPONSE_BUFFER_SIZE must be in range 32..65535"
#endif

/** Maximum payload copied by the shared command wire decoder. */
#ifndef HAL_COMMAND_MESSAGE_MAX_PAYLOAD
#define HAL_COMMAND_MESSAGE_MAX_PAYLOAD 512u
#endif
#if HAL_COMMAND_MESSAGE_MAX_PAYLOAD < 1u ||                                    \
    HAL_COMMAND_MESSAGE_MAX_PAYLOAD > 65535u
#error "HAL_COMMAND_MESSAGE_MAX_PAYLOAD must be in range 1..65535"
#endif

/**
 * @def HAL_LORA_SX126X_BUSY_TIMEOUT_MS
 * Maximum time for the SX126x BUSY line to remain asserted during one driver
 * operation. Override in hal_project_config.h before including HAL headers.
 */
#ifndef HAL_LORA_SX126X_BUSY_TIMEOUT_MS
#define HAL_LORA_SX126X_BUSY_TIMEOUT_MS 1000u
#endif
#if HAL_LORA_SX126X_BUSY_TIMEOUT_MS < 1u ||                                    \
    HAL_LORA_SX126X_BUSY_TIMEOUT_MS > 60000u
#error "HAL_LORA_SX126X_BUSY_TIMEOUT_MS must be in range 1..60000"
#endif

/**
 * @def HAL_LORA_SX127X_RESET_SETTLE_MS
 * Delay after releasing SX127x reset before the version probe.
 */
#ifndef HAL_LORA_SX127X_RESET_SETTLE_MS
#define HAL_LORA_SX127X_RESET_SETTLE_MS 10u
#endif
#if HAL_LORA_SX127X_RESET_SETTLE_MS < 5u ||                                    \
    HAL_LORA_SX127X_RESET_SETTLE_MS > 1000u
#error "HAL_LORA_SX127X_RESET_SETTLE_MS must be in range 5..1000"
#endif

/**
 * @def HAL_LORA_RADIO_MAX_INSTANCES
 * Maximum number of simultaneous raw LoRa radio handles. Override in
 * hal_project_config.h before including the HAL headers.
 */
#ifndef HAL_LORA_RADIO_MAX_INSTANCES
#define HAL_LORA_RADIO_MAX_INSTANCES 2u
#endif
#if HAL_LORA_RADIO_MAX_INSTANCES < 1u || HAL_LORA_RADIO_MAX_INSTANCES > 255u
#error "HAL_LORA_RADIO_MAX_INSTANCES must be in range 1..255"
#endif

/**
 * @def HAL_LORA_LINK_MAX_INSTANCES
 * Maximum number of simultaneous reliable LoRa link handles.
 */
#ifndef HAL_LORA_LINK_MAX_INSTANCES
#define HAL_LORA_LINK_MAX_INSTANCES 2u
#endif
#if HAL_LORA_LINK_MAX_INSTANCES < 1u || HAL_LORA_LINK_MAX_INSTANCES > 255u
#error "HAL_LORA_LINK_MAX_INSTANCES must be in range 1..255"
#endif

/**
 * @def HAL_LORA_LINK_MAX_MESSAGE_SIZE
 * Static TX and RX message-buffer size owned by each reliable link.
 */
#ifndef HAL_LORA_LINK_MAX_MESSAGE_SIZE
#define HAL_LORA_LINK_MAX_MESSAGE_SIZE 1024u
#endif
#if HAL_LORA_LINK_MAX_MESSAGE_SIZE < 1u ||                                     \
    HAL_LORA_LINK_MAX_MESSAGE_SIZE > 4096u
#error "HAL_LORA_LINK_MAX_MESSAGE_SIZE must be in range 1..4096"
#endif

/**
 * @def HAL_LORA_LINK_MAX_PEERS
 * Number of source/session duplicate windows retained by each link.
 */
#ifndef HAL_LORA_LINK_MAX_PEERS
#define HAL_LORA_LINK_MAX_PEERS 8u
#endif
#if HAL_LORA_LINK_MAX_PEERS < 1u || HAL_LORA_LINK_MAX_PEERS > 32u
#error "HAL_LORA_LINK_MAX_PEERS must be in range 1..32"
#endif

/**
 * @def HAL_CAN_MAX_INSTANCES
 * Maximum number of CAN-bus controller interfaces. One instance per physical
 * controller, whether it is native or attached over SPI. Defaults to 2, or to
 * the number of CAN channels the board profile declares when that is larger.
 */
#ifndef HAL_CAN_MAX_INSTANCES
#if defined(HAL_BOARD_CAN_CHANNEL_COUNT) && (HAL_BOARD_CAN_CHANNEL_COUNT > 2)
#define HAL_CAN_MAX_INSTANCES HAL_BOARD_CAN_CHANNEL_COUNT
#else
#define HAL_CAN_MAX_INSTANCES 2
#endif
#endif

/**
 * @def HAL_CAN_RX_QUEUE_LEN
 * Received frames each CAN handle can queue between the receiving interrupt
 * and the application. Defaults to 16 where the native FDCAN backend (or the
 * host mock) is built, 0 otherwise. When this or one of the two lengths below
 * is 0, channels stay synchronous: reception is left to the controller's own
 * buffers and sends complete before they return.
 *
 * @def HAL_CAN_TX_QUEUE_LEN
 * Frames each CAN handle can queue for sending in addition to the
 * controller's own slots. Defaults to 8 with FDCAN or the mock, 0 otherwise.
 *
 * @def HAL_CAN_EVENT_QUEUE_LEN
 * Send outcomes and state changes each CAN handle can queue for
 * hal_can_service(). Defaults to 16 with FDCAN or the mock, 4 otherwise.
 */
#if HAL_TARGET_IS_MOCK || defined(HAL_ENABLE_STM32G474_FDCAN)
#define JH_CAN_QUEUED_DEFAULT 1
#else
#define JH_CAN_QUEUED_DEFAULT 0
#endif
#ifndef HAL_CAN_RX_QUEUE_LEN
#define HAL_CAN_RX_QUEUE_LEN (JH_CAN_QUEUED_DEFAULT ? 16 : 0)
#endif
#ifndef HAL_CAN_TX_QUEUE_LEN
#define HAL_CAN_TX_QUEUE_LEN (JH_CAN_QUEUED_DEFAULT ? 8 : 0)
#endif
#ifndef HAL_CAN_EVENT_QUEUE_LEN
#define HAL_CAN_EVENT_QUEUE_LEN (JH_CAN_QUEUED_DEFAULT ? 16 : 4)
#endif
#if HAL_CAN_RX_QUEUE_LEN < 0 || HAL_CAN_RX_QUEUE_LEN > 1024 ||                 \
    HAL_CAN_TX_QUEUE_LEN < 0 || HAL_CAN_TX_QUEUE_LEN > 1024 ||                 \
    HAL_CAN_EVENT_QUEUE_LEN < 0 || HAL_CAN_EVENT_QUEUE_LEN > 1024
#error "HAL_CAN_*_QUEUE_LEN must be in range 0..1024"
#endif

/**
 * @def HAL_UDP_SOCKET_MAX_INSTANCES
 * Maximum number of handle-based UDP sockets.
 * The legacy single-socket hal_udp_* API uses one default socket from this
 * pool.
 */
#ifndef HAL_UDP_SOCKET_MAX_INSTANCES
#define HAL_UDP_SOCKET_MAX_INSTANCES 4u
#endif

/**
 * @def HAL_TCP_SOCKET_MAX_INSTANCES
 * Maximum number of TCP client socket handles.
 */
#ifndef HAL_TCP_SOCKET_MAX_INSTANCES
#define HAL_TCP_SOCKET_MAX_INSTANCES 4u
#endif

/**
 * @def HAL_TCP_LISTENER_MAX_INSTANCES
 * Maximum number of TCP listener/server handles.
 */
#ifndef HAL_TCP_LISTENER_MAX_INSTANCES
#define HAL_TCP_LISTENER_MAX_INSTANCES 2u
#endif

/**
 * @def HAL_TCP_LISTENER_BACKLOG_MAX
 * Maximum pending-connection backlog stored by the portable TCP listener
 * layer. Backends may also impose their own platform limit.
 */
#ifndef HAL_TCP_LISTENER_BACKLOG_MAX
#define HAL_TCP_LISTENER_BACKLOG_MAX 5u
#endif
#if HAL_TCP_LISTENER_BACKLOG_MAX < 1u
#error "HAL_TCP_LISTENER_BACKLOG_MAX must be at least 1"
#endif

/**
 * @def HAL_BSD_SOCKET_MAX_FDS
 * Maximum number of file descriptors reserved for the BSD socket adapter.
 */
#ifndef HAL_BSD_SOCKET_MAX_FDS
#define HAL_BSD_SOCKET_MAX_FDS 8u
#endif

/** Maximum number of concurrent portable TLS client handles. */
#ifndef HAL_TLS_MAX_CLIENTS
#define HAL_TLS_MAX_CLIENTS 2u
#endif

/** Maximum number of CA trust anchors retained by one TLS client. */
#ifndef HAL_TLS_MAX_TRUST_ANCHORS
#define HAL_TLS_MAX_TRUST_ANCHORS 4u
#endif

/** Reject clocks older than 2020-01-01 UTC. */
#ifndef HAL_TLS_MIN_VALID_UNIX_TIME
#define HAL_TLS_MIN_VALID_UNIX_TIME 1577836800ULL
#endif

/** Maximum DNS hostname length retained for SNI and identity verification. */
#ifndef HAL_TLS_HOSTNAME_MAX_LENGTH
#define HAL_TLS_HOSTNAME_MAX_LENGTH 253u
#endif

/** Default timeout for each TCP connection attempt made by TLS. */
#ifndef HAL_TLS_DEFAULT_TRANSPORT_TIMEOUT_MS
#define HAL_TLS_DEFAULT_TRANSPORT_TIMEOUT_MS 5000u
#endif

/** Default timeout for TLS handshake and close-notify progress. */
#ifndef HAL_TLS_DEFAULT_OPERATION_TIMEOUT_MS
#define HAL_TLS_DEFAULT_OPERATION_TIMEOUT_MS 15000u
#endif

/** Maximum record transport actions performed by one poll call. */
#ifndef HAL_TLS_DEFAULT_POLL_STEP_BUDGET
#define HAL_TLS_DEFAULT_POLL_STEP_BUDGET 4u
#endif
#if HAL_TLS_MAX_CLIENTS < 1u
#error "HAL_TLS_MAX_CLIENTS must be at least 1"
#endif
#if HAL_TLS_MAX_TRUST_ANCHORS < 1u
#error "HAL_TLS_MAX_TRUST_ANCHORS must be at least 1"
#endif
#if HAL_TLS_HOSTNAME_MAX_LENGTH < 1u
#error "HAL_TLS_HOSTNAME_MAX_LENGTH must be at least 1"
#endif
#if HAL_TLS_DEFAULT_TRANSPORT_TIMEOUT_MS < 1u ||                               \
    HAL_TLS_DEFAULT_OPERATION_TIMEOUT_MS < 1u ||                               \
    HAL_TLS_DEFAULT_POLL_STEP_BUDGET < 1u
#error "Default TLS time and poll budgets must be finite and non-zero"
#endif

/**
 * @def HAL_BSD_SOCKET_FD_BASE
 * First descriptor number used by the BSD socket adapter. Keeping socket
 * descriptors away from 0, 1, and 2 avoids collisions with standard streams.
 */
#ifndef HAL_BSD_SOCKET_FD_BASE
#define HAL_BSD_SOCKET_FD_BASE 64
#endif

/**
 * @def HAL_SWSERIAL_MAX_INSTANCES
 * Maximum number of software UART ports in the HAL-owned pool.
 * On RP2040 this is an upper bound: every active handle also needs two free
 * PIO state machines and one free DMA channel.
 */
#ifndef HAL_SWSERIAL_MAX_INSTANCES
#define HAL_SWSERIAL_MAX_INSTANCES 4
#endif

/**
 * @def HAL_UART_MAX_INSTANCES
 * Maximum number of hardware UART handles.
 * Each slot stores lightweight metadata only; the target backend owns the
 * hardware peripheral.
 */
#ifndef HAL_UART_MAX_INSTANCES
#define HAL_UART_MAX_INSTANCES 2
#endif

/**
 * @def HAL_UART_RX_BUFFER_SIZE
 * Receive ring of each STM32G474 UART handle, in bytes; a power of two of at
 * least 64. The DMA writes it in circles, so it must hold everything that
 * arrives while the application does not read (at 3 Mbaud 300 bytes per
 * millisecond). RP2040 and ESP32-S3 keep their own receive buffers.
 */
#ifndef HAL_UART_RX_BUFFER_SIZE
#define HAL_UART_RX_BUFFER_SIZE 512
#endif

/**
 * @def HAL_UART_TX_BUFFER_SIZE
 * Transmit queue of each STM32G474 UART handle (and of the mock's model),
 * in bytes; a power of two of at least 64. hal_uart_write_ex() waits for room
 * when it is full, hal_uart_try_write_ex() refuses a message that does not
 * fit.
 */
#ifndef HAL_UART_TX_BUFFER_SIZE
#define HAL_UART_TX_BUFFER_SIZE 512
#endif

/**
 * @def HAL_RTC_MAX_INSTANCES
 * Maximum number of simultaneous RTC handles.
 *
 * The current backend set contains PCF8563 and DS3231. Each slot stores
 * per-instance runtime state and synchronization metadata.
 */
#ifndef HAL_RTC_MAX_INSTANCES
#define HAL_RTC_MAX_INSTANCES 4
#endif

/**
 * @def HAL_THERMOCOUPLE_MAX_INSTANCES
 * Maximum number of simultaneous thermocouple instances (MCP9600 / MAX6675).
 * Each slot holds one driver object placed in a static storage buffer.
 * Override with -DHAL_THERMOCOUPLE_MAX_INSTANCES=N if more are needed.
 */
#ifndef HAL_THERMOCOUPLE_MAX_INSTANCES
#define HAL_THERMOCOUPLE_MAX_INSTANCES 4
#endif

/**
 * @def HAL_DS18B20_MAX_INSTANCES
 * Maximum number of simultaneous DS18B20 handles.
 * Each slot stores one state machine plus a small cache.
 */
#ifndef HAL_DS18B20_MAX_INSTANCES
#define HAL_DS18B20_MAX_INSTANCES 4
#endif

/**
 * @def HAL_ONEWIRE_MAX_INSTANCES
 * Maximum number of simultaneous generic OneWire bus handles.
 */
#ifndef HAL_ONEWIRE_MAX_INSTANCES
#define HAL_ONEWIRE_MAX_INSTANCES 4
#endif

/**
 * @def MOCK_EEPROM_BUF_SIZE
 * Mock-only: size (bytes) of the in-memory array that backs the mock EEPROM.
 * Large enough to cover AT24C256 (32 KB) by default.
 */
#ifndef MOCK_EEPROM_BUF_SIZE
#define MOCK_EEPROM_BUF_SIZE 32768
#endif

/**
 * @def MOCK_CAN_MAX_INST
 * Mock-only: maximum CAN instances for unit-test builds.
 */
#ifndef MOCK_CAN_MAX_INST
#define MOCK_CAN_MAX_INST 4
#endif

/**
 * @def MOCK_CAN_BUF_SIZE
 * Mock-only: ring-buffer depth (frames) for each mock CAN instance.
 */
#ifndef MOCK_CAN_BUF_SIZE
#define MOCK_CAN_BUF_SIZE 32
#endif

/**
 * @def MOCK_MAX_ALARMS
 * Mock-only: maximum simultaneous timer alarms for unit-test builds.
 */
#ifndef MOCK_MAX_ALARMS
#define MOCK_MAX_ALARMS 16
#endif

/**
 * @def HAL_DEBUG_DEFAULT_BAUD
 * Default baud rate used by hal_deb() lazy initialisation when
 * hal_debug_init() has not been called explicitly.
 */
#ifndef HAL_DEBUG_DEFAULT_BAUD
#define HAL_DEBUG_DEFAULT_BAUD 9600
#endif

/* Keep the runtime API available through hal_config.h. */
#include "hal/core/hal_runtime_config.h"

/* Keep the assertion API available through hal_config.h. */
#include "hal/core/hal_assert.h"
