#include "ble_device.h"

#include "hal/core/jh_endian.h"
#include "jh_test_support.h"
#include <bearssl.h>
#include <jb/array.h>
#include <stdio.h>
#include <string.h>

static const uint8_t secret[32] = {
    0x8f, 0x2c, 0x51, 0xe4, 0xb7, 0x0d, 0x93, 0xa6, 0x14, 0x7b, 0xc8,
    0x35, 0x6e, 0xf1, 0x2a, 0x59, 0xd3, 0x60, 0x8b, 0x47, 0xe2, 0x1c,
    0x75, 0xb0, 0x39, 0xa8, 0x4f, 0xd6, 0x62, 0x1e, 0xc4, 0x97};

/* ---- The device side of the protocol ------------------------------------ */

static void derive(const device_t *device, uint8_t purpose, uint8_t out[32]) {
  /* The profile, its version and the capabilities of both sides. */
  static const uint8_t head[] = "JH BLE Stream\x01\x03\x00\x03";
  br_hmac_key_context key;
  br_hmac_context hmac;
  br_hmac_key_init(&key, &br_sha256_vtable, secret, sizeof secret);
  br_hmac_init(&hmac, &key, 0);
  br_hmac_update(&hmac, &purpose, 1);
  br_hmac_update(&hmac, head, sizeof head);
  br_hmac_update(&hmac, device->session, sizeof device->session);
  br_hmac_update(&hmac, device->client_nonce, sizeof device->client_nonce);
  br_hmac_update(&hmac, device->device_nonce, sizeof device->device_nonce);
  (void)br_hmac_out(&hmac, out);
}

static void seal(const uint8_t *key, uint8_t direction, uint64_t counter,
                 uint8_t *data, size_t size, uint8_t *tag, int encrypt) {
  uint8_t nonce[12] = {direction, 1, 0, 0}, aad[12] = {1, 5, direction, 0};
  jh_store_le64(nonce + 4, counter);
  jh_store_le64(aad + 4, counter);
  br_poly1305_ctmul_run(key, nonce, data, size, aad, sizeof aad, tag,
                        br_chacha20_ct_run, encrypt);
}

static void notify(device_t *device, const uint8_t *frame, size_t size) {
  if (device->count == QUEUE_SLOTS) {
    (void)expect(false, "the notification queue of the device holds the run");
    return;
  }
  notification_t *slot =
      &device->queue[(device->head + device->count++) % QUEUE_SLOTS];
  slot->ready_ms = device->now + (device->fault == FAULT_SLOW ? 150u : 0u);
  slot->size = size;
  memcpy(slot->data, frame, size);
}

static void send_data(device_t *device, const uint8_t *payload, size_t size) {
  uint8_t frame[JH_BLE_STREAM_FRAME_MAX] = {1, 5, 0, (uint8_t)(8 + size + 16)};
  /* The fifth frame of a session is the one a fault damages. */
  const bool fifth = ++device->tx == 5;
  if (fifth && device->fault == FAULT_COUNTER_GAP)
    device->tx += 1;
  jh_store_le64(frame + 4, device->tx);
  memcpy(frame + 12, payload, size);
  seal(device->key_d2c, 1, device->tx, frame + 12, size, frame + 12 + size, 1);
  if (fifth && device->fault == FAULT_BAD_TAG)
    frame[27 + size] ^= 1;
  notify(device, frame, 28 + size);
}

static void send_text(device_t *device, const char *text) {
  send_data(device, (const uint8_t *)text, strlen(text));
}

static void drop_link(device_t *device) {
  device->authenticated = false;
  if (device->fault != FAULT_KEEPS_LINK)
    device->leaving = true;
}

/* ---- The command router of example 26 ----------------------------------- */

