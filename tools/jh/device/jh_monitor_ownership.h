#ifndef JH_MONITOR_OWNERSHIP_H
#define JH_MONITOR_OWNERSHIP_H

/** @file jh_monitor_ownership.h
 * Ownership markers of the persistent serial monitor and its release
 * requests, compatible with vscode/runtime/monitor/ownership.py: a version 1
 * marker <tempfile.gettempdir()>/jaszczurhal-monitor/<project key>/<port
 * key>.json names the monitor process that holds a port of a project, and
 * <port key>.release.json beside it asks that process to let the port go for
 * an upload or a replacing monitor. The keys are the first 16 hexadecimal
 * digits of SHA-256 over os.path.normcase() of the resolved project directory
 * and over resolve_serial_port().casefold() of the port. Both files hold
 * json.dumps(payload, sort_keys=True) and a line feed.
 *
 * project arguments are the project directory as Path.resolve() spells it
 * (jh_python_resolve), or "" without a project. A marker is read as
 * json.loads() reads it. Unlike Python, an integer field written as a JSON
 * number with a fraction or an exponent makes a marker invalid instead of
 * being truncated, and so does text that is not UTF-8 instead of raising. */
#include "jh_serial.h"
#include <jb/json_tree.h>
#include <jb/string.h>
#include <jb/vector.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  JH_MONITOR_RELEASE_NONE,
  JH_MONITOR_RELEASE_UPLOAD, /**< "upload": release_port_for_upload(). */
  JH_MONITOR_RELEASE_REPLACE /**< "replace": another monitor takes over. */
} jh_monitor_release_t;

/** The host operations behind the markers and the monitor (jh_monitor.h).
 * Zero members select the host: the serial rules and records of
 * jh_serial_source_t, jh_process_temp_directory, jh_process_start_identity,
 * for a release request jh_process_request_release on POSIX and nothing on
 * Windows, the port owners that fuser and lsof name on Linux and none on
 * Windows, jh_process_command_line, jh_process_terminate, hal_millis,
 * hal_delay_ms, no cancellation, jh_process_id and the working directory.
 * Tests pass their own. A NULL host selects the host for everything. */
typedef struct {
  const jh_serial_source_t *serial;
  const char *temporary; /**< tempfile.gettempdir(). */
  hal_status_t (*identity)(void *context, uint32_t pid, jb_string_t *out);
  hal_status_t (*notify)(void *context, uint32_t pid);
  /** port_owner_pids(): append the IDs of the processes that hold port open
   * to pids (uint32_t), in any order. */
  hal_status_t (*owners)(void *context, const char *port, jb_vector_t *pids);
  hal_status_t (*command_line)(void *context, uint32_t pid, jb_string_t *out);
  hal_status_t (*terminate)(void *context, uint32_t pid);
  uint32_t (*clock_ms)(void *context); /**< Monotonic, wrapping. */
  void (*sleep_ms)(void *context, uint32_t ms);
  bool (*canceled)(void *context); /**< Polled while the monitor waits. */
  void *context;
  uint32_t pid;                  /**< os.getpid(); 0 for jh_process_id(). */
  const char *working_directory; /**< Absolute, for fuser and lsof. */
} jh_monitor_host_t;

/** MonitorOwnership: the fields of a version 1 marker and its two paths. */
typedef struct {
  jb_string_t port, process_start, project, marker_path, release_path;
  uint32_t pid;
  int64_t created_ns;
} jh_monitor_owner_t;

hal_status_t jh_monitor_owner_init(jh_monitor_owner_t *owner);
void jh_monitor_owner_destroy(jh_monitor_owner_t *owner);

/** _ownership_paths(): the marker and release request paths of project and
 * port, replacing marker and release. */
hal_status_t jh_monitor_paths(const jh_monitor_host_t *host,
                              const char *project, const char *port,
                              jb_string_t *marker, jb_string_t *release);

/** load_monitor_ownership(): found is true and owner holds the marker when
 * it names project and port and its process still has the recorded start
 * identity. Otherwise, with cleanup, an existing marker and its release
 * request are removed. HAL_OK unless a path or string operation fails. */
hal_status_t jh_monitor_owner_load(const jh_monitor_host_t *host,
                                   const char *project, const char *port,
                                   bool cleanup, jh_monitor_owner_t *owner,
                                   bool *found);

/** register_monitor_ownership(): record process pid as the monitor of port,
 * with the resolved port, the current time and no release request. The
 * marker appears whole or not at all. HAL_ESTATE when the process has no
 * start identity and HAL_EBUSY when a live monitor already owns the port,
 * both with the Python message in error; HAL_OK fills owner. A failure
 * after the marker appeared removes it again, where Python keeps it. */
hal_status_t jh_monitor_owner_register(const jh_monitor_host_t *host,
                                       const char *project, const char *port,
                                       uint32_t pid, jh_monitor_owner_t *owner,
                                       jb_string_t *error);

/** unregister_monitor_ownership(): remove the marker and release request
 * when the marker still names the PID and start identity of owner. */
hal_status_t jh_monitor_owner_unregister(const jh_monitor_owner_t *owner);

/** request_monitor_release(): write the release request of action
 * atomically and notify the owner. HAL_ENOENT when the owner process no
 * longer has its start identity (ProcessLookupError), HAL_EINVAL for
 * JH_MONITOR_RELEASE_NONE, otherwise the status of the write or of the
 * notification. */
hal_status_t jh_monitor_release_request(const jh_monitor_host_t *host,
                                        const jh_monitor_owner_t *owner,
                                        jh_monitor_release_t action);

/** monitor_release_action(): the action of a release request addressed to
 * owner (version, PID, start identity and casefolded port agree), or
 * JH_MONITOR_RELEASE_NONE. */
hal_status_t jh_monitor_release_action(const jh_monitor_owner_t *owner,
                                       jh_monitor_release_t *action);

/** "upload" or "replace"; NULL for JH_MONITOR_RELEASE_NONE. */
const char *jh_monitor_release_name(jh_monitor_release_t action);

/** _read_json(): the object json.loads() reads from the file at path, of at
 * most limit bytes of UTF-8, in tree and root; otherwise tree is NULL.
 * Release tree with jb_json_tree_destroy. @return HAL_OK, or HAL_ENOMEM
 * with tree NULL where Python raises MemoryError instead of returning None:
 * a caller must not take that for a missing or invalid file. */
hal_status_t jh_monitor_read_object(const char *path, size_t limit,
                                    jb_json_tree_t **tree,
                                    jb_json_tree_view_t *root);

#ifdef __cplusplus
}
#endif

#endif
