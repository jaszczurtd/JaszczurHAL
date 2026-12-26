/* tests/hardware/esp32s3_phase2: the HAL smoke test of the Waveshare
 * ESP32-S3-Zero. The firmware repeats its report on the USB Serial/JTAG
 * port and needs the "PING" the verifier sends every PING_MS for its serial
 * RX check. The first report with status=PASS is judged against the target
 * and board of --assembly: the core of each task and the ctxA and ctxB pins
 * of device_tree.json that the context interrupt handlers saw. */
#include "jh_failure.h"
#include "jh_verify.h"
#include <jb/array.h>

#define PING_MS 500u

enum {
  SEQUENCE,
  TARGET,
  BOARD,
  CORE0,
  CORE1,
  TASK1,
  SYSTEM,
  SYNC,
  GPIO,
  IRQ,
  IRQ_ISR,
  GPIO_CTX,
  CTX_A_HITS,
  CTX_A_PIN,
  CTX_B_HITS,
  CTX_B_PIN,
  CTX_PLAIN,
  ADC,
  ADC_LOW,
  ADC_HIGH,
  UART,
  I2C,
  I2C_FOUND,
  SPI,
  TIMER,
  TIMER_COUNT,
  TIMER_ISR,
  SERIAL_RX,
  STACK_GUARD,
  HEAP,
  TEMP_CENTI,
  STATUS,
  FIELDS
};
static const char *const names[] = {
    "sequence",    "target",    "board",      "core0",       "core1",
    "task1",       "system",    "sync",       "gpio",        "irq",
    "irq_isr",     "gpio_ctx",  "ctx_a_hits", "ctx_a_pin",   "ctx_b_hits",
    "ctx_b_pin",   "ctx_plain", "adc",        "adc_low",     "adc_high",
    "uart",        "i2c",       "i2c_found",  "spi",         "timer",
    "timer_count", "timer_isr", "serial_rx",  "stack_guard", "heap",
    "temp_centi",  "status"};
#define BIT(index) (UINT64_C(1) << (index))
static const jh_verify_keys_t keys = {
    .prefix = "JH_ESP32_PHASE2 ",
    .names = names,
    .count = FIELDS,
    .integers = (BIT(FIELDS) - 1u) & ~(BIT(TARGET) | BIT(BOARD) | BIT(STATUS))};
#undef BIT

static const jh_verify_pin_t pins[] = {
    {"ctxA", "out"}, {"ctxB", "out"}, {NULL, NULL}};
static const jh_verify_fact_t facts[] = {{false, {"architecture", "cores"}},
                                         {false, {NULL}}};

typedef struct {
  bool pinged;
  uint32_t pinged_ms;
} pinger_t;

/* PING now and then while the verifier waits, for the RX check. */
static hal_status_t ping(jh_verify_session_t *session, void *context) {
  pinger_t *pinger = context;
  const uint32_t now = jh_verify_now(session);
  if (pinger->pinged && now - pinger->pinged_ms < PING_MS)
    return HAL_OK;
  pinger->pinged = true;
  pinger->pinged_ms = now;
  return jh_verify_write_repeated(session, "PING\r");
}

static bool reports_pass(const jh_verify_keyed_t *report) {
  return jh_verify_keyed_text_is(report, STATUS, jh_span("PASS"));
}

static int64_t value(const jh_verify_keyed_t *report, size_t index) {
  return jh_verify_keyed_value(report, index, NULL);
}

/* The fixture identity, the task cores and the subsystem flags; the status
 * is PASS already. */
static const char *identity_problem(const jh_verify_keyed_t *report,
                                    const jh_verify_options_t *options) {
  static const size_t flags[] = {
      SYSTEM, SYNC, GPIO,  GPIO_CTX,  IRQ_ISR,   ADC,        UART,
      I2C,    SPI,  TIMER, TIMER_ISR, SERIAL_RX, STACK_GUARD};
  if (!jh_verify_keyed_text_is(report, TARGET, options->assembly_target) ||
      !jh_verify_keyed_text_is(report, BOARD, options->assembly_board))
    return "target/board mismatch: ";
  if (value(report, CORE0) != 0 ||
      value(report, CORE1) != (options->facts[0] > 1 ? 1 : 0))
    return "FreeRTOS task affinity mismatch: ";
  for (size_t i = 0; i < COUNTOF(flags); ++i)
    if (value(report, flags[i]) != 1)
      return "one or more HAL subsystem checks failed: ";
  return NULL;
}

