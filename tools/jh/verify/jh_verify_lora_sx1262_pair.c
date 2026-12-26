/* tests/hardware/lora_sx1262, raw packets: two radios run example 27, the
 * initiator sends a ping every few seconds and the responder answers it. A
 * complete exchange is a sequence both radios sent and received. The
 * responder also reports its DIO1 diagnostics and a sleep/wake probe every 10
 * sequences and a radio reinitialization every 20. */
#include "jh_failure.h"
#include "jh_verify.h"
#include <jb/map.h>

enum { PING_TX, PING_RX, REPLY_TX, REPLY_RX, PACKETS };
#define COMPLETE ((1u << PACKETS) - 1u)

/* A number of a line: its name before the digits in a problem, and the range
 * of the type the firmware prints. */
typedef struct {
  const char *name;
  int64_t minimum, maximum;
} number_t;

static const number_t signals[] = {{"sequence ", 0, UINT32_MAX},
                                   {"RSSI ", INT32_MIN, INT32_MAX},
                                   {"SNR ", INT32_MIN, INT32_MAX}};
static const number_t counters[] = {{"sequence ", 0, UINT32_MAX},
                                    {"irq ", 0, UINT32_MAX},
                                    {"callbacks ", 0, UINT32_MAX},
                                    {"cancelled ", 0, UINT32_MAX}};
#define LINE_GROUPS COUNTOF(counters)

/* A line of one role: the text every such line holds, then a pattern whose
 * groups are the first count of numbers and after them the statuses. */
typedef struct {
  jh_verify_role_t role;
  const char *name, *marker, *pattern;
  const number_t *numbers;
  size_t count, statuses;
} event_t;

typedef struct {
  jb_json_span_t groups[LINE_GROUPS];
  int64_t numbers[LINE_GROUPS];
} fields_t;

#define NUMBER "(-?\\d+)"
#define PACKET(name)                                                           \
  "(?s).*?RX 'JHLORA1 " name " " NUMBER " .*RSSI=" NUMBER " dBm SNR=" NUMBER   \
  " dB.*"
static const event_t packets[PACKETS] = {
    {JH_VERIFY_INITIATOR, "TX ping", "TX ping sequence=",
     "(?s).*?TX ping sequence=" NUMBER ".*", signals, 1, 0},
    {JH_VERIFY_RESPONDER, "RX PING", "RX 'JHLORA1 PING ", PACKET("PING"),
     signals, 3, 0},
    {JH_VERIFY_RESPONDER, "TX reply", "TX reply sequence=",
     "(?s).*?TX reply sequence=" NUMBER ".*", signals, 1, 0},
    {JH_VERIFY_INITIATOR, "RX PONG", "RX 'JHLORA1 PONG ", PACKET("PONG"),
     signals, 3, 0},
};
#undef PACKET

enum { SLEEP_WAKE, REINITIALIZE, DIAGNOSTICS, PROBES };
static const char *const probe_names[PROBES] = {"sleepWake", "reinitialize",
                                                "asyncDiagnostics"};
static const event_t probes[PROBES] = {
    {JH_VERIFY_RESPONDER, "sleep/wake", "Sleep/wake sequence=",
     "(?s).*?Sleep/wake sequence=" NUMBER " sleep=(HAL_[A-Z]+) "
     "wake=(HAL_[A-Z]+).*",
     counters, 1, 2},
    {JH_VERIFY_RESPONDER, "reinitialize", "Reinitialize sequence=",
     "(?s).*?Reinitialize sequence=" NUMBER " status=(HAL_[A-Z]+).*", counters,
     1, 1},
    {JH_VERIFY_RESPONDER, "async diagnostics", "Async diagnostics sequence=",
     "(?s).*?Async diagnostics sequence=" NUMBER " irq=" NUMBER " "
     "callbacks=" NUMBER " cancelled=" NUMBER ".*",
     counters, 4, 0},
};
#undef NUMBER
static const char loop_marker[] = "Async DIO1 event loop enabled";

typedef struct {
  int64_t min, max;
} range_t;

typedef struct {
  jb_map_t sequences;   /* int64_t to unsigned, a bit for each packets[]. */
  jb_vector_t problems; /* Texts, each once. */
  size_t received;      /* Packets with RSSI and SNR. */
  range_t rssi, snr;
  bool reported; /* Some line of the example came. */
  bool ready[JH_VERIFY_ROLES], passed[PROBES];
} radios_t;

