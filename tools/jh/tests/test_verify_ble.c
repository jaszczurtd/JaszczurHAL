/* The verifiers of JH BLE Stream against a peripheral simulated behind
 * jh_ble_link_t, with its own clock: the fixture firmware of
 * tests/hardware/bluetooth_stream and the command router of example 26, each
 * as it should behave and with one fault at a time. */
#include "ble_device.h"
#include "jh_failure.h"
#include "jh_test_support.h"
#include "jh_verify.h"
#include <jb/array.h>
#include <stdio.h>
#include <string.h>

/* ---- The runs ------------------------------------------------------------ */

static void quiet(const char *text) { (void)text; }

/* Run fixture with the load of ble against a device with fault; the result is
 * for the caller to destroy. */
static hal_status_t run_load(const jh_verify_fixture_t *fixture, fault_t fault,
                             struct jh_verify_ble_options ble, device_t *device,
                             jh_verify_result_t *result) {
  const jh_verify_options_t options = {.assembly = "picow",
                                       .assembly_target = {"rp2040", 6},
                                       .assembly_board = {"picow", 5},
                                       .runtime = "baremetal",
                                       .timeout_ms = fixture->timeout_ms,
                                       .ble = &ble,
                                       .prompt = quiet};
  const jh_ble_link_t link = ble_device_link(device);
  jb_string_t message = {0};
  ble_device_reset(device, fault,
                   fixture == &jh_verify_bluetooth_stream_commands);
  device->now = 0xfffff000u; /* The clock wraps during the run. */
  hal_status_t status = jb_string_init(&message, jb_heap_allocator());
  if (status == HAL_OK)
    status = fixture->check(&options, &message);
  jb_string_destroy(&message);
  (void)expect(status == HAL_OK,
               "the default options of the fixture are valid");
  status = jh_verify_result_init(result);
  return status == HAL_OK ? fixture->run_link(&link, &options, result) : status;
}

static hal_status_t run(const jh_verify_fixture_t *fixture, fault_t fault,
                        device_t *device, jh_verify_result_t *result) {
  return run_load(fixture, fault, fixture->ble, device, result);
}

static int64_t number_of(const jh_verify_result_t *result, const char *group,
                         const char *name) {
  for (size_t i = 0; i < jb_vector_size(&result->fields); ++i) {
    const jh_verify_field_t *field = jb_vector_const_at(&result->fields, i);
    if (strcmp(field->name, name) == 0 && field->group != NULL &&
        strcmp(field->group, group) == 0)
      return field->number;
  }
  return -1;
}

static void stream_passes(void) {
  device_t device;
  jh_verify_result_t result;
  const hal_status_t status =
      run(&jh_verify_bluetooth_stream, FAULT_NONE, &device, &result);
  if (!expect(status == HAL_OK && result.outcome == JH_VERIFY_PASS,
              "a fixture that behaves passes"))
    (void)fprintf(stderr, "  %s\n", jb_string_data(&result.message));
  (void)expect(number_of(&result, "stream", "messages") == 3000 &&
                   number_of(&result, "reconnects", "cycles") == 50,
               "the stream and the reconnects ran in full");
  (void)expect(number_of(&result, "saturation", "dropped") == 4 &&
                   number_of(&result, "saturation", "retained") == RX_DEPTH &&
                   number_of(&result, "saturation", "overflows") == 1,
               "the saturated queue kept its oldest frames");
  /* 53 connections with a session, four recoveries and five refused ones. */
  (void)expect(
      number_of(&result, "security", "uniqueHandshakes") == 62 &&
          number_of(&result, "security", "backoffProbes") >= 29,
      "every handshake was new and the backoff was probed each second");
  (void)expect(device.command_writes == 1 && !device.connected,
               "one echo went as a write without response and the link is "
               "closed");
  jh_verify_result_destroy(&result);
}

/* 12.5 echoes a second for 300.5 s are 3756.25 echoes, of which 90% count. */
static void stream_fractions(void) {
  device_t device;
  jh_verify_result_t result;
  struct jh_verify_ble_options ble = jh_verify_bluetooth_stream.ble;
  ble.stream_ms = 300500;
  ble.stream_millihz = 12500;
  const hal_status_t status =
      run_load(&jh_verify_bluetooth_stream, FAULT_NONE, ble, &device, &result);
  if (!expect(status == HAL_OK && result.outcome == JH_VERIFY_PASS &&
                  number_of(&result, "stream", "messages") == 3757 &&
                  number_of(&result, "stream", "minimumMessages") == 3380 &&
                  number_of(&result, "stream", "requestedMs") == 300500 &&
                  number_of(&result, "stream", "requestedMilliHz") == 12500,
              "a stream of 12.5 echoes a second for 300.5 s"))
    (void)fprintf(stderr, "  messages %lld, minimum %lld: %s\n",
                  (long long)number_of(&result, "stream", "messages"),
                  (long long)number_of(&result, "stream", "minimumMessages"),
                  jb_string_data(&result.message));
  jh_verify_result_destroy(&result);
}

