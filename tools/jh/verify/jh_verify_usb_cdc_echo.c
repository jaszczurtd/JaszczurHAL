/* tests/hardware/rp_usb_cdc_echo: the firmware echoes USB CDC bytes under a
 * 4 s watchdog. The verifier checks the echo, delayed host reads and a
 * reopened port; with --identity the serial number and a software reset; and
 * a port closed with DTR left raised while nobody reads, during which the
 * firmware keeps printing debug lines and must not reset. */
#include "jh_failure.h"
#include "jh_python_repr.h"
#include "jh_verify.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#define SETTLE_MS 100u
/* The pause between closing the port and opening it again. */
#define GAP_MS 250u
#define INITIAL_BYTES 4096u
#define RECONNECT_BYTES 16384u
#define RECOVERY_BYTES 4096u
#define RECOVERY_TIMEOUT_MS 20000u
#define IDENTITY_TIMEOUT_MS 5000u
#define RESET_SETTLE_MS 500u
#define RESET_TIMEOUT_MS 20000u
#define RESET_IDENTITY_TIMEOUT_MS 3000u
#define CHATTER_BEFORE_MS 3000u
#define CHATTER_AFTER_MS 4000u
/* The firmware prints its first lines of a reopened port this much later. */
#define CHATTER_SLACK_MS 2000u
#define SERIAL_BYTES 8

/* One echo exchange of the run and the name of its group of values. */
typedef struct {
  const char *name;
  uint32_t size, salt, pause_ms, timeout_ms;
} phase_t;

static hal_status_t echo_phase(jh_verify_session_t *session,
                               const phase_t *phase, uint32_t *elapsed_ms,
                               jh_verify_result_t *result) {
  jb_vector_t payload = {0};
  jh_verify_echo_t echo = {.size = phase->size,
                           .pause_ms = phase->pause_ms,
                           .timeout_ms = phase->timeout_ms,
                           .write_ms = JH_VERIFY_WRITE_LIMIT_MS};
  hal_status_t status = jh_verify_payload(&payload, &echo, phase->salt);
  if (status == HAL_OK)
    status = jh_verify_exchange(session, &echo, result);
  if (jh_verify_passing(status, result) && phase->name != NULL) {
    status = jh_verify_add_group(result, phase->name, NULL, NULL, 0);
    if (status == HAL_OK)
      status = jh_verify_add_echo(result, &echo);
  }
  *elapsed_ms = echo.elapsed_ms;
  jb_vector_destroy(&payload);
  return status;
}

/* Close the port, wait pause_ms, open it again once and let it settle: a
 * device that restarted when the port closed is still away. */
static hal_status_t reopen(jh_verify_session_t *session, uint32_t pause_ms,
                           jh_verify_result_t *result) {
  const hal_status_t status = jh_verify_reconnect_after(session, pause_ms, 0);
  if (status == HAL_ETIMEOUT)
    return jh_verify_stop(result, status, "cannot open the port again");
  if (status == HAL_OK)
    jh_verify_sleep(session, SETTLE_MS);
  return status;
}

static hal_status_t echo_phases(jh_verify_session_t *session,
                                const jh_verify_options_t *options,
                                jh_verify_result_t *result) {
  const phase_t phases[] = {
      {"initial", INITIAL_BYTES, 1, 0, options->timeout_ms},
      {"throughput_backpressure", options->size, 2, options->pause_ms,
       options->timeout_ms},
      {"reconnect", RECONNECT_BYTES, 3, 0, options->timeout_ms}};
  uint32_t elapsed = 0;
  jh_verify_sleep(session, SETTLE_MS);
  hal_status_t status = echo_phase(session, &phases[0], &elapsed, result);
  if (jh_verify_passing(status, result))
    status = echo_phase(session, &phases[1], &elapsed, result);
  if (jh_verify_passing(status, result))
    status = reopen(session, GAP_MS, result);
  return jh_verify_passing(status, result)
             ? echo_phase(session, &phases[2], &elapsed, result)
             : status;
}

