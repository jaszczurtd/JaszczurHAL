#ifndef JH_VERIFY_H
#define JH_VERIFY_H
/** @file jh_verify.h
 * Host verifiers of the tests/hardware fixtures, run by jh fixture verify.
 * Each fixture names the options it accepts and checks what its firmware
 * reports over the session. C11. */
#include "jh_ble_link.h"
#include "jh_verify_match.h"
#include "jh_verify_session.h"
#include <jb/json.h>
#include <jb/vector.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Options a fixture can accept, as bits of jh_verify_fixture_t. */
typedef enum {
  JH_VERIFY_OPT_PORT = 1u << 0,
  JH_VERIFY_OPT_TARGET = 1u << 1,
  JH_VERIFY_OPT_TIMEOUT = 1u << 2,
  JH_VERIFY_OPT_BOARD = 1u << 3,
  JH_VERIFY_OPT_RUNTIME = 1u << 4,
  JH_VERIFY_OPT_RECORDS = 1u << 5,
  JH_VERIFY_OPT_ROOT = 1u << 6,
  JH_VERIFY_OPT_ASSEMBLY = 1u << 7,
  JH_VERIFY_OPT_REQUIRE_BUS = 1u << 8,
  /** A fixture that accepts --report takes it or --port, not both. */
  JH_VERIFY_OPT_REPORT = 1u << 9,
  JH_VERIFY_OPT_SIZE = 1u << 10,
  JH_VERIFY_OPT_PAUSE = 1u << 11,
  JH_VERIFY_OPT_DTR_STUCK = 1u << 12,
  JH_VERIFY_OPT_IDENTITY = 1u << 13,
  JH_VERIFY_OPT_SERIAL = 1u << 14,
  JH_VERIFY_OPT_SKIP_RESET = 1u << 15,
  JH_VERIFY_OPT_INITIATOR_PORT = 1u << 16,
  JH_VERIFY_OPT_RESPONDER_PORT = 1u << 17,
  JH_VERIFY_OPT_INITIATOR_LOG = 1u << 18,
  JH_VERIFY_OPT_RESPONDER_LOG = 1u << 19,
  JH_VERIFY_OPT_DURATION = 1u << 20,
  JH_VERIFY_OPT_MINIMUM = 1u << 21,
  JH_VERIFY_OPT_RESUME_STABILITY = 1u << 22,
  /** The values of a passing run also go to a JSON file. */
  JH_VERIFY_OPT_OUTPUT = 1u << 23,
  /** The options of an update of an RP board: --host, --ota-port,
   * --password-env, --artifact-dir, --status-only, --coexistence,
   * --expected-gspi-hz and --expected-gspi-program. */
  JH_VERIFY_OPT_RP_OTA = 1u << 24,
  /** --image-a and --image-b, the ESP-IDF builds of an OTA fixture. */
  JH_VERIFY_OPT_IMAGES = 1u << 25,
  /** --soak-seconds, of a fixture whose host side serves the device. */
  JH_VERIFY_OPT_SOAK = 1u << 26,
  /** --address, --name and --reconnects of a fixture with run_link. */
  JH_VERIFY_OPT_BLE = 1u << 27,
  /** --burst, --stream-seconds, --stream-rate, --saturation-frames and
   * --saturation-hold-ms, the load of the Stream fixture. */
  JH_VERIFY_OPT_BLE_LOAD = 1u << 28
} jh_verify_option_t;

/** The options of a fixture with run_pair: both ports or both logs. */
#define JH_VERIFY_OPT_PAIR                                                     \
  (JH_VERIFY_OPT_INITIATOR_PORT | JH_VERIFY_OPT_RESPONDER_PORT |               \
   JH_VERIFY_OPT_INITIATOR_LOG | JH_VERIFY_OPT_RESPONDER_LOG |                 \
   JH_VERIFY_OPT_DURATION | JH_VERIFY_OPT_MINIMUM)

