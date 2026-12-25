/* tests/hardware/rp_flash_transaction: flash operations from both cores with
 * their rejection paths and recovery, then KV writes from both cores under a
 * DMA ring, an ADC scan and CDC traffic. A status query before, between and
 * after them shows a clean fault record and both application tasks running. */
#include "hal/system/hal_system.h"
#include "jh_failure.h"
#include "jh_verify.h"
#include <inttypes.h>
#include <jb/array.h>
#include <stdio.h>
#include <string.h>

#define SETTLE_MS 200u
#define LOAD_WRITES 16
/* While waiting for a load line the host writes junk, then pauses. */
#define JUNK_BYTES 64u
#define JUNK_PAUSE_MS 20u

#define N "(-?\\d+)"
#define U "(\\d+)"

enum { TASK0, TASK1, CORE0, CORE1, RESET, FAULT, STATUS_NUMBERS };
static const char *const status_names[] = {"task0", "task1", "core0",
                                           "core1", "reset", "fault"};
static const jh_verify_report_t status_report = {
    "JHFLASH1 task0=" U " task1=" U " core0=" U " core1=" U " reset=" N
    " fault=(\\d) pc=([0-9a-f]{8}) lr=([0-9a-f]{8})\n",
    8, 0, STATUS_NUMBERS};

static const char *const transaction_names[] = {
    "usb", "raw",       "noop",  "core1",     "dma_ram",  "dma_xip",
    "xip", "recursive", "flash", "interrupt", "recovery", "count"};
static const int64_t transaction_expected[] = {1,  1,   1, 1,   1, -2,
                                               -1, -20, 1, -14, 1, 1};
static const jh_verify_report_t transaction_report = {
    "JHFLASH-RESULT usb=" N " raw=" N " noop=" N " core1=" N " dma_ram=" N
    " dma_xip=" N " xip=" N " recursive=" N " flash=" N " interrupt=" N
    " recovery=" N " count=" U "\n",
    12, 0, 12};

enum { PROGRESS_INDEX, PROGRESS_CORE, PROGRESS_STATUS, PROGRESS_NUMBERS };
static const jh_verify_report_t progress_report = {
    "JHLOAD i=" U " core=(\\d) status=" N "\n", PROGRESS_NUMBERS, 0,
    PROGRESS_NUMBERS};
/* The load result in report order: init dma scan kv0 kv1 fail rb writes
 * blocks guard. The verdict replaces blocks with the progress lines seen. */
enum { LOAD_BLOCKS = 8, LOAD_GUARD, LOAD_NUMBERS };
static const jh_verify_report_t load_report = {
    "JHLOAD-RESULT init=" N " dma=" N " scan=" N " kv0=" N " kv1=" N " fail=" U
    " rb=" N " writes=" U " blocks=" U " guard=(\\d)\n",
    LOAD_NUMBERS, 0, LOAD_NUMBERS};
static const char *const load_names[] = {"init",  "dma",  "scan", "kv0",
                                         "kv1",   "fail", "rb",   "writes",
                                         "lines", "guard"};
static const int64_t load_expected[] = {1, 1, 1,           1,           1,
                                        0, 1, LOAD_WRITES, LOAD_WRITES, 1};
#undef N
#undef U

typedef struct {
  int64_t values[STATUS_NUMBERS];
  char pc[9], lr[9];
} flash_status_t;

typedef struct {
  jh_verify_session_t *session;
  uint32_t timeout_ms;
  jh_verify_result_t *result;
  jb_string_t line;
  flash_status_t status[3]; /* Before, between and after the probes. */
  int64_t transactions[COUNTOF(transaction_expected)];
  int64_t load[COUNTOF(load_expected)], seen, blocks;
  bool loaded, dropped;
} probe_t;

static void copy_hex(char *out, jb_json_span_t group) {
  memcpy(out, group.data, 8);
  out[8] = '\0';
}

