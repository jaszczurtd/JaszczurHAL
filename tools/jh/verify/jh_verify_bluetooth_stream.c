/* tests/hardware/bluetooth_stream: the host is the BLE central of the fixture
 * and drives JH BLE Stream v1 through its lifecycle: authenticated echoes, a
 * restart of BLE, a watchdog reset, reconnects, a sustained stream, a
 * saturated RX queue and the rejection of replayed, skipped and forged DATA
 * with the authentication backoff. */
#include "hal/core/jh_endian.h"
#include "jh_ble_stream.h"
#include "jh_failure.h"
#include "jh_python_repr.h"
#include <inttypes.h>
#include <jb/array.h>
#include <jb/sha256.h>
#include <stdio.h>
#include <string.h>

#define TIMEOUT_MIN_MS 1000u
#define RECONNECTS_MIN 50u
#define STREAM_MS_MIN 300000u
#define STREAM_MILLIHZ_MIN 10000u
#define STREAM_MILLIHZ_MAX 100000u
/* A pass needs this share of the requested echoes, in percent. */
#define STREAM_ACCEPTANCE 90u
#define SATURATION_FRAMES_MIN 3u
#define SATURATION_HOLD_MIN_MS 2000u
#define SATURATION_HOLD_MAX_MS 30000u
#define AUTH_ATTEMPTS 5u
#define AUTH_BACKOFF_MS 30000u
#define AUTH_BACKOFF_MARGIN_MS 1000u
#define BACKOFF_PROBE_INTERVAL_MS 1000u
#define BACKOFF_PROBE_SILENCE_MS 200u
#define BACKOFF_LAST_PROBE_MARGIN_MS 500u
#define RESET_REASON_WATCHDOG 4u
#define PROGRESS_STEP 10u

enum {
  RX_QUEUE_DEPTH,
  TX_QUEUE_DEPTH,
  RECEIVED,
  ECHOED,
  RECEIVE_OVERFLOWS,
  DROPPED_RX,
  DROPPED_TX,
  RESTARTS,
  LIFECYCLE_FAILURES,
  BLE_GENERATION,
  STREAM_GENERATION,
  STATS
};

static const char stats_tag[] = "J5S1";
static const char boot_tag[] = "J5B1";
static const char identity_tag[] = "J5I1";
static const char *const runtimes[] = {"baremetal", "freertos", NULL};
/* Targets whose firmware resets itself through the watchdog on request. */
static const char *const power_loss_targets[] = {"rp2040", "rp2350-arm",
                                                 "stm32g474"};

typedef struct {
  jh_ble_stream_t stream;
  const jh_verify_options_t *options;
  const struct jh_verify_ble_options *ble;
  char address[JH_BLE_ADDRESS_SIZE]; /* Of the first connection. */
} run_t;

static void prompt(const run_t *run, const char *text) {
  if (jh_ble_stream_ok(&run->stream) && run->options->prompt != NULL)
    run->options->prompt(text);
}

static void add_numbers(run_t *run, const char *group, const char *const *names,
                        const int64_t *values, size_t count) {
  if (jh_ble_stream_ok(&run->stream))
    jh_ble_stream_keep(
        &run->stream,
        jh_verify_add_group(run->stream.result, group, names, values, count));
}

static void add_text(run_t *run, const char *name, const char *text) {
  if (jh_ble_stream_ok(&run->stream))
    jh_ble_stream_keep(&run->stream, jh_verify_add_text(run->stream.result,
                                                        name, jh_span(text)));
}

static void send_text(run_t *run, const char *command,
                      jh_ble_payload_t *answer) {
  jh_ble_stream_send(&run->stream, (const uint8_t *)command, strlen(command),
                     answer);
}

static void echo_text(run_t *run, const char *payload, const char *failure) {
  jh_ble_stream_echo(&run->stream, (const uint8_t *)payload, strlen(payload),
                     false, failure);
}

static void expect_text(run_t *run, const char *command, const char *answer,
                        const char *failure) {
  jh_ble_stream_expect(&run->stream, (const uint8_t *)command, strlen(command),
                       answer, failure);
}