/** The devices of a fixture that needs two of them. */
typedef enum {
  JH_VERIFY_INITIATOR,
  JH_VERIFY_RESPONDER,
  JH_VERIFY_ROLES /**< The number of roles. */
} jh_verify_role_t;

/** Most pins one fixture reads from its device_tree.json. */
#define JH_VERIFY_PIN_LIMIT 4u
/** Most numbers one fixture reads from the descriptors of its assembly. */
#define JH_VERIFY_FACT_LIMIT 4u
/** Largest --size: the payload is held in memory. */
#define JH_VERIFY_SIZE_MAX 268435456u
/** Largest --saturation-frames. */
#define JH_VERIFY_BLE_FRAMES_MAX 1024u

/** A connected signal of a device-tree node, as "<node>.<signal>". */
typedef struct {
  const char *node, *signal;
} jh_verify_pin_t;

/** An integer, or a string of 0x and hexadecimal digits, of the target or
 * board descriptor of the assembly or of jh_verify_fixture_t.reference, under
 * the members keys, a NULL-terminated path from the root object. */
typedef struct {
  /** The board descriptor; otherwise the target's. Unused with reference. */
  bool board;
  const char *keys[3];
} jh_verify_fact_t;

typedef struct jh_verify_ota_options jh_verify_ota_options_t;
typedef struct jh_verify_network_options jh_verify_network_options_t;

/** Option values of one run. Absent strings are NULL. */
typedef struct {
  const char *port;
  const char *report; /**< --report: a capture to check instead of a port. */
  bool require_bus;
  const char *target;
  const char *assembly;
  uint32_t timeout_ms; /**< The fixture default unless set. */
  const char *board;
  const char *runtime;
  uint32_t records; /**< The fixture default unless set. */
  /** HAL pin numbers of jh_verify_fixture_t.pins in the --assembly of the
   * fixture's device_tree.json, in the same order. */
  int64_t pins[JH_VERIFY_PIN_LIMIT];
  /** The target and board ids of --assembly and the integers of
   * jh_verify_fixture_t.facts, in the same order, for a fixture with facts.
   * The ids are not NUL-terminated. */
  jb_json_span_t assembly_target, assembly_board;
  int64_t facts[JH_VERIFY_FACT_LIMIT];
  uint32_t size;         /**< --size: bytes of the long echo. */
  uint32_t pause_ms;     /**< --pause-ms: the host writes only, then reads. */
  uint32_t dtr_stuck_ms; /**< --dtr-stuck-ms; 0 skips the check. */
  bool identity;         /**< --identity. */
  bool skip_reset;       /**< --skip-reset. */
  const char *serial;    /**< --serial: the serial number to expect. */
  /** The USB serial number of --port in the port list, or "" when the list
   * has none, for a fixture with usb_serial. */
  const char *usb_serial;
  /** The --initiator-* and --responder-* values of a fixture with run_pair,
   * by jh_verify_role_t: both ports or both logs, the others NULL. */
  const char *ports[JH_VERIFY_ROLES], *logs[JH_VERIFY_ROLES];
  uint32_t duration_ms;  /**< --duration-ms: how long both ports are read. */
  uint32_t minimum;      /**< --minimum: complete exchanges a pass needs. */
  bool resume_stability; /**< --resume-stability. */
  /** What a fixture with secrets reads, jh_verify_ota.h; NULL otherwise. */
  const jh_verify_ota_options_t *ota;
  /** What the network fixture reads, jh_verify_network.h; NULL otherwise. */
  const jh_verify_network_options_t *network;
  /** What a fixture with run_link reads, jh_ble_link.h; NULL otherwise. */
  const struct jh_verify_ble_options *ble;
  /** NULL, or shows text, without a line end, to the person at the device: what
   * to do next and how a long run goes. */
  void (*prompt)(const char *text);
} jh_verify_options_t;

typedef enum {
  JH_VERIFY_PASS,
  JH_VERIFY_FAIL /**< The report differs from the expected one. */
} jh_verify_outcome_t;