static hal_status_t status_failure(jh_verify_result_t *result,
                                   const char *problem,
                                   const flash_status_t *status) {
  jb_string_t *out = &result->message;
  hal_status_t code = jh_verify_fail(result, problem);
  jh_put(out, &code, "{");
  jh_verify_put_items(out, &code, status_names, status->values, STATUS_NUMBERS);
  jh_put(out, &code, ", 'pc': '");
  jh_put(out, &code, status->pc);
  jh_put(out, &code, "', 'lr': '");
  jh_put(out, &code, status->lr);
  jh_put(out, &code, "'}");
  return code;
}

/* Before the probes a task counter of zero means the task has not run; later
 * a counter may wrap to zero, and resumed() checks that it moved. */
static hal_status_t check_status(jh_verify_result_t *result,
                                 const flash_status_t *status, bool first) {
  const int64_t *values = status->values;
  if (values[CORE0] != 0 || values[CORE1] != 1)
    return status_failure(result, "invalid core affinity: ", status);
  if (first && (values[TASK0] == 0 || values[TASK1] == 0))
    return status_failure(result,
                          "application tasks are not running: ", status);
  if (values[FAULT] == 0)
    return HAL_OK;
  char text[96];
  (void)snprintf(text, sizeof text,
                 "previous boot ended in a fault: pc=0x%s lr=0x%s "
                 "reset=%" PRId64,
                 status->pc, status->lr, values[RESET]);
  return jh_verify_fail(result, text);
}

static hal_status_t query_status(probe_t *probe, size_t index) {
  jb_json_span_t groups[8];
  flash_status_t *status = &probe->status[index];
  hal_status_t code = jh_verify_command(probe->session, "S", probe->timeout_ms,
                                        &probe->line, probe->result);
  if (code == HAL_OK)
    code = jh_verify_parse(&status_report, &probe->line,
                           "invalid status response: ", groups, status->values,
                           probe->result);
  if (!jh_verify_passing(code, probe->result))
    return code;
  /* The task counters are 32-bit: a larger one is no counter. */
  if (status->values[TASK0] > UINT32_MAX || status->values[TASK1] > UINT32_MAX)
    return jh_verify_fail_bytes(probe->result, "invalid status response: ",
                                jh_string_span(&probe->line));
  copy_hex(status->pc, groups[6]);
  copy_hex(status->lr, groups[7]);
  return check_status(probe->result, status, index == 0);
}

static hal_status_t status_before(probe_t *probe) {
  return query_status(probe, 0);
}

static hal_status_t status_between(probe_t *probe) {
  return query_status(probe, 1);
}

static hal_status_t status_after(probe_t *probe) {
  return query_status(probe, 2);
}

static hal_status_t transactions(probe_t *probe) {
  jb_json_span_t groups[COUNTOF(transaction_expected)];
  int64_t *values = probe->transactions;
  hal_status_t status = jh_verify_command(
      probe->session, "T", probe->timeout_ms, &probe->line, probe->result);
  if (status == HAL_OK)
    status = jh_verify_parse(&transaction_report, &probe->line,
                             "invalid transaction response: ", groups, values,
                             probe->result);
  if (!jh_verify_passing(status, probe->result) ||
      memcmp(values, transaction_expected, sizeof transaction_expected) == 0)
    return status;
  return jh_verify_fail_mismatch(probe->result, "transaction result mismatch",
                                 transaction_names, transaction_expected,
                                 values, COUNTOF(transaction_expected));
}

/* Keep both CDC directions busy while the firmware writes its KV records. */
static hal_status_t keep_busy(jh_verify_session_t *session, void *context) {
  probe_t *probe = context;
  unsigned char junk[JUNK_BYTES];
  for (size_t i = 0; i < sizeof junk; ++i)
    junk[i] = (unsigned char)i;
  const hal_status_t status = jh_verify_write(session, junk, sizeof junk);
  probe->dropped = status != HAL_OK;
  if (status == HAL_OK)
    jh_verify_sleep(session, JUNK_PAUSE_MS);
  return status;
}

