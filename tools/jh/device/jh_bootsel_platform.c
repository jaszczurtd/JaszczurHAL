#include "jh_bootsel_internal.h"
#include <jb/array.h>
#include <jb/utf8.h>
#include <string.h>

static void destroy_volume(jh_bootsel_volume_t *volume) {
  jb_string_destroy(&volume->path);
  jb_string_destroy(&volume->mount);
  jb_string_destroy(&volume->volume_guid);
  jb_string_destroy(&volume->label);
  jb_string_destroy(&volume->filesystem);
}

hal_status_t jh_bootsel_volumes_init(jb_vector_t *records) {
  return jb_vector_init(records, sizeof(jh_bootsel_volume_t),
                        jb_heap_allocator());
}

void jh_bootsel_volumes_destroy(jb_vector_t *records) {
  for (size_t i = 0; i < jb_vector_size(records); ++i)
    destroy_volume(jb_vector_at(records, i));
  jb_vector_destroy(records);
}

void jh_bootsel_volumes_pop(jb_vector_t *records) {
  const size_t size = jb_vector_size(records);
  destroy_volume(jb_vector_at(records, size - 1));
  (void)jb_vector_erase(records, size - 1, 1);
}

hal_status_t jh_bootsel_add(jb_vector_t *records, const char *path,
                            const char *mount, const char *guid,
                            const char *label, const char *filesystem) {
  jh_bootsel_volume_t volume = {0};
  if (label != NULL) {
    const jh_bootsel_label_t *known = jh_bootsel_label(label, strlen(label));
    if (known != NULL)
      volume.chip = known->chip;
  }
  const char *values[] = {path, mount, guid, label, filesystem};
  jb_string_t *fields[] = {&volume.path, &volume.mount, &volume.volume_guid,
                           &volume.label, &volume.filesystem};
  hal_status_t status = HAL_OK;
  for (size_t i = 0; i < COUNTOF(fields) && status == HAL_OK; ++i) {
    status = jb_string_init(fields[i], jb_heap_allocator());
    if (status == HAL_OK && values[i] != NULL)
      status = jb_string_assign(fields[i], values[i], strlen(values[i]));
  }
  if (status == HAL_OK)
    status = jb_vector_append(records, &volume, 1);
  if (status != HAL_OK)
    destroy_volume(&volume);
  return status;
}

const jh_bootsel_label_t jh_bootsel_labels[] = {
    {"RPI-RP2", JH_BOOTSEL_CHIP_RP2040},
    {"RP2350", JH_BOOTSEL_CHIP_RP2350},
    {"RPI-RP2350", JH_BOOTSEL_CHIP_RP2350}};

const jh_bootsel_label_t *jh_bootsel_label(const char *text, size_t length) {
  for (size_t i = 0; i < COUNTOF(jh_bootsel_labels); ++i) {
    const jh_bootsel_label_t *label = &jh_bootsel_labels[i];
    if (length == strlen(label->name) && memcmp(label->name, text, length) == 0)
      return label;
  }
  return NULL;
}

hal_status_t jh_bootsel_check(const jh_bootsel_control_t *control,
                              uint32_t *timeout) {
  if (control && control->canceled && control->canceled(control->user))
    return HAL_ECANCELED;
  if (timeout) {
    const uint32_t remaining = control && control->remaining_ms
                                   ? control->remaining_ms(control->user)
                                   : UINT32_MAX;
    *timeout = remaining == UINT32_MAX ? 0 : remaining;
    if (remaining == 0)
      return HAL_ETIMEOUT;
  }
  return HAL_OK;
}

hal_status_t jh_bootsel_scan(const jh_bootsel_control_t *control,
                             jb_vector_t *records) {
  if (records == NULL)
    return HAL_EINVAL;
  jb_vector_t next = {0};
  hal_status_t status = jh_bootsel_volumes_init(&next);
  uint32_t timeout;
  if (status == HAL_OK)
    status = jh_bootsel_check(control, &timeout);
  if (status == HAL_OK)
    status = jh_bootsel_host_scan(control, &next);
  if (status == HAL_OK) {
    jb_vector_t previous = *records;
    *records = next;
    next = previous;
  }
  jh_bootsel_volumes_destroy(&next);
  return status;
}

static bool same_field(const jb_string_t *a, const jb_string_t *b) {
  return strcmp(jb_string_data(a), jb_string_data(b)) == 0;
}