/* A device with fault fails the report with a message that holds wanted, or
 * stops the run with status. */
static void fails(const jh_verify_fixture_t *fixture, fault_t fault,
                  hal_status_t wanted_status, const char *wanted) {
  device_t device;
  jh_verify_result_t result;
  const hal_status_t status = run(fixture, fault, &device, &result);
  const bool verdict = status == HAL_OK && result.outcome == JH_VERIFY_FAIL;
  if (!expect(status == wanted_status && (wanted_status != HAL_OK || verdict) &&
                  strstr(jb_string_data(&result.message), wanted) != NULL,
              wanted))
    (void)fprintf(stderr, "  status %d: %s\n", (int)status,
                  jb_string_data(&result.message));
  (void)expect(!device.connected, "a run that ends early closes the link");
  jh_verify_result_destroy(&result);
}

static void stream_faults(void) {
  const jh_verify_fixture_t *fixture = &jh_verify_bluetooth_stream;
  fails(fixture, FAULT_VERSION, HAL_OK, "protocol version mismatch: 02");
  fails(fixture, FAULT_LOW_MTU, HAL_OK, "ATT MTU 60 is below 81");
  fails(fixture, FAULT_BAD_PROOF, HAL_OK, "device proof mismatch");
  fails(fixture, FAULT_REUSED_SESSION, HAL_OK, "reused session identifier: ");
  fails(fixture, FAULT_BAD_TAG, HAL_OK,
        "device DATA frame failed authentication");
  fails(fixture, FAULT_COUNTER_GAP, HAL_OK,
        "device counter gap: expected 5, got 6");
  fails(fixture, FAULT_WRONG_RUNTIME, HAL_OK,
        "fixture identity mismatch: expected=('rp2040', 'picow', 'baremetal'), "
        "actual=('rp2040', 'picow', 'freertos')");
  fails(fixture, FAULT_KEEPS_LINK, HAL_ETIMEOUT,
        "BLE peripheral did not disconnect");
  fails(fixture, FAULT_NO_RESTART_COUNT, HAL_OK,
        "firmware did not confirm exactly one BLE restart");
  fails(fixture, FAULT_SAME_BOOT, HAL_OK,
        "simulated power-loss did not produce a fresh MCU boot identifier");
  fails(fixture, FAULT_STALE_GENERATION, HAL_OK,
        "Stream did not observe the BLE generation during link loss");
  fails(fixture, FAULT_CORRUPT_ECHO, HAL_OK,
        "sustained stream message 99: echo mismatch");
  fails(fixture, FAULT_SLOW, HAL_OK, "sustained stream rate below acceptance");
  fails(fixture, FAULT_KEEPS_NEWEST, HAL_OK,
        "RX queue did not retain the expected oldest payloads: received=[b'");
  fails(fixture, FAULT_ANSWERS_REPLAY, HAL_OK, "unexpected notification: 0105");
  fails(fixture, FAULT_ANSWERS_FORGED, HAL_OK, "unexpected notification: 0105");
}

/* A HELLO answered during the backoff ends the run there: no later probe is
 * waited for. */
static void backoff_fault(void) {
  device_t device;
  jh_verify_result_t result;
  const hal_status_t status =
      run(&jh_verify_bluetooth_stream, FAULT_NO_BACKOFF, &device, &result);
  (void)expect(status == HAL_OK && result.outcome == JH_VERIFY_FAIL &&
                   strstr(jb_string_data(&result.message),
                          "unexpected notification: 0102") != NULL,
               "unexpected notification: 0102");
  (void)expect(device.backoff_until - device.now > BACKOFF_MS / 2u,
               "an answered HELLO ends the backoff probes");
  jh_verify_result_destroy(&result);
}

/* The simulated clock starts at zero. Waiting for a notification advances
 * it before the first read, waiting for link loss between successive reads. */
enum { STATE_WAIT_MS = 1000 };