static void fail_payload(run_t *run, const char *text,
                         const jh_ble_payload_t *payload) {
  if (!jh_ble_stream_ok(&run->stream))
    return;
  jh_ble_stream_fail(&run->stream, text);
  for (size_t i = 0; i < payload->size; ++i) {
    char digits[3];
    (void)snprintf(digits, sizeof digits, "%02x", payload->data[i]);
    jh_put(&run->stream.result->message, &run->stream.status, digits);
  }
}

static void request_stats(run_t *run, uint32_t values[STATS]) {
  jh_ble_payload_t answer;
  const size_t tag = sizeof stats_tag - 1;
  memset(values, 0, STATS * sizeof *values);
  send_text(run, "JHBL5/STATS", &answer);
  if (!jh_ble_stream_ok(&run->stream))
    return;
  if (answer.size != tag + 4u * STATS ||
      memcmp(answer.data, stats_tag, tag) != 0) {
    fail_payload(run, "malformed fixture stats: ", &answer);
    return;
  }
  for (size_t i = 0; i < STATS; ++i)
    values[i] = jh_load_le32(answer.data + tag + 4u * i);
}

static void request_boot(run_t *run, uint8_t *reason, uint64_t *boot_id) {
  jh_ble_payload_t answer;
  const size_t tag = sizeof boot_tag - 1;
  *reason = 0;
  *boot_id = 0;
  send_text(run, "JHBL5/BOOT", &answer);
  if (!jh_ble_stream_ok(&run->stream))
    return;
  if (answer.size != tag + 1u + 8u || memcmp(answer.data, boot_tag, tag) != 0) {
    fail_payload(run, "malformed fixture boot status: ", &answer);
    return;
  }
  *reason = answer.data[tag];
  *boot_id = jh_load_le64(answer.data + tag + 1u);
  if (*boot_id == 0)
    jh_ble_stream_fail(&run->stream,
                       "fixture returned an invalid zero boot identifier");
}

/* Append texts as the Python tuple of str they were reported as. */
static void put_tuple(jb_string_t *out, hal_status_t *status,
                      const jb_json_span_t *texts, size_t count) {
  jh_put(out, status, "(");
  for (size_t i = 0; i < count; ++i) {
    jh_put(out, status, i != 0 ? ", " : "");
    if (*status == HAL_OK)
      *status = jh_python_repr_append(out, texts[i]);
  }
  jh_put(out, status, ")");
}

/* Split payload at '|' into at most limit fields; the number found. */
static size_t split_fields(const jh_ble_payload_t *payload,
                           jb_json_span_t *fields, size_t limit) {
  size_t count = 0, start = 0;
  for (size_t i = 0; i <= payload->size; ++i)
    if (i == payload->size || payload->data[i] == '|') {
      if (count < limit)
        fields[count] =
            (jb_json_span_t){(const char *)payload->data + start, i - start};
      ++count;
      start = i + 1;
    }
  return count;
}

static bool is_ascii(const jh_ble_payload_t *payload) {
  for (size_t i = 0; i < payload->size; ++i)
    if (payload->data[i] >= 0x80)
      return false;
  return true;
}

/* The firmware must name the target, assembly and runtime of the run. */
static void check_identity(run_t *run) {
  jh_ble_payload_t answer;
  jb_json_span_t fields[4];
  send_text(run, "JHBL5/IDENTITY", &answer);
  if (!jh_ble_stream_ok(&run->stream))
    return;
  if (!is_ascii(&answer)) {
    jh_ble_stream_fail(&run->stream, "fixture identity is not ASCII");
    return;
  }
  if (split_fields(&answer, fields, COUNTOF(fields)) != COUNTOF(fields) ||
      !jh_span_equal(fields[0], jh_span(identity_tag))) {
    jh_ble_stream_fail_bytes(
        &run->stream, "malformed fixture identity: ", answer.data, answer.size);
    return;
  }
  const jb_json_span_t expected[3] = {run->options->assembly_target,
                                      jh_span(run->options->assembly),
                                      jh_span(run->options->runtime)};
  bool same = true;
  for (size_t i = 0; i < COUNTOF(expected); ++i) {
    if (fields[i + 1].length == 0) {
      jh_ble_stream_fail_bytes(&run->stream,
                               "incomplete fixture identity: ", answer.data,
                               answer.size);
      return;
    }
    same = same && jh_span_equal(fields[i + 1], expected[i]);
  }
  if (same)
    return;
  jb_string_t *out = &run->stream.result->message;
  jh_ble_stream_fail(&run->stream, "fixture identity mismatch: expected=");
  put_tuple(out, &run->stream.status, expected, COUNTOF(expected));
  jh_put(out, &run->stream.status, ", actual=");
  put_tuple(out, &run->stream.status, fields + 1, COUNTOF(expected));
}

