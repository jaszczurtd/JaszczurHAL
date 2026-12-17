#include "jh_monitor.h"
#include "hal/system/hal_system.h"
#include "jh_failure.h"
#include "jh_json_file.h"
#include "jh_process_support.h"
#include "jh_python_repr.h"
#include <jb/filesystem.h>
#include <jb/json_tree.h>
#include <jb/process.h>
#include <jb/utf8.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define YELLOW "\033[1;33m"
#define NC "\033[0m"
/* Largest .vscode settings file read for the preferred port. */
#define SETTINGS_MAX_BYTES (16u * 1024u * 1024u)
/* Largest output of fuser or lsof kept; a PID list stays far below it. */
#define OWNER_OUTPUT_MAX (1024u * 1024u)
/* subprocess.run(..., timeout=5.0) of port_owner_pids(). */
#define OWNER_TOOL_TIMEOUT_MS 5000u
/* serial.Serial(timeout=0.5) of open_serial(). */
#define READ_TIMEOUT_MS 500u
/* The longest uninterrupted slice of a pause. */
#define PAUSE_SLICE_MS 50u

static const char *const mode_names[] = {"pico", "probe", "esp", "any"};
static const char *const policy_names[] = {"wait", "replace-own",
                                           "replace-any"};

bool jh_monitor_mode_parse(const char *text, jh_monitor_mode_t *mode) {
  for (size_t i = 0; i < COUNTOF(mode_names); ++i)
    if (strcmp(text, mode_names[i]) == 0) {
      *mode = (jh_monitor_mode_t)i;
      return true;
    }
  return false;
}

const char *jh_monitor_mode_name(jh_monitor_mode_t mode) {
  return (size_t)mode < COUNTOF(mode_names) ? mode_names[mode] : "?";
}

bool jh_monitor_policy_parse(const char *text, jh_monitor_policy_t *policy) {
  for (size_t i = 0; i < COUNTOF(policy_names); ++i)
    if (strcmp(text, policy_names[i]) == 0) {
      *policy = (jh_monitor_policy_t)i;
      return true;
    }
  return false;
}

const char *jh_monitor_policy_name(jh_monitor_policy_t policy) {
  return (size_t)policy < COUNTOF(policy_names) ? policy_names[policy] : "?";
}

/* Host operations; zero members of a host select these. */
static uint32_t now_ms(const jh_monitor_host_t *host) {
  return host != NULL && host->clock_ms != NULL ? host->clock_ms(host->context)
                                                : hal_millis();
}

static bool canceled(const jh_monitor_host_t *host) {
  return host != NULL && host->canceled != NULL &&
         host->canceled(host->context);
}

void jh_monitor_pause(const jh_monitor_host_t *host, uint32_t ms) {
  if (host != NULL && host->sleep_ms != NULL) {
    host->sleep_ms(host->context, ms);
    return;
  }
  while (ms != 0 && !canceled(host)) {
    const uint32_t slice = ms < PAUSE_SLICE_MS ? ms : PAUSE_SLICE_MS;
    hal_delay_ms(slice);
    ms -= slice;
  }
}

static uint32_t self_pid(const jh_monitor_host_t *host) {
  return host != NULL && host->pid != 0 ? host->pid : jh_process_id();
}

static const jh_serial_source_t *serial_source(const jh_monitor_host_t *host) {
  return host != NULL ? host->serial : NULL;
}

static hal_status_t start_identity(const jh_monitor_host_t *host, uint32_t pid,
                                   jb_string_t *out) {
  return host != NULL && host->identity != NULL
             ? host->identity(host->context, pid, out)
             : jh_process_start_identity(pid, out);
}

static hal_status_t command_line(const jh_monitor_host_t *host, uint32_t pid,
                                 jb_string_t *out) {
  return host != NULL && host->command_line != NULL
             ? host->command_line(host->context, pid, out)
             : jh_process_command_line(pid, out);
}

static hal_status_t terminate(const jh_monitor_host_t *host, uint32_t pid) {
  return host != NULL && host->terminate != NULL
             ? host->terminate(host->context, pid)
             : jh_process_terminate(pid);
}

static bool usb_id(const jh_serial_record_t *record, char out[10]) {
  if (!record->has_vid || !record->has_pid)
    return false;
  (void)snprintf(out, 10, "%04x:%04x", (unsigned)record->vid,
                 (unsigned)record->pid);
  return true;
}

const char *jh_monitor_port_class(const jh_serial_record_t *record) {
  char id[10];
  if (!usb_id(record, id))
    return "other";
  if (strcmp(id, "2e8a:000c") == 0 || strcmp(id, "2e8a:0004") == 0)
    return "probe";
  if (strncmp(id, "2e8a:", 5) == 0)
    return "pico";
  return strncmp(id, "303a:", 5) == 0 ? "esp" : "other";
}

