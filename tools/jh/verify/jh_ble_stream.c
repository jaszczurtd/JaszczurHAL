#include "jh_ble_stream.h"

#include "hal/core/jh_endian.h"
#include "hal/security/jh_secure_random.h" /* jh_constant_time_compare */
#include "jh_failure.h"
#include <bearssl.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#define HEADER_SIZE 4u
#define PROOF_SIZE 32u
#define COUNTER_SIZE 8u
#define TAG_SIZE 16u
#define SEAL_SIZE 12u /* Nonce and associated data of one DATA frame. */
#define CLIENT_CAPABILITIES 0x0003u
#define DEVICE_CAPABILITIES 0x0003u
#define POLL_MS 20u
#define HELLO_BODY (2u + JH_BLE_STREAM_NONCE_SIZE)
#define HELLO_ACK_BODY                                                         \
  (2u + JH_BLE_STREAM_SESSION_SIZE + JH_BLE_STREAM_NONCE_SIZE + PROOF_SIZE)

enum { TO_CLIENT = 1, TO_DEVICE = 2 };
/* What a proof or a key of the handshake transcript is for. */
enum { DEVICE_PROOF = 1, CLIENT_PROOF, KEY_TO_CLIENT, KEY_TO_DEVICE };

static const char profile[] = "JH BLE Stream";
/* Public test material of the fixture firmware, never a product secret. */
static const uint8_t secret[32] = {
    0x8f, 0x2c, 0x51, 0xe4, 0xb7, 0x0d, 0x93, 0xa6, 0x14, 0x7b, 0xc8,
    0x35, 0x6e, 0xf1, 0x2a, 0x59, 0xd3, 0x60, 0x8b, 0x47, 0xe2, 0x1c,
    0x75, 0xb0, 0x39, 0xa8, 0x4f, 0xd6, 0x62, 0x1e, 0xc4, 0x97};

hal_status_t jh_ble_stream_init(jh_ble_stream_t *stream,
                                const jh_ble_link_t *link, uint32_t timeout_ms,
                                jh_verify_result_t *result) {
  memset(stream, 0, sizeof *stream);
  stream->link = link;
  stream->result = result;
  stream->timeout_ms = timeout_ms;
  const jb_allocator_t *heap = jb_heap_allocator();
  hal_status_t status =
      jb_vector_init(&stream->sessions, JH_BLE_STREAM_SESSION_SIZE, heap);
  if (status == HAL_OK)
    status = jb_vector_init(&stream->nonces, JH_BLE_STREAM_NONCE_SIZE, heap);
  if (status == HAL_OK)
    status = jb_string_init(&stream->reason, heap);
  const br_prng_seeder seed = br_prng_seeder_system(NULL);
  br_hmac_drbg_init(&stream->random, &br_sha256_vtable, NULL, 0);
  if (status == HAL_OK && (seed == NULL || seed(&stream->random.vtable) == 0))
    status = jh_verify_stop(result, HAL_EIO,
                            "the host has no source of random numbers");
  stream->status = status;
  return status;
}

void jh_ble_stream_destroy(jh_ble_stream_t *stream) {
  jb_string_destroy(&stream->reason);
  jb_vector_destroy(&stream->nonces);
  jb_vector_destroy(&stream->sessions);
}

bool jh_ble_stream_ok(const jh_ble_stream_t *stream) {
  return jh_verify_passing(stream->status, stream->result);
}

void jh_ble_stream_keep(jh_ble_stream_t *stream, hal_status_t status) {
  if (stream->status == HAL_OK && status != HAL_OK)
    stream->status = status;
}

void jh_ble_stream_fail(jh_ble_stream_t *stream, const char *text) {
  if (jh_ble_stream_ok(stream))
    jh_ble_stream_keep(stream, jh_verify_fail(stream->result, text));
}

void jh_ble_stream_fail_bytes(jh_ble_stream_t *stream, const char *text,
                              const uint8_t *bytes, size_t size) {
  if (jh_ble_stream_ok(stream))
    jh_ble_stream_keep(
        stream,
        jh_verify_fail_bytes(stream->result, text,
                             (jb_json_span_t){(const char *)bytes, size}));
}