/* The address of a new connection must be that of the first one. */
static void check_address(run_t *run, const char *failure) {
  char address[JH_BLE_ADDRESS_SIZE];
  jh_ble_stream_address(&run->stream, address);
  if (jh_ble_stream_ok(&run->stream) && strcmp(address, run->address) != 0)
    jh_ble_stream_fail(&run->stream, failure);
}

static void run_first_session(run_t *run) {
  jh_ble_stream_connect(&run->stream);
  check_identity(run);
  jh_ble_stream_echo(&run->stream, (const uint8_t *)"JHBL5/WRITE-COMMAND",
                     strlen("JHBL5/WRITE-COMMAND"), true,
                     "write-without-response DATA echo mismatch");
  jh_ble_stream_connected(&run->stream, "write-without-response DATA echo");
  jh_ble_stream_address(&run->stream, run->address);
  for (uint32_t i = 0; i < run->ble->burst && jh_ble_stream_ok(&run->stream);
       ++i) {
    char payload[24], failure[48];
    (void)snprintf(payload, sizeof payload, "echo-%02" PRIu32, i);
    (void)snprintf(failure, sizeof failure, "echo mismatch: %s", payload);
    echo_text(run, payload, failure);
  }
}

/* The firmware restarts Stream and BLE on request and counts it. */
static void run_restart(run_t *run) {
  static const char *const names[] = {"generationBefore", "generationAfter"};
  uint32_t before[STATS], after[STATS];
  prompt(run, "restart of BLE");
  request_stats(run, before);
  expect_text(run, "JHBL5/RESTART", "JHBL5/RESTARTING",
              "unexpected restart response: ");
  jh_ble_stream_await_disconnect(&run->stream);
  jh_ble_stream_connect(&run->stream);
  check_identity(run);
  check_address(run, "BLE address changed across subsystem restart");
  request_stats(run, after);
  if (!jh_ble_stream_ok(&run->stream))
    return;
  if (after[RESTARTS] != before[RESTARTS] + 1u)
    jh_ble_stream_fail(&run->stream,
                       "firmware did not confirm exactly one BLE restart");
  else if (after[LIFECYCLE_FAILURES] != before[LIFECYCLE_FAILURES])
    jh_ble_stream_fail(&run->stream,
                       "firmware reported a lifecycle restart failure");
  else if (after[BLE_GENERATION] == before[BLE_GENERATION])
    jh_ble_stream_fail(&run->stream,
                       "BLE generation did not change across restart");
  /* Stream ends before BLE in a restart, so its generation is checked after
   * the reconnects, which lose the link for real. */
  echo_text(run, "JHBL5/LIFECYCLE-RECOVERY",
            "stream did not recover after BLE restart");
  jh_ble_stream_connected(&run->stream, "lifecycle recovery echo");
  add_numbers(run, "lifecycle", names,
              (const int64_t[]){before[BLE_GENERATION], after[BLE_GENERATION]},
              COUNTOF(names));
}

static bool resets_on_request(const run_t *run) {
  for (size_t i = 0; i < COUNTOF(power_loss_targets); ++i)
    if (jh_span_equal(run->options->assembly_target,
                      jh_span(power_loss_targets[i])))
      return true;
  return false;
}

