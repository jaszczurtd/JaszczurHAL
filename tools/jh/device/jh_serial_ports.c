#include "jh_failure.h"
#include "jh_json_file.h"
#include "jh_process_support.h"
#include "jh_python_repr.h"
#include "jh_serial.h"
#include <jb/file.h>
#include <jb/filesystem.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#ifdef __linux__
#include <linux/magic.h>
#include <stdio.h>
#include <sys/sysmacros.h>
#include <sys/vfs.h>
#endif
#endif

/* Largest sysfs attribute read; the kernel limits them to one page. */
#define SYSFS_TEXT_MAX (1024u * 1024u)
/* Levels of the sysfs walk of _serial_identity_metadata(). */
#define SYSFS_LEVELS 8u

jh_serial_platform_t jh_serial_platform(const jh_serial_source_t *source) {
  if (source != NULL && source->platform != JH_SERIAL_HOST)
    return source->platform;
#ifdef _WIN32
  return JH_SERIAL_WINDOWS;
#else
  return JH_SERIAL_LINUX;
#endif
}

const char *jh_serial_platform_name(jh_serial_platform_t platform) {
  return platform == JH_SERIAL_WINDOWS ? "windows" : "linux";
}

static const char *dev_root(const jh_serial_source_t *source) {
  return source != NULL && source->dev_root != NULL ? source->dev_root : "/dev";
}

static const char *sys_root(const jh_serial_source_t *source) {
  return source != NULL && source->sys_root != NULL ? source->sys_root : "/sys";
}

static jb_string_t *record_text(jh_serial_record_t *record, size_t index) {
  jb_string_t *fields[] = {
      &record->device,  &record->serial_number, &record->manufacturer,
      &record->product, &record->interface,     &record->location,
      &record->hwid,    &record->description,   &record->platform_identity};
  return index < COUNTOF(fields) ? fields[index] : NULL;
}

static hal_status_t record_init(jh_serial_record_t *record,
                                jh_serial_platform_t platform) {
  memset(record, 0, sizeof *record);
  record->platform = platform;
  hal_status_t status = jh_list_init(&record->aliases);
  for (size_t i = 0; status == HAL_OK && record_text(record, i) != NULL; ++i)
    status = jb_string_init(record_text(record, i), jb_heap_allocator());
  return status;
}

static void record_destroy(jh_serial_record_t *record) {
  for (size_t i = 0; record_text(record, i) != NULL; ++i)
    jb_string_destroy(record_text(record, i));
  jh_list_destroy(&record->aliases);
}

hal_status_t jh_serial_records_init(jb_vector_t *records) {
  return jb_vector_init(records, sizeof(jh_serial_record_t),
                        jb_heap_allocator());
}

static void records_clear(jb_vector_t *records) {
  for (size_t i = 0; i < jb_vector_size(records); ++i)
    record_destroy(jb_vector_at(records, i));
  jb_vector_clear(records);
}

void jh_serial_records_destroy(jb_vector_t *records) {
  records_clear(records);
  jb_vector_destroy(records);
}

static hal_status_t assign(jb_string_t *out, const char *text) {
  return jb_string_assign(out, text != NULL ? text : "",
                          text != NULL ? strlen(text) : 0);
}

/* The real path of an existing path, following every link. */
static hal_status_t real_path(const char *path, jb_string_t *out) {
  size_t required = 0;
  hal_status_t status = jb_fs_realpath(path, NULL, 0, &required);
  if (status != HAL_EOVERFLOW && status != HAL_OK)
    return status;
  char *buffer = malloc(required != 0 ? required : 1);
  if (buffer == NULL)
    return HAL_ENOMEM;
  status = jb_fs_realpath(path, buffer, required, &required);
  if (status == HAL_OK)
    status = assign(out, buffer);
  free(buffer);
  return status;
}

/* real_path() of a path that need not resolve: found tells whether it did,
 * and only running out of memory is a failure. */
static hal_status_t resolve_optional(const char *path, jb_string_t *out,
                                     bool *found) {
  const hal_status_t status = real_path(path, out);
  *found = status == HAL_OK;
  return status == HAL_ENOMEM ? status : HAL_OK;
}

static hal_status_t join(const char *directory, const char *name,
                         jb_string_t *out) {
  hal_status_t status = assign(out, directory);
  if (status == HAL_OK)
    status = jb_string_append(out, "/", 1);
  if (status == HAL_OK)
    status = jh_append(out, name);
  return status;
}

/* The final component of a POSIX path and its lexical parent. */
static const char *base_name(const char *path) {
  const char *slash = strrchr(path, '/');
  return slash != NULL ? slash + 1 : path;
}

static size_t parent_length(const char *path) {
  const char *slash = strrchr(path, '/');
  if (slash == NULL)
    return 0;
  return slash == path ? 1 : (size_t)(slash - path);
}

static bool tty_name(const char *name) {
  return strncmp(name, "ttyACM", 6) == 0 || strncmp(name, "ttyUSB", 6) == 0;
}

typedef struct {
  const char *directory;
  jb_vector_t *names;
} listing_t;

static hal_status_t collect_name(void *context, const char *name,
                                 const jb_fs_info_t *info) {
  (void)info;
  listing_t *listing = context;
  return jh_list_push(listing->names, jh_span(name));
}