/* The callbacks, the context handlers and their pins. */
static const char *callback_problem(const jh_verify_keyed_t *report,
                                    const jh_verify_options_t *options) {
  if (value(report, SEQUENCE) < 1 || value(report, TASK1) < 1)
    return "both application tasks must execute: ";
  if (value(report, IRQ) < 2 || value(report, TIMER_COUNT) < 3)
    return "IRQ/timer callbacks did not repeat: ";
  if (value(report, CTX_A_PIN) != options->pins[0] ||
      value(report, CTX_B_PIN) != options->pins[1])
    return "context handler saw the wrong pin: ";
  if (value(report, CTX_A_HITS) < 1 || value(report, CTX_B_HITS) < 1 ||
      value(report, CTX_PLAIN) < 1)
    return "context/plain GPIO handlers did not run: ";
  return NULL;
}

/* The ADC, I2C, heap and temperature readings. */
static const char *reading_problem(const jh_verify_keyed_t *report) {
  const int64_t low = value(report, ADC_LOW), high = value(report, ADC_HIGH);
  if (low < 0 || high > 4095)
    return "ADC values outside 12-bit range: ";
  if (high <= low + 256)
    return "ADC pull-up/pull-down levels not distinguishable: ";
  if (value(report, I2C_FOUND) < 0 || value(report, HEAP) <= 0)
    return "invalid I2C count or heap value: ";
  const int64_t temperature = value(report, TEMP_CENTI);
  return temperature > -4000 && temperature < 12500
             ? NULL
             : "chip temperature outside plausible range: ";
}

static hal_status_t fields_differ(const jh_verify_keyed_t *report,
                                  jh_verify_result_t *result) {
  hal_status_t status =
      jh_verify_fail(result, "Phase 2 report fields differ: expected=");
  jh_verify_keyed_put_names(&result->message, &status, &keys);
  jh_put(&result->message, &status, ", actual=");
  jh_verify_keyed_put_keys(&result->message, &status, report);
  return status;
}

static hal_status_t judge(const jh_verify_keyed_t *report, bool passed,
                          const jh_verify_options_t *options,
                          jh_verify_result_t *result) {
  if (!passed)
    return jh_verify_keyed_fail(
        result, "no report with status=PASS; last report: ", &keys, report);
  if (!jh_verify_keyed_complete(&keys, report))
    return fields_differ(report, result);
  const char *found = identity_problem(report, options);
  if (found == NULL)
    found = callback_problem(report, options);
  if (found == NULL)
    found = reading_problem(report);
  return found != NULL ? jh_verify_keyed_fail(result, found, &keys, report)
                       : jh_verify_keyed_add(result, &keys, report);
}

static hal_status_t run(jh_verify_session_t *session,
                        const jh_verify_options_t *options,
                        jh_verify_result_t *result) {
  pinger_t pinger = {0};
  const jh_verify_keyed_wait_t wait = {
      .keys = &keys, .accept = reports_pass, .idle = ping, .context = &pinger};
  jh_verify_keyed_t report;
  bool passed = false;
  hal_status_t status = jh_verify_keyed_init(&report);
  if (status == HAL_OK)
    status = jh_verify_keyed_wait(session, options->timeout_ms, &wait, &report,
                                  &passed, result);
  if (status == HAL_OK)
    status = judge(&report, passed, options, result);
  jh_verify_keyed_destroy(&report);
  return status;
}

const jh_verify_fixture_t jh_verify_esp32s3_phase2 = {
    .name = "esp32s3_phase2",
    .accepted = JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_TIMEOUT |
                JH_VERIFY_OPT_ROOT | JH_VERIFY_OPT_ASSEMBLY,
    .required =
        JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_ROOT | JH_VERIFY_OPT_ASSEMBLY,
    .timeout_ms = 45000u,
    .baud = 115200u,
    .keep_lines_low = true,
    .wait_for_port = true,
    .pins = pins,
    .facts = facts,
    .run = run,
};
