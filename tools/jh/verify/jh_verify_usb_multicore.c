/* tests/hardware/rp_usb_multicore: one CDC producer on each core writes
 * numbered, checksummed records through hal_usb. Every record must arrive
 * whole and once, then the firmware result names its build and the core of
 * each producer. */
#include "jh_failure.h"
#include "jh_verify.h"
#include <inttypes.h>
#include <jb/array.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SETTLE_MS 100u
/* A record numbers its sequence with six digits. */
#define RECORDS_MAX 1000000u
#define MISSING_SHOWN 8u

static const jh_verify_report_t record_report = {
    "JHUSB2 core=(\\d) seq=(\\d{6}) token=([0-9a-f]{8})\n", 3, 0, 2};

enum { TARGET, BOARD, RUNTIME, IDENTITY };
enum {
  REQUESTED,
  CORE0,
  CORE1,
  STATUS0,
  STATUS1,
  OBSERVED0,
  OBSERVED1,
  RESULT_NUMBERS
};
static const char *const identity_names[] = {"target", "board", "runtime"};
static const char *const result_names[] = {"requested", "core0",   "core1",
                                           "status0",   "status1", "observed0",
                                           "observed1"};
static const jh_verify_report_t result_report = {
    "JHUSB2-RESULT target=([^ ]+) board=([^ ]+) runtime=([^ ]+) "
    "requested=(\\d+) core0=(\\d+) core1=(\\d+) status0=(-?\\d+) "
    "status1=(-?\\d+) observed0=(\\d+) observed1=(\\d+)\n",
    IDENTITY + RESULT_NUMBERS, IDENTITY, RESULT_NUMBERS};

typedef struct {
  jh_verify_session_t *session;
  const jh_verify_options_t *options;
  jh_verify_result_t *result;
  jb_string_t line;
  jb_vector_t seen[2]; /* One bit per sequence of each producer. */
  bool done;
  jb_json_span_t identity[IDENTITY]; /* Into line, once done. */
  int64_t values[RESULT_NUMBERS];
} probe_t;

/* The token of the firmware's record_token(). */
static uint32_t record_token(uint32_t producer, uint32_t sequence) {
  return (sequence * 2654435761u) ^ (producer * 0x9e3779b9u) ^ 0x4a485532u;
}

static uint32_t parse_token(jb_json_span_t hex) {
  char text[9];
  memcpy(text, hex.data, 8);
  text[8] = '\0';
  return (uint32_t)strtoul(text, NULL, 16);
}

static bool has_bit(const jb_vector_t *bits, uint32_t index) {
  const unsigned char *byte = jb_vector_at(bits, index / 8u);
  return (*byte & (1u << (index % 8u))) != 0;
}

/* Set the bit of index; whether it was already set. */
static bool take_bit(jb_vector_t *bits, uint32_t index) {
  const bool taken = has_bit(bits, index);
  unsigned char *byte = jb_vector_at(bits, index / 8u);
  *byte = (unsigned char)(*byte | (1u << (index % 8u)));
  return taken;
}

static hal_status_t check_record(probe_t *probe, const int64_t *numbers,
                                 const jb_json_span_t *groups) {
  const jb_json_span_t line = jh_string_span(&probe->line);
  if (numbers[0] > 1)
    return jh_verify_fail_bytes(probe->result,
                                "invalid producer in record: ", line);
  if (numbers[1] >= (int64_t)probe->options->records)
    return jh_verify_fail_bytes(probe->result, "out-of-range sequence: ", line);
  const uint32_t producer = (uint32_t)numbers[0];
  const uint32_t sequence = (uint32_t)numbers[1];
  if (take_bit(&probe->seen[producer], sequence))
    return jh_verify_fail_bytes(probe->result, "duplicate record: ", line);
  const uint32_t expected = record_token(producer, sequence);
  if (parse_token(groups[2]) == expected)
    return HAL_OK;
  char text[64];
  (void)snprintf(
      text, sizeof text,
      "record token mismatch: expected=%08" PRIx32 ", line=", expected);
  return jh_verify_fail_bytes(probe->result, text, line);
}