void jh_ble_stream_stop(jh_ble_stream_t *stream, hal_status_t status,
                        const char *text) {
  if (jh_ble_stream_ok(stream))
    stream->status = jh_verify_stop(stream->result, status, text);
}

static void fail_hex(jh_ble_stream_t *stream, const char *text,
                     const uint8_t *bytes, size_t size) {
  if (!jh_ble_stream_ok(stream))
    return;
  hal_status_t status = jh_verify_fail(stream->result, text);
  for (size_t i = 0; i < size; ++i) {
    char digits[3];
    (void)snprintf(digits, sizeof digits, "%02x", bytes[i]);
    jh_put(&stream->result->message, &status, digits);
  }
  jh_ble_stream_keep(stream, status);
}

/* The outcome of a link operation: a service that differs from the profile
 * fails the report, anything else leaves the run without a verdict. */
static bool link_done(jh_ble_stream_t *stream, hal_status_t status) {
  if (status == HAL_OK)
    return true;
  const char *reason = jb_string_size(&stream->reason) != 0
                           ? jb_string_data(&stream->reason)
                           : "the Bluetooth stack of the host failed";
  if (status == HAL_EPROTO)
    jh_ble_stream_fail(stream, reason);
  else
    jh_ble_stream_stop(stream, status, reason);
  return false;
}

uint32_t jh_ble_stream_now(const jh_ble_stream_t *stream) {
  return stream->link->clock_ms(stream->link->context);
}

void jh_ble_stream_sleep_until(const jh_ble_stream_t *stream, uint32_t at_ms) {
  const uint32_t ahead = at_ms - jh_ble_stream_now(stream);
  if (ahead != 0 && ahead <= JH_VERIFY_TIMEOUT_MAX)
    stream->link->sleep_ms(stream->link->context, ahead);
}

static void check_connected(jh_ble_stream_t *stream, const char *operation,
                            uint32_t timeout_ms) {
  if (!jh_ble_stream_ok(stream))
    return;
  bool connected = false;
  jb_string_clear(&stream->reason);
  if (!link_done(stream,
                 stream->link->connected(stream->link->context, timeout_ms,
                                         &connected, &stream->reason)))
    return;
  if (!connected) {
    jh_ble_stream_fail(stream, "BLE link was lost during ");
    jh_put(&stream->result->message, &stream->status, operation);
  }
}

void jh_ble_stream_connected(jh_ble_stream_t *stream, const char *operation) {
  check_connected(stream, operation, stream->timeout_ms);
}

static void check_frame(jh_ble_stream_t *stream, const uint8_t *frame,
                        size_t size, jh_ble_frame_t type) {
  char text[96] = "";
  if (size < HEADER_SIZE) {
    fail_hex(stream, "truncated frame header: ", frame, size);
    return;
  }
  const size_t body = size - HEADER_SIZE;
  if (frame[0] != JH_BLE_STREAM_VERSION)
    (void)snprintf(text, sizeof text,
                   "frame version mismatch: expected %u, got %u",
                   JH_BLE_STREAM_VERSION, frame[0]);
  else if (frame[1] != type)
    (void)snprintf(text, sizeof text,
                   "unexpected notification type: expected 0x%02x, got 0x%02x",
                   (unsigned)type, frame[1]);
  else if (frame[2] != 0)
    (void)snprintf(text, sizeof text,
                   "reserved frame flags are non-zero: 0x%02x", frame[2]);
  else if (frame[3] != body)
    (void)snprintf(text, sizeof text,
                   "frame body length mismatch: header=%u, actual=%zu",
                   frame[3], body);
  if (text[0] != '\0')
    jh_ble_stream_fail(stream, text);
}

/* The next notification, which must be a frame of type, into frame of
 * JH_BLE_VALUE_MAX bytes. Its size, or 0 when the run stopped. */