static hal_status_t check_load(probe_t *probe, const int64_t *values) {
  probe->loaded = true;
  probe->blocks = values[LOAD_BLOCKS];
  int64_t *got = probe->load;
  memcpy(got, values, LOAD_BLOCKS * sizeof *values);
  got[LOAD_BLOCKS] = probe->seen;
  got[LOAD_GUARD] = values[LOAD_GUARD];
  if (memcmp(got, load_expected, sizeof load_expected) == 0 &&
      probe->blocks != 0)
    return HAL_OK;
  hal_status_t status =
      jh_verify_fail_mismatch(probe->result, "load result mismatch", load_names,
                              load_expected, got, COUNTOF(load_expected));
  jh_put(&probe->result->message, &status, " blocks=");
  jh_put_int64(&probe->result->message, &status, probe->blocks);
  return status;
}

/* A progress line: the next write, alternating between the cores from core
 * 0, and its HAL_OK. */
static hal_status_t check_progress(probe_t *probe, const int64_t *values,
                                   jb_json_span_t text) {
  const char *problem = NULL;
  if (values[PROGRESS_INDEX] != probe->seen)
    problem = "load line out of order: ";
  else if (values[PROGRESS_CORE] != (probe->seen & 1))
    problem = "load write on the wrong core: ";
  else if (values[PROGRESS_STATUS] != HAL_OK)
    problem = "load write failed: ";
  if (problem != NULL)
    return jh_verify_fail_bytes(probe->result, problem, text);
  ++probe->seen;
  return HAL_OK;
}

/* One line of the load probe: progress in write order, then the result. */
static hal_status_t load_line(probe_t *probe) {
  jb_json_span_t groups[LOAD_NUMBERS];
  int64_t values[LOAD_NUMBERS];
  bool matched = false;
  const jb_json_span_t text = jh_string_span(&probe->line);
  hal_status_t status =
      jh_verify_match_report(&progress_report, text, groups, values, &matched);
  if (status == HAL_OK && matched)
    return check_progress(probe, values, text);
  if (status == HAL_OK)
    status =
        jh_verify_match_report(&load_report, text, groups, values, &matched);
  if (status != HAL_OK || matched)
    return status != HAL_OK ? status : check_load(probe, values);
  return jh_verify_fail_bytes(probe->result,
                              "unexpected line during load: ", text);
}

/* Why the load probe ended without a result, unless the command gave it. */
static hal_status_t load_stop(probe_t *probe, hal_status_t status) {
  jb_string_t *message = &probe->result->message;
  if (status == HAL_ENOMEM || jb_string_size(message) != 0)
    return status;
  hal_status_t reason = HAL_OK;
  if (probe->dropped || (status != HAL_ETIMEOUT && status != HAL_EOVERFLOW))
    jh_put(message, &reason,
           "device dropped off USB during the KV load probe; reconnect and "
           "query S: a fault record names the crash site");
  else if (status == HAL_EOVERFLOW)
    reason = jh_verify_read_error(status, &probe->line, JH_VERIFY_LINE_LIMIT,
                                  message);
  else {
    char text[80];
    (void)snprintf(text, sizeof text,
                   "load probe timed out after %" PRId64 " of %d writes",
                   probe->seen, LOAD_WRITES);
    jh_put(message, &reason, text);
  }
  return reason != HAL_OK ? reason : status;
}

static hal_status_t load(probe_t *probe) {
  const uint32_t timeout = probe->timeout_ms > JH_VERIFY_TIMEOUT_MAX / 3u
                               ? JH_VERIFY_TIMEOUT_MAX
                               : probe->timeout_ms * 3u;
  hal_status_t status = jh_verify_send(probe->session, "L", probe->result);
  probe->dropped = status != HAL_OK;
  const uint32_t started = jh_verify_now(probe->session);
  while (jh_verify_passing(status, probe->result) && !probe->loaded) {
    status = jh_verify_read_line_busy(probe->session, started, timeout,
                                      JH_VERIFY_LINE_LIMIT, keep_busy, probe,
                                      &probe->line);
    if (status == HAL_OK)
      status = load_line(probe);
  }
  return status == HAL_OK ? status : load_stop(probe, status);
}

