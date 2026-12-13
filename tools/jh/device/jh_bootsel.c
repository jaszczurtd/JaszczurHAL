#include "jh_bootsel.h"

#include "hal/system/hal_system.h"
#include "jh_json_file.h"
#include "jh_python_repr.h"
#include "jh_uf2.h"
#include <jb/filesystem.h>
#include <jb/map.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { FLAG_NOT_MAIN_FLASH = 0x1, FLAG_FILE_CONTAINER = 0x1000 };
#define NO_FAMILY UINT64_MAX

typedef struct {
  uint64_t family;
  uint32_t number;
} sequence_t;

typedef struct {
  uint32_t declared;
  size_t seen;
} group_t;

static int compare_family(const void *left, const void *right, void *context) {
  (void)context;
  const uint64_t a = *(const uint64_t *)left, b = *(const uint64_t *)right;
  return (a > b) - (a < b);
}

static int compare_sequence(const void *left, const void *right,
                            void *context) {
  const sequence_t *a = left, *b = right;
  const int family = compare_family(&a->family, &b->family, context);
  return family ? family : (a->number > b->number) - (a->number < b->number);
}

/* The RP2350 absolute ignore block is outside the numbered family groups. */
static bool absolute_ignore(const uint8_t *block, uint32_t flags,
                            uint32_t payload, uint32_t number,
                            uint32_t declared, uint32_t family) {
  if (family != UINT32_C(0xe48bff57) ||
      flags != (JH_UF2_FLAG_FAMILY | JH_UF2_FLAG_EXTENSION) ||
      payload != JH_UF2_RP_PAGE_SIZE || number != 0u || declared != 2u ||
      !jh_uf2_rp2_ignored(block))
    return false;
  for (size_t i = JH_UF2_DATA_OFFSET;
       i < JH_UF2_DATA_OFFSET + JH_UF2_RP_PAGE_SIZE; ++i)
    if (block[i] != 0xef)
      return false;
  return true;
}

static jh_bootsel_chip_t uf2_chip(uint32_t family) {
  /* RP2040 accepts only its own family. RP2350 also handles ABSOLUTE,
   * DATA and additional IDs by consulting its flash partition table. */
  return family == UINT32_C(0xe48bff56) ? JH_BOOTSEL_CHIP_RP2040
                                        : JH_BOOTSEL_CHIP_RP2350;
}

static hal_status_t invalid_image(jh_failure_t *failure, const char *file,
                                  const char *detail) {
  return jh_fail(failure, HAL_EPROTO, 6,
                 JH_PARTS(jh_span("invalid or incomplete UF2 artifact "),
                          jh_span(file), jh_span(": "), jh_span(detail)));
}