/** One reported value: a number, a flag when is_flag or text when is_text. */
typedef struct {
  const char *name; /**< Static. */
  /** Static name of the object in values the value belongs to, or NULL at
   * the top level. "a.b" is the object b in the object a. */
  const char *group;
  bool is_flag; /**< number is 0 or 1, for false or true. */
  bool is_text;
  /** A list of texts: text holds them joined by line feeds. */
  bool is_lines;
  /** With is_lines: the texts are decimal integers. */
  bool is_integers;
  int64_t number;
  jb_string_t text; /**< Valid UTF-8. */
} jh_verify_field_t;

/** What the devices of a pair printed: the ports while they run, or two
 * captured logs. */
typedef struct {
  /** JH_VERIFY_ROLES open sessions by role, or NULL for the captures. */
  jh_verify_session_t *sessions;
  jb_json_span_t captures[JH_VERIFY_ROLES];
  /** NULL, or called with each line of a port as it arrives, so a run of a
   * minute shows its progress. role is "initiator" or "responder". */
  void (*echo)(const char *role, jb_json_span_t line);
} jh_verify_pair_t;

/** Verdict, its reason and the values the fixture reports. */
typedef struct {
  jh_verify_outcome_t outcome;
  /** Why the report failed, or why no verdict was reached. Empty otherwise. */
  jb_string_t message;
  jb_vector_t fields; /**< jh_verify_field_t, in report order. */
  const char *group;  /**< The group of the values added next. */
} jh_verify_result_t;

typedef struct {
  /** The fixture directory below tests/hardware, with the procedure added
   * when the directory has more than one. */
  const char *name;
  uint32_t accepted, required; /**< jh_verify_option_t bits. */
  /** NULL-terminated choices of --target, --board and --runtime; NULL for
   * an option the fixture does not accept. */
  const char *const *targets, *const *boards, *const *runtimes;
  uint32_t timeout_ms; /**< Default --timeout-ms. */
  uint32_t records;    /**< Default --records. */
  /** Defaults of --size, --pause-ms and --dtr-stuck-ms. */
  uint32_t size, pause_ms, dtr_stuck_ms;
  /** jh fixture verify finds the USB serial number of --port. */
  bool usb_serial;
  uint32_t baud;
  /** Keep DTR and RTS low, as an ESP32-S3 on its USB Serial/JTAG port
   * needs to run on without a reset; otherwise both are raised. */
  bool keep_lines_low;
  /** The port may be away, as after an upload or a restart of the device:
   * jh fixture verify waits for it until the timeout, and the fixture opens
   * it again after a failed read. */
  bool wait_for_port;
  /** NULL, or at most JH_VERIFY_PIN_LIMIT pins ended by {NULL, NULL} that
   * jh fixture verify reads from <--root>/tests/hardware/<name>/
   * device_tree.json, resolved for --assembly, before the port opens. */
  const jh_verify_pin_t *pins;
  /** NULL, or at most JH_VERIFY_FACT_LIMIT facts ended by one without keys,
   * read like pins from the descriptors of the target and board of
   * --assembly, or from reference. */
  const jh_verify_fact_t *facts;
  /** NULL, or the JSON file below --root that holds the facts. */
  const char *reference;
  /** NULL, or the header in the fixture directory with the OTA password:
   * jh fixture verify reads it and the images into options->ota. */
  const char *secrets;
  /** NULL, or a check of options that depend on each other, run before the
   * port opens: HAL_EINVAL with the reason in message. */
  hal_status_t (*check)(const jh_verify_options_t *options,
                        jb_string_t *message);
  /** Check the firmware over an open session. HAL_OK with the verdict in
   * result. Without a verdict: HAL_ETIMEOUT or HAL_EOVERFLOW when the report
   * does not arrive, with the reason in result->message, or the status of a
   * failed port or allocation. */
  hal_status_t (*run)(jh_verify_session_t *session,
                      const jh_verify_options_t *options,
                      jh_verify_result_t *result);
  /** NULL, or the check of capture, the bytes of the --report file, as run
   * checks the port. HAL_ENOENT when the capture holds no report. */
  hal_status_t (*replay)(jb_json_span_t capture,
                         const jh_verify_options_t *options,
                         jh_verify_result_t *result);
  /** Defaults of --duration-ms and --minimum. */
  uint32_t duration_ms, minimum;
  /** NULL, or the check of a fixture with two devices, in place of run and
   * replay. Statuses as for run, and HAL_ENOENT when both captures hold no
   * report. */
  hal_status_t (*run_pair)(const jh_verify_pair_t *pair,
                           const jh_verify_options_t *options,
                           jh_verify_result_t *result);
  /** NULL, or the directory below --root with the device_tree.json of the
   * firmware, for one that is not tests/hardware/<name>. */
  const char *project;
  /** The defaults of --name, --reconnects and the load options. */
  struct jh_verify_ble_options ble;
  /** NULL, or the check of a fixture the host reaches as a BLE central, in
   * place of run. Statuses as for run. */
  hal_status_t (*run_link)(const jh_ble_link_t *link,
                           const jh_verify_options_t *options,
                           jh_verify_result_t *result);
} jh_verify_fixture_t;

