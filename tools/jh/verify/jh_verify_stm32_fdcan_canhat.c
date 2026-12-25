/* tests/hardware/stm32_fdcan_canhat: the CAN-FD HAT fixture runs its checks
 * once after reset and repeats the report every two seconds over the
 * ST-LINK virtual COM port: a begin line with the totals, one line per check
 * ("JHCANHAT <name> <PASS|FAIL|SKIP> <detail>") and an end line. The ST-LINK
 * may still hold reports of the image before an upload and hands them over
 * in one burst, so the verifier waits for QUIET_MS of silence first, then
 * judges the next complete report. The shared-bus check is skipped when
 * CN5-CN7 are not wired together; --require-bus fails that skip. */
#include "jh_failure.h"
#include "jh_python_repr.h"
#include "jh_verify.h"
#include <string.h>

/* The live image reports every 2 s; a stale burst has no gap. */
#define QUIET_MS 500u
#define SEEN_LINES 20u

static const char begin_pattern[] =
    "(?s).*?JHCANHAT begin count=(\\d+) pass=(\\d+) fail=(\\d+) skip=(\\d+).*";
static const char check_pattern[] =
    "(?s).*?JHCANHAT (\\S+) (PASS|FAIL|SKIP) ?(.*)";
static const char end_marker[] = "JHCANHAT end";

enum { PASS, FAIL, SKIP, RESULTS };
static const char *const result_names[] = {"PASS", "FAIL", "SKIP"};

typedef struct {
  jb_string_t name, detail;
  int result;
} check_t;

typedef struct {
  jh_verify_recent_t seen;
  jb_vector_t checks; /* check_t of the report since its begin line. */
  bool begun, done;
  int64_t count; /* Of the begin line. */
} probe_t;

static void clear_checks(probe_t *probe) {
  for (size_t i = 0; i < jb_vector_size(&probe->checks); ++i) {
    check_t *check = jb_vector_at(&probe->checks, i);
    jb_string_destroy(&check->name);
    jb_string_destroy(&check->detail);
  }
  jb_vector_clear(&probe->checks);
}