hal_status_t jh_monitor_port_text(const jh_serial_record_t *record,
                                  jb_string_t *out) {
  char id[10] = "?:????";
  (void)usb_id(record, id);
  hal_status_t status = HAL_OK;
  jh_put_span(out, &status, jh_string_span(&record->device));
  jh_put(out, &status, "[");
  jh_put(out, &status, jh_monitor_port_class(record));
  jh_put(out, &status, "|");
  jh_put(out, &status, id);
  jh_put(out, &status, "|");
  if (jb_string_size(&record->description) != 0)
    jh_put_span(out, &status, jh_string_span(&record->description));
  else
    jh_put(out, &status, "no-description");
  jh_put(out, &status, "]");
  return status;
}

static bool mode_matches(const jh_serial_record_t *record,
                         jh_monitor_mode_t mode) {
  return mode == JH_MONITOR_ANY ||
         strcmp(jh_monitor_port_class(record), jh_monitor_mode_name(mode)) == 0;
}

static hal_status_t assign(jb_string_t *out, const char *text) {
  return jb_string_assign(out, text, strlen(text));
}

/* reason = prefix + text. */
static hal_status_t reason_text(jb_string_t *reason, const char *prefix,
                                const char *text) {
  hal_status_t status = assign(reason, prefix);
  return status == HAL_OK ? jh_append(reason, text) : status;
}

/* The matching listed ports of find_port(): their count, the first one. */
static hal_status_t identity_matches(const jh_serial_source_t *source,
                                     const jb_vector_t *records,
                                     const jh_monitor_selection_t *selection,
                                     size_t *count, size_t *first) {
  *count = 0;
  *first = SIZE_MAX;
  hal_status_t status = HAL_OK;
  for (size_t i = 0; status == HAL_OK && i < jb_vector_size(records); ++i) {
    const jh_serial_record_t *record = jb_vector_const_at(records, i);
    bool matches = false;
    if (!jh_serial_is_candidate(source, jb_string_data(&record->device)))
      continue;
    status = jh_serial_matches_identity(record, selection->tokens,
                                        selection->expected, &matches);
    if (status == HAL_OK && matches && (*count)++ == 0)
      *first = i;
  }
  return status;
}

/* jh_serial_list() into records on the first call only. find_port()
 * lists where Python does: for serial_port_exists() on Windows, the
 * identity and the scan by mode. */
static hal_status_t list_once(const jh_serial_source_t *source,
                              jb_vector_t *records, bool *listed) {
  if (*listed)
    return HAL_OK;
  *listed = true;
  return jh_serial_list(source, records);
}

static hal_status_t find_in(const jh_serial_source_t *source,
                            jb_vector_t *records, bool *listed,
                            const jh_monitor_selection_t *selection,
                            jb_string_t *port, jb_string_t *reason) {
  const char *preferred =
      selection->preferred != NULL ? selection->preferred : "";
  bool available = false;
  hal_status_t status = HAL_OK;
  if (preferred[0] != '\0' && !selection->preferred_cut) {
    if (jh_serial_platform(source) == JH_SERIAL_WINDOWS)
      status = list_once(source, records, listed);
    if (status == HAL_OK)
      status = jh_serial_exists(source, records, preferred, &available);
  }
  if (status == HAL_OK && available) {
    size_t index = SIZE_MAX;
    bool matches = !selection->follow_identity;
    if (!matches)
      status = list_once(source, records, listed);
    if (status == HAL_OK && !matches)
      status = jh_serial_find(source, records, preferred, &index);
    if (status == HAL_OK && index != SIZE_MAX)
      status = jh_serial_matches_identity(jb_vector_const_at(records, index),
                                          selection->tokens,
                                          selection->expected, &matches);
    if (status == HAL_OK && matches) {
      status = reason_text(reason, "preferred:", preferred);
      return status == HAL_OK ? assign(port, preferred) : status;
    }
  }
  if (status == HAL_OK && selection->follow_identity) {
    size_t count = 0, first = SIZE_MAX;
    status = list_once(source, records, listed);
    if (status == HAL_OK)
      status = identity_matches(source, records, selection, &count, &first);
    if (status == HAL_OK && count == 1) {
      const jh_serial_record_t *record = jb_vector_const_at(records, first);
      status = assign(reason, "verified-identity:");
      if (status == HAL_OK)
        status = jh_monitor_port_text(record, reason);
      return status == HAL_OK
                 ? jb_string_assign(port, jb_string_data(&record->device),
                                    jb_string_size(&record->device))
                 : status;
    }
    if (status == HAL_OK && count > 1)
      return assign(reason, "identity-ambiguous");
    if (status == HAL_OK && available)
      return reason_text(reason, "preferred-unverified:", preferred);
    if (status == HAL_OK && preferred[0] == '\0')
      return assign(reason, "identity-not-found");
  }
  if (status == HAL_OK && preferred[0] != '\0')
    return reason_text(reason, "preferred-missing:", preferred);
  if (status == HAL_OK)
    status = list_once(source, records, listed);
  for (size_t i = 0; status == HAL_OK && i < jb_vector_size(records); ++i) {
    const jh_serial_record_t *record = jb_vector_const_at(records, i);
    if (jh_serial_is_candidate(source, jb_string_data(&record->device)) &&
        mode_matches(record, selection->mode)) {
      jb_string_clear(reason);
      status = jh_monitor_port_text(record, reason);
      return status == HAL_OK
                 ? jb_string_assign(port, jb_string_data(&record->device),
                                    jb_string_size(&record->device))
                 : status;
    }
  }
  return status == HAL_OK ? assign(reason, "not-found") : status;
}

