/* tests/hardware/rp_gpio_irq_context: context-aware GPIO interrupts. On "T"
 * the firmware runs its own checks and reports them in one line. The verdict
 * is the firmware's own; the statuses in the line are diagnostics. The pins
 * its two context handlers saw must be ctxA and ctxB of the assembly in
 * device_tree.json. */
#include "jh_failure.h"
#include "jh_verify.h"
#include <inttypes.h>
#include <jb/array.h>
#include <stdio.h>

#define SETTLE_MS 100u
#define EXPECTED_CHECKS 20
#define INVALID "invalid response: "

enum {
  CHECKS,
  FAILED,
  ATTACH,
  OWNER,
  OWNER_CORE,
  DETACHED,
  A_HITS,
  A_PIN,
  B_HITS,
  B_PIN,
  SWAP_HITS,
  SWAP_PIN,
  PLAIN_HITS,
  VALUES
};
static const char *const names[] = {
    "checks",    "failed",   "attach",    "owner",  "owner_core",
    "detached",  "a_hits",   "a_pin",     "b_hits", "b_pin",
    "swap_hits", "swap_pin", "plain_hits"};

/* failed is hexadecimal; the report parses the decimal groups after it. */
#define N "(-?\\d+)"
#define U "(\\d+)"
static const jh_verify_report_t report = {
    "JHGPIOIRQ1 checks=" U " failed=0x([0-9a-f]+) attach=" N " owner=" N
    " owner_core=" U " detached=" N " a=" U "/" U " b=" U "/" U " swap=" U "/" U
    " plain=" U "\n",
    VALUES, ATTACH, VALUES - ATTACH};
#undef N
#undef U

static const jh_verify_pin_t pins[] = {
    {"ctxA", "in"}, {"ctxB", "in"}, {NULL, NULL}};

/* int(text, 16) of a [0-9a-f]+ capture; false outside int64_t. */
static bool parse_hex(jb_json_span_t text, int64_t *value) {
  uint64_t result = 0;
  for (size_t i = 0; i < text.length; ++i) {
    if (result > (uint64_t)INT64_MAX >> 4)
      return false;
    result = result << 4 | (uint64_t)jh_hex_digit(text.data[i]);
  }
  *value = (int64_t)result;
  return true;
}

static hal_status_t parse(const jb_string_t *line, int64_t *values,
                          jh_verify_result_t *result) {
  jb_json_span_t groups[VALUES];
  const hal_status_t status =
      jh_verify_parse(&report, line, INVALID, groups, values + ATTACH, result);
  if (!jh_verify_passing(status, result) ||
      (jh_verify_integers(&groups[CHECKS], 1, &values[CHECKS]) == HAL_OK &&
       parse_hex(groups[FAILED], &values[FAILED])))
    return status;
  return jh_verify_fail_bytes(result, INVALID, jh_string_span(line));
}

/* Start one more problem of the report, after "; " when one came before. */
static void problem(jh_verify_result_t *result, hal_status_t *status) {
  if (result->outcome == JH_VERIFY_FAIL)
    jh_put(&result->message, status, "; ");
  result->outcome = JH_VERIFY_FAIL;
}

static void check_verdict(const int64_t *values, jh_verify_result_t *result,
                          hal_status_t *status) {
  if (values[CHECKS] != EXPECTED_CHECKS) {
    problem(result, status);
    jh_put(&result->message, status, "ran ");
    jh_put_int64(&result->message, status, values[CHECKS]);
    jh_put(&result->message, status, " checks, expected ");
    jh_put_int64(&result->message, status, EXPECTED_CHECKS);
  }
  if (values[FAILED] != 0) {
    char mask[24];
    (void)snprintf(mask, sizeof mask, "0x%08" PRIx64, (uint64_t)values[FAILED]);
    problem(result, status);
    jh_put(&result->message, status, "failed checks bitmask ");
    jh_put(&result->message, status, mask);
  }
}

static void check_pins(const int64_t *values, const int64_t *expected,
                       jh_verify_result_t *result, hal_status_t *status) {
  if (values[A_PIN] == expected[0] && values[B_PIN] == expected[1])
    return;
  jb_string_t *out = &result->message;
  problem(result, status);
  jh_put(out, status, "handler saw pins ");
  jh_put_int64(out, status, values[A_PIN]);
  jh_put(out, status, "/");
  jh_put_int64(out, status, values[B_PIN]);
  jh_put(out, status, ", expected ");
  jh_put_int64(out, status, expected[0]);
  jh_put(out, status, "/");
  jh_put_int64(out, status, expected[1]);
}

static void check_hits(const int64_t *values, jh_verify_result_t *result,
                       hal_status_t *status) {
  static const size_t hits[] = {A_HITS, B_HITS, SWAP_HITS, PLAIN_HITS};
  for (size_t i = 0; i < COUNTOF(hits); ++i) {
    if (values[hits[i]] != 0)
      continue;
    problem(result, status);
    jh_put(&result->message, status, names[hits[i]]);
    jh_put(&result->message, status,
           " stayed at zero: no edge reached the handler");
  }
}

static hal_status_t judge(const int64_t *values,
                          const jh_verify_options_t *options,
                          jh_verify_result_t *result) {
  hal_status_t status = HAL_OK;
  for (size_t i = 0; i < VALUES && status == HAL_OK; ++i)
    status = jh_verify_add_number(result, names[i], values[i]);
  check_verdict(values, result, &status);
  check_pins(values, options->pins, result, &status);
  check_hits(values, result, &status);
  return status;
}

static hal_status_t run(jh_verify_session_t *session,
                        const jh_verify_options_t *options,
                        jh_verify_result_t *result) {
  jb_string_t line = {0};
  int64_t values[VALUES] = {0};
  jh_verify_sleep(session, SETTLE_MS);
  hal_status_t status = jb_string_init(&line, jb_heap_allocator());
  if (status == HAL_OK)
    status =
        jh_verify_command(session, "T", options->timeout_ms, &line, result);
  if (jh_verify_passing(status, result))
    status = parse(&line, values, result);
  if (jh_verify_passing(status, result))
    status = judge(values, options, result);
  jb_string_destroy(&line);
  return status;
}

const jh_verify_fixture_t jh_verify_gpio_irq_context = {
    .name = "rp_gpio_irq_context",
    .accepted = JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_TIMEOUT |
                JH_VERIFY_OPT_ROOT | JH_VERIFY_OPT_ASSEMBLY,
    .required =
        JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_ROOT | JH_VERIFY_OPT_ASSEMBLY,
    .timeout_ms = 20000u,
    .baud = 115200u,
    .pins = pins,
    .run = run,
};