/** The verifier of fixture name, or NULL. */
const jh_verify_fixture_t *jh_verify_find(const char *name);
/** The verifier at index, or NULL past the last. */
const jh_verify_fixture_t *jh_verify_at(size_t index);

hal_status_t jh_verify_result_init(jh_verify_result_t *result);
void jh_verify_result_destroy(jh_verify_result_t *result);
hal_status_t jh_verify_add_number(jh_verify_result_t *result, const char *name,
                                  int64_t value);
hal_status_t jh_verify_add_flag(jh_verify_result_t *result, const char *name,
                                bool value);
/** Add value, decoded as bytes.decode("utf-8", errors="replace"). */
hal_status_t jh_verify_add_text(jh_verify_result_t *result, const char *name,
                                jb_json_span_t value);
/** Add the jb_string_t elements of lines, valid UTF-8 without line feeds, as
 * one list of texts. */
hal_status_t jh_verify_add_lines(jh_verify_result_t *result, const char *name,
                                 const jb_vector_t *lines);
/** Add count integers as one list. */
hal_status_t jh_verify_add_integers(jh_verify_result_t *result,
                                    const char *name, const int64_t *values,
                                    size_t count);
/** Start the object name (static) in values with count numbers of names and
 * values. Values added later belong to it until the next group, so a fixture
 * adds its top-level values first, and the groups of one object together. */
hal_status_t jh_verify_add_group(jh_verify_result_t *result, const char *name,
                                 const char *const *names,
                                 const int64_t *values, size_t count);
/** Mark the report failed and append text to the message. */
hal_status_t jh_verify_fail(jh_verify_result_t *result, const char *text);
/** Mark the report failed and start one more problem in the message, after
 * "; " when one came before; the caller appends its text. */
void jh_verify_problem(jh_verify_result_t *result, hal_status_t *status);
/** jh_verify_problem for each text of list, after prefix. */
void jh_verify_problems(jh_verify_result_t *result, hal_status_t *status,
                        const char *prefix, const jb_vector_t *list);
/** End a run without a verdict: text replaces result->message and status,
 * such as HAL_ETIMEOUT, is returned; the status of a failed allocation
 * instead. */
hal_status_t jh_verify_stop(jh_verify_result_t *result, hal_status_t status,
                            const char *text);
/** jh_verify_fail with text followed by bytes as a Python bytes literal, as
 * in "invalid response: b'...'". */
hal_status_t jh_verify_fail_bytes(jh_verify_result_t *result, const char *text,
                                  jb_json_span_t bytes);

/** Read one line of at most JH_VERIFY_LINE_LIMIT bytes, timeout_ms from now.
 * HAL_ETIMEOUT or HAL_EOVERFLOW, with the reason in result->message, when no
 * complete line arrives; another status for a failed port or allocation. */
hal_status_t jh_verify_expect_line(jh_verify_session_t *session,
                                   uint32_t timeout_ms, jb_string_t *line,
                                   jh_verify_result_t *result);