/* --- Identity and software reset --- */

enum { ID_SERIAL, ID_LEN, ID_UID, ID_RESET, ID_WDT, ID_GROUPS };
static const char *const identity_names[] = {"serial", "len", "uid", "reset",
                                             "wdt"};
static const char identity_pattern[] =
    "[^\\n]*JHID serial=(\\w+) len=(\\d+) uid=(\\w+) reset=(\\w+) "
    "wdt=(\\d)\n";

typedef struct {
  jb_string_t line;
  jb_json_span_t groups[ID_GROUPS]; /* Into line. */
  int64_t len, wdt;
  bool found;
} identity_t;

static bool same_text(jb_json_span_t text, const char *wanted) {
  return text.length == strlen(wanted) &&
         memcmp(text.data, wanted, text.length) == 0;
}

static bool same_span(jb_json_span_t a, jb_json_span_t b) {
  return a.length == b.length && memcmp(a.data, b.data, a.length) == 0;
}

/* The identity as the Python verifier printed its dict. */
static void put_identity(jb_string_t *out, hal_status_t *status,
                         const identity_t *identity) {
  if (!identity->found) {
    jh_put(out, status, "None");
    return;
  }
  const int64_t numbers[] = {identity->len, identity->wdt};
  jh_put(out, status, "{");
  jh_verify_put_text_items(out, status, &identity_names[ID_SERIAL],
                           &identity->groups[ID_SERIAL], 1);
  jh_put(out, status, ", ");
  jh_verify_put_items(out, status, &identity_names[ID_LEN], &numbers[0], 1);
  jh_put(out, status, ", ");
  jh_verify_put_text_items(out, status, &identity_names[ID_UID],
                           &identity->groups[ID_UID], 2);
  jh_put(out, status, ", ");
  jh_verify_put_items(out, status, &identity_names[ID_WDT], &numbers[1], 1);
  jh_put(out, status, "}");
}

/* A JHID line into identity; another line is skipped. */
static hal_status_t take_identity(identity_t *identity) {
  bool matched = false;
  hal_status_t status =
      jh_verify_fullmatch(identity_pattern, jh_string_span(&identity->line),
                          identity->groups, ID_GROUPS, &matched);
  if (status == HAL_OK && matched)
    status = jh_verify_integers(&identity->groups[ID_LEN], 1, &identity->len);
  if (status == HAL_OK && matched)
    status = jh_verify_integers(&identity->groups[ID_WDT], 1, &identity->wdt);
  identity->found = status == HAL_OK && matched;
  return status == HAL_EOVERFLOW ? HAL_OK : status;
}

/* Ask for the identity line; the echo of the request comes first. */
static hal_status_t read_identity(jh_verify_session_t *session,
                                  uint32_t timeout_ms, identity_t *identity,
                                  jh_verify_result_t *result) {
  identity->found = false;
  hal_status_t status = jh_verify_send(session, "JH:IDENTITY\n", result);
  const uint32_t started = jh_verify_now(session);
  while (status == HAL_OK && !identity->found) {
    status = jh_verify_read_line(session, started, timeout_ms,
                                 JH_VERIFY_LINE_LIMIT, &identity->line);
    /* A line without its line feed past the limit holds no identity. */
    if (status == HAL_EOVERFLOW)
      status = HAL_OK;
    else if (status == HAL_OK)
      status = take_identity(identity);
  }
  return status == HAL_ETIMEOUT
             ? jh_verify_stop(result, status, "no identity line")
             : status;
}

static hal_status_t identity_failure(jh_verify_result_t *result,
                                     const char *text,
                                     const identity_t *identity,
                                     const char *usb_serial) {
  hal_status_t status = jh_verify_fail(result, text);
  put_identity(&result->message, &status, identity);
  if (usb_serial != NULL) {
    jh_put(&result->message, &status, " vs USB serial ");
    jh_put(&result->message, &status, usb_serial);
  }
  return status;
}