/* The entry names of a directory for glob(), sorted; a missing directory
 * has none. Names that are not UTF-8 are skipped, as the patterns of UTF-8
 * text match none of them, and so is the rest of a directory that fails
 * while it is read (udev removes /dev/serial/by-id with the last port), as
 * glob() ignores OSError. Only running out of memory is a failure. */
static hal_status_t list_names(const char *directory, jb_vector_t *names) {
  jb_fs_info_t info = {0};
  if (jb_fs_status(directory, true, &info) != HAL_OK ||
      info.kind != JB_FS_DIRECTORY)
    return HAL_OK;
  listing_t listing = {directory, names};
  hal_status_t status = jb_fs_list_utf8(directory, collect_name, &listing);
  if (status != HAL_ENOMEM)
    status = HAL_OK;
  if (status == HAL_OK)
    jh_list_sort(names);
  return status;
}

static bool exists(const char *path) {
  jb_fs_info_t info = {0};
  return jb_fs_status(path, true, &info) == HAL_OK;
}

/* list reports bare names for by-id links. Resolve those names in the same
 * directory when checking or opening a port, independently of the caller's
 * working directory. Other relative paths keep their usual meaning. */
static hal_status_t linux_port_path(const jh_serial_source_t *source,
                                    const char *port, jb_string_t *out) {
  if (*port && !strchr(port, '/') && strcmp(port, ".") && strcmp(port, "..")) {
    hal_status_t status =
        jh_join(out, JH_PARTS(jh_span(dev_root(source)),
                              jh_span("/serial/by-id/"), jh_span(port)));
    if (status != HAL_OK)
      return status;
    jb_fs_info_t info = {0};
    if (jb_fs_status(jb_string_data(out), false, &info) == HAL_OK &&
        info.kind == JB_FS_LINK)
      return HAL_OK;
  }
  return assign(out, port);
}

/* A device that can be a Linux serial port, also through links: a tty or a
 * pseudo-terminal, never a regular file or a directory. */
static bool device_node(const char *path) {
#ifdef _WIN32
  jb_fs_info_t info = {0};
  return jb_fs_status(path, true, &info) == HAL_OK && info.kind == JB_FS_OTHER;
#else
  struct stat info;
  if (stat(path, &info) != 0 || !S_ISCHR(info.st_mode))
    return false;
#ifdef __linux__
  /* Slave PTYs live in devpts and have no individual sysfs entry. Opening a
   * hardware TTY merely to check it can toggle the device's control lines. */
  struct statfs fs;
  if (info.st_rdev == makedev(5, 2)) /* ptmx allocates new PTYs. */
    return false;
  if (statfs(path, &fs) == 0 && fs.f_type == DEVPTS_SUPER_MAGIC)
    return true;
  char subsystem[80];
  (void)snprintf(subsystem, sizeof subsystem, "/sys/dev/char/%u:%u/subsystem",
                 major(info.st_rdev), minor(info.st_rdev));
  struct stat device_class, tty_class;
  return stat(subsystem, &device_class) == 0 &&
         stat("/sys/class/tty", &tty_class) == 0 &&
         device_class.st_dev == tty_class.st_dev &&
         device_class.st_ino == tty_class.st_ino;
#else
  return true;
#endif
#endif
}

/* serial_candidate_paths(): the existing ttyACM* and ttyUSB* entries of /dev
 * and the real paths of the by-id links whose target is named so. */
static hal_status_t candidate_paths(const jh_serial_source_t *source,
                                    jb_vector_t *paths) {
  const char *dev = dev_root(source);
  jb_vector_t names = {0};
  jb_string_t path = {0}, resolved = {0}, by_id = {0};
  hal_status_t status = jh_list_init(&names);
  if (status == HAL_OK)
    status = jb_string_init(&path, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&resolved, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&by_id, jb_heap_allocator());
  if (status == HAL_OK)
    status = list_names(dev, &names);
  for (size_t i = 0; status == HAL_OK && i < jb_vector_size(&names); ++i) {
    const char *name = jb_string_data(jh_list_at(&names, i));
    if (!tty_name(name))
      continue;
    status = join(dev, name, &path);
    if (status == HAL_OK && exists(jb_string_data(&path)) &&
        !jh_list_contains(paths, jh_string_span(&path)))
      status = jh_list_push(paths, jh_string_span(&path));
  }
  if (status == HAL_OK)
    status = join(dev, "serial/by-id", &by_id);
  if (status == HAL_OK) {
    jh_list_destroy(&names);
    status = jh_list_init(&names);
  }
  if (status == HAL_OK)
    status = list_names(jb_string_data(&by_id), &names);
  for (size_t i = 0; status == HAL_OK && i < jb_vector_size(&names); ++i) {
    status = join(jb_string_data(&by_id), jb_string_data(jh_list_at(&names, i)),
                  &path);
    if (status != HAL_OK)
      break;
    bool found = false;
    status = resolve_optional(jb_string_data(&path), &resolved, &found);
    if (status == HAL_OK && found &&
        tty_name(base_name(jb_string_data(&resolved))) &&
        !jh_list_contains(paths, jh_string_span(&resolved)))
      status = jh_list_push(paths, jh_string_span(&resolved));
  }
  jh_list_destroy(&names);
  jb_string_destroy(&path);
  jb_string_destroy(&resolved);
  jb_string_destroy(&by_id);
  return status;
}