/** The line of text that starts at *at, without its line feed; *at moves
 * past it. *at must be below text.length. */
jb_json_span_t jh_verify_next_line(jb_json_span_t text, size_t *at);

/** Whether text holds needle; *at, when at is not NULL, receives where it
 * starts first. */
bool jh_verify_search(jb_json_span_t text, const char *needle, size_t *at);

/** line without its line feed and the carriage returns at both of its ends,
 * as raw.strip(b"\r") of a line split at b"\n". */
jb_json_span_t jh_verify_trim(const jb_string_t *line);

/** The last lines of a device, decoded as UTF-8 with errors="replace",
 * oldest first. */
typedef struct {
  jb_vector_t lines; /**< jb_string_t. */
  size_t limit;
} jh_verify_recent_t;

/** Keep at most limit lines; limit is positive. */
hal_status_t jh_verify_recent_init(jh_verify_recent_t *recent, size_t limit);
void jh_verify_recent_destroy(jh_verify_recent_t *recent);
/** Keep line, dropping the oldest one past the limit. */
hal_status_t jh_verify_recent_add(jh_verify_recent_t *recent,
                                  jb_json_span_t line);
/** Append the last count lines, at most all of them, as a Python list of
 * str: "['a', 'b']". */
void jh_verify_recent_put(jb_string_t *out, hal_status_t *status,
                          const jh_verify_recent_t *recent, size_t count);

/** How jh_verify_watch handles the lines of a device that reports on its
 * own. */
typedef struct {
  /** Called with each complete line; *done ends the watch with HAL_OK, and
   * a status other than HAL_OK ends it with that status. */
  hal_status_t (*take)(void *context, const jb_string_t *line, bool *done);
  void *context; /**< Of take. */
  /** NULL, or called as for jh_verify_read_line_busy while waiting. */
  jh_verify_idle_t idle;
  void *idle_context;
  /** A failed read or idle call opens the port again (jh_verify_reopen). */
  bool reopen;
} jh_verify_watch_t;

/** Read lines into line until watch->take ends the watch, or HAL_ETIMEOUT
 * when timeout_ms passed since started_ms. A line of JH_VERIFY_LINE_LIMIT
 * bytes without a line feed is no report and is skipped; the rest of it
 * comes as the next line. Another status comes from the port or from
 * watch. */
hal_status_t jh_verify_watch(jh_verify_session_t *session, uint32_t started_ms,
                             uint32_t timeout_ms,
                             const jh_verify_watch_t *watch, jb_string_t *line);

/** The fields of a report of key=value tokens. */
typedef struct {
  const char *prefix;       /**< Starts the tokens, anywhere in the line. */
  const char *const *names; /**< The fields a complete report has. */
  size_t count;
  uint64_t integers; /**< Bit i: names[i] holds an integer. */
  bool empty_values; /**< A text may be empty, as in "version= next=1". */
} jh_verify_keys_t;

/** One field of a key=value report, in the order of its first token. */
typedef struct {
  jb_json_span_t key, value; /**< Into the decoded line. */
  size_t index;              /**< Into names, or count for another key. */
  int64_t number;            /**< The value of an integer field. */
} jh_verify_item_t;

/** A parsed key=value report. */
typedef struct {
  jb_string_t text;  /**< The decoded line. */
  jb_vector_t items; /**< jh_verify_item_t. */
} jh_verify_keyed_t;

/** int() of Python for ASCII text, base 10, saturated to int64_t: false
 * where int() raises ValueError. */
bool jh_verify_int(jb_json_span_t text, int64_t *out);

hal_status_t jh_verify_keyed_init(jh_verify_keyed_t *report);
void jh_verify_keyed_destroy(jh_verify_keyed_t *report);
/** parse_report of the ESP32-S3 Python verifiers: line decoded as UTF-8 with
 * errors="replace" and stripped, the text after the first keys->prefix split
 * at str.isspace() whitespace into key=value tokens; a later token of a key
 * replaces its value. matched is false for a line without the prefix, a
 * token without a key or, unless keys->empty_values, a value, or the value of
 * an integer field that int() rejects; an integer beyond int64_t saturates. */
