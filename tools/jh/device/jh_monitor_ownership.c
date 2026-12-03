#include "jh_monitor_ownership.h"
#include "jh_failure.h"
#include "jh_json_digest.h"
#include "jh_json_file.h"
#include "jh_process_support.h"
#include "jh_python_repr.h"
#include <jb/file.h>
#include <jb/filesystem.h>
#include <jb/json_tree.h>
#include <jb/utf8.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define MONITOR_OWNERSHIP_VERSION 1
/* Largest marker or release request read; both hold a few hundred bytes. */
#define MARKER_MAX_BYTES (1024u * 1024u)

static jb_string_t *owner_text(jh_monitor_owner_t *owner, size_t index) {
  jb_string_t *fields[] = {&owner->port, &owner->process_start, &owner->project,
                           &owner->marker_path, &owner->release_path};
  return index < COUNTOF(fields) ? fields[index] : NULL;
}

hal_status_t jh_monitor_owner_init(jh_monitor_owner_t *owner) {
  memset(owner, 0, sizeof *owner);
  hal_status_t status = HAL_OK;
  for (size_t i = 0; status == HAL_OK && owner_text(owner, i) != NULL; ++i)
    status = jb_string_init(owner_text(owner, i), jb_heap_allocator());
  return status;
}

void jh_monitor_owner_destroy(jh_monitor_owner_t *owner) {
  for (size_t i = 0; owner_text(owner, i) != NULL; ++i)
    jb_string_destroy(owner_text(owner, i));
  memset(owner, 0, sizeof *owner);
}

const char *jh_monitor_release_name(jh_monitor_release_t action) {
  return action == JH_MONITOR_RELEASE_UPLOAD    ? "upload"
         : action == JH_MONITOR_RELEASE_REPLACE ? "replace"
                                                : NULL;
}

static hal_status_t identity(const jh_monitor_host_t *host, uint32_t pid,
                             jb_string_t *out) {
  return host != NULL && host->identity != NULL
             ? host->identity(host->context, pid, out)
             : jh_process_start_identity(pid, out);
}

/* resolve_serial_port(port).casefold(). */
static hal_status_t port_key(const jh_monitor_host_t *host, const char *port,
                             jb_string_t *scratch, jb_string_t *out) {
  hal_status_t status =
      jh_serial_resolve(host != NULL ? host->serial : NULL, port, scratch);
  return status == HAL_OK ? jh_python_casefold(jh_string_span(scratch), out)
                          : status;
}

/* str.casefold() equality of two port texts after resolve_serial_port(). */
static hal_status_t same_port(const jh_monitor_host_t *host, const char *left,
                              const char *right, bool *same) {
  jb_string_t scratch = {0}, a = {0}, b = {0};
  hal_status_t status = jb_string_init(&scratch, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&a, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&b, jb_heap_allocator());
  if (status == HAL_OK)
    status = port_key(host, left, &scratch, &a);
  if (status == HAL_OK)
    status = port_key(host, right, &scratch, &b);
  *same =
      status == HAL_OK && strcmp(jb_string_data(&a), jb_string_data(&b)) == 0;
  jb_string_destroy(&scratch);
  jb_string_destroy(&a);
  jb_string_destroy(&b);
  return status;
}

