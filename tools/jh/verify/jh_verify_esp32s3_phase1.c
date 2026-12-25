/* tests/hardware/esp32s3_phase1: the identity, cores, flash and PSRAM the
 * firmware reads from the chip of the Waveshare ESP32-S3-Zero, against the
 * target and board descriptors of --assembly. The firmware repeats its
 * report on the USB Serial/JTAG port; the first heartbeat of task0 is
 * judged. --report checks the first report of a capture, heartbeat or not. */
#include "jh_failure.h"
#include "jh_python_repr.h"
#include "jh_verify.h"
#include <string.h>

enum {
  PHASE,
  SEQUENCE,
  TARGET,
  BOARD,
  MODEL_MATCH,
  CORES,
  EXPECTED_CORES,
  FLASH,
  EXPECTED_FLASH,
  PSRAM_INITIALIZED,
  PSRAM,
  EXPECTED_PSRAM,
  STATUS,
  FIELDS
};
static const char *const names[] = {
    "phase", "sequence",       "target", "board",          "model_match",
    "cores", "expected_cores", "flash",  "expected_flash", "psram_initialized",
    "psram", "expected_psram", "status"};
#define TEXTS ((1u << PHASE) | (1u << TARGET) | (1u << BOARD) | (1u << STATUS))

#define U "(\\d+)"
#define S "([^ ]+)"
static const char pattern[] =
    "(?s).*?JH_ESP32_PHASE1 phase=" S " sequence=" U " target=" S " board=" S
    " model_match=" U " cores=" U " expected_cores=" U " flash=" U
    " expected_flash=" U " psram_initialized=" U " psram=" U
    " expected_psram=" U " status=(PASS|FAIL).*";
#undef S
#undef U

/* The target cores, the board flash and the board PSRAM. */
static const jh_verify_fact_t facts[] = {
    {false, {"architecture", "cores"}},
    {true, {"memory", "flash", "expectedBytes"}},
    {true, {"memory", "psram", "sizeBytes"}},
    {false, {NULL}}};

typedef struct {
  jb_string_t text; /* The decoded line the texts point into. */
  jb_json_span_t texts[FIELDS];
  int64_t numbers[FIELDS];
} heartbeat_t;

static bool is_text(size_t field) { return ((TEXTS >> field) & 1u) != 0; }

static bool same_text(jb_json_span_t a, jb_json_span_t b) {
  return a.length == b.length && memcmp(a.data, b.data, a.length) == 0;
}

/* The fields of a report line, decoded as the Python verifier did. */
static hal_status_t parse(jb_json_span_t line, heartbeat_t *report,
                          bool *matched) {
  jb_json_span_t groups[FIELDS];
  hal_status_t status = jh_python_decode(line, false, &report->text);
  if (status == HAL_OK)
    status = jh_verify_fullmatch(pattern, jh_string_span(&report->text), groups,
                                 FIELDS, matched);
  for (size_t i = 0; i < FIELDS && status == HAL_OK && *matched; ++i) {
    report->texts[i] = groups[i];
    /* A number past int64_t is no report. */
    *matched = is_text(i) ||
               jh_verify_integers(&groups[i], 1, &report->numbers[i]) == HAL_OK;
  }
  return status;
}

static bool is_heartbeat(const heartbeat_t *report) {
  return same_text(report->texts[PHASE], jh_span("task0")) &&
         report->numbers[SEQUENCE] >= 1;
}

/* The report the descriptors of --assembly expect, for the sequence of
 * report. */
static void expected(const heartbeat_t *report,
                     const jh_verify_options_t *options, heartbeat_t *wanted) {
  const int64_t cores = options->facts[0], flash = options->facts[1],
                psram = options->facts[2];
  const int64_t numbers[FIELDS] = {[SEQUENCE] = report->numbers[SEQUENCE],
                                   [MODEL_MATCH] = 1,
                                   [CORES] = cores,
                                   [EXPECTED_CORES] = cores,
                                   [FLASH] = flash,
                                   [EXPECTED_FLASH] = flash,
                                   [PSRAM_INITIALIZED] = 1,
                                   [PSRAM] = psram,
                                   [EXPECTED_PSRAM] = psram};
  memcpy(wanted->numbers, numbers, sizeof numbers);
  wanted->texts[PHASE] = jh_span("task0");
  wanted->texts[TARGET] = options->assembly_target;
  wanted->texts[BOARD] = options->assembly_board;
  wanted->texts[STATUS] = jh_span("PASS");
}

static bool same_report(const heartbeat_t *a, const heartbeat_t *b) {
  for (size_t i = 0; i < FIELDS; ++i)
    if (is_text(i) ? !same_text(a->texts[i], b->texts[i])
                   : a->numbers[i] != b->numbers[i])
      return false;
  return true;
}

/* The report as a Python dict. */
static void put_report(jb_string_t *out, hal_status_t *status,
                       const heartbeat_t *report) {
  for (size_t i = 0; i < FIELDS; ++i) {
    jh_put(out, status, i != 0 ? ", '" : "{'");
    jh_put(out, status, names[i]);
    jh_put(out, status, "': ");
    if (!is_text(i))
      jh_put_int64(out, status, report->numbers[i]);
    else if (*status == HAL_OK)
      *status = jh_python_repr_append(out, report->texts[i]);
  }
  jh_put(out, status, "}");
}

