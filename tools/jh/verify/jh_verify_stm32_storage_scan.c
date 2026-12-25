/* tests/hardware/stm32_storage_scan: the NUCLEO-G474RE fixture runs its
 * checks on an odd boot, resets through the watchdog and reports every two
 * seconds on the even boot that follows. The ST-LINK may still hold reports
 * of the image before an upload and hands them over in one burst, so the
 * verifier waits for QUIET_MS of silence first, then judges the report of
 * the next even boot. */
#include "jh_failure.h"
#include "jh_verify.h"
#include <inttypes.h>
#include <jb/array.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The live image reports every 2 s; a stale burst has no gap. */
#define QUIET_MS 500u
#define MASK_RUNS 10
#define KV_WRITES 4
#define LOG_LINES 40u
#define SEEN_LINES 20u

enum {
  BOOT,
  VERDICT,
  PERSIST,
  WDG,
  KEYS,
  CAP,
  GEN,
  SCAN,
  BLOCKS,
  PERIOD,
  GROUPS
};

#define U "(\\d+)"
static const char pattern[] =
    "(?s).*?JHSTM32REPORT boot=" U " verdict=0x([0-9a-fA-F]{8}) "
    "persist=(\\d) wdg=(\\d) keys=" U " cap=" U " gen=" U " scan=(\\d) "
    "blocks=" U " period_ns=" U ".*";
#undef U

typedef struct {
  jh_verify_recent_t seen; /* The lines of the fixture, for the log. */
  int64_t values[GROUPS];
} probe_t;

/* The values of a report line; false for another line. */
static hal_status_t parse(jb_json_span_t line, int64_t *values, bool *matched) {
  jb_json_span_t groups[GROUPS];
  hal_status_t status =
      jh_verify_fullmatch(pattern, line, groups, GROUPS, matched);
  if (status != HAL_OK || !*matched)
    return status;
  char hex[9];
  memcpy(hex, groups[VERDICT].data, 8);
  hex[8] = '\0';
  values[VERDICT] = (int64_t)strtoul(hex, NULL, 16);
  *matched = jh_verify_integers(&groups[BOOT], 1, &values[BOOT]) == HAL_OK &&
             jh_verify_integers(&groups[PERSIST], PERIOD - VERDICT,
                                &values[PERSIST]) == HAL_OK;
  return HAL_OK;
}

static hal_status_t take(void *context, const jb_string_t *line, bool *done) {
  probe_t *probe = context;
  const jb_json_span_t text = jh_verify_trim(line);
  bool matched = false;
  hal_status_t status = HAL_OK;
  if (jh_verify_search(text, "JHSTM32", NULL))
    status = jh_verify_recent_add(&probe->seen, text);
  if (status == HAL_OK)
    status = parse(text, probe->values, &matched);
  /* An odd boot still runs its checks; its watchdog reset follows. */
  *done = status == HAL_OK && matched && probe->values[BOOT] % 2 == 0;
  return status;
}

static void problem(jh_verify_result_t *result, hal_status_t *status,
                    bool failed, const char *text) {
  if (!failed)
    return;
  if (result->outcome == JH_VERIFY_FAIL)
    jh_put(&result->message, status, "; ");
  result->outcome = JH_VERIFY_FAIL;
  jh_put(&result->message, status, text);
}

/* The report as the Python verifier printed it: the verdict word in hex and
 * its byte fields, then the lines of the fixture. */
static hal_status_t add_values(const probe_t *probe,
                               jh_verify_result_t *result) {
  static const char *const names[] = {
      "boot",       "maskMatches",   "kvWrites", "commitMaxMs",
      "persist",    "watchdogReset", "keys",     "keyCapacity",
      "generation", "scan",          "blocks",   "framePeriodNs"};
  const int64_t *v = probe->values;
  const int64_t numbers[] = {v[BOOT],
                             (v[VERDICT] >> 8) & 0xFF,
                             (v[VERDICT] >> 16) & 0xFF,
                             (v[VERDICT] >> 24) & 0xFF,
                             v[PERSIST],
                             v[WDG],
                             v[KEYS],
                             v[CAP],
                             v[GEN],
                             v[SCAN],
                             v[BLOCKS],
                             v[PERIOD]};
  char verdict[16];
  (void)snprintf(verdict, sizeof verdict, "0x%08" PRIx64, (uint64_t)v[VERDICT]);
  hal_status_t status = jh_verify_add_number(result, names[0], numbers[0]);
  if (status == HAL_OK)
    status = jh_verify_add_text(result, "verdict", jh_span(verdict));
  for (size_t i = 1; i < COUNTOF(names) && status == HAL_OK; ++i)
    status = jh_verify_add_number(result, names[i], numbers[i]);
  return status != HAL_OK
             ? status
             : jh_verify_add_lines(result, "log", &probe->seen.lines);
}

static hal_status_t judge(const probe_t *probe, jh_verify_result_t *result) {
  const int64_t *v = probe->values;
  hal_status_t status = add_values(probe, result);
  problem(result, &status, (v[VERDICT] & 0x3F) != 0x3F, "verdict bits");
  problem(result, &status, ((v[VERDICT] >> 8) & 0xFF) != MASK_RUNS,
          "masked interrupt runs");
  problem(result, &status, ((v[VERDICT] >> 16) & 0xFF) != KV_WRITES,
          "kv writes during scan");
  problem(result, &status, v[PERSIST] != 1 || v[WDG] != 1,
          "persistence across the watchdog reset");
  /* The generation counts compactions; a store larger than what the checks
   * write may never need one. */
  problem(result, &status, v[KEYS] < 4 || v[CAP] < 32 || v[GEN] < 1,
          "kv stats");
  problem(result, &status, v[SCAN] != 1 || v[BLOCKS] == 0, "scan after reset");
  return status;
}

static hal_status_t timed_out(const probe_t *probe,
                              jh_verify_result_t *result) {
  hal_status_t status =
      jh_append(&result->message, "no report of an even boot; seen: ");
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
  hal_status_t status = jh_verify_recent_init(&probe.seen, LOG_LINES);
  if (status == HAL_OK)
    status = jb_string_init(&line, jb_heap_allocator());
  if (status == HAL_OK)
    status =
        jh_verify_wait_quiet(session, started, options->timeout_ms, QUIET_MS);
  if (status == HAL_OK)
    status =
        jh_verify_watch(session, started, options->timeout_ms, &watch, &line);
  if (status == HAL_OK)
    status = judge(&probe, result);
  else if (status == HAL_ETIMEOUT)
    status = timed_out(&probe, result);
  jb_string_destroy(&line);
  jh_verify_recent_destroy(&probe.seen);
  return status;
}

const jh_verify_fixture_t jh_verify_stm32_storage_scan = {
    .name = "stm32_storage_scan",
    .accepted = JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_TIMEOUT,
    .required = JH_VERIFY_OPT_PORT,
    .timeout_ms = 120000u,
    .baud = 115200u,
    .run = run,
};