/* A watchdog reset of the MCU: a new boot identifier, the same address. */
static void run_power_loss(run_t *run) {
  static const char *const names[] = {"resetReasonBefore", "resetReasonAfter"};
  uint8_t reason_before, reason_after;
  uint64_t boot_before, boot_after;
  char text[96];
  if (!resets_on_request(run))
    return;
  prompt(run, "watchdog reset of the MCU");
  request_boot(run, &reason_before, &boot_before);
  expect_text(run, "JHBL5/POWER-LOSS", "JHBL5/POWER-LOSS-ARMED",
              "unexpected power-loss response: ");
  jh_ble_stream_await_disconnect(&run->stream);
  jh_ble_stream_connect(&run->stream);
  check_identity(run);
  check_address(run, "BLE address changed across MCU reset");
  request_boot(run, &reason_after, &boot_after);
  if (!jh_ble_stream_ok(&run->stream))
    return;
  if (boot_after == boot_before)
    jh_ble_stream_fail(
        &run->stream,
        "simulated power-loss did not produce a fresh MCU boot identifier");
  else if (reason_after != RESET_REASON_WATCHDOG) {
    (void)snprintf(text, sizeof text,
                   "simulated power-loss reset reason mismatch: expected=%u, "
                   "actual=%u",
                   RESET_REASON_WATCHDOG, reason_after);
    jh_ble_stream_fail(&run->stream, text);
  }
  echo_text(run, "JHBL5/POWER-LOSS-RECOVERY",
            "stream did not recover after MCU reset");
  jh_ble_stream_connected(&run->stream, "simulated power-loss recovery");
  add_numbers(run, "powerLoss", names,
              (const int64_t[]){reason_before, reason_after}, COUNTOF(names));
  (void)snprintf(text, sizeof text, "%016" PRIx64, boot_before);
  add_text(run, "bootIdBefore", text);
  (void)snprintf(text, sizeof text, "%016" PRIx64, boot_after);
  add_text(run, "bootIdAfter", text);
}

/* Every reconnect is a new authenticated session that echoes. */
static void run_reconnects(run_t *run) {
  static const char *const names[] = {"cycles"};
  uint32_t stats[STATS];
  char text[64];
  for (uint32_t cycle = 1;
       cycle <= run->ble->reconnects && jh_ble_stream_ok(&run->stream);
       ++cycle) {
    uint8_t payload[sizeof "JHBL5/RECONNECT" - 1 + 4];
    memcpy(payload, "JHBL5/RECONNECT", sizeof payload - 4);
    jh_store_le32(payload + sizeof payload - 4, cycle);
    jh_ble_stream_disconnect(&run->stream);
    jh_ble_stream_connect(&run->stream);
    (void)snprintf(text, sizeof text,
                   "reconnect %" PRIu32 ": authenticated echo mismatch", cycle);
    jh_ble_stream_echo(&run->stream, payload, sizeof payload, false, text);
    (void)snprintf(text, sizeof text, "reconnect echo %" PRIu32, cycle);
    jh_ble_stream_connected(&run->stream, text);
    if (jh_ble_stream_ok(&run->stream) &&
        (cycle % PROGRESS_STEP == 0 || cycle == run->ble->reconnects)) {
      (void)snprintf(text, sizeof text, "reconnect %" PRIu32 " of %" PRIu32,
                     cycle, run->ble->reconnects);
      prompt(run, text);
    }
  }
  request_stats(run, stats);
  if (jh_ble_stream_ok(&run->stream) &&
      stats[STREAM_GENERATION] != stats[BLE_GENERATION])
    jh_ble_stream_fail(
        &run->stream,
        "Stream did not observe the BLE generation during link loss");
  add_numbers(run, "reconnects", names, (const int64_t[]){run->ble->reconnects},
              COUNTOF(names));
}