static hal_status_t no_state(void *context, uint32_t timeout_ms,
                             bool *connected, jb_string_t *message) {
  const device_t *device = context;
  (void)expect(timeout_ms == STATE_WAIT_MS - device->now,
               "a state read gets only the time left in the wait");
  if (device->now == 0) {
    *connected = true;
    return HAL_OK;
  }
  *connected = false;
  const hal_status_t status = jh_append(message, "cannot read the state");
  return status == HAL_OK ? HAL_EIO : status;
}

/* A state of the link that cannot be read is no disconnect. */
static void state_unreadable(bool disconnect) {
  device_t device;
  jh_verify_result_t result;
  jh_ble_stream_t stream;
  jh_ble_link_t link = ble_device_link(&device);
  ble_device_reset(&device, FAULT_NONE, false);
  link.connected = no_state;
  if (!expect(jh_verify_result_init(&result) == HAL_OK, "result"))
    return;
  if (expect(jh_ble_stream_init(&stream, &link, STATE_WAIT_MS, &result) ==
                 HAL_OK,
             "stream")) {
    if (disconnect)
      jh_ble_stream_await_disconnect(&stream);
    else {
      jh_ble_payload_t payload;
      jh_ble_stream_receive(&stream, STATE_WAIT_MS, &payload);
    }
  }
  (void)expect(
      stream.status == HAL_EIO &&
          strcmp(jb_string_data(&result.message), "cannot read the state") == 0,
      "the wait stops when the state is unreadable");
  jh_ble_stream_destroy(&stream);
  jh_verify_result_destroy(&result);
}

static void commands(void) {
  const jh_verify_fixture_t *fixture = &jh_verify_bluetooth_stream_commands;
  device_t device;
  jh_verify_result_t result;
  const hal_status_t status = run(fixture, FAULT_NONE, &device, &result);
  if (!expect(status == HAL_OK && result.outcome == JH_VERIFY_PASS,
              "a command router that behaves passes"))
    (void)fprintf(stderr, "  %s\n", jb_string_data(&result.message));
  (void)expect(number_of(&result, "router", "requestChunks") == 11 &&
                   number_of(&result, "router", "responseChunks") == 11,
               "the 500-byte echo went in chunks of 50 bytes both ways");
  jh_verify_result_destroy(&result);
  fails(fixture, FAULT_READY_BOARD, HAL_OK,
        "ready identity mismatch: b'JBC1|rp2040|pico|baremetal|");
  fails(fixture, FAULT_ALLOWS_FORBIDDEN, HAL_OK,
        "source policy was not enforced: status=1 payload=b''");
  fails(fixture, FAULT_WRONG_COUNTER, HAL_OK, "metadata DATA counter mismatch");
}

/* The options a fixture refuses before it runs. */
static void refuses(const char *wanted, uint32_t timeout_ms,
                    struct jh_verify_ble_options ble) {
  const jh_verify_options_t options = {.timeout_ms = timeout_ms, .ble = &ble};
  jb_string_t message = {0};
  hal_status_t status = jb_string_init(&message, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_verify_bluetooth_stream.check(&options, &message);
  (void)expect(status == HAL_EINVAL &&
                   strcmp(jb_string_data(&message), wanted) == 0,
               wanted);
  jb_string_destroy(&message);
}

static void limits(void) {
  struct jh_verify_ble_options ble = jh_verify_bluetooth_stream.ble;
  refuses("--timeout-ms must be at least 1000", 999, ble);
  ble.reconnects = 49;
  refuses("--reconnects must be at least 50", 10000, ble);
  ble = jh_verify_bluetooth_stream.ble;
  ble.stream_ms = 299999;
  refuses("--stream-seconds must be at least 300", 10000, ble);
  ble = jh_verify_bluetooth_stream.ble;
  ble.stream_millihz = 100001;
  refuses("--stream-rate must be between 10 and 100", 10000, ble);
  ble = jh_verify_bluetooth_stream.ble;
  ble.saturation_frames = 2;
  refuses("--saturation-frames must be between 3 and 1024", 10000, ble);
  ble = jh_verify_bluetooth_stream.ble;
  ble.saturation_hold_ms = 1999;
  refuses("--saturation-hold-ms must be between 2000 and 30000", 10000, ble);
}

int main(void) {
  stream_passes();
  stream_fractions();
  stream_faults();
  backoff_fault();
  state_unreadable(true);
  state_unreadable(false);
  commands();
  limits();
  return expect_exit_status();
}