static void send_message(device_t *device, uint8_t type, uint8_t encoding,
                         uint32_t id, int16_t status, const char *name,
                         const uint8_t *payload, size_t size) {
  uint8_t wire[WIRE_MAX] = {'J', 'C', 1, type, encoding, (uint8_t)strlen(name)};
  const size_t chunk = 50;
  const size_t total = 16 + strlen(name) + size;
  jh_store_be32(wire + 8, id);
  jh_store_be16(wire + 12, (uint16_t)status);
  jh_store_be16(wire + 14, (uint16_t)size);
  memcpy(wire + 16, name, strlen(name));
  if (size != 0)
    memcpy(wire + 16 + strlen(name), payload, size);
  for (size_t at = 0; at < total; at += chunk)
    send_data(device, wire + at, total - at < chunk ? total - at : chunk);
}

static void send_event(device_t *device, const char *name, const char *text) {
  send_message(device, 3, 1, 0, 0, name, (const uint8_t *)text, strlen(text));
}

static void announce(device_t *device) {
  char text[96];
  (void)snprintf(text, sizeof text, "JBC1|rp2040|%s|baremetal|%016llX",
                 device->fault == FAULT_READY_BOARD ? "pico" : "picow",
                 (unsigned long long)jh_load_le64(device->session));
  send_event(device, "peripheral.ready", text);
  send_message(device, 1, 0, 0x51, 0, "host.echo",
               (const uint8_t *)"peripheral-to-central", 21);
}

static void answer_request(device_t *device, uint32_t id, const char *name,
                           const uint8_t *payload, size_t size) {
  char text[160];
  if (strcmp(name, "echo") == 0)
    send_message(device, 2, 0, id, 1, "", payload, size);
  else if (strcmp(name, "metadata") == 0) {
    const uint64_t first = device->first_counter +
                           (device->fault == FAULT_WRONG_COUNTER ? 1u : 0u);
    (void)snprintf(text, sizeof text,
                   "JBCM1|BLE_STREAM|0000000F|00000001|%016llX|1|81|%u|%u|%llu|"
                   "%llu|%u",
                   (unsigned long long)jh_load_le64(device->session),
                   (unsigned)device->stats[BLE_GENERATION],
                   (unsigned)device->stats[STREAM_GENERATION],
                   (unsigned long long)first, (unsigned long long)device->rx,
                   (unsigned)++device->calls);
    send_message(device, 2, 1, id, 1, "", (const uint8_t *)text, strlen(text));
  } else if (strcmp(name, "ble-forbidden") == 0 &&
             device->fault != FAULT_ALLOWS_FORBIDDEN)
    send_message(device, 2, 1, id, -12, "", NULL, 0);
  else
    send_message(device, 2, 1, id,
                 device->fault == FAULT_ALLOWS_FORBIDDEN &&
                         strcmp(name, "ble-forbidden") == 0
                     ? 1
                     : -6,
                 "", NULL, 0);
}

/* The bytes of one DATA frame of the host, a part of a message. */
static void take_wire(device_t *device, const uint8_t *data, size_t size) {
  char name[32];
  if (device->wire_size == 0)
    device->first_counter = device->rx;
  if (device->wire_size + size > sizeof device->wire)
    return;
  memcpy(device->wire + device->wire_size, data, size);
  device->wire_size += size;
  if (device->wire_size < 16)
    return;
  const size_t name_size = device->wire[5];
  const size_t payload = jh_load_be16(device->wire + 14);
  if (name_size >= sizeof name || device->wire_size < 16 + name_size + payload)
    return;
  memcpy(name, device->wire + 16, name_size);
  name[name_size] = '\0';
  const uint32_t id = jh_load_be32(device->wire + 8);
  const uint8_t *body = device->wire + 16 + name_size;
  if (device->wire[3] == 1)
    answer_request(device, id, name, body, payload);
  else if (device->wire[3] == 2 && id == 0x51)
    send_event(device, "peripheral.result",
               payload == 21 && memcmp(body, "peripheral-to-central", 21) == 0
                   ? "PASS"
                   : "FAIL");
  device->wire_size = 0;
}

/* ---- The fixture firmware ------------------------------------------------ */

static bool is_command(const uint8_t *data, size_t size, const char *text) {
  return size >= strlen(text) && memcmp(data, text, strlen(text)) == 0 &&
         (size == strlen(text) || strcmp(text, "JHBL5/SATURATE") == 0);
}