static size_t next_frame(jh_ble_stream_t *stream, jh_ble_frame_t type,
                         uint32_t timeout_ms, uint8_t *frame) {
  const uint32_t started = jh_ble_stream_now(stream);
  char text[64];
  while (jh_ble_stream_ok(stream)) {
    const uint32_t elapsed = jh_ble_stream_now(stream) - started;
    const uint32_t left = elapsed < timeout_ms ? timeout_ms - elapsed : 0;
    size_t size = 0;
    jb_string_clear(&stream->reason);
    const hal_status_t status = stream->link->take(
        stream->link->context, left < POLL_MS ? left : POLL_MS, frame,
        JH_BLE_VALUE_MAX, &size, &stream->reason);
    if (status == HAL_OK) {
      check_frame(stream, frame, size, type);
      return jh_ble_stream_ok(stream) ? size : 0;
    }
    if (status != HAL_ETIMEOUT) {
      (void)link_done(stream, status);
      break;
    }
    const uint32_t waited = jh_ble_stream_now(stream) - started;
    if (waited >= timeout_ms) {
      (void)snprintf(text, sizeof text, "notification type 0x%02x timed out",
                     (unsigned)type);
      jh_ble_stream_stop(stream, HAL_ETIMEOUT, text);
      break;
    }
    (void)snprintf(text, sizeof text, "notification wait for frame type 0x%02x",
                   (unsigned)type);
    check_connected(stream, text, timeout_ms - waited);
  }
  return 0;
}

void jh_ble_stream_write(jh_ble_stream_t *stream, const uint8_t *frame,
                         size_t size, bool command) {
  if (!jh_ble_stream_ok(stream))
    return;
  jb_string_clear(&stream->reason);
  (void)link_done(stream, stream->link->write(stream->link->context, frame,
                                              size, command, &stream->reason));
}

void jh_ble_stream_silence(jh_ble_stream_t *stream, uint32_t ms) {
  const uint32_t started = jh_ble_stream_now(stream);
  uint8_t frame[JH_BLE_VALUE_MAX];
  while (jh_ble_stream_ok(stream)) {
    const uint32_t elapsed = jh_ble_stream_now(stream) - started;
    const uint32_t left = elapsed < ms ? ms - elapsed : 0;
    size_t size = 0;
    jb_string_clear(&stream->reason);
    const hal_status_t status = stream->link->take(
        stream->link->context, left < POLL_MS ? left : POLL_MS, frame,
        sizeof frame, &size, &stream->reason);
    if (status == HAL_OK)
      fail_hex(stream, "unexpected notification: ", frame, size);
    else if (status != HAL_ETIMEOUT)
      (void)link_done(stream, status);
    jh_ble_stream_connected(stream, "negative-response window");
    if (left == 0)
      break;
  }
}

/* HMAC-SHA256 of the handshake transcript for purpose. */
static void derive(const jh_ble_stream_t *stream, uint8_t purpose,
                   uint8_t out[PROOF_SIZE]) {
  uint8_t pair[4];
  jh_store_le16(pair, stream->capabilities);
  jh_store_le16(pair + 2, CLIENT_CAPABILITIES);
  const uint8_t version = JH_BLE_STREAM_VERSION;
  br_hmac_key_context key;
  br_hmac_context hmac;
  br_hmac_key_init(&key, &br_sha256_vtable, secret, sizeof secret);
  br_hmac_init(&hmac, &key, 0);
  br_hmac_update(&hmac, &purpose, 1);
  br_hmac_update(&hmac, profile, sizeof profile - 1);
  br_hmac_update(&hmac, &version, 1);
  br_hmac_update(&hmac, pair, sizeof pair);
  br_hmac_update(&hmac, stream->session, sizeof stream->session);
  br_hmac_update(&hmac, stream->client_nonce, sizeof stream->client_nonce);
  br_hmac_update(&hmac, stream->device_nonce, sizeof stream->device_nonce);
  (void)br_hmac_out(&hmac, out);
}

static bool all_zero(const uint8_t *bytes, size_t size) {
  uint8_t any = 0;
  for (size_t i = 0; i < size; ++i)
    any |= bytes[i];
  return any == 0;
}

static bool seen(const jb_vector_t *list, const uint8_t *value, size_t size) {
  for (size_t i = 0; i < jb_vector_size(list); ++i)
    if (memcmp(jb_vector_const_at(list, i), value, size) == 0)
      return true;
  return false;
}