/* os.path.normcase() equality of two project texts. */
static hal_status_t same_project(const char *left, const char *right,
                                 bool *same) {
  jb_string_t a = {0}, b = {0};
  hal_status_t status = jb_string_init(&a, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&b, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_process_path_normcase(left, &a);
  if (status == HAL_OK)
    status = jh_process_path_normcase(right, &b);
  *same =
      status == HAL_OK && strcmp(jb_string_data(&a), jb_string_data(&b)) == 0;
  jb_string_destroy(&a);
  jb_string_destroy(&b);
  return status;
}

/* The first 16 digits of SHA-256 over text, appended to out. */
static void append_key(jb_string_t *out, hal_status_t *status,
                       const jb_string_t *text) {
  char digest[65];
  jh_sha256_data_hex(jb_string_data(text), jb_string_size(text), digest);
  digest[16] = '\0';
  jh_put(out, status, digest);
}

hal_status_t jh_monitor_paths(const jh_monitor_host_t *host,
                              const char *project, const char *port,
                              jb_string_t *marker, jb_string_t *release) {
  jb_string_t root = {0}, text = {0}, scratch = {0};
  hal_status_t status = jb_string_init(&root, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&text, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&scratch, jb_heap_allocator());
  if (status == HAL_OK && host != NULL && host->temporary != NULL) {
    status = jb_string_assign(&root, host->temporary, strlen(host->temporary));
  } else if (status == HAL_OK) {
    jh_failure_t failure;
    jh_failure_init(&failure);
    status = jh_process_temp_directory(&root, &failure);
    jh_failure_destroy(&failure);
  }
  if (status == HAL_OK)
    status = jh_path_join(jb_string_data(&root), "jaszczurhal-monitor", marker);
  if (status == HAL_OK)
    status = jh_process_path_normcase(project, &text);
  jb_string_clear(&scratch);
  append_key(&scratch, &status, &text);
  if (status == HAL_OK)
    status =
        jh_path_join(jb_string_data(marker), jb_string_data(&scratch), &root);
  if (status == HAL_OK)
    status = port_key(host, port, &scratch, &text);
  jb_string_clear(&scratch);
  append_key(&scratch, &status, &text);
  if (status == HAL_OK)
    status =
        jh_path_join(jb_string_data(&root), jb_string_data(&scratch), marker);
  if (status == HAL_OK)
    status = jb_string_assign(release, jb_string_data(marker),
                              jb_string_size(marker));
  jh_put(marker, &status, ".json");
  jh_put(release, &status, ".release.json");
  jb_string_destroy(&root);
  jb_string_destroy(&text);
  jb_string_destroy(&scratch);
  return status;
}

/* Path.exists(): the entry or the target of its link exists. */
static bool exists(const char *path) {
  jb_fs_info_t info = {0};
  return jb_fs_status(path, true, &info) == HAL_OK;
}

/* _unlink(): remove a file or link, ignoring every error; Path.unlink()
 * leaves a directory. */
static void unlink_entry(const char *path) {
  jb_fs_info_t info = {0};
  if (jb_fs_status(path, false, &info) == HAL_OK &&
      info.kind != JB_FS_DIRECTORY)
    (void)jb_fs_remove(path, false);
}

hal_status_t jh_monitor_read_object(const char *path, size_t limit,
                                    jb_json_tree_t **tree,
                                    jb_json_tree_view_t *root) {
  *tree = NULL;
  jb_file_data_t data = {0};
  hal_status_t status = jb_file_read(path, limit, &data);
  if (status != HAL_OK)
    return status == HAL_ENOMEM ? status : HAL_OK;
  const jb_json_span_t text = {(const char *)data.data, data.length};
  size_t error = 0;
  status = jb_utf8_validate(text.data, text.length, &error);
  if (status == HAL_OK)
    status = jh_json_loads_text(text, tree);
  if (status == HAL_OK)
    status = jb_json_tree_root(*tree, root);
  if (status == HAL_OK && jh_json_type(*root) != JB_JSON_OBJECT)
    status = HAL_ETYPE;
  if (status != HAL_OK) {
    jb_json_tree_destroy(*tree);
    *tree = NULL;
  }
  jb_file_release(&data);
  return status == HAL_ENOMEM ? status : HAL_OK;
}

/* int(value) of a JSON integer, boolean or decimal string within int64_t;
 * false where Python raises (or, for a float, truncates). */
static bool value_int(jb_json_tree_view_t value, int64_t *out) {
  const jb_json_type_t type = jh_json_type(value);
  if (type == JB_JSON_BOOL) {
    bool flag = false;
    (void)jb_json_tree_get_bool(value, &flag);
    *out = flag;
    return true;
  }
  jb_json_span_t text = {NULL, 0};
  if ((type != JB_JSON_NUMBER && type != JB_JSON_STRING) ||
      jb_json_tree_text(value, &text) != HAL_OK)
    return false;
  for (size_t i = 0; type == JB_JSON_NUMBER && i < text.length; ++i)
    if (strchr(".eENI", text.data[i]) != NULL)
      return false;
  bool negative = false;
  uint64_t magnitude = 0;
  if (!jh_python_int(text, 10, (uint64_t)INT64_MAX + 1u, &negative,
                     &magnitude) ||
      magnitude > (uint64_t)INT64_MAX)
    return false;
  *out = negative ? -(int64_t)magnitude : (int64_t)magnitude;
  return true;
}

/* str(value): a string itself, any other value as repr() writes it. */
static hal_status_t value_str(jb_json_tree_view_t value, jb_string_t *out) {
  jb_string_clear(out);
  jb_json_span_t text = {NULL, 0};
  if (jh_json_type(value) != JB_JSON_STRING)
    return jh_python_repr_json_append(out, value);
  const hal_status_t status = jb_json_tree_text(value, &text);
  return status == HAL_OK ? jb_string_assign(out, text.data, text.length)
                          : status;
}

/* The member key of object, or JSON null when it is absent: dict.get(). */
static jb_json_tree_view_t member(jb_json_tree_view_t object, const char *key,
                                  jb_json_tree_t *null_tree, bool *present) {
  jb_json_tree_view_t value = {0};
  *present = jh_json_member(object, key, &value);
  if (!*present)
    (void)jb_json_tree_root(null_tree, &value);
  return value;
}

/* Python str equality, embedded NUL characters included. */
static bool same_text(const jb_string_t *left, const char *right,
                      size_t length) {
  return jb_string_size(left) == length &&
         memcmp(jb_string_data(left), right, length) == 0;
}

static bool nul_free(const jb_string_t *text) {
  return memchr(jb_string_data(text), '\0', jb_string_size(text)) == NULL;
}

/* _parse_ownership() of the marker at path into the fields of owner. Text
 * with a NUL character also counts as invalid: it never equals the project,
 * port or process identity Python compares it with, and the C comparisons
 * below would stop at it. */
static hal_status_t parse_marker(const char *path, jh_monitor_owner_t *owner,
                                 bool *valid) {
  *valid = false;
  jb_json_tree_t *tree = NULL;
  jb_json_tree_view_t root = {0};
  const hal_status_t read =
      jh_monitor_read_object(path, MARKER_MAX_BYTES, &tree, &root);
  if (tree == NULL)
    return read;
  static const char *const keys[] = {"version",      "port",    "pid",
                                     "processStart", "project", "createdNs"};
  jb_json_tree_view_t values[COUNTOF(keys)];
  bool complete = true;
  for (size_t i = 0; complete && i < COUNTOF(keys); ++i)
    complete = jh_json_member(root, keys[i], &values[i]);
  int64_t version = 0, pid = 0, created = 0;
  hal_status_t status = HAL_OK;
  if (complete && value_int(values[0], &version) &&
      value_int(values[2], &pid) && value_int(values[5], &created)) {
    status = value_str(values[1], &owner->port);
    if (status == HAL_OK)
      status = value_str(values[3], &owner->process_start);
    if (status == HAL_OK)
      status = value_str(values[4], &owner->project);
    /* A PID past 32 bits names no process: its identity is always empty. */
    *valid = status == HAL_OK && version == MONITOR_OWNERSHIP_VERSION &&
             pid > 0 && pid <= (int64_t)UINT32_MAX &&
             jb_string_size(&owner->process_start) != 0 &&
             nul_free(&owner->port) && nul_free(&owner->process_start) &&
             nul_free(&owner->project);
    owner->pid = *valid ? (uint32_t)pid : 0;
    owner->created_ns = created;
  }
  jb_json_tree_destroy(tree);
  return status;
}

hal_status_t jh_monitor_owner_load(const jh_monitor_host_t *host,
                                   const char *project, const char *port,
                                   bool cleanup, jh_monitor_owner_t *owner,
                                   bool *found) {
  *found = false;
  jb_string_t marker = {0}, release = {0}, start = {0};
  hal_status_t status = jb_string_init(&marker, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&release, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&start, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_monitor_paths(host, project, port, &marker, &release);
  if (status == HAL_OK && exists(jb_string_data(&marker))) {
    bool valid = false;
    status = parse_marker(jb_string_data(&marker), owner, &valid);
    if (status == HAL_OK && valid)
      status = same_project(jb_string_data(&owner->project), project, &valid);
    if (status == HAL_OK && valid)
      status = same_port(host, jb_string_data(&owner->port), port, &valid);
    if (status == HAL_OK && valid)
      status = identity(host, owner->pid, &start);
    valid = valid && status == HAL_OK &&
            strcmp(jb_string_data(&start),
                   jb_string_data(&owner->process_start)) == 0;
    if (valid) {
      status = jb_string_assign(&owner->marker_path, jb_string_data(&marker),
                                jb_string_size(&marker));
      if (status == HAL_OK)
        status =
            jb_string_assign(&owner->release_path, jb_string_data(&release),
                             jb_string_size(&release));
      *found = status == HAL_OK;
    } else if (status == HAL_OK && cleanup) {
      unlink_entry(jb_string_data(&marker));
      unlink_entry(jb_string_data(&release));
    }
  }
  jb_string_destroy(&marker);
  jb_string_destroy(&release);
  jb_string_destroy(&start);
  return status;
}

/* json.dumps() of a str with ensure_ascii, appended to out. */
static void dumps_string(jb_string_t *out, hal_status_t *status,
                         const jb_string_t *text) {
  const char *data = jb_string_data(text);
  const size_t length = jb_string_size(text);
  jh_put(out, status, "\"");
  for (size_t i = 0; *status == HAL_OK && i < length;) {
    uint32_t scalar = 0;
    size_t width = 0;
    if (jb_utf8_decode(data + i, length - i, &scalar, &width) != HAL_OK) {
      *status = HAL_EPROTO;
      break;
    }
    i += width;
    char piece[16] = {0};
    switch (scalar) {
    case '"':
      memcpy(piece, "\\\"", 2);
      break;
    case '\\':
      memcpy(piece, "\\\\", 2);
      break;
    case '\n':
      memcpy(piece, "\\n", 2);
      break;
    case '\r':
      memcpy(piece, "\\r", 2);
      break;
    case '\t':
      memcpy(piece, "\\t", 2);
      break;
    case '\b':
      memcpy(piece, "\\b", 2);
      break;
    case '\f':
      memcpy(piece, "\\f", 2);
      break;
    default:
      if (scalar >= 0x20u && scalar < 0x7Fu)
        piece[0] = (char)scalar;
      else if (scalar < 0x10000u)
        (void)snprintf(piece, sizeof piece, "\\u%04x", (unsigned)scalar);
      else
        (void)snprintf(piece, sizeof piece, "\\u%04x\\u%04x",
                       (unsigned)(0xD800u + ((scalar - 0x10000u) >> 10)),
                       (unsigned)(0xDC00u + ((scalar - 0x10000u) & 0x3FFu)));
    }
    jh_put(out, status, piece);
  }
  jh_put(out, status, "\"");
}

static void put_number(jb_string_t *out, hal_status_t *status,
                       long long value) {
  char text[32];
  (void)snprintf(text, sizeof text, "%lld", value);
  jh_put(out, status, text);
}

/* time.time_ns(). */
static int64_t time_ns(void) {
  struct timespec now;
  if (timespec_get(&now, TIME_UTC) != TIME_UTC)
    return 0;
  return (int64_t)now.tv_sec * 1000000000 + (int64_t)now.tv_nsec;
}

hal_status_t jh_monitor_owner_register(const jh_monitor_host_t *host,
                                       const char *project, const char *port,
                                       uint32_t pid, jh_monitor_owner_t *owner,
                                       jb_string_t *error) {
  jb_string_clear(error);
  char number[16];
  (void)snprintf(number, sizeof number, "%lu", (unsigned long)pid);
  hal_status_t status = identity(host, pid, &owner->process_start);
  if (status != HAL_OK)
    return status;
  if (jb_string_size(&owner->process_start) == 0) {
    jh_put(error, &status, "cannot determine process start identity for PID ");
    jh_put(error, &status, number);
    return status == HAL_OK ? HAL_ESTATE : status;
  }
  jb_string_t parent = {0}, payload = {0};
  jh_monitor_owner_t existing;
  bool found = false, created = false;
  /* Zeroes existing first, so the cleanup below is safe on any failure. */
  status = jh_monitor_owner_init(&existing);
  if (status == HAL_OK)
    status = jb_string_init(&parent, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&payload, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_monitor_paths(host, project, port, &owner->marker_path,
                              &owner->release_path);
  if (status == HAL_OK) {
    jh_failure_t failure;
    jh_failure_init(&failure);
    status =
        jh_path_parent(jb_string_data(&owner->marker_path), &parent, &failure);
    jh_failure_destroy(&failure);
  }
  if (status == HAL_OK)
    status = jb_fs_mkdir(jb_string_data(&parent), true);
  if (status == HAL_OK)
    status =
        jh_monitor_owner_load(host, project, port, true, &existing, &found);
  if (status == HAL_OK && found) {
    jh_put(error, &status, "port ");
    jh_put(error, &status, port);
    jh_put(error, &status, " already belongs to monitor PID ");
    put_number(error, &status, (long long)existing.pid);
    if (status == HAL_OK)
      status = HAL_EBUSY;
  }
  if (status == HAL_OK)
    status = jh_serial_resolve(host != NULL ? host->serial : NULL, port,
                               &owner->port);
  if (status == HAL_OK)
    status = jb_string_assign(&owner->project, project, strlen(project));
  owner->pid = pid;
  owner->created_ns = time_ns();
  if (status == HAL_OK) {
    unlink_entry(jb_string_data(&owner->release_path));
    jh_put(&payload, &status, "{\"createdNs\": ");
    put_number(&payload, &status, (long long)owner->created_ns);
    jh_put(&payload, &status, ", \"pid\": ");
    put_number(&payload, &status, (long long)pid);
    jh_put(&payload, &status, ", \"port\": ");
    dumps_string(&payload, &status, &owner->port);
    jh_put(&payload, &status, ", \"processStart\": ");
    dumps_string(&payload, &status, &owner->process_start);
    jh_put(&payload, &status, ", \"project\": ");
    dumps_string(&payload, &status, &owner->project);
    jh_put(&payload, &status, ", \"version\": 1}\n");
  }
  if (status == HAL_OK)
    status = jh_process_publish_new(jb_string_data(&owner->marker_path),
                                    jb_string_data(&payload),
                                    jb_string_size(&payload), &created);
  /* A failure after the marker appeared, such as flushing its directory,
   * leaves this live process as its owner: every later attempt would find
   * the port taken. Python stops on that error; the monitor retries, so the
   * marker goes, unless it is no longer this process's. */
  if (status != HAL_OK && created)
    (void)jh_monitor_owner_unregister(owner);
  if (status == HAL_OK && !created) {
    jh_monitor_owner_destroy(&existing);
    status = jh_monitor_owner_init(&existing);
    found = false;
    if (status == HAL_OK)
      status =
          jh_monitor_owner_load(host, project, port, true, &existing, &found);
    jh_put(error, &status, "port ");
    jh_put(error, &status, port);
    jh_put(error, &status, " ownership raced with monitor");
    if (found) {
      jh_put(error, &status, " PID ");
      put_number(error, &status, (long long)existing.pid);
    }
    if (status == HAL_OK)
      status = HAL_EBUSY;
  }
  jh_monitor_owner_destroy(&existing);
  jb_string_destroy(&parent);
  jb_string_destroy(&payload);
  return status;
}

hal_status_t jh_monitor_owner_unregister(const jh_monitor_owner_t *owner) {
  jh_monitor_owner_t current;
  bool valid = false;
  hal_status_t status = jh_monitor_owner_init(&current);
  if (status == HAL_OK)
    status =
        parse_marker(jb_string_data(&owner->marker_path), &current, &valid);
  if (status == HAL_OK && valid && current.pid == owner->pid &&
      strcmp(jb_string_data(&current.process_start),
             jb_string_data(&owner->process_start)) == 0) {
    unlink_entry(jb_string_data(&owner->marker_path));
    unlink_entry(jb_string_data(&owner->release_path));
  }
  jh_monitor_owner_destroy(&current);
  return status;
}

hal_status_t jh_monitor_release_request(const jh_monitor_host_t *host,
                                        const jh_monitor_owner_t *owner,
                                        jh_monitor_release_t action) {
  const char *name = jh_monitor_release_name(action);
  if (name == NULL)
    return HAL_EINVAL;
  jb_string_t start = {0}, payload = {0}, text = {0};
  hal_status_t status = jb_string_init(&start, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&payload, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&text, jb_heap_allocator());
  if (status == HAL_OK)
    status = identity(host, owner->pid, &start);
  if (status == HAL_OK && strcmp(jb_string_data(&start),
                                 jb_string_data(&owner->process_start)) != 0)
    status = HAL_ENOENT;
  if (status == HAL_OK)
    status = jb_string_assign(&text, name, strlen(name));
  jh_put(&payload, &status, "{\"action\": ");
  dumps_string(&payload, &status, &text);
  jh_put(&payload, &status, ", \"pid\": ");
  put_number(&payload, &status, (long long)owner->pid);
  jh_put(&payload, &status, ", \"port\": ");
  dumps_string(&payload, &status, &owner->port);
  jh_put(&payload, &status, ", \"processStart\": ");
  dumps_string(&payload, &status, &owner->process_start);
  jh_put(&payload, &status, ", \"requestedNs\": ");
  put_number(&payload, &status, (long long)time_ns());
  jh_put(&payload, &status, ", \"version\": 1}\n");
  bool changed = false;
  if (status == HAL_OK)
    status = jb_file_write_atomic(jb_string_data(&owner->release_path),
                                  jb_string_data(&payload),
                                  jb_string_size(&payload), false, &changed);
  if (status == HAL_OK && host != NULL && host->notify != NULL)
    status = host->notify(host->context, owner->pid);
#ifndef _WIN32
  else if (status == HAL_OK)
    status = jh_process_request_release(owner->pid);
#endif
  jb_string_destroy(&start);
  jb_string_destroy(&payload);
  jb_string_destroy(&text);
  return status;
}

hal_status_t jh_monitor_release_action(const jh_monitor_owner_t *owner,
                                       jh_monitor_release_t *action) {
  *action = JH_MONITOR_RELEASE_NONE;
  jb_json_tree_t *tree = NULL, *null_tree = NULL;
  jb_json_tree_view_t root = {0};
  const hal_status_t read = jh_monitor_read_object(
      jb_string_data(&owner->release_path), MARKER_MAX_BYTES, &tree, &root);
  if (tree == NULL)
    return read;
  jb_string_t text = {0}, folded = {0}, wanted = {0};
  hal_status_t status = jh_json_loads_text(jh_span("null"), &null_tree);
  if (status == HAL_OK)
    status = jb_string_init(&text, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&folded, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&wanted, jb_heap_allocator());
  bool present = false, valid = false;
  int64_t version = 0, pid = 0;
  /* dict.get() of a missing member is None, and int(None) raises. */
  if (status == HAL_OK &&
      value_int(member(root, "version", null_tree, &present), &version) &&
      version == MONITOR_OWNERSHIP_VERSION &&
      value_int(member(root, "pid", null_tree, &present), &pid) &&
      pid == (int64_t)owner->pid) {
    status =
        value_str(member(root, "processStart", null_tree, &present), &text);
    valid = status == HAL_OK &&
            same_text(&text, jb_string_data(&owner->process_start),
                      jb_string_size(&owner->process_start));
    if (valid)
      status = value_str(member(root, "port", null_tree, &present), &text);
    if (valid && status == HAL_OK)
      status = jh_python_casefold(jh_string_span(&text), &folded);
    if (valid && status == HAL_OK)
      status = jh_python_casefold(jh_string_span(&owner->port), &wanted);
    valid =
        valid && status == HAL_OK &&
        same_text(&folded, jb_string_data(&wanted), jb_string_size(&wanted));
  }
  if (valid)
    status = value_str(member(root, "action", null_tree, &present), &text);
  if (valid && status == HAL_OK) {
    if (same_text(&text, "upload", 6))
      *action = JH_MONITOR_RELEASE_UPLOAD;
    else if (same_text(&text, "replace", 7))
      *action = JH_MONITOR_RELEASE_REPLACE;
  }
  jb_string_destroy(&text);
  jb_string_destroy(&folded);
  jb_string_destroy(&wanted);
  jb_json_tree_destroy(null_tree);
  jb_json_tree_destroy(tree);
  return status;
}