static void send_stats(device_t *device) {
  uint8_t answer[4 + 44] = {'J', '5', 'S', '1'};
  for (size_t i = 0; i < COUNTOF(device->stats); ++i)
    jh_store_le32(answer + 4 + 4 * i, device->stats[i]);
  send_data(device, answer, sizeof answer);
}

static void restart(device_t *device, bool mcu) {
  if (mcu) {
    device->boot_id += device->fault == FAULT_SAME_BOOT ? 0u : 0x1111u;
    device->reset_reason = 4;
    device->stats[RESTARTS] = 0;
  } else if (device->fault != FAULT_NO_RESTART_COUNT)
    device->stats[RESTARTS] += 1;
  device->stats[BLE_GENERATION] += 1;
  drop_link(device);
}

static void echo(device_t *device, const uint8_t *data, size_t size) {
  uint8_t copy[JH_BLE_STREAM_PAYLOAD_MAX];
  memcpy(copy, data, size);
  if (size > 10 && memcmp(data, "JHBL5/SOAK", 10) == 0 &&
      ++device->soak_echoes == 100 && device->fault == FAULT_CORRUPT_ECHO)
    copy[12] ^= 1;
  device->stats[ECHOED] += 1;
  send_data(device, copy, size);
}

static void hold_frame(device_t *device, const uint8_t *data, size_t size) {
  if (device->held_count < RX_DEPTH) {
    jh_ble_payload_t *slot = &device->held[device->held_count++];
    slot->size = size;
    memcpy(slot->data, data, size);
    return;
  }
  device->stats[DROPPED_RX] += 1;
  device->stats[OVERFLOWS] += device->overflowed ? 0u : 1u;
  device->overflowed = true;
  if (device->fault == FAULT_KEEPS_NEWEST) {
    memmove(device->held, device->held + 1,
            (RX_DEPTH - 1u) * sizeof device->held[0]);
    device->held[RX_DEPTH - 1u].size = size;
    memcpy(device->held[RX_DEPTH - 1u].data, data, size);
  }
}

static void take_payload(device_t *device, const uint8_t *data, size_t size) {
  char text[64];
  device->stats[RECEIVED] += 1;
  if (device->commands)
    take_wire(device, data, size);
  else if (device->holding)
    hold_frame(device, data, size);
  else if (is_command(data, size, "JHBL5/IDENTITY")) {
    (void)snprintf(text, sizeof text, "J5I1|rp2040|picow|%s",
                   device->fault == FAULT_WRONG_RUNTIME ? "freertos"
                                                        : "baremetal");
    send_text(device, text);
  } else if (is_command(data, size, "JHBL5/STATS"))
    send_stats(device);
  else if (is_command(data, size, "JHBL5/BOOT")) {
    uint8_t answer[13] = {'J', '5', 'B', '1', device->reset_reason};
    jh_store_le64(answer + 5, device->boot_id);
    send_data(device, answer, sizeof answer);
  } else if (is_command(data, size, "JHBL5/RESTART")) {
    send_text(device, "JHBL5/RESTARTING");
    restart(device, false);
  } else if (is_command(data, size, "JHBL5/POWER-LOSS")) {
    send_text(device, "JHBL5/POWER-LOSS-ARMED");
    restart(device, true);
  } else if (is_command(data, size, "JHBL5/SATURATE")) {
    send_text(device, "JHBL5/SATURATE-READY");
    device->holding = true;
    device->overflowed = false;
    device->held_count = 0;
    device->hold_until = device->now + jh_load_le32(data + 14);
  } else
    echo(device, data, size);
}

static void take_hello(device_t *device, const uint8_t *body) {
  uint8_t frame[4 + 74] = {1, 2, 0, 74, 3, 0};
  if (device->backing_off && device->fault != FAULT_NO_BACKOFF)
    return;
  device->authenticated = false;
  memset(device->session, 0, sizeof device->session);
  memset(device->device_nonce, 0xa5, sizeof device->device_nonce);
  if (device->fault != FAULT_REUSED_SESSION)
    device->handshakes += 1;
  jh_store_le32(device->session, device->handshakes + 1u);
  jh_store_le32(device->device_nonce, device->handshakes + 1u);
  memcpy(device->client_nonce, body + 2, sizeof device->client_nonce);
  memcpy(frame + 6, device->session, 8);
  memcpy(frame + 14, device->device_nonce, 32);
  derive(device, 1, frame + 46);
  if (device->fault == FAULT_BAD_PROOF)
    frame[46] ^= 1;
  notify(device, frame, sizeof frame);
}

