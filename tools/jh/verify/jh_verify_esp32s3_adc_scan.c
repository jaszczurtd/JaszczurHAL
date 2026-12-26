/* tests/hardware/esp32s3_adc_scan: the continuous ADC scan of the Waveshare
 * ESP32-S3-Zero with flash writes and a restart of the scan. The firmware
 * repeats its report on the USB Serial/JTAG port; the verifier waits for a
 * report that passes every check. When none does before the deadline, the
 * last report fails with its first problem. */
#include "jh_failure.h"
#include "jh_verify.h"
#include <jb/array.h>
#include <string.h>

#define EXPECTED_PERIOD_NS 24000
#define MIN_BLOCKS 20
#define FLASH_WRITES 4
#define FIELDS_DIFFER "report fields differ: "

enum {
  SEQUENCE,
  TARGET,
  BOARD,
  START,
  PERIOD_NS,
  BLOCKS,
  BLOCKS_OK,
  FRESH,
  LO,
  HI,
  LO_READ,
  HI_READ,
  UNSCANNED,
  UNSCANNED_OK,
  FLASH,
  FLASH_WRITES_FIELD,
  FLASH_MAX_US,
  FLASH_LOST,
  FLASH_FAIL,
  RESTART,
  RESTART_STEP,
  ONESHOT,
  STATUS,
  FIELDS
};
static const char *const names[] = {
    "sequence",     "target",       "board",      "start",        "period_ns",
    "blocks",       "blocks_ok",    "fresh",      "lo",           "hi",
    "lo_read",      "hi_read",      "unscanned",  "unscanned_ok", "flash",
    "flash_writes", "flash_max_us", "flash_lost", "flash_fail",   "restart",
    "restart_step", "oneshot",      "status"};
#define BIT(index) (UINT64_C(1) << (index))
static const jh_verify_keys_t keys = {
    .prefix = "JH_ESP32_ADC_SCAN ",
    .names = names,
    .count = FIELDS,
    .integers = (BIT(FIELDS) - 1u) & ~(BIT(TARGET) | BIT(BOARD) | BIT(STATUS))};
#undef BIT

static int64_t value(const jh_verify_keyed_t *report, size_t index) {
  return jh_verify_keyed_value(report, index, NULL);
}

/* Both reads of the pull-down and pull-up pins tell the levels apart. */
static bool levels(const jh_verify_keyed_t *report, size_t lo, size_t hi) {
  return value(report, lo) >= 0 && value(report, lo) < 600 &&
         value(report, hi) > 3400 && value(report, hi) <= 4095;
}

/* The first problem of the identity, the flags and the scan window. */
static const char *window_problem(const jh_verify_keyed_t *report) {
  static const size_t flags[] = {START,        BLOCKS_OK, FRESH,
                                 UNSCANNED_OK, FLASH,     RESTART};
  if (!jh_verify_keyed_complete(&keys, report))
    return FIELDS_DIFFER;
  if (!jh_verify_keyed_text_is(report, TARGET, jh_span("esp32s3")) ||
      !jh_verify_keyed_text_is(report, BOARD,
                               jh_span("waveshare-esp32-s3-zero")))
    return "target/board mismatch: ";
  for (size_t i = 0; i < COUNTOF(flags); ++i)
    if (value(report, flags[i]) != 1)
      return "a scan check failed: ";
  if (value(report, PERIOD_NS) != EXPECTED_PERIOD_NS)
    return "frame period differs from 12 us x 2 pins: ";
  return value(report, BLOCKS) < MIN_BLOCKS ? "too few blocks in the window: "
                                            : NULL;
}

/* The first problem of a report, as the Python verifier checked it. */
static const char *problem(const jh_verify_keyed_t *report) {
  const char *found = window_problem(report);
  if (found != NULL)
    return found;
  if (!levels(report, LO, HI))
    return "pull-down/pull-up levels not distinguishable: ";
  if (!levels(report, LO_READ, HI_READ))
    return "hal_adc_read() did not follow the scan: ";
  if (value(report, UNSCANNED) != 0)
    return "a pin outside the scan did not read 0: ";
  if (value(report, FLASH_WRITES_FIELD) != FLASH_WRITES)
    return "flash writes during the scan failed: ";
  return jh_verify_keyed_text_is(report, STATUS, jh_span("PASS"))
             ? NULL
             : "firmware did not report PASS: ";
}

static bool passes(const jh_verify_keyed_t *report) {
  return problem(report) == NULL;
}

/* The values of a passing report, or the first problem of the last one. */
static hal_status_t judge(const jh_verify_keyed_t *report, bool passed,
                          jh_verify_result_t *result) {
  if (passed)
    return jh_verify_keyed_add(result, &keys, report);
  const char *found = problem(report);
  if (strcmp(found, FIELDS_DIFFER) != 0)
    return jh_verify_keyed_fail(result, found, &keys, report);
  hal_status_t status = jh_verify_fail(result, found);
  jh_verify_keyed_put_keys(&result->message, &status, report);
  return status;
}

static hal_status_t run(jh_verify_session_t *session,
                        const jh_verify_options_t *options,
                        jh_verify_result_t *result) {
  static const jh_verify_keyed_wait_t wait = {.keys = &keys, .accept = passes};
  jh_verify_keyed_t report;
  bool passed = false;
  hal_status_t status = jh_verify_keyed_init(&report);
  if (status == HAL_OK)
    status = jh_verify_keyed_wait(session, options->timeout_ms, &wait, &report,
                                  &passed, result);
  if (status == HAL_OK)
    status = judge(&report, passed, result);
  jh_verify_keyed_destroy(&report);
  return status;
}

const jh_verify_fixture_t jh_verify_esp32s3_adc_scan = {
    .name = "esp32s3_adc_scan",
    .accepted = JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_TIMEOUT,
    .required = JH_VERIFY_OPT_PORT,
    .timeout_ms = 60000u,
    .baud = 115200u,
    .keep_lines_low = true,
    .wait_for_port = true,
    .run = run,
};