static hal_status_t add_report(jh_verify_result_t *result,
                               const heartbeat_t *report) {
  hal_status_t status = HAL_OK;
  for (size_t i = 0; i < FIELDS && status == HAL_OK; ++i)
    status = is_text(i)
                 ? jh_verify_add_text(result, names[i], report->texts[i])
                 : jh_verify_add_number(result, names[i], report->numbers[i]);
  return status;
}

static hal_status_t validate(const heartbeat_t *report,
                             const jh_verify_options_t *options,
                             jh_verify_result_t *result) {
  heartbeat_t wanted = {0};
  expected(report, options, &wanted);
  hal_status_t status = HAL_OK;
  if (report->numbers[SEQUENCE] < 1) {
    status = jh_verify_fail(result, "invalid task0 heartbeat sequence: ");
    put_report(&result->message, &status, report);
  } else if (!same_report(report, &wanted)) {
    status = jh_verify_fail(result, "hardware contract mismatch: expected=");
    put_report(&result->message, &status, &wanted);
    jh_put(&result->message, &status, ", actual=");
    put_report(&result->message, &status, report);
  }
  return status;
}

static hal_status_t take(void *context, const jb_string_t *line, bool *done) {
  heartbeat_t *report = context;
  bool matched = false;
  const hal_status_t status = parse(jh_string_span(line), report, &matched);
  *done = status == HAL_OK && matched && is_heartbeat(report);
  return status;
}

static hal_status_t run(jh_verify_session_t *session,
                        const jh_verify_options_t *options,
                        jh_verify_result_t *result) {
  heartbeat_t report = {0};
  const jh_verify_watch_t watch = {
      .take = take, .context = &report, .reopen = true};
  jb_string_t line = {0};
  hal_status_t status = jb_string_init(&report.text, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&line, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_verify_watch(session, jh_verify_now(session),
                             options->timeout_ms, &watch, &line);
  if (status == HAL_OK)
    status = add_report(result, &report);
  if (status == HAL_OK)
    status = validate(&report, options, result);
  else if (status == HAL_ETIMEOUT &&
           jh_append(&result->message,
                     "no JH_ESP32_PHASE1 heartbeat of task0") != HAL_OK)
    status = HAL_ENOMEM;
  jb_string_destroy(&line);
  jb_string_destroy(&report.text);
  return status;
}

/* The first report of capture, line by line. */
static hal_status_t first_report(jb_json_span_t capture, heartbeat_t *report,
                                 bool *matched) {
  hal_status_t status = HAL_OK;
  *matched = false;
  for (size_t at = 0; at < capture.length && status == HAL_OK && !*matched;) {
    const char *feed = memchr(capture.data + at, '\n', capture.length - at);
    const size_t end =
        feed != NULL ? (size_t)(feed - capture.data) + 1u : capture.length;
    status =
        parse((jb_json_span_t){capture.data + at, end - at}, report, matched);
    at = end;
  }
  return status;
}

/* The heartbeat classification, what the descriptors expect and the
 * report, then its verdict. */
static hal_status_t add_replay(const heartbeat_t *report,
                               const jh_verify_options_t *options,
                               jh_verify_result_t *result) {
  static const char *const counts[] = {"cores", "flash", "psram"};
  hal_status_t status =
      jh_verify_add_number(result, "heartbeat", is_heartbeat(report));
  if (status == HAL_OK)
    status = jh_verify_add_group(result, "expected", NULL, NULL, 0);
  if (status == HAL_OK)
    status = jh_verify_add_text(result, "target", options->assembly_target);
  if (status == HAL_OK)
    status = jh_verify_add_text(result, "board", options->assembly_board);
  if (status == HAL_OK)
    status = jh_verify_add_group(result, "expected", counts, options->facts, 3);
  if (status == HAL_OK)
    status = jh_verify_add_group(result, "report", NULL, NULL, 0);
  return status != HAL_OK ? status : add_report(result, report);
}

static hal_status_t replay(jb_json_span_t capture,
                           const jh_verify_options_t *options,
                           jh_verify_result_t *result) {
  heartbeat_t report = {0};
  bool matched = false;
  hal_status_t status = jb_string_init(&report.text, jb_heap_allocator());
  if (status == HAL_OK)
    status = first_report(capture, &report, &matched);
  if (status == HAL_OK && !matched)
    status = HAL_ENOENT;
  if (status == HAL_OK)
    status = add_replay(&report, options, result);
  if (status == HAL_OK)
    status = validate(&report, options, result);
  jb_string_destroy(&report.text);
  return status;
}

const jh_verify_fixture_t jh_verify_esp32s3_phase1 = {
    .name = "esp32s3_phase1",
    .accepted = JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_REPORT |
                JH_VERIFY_OPT_TIMEOUT | JH_VERIFY_OPT_ROOT |
                JH_VERIFY_OPT_ASSEMBLY,
    .required = JH_VERIFY_OPT_ROOT | JH_VERIFY_OPT_ASSEMBLY,
    .timeout_ms = 30000u,
    .baud = 115200u,
    .keep_lines_low = true,
    .wait_for_port = true,
    .facts = facts,
    .run = run,
    .replay = replay,
};