/* A record, the result or a line the producers garbled between them. */
static hal_status_t take_line(probe_t *probe) {
  jb_json_span_t groups[IDENTITY + RESULT_NUMBERS];
  int64_t numbers[RESULT_NUMBERS];
  bool matched = false;
  const jb_json_span_t line = jh_string_span(&probe->line);
  hal_status_t status =
      jh_verify_match_report(&record_report, line, groups, numbers, &matched);
  if (status == HAL_OK && matched)
    return check_record(probe, numbers, groups);
  if (status == HAL_OK)
    status = jh_verify_match_report(&result_report, line, groups, probe->values,
                                    &matched);
  if (status != HAL_OK)
    return status;
  if (!matched)
    return jh_verify_fail_bytes(
        probe->result, "malformed or interleaved multicore USB record: ", line);
  memcpy(probe->identity, groups, sizeof probe->identity);
  probe->done = true;
  return HAL_OK;
}

/* The firmware result as the Python verifier printed it, as a dict. */
static hal_status_t result_failure(probe_t *probe, const char *problem) {
  jb_string_t *out = &probe->result->message;
  hal_status_t status = jh_verify_fail(probe->result, problem);
  jh_put(out, &status, "{");
  jh_verify_put_text_items(out, &status, identity_names, probe->identity,
                           IDENTITY);
  jh_put(out, &status, ", ");
  jh_verify_put_items(out, &status, result_names, probe->values,
                      RESULT_NUMBERS);
  jh_put(out, &status, "}");
  return status;
}

static bool same_identity(const probe_t *probe, const jb_json_span_t *wanted) {
  for (size_t i = 0; i < IDENTITY; ++i)
    if (probe->identity[i].length != wanted[i].length ||
        memcmp(probe->identity[i].data, wanted[i].data, wanted[i].length) != 0)
      return false;
  return true;
}

static hal_status_t check_identity(probe_t *probe) {
  const jh_verify_options_t *options = probe->options;
  const jb_json_span_t wanted[IDENTITY] = {
      {options->target, strlen(options->target)},
      {options->board, strlen(options->board)},
      {options->runtime, strlen(options->runtime)}};
  if (same_identity(probe, wanted))
    return HAL_OK;
  jb_string_t *out = &probe->result->message;
  hal_status_t status =
      jh_verify_fail(probe->result, "firmware identity mismatch: expected={");
  jh_verify_put_text_items(out, &status, identity_names, wanted, IDENTITY);
  jh_put(out, &status, "}, actual={");
  jh_verify_put_text_items(out, &status, identity_names, probe->identity,
                           IDENTITY);
  jh_put(out, &status, "}");
  return status;
}

static hal_status_t check_counters(probe_t *probe) {
  const int64_t *values = probe->values;
  const int64_t records = probe->options->records;
  if (values[REQUESTED] != records)
    return result_failure(probe, "firmware record count mismatch: ");
  if (values[STATUS0] != 1 || values[STATUS1] != 1)
    return result_failure(probe, "producer failed: ");
  if (values[CORE0] != records || values[CORE1] != records)
    return result_failure(probe, "incomplete firmware counters: ");
  if (values[OBSERVED0] != 0 || values[OBSERVED1] != 1)
    return result_failure(probe, "invalid producer affinity: ");
  return HAL_OK;
}

/* The first missing sequences of each producer, as a Python list. */
static hal_status_t check_complete(probe_t *probe) {
  for (uint32_t producer = 0; producer < 2; ++producer) {
    jb_string_t *out = &probe->result->message;
    hal_status_t status = HAL_OK;
    size_t shown = 0;
    for (uint32_t i = 0; i < probe->options->records && shown < MISSING_SHOWN;
         ++i)
      if (!has_bit(&probe->seen[producer], i)) {
        if (shown++ == 0) {
          char text[48];
          (void)snprintf(text, sizeof text,
                         "producer %" PRIu32 " missing records: [", producer);
          status = jh_verify_fail(probe->result, text);
        } else
          jh_put(out, &status, ", ");
        jh_put_int64(out, &status, i);
      }
    if (shown != 0) {
      jh_put(out, &status, "]");
      return status;
    }
  }
  return HAL_OK;
}

/* The firmware result, then the throughput the host measured. */
static hal_status_t add_fields(probe_t *probe, uint32_t elapsed_ms) {
  const int64_t records = probe->options->records;
  const int64_t elapsed = elapsed_ms != 0 ? elapsed_ms : 1;
  jh_verify_result_t *result = probe->result;
  hal_status_t status = HAL_OK;
  for (size_t i = 0; i < IDENTITY && status == HAL_OK; ++i)
    status = jh_verify_add_text(result, identity_names[i], probe->identity[i]);
  for (size_t i = 0; i < RESULT_NUMBERS && status == HAL_OK; ++i)
    status = jh_verify_add_number(result, result_names[i], probe->values[i]);
  if (status == HAL_OK)
    status = jh_verify_add_number(result, "records_per_core", records);
  if (status == HAL_OK)
    status = jh_verify_add_number(result, "total_records", 2 * records);
  if (status == HAL_OK)
    status = jh_verify_add_number(result, "elapsed_ms", elapsed_ms);
  return status != HAL_OK ? status
                          : jh_verify_add_number(
                                result, "records_per_second",
                                (2 * records * 1000 + elapsed / 2) / elapsed);
}