hal_status_t jh_monitor_find_port(const jh_serial_source_t *source,
                                  const jh_monitor_selection_t *selection,
                                  jb_string_t *port, jb_string_t *reason) {
  jb_string_clear(port);
  jb_string_clear(reason);
  jb_vector_t records = {0};
  bool listed = false;
  hal_status_t status = jh_serial_records_init(&records);
  if (status == HAL_OK)
    status = find_in(source, &records, &listed, selection, port, reason);
  if (status != HAL_OK)
    jb_string_clear(port);
  jh_serial_records_destroy(&records);
  return status;
}

hal_status_t jh_monitor_port_exists(const jh_serial_source_t *source,
                                    const char *port, bool *exists) {
  *exists = false;
  jb_vector_t records = {0};
  hal_status_t status = jh_serial_records_init(&records);
  if (status == HAL_OK && jh_serial_platform(source) == JH_SERIAL_WINDOWS)
    status = jh_serial_list(source, &records);
  if (status == HAL_OK)
    status = jh_serial_exists(source, &records, port, exists);
  jh_serial_records_destroy(&records);
  return status;
}

hal_status_t jh_monitor_waiting_ports(const jh_serial_source_t *source,
                                      jb_string_t *out) {
  jb_string_clear(out);
  jb_vector_t records = {0}, fallback = {0};
  hal_status_t status = jh_serial_records_init(&records);
  if (status == HAL_OK)
    status = jh_list_init(&fallback);
  if (status == HAL_OK)
    status = jh_serial_list(source, &records);
  size_t listed = 0;
  for (size_t i = 0; status == HAL_OK && i < jb_vector_size(&records); ++i) {
    const jh_serial_record_t *record = jb_vector_const_at(&records, i);
    if (!jh_serial_is_candidate(source, jb_string_data(&record->device)))
      continue;
    status = jh_append(out, listed++ == 0 ? " (" : ", ");
    if (status == HAL_OK)
      status = jh_monitor_port_text(record, out);
  }
  if (status == HAL_OK && listed == 0)
    status = jh_serial_fallback_candidates(source, &records, &fallback);
  for (size_t i = 0; status == HAL_OK && i < jb_vector_size(&fallback); ++i) {
    status = jh_append(out, i == 0 ? " (" : ", ");
    if (status == HAL_OK)
      status = jh_append_span(out, jh_string_span(jh_list_at(&fallback, i)));
  }
  if (status == HAL_OK && jb_string_size(out) != 0)
    status = jh_append(out, ")");
  jh_serial_records_destroy(&records);
  jh_list_destroy(&fallback);
  return status;
}

/* The stripped value of a nonempty string member, or false. */
static bool settings_port(jb_json_tree_view_t object, const char *key,
                          jb_json_span_t *port) {
  jb_json_tree_view_t value = {0};
  jb_json_span_t text = {NULL, 0};
  return jh_json_member(object, key, &value) &&
         jh_json_type(value) == JB_JSON_STRING &&
         jb_json_tree_text(value, &text) == HAL_OK &&
         jh_python_strip(text, port) && port->length != 0;
}