/* Match line against event when it comes from the role of the event. A number
 * out of range is a problem and no match: saturated sequences would match
 * each other. */
static hal_status_t match_event(const event_t *event, jh_verify_role_t role,
                                jb_json_span_t line, radios_t *radios,
                                fields_t *fields, bool *matched) {
  *matched = false;
  if (!jh_verify_search(line, event->marker, NULL))
    return HAL_OK;
  radios->reported = true;
  if (role != event->role)
    return HAL_OK;
  hal_status_t status =
      jh_verify_fullmatch(event->pattern, line, fields->groups,
                          event->count + event->statuses, matched);
  for (size_t i = 0; i < event->count && *matched; ++i) {
    const number_t *number = &event->numbers[i];
    int64_t *value = &fields->numbers[i];
    *matched = jh_verify_int(fields->groups[i], value) &&
               *value >= number->minimum && *value <= number->maximum;
    if (!*matched)
      jh_verify_out_of_range(&radios->problems, &status, role, event->name,
                             number->name, fields->groups[i]);
  }
  return status;
}

static void widen(range_t *range, int64_t value, bool first) {
  if (first || value < range->min)
    range->min = value;
  if (first || value > range->max)
    range->max = value;
}

static hal_status_t take_packet(radios_t *radios, size_t index,
                                jh_verify_role_t role, jb_json_span_t line) {
  fields_t fields;
  bool matched = false;
  hal_status_t status =
      match_event(&packets[index], role, line, radios, &fields, &matched);
  if (status != HAL_OK || !matched)
    return status;
  const int64_t *values = fields.numbers;
  if (packets[index].count == COUNTOF(signals)) {
    widen(&radios->rssi, values[1], radios->received == 0);
    widen(&radios->snr, values[2], radios->received == 0);
    ++radios->received;
  } else {
    /* The firmware prints a TX line from its event loop. The marker of the
     * loop comes once at boot, mostly before the ports are read. */
    radios->ready[role] = true;
  }
  void *found = NULL;
  status = jb_map_find(&radios->sequences, &values[0], &found);
  unsigned seen = 1u << index;
  if (status == HAL_OK)
    seen |= *(const unsigned *)found;
  return status == HAL_OK || status == HAL_ENOENT
             ? jb_map_upsert(&radios->sequences, &values[0], &seen)
             : status;
}

/* The last line of a probe decides. */
static hal_status_t take_probe(radios_t *radios, size_t index,
                               jh_verify_role_t role, jb_json_span_t line) {
  const event_t *probe = &probes[index];
  fields_t fields;
  bool matched = false;
  const hal_status_t status =
      match_event(probe, role, line, radios, &fields, &matched);
  if (status != HAL_OK || !matched)
    return status;
  bool passed = true;
  for (size_t i = 1; i < probe->count + probe->statuses; ++i)
    passed = passed && (i < probe->count ? fields.numbers[i] > 0
                                         : jh_span_equal(fields.groups[i],
                                                         jh_span("HAL_OK")));
  radios->passed[index] = passed;
  return HAL_OK;
}

static hal_status_t take(void *context, jh_verify_role_t role,
                         jb_json_span_t line) {
  radios_t *radios = context;
  hal_status_t status = HAL_OK;
  for (size_t i = 0; i < PACKETS && status == HAL_OK; ++i)
    status = take_packet(radios, i, role, line);
  for (size_t i = 0; i < PROBES && status == HAL_OK; ++i)
    status = take_probe(radios, i, role, line);
  if (jh_verify_search(line, loop_marker, NULL))
    radios->reported = radios->ready[role] = true;
  return status;
}

static hal_status_t complete_sequences(const radios_t *radios,
                                       jb_vector_t *sequences) {
  jb_map_iter_t at;
  hal_status_t status = jb_map_first(&radios->sequences, &at);
  while (status == HAL_OK) {
    const void *sequence = NULL, *seen = NULL;
    status = jb_map_iter_get(&at, &sequence, &seen);
    if (status == HAL_OK && *(const unsigned *)seen == COMPLETE)
      status = jb_vector_append(sequences, sequence, 1);
    if (status == HAL_OK)
      status = jb_map_next(&at);
  }
  return status == HAL_ENOENT ? HAL_OK : status;
}