static hal_status_t check_before(const identity_t *identity,
                                 const char *usb_serial,
                                 jh_verify_result_t *result) {
  if (same_text(identity->groups[ID_SERIAL], usb_serial) &&
      identity->len == SERIAL_BYTES &&
      same_span(identity->groups[ID_UID], identity->groups[ID_SERIAL]))
    return HAL_OK;
  return identity_failure(result, "identity ", identity, usb_serial);
}

/* After the reset request: every RESET_SETTLE_MS open the port again and
 * read the identity until the board answers or the time is up. */
static hal_status_t identity_after_reset(jh_verify_session_t *session,
                                         identity_t *after,
                                         jh_verify_result_t *result) {
  const uint32_t started = jh_verify_now(session);
  hal_status_t status = HAL_OK;
  after->found = false;
  while (!after->found && status != HAL_ENOMEM && status != HAL_EUNSUPPORTED) {
    const uint32_t elapsed = jh_verify_now(session) - started;
    if (elapsed >= RESET_TIMEOUT_MS)
      break;
    status = jh_verify_reconnect_after(session, RESET_SETTLE_MS, 0);
    if (status == HAL_OK) {
      jh_verify_sleep(session, SETTLE_MS);
      status = read_identity(session, RESET_IDENTITY_TIMEOUT_MS, after, result);
    }
  }
  jb_string_clear(&result->message);
  return status == HAL_ENOMEM || status == HAL_EUNSUPPORTED ? status : HAL_OK;
}

static hal_status_t add_identity(jh_verify_result_t *result, const char *group,
                                 const identity_t *identity) {
  const int64_t numbers[] = {identity->len, identity->wdt};
  hal_status_t status = jh_verify_add_group(result, group, NULL, NULL, 0);
  for (size_t i = 0; i < ID_GROUPS && status == HAL_OK; ++i)
    status = i == ID_LEN || i == ID_WDT
                 ? jh_verify_add_number(result, identity_names[i],
                                        numbers[i == ID_WDT])
                 : jh_verify_add_text(result, identity_names[i],
                                      identity->groups[i]);
  return status;
}

static hal_status_t judge_identity(const identity_t *before,
                                   const identity_t *after,
                                   const char *usb_serial,
                                   jh_verify_result_t *result) {
  if (!after->found || !same_text(after->groups[ID_RESET], "SOFT") ||
      !same_text(after->groups[ID_SERIAL], usb_serial))
    return identity_failure(result, "after reset: ", after, NULL);
  hal_status_t status =
      jh_verify_add_group(result, "identity_reset", NULL, NULL, 0);
  if (status == HAL_OK)
    status = jh_verify_add_text(result, "usb_serial", jh_span(usb_serial));
  if (status == HAL_OK)
    status = add_identity(result, "identity_before", before);
  return status != HAL_OK ? status
                          : add_identity(result, "identity_after", after);
}

static hal_status_t identity_phase(jh_verify_session_t *session,
                                   const jh_verify_options_t *options,
                                   jh_verify_result_t *result) {
  identity_t before = {0}, after = {0};
  hal_status_t status = jb_string_init(&before.line, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&after.line, jb_heap_allocator());
  if (status == HAL_OK)
    status = reopen(session, GAP_MS, result);
  if (status == HAL_OK)
    status = read_identity(session, IDENTITY_TIMEOUT_MS, &before, result);
  if (status == HAL_OK)
    status = check_before(&before, options->usb_serial, result);
  if (jh_verify_passing(status, result))
    status = jh_verify_write(session, "JH:RESET\n", 9);
  if (jh_verify_passing(status, result)) {
    jh_verify_sleep(session, RESET_SETTLE_MS);
    status = identity_after_reset(session, &after, result);
  }
  if (jh_verify_passing(status, result))
    status = judge_identity(&before, &after, options->usb_serial, result);
  jb_string_destroy(&after.line);
  jb_string_destroy(&before.line);
  return status;
}

/* --- DTR left raised on a closed port --- */

