#ifndef JH_BOOTSEL_PLATFORM_H
#define JH_BOOTSEL_PLATFORM_H

/** @file jh_bootsel_platform.h
 * Host BOOTSEL volume discovery, mounting and durable UF2 transfer. */
#include <jb/cancel.h>
#include <jb/string.h>
#include <jb/vector.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Control a host operation. The canceled callback interrupts running helper
 * processes. remaining_ms returns the remaining discovery budget, zero after
 * expiry, or UINT32_MAX for unlimited. Each callback and control itself can
 * be NULL. The deadline covers discovery and mounting through the last volume
 * check. Only explicit cancellation interrupts the subsequent data transfer. */
typedef struct {
  jb_cancel_fn canceled;
  uint32_t (*remaining_ms)(void *user);
  void *user;
} jh_bootsel_control_t;

/** Chip family identified by the BOOTSEL volume label. */
typedef enum {
  JH_BOOTSEL_CHIP_UNKNOWN = 0,
  JH_BOOTSEL_CHIP_RP2040 = 1u << 0,
  JH_BOOTSEL_CHIP_RP2350 = 1u << 1
} jh_bootsel_chip_t;

/** Owned UTF-8 fields. An empty field denotes missing metadata. A mount found
 * by name on Linux may have only mount and its inferred chip set. Native
 * identity checks at copy time use the device numbers from enumeration. */
typedef struct {
  jb_string_t path, mount, volume_guid, label, filesystem;
  uint64_t device, node, mount_id;
  jh_bootsel_chip_t chip;
} jh_bootsel_volume_t;

/** Start a list of jh_bootsel_volume_t. */
hal_status_t jh_bootsel_volumes_init(jb_vector_t *records);
/** Release the list and all record fields. */
void jh_bootsel_volumes_destroy(jb_vector_t *records);
/** Append a deep copy of a record. NULL strings denote missing fields. */
hal_status_t jh_bootsel_add(jb_vector_t *records, const char *path,
                            const char *mount, const char *guid,
                            const char *label, const char *filesystem);
/** Replace the initialized list with current BOOTSEL blocks and mount-only
 * records. Failure leaves the previous list intact. */
hal_status_t jh_bootsel_scan(const jh_bootsel_control_t *control,
                             jb_vector_t *records);
/** Recheck the selected block, mount it if needed and return its current
 * mountpoint. HAL_ENOENT when the selection has disappeared. */
hal_status_t jh_bootsel_mount(const jh_bootsel_control_t *control,
                              const jh_bootsel_volume_t *block,
                              jb_string_t *mount);
/** True when filename can name a new file in the FAT root of a BOOTSEL
 * drive: nonempty UTF-8 without control characters or any of
 * " * / : < > ? \\ |, and not ending with a space or a dot (so never "." or
 * ".."). Windows also refuses reserved DOS device names such as NUL or
 * COM1.uf2. */
bool jh_bootsel_filename(const char *filename);
/** Write the complete validated UF2 byte snapshot under its single filename.
 * Recheck the selected volume before opening the destination. HAL_EPERM for
 * access denied/read-only, HAL_ENOENT for a stale selection. */
hal_status_t jh_bootsel_copy(const jh_bootsel_control_t *control,
                             const jh_bootsel_volume_t *selected,
                             const char *mount, const char *filename,
                             const void *bytes, size_t size);

#ifdef __cplusplus
}
#endif
#endif