static hal_status_t add_status(jh_verify_result_t *result, const char *group,
                               const flash_status_t *status) {
  hal_status_t code = jh_verify_add_group(result, group, status_names,
                                          status->values, STATUS_NUMBERS);
  if (code == HAL_OK)
    code = jh_verify_add_text(result, "pc", jh_span(status->pc));
  return code != HAL_OK ? code
                        : jh_verify_add_text(result, "lr", jh_span(status->lr));
}

/* The status before and after the probes, the transaction results, and the
 * load result with the progress lines seen and the ADC scan blocks. */
static hal_status_t add_fields(probe_t *probe) {
  jh_verify_result_t *result = probe->result;
  hal_status_t status = add_status(result, "statusBefore", &probe->status[0]);
  if (status == HAL_OK)
    status =
        jh_verify_add_group(result, "transactions", transaction_names,
                            probe->transactions, COUNTOF(transaction_expected));
  if (status == HAL_OK)
    status = jh_verify_add_group(result, "load", load_names, probe->load,
                                 COUNTOF(load_expected));
  if (status == HAL_OK)
    status = jh_verify_add_number(result, "blocks", probe->blocks);
  return status != HAL_OK
             ? status
             : add_status(result, "statusAfter", &probe->status[2]);
}

/* Whether a 32-bit task counter moved forward, across its wrap as well. */
static bool advanced(int64_t before, int64_t after) {
  const uint32_t from = (uint32_t)before, to = (uint32_t)after;
  return hal_elapsed_u32(to, from, 1u) &&
         !hal_elapsed_u32(to, from, UINT32_C(1) << 31);
}

/* A restart records a new reset cause and starts the task counters again,
 * which could pass for a wrap. */
static hal_status_t same_boot(probe_t *probe) {
  const int64_t before = probe->status[0].values[RESET],
                between = probe->status[1].values[RESET],
                after = probe->status[2].values[RESET];
  if (between == before && after == before)
    return HAL_OK;
  char text[160];
  (void)snprintf(text, sizeof text,
                 "the device restarted during the flash operations: reset "
                 "cause %" PRId64 " before, %" PRId64 " between and %" PRId64
                 " after the probes",
                 before, between, after);
  return jh_verify_fail(probe->result, text);
}

/* Both application tasks kept running across the flash operations. */
static hal_status_t resumed(probe_t *probe) {
  static const char *const stalled[] = {
      "core-0 task did not resume after flash operations",
      "core-1 task did not resume after flash operations"};
  const flash_status_t *status = probe->status;
  for (size_t task = TASK0; task <= TASK1; ++task)
    if (!advanced(status[0].values[task], status[1].values[task]) ||
        !advanced(status[1].values[task], status[2].values[task]))
      return jh_verify_fail(probe->result, stalled[task]);
  return add_fields(probe);
}

static hal_status_t run(jh_verify_session_t *session,
                        const jh_verify_options_t *options,
                        jh_verify_result_t *result) {
  static hal_status_t (*const steps[])(probe_t *) = {
      status_before, transactions, status_between, load,
      status_after,  same_boot,    resumed};
  probe_t probe = {
      .session = session, .timeout_ms = options->timeout_ms, .result = result};
  jh_verify_sleep(session, SETTLE_MS);
  hal_status_t status = jb_string_init(&probe.line, jb_heap_allocator());
  for (size_t i = 0; i < COUNTOF(steps) && jh_verify_passing(status, result);
       ++i)
    status = steps[i](&probe);
  jb_string_destroy(&probe.line);
  return status;
}

const jh_verify_fixture_t jh_verify_flash_transaction = {
    .name = "rp_flash_transaction",
    .accepted = JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_TIMEOUT,
    .required = JH_VERIFY_OPT_PORT,
    .timeout_ms = 20000u,
    .baud = 115200u,
    .run = run,
};
