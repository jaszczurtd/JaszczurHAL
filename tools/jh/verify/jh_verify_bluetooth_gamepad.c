/* tests/hardware/bluetooth_gamepad: the Classic HID probe on a Pico 2 W and an
 * 8BitDo Zero 2. The firmware reports a snapshot every second; the person at
 * the device pairs the pad, presses its controls, switches it off and on and
 * keeps it connected for 30 minutes. */
#include "jh_failure.h"
#include "jh_json_check.h"
#include "jh_json_file.h"
#include "jh_python_repr.h"
#include "jh_verify.h"
#include <stdio.h>
#include <string.h>

#define CAPTURE "zero2_android_dinput.json"
#define SNAPSHOT_PREFIX "JHBT5-SNAPSHOT "
#define ACK_PREFIX "JHBT5-ACK "
/* The longest silence of a device that reports every second. */
#define SNAPSHOT_MS 3000u
#define ACK_MS 5000u
#define ALL_CONTROLS 0x0FFF
#define RECONNECT_CYCLES 5
#define RECONNECT_SETTLE_MS 3000
#define STABILITY_MS (30 * 60 * 1000)
#define STABILITY_LIMIT_MS (STABILITY_MS + 60000u)
#define PROGRESS_MS 60000u

/* The numbers of a snapshot: enumerator, the object that holds it, name and
 * the range of the type the firmware prints. The rows of a group of the
 * report stand together. */
#define FLAG 0, 1
#define U8 0, UINT8_MAX
#define U16 0, UINT16_MAX
#define U32 0, UINT32_MAX
#define STATUS INT32_MIN, INT32_MAX
#define NUMBERS(X)                                                             \
  X(PHASE, NULL, "phase", U8)                                                  \
  X(STARTED, NULL, "started", FLAG)                                            \
  X(CONTROLLER_READY, NULL, "controllerReady", FLAG)                           \
  X(PROFILE_READY, NULL, "profileReady", FLAG)                                 \
  X(DISCOVERY_OPEN, NULL, "discoveryOpen", FLAG)                               \
  X(PAIRING_PENDING, NULL, "pairingPending", FLAG)                             \
  X(KNOWN_DEVICE, NULL, "knownDevice", FLAG)                                   \
  X(CONNECTED, NULL, "connected", FLAG)                                        \
  X(DESCRIPTOR_AVAILABLE, NULL, "descriptorAvailable", FLAG)                   \
  X(DESCRIPTOR_MATCHES, NULL, "descriptorMatchesCapture", FLAG)                \
  X(ACTIVE_CONTROLS, NULL, "activeControlsMask", U16)                          \
  X(LAST_BTSTACK_STATUS, NULL, "lastBtstackStatus", U8)                        \
  X(LAST_STATUS, NULL, "lastStatus", STATUS)                                   \
  X(TRANSPORT_STATUS, NULL, "transportStatus", STATUS)                         \
  X(CONNECTED_MS, NULL, "connectedMs", U32)                                    \
  X(DESCRIPTOR_LENGTH, NULL, "descriptorLength", U16)                          \
  X(DESCRIPTOR_LENGTH_HIGH, NULL, "descriptorLengthHighWater", U16)            \
  X(REPORT_LENGTH_HIGH, NULL, "reportLengthHighWater", U16)                    \
  X(DESCRIPTOR_HASH, NULL, "descriptorHash", U32)                              \
  X(SEEN_CONTROLS, NULL, "seenControlsMask", U16)                              \
  X(PAIRING_METHOD, NULL, "pairingMethod", U8)                                 \
  X(PROTOCOL, NULL, "protocol", U8)                                            \
  X(ACCEPTED_INCOMING, NULL, "acceptedIncomingConnections", U32)               \
  X(AUTHENTICATION_FAILURES, NULL, "authenticationFailures", U32)              \
  X(AUTHENTICATION_SUCCESSES, NULL, "authenticationSuccesses", U32)            \
  X(CONNECTION_FAILURES, NULL, "connectionFailures", U32)                      \
  X(CONNECTIONS, NULL, "connections", U32)                                     \
  X(DISCONNECTIONS, NULL, "disconnections", U32)                               \
  X(HID_EVENTS, NULL, "hidEvents", U32)                                        \
  X(IDENTITY_REJECTIONS, NULL, "identityRejections", U32)                      \
  X(INQUIRY_CYCLES, NULL, "inquiryCycles", U32)                                \
  X(INQUIRY_RESULTS, NULL, "inquiryResults", U32)                              \
  X(INVALID_REPORTS, NULL, "invalidReports", U32)                              \
  X(LINK_KEYS_STORED, NULL, "linkKeysStored", U32)                             \
  X(PAIRING_AUTHORIZATIONS, NULL, "pairingAuthorizations", U32)                \
  X(PAIRING_REQUESTS, NULL, "pairingRequests", U32)                            \
  X(PERIPHERAL_CANDIDATES, NULL, "peripheralCandidates", U32)                  \
  X(PNP_IDENTITY_MATCHES, NULL, "pnpIdentityMatches", U32)                     \
  X(RECONNECT_ATTEMPTS, NULL, "reconnectAttempts", U32)                        \
  X(RECONNECT_SUCCESSES, NULL, "reconnectSuccesses", U32)                      \
  X(REJECTED_INCOMING, NULL, "rejectedIncomingConnections", U32)               \
  X(RELEASE_ALL_EVENTS, NULL, "releaseAllEvents", U32)                         \
  X(REPORT_BYTES, NULL, "reportBytes", U32)                                    \
  X(REPORTS, NULL, "reports", U32)                                             \
  X(SDP_HID_MATCHES, NULL, "sdpHidMatches", U32)                               \
  X(DRAIN_BUDGET_HITS, "transport", "drainBudgetHits", U32)                    \
  X(RX, "transport", "rx", U32)                                                \
  X(RX_ACL, "transport", "rxAcl", U32)                                         \
  X(RX_EVENTS, "transport", "rxEvents", U32)                                   \
  X(TX, "transport", "tx", U32)                                                \
  X(TX_ACL, "transport", "txAcl", U32)                                         \
  X(TX_COMMANDS, "transport", "txCommands", U32)                               \
  X(DESCRIPTOR_LIMIT, "parser", "descriptorLimit", U32)                        \
  X(REPORT_LIMIT, "parser", "reportLimit", U32)                                \
  X(QUEUE_CAPACITY, "parser", "queueCapacity", U32)                            \
  X(QUEUE_HIGH, "parser", "queueHighWater", U8)                                \
  X(DESCRIPTORS_ACCEPTED, "parser", "descriptorsAccepted", U32)                \
  X(DESCRIPTORS_REJECTED, "parser", "descriptorsRejected", U32)                \
  X(DROPPED_SNAPSHOTS, "parser", "droppedSnapshots", U32)                      \
  X(REPORTS_REJECTED, "parser", "reportsRejected", U32)                        \
  X(TRUNCATED_REPORTS, "parser", "truncatedReports", U32)                      \
  X(UNKNOWN_REPORT_IDS, "parser", "unknownReportIds", U32)                     \
  X(REPORTS_RECEIVED, "parser", "reportsReceived", U32)                        \
  X(REPORTS_ACCEPTED, "parser", "reportsAccepted", U32)                        \
  X(DUPLICATE_REPORTS, "parser", "duplicateReports", U32)                      \
  X(STATE_CHANGES, "parser", "stateChanges", U32)                              \
  X(IGNORED_USAGES, "parser", "ignoredUsages", U32)                            \
  X(PARSER_REPORT_BYTES, "parser", "reportBytes", U32)                         \
  X(PARSER_DESCRIPTOR_LENGTH, "parser", "descriptorLengthHighWater", U16)      \
  X(PARSER_REPORT_LENGTH, "parser", "reportLengthHighWater", U16)              \
  X(PARSER_STATUS, "parser", "lastStatus", STATUS)                             \
  X(PARSER_REJECT_REASON, "parser", "lastRejectReason", U8)

