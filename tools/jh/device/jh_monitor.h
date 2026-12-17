#ifndef JH_MONITOR_H
#define JH_MONITOR_H

/** @file jh_monitor.h
 * The persistent serial monitor of jh monitor without its terminal loop:
 * port selection and waiting, the owners of a busy port, the lock policies,
 * the project's preferred port and the line splitting of serial.readline().
 * It replaces the former Python monitor (vscode/runtime/monitor/core.py);
 * function names and "Python" in the comments refer to that monitor. The host
 * operations come from jh_monitor_host_t. */
#include "jh_monitor_ownership.h"
#include "jh_serial.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** The --mode port classes of classify_port(). */
typedef enum {
  JH_MONITOR_PICO,
  JH_MONITOR_PROBE,
  JH_MONITOR_ESP,
  JH_MONITOR_ANY
} jh_monitor_mode_t;

/** --lock-policy: replace-any behaves as replace-own, as in Python. */
typedef enum {
  JH_MONITOR_WAIT,
  JH_MONITOR_REPLACE_OWN,
  JH_MONITOR_REPLACE_ANY
} jh_monitor_policy_t;

bool jh_monitor_mode_parse(const char *text, jh_monitor_mode_t *mode);
const char *jh_monitor_mode_name(jh_monitor_mode_t mode);
bool jh_monitor_policy_parse(const char *text, jh_monitor_policy_t *policy);
const char *jh_monitor_policy_name(jh_monitor_policy_t policy);

/** time.sleep() of the monitor: wait ms milliseconds, or less when the host
 * reports cancellation. */
void jh_monitor_pause(const jh_monitor_host_t *host, uint32_t ms);

/** classify_port(): "probe" for a Raspberry Pi debug probe, "pico" for
 * another 2e8a device, "esp" for 303a and otherwise "other". */
const char *jh_monitor_port_class(const jh_serial_record_t *record);
/** format_port_info(), "<device>[<class>|<vid:pid>|<description>]",
 * appended to out. */
hal_status_t jh_monitor_port_text(const jh_serial_record_t *record,
                                  jb_string_t *out);

/** The arguments of find_port(). tokens holds jb_string_t texts already
 * normalized by jh_identity_normalize; tokens and expected may be NULL. */
typedef struct {
  jh_monitor_mode_t mode;
  const char *preferred; /**< "" without a preferred port. */
  const jb_vector_t *tokens;
  const jh_serial_expectation_t *expected;
  bool follow_identity;
  /** The preferred setting goes on past a NUL that ends preferred: no port
   * has that name, as Python finds no path with a NUL, so the preferred
   * port is missing even when preferred names one. */
  bool preferred_cut;
} jh_monitor_selection_t;

/** find_port(): port receives the port to open, or "" when there is none,
 * and reason the text Python returns beside it ("preferred:<port>",
 * "verified-identity:<port text>", "identity-ambiguous",
 * "preferred-unverified:<port>", "identity-not-found",
 * "preferred-missing:<port>", a port text or "not-found"). The candidates
 * are listed at most once per call, and only where Python lists them: a
 * preferred port without follow_identity on Linux needs no listing. */
hal_status_t jh_monitor_find_port(const jh_serial_source_t *source,
                                  const jh_monitor_selection_t *selection,
                                  jb_string_t *port, jb_string_t *reason);
/** serial_port_exists() of one port, listing the records it needs. */
hal_status_t jh_monitor_port_exists(const jh_serial_source_t *source,
                                    const char *port, bool *exists);
/** The suffix of the waiting line of wait_for_device(), replacing out:
 * " (<port text>, ...)" for the listed ports, otherwise " (<candidate>, ...)"
 * for serial_fallback_candidates() (Linux the sorted /dev/ttyACM* and
 * /dev/ttyUSB* entries), or "". */
hal_status_t jh_monitor_waiting_ports(const jh_serial_source_t *source,
                                      jb_string_t *out);

/** get_preferred_port(): port when nonempty, otherwise the stripped string
 * uploadPort of <project>/.vscode/jaszczurhal.local.json, otherwise the
 * first stripped nonempty string of jaszczurhal.uploadPort,
 * persistentSerialMonitor.port and serial.port in .vscode/settings.json, or
 * "". project may be NULL. Unreadable files count as empty objects, also
 * where Python would raise on text that is not UTF-8 or a root that is not
 * an object; running out of memory is HAL_ENOMEM. A setting with a NUL
 * stays whole in out, past the C string: see preferred_cut. */
