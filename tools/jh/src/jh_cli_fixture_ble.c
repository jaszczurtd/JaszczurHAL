/* jh fixture verify for the fixtures of JH BLE Stream: their options and the
 * BlueZ link of the run. */
#include "jh_cli_fixture_ble.h"

#include "jh_bluez.h"
#include <string.h>

/* The widest values the options take; a fixture narrows them in its check. */
#define COUNT_MAX 1000000u
#define MILLIHZ_MAX 1000000u

static bool is_hex(char c) {
  return jh_ascii_is_digit(c) || (c >= 'A' && c <= 'F') ||
         (c >= 'a' && c <= 'f');
}

/* Six bytes in hexadecimal digits with colons between them. */
static bool is_address(const char *text) {
  if (strlen(text) != JH_BLE_ADDRESS_SIZE - 1u)
    return false;
  for (size_t i = 0; i < JH_BLE_ADDRESS_SIZE - 1u; ++i)
    if (i % 3u == 2u ? text[i] != ':' : !is_hex(text[i]))
      return false;
  return true;
}

static uint32_t count_of(jh_cli_t *ctx, jh_option_id_t option,
                         uint32_t fallback, uint32_t maximum,
                         const char *message) {
  return (uint32_t)jh_cli_count(ctx, option, fallback, maximum, message);
}

/* A decimal number with at most three decimal places, in thousandths. */
static uint32_t thousandths_of(jh_cli_t *ctx, jh_option_id_t option,
                               uint32_t fallback, uint32_t maximum,
                               const char *message) {
  if (!ctx->args.present[option] || ctx->failure.status != HAL_OK)
    return fallback;
  const char *text = ctx->args.values[option];
  uint64_t value = 0;
  size_t at = 0, places = 0;
  for (; jh_ascii_is_digit(text[at]) && value <= maximum; ++at)
    value = value * 10u + (uint64_t)(text[at] - '0');
  bool valid = at != 0;
  if (text[at] == '.') {
    for (++at; jh_ascii_is_digit(text[at]) && places < 3u; ++at, ++places)
      value = value * 10u + (uint64_t)(text[at] - '0');
    valid = valid && places != 0;
  }
  for (; places < 3u; ++places)
    value *= 10u;
  valid = valid && text[at] == '\0' && value <= maximum;
  (void)jh_cli_require(ctx, valid ? HAL_OK : HAL_EINVAL, 2, message);
  return valid ? (uint32_t)value : fallback;
}

bool jh_cli_fixture_ble_read(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                             jh_verify_options_t *options,
                             struct jh_verify_ble_options *ble) {
  if (fixture->run_link == NULL)
    return true;
  *ble = fixture->ble;
  options->ble = ble;
  if (ctx->args.present[opt_address]) {
    ble->address = ctx->args.values[opt_address];
    if (!is_address(ble->address))
      return jh_cli_require(ctx, HAL_EINVAL, 2,
                            "--address requires six bytes as "
                            "AA:BB:CC:DD:EE:FF");
  }
  if (ctx->args.present[opt_name])
    ble->name = ctx->args.values[opt_name];
  ble->reconnects =
      count_of(ctx, opt_reconnects, ble->reconnects, COUNT_MAX,
               "--reconnects requires an integer of at most 1000000");
  ble->burst = jh_cli_fixture_positive(
      ctx, opt_burst, ble->burst, COUNT_MAX,
      "--burst requires a positive integer of at most 1000000");
  ble->stream_ms = thousandths_of(
      ctx, opt_stream_seconds, ble->stream_ms, JH_VERIFY_TIMEOUT_MAX,
      "--stream-seconds requires a number of at most 2147483.647 with at most "
      "three decimal places");
  ble->stream_millihz = thousandths_of(
      ctx, opt_stream_rate, ble->stream_millihz, MILLIHZ_MAX,
      "--stream-rate requires a number with at most three decimal places");
  ble->saturation_frames =
      count_of(ctx, opt_saturation_frames, ble->saturation_frames, COUNT_MAX,
               "--saturation-frames requires an integer");
  ble->saturation_hold_ms =
      count_of(ctx, opt_saturation_hold_ms, ble->saturation_hold_ms, COUNT_MAX,
               "--saturation-hold-ms requires an integer");
  return ctx->failure.status == HAL_OK;
}

bool jh_cli_fixture_ble_run(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                            const jh_verify_options_t *options,
                            jh_verify_result_t *result, hal_status_t *status) {
  jh_bluez_t *bluez = NULL;
  jb_string_t message = {0};
  hal_status_t opened = jb_string_init(&message, jb_heap_allocator());
  if (opened == HAL_OK)
    opened = jh_bluez_open(NULL, options->ble->address, options->ble->name,
                           &bluez, &message);
  if (opened == HAL_OK)
    *status = fixture->run_link(jh_bluez_link(bluez), options, result);
  else if (opened == HAL_ENOMEM || jb_string_size(&message) == 0)
    (void)jh_cli_ok(ctx, opened);
  else
    (void)jh_cli_error(ctx, opened, 3,
                       JH_PARTS(jh_span(fixture->name), jh_span(": "),
                                jh_string_span(&message)));
  jh_bluez_close(bluez);
  jb_string_destroy(&message);
  return opened == HAL_OK;
}