hal_status_t jh_verify_keyed_parse(const jh_verify_keys_t *keys,
                                   jb_json_span_t line,
                                   jh_verify_keyed_t *report, bool *matched);
/** Whether report has every field of keys and no other. */
bool jh_verify_keyed_complete(const jh_verify_keys_t *keys,
                              const jh_verify_keyed_t *report);
/** Whether report has the first count fields of its keys. */
bool jh_verify_keyed_holds(const jh_verify_keyed_t *report, size_t count);
/** The value of names[index] of a complete report: its integer, or the
 * span of its text in *text when text is not NULL. */
int64_t jh_verify_keyed_value(const jh_verify_keyed_t *report, size_t index,
                              jb_json_span_t *text);
/** Append the report as a Python dict, "{'sequence': 7, 'status': 'PASS'}",
 * in the order of its items. */
void jh_verify_keyed_put(jb_string_t *out, hal_status_t *status,
                         const jh_verify_keys_t *keys,
                         const jh_verify_keyed_t *report);
/** Append sorted(report), the keys of its items in code point order, as a
 * Python list of str. */
void jh_verify_keyed_put_keys(jb_string_t *out, hal_status_t *status,
                              const jh_verify_keyed_t *report);
/** Append the sorted names of keys as a Python list of str. */
void jh_verify_keyed_put_names(jb_string_t *out, hal_status_t *status,
                               const jh_verify_keys_t *keys);
/** Fail result with text followed by jh_verify_keyed_put of report. */
hal_status_t jh_verify_keyed_fail(jh_verify_result_t *result, const char *text,
                                  const jh_verify_keys_t *keys,
                                  const jh_verify_keyed_t *report);
/** Add the fields of a complete report as values, in the order of keys. */
hal_status_t jh_verify_keyed_add(jh_verify_result_t *result,
                                 const jh_verify_keys_t *keys,
                                 const jh_verify_keyed_t *report);
/** Whether the text of names[index] in report is wanted. */
bool jh_verify_keyed_text_is(const jh_verify_keyed_t *report, size_t index,
                             jb_json_span_t wanted);

/** What jh_verify_keyed_wait waits for. */
typedef struct {
  const jh_verify_keys_t *keys;
  bool (*accept)(const jh_verify_keyed_t *report); /**< Ends the wait. */
  jh_verify_idle_t idle; /**< NULL, or called while waiting. */
  void *context;         /**< Of idle. */
} jh_verify_keyed_wait_t;

/** Read reports of wait->keys until wait->accept takes one, reopening the
 * port after a failed read, for timeout_ms from now. HAL_OK with the
 * accepted report in last and *accepted set, or with the last report in last
 * when the deadline passed after one came. HAL_ETIMEOUT, with
 * "no <prefix> report" in result->message, when none came. */
hal_status_t jh_verify_keyed_wait(jh_verify_session_t *session,
                                  uint32_t timeout_ms,
                                  const jh_verify_keyed_wait_t *wait,
                                  jh_verify_keyed_t *last, bool *accepted,
                                  jh_verify_result_t *result);

/** Whether a step left status HAL_OK and the report passing, so the next
 * step of the verifier runs. */
bool jh_verify_passing(hal_status_t status, const jh_verify_result_t *result);

/** jh_verify_discard_input with the reason of a HAL_EOVERFLOW in
 * result->message. */
hal_status_t jh_verify_drop_stale(jh_verify_session_t *session,
                                  jh_verify_result_t *result);

/** Drop pending input, so the next line read answers request, then write
 * request. HAL_EOVERFLOW, with the reason in result->message, when the device
 * does not stop sending. */
hal_status_t jh_verify_send(jh_verify_session_t *session, const char *request,
                            jh_verify_result_t *result);

/** jh_verify_send, then jh_verify_expect_line for the answer. */
hal_status_t jh_verify_command(jh_verify_session_t *session,
                               const char *request, uint32_t timeout_ms,
                               jb_string_t *line, jh_verify_result_t *result);