/* Echoes at a steady rate: the device must keep up for the whole time. */
static void run_stream(run_t *run) {
  static const char *const names[] = {
      "requestedMs",     "requestedMilliHz", "elapsedMs", "messages",
      "minimumMessages", "meanMs",           "maxMs"};
  const uint32_t millihz = run->ble->stream_millihz;
  const uint32_t duration_ms = run->ble->stream_ms;
  uint64_t sent = 0, latency_ms = 0;
  uint32_t slowest_ms = 0;
  char text[176];
  (void)snprintf(text, sizeof text,
                 "stream of %" PRIu32 ".%03" PRIu32
                 " echoes a second for %" PRIu32 ".%03" PRIu32 " s",
                 millihz / 1000u, millihz % 1000u, duration_ms / 1000u,
                 duration_ms % 1000u);
  prompt(run, text);
  const uint32_t started = jh_ble_stream_now(&run->stream);
  while (jh_ble_stream_ok(&run->stream) &&
         jh_ble_stream_now(&run->stream) - started < duration_ms) {
    uint8_t payload[sizeof "JHBL5/SOAK" - 1 + 8 + 16];
    uint8_t digest[JB_SHA256_DIGEST_BYTES];
    uint8_t *marker = payload + sizeof "JHBL5/SOAK" - 1;
    jb_sha256_context_t sha;
    memcpy(payload, "JHBL5/SOAK", sizeof "JHBL5/SOAK" - 1);
    jh_store_le64(marker, sent);
    jb_sha256_init(&sha);
    jb_sha256_update(&sha, marker, 8);
    jb_sha256_final(&sha, digest);
    memcpy(marker + 8, digest, 16);
    (void)snprintf(text, sizeof text,
                   "sustained stream message %" PRIu64 ": echo mismatch", sent);
    const uint32_t asked = jh_ble_stream_now(&run->stream);
    jh_ble_stream_echo(&run->stream, payload, sizeof payload, false, text);
    const uint32_t took = jh_ble_stream_now(&run->stream) - asked;
    latency_ms += took;
    slowest_ms = took > slowest_ms ? took : slowest_ms;
    ++sent;
    jh_ble_stream_sleep_until(&run->stream,
                              started + (uint32_t)(sent * 1000000u / millihz));
  }
  if (!jh_ble_stream_ok(&run->stream))
    return;
  const uint32_t elapsed_ms = jh_ble_stream_now(&run->stream) - started;
  /* duration_ms * millihz counts the requested echoes a million times. */
  const uint64_t minimum =
      (uint64_t)duration_ms * millihz * STREAM_ACCEPTANCE / 100000000u;
  /* The rate over the time the echoes really took counts as well. */
  if (sent < minimum ||
      sent * 100000000u < (uint64_t)STREAM_ACCEPTANCE * millihz * elapsed_ms) {
    (void)snprintf(
        text, sizeof text,
        "sustained stream rate below acceptance: requested_ms=%" PRIu32
        " requested_millihz=%" PRIu32 " elapsed_ms=%" PRIu32
        " messages=%" PRIu64 " minimum_messages=%" PRIu64,
        duration_ms, millihz, elapsed_ms, sent, minimum);
    jh_ble_stream_fail(&run->stream, text);
    return;
  }
  add_numbers(run, "stream", names,
              (const int64_t[]){duration_ms, millihz, elapsed_ms, (int64_t)sent,
                                (int64_t)minimum, (int64_t)(latency_ms / sent),
                                slowest_ms},
              COUNTOF(names));
}

static size_t queue_payload(uint8_t *payload, uint32_t index) {
  const size_t tag = sizeof "JHBL5/QUEUE" - 1;
  memcpy(payload, "JHBL5/QUEUE", tag);
  jh_store_le32(payload + tag, index);
  return tag + 4;
}

/* Fail with the payloads the device kept, as a Python list of bytes. */
static void fail_retained(run_t *run, const jb_vector_t *retained) {
  jb_string_t *out = &run->stream.result->message;
  jh_ble_stream_fail(
      &run->stream,
      "RX queue did not retain the expected oldest payloads: received=[");
  for (size_t i = 0; i < jb_vector_size(retained); ++i) {
    const jh_ble_payload_t *payload = jb_vector_const_at(retained, i);
    jh_put(out, &run->stream.status, i != 0 ? ", " : "");
    if (run->stream.status == HAL_OK)
      run->stream.status = jh_python_bytes_repr_append(
          out, (jb_json_span_t){(const char *)payload->data, payload->size});
  }
  jh_put(out, &run->stream.status, "]");
}