static hal_status_t validate_blocks(const char *file,
                                    const jb_file_data_t *image,
                                    unsigned *chips, jh_failure_t *failure) {
  char detail[144] = "";
  const size_t count = image->length / JH_UF2_BLOCK_SIZE;
  jb_map_t groups = {0}, seen = {0};
  jb_vector_t family_order = {0};
  const jb_allocator_t *heap = jb_heap_allocator();
  hal_status_t status = jb_map_init(&groups, sizeof(uint64_t), sizeof(group_t),
                                    compare_family, NULL, heap);
  if (status == HAL_OK)
    status = jb_map_init(&seen, sizeof(sequence_t), sizeof(bool),
                         compare_sequence, NULL, heap);
  if (status == HAL_OK)
    status = jb_vector_init(&family_order, sizeof(uint64_t), heap);
  bool globally_numbered = true;
  bool programmable = false;
  unsigned boot_chips = 0;
  for (size_t i = 0; i < count && status == HAL_OK && !*detail; ++i) {
    const uint8_t *block = image->data + i * JH_UF2_BLOCK_SIZE;
    const uint32_t flags = jh_load_le32(block + 8);
    const uint32_t payload = jh_load_le32(block + 16);
    const uint32_t number = jh_load_le32(block + 20);
    const uint32_t declared = jh_load_le32(block + 24);
    const uint32_t family = jh_load_le32(block + 28);
    if (!jh_uf2_has_magic(block))
      (void)snprintf(detail, sizeof detail, "block %zu has invalid UF2 magic",
                     i);
    else if (!payload || payload > JH_UF2_PAYLOAD_MAX)
      (void)snprintf(detail, sizeof detail,
                     "block %zu has invalid payload size %lu", i,
                     (unsigned long)payload);
    else if (!declared || number >= declared)
      (void)snprintf(detail, sizeof detail,
                     "block %zu has invalid sequence number %lu", i,
                     (unsigned long)number);
    else if (absolute_ignore(block, flags, payload, number, declared, family))
      globally_numbered = false;
    else {
      const sequence_t key = {.family = flags & JH_UF2_FLAG_FAMILY ? family
                                                                   : NO_FAMILY,
                              .number = number};
      void *entry = NULL;
      status = jb_map_find(&groups, &key.family, &entry);
      if (status == HAL_ENOENT) {
        const group_t group = {declared, 1};
        status = jb_map_insert(&groups, &key.family, &group);
        if (status == HAL_OK)
          status = jb_vector_append(&family_order, &key.family, 1);
      } else if (status == HAL_OK) {
        group_t *group = entry;
        if (group->declared != declared)
          (void)snprintf(detail, sizeof detail,
                         "block %zu changes its UF2 group block count", i);
        ++group->seen;
      }
      if (status == HAL_OK && !*detail) {
        const bool present = true;
        status = jb_map_insert(&seen, &key, &present);
        if (status == HAL_EEXIST) {
          (void)snprintf(detail, sizeof detail,
                         "block %zu duplicates sequence number %lu", i,
                         (unsigned long)number);
          status = HAL_OK;
        }
      }
      if (declared != count)
        globally_numbered = false;
      /* The ROM skips these blocks, so they cannot make an image. */
      if (!(flags & (FLAG_NOT_MAIN_FLASH | FLAG_FILE_CONTAINER)) &&
          (payload != JH_UF2_RP_PAGE_SIZE || !jh_uf2_rp2_ignored(block))) {
        programmable = true;
        /* Both ROMs require a tagged 256-byte page. */
        if ((flags & JH_UF2_FLAG_FAMILY) && payload == JH_UF2_RP_PAGE_SIZE)
          boot_chips |= (unsigned)uf2_chip(family);
      }
    }
  }
  if (status == HAL_OK && !*detail && !programmable)
    (void)snprintf(detail, sizeof detail,
                   "artifact has no programmable UF2 blocks");
  if (status == HAL_OK && !*detail && globally_numbered &&
      jb_map_size(&groups) > 1u) {
    /* Every sequence is < count. Distinct indices then prove completeness. */
    jb_vector_t bits = {0};
    status = jb_vector_init(&bits, 1, heap);
    if (status == HAL_OK)
      status = jb_vector_resize(&bits, (count + 7u) / 8u);
    uint8_t *used = jb_vector_data(&bits);
    for (size_t i = 0; status == HAL_OK && i < count; ++i) {
      const uint32_t n = jh_load_le32(image->data + i * JH_UF2_BLOCK_SIZE + 20);
      const uint8_t bit = (uint8_t)(1u << (n % 8u));
      if ((used[n / 8u] & bit) != 0) {
        (void)snprintf(detail, sizeof detail,
                       "merged UF2 duplicates global sequence number %lu",
                       (unsigned long)n);
        break;
      }
      used[n / 8u] |= bit;
    }
    jb_vector_destroy(&bits);
  } else {
    for (size_t i = 0;
         status == HAL_OK && !*detail && i < jb_vector_size(&family_order);
         ++i) {
      const uint64_t *family = jb_vector_const_at(&family_order, i);
      const void *entry;
      status = jb_map_find_const(&groups, family, &entry);
      if (status == HAL_OK) {
        const group_t *group = entry;
        if (group->seen != group->declared)
          (void)snprintf(
              detail, sizeof detail,
              "UF2 group 0x%08lx declares %lu blocks but contains %zu",
              (unsigned long)(uint32_t)*family, (unsigned long)group->declared,
              group->seen);
      }
    }
  }
  jb_vector_destroy(&family_order);
  jb_map_destroy(&seen);
  jb_map_destroy(&groups);
  if (chips && status == HAL_OK && !*detail)
    *chips = boot_chips;
  return status != HAL_OK ? jh_fail_storage(failure, status)
         : *detail        ? invalid_image(failure, file, detail)
                          : HAL_OK;
}

