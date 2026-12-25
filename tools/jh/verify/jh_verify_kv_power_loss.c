/* tests/hardware/rp_kv_power_loss: the firmware injects power loss at each
 * step of a KV commit and reports the recovered state and the flash timing
 * of one append and one compaction. */
#include "jh_failure.h"
#include "jh_verify.h"
#include <inttypes.h>
#include <jb/array.h>
#include <stdio.h>
#include <string.h>

#define S "(-?\\d+)"
#define U "(\\d+)"
static const char pattern[] =
    "JHKV4 target=(rp2040|rp2350-arm) "
    "invalidate=" S "/" U " body=" S "/" U " "
    "verify=" S "/" U " publish=" S "/" U " "
    "torn=" S "/" U " programmed=" S "/" U " "
    "deferred=" S "/" U "/" U " "
    "readthrough=" S "/" S "/" U "/" S "/" U "/" S "/" S "/" U "/" S "/" U "/" U
    "/" S "/" S "/" U "/" S "/" U "/" U " "
    "timing=" S "/" U "/" U "/" U "\n";
#undef S
#undef U

/* Recovery results the firmware must report, in pattern order. */
static const int64_t expected[] = {
    -4, 100, -4, 100, -4, 100, -4, 200, -4, 100, -4, 200, 1,  11, 22, 1,
    -2, 0,   -2, 0,   1,  1,   20, 1,   4,  1,   1,  1,   20, 1,  4,  1};
#define TIMING_COUNT 4u
#define GROUP_COUNT (1u + COUNTOF(expected) + TIMING_COUNT)

/* A log commit programs a page or two; a compaction into the prepared bank
 * programs the pages holding data. Both stay far below one sector erase. */
#define APPEND_LIMIT_US 10000
#define COMPACT_LIMIT_US 20000
#define SETTLE_MS 300u

static void put_values(jb_string_t *out, hal_status_t *status,
                       const int64_t *values) {
  jh_put(out, status, "(");
  for (size_t i = 0; i < COUNTOF(expected); ++i) {
    if (i > 0)
      jh_put(out, status, ", ");
    jh_put_int64(out, status, values[i]);
  }
  jh_put(out, status, ")");
}

static hal_status_t mismatch(jh_verify_result_t *result, jb_json_span_t target,
                             const char *wanted, const int64_t *values) {
  jb_string_t *out = &result->message;
  hal_status_t status =
      jh_verify_fail(result, "KV recovery mismatch: target='");
  jh_put_span(out, &status, target);
  jh_put(out, &status, "', values=");
  put_values(out, &status, values);
  jh_put(out, &status, ", expected target='");
  jh_put(out, &status, wanted);
  jh_put(out, &status, "', values=");
  put_values(out, &status, expected);
  return status;
}

static hal_status_t timing_failure(jh_verify_result_t *result,
                                   const int64_t *timing) {
  char text[256];
  (void)snprintf(text, sizeof text,
                 "KV timing out of bounds: status=%" PRId64 ", append=%" PRId64
                 " us (must be below %d), compaction=%" PRId64
                 " us (must be below %d), prepare=%" PRId64 " us",
                 timing[0], timing[1], APPEND_LIMIT_US, timing[3],
                 COMPACT_LIMIT_US, timing[2]);
  return jh_verify_fail(result, text);
}

static const jh_verify_report_t report = {pattern, GROUP_COUNT, 1,
                                          GROUP_COUNT - 1u};

static hal_status_t check_report(const jb_string_t *line, const char *target,
                                 jh_verify_result_t *result) {
  jb_json_span_t groups[GROUP_COUNT];
  int64_t values[GROUP_COUNT - 1u];
  hal_status_t status = jh_verify_parse(
      &report, line, "invalid KV probe response: ", groups, values, result);
  if (!jh_verify_passing(status, result))
    return status;
  const bool same_target =
      groups[0].length == strlen(target) &&
      memcmp(groups[0].data, target, groups[0].length) == 0;
  if (!same_target || memcmp(values, expected, sizeof expected) != 0)
    return mismatch(result, groups[0], target, values);
  const int64_t *timing = values + COUNTOF(expected);
  if (timing[0] != 1 || timing[1] >= APPEND_LIMIT_US ||
      timing[3] >= COMPACT_LIMIT_US)
    return timing_failure(result, timing);
  static const char *const names[] = {"append_max_us", "prepare_us",
                                      "compact_us"};
  status = jh_verify_add_text(result, "target", groups[0]);
  for (size_t i = 0; i < COUNTOF(names) && status == HAL_OK; ++i)
    status = jh_verify_add_number(result, names[i], timing[i + 1u]);
  return status;
}

static hal_status_t run(jh_verify_session_t *session,
                        const jh_verify_options_t *options,
                        jh_verify_result_t *result) {
  jh_verify_sleep(session, SETTLE_MS);
  jb_string_t line = {0};
  hal_status_t status = jb_string_init(&line, jb_heap_allocator());
  if (status == HAL_OK)
    status =
        jh_verify_command(session, "T", options->timeout_ms, &line, result);
  if (status == HAL_OK)
    status = check_report(&line, options->target, result);
  jb_string_destroy(&line);
  return status;
}

static const char *const targets[] = {"rp2040", "rp2350-arm", NULL};

const jh_verify_fixture_t jh_verify_kv_power_loss = {
    .name = "rp_kv_power_loss",
    .accepted =
        JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_TARGET | JH_VERIFY_OPT_TIMEOUT,
    .required = JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_TARGET,
    .targets = targets,
    .timeout_ms = 45000u,
    .baud = 115200u,
    .run = run,
};