static hal_status_t add_values(const radios_t *radios,
                               const jb_vector_t *sequences,
                               jh_verify_result_t *result) {
  static const char *const bounds[] = {"min", "max"};
  const int64_t rssi[] = {radios->rssi.min, radios->rssi.max};
  const int64_t snr[] = {radios->snr.min, radios->snr.max};
  const size_t count = jb_vector_size(sequences);
  hal_status_t status =
      jh_verify_add_number(result, "completeExchanges", (int64_t)count);
  if (status == HAL_OK)
    status = jh_verify_add_integers(result, "completeSequences",
                                    jb_vector_const_data(sequences), count);
  for (size_t i = 0; i < PROBES && status == HAL_OK; ++i)
    status = jh_verify_add_number(result, probe_names[i], radios->passed[i]);
  if (status == HAL_OK)
    status = jh_verify_add_group(result, "asyncReady", NULL, NULL, 0);
  for (int role = 0; role < JH_VERIFY_ROLES && status == HAL_OK; ++role)
    status = jh_verify_add_number(result,
                                  jh_verify_role_name((jh_verify_role_t)role),
                                  radios->ready[role]);
  if (status == HAL_OK && radios->received != 0)
    status = jh_verify_add_group(result, "rssiDbm", bounds, rssi, 2);
  if (status == HAL_OK && radios->received != 0)
    status = jh_verify_add_group(result, "snrDb", bounds, snr, 2);
  return status;
}

static void require(jh_verify_result_t *result, hal_status_t *status,
                    bool passed, const char *text) {
  if (passed)
    return;
  jh_verify_problem(result, status);
  jh_put(&result->message, status, text);
}

static hal_status_t judge(const radios_t *radios, uint32_t minimum,
                          jh_verify_result_t *result) {
  jb_vector_t sequences = {0};
  hal_status_t status =
      jb_vector_init(&sequences, sizeof(int64_t), jb_heap_allocator());
  if (status == HAL_OK)
    status = complete_sequences(radios, &sequences);
  if (status == HAL_OK)
    status = add_values(radios, &sequences, result);
  jh_verify_problems(result, &status, "", &radios->problems);
  const size_t complete = jb_vector_size(&sequences);
  if (complete < minimum) {
    require(result, &status, false, "only ");
    jh_put_int64(&result->message, &status, (int64_t)complete);
    jh_put(&result->message, &status, " complete exchanges; expected ");
    jh_put_int64(&result->message, &status, minimum);
  }
  require(result, &status, radios->received != 0,
          "no RSSI/SNR packet metadata observed");
  require(result, &status, radios->passed[SLEEP_WAKE],
          "HAL_OK sleep/wake probe was not observed");
  require(result, &status, radios->passed[REINITIALIZE],
          "HAL_OK radio reinitialization was not observed");
  require(result, &status,
          radios->ready[JH_VERIFY_INITIATOR] &&
              radios->ready[JH_VERIFY_RESPONDER],
          "asynchronous DIO1 event loop was not enabled on both radios");
  require(result, &status, radios->passed[DIAGNOSTICS],
          "IRQ/callback/cancel diagnostics were not observed");
  jb_vector_destroy(&sequences);
  return status;
}

static hal_status_t run_pair(const jh_verify_pair_t *pair,
                             const jh_verify_options_t *options,
                             jh_verify_result_t *result) {
  radios_t radios = {0};
  hal_status_t status =
      jb_map_init(&radios.sequences, sizeof(int64_t), sizeof(unsigned),
                  jh_verify_compare_int64, NULL, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_list_init(&radios.problems);
  if (status == HAL_OK)
    status =
        jh_verify_pair_watch(pair, options->duration_ms, take, &radios, result);
  if (status == HAL_OK)
    status = radios.reported
                 ? judge(&radios, options->minimum, result)
                 : jh_verify_pair_silent(pair, "packet or probe line", result);
  jh_list_destroy(&radios.problems);
  jb_map_destroy(&radios.sequences);
  return status;
}

const jh_verify_fixture_t jh_verify_lora_sx1262_pair = {
    .name = "lora_sx1262_pair",
    .accepted = JH_VERIFY_OPT_PAIR,
    .baud = 115200u,
    .duration_ms = 75000u,
    .minimum = 5u,
    .run_pair = run_pair,
};
