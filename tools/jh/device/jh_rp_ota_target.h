#ifndef JH_RP_OTA_TARGET_H
#define JH_RP_OTA_TARGET_H

#include "hal/network/ota/jh_ota_image.h"
#include <string.h>

static inline jh_ota_target_t jh_rp_ota_target(const char *name) {
  if (strcmp(name, "rp2040") == 0)
    return JH_OTA_TARGET_RP2040;
  if (strcmp(name, "rp2350-arm") == 0)
    return JH_OTA_TARGET_RP2350_ARM;
  if (strcmp(name, "rp2350-riscv") == 0)
    return JH_OTA_TARGET_RP2350_RISCV;
  return JH_OTA_TARGET_UNKNOWN;
}

#endif
