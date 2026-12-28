#ifndef JH_RP_ARTIFACTS_H
#define JH_RP_ARTIFACTS_H

#include "jh_failure.h"
#include <stdint.h>

/** Package a raw RP application as an unsigned OTA container. */
hal_status_t jh_rp_package_ota(const char *binary, const char *output,
                               const char *target, uint32_t program_offset,
                               uint32_t generation, const char *version,
                               jh_failure_t *failure);

/** Merge a bootloader and application, padding missing pages in touched
 * sectors before the last real flash page. Keep one RP2350-E10 block in
 * the first sector if present. Output may be the application. */
hal_status_t jh_rp_merge_uf2(const char *boot, const char *application,
                             const char *output, jh_failure_t *failure);

/** Require the image to start at start. All pages, including the RP2350-E10
 * workaround, must fit in [start, end). */
hal_status_t jh_rp_check_uf2_range(const char *file, uint32_t start,
                                   uint64_t end, jh_failure_t *failure);

#endif