/* Take the depth oldest frames of the burst back, after the hold. */
static void take_retained(run_t *run, uint32_t depth) {
  jb_vector_t retained = {0};
  bool same = true;
  jh_ble_stream_keep(
      &run->stream,
      jb_vector_init(&retained, sizeof(jh_ble_payload_t), jb_heap_allocator()));
  for (uint32_t i = 0; i < depth && jh_ble_stream_ok(&run->stream); ++i) {
    jh_ble_payload_t payload;
    uint8_t expected[JH_BLE_STREAM_PAYLOAD_MAX];
    const size_t size = queue_payload(expected, i);
    jh_ble_stream_receive(&run->stream,
                          run->stream.timeout_ms +
                              (i == 0 ? run->ble->saturation_hold_ms : 0u),
                          &payload);
    same = same && payload.size == size &&
           memcmp(payload.data, expected, size) == 0;
    if (jh_ble_stream_ok(&run->stream))
      jh_ble_stream_keep(&run->stream,
                         jb_vector_append(&retained, &payload, 1));
  }
  if (jh_ble_stream_ok(&run->stream) && !same)
    fail_retained(run, &retained);
  jb_vector_destroy(&retained);
}

/* More frames than the RX queue holds while the firmware does not drain it:
 * the oldest stay, the rest is counted as dropped. */
static void run_saturation(run_t *run) {
  static const char *const names[] = {"frames", "retained", "dropped",
                                      "overflows"};
  const uint32_t frames = run->ble->saturation_frames;
  const uint32_t hold_ms = run->ble->saturation_hold_ms;
  uint32_t before[STATS], after[STATS];
  uint8_t command[sizeof "JHBL5/SATURATE" - 1 + 4];
  char text[112];
  prompt(run, "saturation of the RX queue");
  request_stats(run, before);
  if (!jh_ble_stream_ok(&run->stream))
    return;
  const uint32_t depth = before[RX_QUEUE_DEPTH];
  if (depth < 2u || frames <= depth) {
    (void)snprintf(text, sizeof text,
                   depth < 2u ? "invalid firmware RX queue depth: %" PRIu32
                              : "--saturation-frames must exceed the firmware "
                                "RX queue depth (%" PRIu32 ")",
                   depth);
    jh_ble_stream_fail(&run->stream, text);
    return;
  }
  memcpy(command, "JHBL5/SATURATE", sizeof command - 4);
  jh_store_le32(command + sizeof command - 4, hold_ms);
  jh_ble_stream_expect(&run->stream, command, sizeof command,
                       "JHBL5/SATURATE-READY",
                       "unexpected saturation response: ");
  const uint32_t started = jh_ble_stream_now(&run->stream);
  for (uint32_t i = 0; i < frames; ++i) {
    uint8_t payload[JH_BLE_STREAM_PAYLOAD_MAX];
    jh_ble_stream_send_only(&run->stream, payload, queue_payload(payload, i),
                            false);
  }
  const uint32_t burst_ms = jh_ble_stream_now(&run->stream) - started;
  if (jh_ble_stream_ok(&run->stream) && burst_ms >= hold_ms) {
    (void)snprintf(text, sizeof text,
                   "saturation burst exceeded the requested firmware hold "
                   "window: %" PRIu32 " ms >= %" PRIu32 " ms",
                   burst_ms, hold_ms);
    jh_ble_stream_fail(&run->stream, text);
  }
  take_retained(run, depth);
  jh_ble_stream_silence(&run->stream, JH_BLE_STREAM_SILENCE_MS);
  echo_text(run, "JHBL5/QUEUE-RECOVERY",
            "authenticated echo did not recover after saturation");
  request_stats(run, after);
  if (!jh_ble_stream_ok(&run->stream))
    return;
  const uint32_t dropped = after[DROPPED_RX] - before[DROPPED_RX];
  const uint32_t overflows =
      after[RECEIVE_OVERFLOWS] - before[RECEIVE_OVERFLOWS];
  text[0] = '\0';
  if (dropped != frames - depth)
    (void)snprintf(text, sizeof text,
                   "RX drop oracle mismatch: expected %" PRIu32
                   ", got %" PRIu32,
                   frames - depth, dropped);
  else if (overflows != 1u)
    (void)snprintf(text, sizeof text,
                   "RX overflow oracle mismatch: expected 1, got %" PRIu32,
                   overflows);
  else if (after[LIFECYCLE_FAILURES] != before[LIFECYCLE_FAILURES])
    (void)snprintf(text, sizeof text,
                   "firmware reported a lifecycle failure during saturation");
  if (text[0] != '\0') {
    jh_ble_stream_fail(&run->stream, text);
    return;
  }
  add_numbers(run, "saturation", names,
              (const int64_t[]){frames, depth, dropped, overflows},
              COUNTOF(names));
}