#define ENUMERATOR(id, object, name, range) id,
#define ROW(id, object, name, range) {object, name, range},
enum { NUMBERS(ENUMERATOR) NUMBER_COUNT };
static const struct {
  const char *object, *name; /* object is NULL at the top level. */
  int64_t minimum, maximum;
} numbers[] = {NUMBERS(ROW)};
#undef ROW
#undef ENUMERATOR
#undef NUMBERS
#undef STATUS
#undef U32
#undef U16
#undef U8
#undef FLAG

/* The BTstack pools by their group of the report. */
static const char *const pools[] = {
    "resources.hciConnections", "resources.l2capServices",
    "resources.l2capChannels", "resources.linkKeys",
    "resources.hidConnections"};
enum { CURRENT, HIGH_WATER, CAPACITY, FAILURES, POOL_NUMBERS };
static const char *const pool_numbers[POOL_NUMBERS] = {
    "current", "highWater", "capacity", "allocationFailures"};

enum { TARGET, BOARD, BTSTACK_VERSION, PICO_SDK_VERSION, TEXTS };
static const char *const text_names[TEXTS] = {
    "target", "board", "btstackVersion", "picoSdkVersion"};

/* The values of pairingMethod and protocol; another one reads as the first. */
static const char *const methods[] = {"none", "ssp-just-works",
                                      "legacy-pin-0000", "unsupported-passkey"};
#define UNSUPPORTED_PASSKEY 3
static const char *const protocols[] = {"unknown", "report", "boot-fallback"};

typedef struct {
  int64_t numbers[NUMBER_COUNT];
  int64_t pools[COUNTOF(pools)][POOL_NUMBERS];
  char texts[TEXTS][32];
} snapshot_t;

#define TIMING_LIMIT 6

typedef struct {
  jh_verify_session_t *session;
  const jh_verify_options_t *options;
  jh_verify_result_t *result;
  jb_string_t line;
  snapshot_t last;
  bool reported;  /* last holds a snapshot. */
  unsigned cycle; /* The running reconnect cycle, or 0. */
  uint32_t started;
  int64_t timings[TIMING_LIMIT];
} gate_t;

static const char *pool_name(size_t pool) {
  return pools[pool] + sizeof "resources." - 1;
}

static uint32_t since(const gate_t *gate, uint32_t started) {
  return jh_verify_now(gate->session) - started;
}

static bool passing(const gate_t *gate, hal_status_t status) {
  return jh_verify_passing(status, gate->result);
}

static void prompt(const gate_t *gate, const char *text) {
  if (gate->options->prompt != NULL)
    gate->options->prompt(text);
}

/* Fail with "malformed <prefix>line: no valid <object>.<name>", or for a line
 * that is no JSON object without name, "...: no JSON object". */
static hal_status_t malformed(gate_t *gate, const char *prefix,
                              const char *object, const char *name) {
  jb_string_t *message = &gate->result->message;
  hal_status_t status = jh_verify_fail(gate->result, "malformed ");
  jh_put(message, &status, prefix);
  jh_put(message, &status, "line: no ");
  jh_put(message, &status, name != NULL ? "valid " : "JSON object");
  if (name != NULL && object != NULL) {
    jh_put(message, &status, object);
    jh_put(message, &status, ".");
  }
  jh_put(message, &status, name != NULL ? name : "");
  return status;
}