static hal_status_t read_image(const char *file, size_t max_bytes,
                               jb_file_data_t *image, unsigned *chips,
                               jh_failure_t *failure) {
  jb_fs_info_t info;
  hal_status_t status = jb_fs_status(file, true, &info);
  if (status == HAL_OK && info.kind != JB_FS_REGULAR)
    return invalid_image(failure, file, "expected a regular file");
  if (status == HAL_OK) {
    if (info.size == 0)
      return invalid_image(failure, file, "artifact is empty");
    char detail[112];
    if (info.size > max_bytes) {
      (void)snprintf(detail, sizeof detail,
                     "size %llu exceeds the %zu-byte snapshot limit",
                     (unsigned long long)info.size, max_bytes);
      return invalid_image(failure, file, detail);
    }
    if (info.size % JH_UF2_BLOCK_SIZE) {
      (void)snprintf(detail, sizeof detail,
                     "size %llu is not a multiple of 512 bytes",
                     (unsigned long long)info.size);
      return invalid_image(failure, file, detail);
    }
    status = jb_file_read(file, (size_t)info.size, image);
    if (status == HAL_EOVERFLOW ||
        (status == HAL_OK && image->length != info.size)) {
      jb_file_release(image);
      return invalid_image(failure, file,
                           "artifact changed while it was being validated");
    }
  }
  if (status != HAL_OK)
    return jh_fail(
        failure, status, 6,
        JH_PARTS(jh_span("cannot read UF2 artifact "), jh_span(file)));
  status = validate_blocks(file, image, chips, failure);
  if (status != HAL_OK)
    jb_file_release(image);
  return status;
}

hal_status_t jh_bootsel_image(const char *file, size_t max_bytes,
                              jb_file_data_t *image, jh_failure_t *failure) {
  return read_image(file, max_bytes, image, NULL, failure);
}

typedef struct {
  size_t index;
  jb_string_t key;
} sorted_row_t;

static hal_status_t selection_key(jb_json_span_t input, jb_string_t *key) {
  jb_json_span_t text;
  if (!jh_python_strip(input, &text))
    return HAL_EPROTO;
  while (text.length && (text.data[text.length - 1] == '/' ||
                         text.data[text.length - 1] == '\\'))
    --text.length;
  return jh_python_casefold(text, key);
}

static hal_status_t matches_selection(const jh_bootsel_volume_t *row,
                                      const jb_string_t *selected,
                                      bool *match) {
  *match = false;
  jb_string_t key = {0};
  hal_status_t status = jb_string_init(&key, jb_heap_allocator());
  const jb_string_t *fields[] = {&row->path, &row->volume_guid, &row->mount};
  for (size_t i = 0; i < COUNTOF(fields) && status == HAL_OK && !*match; ++i) {
    status = selection_key(jh_string_span(fields[i]), &key);
    *match = status == HAL_OK && key.length &&
             jh_span_equal(jh_string_span(&key), jh_string_span(selected));
  }
  jb_string_destroy(&key);
  return status;
}

static bool in_snapshot(const jh_bootsel_volume_t *row,
                        const jb_vector_t *before) {
  for (size_t i = 0; i < jb_vector_size(before); ++i) {
    const jh_bootsel_volume_t *old = jb_vector_const_at(before, i);
    if (row->path.length && old->path.length) {
      if (jh_span_equal(jh_string_span(&old->path), jh_string_span(&row->path)))
        return true;
    } else if (old->mount.length && jh_span_equal(jh_string_span(&old->mount),
                                                  jh_string_span(&row->mount)))
      return true;
  }
  return false;
}

static int order_rows(const void *left, const void *right) {
  const sorted_row_t *a = left, *b = right;
  const int order =
      jh_span_compare(jh_string_span(&a->key), jh_string_span(&b->key));
  return order ? order : (a->index > b->index) - (a->index < b->index);
}

void jh_bootsel_selection_destroy(jh_bootsel_selection_t *selection) {
  jh_list_destroy(&selection->candidates);
  jb_vector_destroy(&selection->rows);
}

/* pathlib orders paths by component. In /a/b and /a-b the common
 * component "a" ends before the '-', although '/' sorts after '-'.
 * The Windows backend lists uppercase drive roots. */
static int compare_mounts(const void *left, const void *right) {
  const char *a = jb_string_data(left), *b = jb_string_data(right);
  while (*a && *a == *b) {
    ++a;
    ++b;
  }
  if (!*a || !*b)
    return (unsigned char)*a - (unsigned char)*b;
  if (*a == '/')
    return -1;
  if (*b == '/')
    return 1;
  return (unsigned char)*a - (unsigned char)*b;
}