/* One check line: its name and stripped detail, decoded. */
static hal_status_t add_check(probe_t *probe, const jb_json_span_t *groups) {
  check_t check = {.result = groups[1].data[0] == 'P'   ? PASS
                             : groups[1].data[0] == 'F' ? FAIL
                                                        : SKIP};
  jb_json_span_t detail = {0};
  hal_status_t status = jb_string_init(&check.name, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&check.detail, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_python_decode(groups[0], false, &check.name);
  if (status == HAL_OK)
    status = jh_python_decode(groups[2], false, &check.detail);
  if (status == HAL_OK &&
      jh_python_strip(jh_string_span(&check.detail), &detail))
    status = jb_string_assign(&check.detail, detail.data, detail.length);
  if (status == HAL_OK)
    status = jb_vector_append(&probe->checks, &check, 1);
  if (status != HAL_OK) {
    jb_string_destroy(&check.name);
    jb_string_destroy(&check.detail);
  }
  return status;
}

static bool ends_report(jb_json_span_t text) {
  const size_t length = strlen(end_marker);
  return text.length >= length &&
         memcmp(text.data + text.length - length, end_marker, length) == 0;
}

/* A line of the report: the begin line starts it over, a check line adds to
 * it and the end line completes it. Lines before the first begin line belong
 * to a report joined in the middle. */
static hal_status_t take_report_line(probe_t *probe, jb_json_span_t text) {
  jb_json_span_t groups[4];
  bool matched = false;
  hal_status_t status =
      jh_verify_fullmatch(begin_pattern, text, groups, 4, &matched);
  if (status == HAL_OK && matched) {
    /* A count past int64_t cannot match the checks either. */
    if (jh_verify_integers(groups, 1, &probe->count) != HAL_OK)
      probe->count = INT64_MAX;
    probe->begun = true;
    clear_checks(probe);
    return HAL_OK;
  }
  if (status != HAL_OK || !probe->begun)
    return status;
  if (ends_report(text)) {
    probe->done = true;
    return HAL_OK;
  }
  status = jh_verify_fullmatch(check_pattern, text, groups, 3, &matched);
  return status == HAL_OK && matched ? add_check(probe, groups) : status;
}

static hal_status_t take(void *context, const jb_string_t *line, bool *done) {
  probe_t *probe = context;
  const jb_json_span_t text = jh_verify_trim(line);
  if (!jh_verify_search(text, "JHCANHAT", NULL))
    return HAL_OK;
  hal_status_t status = jh_verify_recent_add(&probe->seen, text);
  if (status == HAL_OK)
    status = take_report_line(probe, text);
  *done = probe->done;
  return status;
}

static void problem(jh_verify_result_t *result, hal_status_t *status) {
  if (result->outcome == JH_VERIFY_FAIL)
    jh_put(&result->message, status, "; ");
  result->outcome = JH_VERIFY_FAIL;
}

static void check_count(const probe_t *probe, jh_verify_result_t *result,
                        hal_status_t *status) {
  const size_t checks = jb_vector_size(&probe->checks);
  if (probe->count >= 0 && (uint64_t)probe->count == checks)
    return;
  problem(result, status);
  jh_put(&result->message, status, "report has ");
  jh_put_int64(&result->message, status, (int64_t)checks);
  jh_put(&result->message, status, " checks, begin line says ");
  jh_put_int64(&result->message, status, probe->count);
}

/* The failed checks, and the shared bus when --require-bus asks for it. */
static void check_results(const probe_t *probe, bool require_bus,
                          jh_verify_result_t *result, hal_status_t *status) {
  const check_t *bus = NULL;
  for (size_t i = 0; i < jb_vector_size(&probe->checks); ++i) {
    const check_t *check = jb_vector_const_at(&probe->checks, i);
    if (bus == NULL && jb_string_size(&check->name) == strlen("shared_bus") &&
        memcmp(jb_string_data(&check->name), "shared_bus",
               jb_string_size(&check->name)) == 0)
      bus = check;
    if (check->result != FAIL)
      continue;
    problem(result, status);
    jh_put_span(&result->message, status, jh_string_span(&check->name));
    jh_put(&result->message, status, ": ");
    jh_put_span(&result->message, status, jh_string_span(&check->detail));
  }
  if (require_bus && (bus == NULL || bus->result != PASS)) {
    problem(result, status);
    jh_put(&result->message, status,
           "shared_bus did not pass and --require-bus is set");
  }
}

/* The totals, then each check as "<name> <result> <detail>". */
static hal_status_t add_values(const probe_t *probe,
                               jh_verify_result_t *result) {
  static const char *const totals[] = {"pass", "fail", "skip"};
  int64_t counts[RESULTS] = {0};
  jb_vector_t lines = {0};
  hal_status_t status =
      jb_vector_init(&lines, sizeof(jb_string_t), jb_heap_allocator());
  for (size_t i = 0; i < jb_vector_size(&probe->checks) && status == HAL_OK;
       ++i) {
    const check_t *check = jb_vector_const_at(&probe->checks, i);
    jb_string_t text = {0};
    ++counts[check->result];
    status = jb_string_init(&text, jb_heap_allocator());
    jh_put_span(&text, &status, jh_string_span(&check->name));
    jh_put(&text, &status, " ");
    jh_put(&text, &status, result_names[check->result]);
    if (jb_string_size(&check->detail) != 0)
      jh_put(&text, &status, " ");
    jh_put_span(&text, &status, jh_string_span(&check->detail));
    if (status == HAL_OK)
      status = jb_vector_append(&lines, &text, 1);
    if (status != HAL_OK)
      jb_string_destroy(&text);
  }
  for (size_t i = 0; i < RESULTS && status == HAL_OK; ++i)
    status = jh_verify_add_number(result, totals[i], counts[i]);
  if (status == HAL_OK)
    status = jh_verify_add_lines(result, "checks", &lines);
  for (size_t i = 0; i < jb_vector_size(&lines); ++i)
    jb_string_destroy(jb_vector_at(&lines, i));
  jb_vector_destroy(&lines);
  return status;
}

static hal_status_t judge(const probe_t *probe,
                          const jh_verify_options_t *options,
                          jh_verify_result_t *result) {
  hal_status_t status = add_values(probe, result);
  check_count(probe, result, &status);
  check_results(probe, options->require_bus, result, &status);
  return status;
}

static hal_status_t timed_out(const probe_t *probe,
                              jh_verify_result_t *result) {
  hal_status_t status =
      jh_append(&result->message, "no complete report; seen: ");
  jh_verify_recent_put(&result->message, &status, &probe->seen, SEEN_LINES);
  return status != HAL_OK ? status : HAL_ETIMEOUT;
}

static hal_status_t run(jh_verify_session_t *session,
                        const jh_verify_options_t *options,
                        jh_verify_result_t *result) {
  probe_t probe = {0};
  const uint32_t started = jh_verify_now(session);
  const jh_verify_watch_t watch = {.take = take, .context = &probe};
  jb_string_t line = {0};
  hal_status_t status = jh_verify_recent_init(&probe.seen, SEEN_LINES);
  if (status == HAL_OK)
    status =
        jb_vector_init(&probe.checks, sizeof(check_t), jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&line, jb_heap_allocator());
  if (status == HAL_OK)
    status =
        jh_verify_wait_quiet(session, started, options->timeout_ms, QUIET_MS);
  if (status == HAL_OK)
    status =
        jh_verify_watch(session, started, options->timeout_ms, &watch, &line);
  if (status == HAL_OK)
    status = judge(&probe, options, result);
  else if (status == HAL_ETIMEOUT)
    status = timed_out(&probe, result);
  jb_string_destroy(&line);
  clear_checks(&probe);
  jb_vector_destroy(&probe.checks);
  jh_verify_recent_destroy(&probe.seen);
  return status;
}

const jh_verify_fixture_t jh_verify_stm32_fdcan_canhat = {
    .name = "stm32_fdcan_canhat",
    .accepted =
        JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_TIMEOUT | JH_VERIFY_OPT_REQUIRE_BUS,
    .required = JH_VERIFY_OPT_PORT,
    .timeout_ms = 30000u,
    .baud = 115200u,
    .run = run,
};