/* The object after prefix in line. HAL_OK without a tree for a malformed
 * one, which fails the result. */
static hal_status_t parse_object(gate_t *gate, const char *prefix,
                                 jb_json_span_t line, jb_json_tree_t **tree,
                                 jb_json_tree_view_t *root) {
  hal_status_t status = jh_json_tree_from_text(line, tree);
  if (status == HAL_OK)
    status = jb_json_tree_root(*tree, root);
  if (status == HAL_ENOMEM ||
      (status == HAL_OK && jh_json_type(*root) == JB_JSON_OBJECT))
    return status;
  jb_json_tree_destroy(*tree);
  *tree = NULL;
  return malformed(gate, prefix, NULL, NULL);
}

static hal_status_t take_numbers(gate_t *gate, jb_json_tree_view_t root,
                                 snapshot_t *snapshot) {
  for (size_t i = 0; i < NUMBER_COUNT; ++i) {
    const char *object = numbers[i].object;
    const jb_json_tree_view_t owner =
        object != NULL ? jh_json_field(root, object) : root;
    int64_t *value = &snapshot->numbers[i];
    if (!jh_json_int64(jh_json_field(owner, numbers[i].name), value) ||
        *value < numbers[i].minimum || *value > numbers[i].maximum)
      return malformed(gate, SNAPSHOT_PREFIX, object, numbers[i].name);
  }
  return HAL_OK;
}

static hal_status_t take_pools(gate_t *gate, jb_json_tree_view_t root,
                               snapshot_t *snapshot) {
  const jb_json_tree_view_t owner = jh_json_field(root, "pools");
  for (size_t i = 0; i < COUNTOF(pools); ++i) {
    const jb_json_tree_view_t pool = jh_json_field(owner, pool_name(i));
    bool valid = jh_json_type(pool) == JB_JSON_ARRAY &&
                 jh_json_count(pool) == POOL_NUMBERS;
    for (size_t k = 0; k < POOL_NUMBERS && valid; ++k) {
      int64_t *value = &snapshot->pools[i][k];
      valid = jh_json_int64(jh_json_item(pool, k), value) && *value >= 0 &&
              *value <= UINT32_MAX;
    }
    if (!valid)
      return malformed(gate, SNAPSHOT_PREFIX, "pools", pool_name(i));
  }
  return HAL_OK;
}

/* The ids and versions, which go to the saved report: letters, digits and
 * ".+-_", so that none of them can carry a Bluetooth address. */