/** jh_verify_match_report of line. A line that does not match fails result
 * with invalid followed by the line as a Python bytes literal. */
hal_status_t jh_verify_parse(const jh_verify_report_t *report,
                             const jb_string_t *line, const char *invalid,
                             jb_json_span_t *groups, int64_t *values,
                             jh_verify_result_t *result);

/** Append count names and values as the entries of a Python dict of ints,
 * "'a': 1, 'b': 2", without braces. */
void jh_verify_put_items(jb_string_t *out, hal_status_t *status,
                         const char *const *names, const int64_t *values,
                         size_t count);

/** Append count names and texts as the entries of a Python dict of str,
 * "'a': 'x', 'b': 'y'", each text as repr() gives it, without braces. */
void jh_verify_put_text_items(jb_string_t *out, hal_status_t *status,
                              const char *const *names,
                              const jb_json_span_t *texts, size_t count);

/** Fail result with text followed by count names and values as a Python dict
 * of ints, as in "EEPROM operation failed: {'eeprom': 0, ...}". */
hal_status_t jh_verify_fail_dict(jh_verify_result_t *result, const char *text,
                                 const char *const *names,
                                 const int64_t *values, size_t count);

/** Fail result with "<what>: expected {...}, got {...}", both values as
 * Python dicts keyed by names. */
hal_status_t jh_verify_fail_mismatch(jh_verify_result_t *result,
                                     const char *what, const char *const *names,
                                     const int64_t *expected,
                                     const int64_t *got, size_t count);

/** Fill data with the payload of the USB CDC fixtures: byte i is
 * (i * 73 + salt * 29) & 0xFF. */
void jh_verify_pattern(unsigned char *data, size_t size, unsigned salt);

/** One echo exchange: the payload and what came back. */
typedef struct {
  /** The bytes to write, or NULL when the device sends on its own. */
  const unsigned char *payload;
  /** The bytes that must come back, or NULL for the payload itself. */
  const unsigned char *expected;
  size_t size;
  /** The host only writes for this long, so the device fills its buffers
   * and the writes stall, then it reads as well. */
  uint32_t pause_ms;
  /** The whole echo must be back this long after the pause. */
  uint32_t timeout_ms;
  /** Writing stops this long after the start, 0 for no limit: what is not
   * written by then never comes back (JH_VERIFY_WRITE_LIMIT_MS). */
  uint32_t write_ms;
  size_t received; /**< Bytes that came back. */
  size_t mismatch; /**< The first byte that differs from expected, or size. */
  uint32_t elapsed_ms;
} jh_verify_echo_t;

/** The time the USB CDC fixtures give the host to write a whole payload. */
#define JH_VERIFY_WRITE_LIMIT_MS 10000u

/** Write echo->payload while reading its echo in turn, in chunks with short
 * timeouts, so a device that stops reading while its own writes stall
 * cannot block the host. Bytes the session read ahead count as the first
 * echoed bytes. The whole payload is written even when the expected bytes,
 * which the device sends on its own, came back first. HAL_OK when every
 * byte came back, even changed;
 * HAL_ETIMEOUT when not, with the count in echo->received; another status
 * from the port. */
hal_status_t jh_verify_echo(jh_verify_session_t *session,
                            jh_verify_echo_t *echo);

/** Fill payload, a vector this initializes, with echo->size bytes of
 * jh_verify_pattern and point echo->payload at them. */
hal_status_t jh_verify_payload(jb_vector_t *payload, jh_verify_echo_t *echo,
                               unsigned salt);

/** The outcome of jh_verify_echo as the Python verifiers gave it:
 * HAL_ETIMEOUT with "received <n> of <size> expected bytes" in
 * result->message, a failed report with "echo mismatch at byte <i>" for a
 * changed byte, otherwise status. */
hal_status_t jh_verify_echo_failure(hal_status_t status,
                                    const jh_verify_echo_t *echo,
                                    jh_verify_result_t *result);