/* A device must never repeat a session identifier or a nonce. */
static void observe(jh_ble_stream_t *stream) {
  if (!jh_ble_stream_ok(stream))
    return;
  if (all_zero(stream->session, sizeof stream->session))
    jh_ble_stream_fail(stream, "device returned an invalid session identifier");
  else if (all_zero(stream->device_nonce, sizeof stream->device_nonce))
    jh_ble_stream_fail(stream, "device returned an invalid nonce");
  else if (seen(&stream->sessions, stream->session, sizeof stream->session))
    fail_hex(stream, "reused session identifier: ", stream->session,
             sizeof stream->session);
  else if (seen(&stream->nonces, stream->device_nonce,
                sizeof stream->device_nonce))
    fail_hex(stream, "reused device nonce: ", stream->device_nonce,
             sizeof stream->device_nonce);
  if (!jh_ble_stream_ok(stream))
    return;
  jh_ble_stream_keep(stream,
                     jb_vector_append(&stream->sessions, stream->session, 1));
  jh_ble_stream_keep(
      stream, jb_vector_append(&stream->nonces, stream->device_nonce, 1));
}

static void write_hello(jh_ble_stream_t *stream, const uint8_t *nonce) {
  uint8_t frame[HEADER_SIZE + HELLO_BODY] = {JH_BLE_STREAM_VERSION,
                                             JH_BLE_FRAME_HELLO, 0, HELLO_BODY};
  jh_store_le16(frame + HEADER_SIZE, CLIENT_CAPABILITIES);
  memcpy(frame + HEADER_SIZE + 2, nonce, JH_BLE_STREAM_NONCE_SIZE);
  jh_ble_stream_write(stream, frame, sizeof frame, false);
}

void jh_ble_stream_hello_only(jh_ble_stream_t *stream) {
  uint8_t nonce[JH_BLE_STREAM_NONCE_SIZE];
  br_hmac_drbg_generate(&stream->random, nonce, sizeof nonce);
  write_hello(stream, nonce);
}

static void require_body(jh_ble_stream_t *stream, size_t size, size_t wanted) {
  if (!jh_ble_stream_ok(stream) || size - HEADER_SIZE == wanted)
    return;
  char text[80];
  (void)snprintf(text, sizeof text,
                 "unexpected frame body length: expected %zu, got %zu", wanted,
                 size - HEADER_SIZE);
  jh_ble_stream_fail(stream, text);
}

static void hello(jh_ble_stream_t *stream) {
  uint8_t answer[JH_BLE_VALUE_MAX], expected[PROOF_SIZE];
  br_hmac_drbg_generate(&stream->random, stream->client_nonce,
                        sizeof stream->client_nonce);
  write_hello(stream, stream->client_nonce);
  const size_t size =
      next_frame(stream, JH_BLE_FRAME_HELLO_ACK, stream->timeout_ms, answer);
  require_body(stream, size, HELLO_ACK_BODY);
  if (!jh_ble_stream_ok(stream))
    return;
  const uint8_t *body = answer + HEADER_SIZE;
  stream->capabilities = jh_load_le16(body);
  memcpy(stream->session, body + 2, sizeof stream->session);
  body += 2 + sizeof stream->session;
  memcpy(stream->device_nonce, body, sizeof stream->device_nonce);
  derive(stream, DEVICE_PROOF, expected);
  if (!jh_constant_time_compare(body + sizeof stream->device_nonce, expected,
                                sizeof expected))
    jh_ble_stream_fail(stream, "device proof mismatch");
  observe(stream);
}