/* The preferred port of one settings file, appended to out when found. */
static hal_status_t file_port(const char *project, const char *name,
                              const char *const *keys, size_t count,
                              jb_string_t *out, bool *found) {
  jb_string_t directory = {0}, path = {0};
  jb_json_tree_t *tree = NULL;
  jb_json_tree_view_t root = {0};
  hal_status_t status = jb_string_init(&directory, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&path, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_path_join(project, ".vscode", &directory);
  if (status == HAL_OK)
    status = jh_path_join(jb_string_data(&directory), name, &path);
  if (status == HAL_OK)
    status = jh_monitor_read_object(jb_string_data(&path), SETTINGS_MAX_BYTES,
                                    &tree, &root);
  for (size_t i = 0; status == HAL_OK && tree != NULL && i < count; ++i) {
    jb_json_span_t port = {NULL, 0};
    if (settings_port(root, keys[i], &port)) {
      status = jb_string_assign(out, port.data, port.length);
      *found = status == HAL_OK;
      break;
    }
  }
  jb_json_tree_destroy(tree);
  jb_string_destroy(&directory);
  jb_string_destroy(&path);
  return status;
}

hal_status_t jh_monitor_preferred_port(const char *port, const char *project,
                                       jb_string_t *out) {
  jb_string_clear(out);
  if (port != NULL && port[0] != '\0')
    return assign(out, port);
  if (project == NULL || project[0] == '\0')
    return HAL_OK;
  static const char *const local[] = {"uploadPort"};
  static const char *const settings[] = {
      "jaszczurhal.uploadPort", "persistentSerialMonitor.port", "serial.port"};
  bool found = false;
  hal_status_t status = file_port(project, "jaszczurhal.local.json", local,
                                  COUNTOF(local), out, &found);
  if (status == HAL_OK && !found)
    status = file_port(project, "settings.json", settings, COUNTOF(settings),
                       out, &found);
  return status;
}

hal_status_t jh_monitor_upload_marker(const char *project, jb_string_t *out) {
  jb_string_t directory = {0};
  hal_status_t status = jb_string_init(&directory, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_path_join(project, ".vscode", &directory);
  if (status == HAL_OK)
    status =
        jh_path_join(jb_string_data(&directory), ".jh-upload-in-progress", out);
  jb_string_destroy(&directory);
  return status;
}

static int compare_pids(const void *left, const void *right) {
  const uint32_t a = *(const uint32_t *)left, b = *(const uint32_t *)right;
  return (a > b) - (a < b);
}

#ifndef _WIN32
typedef struct {
  jb_string_t *text;
  const jh_monitor_host_t *host;
} tool_output_t;

static hal_status_t collect_stdout(void *context, jb_process_stream_t stream,
                                   const unsigned char *data, size_t length) {
  tool_output_t *output = context;
  if (stream != JB_PROCESS_STDOUT)
    return HAL_OK;
  if (length > OWNER_OUTPUT_MAX - jb_string_size(output->text))
    return HAL_EOVERFLOW;
  return jb_string_append(output->text, (const char *)data, length);
}

static bool tool_canceled(void *context) {
  const tool_output_t *output = context;
  return canceled(output->host);
}

static bool ascii_space(char c) {
  return c == ' ' || (c >= '\t' && c <= '\r') || (c >= '\x1c' && c <= '\x1f');
}

/* The IDs one owner tool prints, appended to pids; none when it cannot run,
 * fails to finish or prints text that is not UTF-8. Cancellation aborts
 * the scan. */
static hal_status_t tool_owners(const jh_monitor_host_t *host,
                                const char *directory, const char *name,
                                const char *const *arguments,
                                jb_vector_t *pids) {
  jb_string_t executable = {0}, text = {0};
  jh_failure_t failure;
  jh_failure_init(&failure);
  hal_status_t status = jb_string_init(&executable, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&text, jb_heap_allocator());
  hal_status_t found = status;
  if (status == HAL_OK)
    found =
        jh_process_executable(name, directory, false, &executable, &failure);
  if (found == HAL_ENOMEM)
    status = found;
  tool_output_t output = {&text, host};
  hal_status_t ran = HAL_ENOENT;
  if (status == HAL_OK && found == HAL_OK) {
    jb_process_options_t options = {0};
    jb_process_result_t result;
    options.executable = jb_string_data(&executable);
    options.arguments = arguments;
    options.working_directory = directory;
    options.timeout_ms = OWNER_TOOL_TIMEOUT_MS;
    options.output = collect_stdout;
    options.canceled = tool_canceled;
    options.context = &output;
    ran = jb_process_run(&options, &result);
    if (ran == HAL_ENOMEM || ran == HAL_ECANCELED)
      status = ran;
  }
  size_t invalid = 0;
  const char *data = jb_string_data(&text);
  const size_t length = jb_string_size(&text);
  if (status == HAL_OK && ran == HAL_OK &&
      jb_utf8_validate(data, length, &invalid) == HAL_OK) {
    for (size_t i = 0; status == HAL_OK && i < length;) {
      while (i < length && ascii_space(data[i]))
        ++i;
      const size_t begin = i;
      while (i < length && !ascii_space(data[i]))
        ++i;
      bool negative = false;
      uint64_t pid = 0;
      const jb_json_span_t token = {data + begin, i - begin};
      if (token.length != 0 &&
          jh_python_int(token, 10, (uint64_t)UINT32_MAX + 1u, &negative,
                        &pid) &&
          !negative && pid != 0 && pid <= UINT32_MAX) {
        const uint32_t value = (uint32_t)pid;
        status = jb_vector_append(pids, &value, 1);
      }
    }
  }
  jb_string_destroy(&executable);
  jb_string_destroy(&text);
  jh_failure_destroy(&failure);
  return status;
}

/* Linux port_owner_pids(): fuser, then lsof without blocking stat calls. */
static hal_status_t host_owners(const jh_monitor_host_t *host, const char *port,
                                jb_vector_t *pids) {
  jb_string_t directory = {0}, name = {0};
  hal_status_t status = jb_string_init(&directory, jb_heap_allocator());
  if (status == HAL_OK && host != NULL && host->working_directory != NULL) {
    status = assign(&directory, host->working_directory);
  } else if (status == HAL_OK) {
    jh_failure_t failure;
    jh_failure_init(&failure);
    status = jh_working_directory(&directory, &failure);
    jh_failure_destroy(&failure);
  }
  if (status == HAL_OK)
    status = jb_string_init(&name, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_serial_open_name(serial_source(host), port, &name);
  const char *const fuser[] = {jb_string_data(&name), NULL};
  const char *const lsof[] = {"-b", "-w", "-t", "--", jb_string_data(&name),
                              NULL};
  if (status == HAL_OK)
    status =
        tool_owners(host, jb_string_data(&directory), "fuser", fuser, pids);
  if (status == HAL_OK)
    status = tool_owners(host, jb_string_data(&directory), "lsof", lsof, pids);
  jb_string_destroy(&name);
  jb_string_destroy(&directory);
  return status;
}
#endif

hal_status_t jh_monitor_owner_pids(const jh_monitor_host_t *host,
                                   const char *port, jb_vector_t *pids) {
  jb_vector_clear(pids);
  if (canceled(host))
    return HAL_ECANCELED;
  hal_status_t status = HAL_OK;
  if (host != NULL && host->owners != NULL)
    status = host->owners(host->context, port, pids);
#ifndef _WIN32
  else if (jh_serial_platform(serial_source(host)) == JH_SERIAL_LINUX)
    status = host_owners(host, port, pids);
#endif
  if (status == HAL_OK && canceled(host))
    status = HAL_ECANCELED;
  if (status != HAL_OK) {
    jb_vector_clear(pids);
    return status;
  }
  uint32_t *values = jb_vector_data(pids);
  size_t count = jb_vector_size(pids), kept = 0;
  if (count > 1)
    qsort(values, count, sizeof *values, compare_pids);
  for (size_t i = 0; i < count; ++i)
    if (kept == 0 || values[kept - 1] != values[i])
      values[kept++] = values[i];
  return jb_vector_resize(pids, kept);
}

/* One snapshot of a busy port: the verified monitor marker and the owners,
 * with the marker's PID among them. */
typedef struct {
  jh_monitor_owner_t owner;
  jb_vector_t pids;
  bool found;
} snapshot_t;

static hal_status_t snapshot_init(snapshot_t *snapshot) {
  memset(snapshot, 0, sizeof *snapshot);
  hal_status_t status = jh_monitor_owner_init(&snapshot->owner);
  if (status == HAL_OK)
    status =
        jb_vector_init(&snapshot->pids, sizeof(uint32_t), jb_heap_allocator());
  return status;
}

static void snapshot_destroy(snapshot_t *snapshot) {
  jh_monitor_owner_destroy(&snapshot->owner);
  jb_vector_destroy(&snapshot->pids);
}

static bool has_pid(const jb_vector_t *pids, uint32_t pid) {
  for (size_t i = 0; i < jb_vector_size(pids); ++i)
    if (*(const uint32_t *)jb_vector_const_at(pids, i) == pid)
      return true;
  return false;
}

/* load_monitor_ownership() with cleanup and port_owner_pids() plus the
 * marker's PID, sorted. */
static hal_status_t take_snapshot(const jh_monitor_host_t *host,
                                  const char *project, const char *port,
                                  snapshot_t *snapshot) {
  hal_status_t status = jh_monitor_owner_load(
      host, project, port, true, &snapshot->owner, &snapshot->found);
  if (status == HAL_OK)
    status = jh_monitor_owner_pids(host, port, &snapshot->pids);
  if (status == HAL_OK && snapshot->found &&
      !has_pid(&snapshot->pids, snapshot->owner.pid)) {
    status = jb_vector_append(&snapshot->pids, &snapshot->owner.pid, 1);
    uint32_t *values = jb_vector_data(&snapshot->pids);
    if (status == HAL_OK)
      qsort(values, jb_vector_size(&snapshot->pids), sizeof *values,
            compare_pids);
  }
  return status;
}

/* Whether a process other than this one holds the port. */
static bool snapshot_busy(const jh_monitor_host_t *host,
                          const snapshot_t *snapshot) {
  const uint32_t self = self_pid(host);
  for (size_t i = 0; i < jb_vector_size(&snapshot->pids); ++i)
    if (*(const uint32_t *)jb_vector_const_at(&snapshot->pids, i) != self)
      return true;
  return false;
}

static hal_status_t snapshot_lines(const jh_monitor_host_t *host,
                                   const snapshot_t *snapshot,
                                   jb_string_t *out) {
  jb_string_clear(out);
  jb_string_t command = {0};
  hal_status_t status = jb_string_init(&command, jb_heap_allocator());
  const uint32_t self = self_pid(host);
  size_t lines = 0;
  for (size_t i = 0; status == HAL_OK && i < jb_vector_size(&snapshot->pids);
       ++i) {
    const uint32_t pid =
        *(const uint32_t *)jb_vector_const_at(&snapshot->pids, i);
    if (pid == self)
      continue;
    char number[16];
    (void)snprintf(number, sizeof number, "%lu", (unsigned long)pid);
    status = command_line(host, pid, &command);
    jh_put(out, &status, "  PID ");
    jh_put(out, &status, number);
    jh_put(out, &status, ": ");
    if (jb_string_size(&command) != 0)
      jh_put_span(out, &status, jh_string_span(&command));
    else
      jh_put(out, &status, "?");
    if (snapshot->found && pid == snapshot->owner.pid)
      jh_put(out, &status, " [JaszczurHAL monitor marker]");
    jh_put(out, &status, "\n");
    ++lines;
  }
  if (status == HAL_OK && lines == 0 &&
      jh_serial_platform(serial_source(host)) == JH_SERIAL_WINDOWS)
    status = jh_append(out, "  PID unavailable: no verified JaszczurHAL "
                            "monitor marker for the busy COM port\n");
  jb_string_destroy(&command);
  return status;
}

hal_status_t jh_monitor_owner_lines(const jh_monitor_host_t *host,
                                    const char *project, const char *port,
                                    jb_string_t *out) {
  jb_string_clear(out);
  snapshot_t snapshot;
  hal_status_t status = snapshot_init(&snapshot);
  if (status == HAL_OK)
    status = take_snapshot(host, project, port, &snapshot);
  if (status == HAL_OK)
    status = snapshot_lines(host, &snapshot, out);
  snapshot_destroy(&snapshot);
  return status;
}

/* print(header) and print("\n".join(format_port_owners())). */
static hal_status_t busy_report(const jh_monitor_host_t *host,
                                const snapshot_t *snapshot, const char *port,
                                const char *suffix, jb_string_t *report) {
  jb_string_t lines = {0};
  hal_status_t status = jb_string_init(&lines, jb_heap_allocator());
  if (status == HAL_OK)
    status = snapshot_lines(host, snapshot, &lines);
  jh_put(report, &status, YELLOW "Port ");
  jh_put(report, &status, port);
  jh_put(report, &status, suffix);
  jh_put(report, &status, NC "\n");
  if (status == HAL_OK && jb_string_size(&lines) == 0)
    status = jh_append(report, "\n");
  else if (status == HAL_OK)
    status = jh_append_span(report, jh_string_span(&lines));
  jb_string_destroy(&lines);
  return status;
}

/* Wait up to timeout_ms, in steps of 0.1 s, until neither a verified marker
 * nor another owner holds the port. */
static hal_status_t wait_released(const jh_monitor_host_t *host,
                                  const char *project, const char *port,
                                  uint32_t timeout_ms, bool *released) {
  *released = false;
  const uint32_t start = now_ms(host);
  hal_status_t status = HAL_OK;
  while (status == HAL_OK && !canceled(host) &&
         !hal_elapsed_u32(now_ms(host), start, timeout_ms)) {
    snapshot_t current;
    status = snapshot_init(&current);
    if (status == HAL_OK)
      status = jh_monitor_owner_load(host, project, port, true, &current.owner,
                                     &current.found);
    if (status == HAL_OK)
      status = jh_monitor_owner_pids(host, port, &current.pids);
    const bool done =
        status == HAL_OK && !current.found && !snapshot_busy(host, &current);
    snapshot_destroy(&current);
    if (done) {
      *released = true;
      break;
    }
    if (status == HAL_OK)
      jh_monitor_pause(host, 100);
  }
  return status;
}

/* The monitor of snapshot still holds the marker with its start identity. */
static hal_status_t same_monitor(const jh_monitor_host_t *host,
                                 const char *project, const char *port,
                                 const jh_monitor_owner_t *previous,
                                 jh_monitor_owner_t *current, bool *same) {
  *same = false;
  jb_string_t start = {0};
  hal_status_t status = jb_string_init(&start, jb_heap_allocator());
  bool found = false;
  if (status == HAL_OK)
    status = jh_monitor_owner_load(host, project, port, true, current, &found);
  if (status == HAL_OK && found && current->pid == previous->pid &&
      strcmp(jb_string_data(&current->process_start),
             jb_string_data(&previous->process_start)) == 0) {
    status = start_identity(host, current->pid, &start);
    *same = status == HAL_OK &&
            strcmp(jb_string_data(&start),
                   jb_string_data(&current->process_start)) == 0;
  }
  jb_string_destroy(&start);
  return status;
}

/* Older native and Python uploaders wrote only the decimal PID. A second
 * line records the start identity so that PID reuse cannot stall a monitor. */
static hal_status_t inspect_upload(const jh_monitor_host_t *host,
                                   const char *path, bool finish,
                                   bool *active) {
  *active = false;
  jb_fs_info_t info = {0};
  hal_status_t status = jb_fs_status(path, false, &info);
  if (status == HAL_ENOENT)
    return HAL_OK;
  if (status != HAL_OK)
    return status;
  if (info.kind != JB_FS_REGULAR || !info.size || info.size > 256)
    return HAL_EBUSY;
  jb_file_data_t file = {0};
  status = jb_file_read(path, 256, &file);
  if (status != HAL_OK)
    return status == HAL_ENOENT ? HAL_OK : status;
  const char *text = (const char *)file.data;
  size_t end = 0;
  while (end < file.length && text[end] >= '0' && text[end] <= '9')
    ++end;
  uint64_t number = 0;
  bool negative = false;
  if (!end || (end < file.length && text[end] != '\n') ||
      memchr(text, '\0', file.length) ||
      !jh_python_int((jb_json_span_t){text, end}, 10, (uint64_t)UINT32_MAX + 1u,
                     &negative, &number) ||
      !number || number > UINT32_MAX) {
    jb_file_release(&file);
    return HAL_EBUSY;
  }
  const uint32_t pid = (uint32_t)number;
  const size_t offset = end < file.length ? end + 1 : end;
  const jb_json_span_t saved = {text + offset, file.length - offset};
  jb_string_t start = {0};
  bool exited = false;
  status = jb_string_init(&start, jb_heap_allocator());
  if (status == HAL_OK) {
    if (host && host->identity) {
      status = start_identity(host, pid, &start);
      exited = status == HAL_OK && !start.length;
    } else {
      status = jh_process_probe_identity(pid, &start, &exited);
    }
  }
  const bool reused = saved.length && start.length &&
                      !jh_span_equal(saved, jh_string_span(&start));
  jb_string_destroy(&start);
  jb_file_release(&file);
  if (status != HAL_OK)
    return status;
  if (finish && (pid != self_pid(host) || reused))
    return HAL_EBUSY;
  if (!finish && !exited && !reused) {
    *active = true;
    return HAL_OK;
  }
  status = jb_fs_remove(path, false);
  return status == HAL_ENOENT ? HAL_OK : status;
}

static hal_status_t publish_upload(const jh_monitor_host_t *host,
                                   const char *path, bool *created) {
  const uint32_t pid = self_pid(host);
  jb_string_t start = {0};
  hal_status_t status = jb_string_init(&start, jb_heap_allocator());
  if (status == HAL_OK)
    status = start_identity(host, pid, &start);
  if (status == HAL_OK) {
    char text[256];
    const int size = snprintf(text, sizeof text, "%lu%s%s", (unsigned long)pid,
                              start.length ? "\n" : "", jb_string_data(&start));
    status = size < 0 || (size_t)size >= sizeof text
                 ? HAL_EOVERFLOW
                 : jh_process_publish_new(path, text, (size_t)size, created);
  }
  jb_string_destroy(&start);
  return status;
}

/* Hold the .vscode lock only across inspection, removal and publication.
 * Two processes recovering the same stale marker must never unlink the
 * winner's new marker. The project build lock can already be held here. */
typedef enum { CLAIM_UPLOAD, CHECK_UPLOAD, FINISH_UPLOAD } upload_action_t;

static hal_status_t update_upload(const jh_monitor_host_t *host,
                                  const char *path, upload_action_t action,
                                  bool *result) {
  bool busy = false, created = false;
  jh_process_directory_lock_t *lock = NULL;
  jb_string_t directory = {0};
  jh_failure_t failure;
  jh_failure_init(&failure);
  hal_status_t status = jb_string_init(&directory, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_path_parent(path, &directory, &failure);
  if (status == HAL_OK && action == CLAIM_UPLOAD)
    status = jb_fs_mkdir(jb_string_data(&directory), true);
  if (status == HAL_OK)
    status = jh_process_lock_directory_mode(
        jb_string_data(&directory), false, host ? host->canceled : NULL,
        host ? host->context : NULL, NULL, NULL, &lock);
  if (status == HAL_OK)
    status = inspect_upload(host, path, action == FINISH_UPLOAD, &busy);
  if (status == HAL_OK && action == CLAIM_UPLOAD) {
    if (!busy)
      status = publish_upload(host, path, &created);
    if (!created && status == HAL_OK)
      status = HAL_EBUSY;
  }
  *result = action == CLAIM_UPLOAD ? created : busy;
  const hal_status_t unlocked = jh_process_unlock_directory(&lock);
  jh_failure_destroy(&failure);
  jb_string_destroy(&directory);
  if (action != CLAIM_UPLOAD && status == HAL_ENOENT)
    status = HAL_OK;
  return status == HAL_OK ? unlocked : status;
}

hal_status_t jh_monitor_upload_active(const jh_monitor_host_t *host,
                                      const char *path, bool *active) {
  return update_upload(host, path, CHECK_UPLOAD, active);
}

hal_status_t jh_monitor_upload_finish(const char *path) {
  bool unused;
  return update_upload(NULL, path, FINISH_UPLOAD, &unused);
}

static hal_status_t begin_upload(const jh_monitor_host_t *host,
                                 const char *project, jb_string_t *marker) {
  bool created = false;
  hal_status_t status = jh_monitor_upload_marker(project, marker);
  if (status == HAL_OK)
    status =
        update_upload(host, jb_string_data(marker), CLAIM_UPLOAD, &created);
  if (!created)
    jb_string_clear(marker);
  return status;
}

static hal_status_t request_port(const jh_monitor_host_t *host,
                                 const char *project, const char *port,
                                 jh_monitor_policy_t policy,
                                 jb_string_t *marker, jb_string_t *report,
                                 bool *free) {
  *free = false;
  jb_string_clear(report);
  snapshot_t snapshot;
  jh_monitor_owner_t current = {0};
  hal_status_t status = snapshot_init(&snapshot);
  if (status == HAL_OK)
    status = jh_monitor_owner_init(&current);
  if (status == HAL_OK)
    status = take_snapshot(host, project, port, &snapshot);
  if (status != HAL_OK || !snapshot_busy(host, &snapshot)) {
    *free = status == HAL_OK;
    goto done;
  }
  if (policy == JH_MONITOR_WAIT) {
    status = busy_report(host, &snapshot, port,
                         " is busy; waiting. Owners:", report);
    goto done;
  }
  bool foreign = !snapshot.found;
  const uint32_t self = self_pid(host);
  for (size_t i = 0; i < jb_vector_size(&snapshot.pids); ++i) {
    const uint32_t pid =
        *(const uint32_t *)jb_vector_const_at(&snapshot.pids, i);
    foreign = foreign || (pid != self && pid != snapshot.owner.pid);
  }
  if (foreign) {
    status = busy_report(
        host, &snapshot, port,
        " is busy and no verified own monitor can be replaced. Owners:",
        report);
    goto done;
  }
  /* ProcessLookupError and PermissionError keep the port busy; so does any
   * other failure of the request, where Python raises. */
  if (marker && (status = begin_upload(host, project, marker)) != HAL_OK)
    goto done;
  if (jh_monitor_release_request(host, &snapshot.owner,
                                 marker ? JH_MONITOR_RELEASE_UPLOAD
                                        : JH_MONITOR_RELEASE_REPLACE) != HAL_OK)
    goto done;
  status = wait_released(host, project, port, marker ? 3000u : 2000u, free);
  if (status != HAL_OK || *free || canceled(host))
    goto done;
  bool same = false;
  status = same_monitor(host, project, port, &snapshot.owner, &current, &same);
  if (status == HAL_OK && same && terminate(host, current.pid) == HAL_OK)
    status = wait_released(host, project, port, 1000u, free);
done:
  snapshot_destroy(&snapshot);
  jh_monitor_owner_destroy(&current);
  if (status != HAL_OK)
    *free = false;
  return status;
}

hal_status_t jh_monitor_lock_policy(const jh_monitor_host_t *host,
                                    const char *project, const char *port,
                                    jh_monitor_policy_t policy,
                                    jb_string_t *report, bool *free) {
  return request_port(host, project, port, policy, NULL, report, free);
}

hal_status_t jh_monitor_release_upload(const jh_monitor_host_t *host,
                                       const char *project, const char *port,
                                       jb_string_t *marker, jb_string_t *report,
                                       bool *free) {
  return request_port(host, project, port, JH_MONITOR_REPLACE_OWN, marker,
                      report, free);
}

void jh_monitor_reader_init(jh_monitor_reader_t *reader,
                            jh_monitor_read_fn read, void *context) {
  memset(reader, 0, sizeof *reader);
  reader->read = read;
  reader->context = context;
}

hal_status_t jh_monitor_readline(jh_monitor_reader_t *reader,
                                 const jh_monitor_host_t *host,
                                 jb_string_t *raw, bool *complete) {
  *complete = false;
  const uint32_t start = now_ms(host);
  for (;;) {
    if (reader->start == reader->end) {
      if (hal_elapsed_u32(now_ms(host), start, READ_TIMEOUT_MS) ||
          canceled(host))
        return HAL_OK;
      size_t count = 0;
      const hal_status_t status =
          reader->read(reader->context, reader->buffer, sizeof reader->buffer,
                       READ_TIMEOUT_MS, &count);
      if (status == HAL_ETIMEOUT || status == HAL_EAGAIN ||
          (status == HAL_OK && count == 0)) {
        *complete = true;
        return HAL_OK;
      }
      if (status != HAL_OK) {
        jb_string_clear(raw);
        return status;
      }
      reader->start = 0;
      reader->end =
          count < sizeof reader->buffer ? count : sizeof reader->buffer;
    }
    const char byte = (char)reader->buffer[reader->start++];
    const hal_status_t status = jb_string_append(raw, &byte, 1);
    if (status != HAL_OK)
      return status;
    if (byte == '\n' || jb_string_size(raw) >= JH_MONITOR_LINE_MAX) {
      *complete = true;
      return HAL_OK;
    }
  }
}

hal_status_t jh_monitor_line_text(jb_json_span_t raw, jb_string_t *out) {
  const hal_status_t status = jh_python_decode(raw, true, out);
  size_t length = jb_string_size(out);
  while (status == HAL_OK && length != 0 &&
         jb_string_data(out)[length - 1] == '\n')
    --length;
  return status == HAL_OK ? jb_string_resize(out, length, '\0') : status;
}
