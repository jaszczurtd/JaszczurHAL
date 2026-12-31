#ifndef JH_BOOTSEL_H
#define JH_BOOTSEL_H

/** @file jh_bootsel.h
 * RP bootloader volume selection and UF2 upload on the host. */
#include "jh_bootsel_platform.h"
#include "jh_failure.h"
#include "jh_serial.h"
#include <jb/file.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Default UF2 snapshot budget, twice the size of a 32 MiB flash image in
 * 512-byte UF2 blocks carrying 256 bytes each. */
#define JH_BOOTSEL_MAX_BYTES ((size_t)128 * 1024 * 1024)

/** Read and validate a complete UF2 with at least one block for main flash.
 * Blocks marked NOT_MAIN_FLASH, FILE_CONTAINER or RP2-ignore do not count.
 * On success the caller owns the exact bytes checked and frees them with
 * jb_file_release. */
hal_status_t jh_bootsel_image(const char *file, size_t max_bytes,
                              jb_file_data_t *image, jh_failure_t *failure);

/** Expected UF2 family ID of a firmware target, or zero for NULL and
 * targets that do not produce RP firmware. */
uint32_t jh_bootsel_family(const char *target);

/** Read the UF2 at file and require every programmable page to belong to
 * the given nonzero family ID. On success release image with jb_file_release.
 * All pointers are required. Invalid images return HAL_EPROTO with a
 * diagnostic in failure. Standalone BOOTSEL uploads may use universal UF2s. */
hal_status_t jh_bootsel_firmware(const char *file, uint32_t family,
                                 jb_file_data_t *image, jh_failure_t *failure);

/** Borrowed volume indices in display order, and owned candidate names. */
typedef struct {
  jb_vector_t rows, candidates;
} jh_bootsel_selection_t;

/** Filter records by an explicit path, GUID or mount, or discard devices
 * from the pre-touch snapshot (possibly NULL). The selection must be zero
 * initialized. Release even a partial result with jh_bootsel_selection_destroy.
 */
hal_status_t jh_bootsel_select(const jb_vector_t *records,
                               const char *selected_id,
                               const jb_vector_t *before,
                               jh_bootsel_selection_t *selection);
void jh_bootsel_selection_destroy(jh_bootsel_selection_t *selection);

/** Operations on an opened port, for testing the 1200-bps DTR transition. */
typedef struct {
  hal_status_t (*open)(const char *name, uint32_t baud, jb_serial_t **port);
  hal_status_t (*set_lines)(jb_serial_t *port, bool dtr, bool rts);
  void (*close)(jb_serial_t *port);
  void (*sleep_ms)(uint32_t ms);
} jh_bootsel_line_ops_t;

/** Pulse DTR on an OS port name. The disappearance of an already opened
 * port is expected when its firmware has entered the bootloader. */
hal_status_t jh_bootsel_touch(const jh_bootsel_line_ops_t *ops,
                              const char *name, bool windows);
/** Host operations and their replacements for device-independent tests.
 * NULL selects the system BOOTSEL backend. */
typedef struct {
  hal_status_t (*scan)(const jh_bootsel_control_t *control,
                       jb_vector_t *records);
  hal_status_t (*mount)(const jh_bootsel_control_t *control,
                        const jh_bootsel_volume_t *volume, jb_string_t *mount);
  hal_status_t (*copy)(const jh_bootsel_control_t *control,
                       const jh_bootsel_volume_t *volume, const char *mount,
                       const char *name, const void *bytes, size_t size);
  hal_status_t (*touch)(const char *port);
  const jh_serial_source_t *serial;
} jh_bootsel_host_t;

/** Upload request. A nonempty port triggers a pre-touch snapshot and a
 * 1200-bps reset. When supplied, expected must match that port immediately
 * before the reset. timeout_ms bounds the pre-touch inventory and the
 * discovery period after reset, including mounting and the final volume check.
 * Zero checks the drives once, which a port does not allow (HAL_EINVAL).
 */
typedef struct {
  const char *file, *port, *selected_id;
  const jh_serial_expectation_t *expected;
  uint32_t timeout_ms;
  size_t max_bytes; /**< File byte budget, zero for JH_BOOTSEL_MAX_BYTES. */
  bool (*canceled)(void *user);
  hal_status_t (*progress)(void *user, bool touch, const char *path);
  void *user;
} jh_bootsel_options_t;

/** Validate the options, the UF2 and its destination name (the final
 * component of file, see jh_bootsel_filename) before opening a port or
 * mounting a drive. A copy to a known chip requires a candidate with a
 * matching tagged 256-byte page. destination is an initialized string,
 * bytes is assigned after a successful durable copy. */
hal_status_t jh_bootsel_upload(const jh_bootsel_host_t *host,
                               const jh_bootsel_options_t *options,
                               jb_string_t *destination, size_t *bytes,
                               jh_failure_t *failure);

#ifdef __cplusplus
}
#endif

#endif