/* A new session on the open link that echoes: the firmware kept running. */
static void recover(run_t *run, const char *after) {
  char payload[48], text[64];
  jh_ble_stream_authenticate(&run->stream, false);
  (void)snprintf(payload, sizeof payload, "JHBL5/SECURITY-RECOVERY/%s", after);
  (void)snprintf(text, sizeof text, "security recovery echo failed after %s",
                 after);
  echo_text(run, payload, text);
  (void)snprintf(text, sizeof text, "security recovery after %s", after);
  jh_ble_stream_connected(&run->stream, text);
}

/* Write a DATA frame the device must drop without an answer. */
static void send_rejected(run_t *run, const char *payload, uint64_t counter,
                          bool forge) {
  uint8_t frame[JH_BLE_STREAM_FRAME_MAX];
  if (!jh_ble_stream_ok(&run->stream))
    return;
  const size_t size =
      jh_ble_stream_data_frame(&run->stream, (const uint8_t *)payload,
                               strlen(payload), counter, forge, frame);
  jh_ble_stream_write(&run->stream, frame, size, false);
  jh_ble_stream_silence(&run->stream, JH_BLE_STREAM_SILENCE_MS);
}

static void probe_backoff(run_t *run, uint32_t at_ms, uint32_t *probes) {
  jh_ble_stream_sleep_until(&run->stream, at_ms);
  jh_ble_stream_hello_only(&run->stream);
  jh_ble_stream_silence(&run->stream, BACKOFF_PROBE_SILENCE_MS);
  ++*probes;
}

/* Failed proofs use up the attempts; the device then ignores every HELLO
 * until its backoff ends, and accepts one again after it. */
static void run_backoff(run_t *run) {
  static const char *const names[] = {"backoffProbes", "uniqueHandshakes"};
  uint32_t probes = 0;
  prompt(run, "authentication backoff of 30 s");
  for (uint32_t attempt = 0; attempt < AUTH_ATTEMPTS; ++attempt)
    jh_ble_stream_authenticate(&run->stream, true);
  if (!jh_ble_stream_ok(&run->stream))
    return;
  const uint32_t began = run->stream.auth_started_ms;
  const uint32_t last_probe =
      began + AUTH_BACKOFF_MS - BACKOFF_LAST_PROBE_MARGIN_MS;
  for (uint32_t at = jh_ble_stream_now(&run->stream);
       jh_ble_stream_ok(&run->stream) &&
       last_probe - at - 1u < JH_VERIFY_TIMEOUT_MAX;
       at += BACKOFF_PROBE_INTERVAL_MS)
    probe_backoff(run, at, &probes);
  if (jh_ble_stream_ok(&run->stream))
    probe_backoff(run, last_probe, &probes);
  if (jh_ble_stream_ok(&run->stream)) {
    const uint32_t left = began + AUTH_BACKOFF_MS + AUTH_BACKOFF_MARGIN_MS -
                          jh_ble_stream_now(&run->stream);
    if (left - 1u < JH_VERIFY_TIMEOUT_MAX)
      jh_ble_stream_silence(&run->stream, left);
  }
  recover(run, "backoff");
  add_numbers(run, "security", names,
              (const int64_t[]){
                  probes, (int64_t)jh_ble_stream_handshakes(&run->stream)},
              COUNTOF(names));
}

/* Replayed, skipped and forged DATA frames get no answer, and a new
 * session works after each. */
static void run_security(run_t *run) {
  prompt(run, "replayed, skipped and forged DATA");
  send_rejected(run, "replay", run->stream.tx_counter, false);
  recover(run, "replay");
  send_rejected(run, "gap", run->stream.tx_counter + 2u, false);
  recover(run, "gap");
  send_rejected(run, "forged", run->stream.tx_counter + 1u, true);
  recover(run, "forged");
  run_backoff(run);
}