enum { UPTIME, WDT_REBOOT, SEQ, CHATTER_FIELDS };
static const char *const chatter_names[] = {"uptime_ms", "wdt_reboot", "seq"};
#define CHATTER_PREFIX "JHDTR "

/* The newest chatter line of a window, by its uptime. */
typedef struct {
  int64_t values[CHATTER_FIELDS];
  bool found;
  jh_verify_result_t *result; /* Fails at a value int() refuses. */
} chatter_t;

/* Whitespace of bytes.strip(), and also of str.split() with \x1c to \x1f. */
static bool strip_space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
static bool split_space(char c) {
  return strip_space(c) || (c >= '\x1c' && c <= '\x1f');
}

static jb_json_span_t strip(jb_json_span_t text) {
  while (text.length != 0 && strip_space(text.data[0])) {
    ++text.data;
    --text.length;
  }
  while (text.length != 0 && strip_space(text.data[text.length - 1]))
    --text.length;
  return text;
}

/* The next whitespace-separated token of text from *at on. */
static bool next_token(jb_json_span_t text, size_t *at, jb_json_span_t *token) {
  while (*at < text.length && split_space(text.data[*at]))
    ++*at;
  const size_t begin = *at;
  while (*at < text.length && !split_space(text.data[*at]))
    ++*at;
  *token = (jb_json_span_t){text.data + begin, *at - begin};
  return token->length != 0;
}

/* The key and value of a key=value token; false without "=". */
static bool split_pair(jb_json_span_t token, jb_json_span_t *key,
                       jb_json_span_t *value) {
  const char *equal = memchr(token.data, '=', token.length);
  if (equal == NULL)
    return false;
  *key = (jb_json_span_t){token.data, (size_t)(equal - token.data)};
  *value = (jb_json_span_t){equal + 1, token.length - key->length - 1u};
  return true;
}

/* The value of the last token of key in text between from and to, or
 * value. */
static jb_json_span_t value_of(jb_json_span_t text, size_t from, size_t to,
                               jb_json_span_t key, jb_json_span_t value) {
  jb_json_span_t token, name, found;
  text.length = to;
  while (next_token(text, &from, &token))
    if (split_pair(token, &name, &found) && same_span(name, key))
      value = found;
  return value;
}

static size_t chatter_field(jb_json_span_t key) {
  size_t i = 0;
  while (i < CHATTER_FIELDS && !same_text(key, chatter_names[i]))
    ++i;
  return i;
}

/* int() of the last value of every key, in the order of the first token of
 * each key, as Python converted the fields once the three were present. The
 * first value int() refuses goes to *bad and ends the scan. */
static void chatter_values(jb_json_span_t text, int64_t *values,
                           jb_json_span_t *bad) {
  const size_t start = strlen(CHATTER_PREFIX);
  const jb_json_span_t none = {NULL, 0};
  size_t at = start;
  jb_json_span_t token, key, value;
  *bad = none;
  while (bad->data == NULL && next_token(text, &at, &token)) {
    const size_t begin = (size_t)(token.data - text.data);
    if (!split_pair(token, &key, &value) ||
        value_of(text, start, begin, key, none).data != NULL)
      continue;
    value = value_of(text, at, text.length, key, value);
    int64_t number = 0;
    const size_t field = chatter_field(key);
    if (!jh_verify_int(value, &number))
      *bad = value;
    else if (field < CHATTER_FIELDS)
      values[field] = number;
  }
}

/* A key=value value that int() refuses ends the run, as ValueError did. */
static hal_status_t refuse(jh_verify_result_t *result, jb_json_span_t value) {
  hal_status_t status =
      jh_verify_fail(result, "invalid literal for int() with base 10: ");
  jb_string_t text = {0};
  if (status == HAL_OK)
    status = jb_string_init(&text, jb_heap_allocator());
  /* Bytes beyond ASCII decoded with errors="replace". */
  for (size_t i = 0; i < value.length && status == HAL_OK; ++i)
    status = (unsigned char)value.data[i] < 0x80u
                 ? jb_string_append(&text, &value.data[i], 1)
                 : jb_string_append(&text, "\xef\xbf\xbd", 3);
  if (status == HAL_OK)
    status = jh_python_repr_append(&result->message, jh_string_span(&text));
  jb_string_destroy(&text);
  return status;
}