/* sorted(candidates, key=path.name); equal names fall back to the path. */
static int by_name(const void *left, const void *right) {
  const char *a = jb_string_data(left), *b = jb_string_data(right);
  const int names = strcmp(base_name(a), base_name(b));
  return names != 0 ? names : strcmp(a, b);
}

/* One discovered sysfs attribute in the insertion order of the metadata. */
typedef struct {
  const char *key;
  jb_string_t value;
} metadata_entry_t;

typedef struct {
  metadata_entry_t entries[7];
  size_t count;
} metadata_t;

static const jb_string_t *metadata_get(const metadata_t *metadata,
                                       const char *key) {
  for (size_t i = 0; i < metadata->count; ++i)
    if (strcmp(metadata->entries[i].key, key) == 0)
      return &metadata->entries[i].value;
  return NULL;
}

static void metadata_destroy(metadata_t *metadata) {
  for (size_t i = 0; i < metadata->count; ++i)
    jb_string_destroy(&metadata->entries[i].value);
  metadata->count = 0;
}

static hal_status_t metadata_put(metadata_t *metadata, const char *key,
                                 jb_json_span_t value) {
  metadata_entry_t *entry = &metadata->entries[metadata->count];
  entry->key = key;
  hal_status_t status = jb_string_init(&entry->value, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_assign(&entry->value, value.data, value.length);
  if (status == HAL_OK)
    ++metadata->count;
  else
    jb_string_destroy(&entry->value);
  return status;
}

/* _read_optional_text(): text-mode UTF-8 with replacement, stripped, or empty
 * when the file cannot be read. */
static hal_status_t read_optional_text(const char *path, jb_string_t *out) {
  jb_string_clear(out);
  jb_file_data_t data = {0};
  if (jb_file_read(path, SYSFS_TEXT_MAX, &data) != HAL_OK)
    return HAL_OK;
  jb_string_t decoded = {0};
  hal_status_t status = jb_string_init(&decoded, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_python_decode(
        (jb_json_span_t){(const char *)data.data, data.length}, true, &decoded);
  jb_json_span_t stripped = {0};
  if (status == HAL_OK && jh_python_strip(jh_string_span(&decoded), &stripped))
    status = jb_string_assign(out, stripped.data, stripped.length);
  jb_string_destroy(&decoded);
  jb_file_release(&data);
  return status;
}

/* _serial_identity_metadata(): the first nonempty manufacturer, product,
 * interface, serial, idVendor and idProduct of the tty device and up to seven
 * parents, with the directory holding idVendor as location. */
static hal_status_t identity_metadata(const jh_serial_source_t *source,
                                      const char *port, metadata_t *metadata) {
  static const char *const names[] = {"manufacturer", "product",  "interface",
                                      "serial",       "idVendor", "idProduct"};
  jb_string_t resolved = {0}, current = {0}, path = {0}, value = {0};
  hal_status_t status = jb_string_init(&resolved, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&current, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&path, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&value, jb_heap_allocator());
  bool found = false;
  if (status == HAL_OK)
    status = resolve_optional(port, &resolved, &found);
  if (status == HAL_OK && !found)
    status = assign(&resolved, port);
  if (status == HAL_OK)
    status = join(sys_root(source), "class/tty/", &path);
  if (status == HAL_OK)
    status = jh_append(&path, base_name(jb_string_data(&resolved)));
  if (status == HAL_OK)
    status = jh_append(&path, "/device");
  found = false;
  if (status == HAL_OK)
    status = resolve_optional(jb_string_data(&path), &current, &found);
  for (size_t level = 0; found && status == HAL_OK && level < SYSFS_LEVELS;
       ++level) {
    for (size_t i = 0; status == HAL_OK && i < COUNTOF(names); ++i) {
      status = join(jb_string_data(&current), names[i], &path);
      if (status == HAL_OK)
        status = read_optional_text(jb_string_data(&path), &value);
      if (status != HAL_OK || jb_string_size(&value) == 0 ||
          metadata_get(metadata, names[i]) != NULL)
        continue;
      status = metadata_put(metadata, names[i], jh_string_span(&value));
      if (status == HAL_OK && strcmp(names[i], "idVendor") == 0 &&
          metadata_get(metadata, "location") == NULL)
        status = metadata_put(metadata, "location",
                              jh_span(base_name(jb_string_data(&current))));
    }
    const char *here = jb_string_data(&current);
    const size_t parent = parent_length(here);
    if (strcmp(here, sys_root(source)) == 0 || parent == strlen(here))
      break;
    jb_string_t up = {0};
    if (status == HAL_OK)
      status = jb_string_init(&up, jb_heap_allocator());
    if (status == HAL_OK)
      status = jb_string_assign(&up, here, parent);
    if (status == HAL_OK)
      status = jb_string_assign(&current, jb_string_data(&up), parent);
    jb_string_destroy(&up);
  }
  jb_string_destroy(&resolved);
  jb_string_destroy(&current);
  jb_string_destroy(&path);
  jb_string_destroy(&value);
  return status;
}

/* _usb_id(): int(value, 16) of an ASCII ID from 0 through 0xFFFF. */
static bool usb_id(const metadata_t *metadata, const char *key, uint16_t *id) {
  const jb_string_t *value = metadata_get(metadata, key);
  bool negative = false;
  uint64_t parsed = 0;
  if (value == NULL ||
      !jh_python_int(jh_string_span(value), 16, 0x10000u, &negative, &parsed) ||
      (negative && parsed != 0) || parsed > 0xFFFFu)
    return false;
  *id = (uint16_t)parsed;
  return true;
}

/* The comports() records, by device; a later duplicate replaces an earlier
 * one, as the Python dictionary does. */
typedef struct {
  jb_vector_t records; /* jh_serial_record_t */
  jh_serial_platform_t platform;
} comports_t;

static hal_status_t copy_port(jh_serial_record_t *record,
                              const jb_serial_port_info_t *port) {
  const char *texts[] = {port->device,  port->serial_number, port->manufacturer,
                         port->product, port->interface,     port->location,
                         port->hwid,    port->description};
  hal_status_t status = HAL_OK;
  for (size_t i = 0; status == HAL_OK && i < COUNTOF(texts); ++i)
    status = assign(record_text(record, i), texts[i]);
  record->vid = port->vid;
  record->pid = port->pid;
  record->has_vid = port->has_vid;
  record->has_pid = port->has_pid;
  return status;
}

typedef struct {
  jb_vector_t *records;
  jh_serial_platform_t platform;
  jb_vector_t *bus; /* jb_string_t bus_description per record (Windows) */
} visit_t;

static hal_status_t visit_port(void *context,
                               const jb_serial_port_info_t *port) {
  visit_t *visit = context;
  jh_serial_record_t record;
  hal_status_t status = record_init(&record, visit->platform);
  if (status == HAL_OK)
    status = copy_port(&record, port);
  if (status == HAL_OK && visit->bus != NULL)
    status = jh_list_push(
        visit->bus,
        jh_span(port->bus_description != NULL ? port->bus_description : ""));
  if (status == HAL_OK)
    status = jb_vector_append(visit->records, &record, 1);
  if (status != HAL_OK)
    record_destroy(&record);
  return status;
}

static hal_status_t comports(const jh_serial_source_t *source,
                             jh_serial_platform_t platform, jb_vector_t *out,
                             jb_vector_t *bus) {
  visit_t visit = {out, platform, bus};
  hal_status_t (*enumerate)(jb_serial_port_fn, void *) =
      source != NULL && source->visit != NULL ? source->visit : jb_serial_visit;
  return enumerate(visit_port, &visit);
}

static hal_status_t by_id_aliases(const jh_serial_source_t *source,
                                  const char *device, jb_vector_t *aliases) {
  jb_string_t resolved = {0}, link = {0}, target = {0}, by_id = {0};
  jb_vector_t names = {0};
  hal_status_t status = jb_string_init(&resolved, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&link, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&target, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&by_id, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_list_init(&names);
  /* A device that does not resolve has no link pointing at it. */
  bool found = false;
  if (status == HAL_OK)
    status = resolve_optional(device, &resolved, &found);
  if (status == HAL_OK && found) {
    status = join(dev_root(source), "serial/by-id", &by_id);
    if (status == HAL_OK)
      status = list_names(jb_string_data(&by_id), &names);
    for (size_t i = 0; status == HAL_OK && i < jb_vector_size(&names); ++i) {
      const char *name = jb_string_data(jh_list_at(&names, i));
      bool linked = false;
      status = join(jb_string_data(&by_id), name, &link);
      if (status == HAL_OK)
        status = resolve_optional(jb_string_data(&link), &target, &linked);
      if (status == HAL_OK && linked &&
          strcmp(jb_string_data(&target), jb_string_data(&resolved)) == 0)
        status = jh_list_push(aliases, jh_span(name));
    }
  }
  jb_string_destroy(&resolved);
  jb_string_destroy(&link);
  jb_string_destroy(&target);
  jb_string_destroy(&by_id);
  jh_list_destroy(&names);
  return status;
}

static hal_status_t fill(jb_string_t *field, const metadata_t *metadata,
                         const char *key) {
  const jb_string_t *value = metadata_get(metadata, key);
  if (jb_string_size(field) != 0 || value == NULL)
    return HAL_OK;
  return jb_string_assign(field, jb_string_data(value), jb_string_size(value));
}

static hal_status_t linux_records(const jh_serial_source_t *source,
                                  jb_vector_t *records) {
  jb_vector_t ports = {0}, paths = {0};
  hal_status_t status = jh_serial_records_init(&ports);
  if (status == HAL_OK)
    status = jh_list_init(&paths);
  if (status == HAL_OK)
    status = comports(source, JH_SERIAL_LINUX, &ports, NULL);
  if (status == HAL_OK)
    status = candidate_paths(source, &paths);
  if (status == HAL_OK && jb_vector_size(&paths) > 1)
    qsort(jb_vector_data(&paths), jb_vector_size(&paths), sizeof(jb_string_t),
          by_name);
  for (size_t i = 0; status == HAL_OK && i < jb_vector_size(&paths); ++i) {
    const char *device = jb_string_data(jh_list_at(&paths, i));
    jh_serial_record_t record;
    metadata_t metadata = {0};
    status = record_init(&record, JH_SERIAL_LINUX);
    const jh_serial_record_t *port = NULL;
    for (size_t k = jb_vector_size(&ports); status == HAL_OK && k-- > 0;) {
      const jh_serial_record_t *candidate = jb_vector_const_at(&ports, k);
      if (strcmp(jb_string_data(&candidate->device), device) == 0) {
        port = candidate;
        break;
      }
    }
    /* SerialPortRecord.from_port_info(): every text field but the device. */
    if (port != NULL) {
      const jb_string_t *const texts[] = {
          &port->device,  &port->serial_number, &port->manufacturer,
          &port->product, &port->interface,     &port->location,
          &port->hwid,    &port->description};
      for (size_t k = 1; status == HAL_OK && k < COUNTOF(texts); ++k)
        status =
            jb_string_assign(record_text(&record, k), jb_string_data(texts[k]),
                             jb_string_size(texts[k]));
    }
    if (status == HAL_OK && port != NULL) {
      record.vid = port->vid;
      record.pid = port->pid;
      record.has_vid = port->has_vid;
      record.has_pid = port->has_pid;
    }
    if (status == HAL_OK)
      status = assign(&record.device, device);
    if (status == HAL_OK)
      status = by_id_aliases(source, device, &record.aliases);
    if (status == HAL_OK)
      status = identity_metadata(source, device, &metadata);
    for (size_t k = 0; status == HAL_OK && k < metadata.count; ++k) {
      if (k != 0)
        status = jb_string_append(&record.platform_identity, " ", 1);
      if (status == HAL_OK)
        status = jb_string_append(&record.platform_identity,
                                  jb_string_data(&metadata.entries[k].value),
                                  jb_string_size(&metadata.entries[k].value));
    }
    if (status == HAL_OK)
      status = fill(&record.manufacturer, &metadata, "manufacturer");
    if (status == HAL_OK)
      status = fill(&record.product, &metadata, "product");
    if (status == HAL_OK)
      status = fill(&record.interface, &metadata, "interface");
    if (status == HAL_OK)
      status = fill(&record.serial_number, &metadata, "serial");
    if (status == HAL_OK)
      status = fill(&record.location, &metadata, "location");
    if (status == HAL_OK && !record.has_vid)
      record.has_vid = usb_id(&metadata, "idVendor", &record.vid);
    if (status == HAL_OK && !record.has_pid)
      record.has_pid = usb_id(&metadata, "idProduct", &record.pid);
    metadata_destroy(&metadata);
    if (status == HAL_OK)
      status = jb_vector_append(records, &record, 1);
    if (status != HAL_OK)
      record_destroy(&record);
  }
  jh_serial_records_destroy(&ports);
  jh_list_destroy(&paths);
  return status;
}

/* _COM_PORT of the Windows adapter: (\\.\)?COM followed by a number without
 * a leading zero, in any letter case. digits receives the number. */
static bool com_name(jb_json_span_t text, jb_json_span_t *digits) {
  size_t i = 0;
  if (text.length >= 4 && memcmp(text.data, "\\\\.\\", 4) == 0)
    i = 4;
  if (text.length - i < 4 || (text.data[i] | 0x20) != 'c' ||
      (text.data[i + 1] | 0x20) != 'o' || (text.data[i + 2] | 0x20) != 'm' ||
      text.data[i + 3] < '1' || text.data[i + 3] > '9')
    return false;
  for (size_t k = i + 4; k < text.length; ++k)
    if (!jh_ascii_is_digit(text.data[k]))
      return false;
  digits->data = text.data + i + 3;
  digits->length = text.length - i - 3;
  return true;
}

/* str(port).strip().replace("/", "\\") into out. */
static hal_status_t com_text(const char *port, jb_string_t *out) {
  jb_json_span_t stripped = jh_span(port);
  if (!jh_python_strip(stripped, &stripped))
    return HAL_EPROTO;
  hal_status_t status = jb_string_assign(out, stripped.data, stripped.length);
  char *data = (char *)jb_string_data(out);
  for (size_t i = 0; status == HAL_OK && i < jb_string_size(out); ++i)
    if (data[i] == '/')
      data[i] = '\\';
  return status;
}

/* is_serial_candidate() of Windows; only running out of memory fails. */
static hal_status_t windows_candidate(const char *device, bool *candidate) {
  jb_string_t text = {0};
  jb_json_span_t digits = {0};
  hal_status_t status = jb_string_init(&text, jb_heap_allocator());
  if (status == HAL_OK)
    status = com_text(device, &text);
  *candidate = status == HAL_OK && com_name(jh_string_span(&text), &digits);
  jb_string_destroy(&text);
  return status == HAL_ENOMEM ? status : HAL_OK;
}

hal_status_t jh_serial_normalize_com(const char *port, jb_string_t *out) {
  hal_status_t status = com_text(port, out);
  jb_json_span_t digits = {0};
  if (status != HAL_OK || !com_name(jh_string_span(out), &digits))
    return status;
  jb_string_t number = {0};
  status = jb_string_init(&number, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_assign(&number, digits.data, digits.length);
  if (status == HAL_OK)
    status = jb_string_assign(out, "COM", 3);
  if (status == HAL_OK)
    status =
        jb_string_append(out, jb_string_data(&number), jb_string_size(&number));
  jb_string_destroy(&number);
  return status;
}

hal_status_t jh_serial_open_name(const jh_serial_source_t *source,
                                 const char *port, jb_string_t *out) {
  if (jh_serial_platform(source) == JH_SERIAL_WINDOWS)
    return jh_serial_normalize_com(port, out);
  if (port[0] == '/' || port[0] == '\0')
    return assign(out, port);
  jb_string_t path = {0};
  hal_status_t status = jb_string_init(&path, jb_heap_allocator());
  if (status == HAL_OK)
    status = linux_port_path(source, port, &path);
  if (status == HAL_OK && strcmp(jb_string_data(&path), port) != 0) {
    status = assign(out, jb_string_data(&path));
    jb_string_destroy(&path);
    return status;
  }
  /* Joined without normalization: ".." after a link is the kernel's. */
  jh_failure_t failure;
  jh_failure_init(&failure);
  if (status == HAL_OK)
    status = jh_working_directory(out, &failure);
  jh_failure_destroy(&failure);
  if (status == HAL_OK) {
    const size_t length = jb_string_size(out);
    if (length == 0 || jb_string_data(out)[length - 1] != '/')
      status = jh_append(out, "/");
  }
  if (status == HAL_OK)
    status = jh_append(out, jb_string_data(&path));
  jb_string_destroy(&path);
  return status;
}

/* int(record.device[3:]) order of normalized COMn names. */
static int com_compare(const jh_serial_record_t *a,
                       const jh_serial_record_t *b) {
  const size_t la = jb_string_size(&a->device), lb = jb_string_size(&b->device);
  if (la != lb)
    return la < lb ? -1 : 1;
  return strcmp(jb_string_data(&a->device), jb_string_data(&b->device));
}

static hal_status_t windows_records(const jh_serial_source_t *source,
                                    jb_vector_t *records) {
  jb_vector_t ports = {0}, bus = {0};
  jb_string_t folded = {0};
  hal_status_t status = jh_serial_records_init(&ports);
  if (status == HAL_OK)
    status = jh_list_init(&bus);
  if (status == HAL_OK)
    status = jb_string_init(&folded, jb_heap_allocator());
  if (status == HAL_OK)
    status = comports(source, JH_SERIAL_WINDOWS, &ports, &bus);
  for (size_t i = 0; status == HAL_OK && i < jb_vector_size(&ports); ++i) {
    jh_serial_record_t *port = jb_vector_at(&ports, i);
    bool candidate = false;
    status = windows_candidate(jb_string_data(&port->device), &candidate);
    if (status != HAL_OK)
      break;
    if (!candidate)
      continue;
    jh_serial_record_t record = *port;
    memset(port, 0, sizeof *port);
    if ((status = record_init(port, JH_SERIAL_WINDOWS)) != HAL_OK) {
      record_destroy(&record);
      break;
    }
    const jb_string_t *product = jh_list_at(&bus, i);
    status = jh_serial_normalize_com(jb_string_data(&record.device), &folded);
    if (status == HAL_OK)
      status = jb_string_assign(&record.device, jb_string_data(&folded),
                                jb_string_size(&folded));
    if (status == HAL_OK && jb_string_size(product) != 0)
      status =
          jh_python_casefold(jh_string_span(&record.manufacturer), &folded);
    if (status == HAL_OK && jb_string_size(product) != 0 &&
        strcmp(jb_string_data(&folded), "microsoft") == 0)
      jb_string_clear(&record.manufacturer);
    if (status == HAL_OK && jb_string_size(product) != 0)
      status = jb_string_assign(&record.product, jb_string_data(product),
                                jb_string_size(product));
    if (status == HAL_OK)
      status =
          jb_string_assign(&record.platform_identity, jb_string_data(product),
                           jb_string_size(product));
    /* Insertion keeps the enumeration order of equal numbers, as sorted(). */
    size_t at = jb_vector_size(records);
    while (status == HAL_OK && at > 0 &&
           com_compare(jb_vector_const_at(records, at - 1), &record) > 0)
      --at;
    if (status == HAL_OK)
      status = jb_vector_insert(records, at, &record, 1);
    if (status != HAL_OK)
      record_destroy(&record);
  }
  jh_serial_records_destroy(&ports);
  jh_list_destroy(&bus);
  jb_string_destroy(&folded);
  return status;
}

hal_status_t jh_serial_list(const jh_serial_source_t *source,
                            jb_vector_t *records) {
  records_clear(records);
  const hal_status_t status = jh_serial_platform(source) == JH_SERIAL_WINDOWS
                                  ? windows_records(source, records)
                                  : linux_records(source, records);
  if (status != HAL_OK)
    records_clear(records);
  return status;
}

hal_status_t jh_serial_fallback_candidates(const jh_serial_source_t *source,
                                           const jb_vector_t *records,
                                           jb_vector_t *out) {
  hal_status_t status = HAL_OK;
  if (jh_serial_platform(source) == JH_SERIAL_WINDOWS) {
    for (size_t i = 0; status == HAL_OK && i < jb_vector_size(records); ++i) {
      const jh_serial_record_t *record = jb_vector_const_at(records, i);
      status = jh_list_push(out, jh_string_span(&record->device));
    }
    return status;
  }
  const char *dev = dev_root(source);
  jb_vector_t names = {0};
  jb_string_t path = {0};
  status = jh_list_init(&names);
  if (status == HAL_OK)
    status = jb_string_init(&path, jb_heap_allocator());
  if (status == HAL_OK)
    status = list_names(dev, &names);
  for (size_t i = 0; status == HAL_OK && i < jb_vector_size(&names); ++i) {
    const char *name = jb_string_data(jh_list_at(&names, i));
    if (!tty_name(name))
      continue;
    status = join(dev, name, &path);
    if (status == HAL_OK)
      status = jh_list_push(out, jh_string_span(&path));
  }
  jh_list_destroy(&names);
  jb_string_destroy(&path);
  return status;
}

bool jh_serial_is_candidate(const jh_serial_source_t *source,
                            const char *device) {
  if (jh_serial_platform(source) == JH_SERIAL_WINDOWS) {
    bool candidate = false;
    (void)windows_candidate(device, &candidate);
    return candidate;
  }
  const char *dev = dev_root(source);
  const size_t length = strlen(dev);
  return strncmp(device, dev, length) == 0 && device[length] == '/' &&
         tty_name(device + length + 1);
}

hal_status_t jh_serial_resolve(const jh_serial_source_t *source,
                               const char *port, jb_string_t *out) {
  if (jh_serial_platform(source) == JH_SERIAL_WINDOWS)
    return jh_serial_normalize_com(port, out);
  jb_string_t selected = {0}, resolved = {0};
  bool found = false;
  hal_status_t status = jb_string_init(&selected, jb_heap_allocator());
  if (status == HAL_OK)
    status = linux_port_path(source, port, &selected);
  if (status == HAL_OK)
    status = jb_string_init(&resolved, jb_heap_allocator());
  const char *selected_path = jb_string_data(&selected);
  if (status == HAL_OK && port[0] != '\0')
    status = resolve_optional(selected_path, &resolved, &found);
  if (status == HAL_OK && found) {
    const char *path = jb_string_data(&resolved);
    const char *dev = dev_root(source);
    if (strcmp(selected_path, port) != 0 ||
        (parent_length(path) == strlen(dev) &&
         strncmp(path, dev, strlen(dev)) == 0 &&
         strncmp(base_name(path), "tty", 3) == 0)) {
      selected_path = path;
    }
  }
  if (status == HAL_OK)
    status = assign(out, selected_path);
  jb_string_destroy(&selected);
  jb_string_destroy(&resolved);
  return status;
}

/* Path(port).expanduser(): a leading ~ or ~user becomes that home. */
static hal_status_t expand_user(const char *port, jb_string_t *out) {
  if (port[0] != '~')
    return assign(out, port);
  const char *slash = strchr(port, '/');
  const size_t name_length =
      slash != NULL ? (size_t)(slash - port - 1) : strlen(port) - 1;
  jb_string_t user = {0}, home = {0};
  jh_failure_t failure;
  jh_failure_init(&failure);
  bool found = false;
  hal_status_t status = jb_string_init(&user, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&home, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_assign(&user, port + 1, name_length);
  if (status == HAL_OK)
    status =
        jh_process_user_home(jb_string_data(&user), &home, &found, &failure);
  if (status == HAL_OK && !found) {
    status = assign(out, port);
  } else if (status == HAL_OK) {
    /* userhome.rstrip("/") + rest, or "/" when both are empty. */
    size_t length = jb_string_size(&home);
    while (length > 0 && jb_string_data(&home)[length - 1] == '/')
      --length;
    status = jb_string_assign(out, jb_string_data(&home), length);
    if (status == HAL_OK && slash != NULL)
      status = jh_append(out, slash);
    if (status == HAL_OK && jb_string_size(out) == 0)
      status = assign(out, "/");
  }
  jb_string_destroy(&user);
  jb_string_destroy(&home);
  jh_failure_destroy(&failure);
  return status;
}

static hal_status_t port_exists(const jh_serial_source_t *source,
                                const jb_vector_t *records, const char *port,
                                bool device, bool *found) {
  *found = false;
  if (port[0] == '\0')
    return HAL_OK;
  if (jh_serial_platform(source) == JH_SERIAL_WINDOWS) {
    size_t index = SIZE_MAX;
    const hal_status_t status = jh_serial_find(source, records, port, &index);
    *found = index != SIZE_MAX;
    return status;
  }
  jb_string_t expanded = {0};
  hal_status_t status = jb_string_init(&expanded, jb_heap_allocator());
  if (status == HAL_OK)
    status = port[0] == '~' ? expand_user(port, &expanded)
                            : linux_port_path(source, port, &expanded);
  *found = status == HAL_OK && (device ? device_node(jb_string_data(&expanded))
                                       : exists(jb_string_data(&expanded)));
  jb_string_destroy(&expanded);
  return status;
}

hal_status_t jh_serial_exists(const jh_serial_source_t *source,
                              const jb_vector_t *records, const char *port,
                              bool *found) {
  return port_exists(source, records, port, false, found);
}

hal_status_t jh_serial_find(const jh_serial_source_t *source,
                            const jb_vector_t *records, const char *port,
                            size_t *index) {
  *index = SIZE_MAX;
  jb_string_t wanted = {0}, other = {0};
  hal_status_t status = jb_string_init(&wanted, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&other, jb_heap_allocator());
  const bool windows = jh_serial_platform(source) == JH_SERIAL_WINDOWS;
  if (status == HAL_OK)
    status = jh_serial_resolve(source, port, windows ? &other : &wanted);
  if (status == HAL_OK && windows)
    status = jh_python_casefold(jh_string_span(&other), &wanted);
  for (size_t i = 0; status == HAL_OK && i < jb_vector_size(records); ++i) {
    const jh_serial_record_t *record = jb_vector_const_at(records, i);
    status = windows
                 ? jh_python_casefold(jh_string_span(&record->device), &other)
                 : jh_serial_resolve(source, jb_string_data(&record->device),
                                     &other);
    if (status == HAL_OK &&
        (strcmp(jb_string_data(&other), jb_string_data(&wanted)) == 0 ||
         (!windows && jh_list_contains(&record->aliases, jh_span(port))))) {
      *index = i;
      break;
    }
  }
  jb_string_destroy(&wanted);
  jb_string_destroy(&other);
  return status;
}

static int choice_compare(const void *left, const void *right) {
  const jh_serial_choice_t *a = left, *b = right;
  if (a->match.score != b->match.score)
    return a->match.score > b->match.score ? -1 : 1;
  const int name =
      strcmp(jb_string_data(&a->name_key), jb_string_data(&b->name_key));
  if (name != 0)
    return name;
  return (a->index > b->index) - (a->index < b->index);
}

void jh_serial_choices_destroy(jb_vector_t *choices) {
  for (size_t i = 0; i < jb_vector_size(choices); ++i) {
    jh_serial_choice_t *choice = jb_vector_at(choices, i);
    jb_string_destroy(&choice->name_key);
  }
  jb_vector_destroy(choices);
}

hal_status_t jh_serial_choices(const jb_vector_t *records,
                               const jh_serial_expectation_t *expected,
                               bool verified_only, jb_vector_t *choices) {
  hal_status_t status =
      jb_vector_init(choices, sizeof(jh_serial_choice_t), jb_heap_allocator());
  for (size_t i = 0; status == HAL_OK && i < jb_vector_size(records); ++i) {
    const jh_serial_record_t *record = jb_vector_const_at(records, i);
    jh_serial_choice_t choice = {.record = record, .index = i};
    status = jh_serial_match(record, expected, &choice.match);
    if (status != HAL_OK)
      break;
    if (verified_only) {
      if (choice.match.status != JH_IDENTITY_VERIFIED)
        continue;
      status = jb_string_init(&choice.name_key, jb_heap_allocator());
      if (status == HAL_OK)
        status = jh_python_casefold(jh_string_span(&record->device),
                                    &choice.name_key);
    }
    if (status == HAL_OK)
      status = jb_vector_append(choices, &choice, 1);
    if (status != HAL_OK)
      jb_string_destroy(&choice.name_key);
  }
  if (status == HAL_OK && verified_only && jb_vector_size(choices) > 1)
    qsort(jb_vector_data(choices), jb_vector_size(choices),
          sizeof(jh_serial_choice_t), choice_compare);
  return status;
}

hal_status_t jh_serial_check(const jh_serial_source_t *source, const char *port,
                             const jh_serial_expectation_t *expected,
                             bool require_available, jb_string_t *resolved,
                             jb_vector_t *records, size_t *index,
                             jh_serial_match_t *match,
                             jh_serial_decision_t *decision) {
  *index = SIZE_MAX;
  *decision = JH_PORT_UNKNOWN;
  hal_status_t status = jh_serial_resolve(source, port, resolved);
  if (status != HAL_OK)
    return status;
  const char *device = jb_string_data(resolved);
  if (expected ||
      (require_available && jh_serial_platform(source) == JH_SERIAL_WINDOWS)) {
    status = jh_serial_list(source, records);
    if (status != HAL_OK)
      return status;
  }
  if (expected) {
    status = jh_serial_find(source, records, device, index);
    if (status != HAL_OK || *index == SIZE_MAX)
      return status;
    status =
        jh_serial_match(jb_vector_const_at(records, *index), expected, match);
    if (status != HAL_OK)
      return status;
    if (match->status != JH_IDENTITY_VERIFIED) {
      *decision = JH_PORT_UNVERIFIED;
      return HAL_OK;
    }
  }
  if (require_available) {
    bool found = false;
    status = port_exists(source, records, device, true, &found);
    if (status != HAL_OK || !found) {
      *decision = JH_PORT_UNAVAILABLE;
      return status;
    }
  }
  *decision = JH_PORT_ACCEPTED;
  return HAL_OK;
}