void jh_ble_stream_authenticate(jh_ble_stream_t *stream, bool corrupt) {
  uint8_t frame[HEADER_SIZE + PROOF_SIZE] = {JH_BLE_STREAM_VERSION,
                                             JH_BLE_FRAME_AUTH, 0, PROOF_SIZE};
  uint8_t answer[JH_BLE_VALUE_MAX];
  hello(stream);
  if (!jh_ble_stream_ok(stream))
    return;
  derive(stream, CLIENT_PROOF, frame + HEADER_SIZE);
  if (corrupt)
    frame[HEADER_SIZE] ^= 0x80;
  stream->auth_started_ms = jh_ble_stream_now(stream);
  jh_ble_stream_write(stream, frame, sizeof frame, false);
  if (corrupt) {
    jh_ble_stream_silence(stream, JH_BLE_STREAM_SILENCE_MS);
    return;
  }
  const size_t size =
      next_frame(stream, JH_BLE_FRAME_AUTH_ACK, stream->timeout_ms, answer);
  require_body(stream, size, 1);
  if (jh_ble_stream_ok(stream) && answer[HEADER_SIZE] != 0)
    fail_hex(stream, "unexpected AUTH_ACK: ", answer, size);
  if (!jh_ble_stream_ok(stream))
    return;
  derive(stream, KEY_TO_CLIENT, stream->key_d2c);
  derive(stream, KEY_TO_DEVICE, stream->key_c2d);
  stream->tx_counter = 0;
  stream->rx_counter = 0;
}

/* Seal or open size bytes of data in place with the key of direction; tag
 * receives the tag of the sealed bytes. */
static void seal(const uint8_t *key, uint8_t direction, uint64_t counter,
                 uint8_t *data, size_t size, uint8_t *tag, bool encrypt) {
  uint8_t nonce[SEAL_SIZE] = {direction, JH_BLE_STREAM_VERSION, 0, 0};
  uint8_t aad[SEAL_SIZE] = {JH_BLE_STREAM_VERSION, JH_BLE_FRAME_DATA, direction,
                            0};
  jh_store_le64(nonce + 4, counter);
  jh_store_le64(aad + 4, counter);
  br_poly1305_ctmul_run(key, nonce, data, size, aad, sizeof aad, tag,
                        br_chacha20_ct_run, encrypt ? 1 : 0);
}

size_t jh_ble_stream_data_frame(const jh_ble_stream_t *stream,
                                const uint8_t *payload, size_t size,
                                uint64_t counter, bool forge, uint8_t *frame) {
  uint8_t *sealed = frame + HEADER_SIZE + COUNTER_SIZE;
  frame[0] = JH_BLE_STREAM_VERSION;
  frame[1] = JH_BLE_FRAME_DATA;
  frame[2] = 0;
  frame[3] = (uint8_t)(COUNTER_SIZE + size + TAG_SIZE);
  jh_store_le64(frame + HEADER_SIZE, counter);
  memcpy(sealed, payload, size);
  seal(stream->key_c2d, TO_DEVICE, counter, sealed, size, sealed + size, true);
  if (forge)
    sealed[size + TAG_SIZE - 1] ^= 0x80;
  return HEADER_SIZE + COUNTER_SIZE + size + TAG_SIZE;
}

void jh_ble_stream_send_only(jh_ble_stream_t *stream, const uint8_t *payload,
                             size_t size, bool command) {
  uint8_t frame[JH_BLE_STREAM_FRAME_MAX];
  if (!jh_ble_stream_ok(stream))
    return;
  if (size > JH_BLE_STREAM_PAYLOAD_MAX) {
    jh_ble_stream_keep(stream, HAL_EINVAL);
    return;
  }
  stream->tx_counter += 1;
  jh_ble_stream_write(stream, frame,
                      jh_ble_stream_data_frame(stream, payload, size,
                                               stream->tx_counter, false,
                                               frame),
                      command);
}