static void take_auth(device_t *device, const uint8_t *proof) {
  static const uint8_t ack[] = {1, 4, 0, 1, 0};
  uint8_t expected[32];
  derive(device, 2, expected);
  if (memcmp(proof, expected, sizeof expected) != 0) {
    if (++device->failures == ATTEMPTS) {
      device->failures = 0;
      device->backing_off = true;
      device->backoff_until = device->now + BACKOFF_MS;
    }
    return;
  }
  device->failures = 0;
  device->authenticated = true;
  device->rx = 0;
  device->tx = 0;
  device->wire_size = 0;
  derive(device, 3, device->key_d2c);
  derive(device, 4, device->key_c2d);
  notify(device, ack, sizeof ack);
  if (device->commands)
    announce(device);
}

static void take_data(device_t *device, const uint8_t *frame, size_t size) {
  uint8_t payload[JH_BLE_STREAM_PAYLOAD_MAX], tag[16];
  const uint64_t counter = jh_load_le64(frame + 4);
  const size_t length = size - 28;
  if (!device->authenticated || size < 28 || length > sizeof payload)
    return;
  memcpy(payload, frame + 12, length);
  seal(device->key_c2d, 2, counter, payload, length, tag, 0);
  const bool forged = memcmp(tag, frame + 12 + length, sizeof tag) != 0;
  const bool in_order = counter == device->rx + 1u;
  if ((forged && device->fault != FAULT_ANSWERS_FORGED) ||
      (!in_order &&
       !(device->fault == FAULT_ANSWERS_REPLAY && counter == device->rx))) {
    device->authenticated = false;
    return;
  }
  device->rx = counter;
  take_payload(device, payload, length);
}

/* What passes with the clock: a held queue is released, a backoff ends. */
static void tick(device_t *device) {
  if (device->backing_off && device->now - device->backoff_until < 0x80000000u)
    device->backing_off = false;
  if (device->holding && device->now - device->hold_until < 0x80000000u) {
    device->holding = false;
    for (size_t i = 0; i < device->held_count; ++i)
      echo(device, device->held[i].data, device->held[i].size);
  }
  if (device->leaving && device->count == 0) {
    device->leaving = false;
    device->connected = false;
  }
}

/* ---- The link ------------------------------------------------------------ */

static hal_status_t sim_connect(void *context, uint32_t timeout_ms,
                                jb_string_t *message) {
  device_t *device = context;
  (void)timeout_ms;
  (void)message;
  device->now += 40;
  tick(device);
  device->connected = true;
  device->leaving = false;
  device->authenticated = false;
  device->head = device->count = 0;
  if (device->fault != FAULT_STALE_GENERATION)
    device->stats[STREAM_GENERATION] = device->stats[BLE_GENERATION];
  return HAL_OK;
}

static hal_status_t sim_read(void *context, jh_ble_value_t value, uint8_t *data,
                             size_t size, size_t *count, jb_string_t *message) {
  const device_t *device = context;
  (void)size;
  (void)message;
  data[0] =
      value == JH_BLE_VERSION ? (device->fault == FAULT_VERSION ? 2 : 1) : 3;
  data[1] = 0;
  *count = value == JH_BLE_VERSION ? 1 : 2;
  return HAL_OK;
}

static hal_status_t sim_write(void *context, const uint8_t *data, size_t size,
                              bool command, jb_string_t *message) {
  device_t *device = context;
  (void)message;
  device->now += 1;
  tick(device);
  if (!device->connected || size < 4 || data[0] != 1 || data[3] != size - 4)
    return HAL_OK;
  device->command_writes += command ? 1u : 0u;
  if (data[1] == JH_BLE_FRAME_HELLO && size == 38)
    take_hello(device, data + 4);
  else if (data[1] == JH_BLE_FRAME_AUTH && size == 36)
    take_auth(device, data + 4);
  else if (data[1] == JH_BLE_FRAME_DATA)
    take_data(device, data, size);
  return HAL_OK;
}

