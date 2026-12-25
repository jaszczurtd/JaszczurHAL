/* tests/hardware/rp_storage: the firmware counts its boots in EEPROM and
 * formats LittleFS on request, then resets through the watchdog; after the
 * reset the counter must have grown by one and LittleFS must mount without
 * another format. */
#include "jh_failure.h"
#include "jh_verify.h"
#include <jb/array.h>
#include <string.h>

#define SETTLE_MS 100u
#define LITTLEFS_BYTES 65536

#define N "(-?\\d+)"
#define U "(\\d+)"
/* size is the status of the LittleFS size queries behind total and used. */
enum {
  EEPROM,
  COMMIT,
  COUNT,
  LITTLEFS,
  STARTUP_FORMAT,
  SIZE,
  TOTAL,
  USED,
  STATUS
};
static const char *const status_names[] = {"eeprom",   "commit",        "count",
                                           "littlefs", "startupFormat", "size",
                                           "total",    "used"};
static const jh_verify_report_t status_report = {
    "JHSTORAGE1 eeprom=" N " commit=" N " count=" U " littlefs=" N
    " startup_format=" U " size=" N " total=" U " used=" U "\n",
    STATUS, 0, STATUS};

enum { FORMAT, MOUNT, FORMAT_SIZE, FORMAT_TOTAL, FORMAT_USED, FORMAT_NUMBERS };
static const char *const format_names[] = {"format", "mount", "size", "total",
                                           "used"};
static const jh_verify_report_t format_report = {
    "JHSTORAGE-FORMAT format=" N " mount=" N " size=" N " total=" U " used=" U
    "\n",
    FORMAT_NUMBERS, 0, FORMAT_NUMBERS};
#undef N
#undef U

typedef struct {
  jh_verify_session_t *session;
  const jh_verify_options_t *options;
  jh_verify_result_t *result;
  jb_string_t line;
  int64_t before[STATUS], format[FORMAT_NUMBERS], after[STATUS];
} probe_t;

static hal_status_t query(probe_t *probe, const char *request,
                          const jh_verify_report_t *report, int64_t *values) {
  jb_json_span_t groups[STATUS];
  const hal_status_t status =
      jh_verify_command(probe->session, request, probe->options->timeout_ms,
                        &probe->line, probe->result);
  return status != HAL_OK ? status
                          : jh_verify_parse(report, &probe->line,
                                            "invalid response: ", groups,
                                            values, probe->result);
}

static hal_status_t check_status(probe_t *probe, const int64_t *values) {
  const char *problem = NULL;
  if (values[EEPROM] != 1 || values[COMMIT] != 1)
    problem = "EEPROM operation failed: ";
  else if (values[LITTLEFS] != 1 || values[SIZE] != 1 ||
           values[TOTAL] != LITTLEFS_BYTES)
    problem = "LittleFS operation failed: ";
  else if (values[USED] > values[TOTAL])
    problem = "invalid LittleFS usage: ";
  return problem == NULL ? HAL_OK
                         : jh_verify_fail_dict(probe->result, problem,
                                               status_names, values, STATUS);
}

static hal_status_t query_status(probe_t *probe, int64_t *values) {
  const hal_status_t status = query(probe, "S", &status_report, values);
  return jh_verify_passing(status, probe->result) ? check_status(probe, values)
                                                  : status;
}

static hal_status_t status_before(probe_t *probe) {
  return query_status(probe, probe->before);
}

/* The explicit format mounts a 64 KiB LittleFS with room left, and both size
 * queries succeed. */
static hal_status_t format(probe_t *probe) {
  const hal_status_t status = query(probe, "F", &format_report, probe->format);
  const int64_t *values = probe->format;
  if (!jh_verify_passing(status, probe->result) ||
      (values[FORMAT] == 1 && values[MOUNT] == 1 && values[FORMAT_SIZE] == 1 &&
       values[FORMAT_TOTAL] == LITTLEFS_BYTES &&
       values[FORMAT_USED] < values[FORMAT_TOTAL]))
    return status;
  return jh_verify_fail_dict(probe->result,
                             "explicit LittleFS format failed: ", format_names,
                             probe->format, FORMAT_NUMBERS);
}

/* Reset the board and open its port again once it is back. */
static hal_status_t reset(probe_t *probe) {
  hal_status_t status = jh_verify_write(probe->session, "R", 1);
  if (status != HAL_OK)
    return status;
  status = jh_verify_reconnect(probe->session, probe->options->timeout_ms);
  if (status == HAL_OK)
    jh_verify_sleep(probe->session, SETTLE_MS);
  if (status != HAL_ETIMEOUT)
    return status;
  hal_status_t reason = HAL_OK;
  jh_put(&probe->result->message, &reason, "device did not reconnect at ");
  jh_put(&probe->result->message, &reason, probe->options->port);
  return reason != HAL_OK ? reason : status;
}

static hal_status_t status_after(probe_t *probe) {
  return query_status(probe, probe->after);
}

static hal_status_t not_persisted(probe_t *probe) {
  jb_string_t *out = &probe->result->message;
  hal_status_t status = jh_verify_fail(
      probe->result, "EEPROM did not persist across reset: before={");
  jh_verify_put_items(out, &status, status_names, probe->before, STATUS);
  jh_put(out, &status, "}, after={");
  jh_verify_put_items(out, &status, status_names, probe->after, STATUS);
  jh_put(out, &status, "}");
  return status;
}

static hal_status_t persisted(probe_t *probe) {
  /* count is never negative, so after - 1 cannot overflow. */
  if (probe->after[COUNT] - 1 != probe->before[COUNT])
    return not_persisted(probe);
  if (probe->after[STARTUP_FORMAT] != 0)
    return jh_verify_fail_dict(
        probe->result, "LittleFS did not mount after reset: ", status_names,
        probe->after, STATUS);
  jh_verify_result_t *result = probe->result;
  hal_status_t status = jh_verify_add_group(result, "before", status_names,
                                            probe->before, STATUS);
  if (status == HAL_OK)
    status = jh_verify_add_group(result, "format", format_names, probe->format,
                                 FORMAT_NUMBERS);
  return status != HAL_OK
             ? status
             : jh_verify_add_group(result, "afterReset", status_names,
                                   probe->after, STATUS);
}

static hal_status_t run(jh_verify_session_t *session,
                        const jh_verify_options_t *options,
                        jh_verify_result_t *result) {
  static hal_status_t (*const steps[])(probe_t *) = {
      status_before, format, reset, status_after, persisted};
  probe_t probe = {.session = session, .options = options, .result = result};
  jh_verify_sleep(session, SETTLE_MS);
  hal_status_t status = jb_string_init(&probe.line, jb_heap_allocator());
  for (size_t i = 0; i < COUNTOF(steps) && jh_verify_passing(status, result);
       ++i)
    status = steps[i](&probe);
  jb_string_destroy(&probe.line);
  return status;
}

const jh_verify_fixture_t jh_verify_storage = {
    .name = "rp_storage",
    .accepted = JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_TIMEOUT,
    .required = JH_VERIFY_OPT_PORT,
    .timeout_ms = 20000u,
    .baud = 115200u,
    .run = run,
};
