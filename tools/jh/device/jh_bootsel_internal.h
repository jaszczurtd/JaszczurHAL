#ifndef JH_BOOTSEL_INTERNAL_H
#define JH_BOOTSEL_INTERNAL_H

#include "jh_bootsel_platform.h"
#include <stdbool.h>

/* Check cancellation and, when timeout is supplied, the remaining deadline.
 * A zero output timeout denotes no deadline to jb_process_run. */
hal_status_t jh_bootsel_check(const jh_bootsel_control_t *control,
                              uint32_t *timeout);
/* Release the last record of a nonempty list. */
void jh_bootsel_volumes_pop(jb_vector_t *records);
/* Find exactly one live record corresponding to the original observation. */
const jh_bootsel_volume_t *jh_bootsel_current(const jb_vector_t *records,
                                              const jh_bootsel_volume_t *want,
                                              const char *mount);

/* The independently discovered block and mountpoint inventories are combined
 * in host_scan. The resolved selection is checked again for mount and copy. */
typedef struct {
  const char *name;
  jh_bootsel_chip_t chip;
} jh_bootsel_label_t;
extern const jh_bootsel_label_t jh_bootsel_labels[3];
/* Return the accepted ROM label matching the complete text. */
const jh_bootsel_label_t *jh_bootsel_label(const char *text, size_t length);
hal_status_t jh_bootsel_host_scan(const jh_bootsel_control_t *control,
                                  jb_vector_t *records);
hal_status_t jh_bootsel_host_mount(const jh_bootsel_control_t *control,
                                   const jh_bootsel_volume_t *block);
hal_status_t jh_bootsel_host_write(const jh_bootsel_control_t *control,
                                   const jh_bootsel_volume_t *volume,
                                   const char *filename, const void *bytes,
                                   size_t size);
#ifdef _WIN32
/* Refuse a reserved DOS device name, with or without an extension. */
bool jh_bootsel_windows_filename(const char *filename);
/* Filter one GetVolumeInformation/GetVolumeNameForVolumeMountPoint record. */
hal_status_t jh_bootsel_windows_record(jb_vector_t *records, const char *guid,
                                       const char *mount, const char *label,
                                       const char *filesystem, uint32_t serial);
#else
#ifdef __linux__
/* Verify that the device node enumerated for an unmounted block still
 * identifies the same kernel device and original node. */
bool jh_bootsel_linux_same_block(const jh_bootsel_volume_t *block);
#endif
/* Transfer through an already checked, open mount directory. */
hal_status_t jh_bootsel_linux_write_at(const jh_bootsel_control_t *control,
                                       int root, uint64_t device, uint64_t id,
                                       const char *filename, const void *bytes,
                                       size_t size);
/* Append qualifying lsblk records in depth-first order. */
hal_status_t jh_bootsel_linux_blocks(jb_vector_t *records, const char *json,
                                     size_t size);
#endif
#endif