static hal_status_t take_texts(gate_t *gate, jb_json_tree_view_t root,
                               snapshot_t *snapshot) {
  static const char allowed[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
                                "abcdefghijklmnopqrstuvwxyz0123456789.+-_";
  for (size_t i = 0; i < TEXTS; ++i) {
    jb_json_span_t text = {"", 0};
    char *out = snapshot->texts[i];
    bool valid = jh_json_string(jh_json_field(root, text_names[i]), &text) &&
                 text.length != 0 && text.length < sizeof snapshot->texts[i];
    for (size_t k = 0; k < text.length && valid; ++k) {
      valid = text.data[k] != '\0' && strchr(allowed, text.data[k]) != NULL;
      out[k] = text.data[k];
    }
    if (!valid)
      return malformed(gate, SNAPSHOT_PREFIX, NULL, text_names[i]);
    out[text.length] = '\0';
  }
  return HAL_OK;
}

static hal_status_t fail_number(gate_t *gate, const char *before, size_t index,
                                const char *after, int64_t value) {
  jb_string_t *message = &gate->result->message;
  hal_status_t status = jh_verify_fail(gate->result, before);
  jh_put(message, &status, numbers[index].name);
  jh_put(message, &status, after);
  jh_put_int64(message, &status, value);
  return status;
}

static hal_status_t check_pools(gate_t *gate) {
  for (size_t i = 0; i < COUNTOF(pools); ++i) {
    const int64_t *pool = gate->last.pools[i];
    if (pool[CURRENT] <= pool[CAPACITY] && pool[HIGH_WATER] <= pool[CAPACITY] &&
        pool[FAILURES] == 0)
      continue;
    jb_string_t *message = &gate->result->message;
    hal_status_t status = jh_verify_fail(gate->result, "BTstack pool ");
    jh_put(message, &status, pool_name(i));
    jh_put(message, &status, " is unhealthy: {");
    jh_verify_put_items(message, &status, pool_numbers, pool, POOL_NUMBERS);
    jh_put(message, &status, "}");
    return status;
  }
  return HAL_OK;
}

static hal_status_t check_parser(gate_t *gate) {
  static const struct {
    size_t index;
    int64_t value;
  } limits[] = {
      {DESCRIPTOR_LIMIT, 256}, {QUEUE_CAPACITY, 16}, {REPORT_LIMIT, 32}};
  const int64_t *values = gate->last.numbers;
  for (size_t i = 0; i < COUNTOF(limits); ++i)
    if (values[limits[i].index] != limits[i].value)
      return fail_number(gate, "gamepad parser ", limits[i].index,
                         " changed to ", values[limits[i].index]);
  for (size_t i = DESCRIPTORS_REJECTED; i <= UNKNOWN_REPORT_IDS; ++i)
    if (values[i] != 0)
      return fail_number(gate, "gamepad parser ", i,
                         " is nonzero: ", values[i]);
  return values[QUEUE_HIGH] <= values[QUEUE_CAPACITY]
             ? HAL_OK
             : fail_number(gate, "gamepad parser ", QUEUE_HIGH,
                           " is past the queue: ", values[QUEUE_HIGH]);
}

static hal_status_t fail_status(gate_t *gate, const char *text, size_t index) {
  hal_status_t status = jh_verify_fail(gate->result, text);
  jh_put(&gate->result->message, &status,
         hal_status_to_string((hal_status_t)gate->last.numbers[index]));
  return status;
}

static hal_status_t check_health(gate_t *gate) {
  if (gate->last.numbers[LAST_STATUS] < 0)
    return fail_status(gate, "HAL service failed: ", LAST_STATUS);
  if (gate->last.numbers[TRANSPORT_STATUS] != HAL_OK)
    return fail_status(gate, "HCI transport is unhealthy: ", TRANSPORT_STATUS);
  const hal_status_t status = check_pools(gate);
  return passing(gate, status) ? check_parser(gate) : status;
}

/* Keep the snapshot of text in gate->last, unless it is malformed, and fail an
 * unhealthy one. */
static hal_status_t take_snapshot(gate_t *gate, jb_json_span_t text) {
  jb_json_tree_t *tree = NULL;
  jb_json_tree_view_t root = {0};
  snapshot_t snapshot = {0};
  hal_status_t status = parse_object(gate, SNAPSHOT_PREFIX, text, &tree, &root);
  if (passing(gate, status))
    status = take_numbers(gate, root, &snapshot);
  if (passing(gate, status))
    status = take_pools(gate, root, &snapshot);
  if (passing(gate, status))
    status = take_texts(gate, root, &snapshot);
  jb_json_tree_destroy(tree);
  if (!passing(gate, status))
    return status;
  gate->last = snapshot;
  gate->reported = true;
  return check_health(gate);
}

/* Whether text acknowledges command; any status but HAL_OK in it fails. */
static hal_status_t take_ack(gate_t *gate, jb_json_span_t text,
                             const char *command, bool *acknowledged) {
  jb_json_tree_t *tree = NULL;
  jb_json_tree_view_t root = {0};
  hal_status_t status = parse_object(gate, ACK_PREFIX, text, &tree, &root);
  jb_json_span_t name = {"", 0}, answer = {"", 0};
  if (passing(gate, status) &&
      (!jh_json_string(jh_json_field(root, "command"), &name) ||
       !jh_json_string(jh_json_field(root, "status"), &answer)))
    status = malformed(gate, ACK_PREFIX, NULL, "command or status");
  if (passing(gate, status) && jh_span_equal(name, jh_span(command))) {
    *acknowledged = jh_span_equal(answer, jh_span("HAL_OK"));
    if (!*acknowledged) {
      status = jh_verify_fail(gate->result, command);
      jh_put(&gate->result->message, &status, " failed: ");
      if (status == HAL_OK)
        status = jh_python_repr_append(&gate->result->message, answer);
    }
  }
  jb_json_tree_destroy(tree);
  return status;
}

/* Read the next line of the firmware until timeout_ms passed since started: a
 * snapshot, which sets *snapshot, or an acknowledgement of command, which sets
 * *acknowledged. command may be NULL. A line with neither sets none. */
static hal_status_t take_line(gate_t *gate, uint32_t started,
                              uint32_t timeout_ms, const char *command,
                              bool *snapshot, bool *acknowledged) {
  *snapshot = *acknowledged = false;
  const hal_status_t status = jh_verify_read_line(
      gate->session, started, timeout_ms, JH_VERIFY_LINE_LIMIT, &gate->line);
  if (status == HAL_EOVERFLOW) {
    const hal_status_t reason = jh_verify_read_error(
        status, &gate->line, JH_VERIFY_LINE_LIMIT, &gate->result->message);
    return reason != HAL_OK ? reason : status;
  }
  if (status != HAL_OK)
    return status;
  jb_json_span_t line = jh_verify_trim(&gate->line);
  size_t at = 0;
  if (jh_verify_search(line, "JHBT5-ERROR", &at))
    return jh_verify_fail_bytes(
        gate->result,
        "firmware error: ", (jb_json_span_t){line.data + at, line.length - at});
  *snapshot = jh_verify_search(line, SNAPSHOT_PREFIX, &at);
  const bool ack =
      !*snapshot && command != NULL && jh_verify_search(line, ACK_PREFIX, &at);
  if (!*snapshot && !ack)
    return HAL_OK;
  at += *snapshot ? sizeof SNAPSHOT_PREFIX - 1 : sizeof ACK_PREFIX - 1;
  line.data += at;
  line.length -= at;
  return *snapshot ? take_snapshot(gate, line)
                   : take_ack(gate, line, command, acknowledged);
}

/* The next snapshot in gate->last, or HAL_ETIMEOUT without a message. */
static hal_status_t next_snapshot(gate_t *gate, uint32_t timeout_ms) {
  const uint32_t started = jh_verify_now(gate->session);
  bool snapshot = false, acknowledged = false;
  hal_status_t status = HAL_OK;
  while (passing(gate, status) && !snapshot)
    status =
        take_line(gate, started, timeout_ms, NULL, &snapshot, &acknowledged);
  return status;
}

static hal_status_t silent(gate_t *gate) {
  return jh_verify_stop(gate->result, HAL_ETIMEOUT,
                        "timed out waiting for firmware output");
}

/* Send the command name and wait for the firmware to accept it. */
static hal_status_t command(gate_t *gate, const char *name) {
  char request[16];
  const int length = snprintf(request, sizeof request, "%s\n", name);
  hal_status_t status = jh_verify_write(gate->session, request, (size_t)length);
  const uint32_t started = jh_verify_now(gate->session);
  bool snapshot = false, acknowledged = false;
  while (passing(gate, status) && !acknowledged)
    status = take_line(gate, started, ACK_MS, name, &snapshot, &acknowledged);
  if (status != HAL_ETIMEOUT)
    return status;
  status = jh_verify_stop(gate->result, status, "no acknowledgement for ");
  const hal_status_t reason = jh_append(&gate->result->message, name);
  return reason != HAL_OK ? reason : status;
}

/* What a step waits for: a snapshot that accept takes. before is the snapshot
 * from before the step, for the accept functions that compare. */
typedef struct {
  const char *what;
  bool (*accept)(const int64_t *now, const int64_t *before);
  uint32_t timeout_ms;
  bool authorize; /* Accept a pairing the pad asks for. */
} wait_t;

static hal_status_t wait_for(gate_t *gate, const wait_t *wait,
                             const snapshot_t *before) {
  const uint32_t started = jh_verify_now(gate->session);
  for (uint32_t elapsed = 0; elapsed < wait->timeout_ms;
       elapsed = since(gate, started)) {
    const uint32_t left = wait->timeout_ms - elapsed;
    hal_status_t status =
        next_snapshot(gate, left < SNAPSHOT_MS ? left : SNAPSHOT_MS);
    if (status == HAL_ETIMEOUT && left < SNAPSHOT_MS)
      break;
    if (status == HAL_ETIMEOUT)
      return silent(gate);
    if (!passing(gate, status))
      return status;
    if (wait->authorize && gate->last.numbers[PAIRING_PENDING] != 0) {
      status = command(gate, "AUTHORIZE");
      if (!passing(gate, status))
        return status;
    } else if (wait->accept(gate->last.numbers, before->numbers))
      return HAL_OK;
  }
  jb_string_t *message = &gate->result->message;
  hal_status_t status = jh_verify_fail(gate->result, "timed out waiting for ");
  jh_put(message, &status, wait->what);
  if (gate->cycle != 0) {
    jh_put(message, &status, " in cycle ");
    jh_put_int64(message, &status, gate->cycle);
  }
  return status;
}

static bool is_ready(const int64_t *now, const int64_t *before) {
  (void)before;
  return now[STARTED] != 0 && now[CONTROLLER_READY] != 0 &&
         now[PROFILE_READY] != 0;
}

/* Connected as the captured pad: report protocol or its boot fallback. */
static bool is_characterized(const int64_t *now, const int64_t *before) {
  (void)before;
  return now[CONNECTED] != 0 && now[DESCRIPTOR_AVAILABLE] != 0 &&
         now[DESCRIPTOR_MATCHES] != 0 &&
         (now[PROTOCOL] == 1 || now[PROTOCOL] == 2) &&
         now[DESCRIPTORS_ACCEPTED] == 1;
}

static bool saw_all_controls(const int64_t *now, const int64_t *before) {
  (void)before;
  return now[SEEN_CONTROLS] == ALL_CONTROLS;
}

static bool holds_control(const int64_t *now, const int64_t *before) {
  (void)before;
  return now[ACTIVE_CONTROLS] != 0;
}

static bool disconnected(const int64_t *now, const int64_t *before) {
  return now[DISCONNECTIONS] > before[DISCONNECTIONS];
}

static bool reconnected(const int64_t *now, const int64_t *before) {
  return is_characterized(now, before) &&
         now[CONNECTIONS] > before[CONNECTIONS];
}

static bool settled(const int64_t *now, const int64_t *before) {
  return is_characterized(now, before) &&
         now[CONNECTED_MS] >= before[CONNECTED_MS] + RECONNECT_SETTLE_MS;
}

static bool powered_off(const int64_t *now, const int64_t *before) {
  return now[CONNECTED] == 0 && disconnected(now, before);
}

/* The firmware must be the probe of a Pico 2 W and the descriptor of the pad
 * the captured one. */
static hal_status_t check_image(gate_t *gate) {
  const char *target = gate->last.texts[TARGET];
  const char *board = gate->last.texts[BOARD];
  if (strcmp(target, "rp2350-arm") == 0 && strcmp(board, "pico2w") == 0)
    return HAL_OK;
  hal_status_t status = jh_verify_fail(gate->result, "wrong hardware image: ");
  jh_put(&gate->result->message, &status, target);
  jh_put(&gate->result->message, &status, ":");
  jh_put(&gate->result->message, &status, board);
  return status;
}

static hal_status_t check_descriptor(gate_t *gate) {
  const int64_t *expected = gate->options->facts;
  const int64_t *values = gate->last.numbers;
  return values[DESCRIPTOR_LENGTH] == expected[0] &&
                 values[DESCRIPTOR_HASH] == expected[1]
             ? HAL_OK
             : jh_verify_fail(gate->result,
                              "the HID descriptor differs from " CAPTURE);
}

static hal_status_t get_ready(gate_t *gate) {
  static const wait_t ready = {"controller and profile readiness", is_ready,
                               20000u, false};
  const hal_status_t status = wait_for(gate, &ready, &gate->last);
  return passing(gate, status) ? check_image(gate) : status;
}

/* The timings of the steps, in the order of the report. */
enum { CONTROLS_MS, DISCOVERY_MS, POWER_MS, RECONNECT_MS };

static hal_status_t pair(gate_t *gate) {
  static const wait_t connection = {"the characterized Zero 2 connection",
                                    is_characterized, 120000u, true};
  hal_status_t status = command(gate, "DISCOVER");
  if (!passing(gate, status))
    return status;
  const uint32_t started = jh_verify_now(gate->session);
  prompt(gate, "Put the Zero 2 into Android D-input pairing now: B+Start, then "
               "hold Select until the pairing LED flashes.");
  status = wait_for(gate, &connection, &gate->last);
  if (!passing(gate, status))
    return status;
  gate->timings[DISCOVERY_MS] = since(gate, started);
  if (gate->last.numbers[PAIRING_AUTHORIZATIONS] < 1)
    return jh_verify_fail(gate->result,
                          "no explicit pairing authorization was recorded");
  if (gate->last.numbers[PAIRING_METHOD] == UNSUPPORTED_PASSKEY)
    return jh_verify_fail(gate->result,
                          "the gamepad requested unsupported passkey entry");
  return check_descriptor(gate);
}

static hal_status_t capture_controls(gate_t *gate) {
  static const wait_t controls = {"all twelve characterized controls",
                                  saw_all_controls, 180000u, false};
  const uint32_t started = jh_verify_now(gate->session);
  prompt(gate,
         "Press A, B, X, Y, L, R, Select, Start and every D-pad direction.");
  const hal_status_t status = wait_for(gate, &controls, &gate->last);
  gate->timings[CONTROLS_MS] = since(gate, started);
  return status;
}

/* Disconnect the pad and wait until it is back and has stayed connected. */
static hal_status_t reconnect(gate_t *gate) {
  static const wait_t disconnection = {"disconnect", disconnected, 60000u,
                                       false};
  static const wait_t connection = {"known-pad reconnect", reconnected, 180000u,
                                    false};
  static const wait_t settling = {"settled reconnect", settled, 20000u, false};
  const snapshot_t before = gate->last;
  hal_status_t status = command(gate, "DISCONNECT");
  if (passing(gate, status))
    status = wait_for(gate, &disconnection, &before);
  if (passing(gate, status) &&
      !reconnected(gate->last.numbers, before.numbers)) {
    char text[256];
    (void)snprintf(
        text, sizeof text,
        "Reconnect cycle %u/%d: let the Zero 2 retry while its LED "
        "flashes. If the LED turns off, immediately press Start once "
        "to power it on normally; do not enter pairing mode.",
        gate->cycle, RECONNECT_CYCLES);
    prompt(gate, text);
    status = wait_for(gate, &connection, &before);
  }
  if (!passing(gate, status))
    return status;
  const snapshot_t back = gate->last;
  return wait_for(gate, &settling, &back);
}

static hal_status_t reconnect_cycles(gate_t *gate) {
  static const wait_t held = {"an active control before disconnect",
                              holds_control, 120000u, false};
  prompt(gate, "Hold any gamepad control until the first reconnect starts.");
  hal_status_t status = wait_for(gate, &held, &gate->last);
  const snapshot_t before = gate->last;
  const uint32_t started = jh_verify_now(gate->session);
  if (passing(gate, status)) {
    gate->cycle = 1;
    status = reconnect(gate);
  }
  if (passing(gate, status) && gate->last.numbers[RELEASE_ALL_EVENTS] !=
                                   before.numbers[RELEASE_ALL_EVENTS] + 1)
    status = jh_verify_fail(
        gate->result,
        "disconnect did not synthesize release of active controls");
  if (passing(gate, status))
    prompt(gate, "Release the held control; running four more reconnects.");
  while (passing(gate, status) && gate->cycle < RECONNECT_CYCLES) {
    ++gate->cycle;
    status = reconnect(gate);
  }
  gate->cycle = 0;
  gate->timings[RECONNECT_MS] = since(gate, started);
  return status;
}

static hal_status_t power_cycle(gate_t *gate) {
  static const wait_t off = {"gamepad power-off disconnect", powered_off,
                             120000u, false};
  static const wait_t on = {"known-pad reconnect after power cycle",
                            is_characterized, 120000u, false};
  const uint32_t started = jh_verify_now(gate->session);
  const snapshot_t before = gate->last;
  prompt(gate, "Switch the Zero 2 off now.");
  hal_status_t status = wait_for(gate, &off, &before);
  if (!passing(gate, status))
    return status;
  prompt(gate, "Switch the Zero 2 on normally; do not enter pairing mode.");
  status = wait_for(gate, &on, &before);
  gate->timings[POWER_MS] = since(gate, started);
  return status;
}

/* The pad stays connected and nothing fails while it does. */
static hal_status_t check_stable(gate_t *gate, const snapshot_t *before) {
  static const size_t steady[] = {AUTHENTICATION_FAILURES, CONNECTION_FAILURES,
                                  DISCONNECTIONS, INVALID_REPORTS,
                                  DRAIN_BUDGET_HITS};
  const int64_t *values = gate->last.numbers;
  if (!is_characterized(values, before->numbers))
    return jh_verify_fail(gate->result,
                          "gamepad disconnected during the stability interval");
  for (size_t i = 0; i < COUNTOF(steady); ++i)
    if (values[steady[i]] != before->numbers[steady[i]])
      return fail_number(gate, "", steady[i],
                         " changed during the stability interval to ",
                         values[steady[i]]);
  return HAL_OK;
}

static void show_progress(const gate_t *gate, int64_t connected_ms) {
  char text[96];
  const unsigned seconds = (unsigned)(connected_ms / 1000);
  (void)snprintf(text, sizeof text, "stability %02u:%02u/30:00, reports=%u",
                 seconds / 60, seconds % 60,
                 (unsigned)gate->last.numbers[REPORTS]);
  prompt(gate, text);
}

static hal_status_t hold_connection(gate_t *gate) {
  const snapshot_t before = gate->last;
  const uint32_t started = jh_verify_now(gate->session);
  uint32_t shown = 0;
  for (int64_t connected_ms = 0; connected_ms < STABILITY_MS;) {
    const uint32_t elapsed = since(gate, started);
    if (elapsed >= STABILITY_LIMIT_MS)
      return jh_verify_fail(gate->result,
                            "30-minute connected interval was not completed");
    hal_status_t status = next_snapshot(gate, SNAPSHOT_MS);
    if (status == HAL_ETIMEOUT)
      return silent(gate);
    if (passing(gate, status))
      status = check_stable(gate, &before);
    if (!passing(gate, status))
      return status;
    connected_ms =
        gate->last.numbers[CONNECTED_MS] - before.numbers[CONNECTED_MS];
    if (elapsed >= shown) {
      show_progress(gate, connected_ms);
      shown = elapsed + PROGRESS_MS;
    }
  }
  return gate->last.numbers[REPORTS] > before.numbers[REPORTS]
             ? HAL_OK
             : jh_verify_fail(
                   gate->result,
                   "no input report arrived during the stability interval");
}

static hal_status_t run_scenario(gate_t *gate) {
  static hal_status_t (*const steps[])(gate_t *) = {
      get_ready, pair, capture_controls, reconnect_cycles, power_cycle};
  hal_status_t status = HAL_OK;
  for (size_t i = 0; i < COUNTOF(steps) && passing(gate, status); ++i)
    status = steps[i](gate);
  if (!passing(gate, status))
    return status;
  prompt(gate, "Starting the 30-minute connected interval. Exercise the "
               "controls periodically and leave the pad powered on.");
  return hold_connection(gate);
}

/* The firmware counts from its start, so its counters show whether it went
 * through the steps before the stability interval. */
static hal_status_t check_resumable(gate_t *gate) {
  static const struct {
    size_t index;
    int64_t minimum;
  } least[] = {{ACCEPTED_INCOMING, RECONNECT_CYCLES + 1},
               {CONNECTIONS, RECONNECT_CYCLES + 2},
               {DISCONNECTIONS, RECONNECT_CYCLES + 1},
               {PAIRING_AUTHORIZATIONS, 1},
               {RELEASE_ALL_EVENTS, 1}};
  static const size_t zero[] = {AUTHENTICATION_FAILURES, INVALID_REPORTS,
                                DRAIN_BUDGET_HITS};
  const int64_t *values = gate->last.numbers;
  for (size_t i = 0; i < COUNTOF(least); ++i)
    if (values[least[i].index] < least[i].minimum)
      return fail_number(gate, "cannot resume: too few ", least[i].index, ": ",
                         values[least[i].index]);
  if (!saw_all_controls(values, values))
    return jh_verify_fail(
        gate->result, "cannot resume: not all twelve controls were captured");
  for (size_t i = 0; i < COUNTOF(zero); ++i)
    if (values[zero[i]] != 0)
      return fail_number(gate, "cannot resume: nonzero ", zero[i], ": ",
                         values[zero[i]]);
  return HAL_OK;
}

static hal_status_t resume_scenario(gate_t *gate) {
  static const wait_t connection = {
      "the uninterrupted characterized connection", is_characterized, 20000u,
      false};
  static hal_status_t (*const checks[])(gate_t *) = {
      check_image, check_descriptor, check_resumable};
  hal_status_t status = wait_for(gate, &connection, &gate->last);
  for (size_t i = 0; i < COUNTOF(checks) && passing(gate, status); ++i)
    status = checks[i](gate);
  if (!passing(gate, status))
    return status;
  gate->timings[0] = gate->last.numbers[CONNECTED_MS];
  prompt(gate, "Resuming at the 30-minute connected interval. Exercise the "
               "controls periodically and leave the pad powered on.");
  return hold_connection(gate);
}

static hal_status_t add_string(gate_t *gate, const char *name,
                               const char *text) {
  return jh_verify_add_text(gate->result, name, jh_span(text));
}

static hal_status_t add_hex(gate_t *gate, const char *name, int digits,
                            size_t index) {
  char text[16];
  (void)snprintf(text, sizeof text, "0x%0*x", digits,
                 (unsigned)gate->last.numbers[index]);
  return add_string(gate, name, text);
}

/* The numbers from first to last under their names as the group name. */
static hal_status_t add_numbers(gate_t *gate, const char *name, size_t first,
                                size_t last) {
  hal_status_t status = jh_verify_add_group(gate->result, name, NULL, NULL, 0);
  for (size_t i = first; i <= last && status == HAL_OK; ++i)
    status = jh_verify_add_number(gate->result, numbers[i].name,
                                  gate->last.numbers[i]);
  return status;
}

static hal_status_t add_firmware(gate_t *gate) {
  hal_status_t status =
      jh_verify_add_group(gate->result, "firmware", NULL, NULL, 0);
  if (status == HAL_OK)
    status = add_string(gate, "btstack", gate->last.texts[BTSTACK_VERSION]);
  if (status == HAL_OK)
    status = add_string(gate, "gamepad", "unavailable");
  if (status == HAL_OK)
    status = add_string(gate, "picoSdk", gate->last.texts[PICO_SDK_VERSION]);
  if (status == HAL_OK)
    status = jh_verify_add_group(gate->result, "hardware", NULL, NULL, 0);
  if (status == HAL_OK)
    status = add_string(gate, "board", gate->last.texts[BOARD]);
  return status == HAL_OK ? add_string(gate, "target", gate->last.texts[TARGET])
                          : status;
}

static hal_status_t add_choice(gate_t *gate, size_t index,
                               const char *const *names, size_t count) {
  const size_t value = (size_t)gate->last.numbers[index];
  return add_string(gate, numbers[index].name,
                    names[value < count ? value : 0]);
}

static hal_status_t add_link(gate_t *gate) {
  hal_status_t status =
      add_numbers(gate, "link", CONNECTED_MS, REPORT_LENGTH_HIGH);
  if (status == HAL_OK)
    status = add_hex(gate, "allControlsMask", 4, SEEN_CONTROLS);
  if (status == HAL_OK)
    status = add_hex(gate, "descriptorFNV1a32", 8, DESCRIPTOR_HASH);
  if (status == HAL_OK)
    status = add_choice(gate, PAIRING_METHOD, methods, COUNTOF(methods));
  return status == HAL_OK
             ? add_choice(gate, PROTOCOL, protocols, COUNTOF(protocols))
             : status;
}

static hal_status_t add_pools(gate_t *gate) {
  hal_status_t status = HAL_OK;
  for (size_t i = 0; i < COUNTOF(pools) && status == HAL_OK; ++i)
    status = jh_verify_add_group(gate->result, pools[i], pool_numbers,
                                 gate->last.pools[i], POOL_NUMBERS);
  return status;
}

static hal_status_t add_scenario(gate_t *gate) {
  static const char *const full[] = {"controlCaptureMs", "discoveryMs",
                                     "powerCycleMs",     "reconnectCyclesMs",
                                     "scenarioMs",       "stabilityMs"};
  static const char *const resumed[] = {"preStabilityConnectedMs",
                                        "resumeScenarioMs", "stabilityMs"};
  const bool resume = gate->options->resume_stability;
  const size_t count = resume ? COUNTOF(resumed) : COUNTOF(full);
  gate->timings[count - 2] = since(gate, gate->started);
  gate->timings[count - 1] = STABILITY_MS;
  jh_verify_result_t *result = gate->result;
  hal_status_t status = jh_verify_add_group(result, "scenario", NULL, NULL, 0);
  if (status == HAL_OK)
    status = jh_verify_add_flag(result, "hostVerifierResumed", resume);
  if (status == HAL_OK)
    status = jh_verify_add_flag(result, "powerCycleReconnect", true);
  if (status == HAL_OK)
    status = jh_verify_add_flag(result, "releaseActiveInputOnDisconnect", true);
  if (status == HAL_OK)
    status = jh_verify_add_number(result, "reconnectCycles", RECONNECT_CYCLES);
  if (status == HAL_OK)
    status = jh_verify_add_number(result, "stabilityRequiredMs", STABILITY_MS);
  return status == HAL_OK ? jh_verify_add_group(result, "scenario.timings",
                                                resume ? resumed : full,
                                                gate->timings, count)
                          : status;
}

/* The report of a passing run, which can be saved, or the last snapshot of a
 * failed one with the state it stopped in. Only the values named here leave
 * the snapshot, so no Bluetooth address can. */
static hal_status_t add_report(gate_t *gate) {
  const bool pass = gate->result->outcome == JH_VERIFY_PASS;
  if (!gate->reported)
    return HAL_OK;
  hal_status_t status = HAL_OK;
  if (pass) {
    status = jh_verify_add_number(gate->result, "schemaVersion", 1);
    if (status == HAL_OK)
      status = add_string(gate, "capture", CAPTURE);
    if (status == HAL_OK)
      status = add_scenario(gate);
  } else
    status = add_numbers(gate, "state", PHASE, TRANSPORT_STATUS);
  if (status == HAL_OK)
    status = add_firmware(gate);
  if (status == HAL_OK)
    status = add_link(gate);
  if (status == HAL_OK)
    status = add_pools(gate);
  if (status == HAL_OK)
    status =
        add_numbers(gate, "parser", DESCRIPTOR_LIMIT, PARSER_REJECT_REASON);
  return status == HAL_OK
             ? add_numbers(gate, "counters", ACCEPTED_INCOMING, TX_COMMANDS)
             : status;
}

static hal_status_t run(jh_verify_session_t *session,
                        const jh_verify_options_t *options,
                        jh_verify_result_t *result) {
  gate_t gate = {.session = session,
                 .options = options,
                 .result = result,
                 .started = jh_verify_now(session)};
  hal_status_t status = jb_string_init(&gate.line, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_verify_drop_stale(session, result);
  if (status == HAL_OK)
    status = options->resume_stability ? resume_scenario(&gate)
                                       : run_scenario(&gate);
  if (status == HAL_OK)
    status = add_report(&gate);
  jb_string_destroy(&gate.line);
  return status;
}

static const jh_verify_fact_t facts[] = {
    {false, {"reportDescriptor", "btstackExtraction", "length"}},
    {false, {"reportDescriptor", "btstackExtraction", "fnv1a32"}},
    {false, {NULL}}};

const jh_verify_fixture_t jh_verify_bluetooth_gamepad = {
    .name = "bluetooth_gamepad",
    .accepted = JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_ROOT |
                JH_VERIFY_OPT_RESUME_STABILITY | JH_VERIFY_OPT_OUTPUT,
    .required = JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_ROOT,
    .baud = 115200u,
    .facts = facts,
    .reference = "tests/fixtures/bluetooth_gamepad/" CAPTURE,
    .run = run,
};