static void add_identity(run_t *run) {
  static const char *const names[] = {"version", "capabilities", "mtu"};
  if (!jh_ble_stream_ok(&run->stream))
    return;
  jh_ble_stream_keep(&run->stream,
                     jh_verify_add_text(run->stream.result, "target",
                                        run->options->assembly_target));
  add_text(run, "assembly", run->options->assembly);
  add_text(run, "runtime", run->options->runtime);
  add_text(run, "address", run->address);
  if (jh_ble_stream_ok(&run->stream))
    jh_ble_stream_keep(
        &run->stream,
        jh_verify_add_number(run->stream.result, "burst", run->ble->burst));
  add_numbers(run, "metadata", names,
              (const int64_t[]){JH_BLE_STREAM_VERSION, run->stream.capabilities,
                                run->stream.mtu},
              COUNTOF(names));
}

static hal_status_t run_link(const jh_ble_link_t *link,
                             const jh_verify_options_t *options,
                             jh_verify_result_t *result) {
  run_t run = {.options = options, .ble = options->ble};
  hal_status_t status =
      jh_ble_stream_init(&run.stream, link, options->timeout_ms, result);
  if (status == HAL_OK) {
    run_first_session(&run);
    add_identity(&run);
    run_restart(&run);
    run_power_loss(&run);
    run_reconnects(&run);
    run_stream(&run);
    run_saturation(&run);
    run_security(&run);
    jh_ble_stream_connected(&run.stream, "final security recovery");
    jh_ble_stream_close(&run.stream);
    status = run.stream.status;
  }
  jh_ble_stream_destroy(&run.stream);
  return status;
}

static hal_status_t refuse(jb_string_t *message, const char *text) {
  const hal_status_t status = jh_append(message, text);
  return status == HAL_OK ? HAL_EINVAL : status;
}

static hal_status_t check(const jh_verify_options_t *options,
                          jb_string_t *message) {
  const struct jh_verify_ble_options *ble = options->ble;
  if (options->timeout_ms < TIMEOUT_MIN_MS)
    return refuse(message, "--timeout-ms must be at least 1000");
  if (ble->reconnects < RECONNECTS_MIN)
    return refuse(message, "--reconnects must be at least 50");
  if (ble->stream_ms < STREAM_MS_MIN)
    return refuse(message, "--stream-seconds must be at least 300");
  if (ble->stream_millihz < STREAM_MILLIHZ_MIN ||
      ble->stream_millihz > STREAM_MILLIHZ_MAX)
    return refuse(message, "--stream-rate must be between 10 and 100");
  if (ble->saturation_frames < SATURATION_FRAMES_MIN ||
      ble->saturation_frames > JH_VERIFY_BLE_FRAMES_MAX)
    return refuse(message, "--saturation-frames must be between 3 and 1024");
  if (ble->saturation_hold_ms < SATURATION_HOLD_MIN_MS ||
      ble->saturation_hold_ms > SATURATION_HOLD_MAX_MS)
    return refuse(message,
                  "--saturation-hold-ms must be between 2000 and 30000");
  return HAL_OK;
}

/* No fact, but the target and board of --assembly. */
static const jh_verify_fact_t assembly_ids[] = {{0}};

const jh_verify_fixture_t jh_verify_bluetooth_stream = {
    .name = "bluetooth_stream",
    .accepted = JH_VERIFY_OPT_ROOT | JH_VERIFY_OPT_ASSEMBLY |
                JH_VERIFY_OPT_RUNTIME | JH_VERIFY_OPT_TIMEOUT |
                JH_VERIFY_OPT_BLE | JH_VERIFY_OPT_BLE_LOAD,
    .required =
        JH_VERIFY_OPT_ROOT | JH_VERIFY_OPT_ASSEMBLY | JH_VERIFY_OPT_RUNTIME,
    .runtimes = runtimes,
    .timeout_ms = 10000u,
    .facts = assembly_ids,
    .check = check,
    .ble = {.name = "JH Stream HW",
            .reconnects = RECONNECTS_MIN,
            .burst = 12u,
            .stream_ms = STREAM_MS_MIN,
            .stream_millihz = STREAM_MILLIHZ_MIN,
            .saturation_frames = 12u,
            .saturation_hold_ms = 5000u},
    .run_link = run_link,
};
