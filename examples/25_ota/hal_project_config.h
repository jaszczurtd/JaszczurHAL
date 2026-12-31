#pragma once

/* Targets and wiring come from the assemblies in device_tree.json. */

#ifndef HAL_ENABLE_OTA
#define HAL_ENABLE_OTA
#endif

/* Receiving an update needs more than the default 3 KB of the ESP32-S3. */
#if defined(HAL_TARGET_ESP32_S3) && !defined(HAL_FREERTOS_TASK0_STACK)
#define HAL_FREERTOS_TASK0_STACK 8192u
#endif

#ifndef HAL_DEBUG_DEFAULT_BAUD
#define HAL_DEBUG_DEFAULT_BAUD 115200u
#endif
