/* tests/hardware/rp_freertos_smp: the FreeRTOS SMP firmware reports the core
 * of each application task, their loop counters, the free heap and the
 * scheduler state, and echoes USB CDC data. Both tasks must keep running
 * while the host pushes a payload through the echo with delayed reads. */
#include "jh_verify.h"

#define SETTLE_MS 100u
#define SALT 7u

enum { CORE0, CORE1, TASK0, TASK1, HEAP, SCHEDULER, STATUS_VALUES };
static const char *const status_names[] = {"core0", "core1", "task0",
                                           "task1", "heap",  "scheduler"};
static const jh_verify_report_t status_report = {
    "JHRTOS1 core0=(\\d+) core1=(\\d+) task0=(\\d+) task1=(\\d+) "
    "heap=(\\d+) scheduler=(\\d+)\n",
    STATUS_VALUES, 0, STATUS_VALUES};
/* The scheduler state of a running FreeRTOS scheduler. */
#define SCHEDULER_RUNNING 2

/* Ask for the status line and parse it into values. */
static hal_status_t query_status(jh_verify_session_t *session,
                                 const jh_verify_options_t *options,
                                 int64_t *values, jh_verify_result_t *result) {
  jb_string_t line = {0};
  hal_status_t status = jb_string_init(&line, jb_heap_allocator());
  if (status == HAL_OK)
    status =
        jh_verify_command(session, "\xa5", options->timeout_ms, &line, result);
  if (jh_verify_passing(status, result)) {
    jb_json_span_t groups[STATUS_VALUES];
    status =
        jh_verify_parse(&status_report, &line,
                        "invalid status response: ", groups, values, result);
  }
  jb_string_destroy(&line);
  return status;
}

static hal_status_t validate_status(const int64_t *values,
                                    jh_verify_result_t *result) {
  const char *problem = NULL;
  if (values[CORE0] != 0 || values[CORE1] != 1)
    problem = "invalid SMP affinity: ";
  else if (values[TASK0] == 0 || values[TASK1] == 0)
    problem = "application task did not run: ";
  else if (values[HEAP] == 0)
    problem = "FreeRTOS heap is exhausted: ";
  else if (values[SCHEDULER] != SCHEDULER_RUNNING)
    problem = "FreeRTOS scheduler is not running: ";
  return problem == NULL ? HAL_OK
                         : jh_verify_fail_dict(result, problem, status_names,
                                               values, STATUS_VALUES);
}

static hal_status_t status_step(jh_verify_session_t *session,
                                const jh_verify_options_t *options,
                                int64_t *values, jh_verify_result_t *result) {
  const hal_status_t status = query_status(session, options, values, result);
  return jh_verify_passing(status, result) ? validate_status(values, result)
                                           : status;
}

static hal_status_t check_progress(const int64_t *before, const int64_t *after,
                                   jh_verify_result_t *result) {
  if (after[TASK0] <= before[TASK0])
    return jh_verify_fail(result, "app_task0 did not advance during USB "
                                  "transfer");
  if (after[TASK1] <= before[TASK1])
    return jh_verify_fail(result, "app_task1 did not advance during USB "
                                  "transfer");
  return HAL_OK;
}

static hal_status_t add_fields(jh_verify_result_t *result,
                               const int64_t *before, const int64_t *after,
                               const jh_verify_echo_t *echo) {
  hal_status_t status = jh_verify_add_group(
      result, "status_before", status_names, before, STATUS_VALUES);
  if (status == HAL_OK)
    status = jh_verify_add_group(result, "usb", NULL, NULL, 0);
  if (status == HAL_OK)
    status = jh_verify_add_echo(result, echo);
  return status != HAL_OK
             ? status
             : jh_verify_add_group(result, "status_after", status_names, after,
                                   STATUS_VALUES);
}

static hal_status_t run(jh_verify_session_t *session,
                        const jh_verify_options_t *options,
                        jh_verify_result_t *result) {
  int64_t before[STATUS_VALUES], after[STATUS_VALUES];
  jb_vector_t payload = {0};
  jh_verify_echo_t echo = {.size = options->size,
                           .pause_ms = options->pause_ms,
                           .timeout_ms = options->timeout_ms,
                           .write_ms = JH_VERIFY_WRITE_LIMIT_MS};
  hal_status_t status = jh_verify_payload(&payload, &echo, SALT);
  jh_verify_sleep(session, SETTLE_MS);
  if (status == HAL_OK)
    status = status_step(session, options, before, result);
  if (jh_verify_passing(status, result))
    status = jh_verify_exchange(session, &echo, result);
  if (jh_verify_passing(status, result))
    status = status_step(session, options, after, result);
  if (jh_verify_passing(status, result))
    status = check_progress(before, after, result);
  if (jh_verify_passing(status, result))
    status = add_fields(result, before, after, &echo);
  jb_vector_destroy(&payload);
  return status;
}

const jh_verify_fixture_t jh_verify_freertos_smp = {
    .name = "rp_freertos_smp",
    .accepted = JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_TIMEOUT |
                JH_VERIFY_OPT_SIZE | JH_VERIFY_OPT_PAUSE,
    .required = JH_VERIFY_OPT_PORT,
    .timeout_ms = 20000u,
    .baud = 115200u,
    .size = 65536u,
    .pause_ms = 750u,
    .run = run,
};