static hal_status_t receive(probe_t *probe, uint32_t started_ms) {
  hal_status_t status = jh_verify_send(probe->session, "G", probe->result);
  while (jh_verify_passing(status, probe->result) && !probe->done) {
    status = jh_verify_read_line(probe->session, started_ms,
                                 probe->options->timeout_ms,
                                 JH_VERIFY_LINE_LIMIT, &probe->line);
    if (status == HAL_OK)
      status = take_line(probe);
    else if (status == HAL_ETIMEOUT || status == HAL_EOVERFLOW) {
      const hal_status_t reason = jh_verify_read_error(
          status, &probe->line, JH_VERIFY_LINE_LIMIT, &probe->result->message);
      return reason != HAL_OK ? reason : status;
    }
  }
  return status;
}

static hal_status_t judge(probe_t *probe, uint32_t started_ms) {
  hal_status_t status = check_identity(probe);
  if (jh_verify_passing(status, probe->result))
    status = check_counters(probe);
  if (jh_verify_passing(status, probe->result))
    status = check_complete(probe);
  return jh_verify_passing(status, probe->result)
             ? add_fields(probe, jh_verify_now(probe->session) - started_ms)
             : status;
}

static hal_status_t run(jh_verify_session_t *session,
                        const jh_verify_options_t *options,
                        jh_verify_result_t *result) {
  probe_t probe = {.session = session, .options = options, .result = result};
  jh_verify_sleep(session, SETTLE_MS);
  const uint32_t started = jh_verify_now(session);
  const size_t bytes = (options->records + 7u) / 8u;
  hal_status_t status = jb_string_init(&probe.line, jb_heap_allocator());
  for (size_t i = 0; i < COUNTOF(probe.seen) && status == HAL_OK; ++i) {
    status = jb_vector_init(&probe.seen[i], 1, jb_heap_allocator());
    if (status == HAL_OK)
      status = jb_vector_resize(&probe.seen[i], bytes);
  }
  if (status == HAL_OK)
    status = receive(&probe, started);
  if (jh_verify_passing(status, result))
    status = judge(&probe, started);
  for (size_t i = 0; i < COUNTOF(probe.seen); ++i)
    jb_vector_destroy(&probe.seen[i]);
  jb_string_destroy(&probe.line);
  return status;
}

/* --board follows from --target, and a record numbers at most RECORDS_MAX
 * sequences. */
static hal_status_t check(const jh_verify_options_t *options,
                          jb_string_t *message) {
  const char *board = strcmp(options->target, "rp2040") == 0 ? "pico" : "pico2";
  hal_status_t status = HAL_OK;
  if (strcmp(options->board, board) != 0) {
    jh_put(message, &status, options->target);
    jh_put(message, &status, " requires --board ");
    jh_put(message, &status, board);
  } else if (options->records > RECORDS_MAX)
    jh_put(message, &status,
           "--records of fixture rp_usb_multicore must be at "
           "most 1000000");
  else
    return HAL_OK;
  return status != HAL_OK ? status : HAL_EINVAL;
}

static const char *const targets[] = {"rp2040", "rp2350-arm", "rp2350-riscv",
                                      NULL};
static const char *const boards[] = {"pico", "pico2", NULL};
static const char *const runtimes[] = {"baremetal", "freertos", NULL};

const jh_verify_fixture_t jh_verify_usb_multicore = {
    .name = "rp_usb_multicore",
    .accepted = JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_TARGET |
                JH_VERIFY_OPT_BOARD | JH_VERIFY_OPT_RUNTIME |
                JH_VERIFY_OPT_RECORDS | JH_VERIFY_OPT_TIMEOUT,
    .required = JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_TARGET |
                JH_VERIFY_OPT_BOARD | JH_VERIFY_OPT_RUNTIME,
    .targets = targets,
    .boards = boards,
    .runtimes = runtimes,
    .timeout_ms = 60000u,
    .records = 4096u,
    .baud = 115200u,
    .check = check,
    .run = run,
};