static bool all_fields(jb_json_span_t text) {
  const jb_json_span_t none = {NULL, 0};
  for (size_t i = 0; i < CHATTER_FIELDS; ++i)
    if (value_of(text, strlen(CHATTER_PREFIX), text.length,
                 jh_span(chatter_names[i]), none)
            .data == NULL)
      return false;
  return true;
}

/* A line that starts with JHDTR after bytes.strip(): tokens without "=" are
 * skipped, the last value of a key wins, other keys may come too. */
static hal_status_t take_chatter(void *context, const jb_string_t *line,
                                 bool *done) {
  chatter_t *chatter = context;
  const jb_json_span_t text = strip(jh_string_span(line));
  *done = false;
  if (text.length < strlen(CHATTER_PREFIX) ||
      memcmp(text.data, CHATTER_PREFIX, strlen(CHATTER_PREFIX)) != 0 ||
      !all_fields(text))
    return HAL_OK;
  int64_t values[CHATTER_FIELDS] = {0};
  jb_json_span_t bad;
  chatter_values(text, values, &bad);
  if (bad.data != NULL) {
    *done = true;
    return refuse(chatter->result, bad);
  }
  if (!chatter->found || values[UPTIME] >= chatter->values[UPTIME])
    memcpy(chatter->values, values, sizeof values);
  chatter->found = true;
  return HAL_OK;
}