/** Drop pending input, then jh_verify_echo and jh_verify_echo_failure. */
hal_status_t jh_verify_exchange(jh_verify_session_t *session,
                                jh_verify_echo_t *echo,
                                jh_verify_result_t *result);

/** Add the bytes, elapsed_ms and bytes_per_second of an exchange and the
 * SHA-256 of its payload as sha256. */
hal_status_t jh_verify_add_echo(jh_verify_result_t *result,
                                const jh_verify_echo_t *echo);

/** "initiator" or "responder". */
const char *jh_verify_role_name(jh_verify_role_t role);

/** Called with each line of a device: decoded as UTF-8 with
 * errors="replace", stripped and not empty. line is borrowed. */
typedef hal_status_t (*jh_verify_pair_take_t)(void *context,
                                              jh_verify_role_t role,
                                              jb_json_span_t line);

/** Give every line of pair to take: those both ports send for duration_ms,
 * read in turn after their stale input was dropped, or those of the
 * captures, the initiator first. LF, CRLF or CR ends a line. What the ports
 * hold when the time ends counts. So does a line that a port began by then, as
 * far as it comes within 100 ms, and the last line of a capture without an
 * end. HAL_OK, or with the reason in result->message the status of a failed
 * port or HAL_EOVERFLOW for JH_VERIFY_LINE_LIMIT bytes without a line end, or
 * the status of take. */
hal_status_t jh_verify_pair_watch(const jh_verify_pair_t *pair,
                                  uint32_t duration_ms,
                                  jh_verify_pair_take_t take, void *context,
                                  jh_verify_result_t *result);

/** End a run in which neither device reported anything: HAL_ETIMEOUT for
 * ports, HAL_ENOENT for captures, with "no <what> from either device" in
 * result->message. */
hal_status_t jh_verify_pair_silent(const jh_verify_pair_t *pair,
                                   const char *what,
                                   jh_verify_result_t *result);

/** Keep "<role> <what> out of range: <name><digits>" once in problems, a list
 * of texts: a line of role holds a number that the firmware cannot print, so
 * it is damaged. */
void jh_verify_out_of_range(jb_vector_t *problems, hal_status_t *status,
                            jh_verify_role_t role, const char *what,
                            const char *name, jb_json_span_t digits);

/** Compare two int64_t keys of a jb_map_t. */
int jh_verify_compare_int64(const void *left, const void *right, void *context);

extern const jh_verify_fixture_t jh_verify_bluetooth_gamepad;
extern const jh_verify_fixture_t jh_verify_bluetooth_stream;
extern const jh_verify_fixture_t jh_verify_bluetooth_stream_commands;
extern const jh_verify_fixture_t jh_verify_esp32s3_adc_scan;
extern const jh_verify_fixture_t jh_verify_esp32s3_phase1;
extern const jh_verify_fixture_t jh_verify_esp32s3_phase2;
extern const jh_verify_fixture_t jh_verify_esp32s3_ota;
extern const jh_verify_fixture_t jh_verify_esp32s3_network;
extern const jh_verify_fixture_t jh_verify_freertos_smp;
extern const jh_verify_fixture_t jh_verify_flash_transaction;
extern const jh_verify_fixture_t jh_verify_gpio_irq_context;
extern const jh_verify_fixture_t jh_verify_kv_power_loss;
extern const jh_verify_fixture_t jh_verify_lora_sx1262_commands;
extern const jh_verify_fixture_t jh_verify_lora_sx1262_pair;
extern const jh_verify_fixture_t jh_verify_rp_ota;
extern const jh_verify_fixture_t jh_verify_storage;
extern const jh_verify_fixture_t jh_verify_stm32_fdcan_canhat;
extern const jh_verify_fixture_t jh_verify_stm32_storage_scan;
extern const jh_verify_fixture_t jh_verify_stm32_uart;
extern const jh_verify_fixture_t jh_verify_usb_cdc_echo;
extern const jh_verify_fixture_t jh_verify_usb_multicore;

#ifdef __cplusplus
}
#endif

#endif