hal_status_t jh_bootsel_select(const jb_vector_t *records,
                               const char *selected_id,
                               const jb_vector_t *before,
                               jh_bootsel_selection_t *selection) {
  jb_string_t selected = {0};
  jb_vector_t sorted = {0}, unmounted = {0};
  const jb_allocator_t *heap = jb_heap_allocator();
  hal_status_t status = jb_vector_init(&selection->rows, sizeof(size_t), heap);
  if (status == HAL_OK)
    status = jh_list_init(&selection->candidates);
  if (status == HAL_OK)
    status = jb_vector_init(&sorted, sizeof(sorted_row_t), heap);
  if (status == HAL_OK)
    status = jh_list_init(&unmounted);
  if (status == HAL_OK)
    status = jb_string_init(&selected, heap);
  const bool explicit_id = selected_id && *selected_id;
  if (status == HAL_OK && explicit_id)
    status = selection_key(jh_span(selected_id), &selected);
  for (size_t i = 0; status == HAL_OK && i < jb_vector_size(records); ++i) {
    const jh_bootsel_volume_t *row = jb_vector_const_at(records, i);
    bool keep;
    if (explicit_id)
      status = matches_selection(row, &selected, &keep);
    else
      keep = !in_snapshot(row, before);
    if (status != HAL_OK || !keep)
      continue;
    if (row->mount.length) {
      const jb_json_span_t mount = jh_string_span(&row->mount);
      if (!jh_list_contains(&selection->candidates, mount))
        status = jh_list_push(&selection->candidates, mount);
    } else if (row->path.length)
      status = jh_list_push(&unmounted, jh_string_span(&row->path));
    const jb_string_t *name = row->mount.length         ? &row->mount
                              : row->volume_guid.length ? &row->volume_guid
                                                        : &row->path;
    sorted_row_t item = {.index = i};
    if (status == HAL_OK)
      status = jb_string_init(&item.key, heap);
    if (status == HAL_OK)
      status = jh_python_casefold(jh_string_span(name), &item.key);
    if (status == HAL_OK)
      status = jb_vector_append(&sorted, &item, 1);
    if (status != HAL_OK)
      jb_string_destroy(&item.key);
  }
  if (jb_vector_size(&sorted) > 1)
    qsort(jb_vector_data(&sorted), jb_vector_size(&sorted),
          sizeof(sorted_row_t), order_rows);
  for (size_t i = 0; i < jb_vector_size(&sorted); ++i) {
    sorted_row_t *item = jb_vector_at(&sorted, i);
    if (status == HAL_OK)
      status = jb_vector_append(&selection->rows, &item->index, 1);
    jb_string_destroy(&item->key);
  }
  if (jb_vector_size(&selection->candidates) > 1)
    qsort(jb_vector_data(&selection->candidates),
          jb_vector_size(&selection->candidates), sizeof(jb_string_t),
          compare_mounts);
  for (size_t i = 0; status == HAL_OK && i < jb_vector_size(&unmounted); ++i)
    status = jh_list_push(&selection->candidates,
                          jh_string_span(jh_list_at(&unmounted, i)));
  jb_string_destroy(&selected);
  jh_list_destroy(&unmounted);
  jb_vector_destroy(&sorted);
  return status;
}

hal_status_t jh_bootsel_touch(const jh_bootsel_line_ops_t *ops,
                              const char *name, bool windows) {
  jb_serial_t *port = NULL;
  hal_status_t status = ops->open(name, 1200u, &port);
  if (status != HAL_OK)
    return status;
  status = ops->set_lines(port, true, true);
  if (status == HAL_OK) {
    ops->sleep_ms(50);
    status = ops->set_lines(port, false, true);
  }
  if (status == HAL_OK)
    ops->sleep_ms(50);
  ops->close(port);
  /* USB can disconnect before the line-control call returns. */
  return windows || status == HAL_ENOENT || status == HAL_EIO ? HAL_OK : status;
}