/* Collect the chatter lines of window_ms and keep the newest one. */
static hal_status_t read_chatter(jh_verify_session_t *session,
                                 uint32_t window_ms, chatter_t *chatter,
                                 jh_verify_result_t *result) {
  jb_string_t line = {0};
  const jh_verify_watch_t watch = {.take = take_chatter, .context = chatter};
  chatter->found = false;
  chatter->result = result;
  hal_status_t status = jb_string_init(&line, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_verify_watch(session, jh_verify_now(session), window_ms, &watch,
                             &line);
  jb_string_destroy(&line);
  if (status != HAL_ETIMEOUT)
    return status;
  if (chatter->found)
    return HAL_OK;
  return jh_verify_stop(
      result, HAL_ETIMEOUT,
      "no JHDTR chatter line received - the device likely reset");
}

static hal_status_t hangup(jh_verify_session_t *session, bool enabled,
                           jh_verify_result_t *result) {
  const hal_status_t status = jh_verify_set_hangup(session, enabled);
  if (status != HAL_EUNSUPPORTED)
    return status;
  return jh_verify_stop(result, status,
                        "this host cannot keep DTR raised on a closed port; "
                        "--dtr-stuck-ms 0 skips the check");
}

/* Chatter mode, then the port closed with DTR left raised. */
static hal_status_t enter_stuck(jh_verify_session_t *session, chatter_t *before,
                                jh_verify_result_t *result) {
  hal_status_t status = reopen(session, GAP_MS, result);
  if (status == HAL_OK)
    status = jh_verify_send(session, "JH:DTRSTUCK\n", result);
  if (status == HAL_OK)
    status = read_chatter(session, CHATTER_BEFORE_MS, before, result);
  if (jh_verify_passing(status, result) && before->values[WDT_REBOOT] != 0)
    return jh_verify_fail(result, "device reports a watchdog reboot before "
                                  "the phase");
  return jh_verify_passing(status, result) ? hangup(session, false, result)
                                           : status;
}

/* after >= before + delta without overflow of the sum. */
static bool reached(int64_t before, int64_t delta, int64_t after) {
  if (delta >= 0)
    return before <= INT64_MAX - delta && after >= before + delta;
  return before < INT64_MIN - delta || after >= before + delta;
}

static hal_status_t check_uptime(const jh_verify_options_t *options,
                                 const chatter_t *before,
                                 const chatter_t *after,
                                 jh_verify_result_t *result) {
  if (after->values[WDT_REBOOT] != 0)
    return jh_verify_fail(result, "watchdog reset during the DTR-stuck "
                                  "window");
  if (reached(before->values[UPTIME],
              (int64_t)options->dtr_stuck_ms - CHATTER_SLACK_MS,
              after->values[UPTIME]))
    return HAL_OK;
  char text[96];
  (void)snprintf(text, sizeof text,
                 "uptime went from %" PRId64 " to %" PRId64
                 " ms - the device reset",
                 before->values[UPTIME], after->values[UPTIME]);
  return jh_verify_fail(result, text);
}

static hal_status_t add_stuck(jh_verify_result_t *result,
                              const jh_verify_options_t *options,
                              const chatter_t *before, const chatter_t *after,
                              uint32_t echo_ms) {
  static const char *const names[] = {"stuck_ms", "uptime_before_ms",
                                      "uptime_after_ms", "echo_after_ms"};
  const int64_t values[] = {options->dtr_stuck_ms, before->values[UPTIME],
                            after->values[UPTIME], echo_ms};
  return jh_verify_add_group(result, "dtr_stuck_uptime", names, values,
                             COUNTOF(values));
}

static hal_status_t leave_stuck(jh_verify_session_t *session,
                                const jh_verify_options_t *options,
                                const chatter_t *before, chatter_t *after,
                                jh_verify_result_t *result) {
  hal_status_t status = reopen(session, options->dtr_stuck_ms, result);
  if (status == HAL_OK)
    status = hangup(session, true, result);
  if (status == HAL_OK)
    status = read_chatter(session, CHATTER_AFTER_MS, after, result);
  if (jh_verify_passing(status, result))
    status = check_uptime(options, before, after, result);
  if (jh_verify_passing(status, result))
    status = jh_verify_write(session, "JH:ECHO\n", 8);
  /* Back in echo mode the transport must be fully usable again. */
  if (jh_verify_passing(status, result))
    status = reopen(session, 0, result);
  uint32_t echo_ms = 0;
  const phase_t recovery = {NULL, RECOVERY_BYTES, 4, 0, RECOVERY_TIMEOUT_MS};
  if (jh_verify_passing(status, result))
    status = echo_phase(session, &recovery, &echo_ms, result);
  return jh_verify_passing(status, result)
             ? add_stuck(result, options, before, after, echo_ms)
             : status;
}

static hal_status_t stuck_phase(jh_verify_session_t *session,
                                const jh_verify_options_t *options,
                                jh_verify_result_t *result) {
  chatter_t before = {0}, after = {0};
  hal_status_t status = enter_stuck(session, &before, result);
  if (jh_verify_passing(status, result))
    status = leave_stuck(session, options, &before, &after, result);
  return status;
}

static hal_status_t run(jh_verify_session_t *session,
                        const jh_verify_options_t *options,
                        jh_verify_result_t *result) {
  hal_status_t status = echo_phases(session, options, result);
  if (jh_verify_passing(status, result) && options->identity)
    status = identity_phase(session, options, result);
  if (jh_verify_passing(status, result) && options->dtr_stuck_ms != 0)
    status = stuck_phase(session, options, result);
  return status;
}

const jh_verify_fixture_t jh_verify_usb_cdc_echo = {
    .name = "rp_usb_cdc_echo",
    .accepted = JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_TIMEOUT |
                JH_VERIFY_OPT_SIZE | JH_VERIFY_OPT_PAUSE |
                JH_VERIFY_OPT_DTR_STUCK | JH_VERIFY_OPT_IDENTITY,
    .required = JH_VERIFY_OPT_PORT,
    .timeout_ms = 20000u,
    .baud = 115200u,
    .size = 262144u,
    .pause_ms = 750u,
    .dtr_stuck_ms = 65000u,
    .usb_serial = true,
    .run = run,
};