void jh_ble_stream_receive(jh_ble_stream_t *stream, uint32_t timeout_ms,
                           jh_ble_payload_t *payload) {
  uint8_t frame[JH_BLE_VALUE_MAX], tag[TAG_SIZE];
  char text[96] = "";
  payload->size = 0;
  const size_t size = next_frame(stream, JH_BLE_FRAME_DATA, timeout_ms, frame);
  if (!jh_ble_stream_ok(stream))
    return;
  const size_t body = size - HEADER_SIZE;
  const uint64_t counter = jh_load_le64(frame + HEADER_SIZE);
  if (body < COUNTER_SIZE + TAG_SIZE + 1u)
    (void)snprintf(text, sizeof text,
                   "frame body is too short: minimum %u, got %zu",
                   COUNTER_SIZE + TAG_SIZE + 1u, body);
  else if (body > COUNTER_SIZE + TAG_SIZE + JH_BLE_STREAM_PAYLOAD_MAX)
    (void)snprintf(text, sizeof text,
                   "frame body is too long: maximum %u, got %zu",
                   COUNTER_SIZE + TAG_SIZE + JH_BLE_STREAM_PAYLOAD_MAX, body);
  else if (counter != stream->rx_counter + 1)
    (void)snprintf(text, sizeof text,
                   "device counter gap: expected %" PRIu64 ", got %" PRIu64,
                   stream->rx_counter + 1, counter);
  if (text[0] != '\0') {
    jh_ble_stream_fail(stream, text);
    return;
  }
  const size_t length = body - COUNTER_SIZE - TAG_SIZE;
  const uint8_t *sealed = frame + HEADER_SIZE + COUNTER_SIZE;
  memcpy(payload->data, sealed, length);
  seal(stream->key_d2c, TO_CLIENT, counter, payload->data, length, tag, false);
  if (!jh_constant_time_compare(tag, sealed + length, sizeof tag)) {
    jh_ble_stream_fail(stream, "device DATA frame failed authentication");
    return;
  }
  payload->size = length;
  stream->rx_counter = counter;
}

void jh_ble_stream_send(jh_ble_stream_t *stream, const uint8_t *payload,
                        size_t size, jh_ble_payload_t *answer) {
  jh_ble_stream_send_only(stream, payload, size, false);
  jh_ble_stream_receive(stream, stream->timeout_ms, answer);
}

void jh_ble_stream_echo(jh_ble_stream_t *stream, const uint8_t *payload,
                        size_t size, bool command, const char *failure) {
  jh_ble_payload_t answer;
  jh_ble_stream_send_only(stream, payload, size, command);
  jh_ble_stream_receive(stream, stream->timeout_ms, &answer);
  if (jh_ble_stream_ok(stream) &&
      (answer.size != size || memcmp(answer.data, payload, size) != 0))
    jh_ble_stream_fail(stream, failure);
}

void jh_ble_stream_expect(jh_ble_stream_t *stream, const uint8_t *command,
                          size_t size, const char *answer,
                          const char *failure) {
  jh_ble_payload_t got;
  jh_ble_stream_send(stream, command, size, &got);
  if (jh_ble_stream_ok(stream) &&
      (got.size != strlen(answer) || memcmp(got.data, answer, got.size) != 0))
    jh_ble_stream_fail_bytes(stream, failure, got.data, got.size);
}

static size_t read_value(jh_ble_stream_t *stream, jh_ble_value_t value,
                         uint8_t *data, size_t size) {
  size_t count = 0;
  if (!jh_ble_stream_ok(stream))
    return 0;
  jb_string_clear(&stream->reason);
  (void)link_done(stream, stream->link->read(stream->link->context, value, data,
                                             size, &count, &stream->reason));
  return count;
}

/* The version and capabilities characteristics and the MTU of the link; the
 * capabilities, which the HELLO_ACK must repeat. */
static uint16_t check_metadata(jh_ble_stream_t *stream) {
  uint8_t version[8], capabilities[8];
  char text[96];
  const size_t version_size =
      read_value(stream, JH_BLE_VERSION, version, sizeof version);
  const size_t size = read_value(stream, JH_BLE_CAPABILITIES, capabilities,
                                 sizeof capabilities);
  if (!jh_ble_stream_ok(stream))
    return 0;
  jb_string_clear(&stream->reason);
  if (!link_done(stream, stream->link->mtu(stream->link->context, &stream->mtu,
                                           &stream->reason)))
    return 0;
  if (version_size != 1 || version[0] != JH_BLE_STREAM_VERSION) {
    fail_hex(stream, "protocol version mismatch: ", version, version_size);
    return 0;
  }
  if (size != 2) {
    jh_ble_stream_fail(stream, "invalid capabilities characteristic");
    return 0;
  }
  const uint16_t bits = jh_load_le16(capabilities);
  if (stream->mtu != 0 && stream->mtu < JH_BLE_STREAM_MTU_MIN) {
    (void)snprintf(text, sizeof text, "ATT MTU %" PRIu32 " is below %u",
                   stream->mtu, JH_BLE_STREAM_MTU_MIN);
    jh_ble_stream_fail(stream, text);
  } else if (bits != DEVICE_CAPABILITIES) {
    (void)snprintf(text, sizeof text,
                   "capabilities characteristic mismatch: expected 0x%04x, got "
                   "0x%04x",
                   DEVICE_CAPABILITIES, bits);
    jh_ble_stream_fail(stream, text);
  }
  return bits;
}