const jh_bootsel_volume_t *jh_bootsel_current(const jb_vector_t *records,
                                              const jh_bootsel_volume_t *want,
                                              const char *mount) {
#ifdef __linux__
  /* lsblk labels outlive device nodes during unplug. An observation without
   * the original node cannot authorize a later instance at the same path. */
  if (!want->device ||
      (jb_string_size(&want->path) ? !want->node : !want->mount_id))
    return NULL;
#endif
  const jh_bootsel_volume_t *result = NULL;
  for (size_t i = 0; i < jb_vector_size(records); ++i) {
    const jh_bootsel_volume_t *volume = jb_vector_const_at(records, i);
    if (want->chip && volume->chip && want->chip != volume->chip)
      continue;
    if (jb_string_size(&want->path)) {
      if (jb_string_size(&volume->path)) {
        if (!same_field(&volume->path, &want->path) ||
            !same_field(&volume->volume_guid, &want->volume_guid) ||
            !same_field(&volume->label, &want->label) ||
            (want->node && want->node != volume->node))
          continue;
      } else {
#ifdef __linux__
        /* After udisksctl mounts a block, lsblk may disappear while its
         * mountpoint is already visible. Tie that path to the observed node. */
        if (!volume->mount_id || volume->device != want->device ||
            !jh_bootsel_linux_same_block(want))
          continue;
#else
        continue;
#endif
      }
    } else if (!jb_string_size(&want->mount) ||
               !same_field(&volume->mount, &want->mount)) {
      continue;
    }
    if ((mount && strcmp(mount, jb_string_data(&volume->mount)) != 0) ||
        (want->device != volume->device) ||
        (want->mount_id && want->mount_id != volume->mount_id))
      continue;
    if (result != NULL)
      return NULL;
    result = volume;
  }
  return result;
}

hal_status_t jh_bootsel_mount(const jh_bootsel_control_t *control,
                              const jh_bootsel_volume_t *block,
                              jb_string_t *mount) {
  if (block == NULL || mount == NULL)
    return HAL_EINVAL;
  jb_vector_t records = {0};
  hal_status_t status = jh_bootsel_volumes_init(&records);
  if (status == HAL_OK)
    status = jh_bootsel_scan(control, &records);
  const jh_bootsel_volume_t *volume = NULL;
  if (status == HAL_OK) {
    volume = jh_bootsel_current(
        &records, block,
        jb_string_size(&block->mount) ? jb_string_data(&block->mount) : NULL);
    if (volume == NULL)
      status = HAL_ENOENT;
  }
  if (status == HAL_OK && !jb_string_size(&volume->mount)) {
    status = jh_bootsel_host_mount(control, volume);
    if (status == HAL_OK)
      status = jh_bootsel_scan(control, &records);
    if (status == HAL_OK) {
      volume = jh_bootsel_current(&records, block, NULL);
      if (volume == NULL || !jb_string_size(&volume->mount))
        status = HAL_ENOENT;
    }
  }
  if (status == HAL_OK)
    status = jb_string_assign(mount, jb_string_data(&volume->mount),
                              jb_string_size(&volume->mount));
  jh_bootsel_volumes_destroy(&records);
  return status;
}

bool jh_bootsel_filename(const char *filename) {
  if (filename == NULL || !*filename)
    return false;
  /* The host FAT driver refuses these long-name characters, and both Linux
   * vfat and Windows refuse or drop a trailing space or dot. */
  const size_t length = strlen(filename);
  if (filename[length - 1] == ' ' || filename[length - 1] == '.')
    return false;
  for (size_t i = 0; i < length;) {
    uint32_t scalar = 0;
    size_t width = 0;
    if (jb_utf8_decode(filename + i, length - i, &scalar, &width) != HAL_OK ||
        scalar < 0x20u ||
        (scalar < 0x80u && strchr("\"*/:<>?\\|", (int)scalar)))
      return false;
    i += width;
  }
#ifdef _WIN32
  return jh_bootsel_windows_filename(filename);
#else
  return true;
#endif
}

hal_status_t jh_bootsel_copy(const jh_bootsel_control_t *control,
                             const jh_bootsel_volume_t *selected,
                             const char *mount, const char *filename,
                             const void *bytes, size_t size) {
  if (selected == NULL || mount == NULL || !*mount ||
      !jh_bootsel_filename(filename) || bytes == NULL || size == 0)
    return HAL_EINVAL;
  jb_vector_t records = {0};
  hal_status_t status = jh_bootsel_volumes_init(&records);
  if (status == HAL_OK)
    status = jh_bootsel_scan(control, &records);
  if (status == HAL_OK) {
    const jh_bootsel_volume_t *volume =
        jh_bootsel_current(&records, selected, mount);
    status = volume == NULL ? HAL_ENOENT
                            : jh_bootsel_host_write(control, volume, filename,
                                                    bytes, size);
  }
  jh_bootsel_volumes_destroy(&records);
  return status;
}

#if !defined(__linux__) && !defined(_WIN32)
hal_status_t jh_bootsel_host_scan(const jh_bootsel_control_t *control,
                                  jb_vector_t *records) {
  (void)control;
  (void)records;
  return HAL_EUNSUPPORTED;
}
hal_status_t jh_bootsel_host_mount(const jh_bootsel_control_t *control,
                                   const jh_bootsel_volume_t *block) {
  (void)control;
  (void)block;
  return HAL_EUNSUPPORTED;
}
hal_status_t jh_bootsel_host_write(const jh_bootsel_control_t *control,
                                   const jh_bootsel_volume_t *volume,
                                   const char *filename, const void *bytes,
                                   size_t size) {
  (void)control;
  (void)volume;
  (void)filename;
  (void)bytes;
  (void)size;
  return HAL_EUNSUPPORTED;
}
#endif