hal_status_t jh_monitor_preferred_port(const char *port, const char *project,
                                       jb_string_t *out);
/** upload_marker(): <project>/.vscode/.jh-upload-in-progress, replacing out.
 */
hal_status_t jh_monitor_upload_marker(const char *project, jb_string_t *out);
/** Check the uploader's PID and start identity. Remove its marker if the
 * process has exited or the PID now belongs to a different process. */
hal_status_t jh_monitor_upload_active(const jh_monitor_host_t *host,
                                      const char *path, bool *active);
/** Remove only the calling uploader's marker, even after cancellation. */
hal_status_t jh_monitor_upload_finish(const char *path);

/** port_owner_pids(): the sorted distinct IDs of the processes that hold
 * port open, replacing pids (uint32_t). On Linux fuser and lsof -b -w -t
 * each get 5 s; a tool that is missing, fails or times out names no owner.
 * Cancellation returns HAL_ECANCELED with pids empty.
 * Unlike Python, a token that is not an ID from 1 through 4294967295 is
 * skipped, and so is the output of a tool that is not UTF-8. */
hal_status_t jh_monitor_owner_pids(const jh_monitor_host_t *host,
                                   const char *port, jb_vector_t *pids);
/** format_port_owners(): one "  PID <pid>: <command line or ?>" line for
 * each owner but this process, with " [JaszczurHAL monitor marker]" for the
 * verified monitor of project and port, each line ending in "\n", replacing
 * out. Windows without such a line names the missing marker instead. */
hal_status_t jh_monitor_owner_lines(const jh_monitor_host_t *host,
                                    const char *project, const char *port,
                                    jb_string_t *out);
/** apply_lock_policy(): free is true when nothing else holds port. A busy
 * port with policy wait, or with an owner other than the verified monitor
 * of project and port, leaves free false and report the text Python prints.
 * Otherwise that monitor gets a release request for a replacing monitor,
 * 2 s to let the port go and, when it is still the same process, a
 * termination and 1 s more. Waits end early on cancellation, with free
 * false. report is cleared first. */
hal_status_t jh_monitor_lock_policy(const jh_monitor_host_t *host,
                                    const char *project, const char *port,
                                    jh_monitor_policy_t policy,
                                    jb_string_t *report, bool *free);
/** Ask only this project's verified monitor to pause for an upload. A
 * nonempty marker belongs to this request. Remove it on every exit, even
 * after cancellation or failure, so the monitor can reconnect. */
hal_status_t jh_monitor_release_upload(const jh_monitor_host_t *host,
                                       const char *project, const char *port,
                                       jb_string_t *marker, jb_string_t *report,
                                       bool *free);

/** Read up to size bytes within timeout_ms, as jb_serial_read: HAL_OK with a
 * positive count, HAL_ETIMEOUT or HAL_EAGAIN without data, another status for
 * a failed port. */
typedef hal_status_t (*jh_monitor_read_fn)(void *context, void *data,
                                           size_t size, uint32_t timeout_ms,
                                           size_t *count);

/** Bytes of the port read ahead of the current line. */
typedef struct {
  jh_monitor_read_fn read;
  void *context;
  unsigned char buffer[256];
  size_t start, end;
} jh_monitor_reader_t;

void jh_monitor_reader_init(jh_monitor_reader_t *reader,
                            jh_monitor_read_fn read, void *context);
/** A line reaching this many bytes ends there, which Python has no limit
 * for. */
#define JH_MONITOR_LINE_MAX (1024u * 1024u)

/** serial.readline() of a port opened with a 0.5 s timeout, in steps:
 * appends to raw the bytes through the first line feed, or those that came
 * until a read waited 0.5 s in vain, and sets complete. Before a read, a
 * step also ends when 0.5 s passed since it began or host is canceled, with
 * complete false and the line so far kept in raw: the monitor checks its
 * release requests between steps, which Python does only between lines,
 * and clears raw after a complete line. A failed read returns its status
 * and drops the partial line, as pyserial raises. */
hal_status_t jh_monitor_readline(jh_monitor_reader_t *reader,
                                 const jh_monitor_host_t *host,
                                 jb_string_t *raw, bool *complete);
/** The printed text of one raw line: \r\n and \r as \n, decoded as UTF-8
 * with replacement and stripped of trailing line feeds, replacing out. The
 * monitor prints nonempty text with a line feed. */
hal_status_t jh_monitor_line_text(jb_json_span_t raw, jb_string_t *out);

#ifdef __cplusplus
}
#endif

#endif