void jh_ble_stream_connect(jh_ble_stream_t *stream) {
  if (!jh_ble_stream_ok(stream))
    return;
  jb_string_clear(&stream->reason);
  if (!link_done(stream,
                 stream->link->connect(stream->link->context,
                                       stream->timeout_ms, &stream->reason)))
    return;
  const uint16_t advertised = check_metadata(stream);
  jh_ble_stream_authenticate(stream, false);
  if (jh_ble_stream_ok(stream) && stream->capabilities != advertised) {
    char text[112];
    (void)snprintf(text, sizeof text,
                   "capability mismatch between characteristic and HELLO_ACK: "
                   "characteristic=0x%04x, HELLO_ACK=0x%04x",
                   advertised, stream->capabilities);
    jh_ble_stream_fail(stream, text);
  }
  if (!jh_ble_stream_ok(stream))
    jh_ble_stream_close(stream);
}

void jh_ble_stream_await_disconnect(jh_ble_stream_t *stream) {
  const uint32_t started = jh_ble_stream_now(stream);
  bool was_connected = false;
  while (jh_ble_stream_ok(stream)) {
    uint32_t elapsed = jh_ble_stream_now(stream) - started;
    if (elapsed >= stream->timeout_ms) {
      jh_ble_stream_stop(stream, HAL_ETIMEOUT,
                         "BLE peripheral did not disconnect");
      return;
    }
    bool connected = false;
    jb_string_clear(&stream->reason);
    if (!link_done(stream,
                   stream->link->connected(stream->link->context,
                                           stream->timeout_ms - elapsed,
                                           &connected, &stream->reason)) ||
        !connected)
      break;
    elapsed = jh_ble_stream_now(stream) - started;
    if (elapsed < stream->timeout_ms) {
      const uint32_t left = stream->timeout_ms - elapsed;
      stream->link->sleep_ms(stream->link->context,
                             left < POLL_MS ? left : POLL_MS);
    }
  }
  if (!jh_ble_stream_ok(stream))
    return;
  jb_string_clear(&stream->reason);
  (void)stream->link->disconnect(stream->link->context, false, 0,
                                 &was_connected, &stream->reason);
}

void jh_ble_stream_disconnect(jh_ble_stream_t *stream) {
  bool was_connected = false;
  if (!jh_ble_stream_ok(stream))
    return;
  jb_string_clear(&stream->reason);
  const hal_status_t status =
      stream->link->disconnect(stream->link->context, true, stream->timeout_ms,
                               &was_connected, &stream->reason);
  if (status == HAL_ETIMEOUT)
    jh_ble_stream_stop(stream, status, "BLE peripheral did not disconnect");
  else if (link_done(stream, status) && !was_connected)
    jh_ble_stream_fail(stream,
                       "strict disconnect started without an active BLE link");
}

void jh_ble_stream_close(jh_ble_stream_t *stream) {
  bool was_connected = false;
  const uint32_t wait_ms =
      stream->status == HAL_ETIMEOUT ? 0 : stream->timeout_ms;
  jb_string_clear(&stream->reason);
  (void)stream->link->disconnect(stream->link->context, true, wait_ms,
                                 &was_connected, &stream->reason);
}

void jh_ble_stream_address(jh_ble_stream_t *stream,
                           char out[JH_BLE_ADDRESS_SIZE]) {
  out[0] = '\0';
  if (!jh_ble_stream_ok(stream))
    return;
  jb_string_clear(&stream->reason);
  (void)link_done(stream, stream->link->address(stream->link->context, out,
                                                &stream->reason));
}

uint64_t jh_ble_stream_session_number(const jh_ble_stream_t *stream) {
  return jh_load_le64(stream->session);
}

size_t jh_ble_stream_handshakes(const jh_ble_stream_t *stream) {
  return jb_vector_size(&stream->sessions);
}