static hal_status_t touch_port(const char *device) {
  const jh_bootsel_line_ops_t ops = {jb_serial_open, jb_serial_set_lines,
                                     jb_serial_close, hal_delay_ms};
  jb_string_t name = {0};
  hal_status_t status = jb_string_init(&name, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_serial_open_name(NULL, device, &name);
  if (status == HAL_OK)
    status = jh_bootsel_touch(&ops, jb_string_data(&name),
                              jh_serial_platform(NULL) == JH_SERIAL_WINDOWS);
  jb_string_destroy(&name);
  return status;
}

static hal_status_t check_cancel(const jh_bootsel_options_t *options,
                                 jh_failure_t *failure) {
  return options->canceled && options->canceled(options->user)
             ? jh_fail_text(failure, HAL_ECANCELED, 130, "UF2 upload canceled")
             : HAL_OK;
}

static hal_status_t before_operation(const jh_bootsel_options_t *options,
                                     bool touch, const char *path,
                                     jh_failure_t *failure) {
  hal_status_t status = check_cancel(options, failure);
  if (status == HAL_OK && options->progress) {
    status = options->progress(options->user, touch, path);
    if (status != HAL_OK && failure->status == HAL_OK)
      (void)jh_fail_text(failure, status, 3,
                         "cannot report UF2 upload progress");
  }
  return status == HAL_OK ? check_cancel(options, failure) : status;
}

static hal_status_t check_and_touch(const jh_bootsel_host_t *host,
                                    const jh_bootsel_options_t *options,
                                    jh_failure_t *failure) {
  jb_string_t resolved = {0};
  jb_vector_t ports = {0};
  hal_status_t status = jb_string_init(&resolved, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_serial_records_init(&ports);
  /* Reporting to a pipe or console can block. Resolve and match the actual
   * device after reporting, directly before opening it at 1200 bps. */
  if (status == HAL_OK)
    status = before_operation(options, true, options->port, failure);
  if (status == HAL_OK && options->expected) {
    size_t index;
    jh_serial_match_t match;
    jh_serial_decision_t decision;
    status =
        jh_serial_check(host->serial, options->port, options->expected, true,
                        &resolved, &ports, &index, &match, &decision);
    if (status == HAL_OK && decision != JH_PORT_ACCEPTED)
      status = HAL_ECONFIG;
    if (status != HAL_OK)
      (void)jh_fail(failure, status, 4,
                    JH_PARTS(jh_span("refusing bootloader touch on unavailable "
                                     "or unverified port: "),
                             jh_span(options->port)));
  }
  if (status == HAL_OK) {
    const char *port =
        resolved.length ? jb_string_data(&resolved) : options->port;
    status = check_cancel(options, failure);
    if (status == HAL_OK)
      status = host->touch(port);
    if (status != HAL_OK && failure->status == HAL_OK)
      (void)jh_fail(failure, status, 6,
                    JH_PARTS(jh_span("1200-bps bootloader touch failed on "),
                             jh_span(port)));
  }
  jh_serial_records_destroy(&ports);
  jb_string_destroy(&resolved);
  return status;
}

static hal_status_t selection_failure(const jh_bootsel_selection_t *selection,
                                      jh_failure_t *failure) {
  const size_t count = jb_vector_size(&selection->candidates);
  if (count < 2)
    return jh_fail_text(failure, HAL_ENOENT, 4,
                        count ? "BOOTSEL drive found but could not be mounted"
                              : "BOOTSEL drive not found");
  jb_string_t text = {0};
  hal_status_t status = jb_string_init(&text, jb_heap_allocator());
  jh_put(&text, &status, "multiple BOOTSEL drives found; refusing to guess");
  for (size_t i = 0; status == HAL_OK && i < count; ++i) {
    jh_put(&text, &status, "\n  ");
    jh_put_span(&text, &status,
                jh_string_span(jh_list_at(&selection->candidates, i)));
  }
  status = status == HAL_OK
               ? jh_fail_text(failure, HAL_EBUSY, 4, jb_string_data(&text))
               : jh_fail_storage(failure, status);
  jb_string_destroy(&text);
  return status;
}

typedef struct {
  const jh_bootsel_options_t *options;
  uint32_t started;
} discovery_time_t;

static bool discovery_canceled(void *user) {
  const jh_bootsel_options_t *options =
      ((const discovery_time_t *)user)->options;
  return options->canceled && options->canceled(options->user);
}

static uint32_t remaining_ms(void *user) {
  const discovery_time_t *time = user;
  const uint32_t now = hal_millis(), timeout = time->options->timeout_ms;
  if (hal_elapsed_u32(now, time->started, timeout))
    return 0;
  return timeout - (uint32_t)(now - time->started);
}

/* No lexical normalization: the final component is that of the source path
 * the caller opened, including for a symbolic link. Reject a name the drive
 * cannot hold before any device operation, so a refused copy never leaves a
 * board waiting in its bootloader. */
static hal_status_t destination_name(const char *file, jb_string_t *name,
                                     jh_failure_t *failure) {
  size_t size = strlen(file);
  hal_status_t status = jb_string_resize(name, size, '\0');
  if (status == HAL_OK)
    status = jb_fs_path_filename(file, jb_string_mutable_data(name), size + 1,
                                 &size);
  /* The required size counts the terminating NUL. */
  if (status == HAL_OK)
    status = jb_string_resize(name, size - 1, '\0');
  if (status != HAL_OK)
    return status;
  if (!jh_bootsel_filename(jb_string_data(name)))
    return jh_fail(failure, HAL_EINVAL, 6,
                   JH_PARTS(jh_span("UF2 file name cannot be created on a "
                                    "BOOTSEL drive: "),
                            jh_string_span(name)));
  return HAL_OK;
}

static hal_status_t
copy_image(const jh_bootsel_host_t *host, const jh_bootsel_control_t *control,
           const jh_bootsel_options_t *options, const jh_bootsel_volume_t *row,
           const char *mount, const char *name, const jb_file_data_t *image,
           jb_string_t *destination, jh_failure_t *failure) {
  hal_status_t status = jh_path_join(mount, name, destination);
  if (status == HAL_OK)
    status =
        before_operation(options, false, jb_string_data(destination), failure);
  if (status == HAL_OK) {
    status = host->copy(control, row, mount, name, image->data, image->length);
    if (status != HAL_OK && status != HAL_ECANCELED && status != HAL_ETIMEOUT) {
      const char *reason =
          (status == HAL_EPERM
               ? "BOOTSEL drive is read-only or access was denied"
           : status == HAL_ENOENT ? "BOOTSEL drive disappeared during UF2 copy"
                                  : "UF2 copy failed");
      (void)jh_fail(failure, status, 6,
                    JH_PARTS(jh_span(reason), jh_span(": "),
                             jh_span(hal_status_to_string(status))));
    }
  }
  return status;
}

static hal_status_t discover_and_copy(
    const jh_bootsel_host_t *host, const jh_bootsel_control_t *control,
    const jh_bootsel_options_t *options, const jb_vector_t *before,
    const char *name, const jb_file_data_t *image, unsigned chips,
    jb_string_t *destination, jh_failure_t *failure) {
  for (;;) {
    jb_vector_t records = {0};
    jb_string_t mount = {0};
    jh_bootsel_selection_t selection = {0};
    hal_status_t status = jh_bootsel_volumes_init(&records);
    if (status == HAL_OK)
      status = jb_string_init(&mount, jb_heap_allocator());
    if (status == HAL_OK)
      status = host->scan(control, &records);
    if (status == HAL_OK)
      status =
          jh_bootsel_select(&records, options->selected_id, before, &selection);
    if (status == HAL_OK)
      status = check_cancel(options, failure);
    bool retry = false;
    const size_t count = jb_vector_size(&selection.candidates);
    if (status == HAL_OK && count == 1 &&
        jb_vector_size(&selection.rows) == 1) {
      const size_t *index = jb_vector_const_at(&selection.rows, 0);
      const jh_bootsel_volume_t *row = jb_vector_const_at(&records, *index);
      if (row->chip && !(chips & (unsigned)row->chip)) {
        const char *chip =
            row->chip == JH_BOOTSEL_CHIP_RP2040 ? "RP2040" : "RP2350";
        status = jh_fail(
            failure, HAL_EINVAL, 4,
            JH_PARTS(jh_span("UF2 artifact has no programmable "),
                     jh_span(chip), jh_span(" blocks for BOOTSEL volume "),
                     jh_string_span(jh_list_at(&selection.candidates, 0))));
      }
      const char *path = jb_string_data(&row->mount);
      if (status == HAL_OK && !row->mount.length) {
        status = host->mount(control, row, &mount);
        path = status == HAL_OK ? jb_string_data(&mount) : NULL;
        /* A drive may still be mounting. Restart from a fresh inventory. */
        if (status == HAL_EPERM)
          status = jh_fail_text(failure, status, 4,
                                "permission denied mounting BOOTSEL drive");
        if (status == HAL_ENOENT || status == HAL_EIO || status == HAL_EBUSY)
          status = HAL_OK;
      }
      if (status == HAL_OK && path && *path)
        status = copy_image(host, control, options, row, path, name, image,
                            destination, failure);
      else if (status == HAL_OK)
        retry = true;
    } else if (status == HAL_OK && count == 1) {
      status = jh_fail_text(
          failure, HAL_EBUSY, 4,
          "multiple BOOTSEL devices claim one mount; refusing to guess");
    } else if (status == HAL_OK && count > 1)
      status = selection_failure(&selection, failure);
    else if (status == HAL_OK)
      retry = true;
    if (retry) {
      const uint32_t remaining =
          control->remaining_ms ? control->remaining_ms(control->user) : 0;
      if (remaining)
        hal_delay_ms(remaining < 100u ? remaining : 100u);
      status = check_cancel(options, failure);
      if (status == HAL_OK &&
          (!remaining || !control->remaining_ms(control->user)))
        status = selection_failure(&selection, failure);
    }
    jh_bootsel_selection_destroy(&selection);
    jb_string_destroy(&mount);
    jh_bootsel_volumes_destroy(&records);
    if (!retry || status != HAL_OK)
      return status;
  }
}

hal_status_t jh_bootsel_upload(const jh_bootsel_host_t *host,
                               const jh_bootsel_options_t *options,
                               jb_string_t *destination, size_t *bytes,
                               jh_failure_t *failure) {
  const jh_bootsel_host_t system = {jh_bootsel_scan, jh_bootsel_mount,
                                    jh_bootsel_copy, touch_port, NULL};
  if (!host)
    host = &system;
  jb_file_data_t image = {0};
  jb_vector_t before = {0};
  jb_string_t name = {0};
  unsigned chips = 0;
  /* Without a deadline discovery checks once, which cannot see a drive the
   * touch is about to create. */
  hal_status_t status =
      options->port && !options->timeout_ms
          ? jh_fail_text(failure, HAL_EINVAL, 2,
                         "BOOTSEL upload through a serial port requires a "
                         "positive timeout")
          : read_image(options->file,
                       options->max_bytes ? options->max_bytes
                                          : JH_BOOTSEL_MAX_BYTES,
                       &image, &chips, failure);
  if (status == HAL_OK)
    status = jb_string_init(&name, jb_heap_allocator());
  if (status == HAL_OK)
    status = destination_name(options->file, &name, failure);
  if (status == HAL_OK)
    status = jh_bootsel_volumes_init(&before);
  discovery_time_t time = {options, hal_millis()};
  const jh_bootsel_control_t control = {
      .canceled = discovery_canceled,
      .remaining_ms = options->timeout_ms ? remaining_ms : NULL,
      .user = &time};
  if (status == HAL_OK && options->port) {
    status = host->scan(&control, &before);
    if (status == HAL_OK && control.remaining_ms &&
        !control.remaining_ms(control.user))
      status = HAL_ETIMEOUT;
  }
  if (status == HAL_OK)
    status = check_cancel(options, failure);
  if (status == HAL_OK && options->port)
    status = check_and_touch(host, options, failure);
  if (status == HAL_OK) {
    time.started = hal_millis();
    status = discover_and_copy(host, &control, options, &before,
                               jb_string_data(&name), &image, chips,
                               destination, failure);
  }
  if (status == HAL_OK) {
    *bytes = image.length;
    hal_delay_ms(200);
  } else if (status == HAL_ECANCELED) {
    (void)jh_fail_text(failure, status, 130, "UF2 upload canceled");
  } else if (status == HAL_ETIMEOUT && failure->status == HAL_OK) {
    (void)jh_fail_text(failure, status, 4,
                       "timed out waiting for the BOOTSEL drive");
  } else if (failure->status == HAL_OK)
    (void)jh_fail(failure, status, 4,
                  JH_PARTS(jh_span("BOOTSEL operation failed: "),
                           jh_span(hal_status_to_string(status))));
  jh_bootsel_volumes_destroy(&before);
  jb_string_destroy(&name);
  jb_file_release(&image);
  return status;
}