static hal_status_t sim_take(void *context, uint32_t wait_ms, uint8_t *data,
                             size_t size, size_t *count, jb_string_t *message) {
  device_t *device = context;
  (void)size;
  (void)message;
  tick(device);
  if (device->count != 0 && device->connected) {
    const notification_t *first = &device->queue[device->head];
    const uint32_t ahead = first->ready_ms - device->now;
    if (ahead - 1u < 0x7fffffffu && ahead > wait_ms) {
      device->now += wait_ms;
      return HAL_ETIMEOUT;
    }
    device->now += ahead - 1u < 0x7fffffffu ? ahead : 0u;
    memcpy(data, first->data, first->size);
    *count = first->size;
    device->head = (device->head + 1u) % QUEUE_SLOTS;
    device->count -= 1;
    tick(device);
    return HAL_OK;
  }
  device->now += wait_ms != 0 ? wait_ms : 1u;
  tick(device);
  return HAL_ETIMEOUT;
}

static hal_status_t sim_connected(void *context, uint32_t timeout_ms,
                                  bool *connected, jb_string_t *message) {
  device_t *device = context;
  (void)timeout_ms;
  (void)message;
  tick(device);
  *connected = device->connected;
  return HAL_OK;
}

static hal_status_t sim_mtu(void *context, uint32_t *mtu,
                            jb_string_t *message) {
  const device_t *device = context;
  (void)message;
  *mtu = device->fault == FAULT_LOW_MTU ? 60u : 81u;
  return HAL_OK;
}

static hal_status_t sim_address(void *context, char out[JH_BLE_ADDRESS_SIZE],
                                jb_string_t *message) {
  (void)context;
  (void)message;
  memcpy(out, "2C:CF:67:00:00:01", JH_BLE_ADDRESS_SIZE);
  return HAL_OK;
}

static hal_status_t sim_disconnect(void *context, bool request,
                                   uint32_t timeout_ms, bool *was_connected,
                                   jb_string_t *message) {
  device_t *device = context;
  (void)timeout_ms;
  (void)message;
  *was_connected = device->connected;
  if (request)
    device->connected = false;
  device->head = device->count = 0;
  return HAL_OK;
}

static uint32_t sim_clock(void *context) { return ((device_t *)context)->now; }

static void sim_sleep(void *context, uint32_t ms) {
  device_t *device = context;
  device->now += ms;
  tick(device);
}

/* ---- For the tests --------------------------------------------------------
 */

void ble_device_reset(device_t *device, fault_t fault, bool commands) {
  memset(device, 0, sizeof *device);
  device->fault = fault;
  device->commands = commands;
  device->stats[RX_QUEUE] = RX_DEPTH;
  device->stats[BLE_GENERATION] = 1;
  device->boot_id = 0x1234567890abcdefull;
  device->reset_reason = 3;
}

jh_ble_link_t ble_device_link(device_t *device) {
  return (jh_ble_link_t){sim_connect,   sim_read,  sim_write,   sim_take,
                         sim_connected, sim_mtu,   sim_address, sim_disconnect,
                         sim_clock,     sim_sleep, device};
}

void ble_device_connect(device_t *device) {
  jb_string_t unused = {0};
  (void)sim_connect(device, 0, &unused);
}

void ble_device_write(device_t *device, const uint8_t *data, size_t size,
                      bool command) {
  jb_string_t unused = {0};
  (void)sim_write(device, data, size, command, &unused);
}

bool ble_device_take(device_t *device, uint8_t *data, size_t *size) {
  jb_string_t unused = {0};
  return sim_take(device, 0, data, JH_BLE_STREAM_FRAME_MAX, size, &unused) ==
         HAL_OK;
}

void ble_device_tick(device_t *device) { tick(device); }
