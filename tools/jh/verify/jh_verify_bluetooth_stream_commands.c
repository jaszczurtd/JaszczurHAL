/* examples/26_ble_stream, COMMANDS variants: the command router over JH BLE
 * Stream v1. The device announces itself, asks the host for an echo, then
 * answers requests of the host: a binary echo in fragments, the metadata of
 * the call, a command its source policy forbids and one it does not know. */
#include "hal/core/jh_endian.h"
#include "jh_ble_stream.h"
#include "jh_failure.h"
#include "jh_python_repr.h"
#include <inttypes.h>
#include <jb/array.h>
#include <stdio.h>
#include <string.h>

#define TIMEOUT_MIN_MS 1000u
#define WIRE_VERSION 1u
#define WIRE_HEADER_SIZE 16u
#define WIRE_NAME_MAX 32u
#define WIRE_PAYLOAD_MAX 512u
#define WIRE_SIZE_MAX (WIRE_HEADER_SIZE + WIRE_NAME_MAX + WIRE_PAYLOAD_MAX)
/* What the frame, the counter and the tag take of the ATT MTU. */
#define STREAM_DATA_OVERHEAD 31u
#define SECURITY_ALL 0x0fu
#define FULL_PAYLOAD 500u
#define SHORT_PAYLOAD 64u

enum { MESSAGE_REQUEST = 1, MESSAGE_RESPONSE, MESSAGE_EVENT };
enum { ENCODING_BINARY, ENCODING_TEXT, ENCODING_LAST };
enum { STATUS_NONE = 0, STATUS_OK = 1, STATUS_ENOENT = -6, STATUS_EPERM = -12 };
enum {
  META_MARKER,
  META_SOURCE,
  META_SECURITY,
  META_PEER,
  META_SESSION,
  META_CONNECTION,
  META_MTU,
  META_BLE_GENERATION,
  META_STREAM_GENERATION,
  META_FIRST_COUNTER,
  META_LAST_COUNTER,
  META_CALL,
  META_FIELDS
};

static const char *const runtimes[] = {"baremetal", "freertos", NULL};

typedef struct {
  uint8_t type, encoding;
  uint32_t id;
  int16_t status;
  char name[WIRE_NAME_MAX]; /* NUL-terminated. */
  uint8_t payload[WIRE_PAYLOAD_MAX];
  size_t size;
} message_t;

typedef struct {
  jh_ble_stream_t stream;
  const jh_verify_options_t *options;
  const struct jh_verify_ble_options *ble;
  size_t chunk;         /* Bytes of a message one DATA frame carries. */
  jb_vector_t received; /* Bytes of the device not yet a whole message. */
  uint32_t sent_chunks, received_chunks; /* Of the last message each way. */
  int64_t router[3]; /* The size and the chunks of the long echo. */
} run_t;

static void fail_payload(run_t *run, const char *text,
                         const message_t *message) {
  jh_ble_stream_fail_bytes(&run->stream, text, message->payload, message->size);
}

static size_t encode(const message_t *message, uint8_t *wire) {
  const size_t name = strlen(message->name);
  wire[0] = 'J';
  wire[1] = 'C';
  wire[2] = WIRE_VERSION;
  wire[3] = message->type;
  wire[4] = message->encoding;
  wire[5] = (uint8_t)name;
  jh_store_be16(wire + 6, 0);
  jh_store_be32(wire + 8, message->id);
  jh_store_be16(wire + 12, (uint16_t)message->status);
  jh_store_be16(wire + 14, (uint16_t)message->size);
  memcpy(wire + WIRE_HEADER_SIZE, message->name, name);
  memcpy(wire + WIRE_HEADER_SIZE + name, message->payload, message->size);
  return WIRE_HEADER_SIZE + name + message->size;
}

static void send_message(run_t *run, const message_t *message) {
  uint8_t wire[WIRE_SIZE_MAX];
  const size_t size = encode(message, wire);
  run->sent_chunks = 0;
  for (size_t at = 0; at < size; at += run->chunk) {
    const size_t part = size - at < run->chunk ? size - at : run->chunk;
    jh_ble_stream_send_only(&run->stream, wire + at, part, false);
    ++run->sent_chunks;
  }
}

static bool fields_fit(const message_t *message) {
  const bool named = message->name[0] != '\0';
  if (message->type == MESSAGE_REQUEST)
    return message->id != 0 && message->status == STATUS_NONE && named;
  if (message->type == MESSAGE_RESPONSE)
    return message->id != 0 && message->status != STATUS_NONE && !named;
  return message->id == 0 && message->status == STATUS_NONE && named;
}

/* What is wrong with the header at wire, or "" for one that is in order. */
static void header_problem(const uint8_t *wire, char *text, size_t size) {
  const unsigned type = wire[3], encoding = wire[4];
  text[0] = '\0';
  if (wire[0] != 'J' || wire[1] != 'C' || wire[2] != WIRE_VERSION ||
      jh_load_be16(wire + 6) != 0)
    (void)snprintf(text, size, "invalid command-wire header");
  else if (type < MESSAGE_REQUEST || type > MESSAGE_EVENT)
    (void)snprintf(text, size, "invalid command-wire type %u", type);
  else if (encoding > ENCODING_LAST)
    (void)snprintf(text, size, "invalid command-wire encoding %u", encoding);
  else if (wire[5] >= WIRE_NAME_MAX ||
           jh_load_be16(wire + 14) > WIRE_PAYLOAD_MAX)
    (void)snprintf(text, size, "command-wire bounds are invalid");
}

static bool name_is_ascii(const char *name, size_t size) {
  for (size_t i = 0; i < size; ++i)
    if ((unsigned char)name[i] >= 0x80 || name[i] == '\0')
      return false;
  return true;
}

/* Take a whole message from the start of the received bytes. *needed is 0
 * for one that was taken, otherwise the bytes it needs. */
static void decode(run_t *run, message_t *message, size_t *needed) {
  const size_t held = jb_vector_size(&run->received);
  char text[64];
  *needed = WIRE_HEADER_SIZE;
  if (held < WIRE_HEADER_SIZE)
    return;
  const uint8_t *wire = jb_vector_const_at(&run->received, 0);
  header_problem(wire, text, sizeof text);
  if (text[0] != '\0') {
    jh_ble_stream_fail(&run->stream, text);
    return;
  }
  const size_t name = wire[5], size = jh_load_be16(wire + 14);
  *needed = WIRE_HEADER_SIZE + name + size;
  if (held < *needed)
    return;
  message->type = wire[3];
  message->encoding = wire[4];
  message->id = jh_load_be32(wire + 8);
  message->status = (int16_t)jh_load_be16(wire + 12);
  memcpy(message->name, wire + WIRE_HEADER_SIZE, name);
  message->name[name] = '\0';
  message->size = size;
  memcpy(message->payload, wire + WIRE_HEADER_SIZE + name, size);
  if (!name_is_ascii(message->name, name))
    jh_ble_stream_fail(&run->stream, "command-wire name is not ASCII");
  else if (!fields_fit(message))
    jh_ble_stream_fail(&run->stream, "invalid command-wire message fields");
  jh_ble_stream_keep(&run->stream, jb_vector_erase(&run->received, 0, *needed));
  *needed = 0;
}

/* The next message of the device, put together from its DATA frames. */
static void next_message(run_t *run, message_t *message) {
  const uint32_t started = jh_ble_stream_now(&run->stream);
  run->received_chunks = 0;
  memset(message, 0, sizeof *message);
  while (jh_ble_stream_ok(&run->stream)) {
    jh_ble_payload_t part;
    size_t needed = 0;
    decode(run, message, &needed);
    if (needed == 0 || !jh_ble_stream_ok(&run->stream))
      return;
    const uint32_t elapsed = jh_ble_stream_now(&run->stream) - started;
    if (elapsed >= run->stream.timeout_ms) {
      jh_ble_stream_stop(&run->stream, HAL_ETIMEOUT,
                         "command-wire message timed out");
      return;
    }
    jh_ble_stream_receive(&run->stream, run->stream.timeout_ms - elapsed,
                          &part);
    jh_ble_stream_keep(&run->stream,
                       jb_vector_append(&run->received, part.data, part.size));
    ++run->received_chunks;
  }
}

/* Append the fields the kinds of message are told apart by, as the Python
 * tuple the earlier verifier printed. */
static void put_fields(jb_string_t *out, hal_status_t *status, unsigned type,
                       unsigned encoding, uint32_t id, int status_field,
                       const char *name) {
  char text[64];
  (void)snprintf(text, sizeof text, "(%u, %u, %" PRIu32 ", %d, ", type,
                 encoding, id, status_field);
  jh_put(out, status, text);
  if (*status == HAL_OK)
    *status = jh_python_repr_append(out, jh_span(name));
  jh_put(out, status, ")");
}

static void expect_message(run_t *run, const message_t *message, unsigned type,
                           const char *name, unsigned encoding,
                           int status_field) {
  const uint32_t id = type == MESSAGE_EVENT ? 0 : message->id;
  if (!jh_ble_stream_ok(&run->stream) ||
      (message->type == type && message->encoding == encoding &&
       message->id == id && message->status == status_field &&
       strcmp(message->name, name) == 0))
    return;
  jb_string_t *out = &run->stream.result->message;
  jh_ble_stream_fail(&run->stream, "command-wire fields mismatch: ");
  put_fields(out, &run->stream.status, message->type, message->encoding,
             message->id, message->status, message->name);
  jh_put(out, &run->stream.status, " != ");
  put_fields(out, &run->stream.status, type, encoding, id, status_field, name);
}

static void request(run_t *run, uint32_t id, const char *name,
                    unsigned encoding, const uint8_t *payload, size_t size,
                    message_t *response) {
  message_t message = {.type = MESSAGE_REQUEST,
                       .encoding = (uint8_t)encoding,
                       .id = id,
                       .size = size};
  char text[80] = "";
  (void)snprintf(message.name, sizeof message.name, "%s", name);
  if (size != 0)
    memcpy(message.payload, payload, size);
  send_message(run, &message);
  const uint32_t sent = run->sent_chunks;
  next_message(run, response);
  run->sent_chunks = sent;
  if (!jh_ble_stream_ok(&run->stream))
    return;
  if (response->type != MESSAGE_RESPONSE)
    (void)snprintf(text, sizeof text, "expected RESPONSE, got message type %u",
                   response->type);
  else if (response->id != id)
    (void)snprintf(text, sizeof text,
                   "response id mismatch: expected %" PRIu32 ", got %" PRIu32,
                   id, response->id);
  if (text[0] != '\0')
    jh_ble_stream_fail(&run->stream, text);
}

/* Split the payload at '|' into exactly count fields of ASCII text. */
static bool split_payload(const message_t *message, jb_json_span_t *fields,
                          size_t count) {
  size_t found = 0, start = 0;
  for (size_t i = 0; i <= message->size; ++i) {
    if (i < message->size && message->payload[i] >= 0x80)
      return false;
    if (i == message->size || message->payload[i] == '|') {
      if (found < count)
        fields[found] =
            (jb_json_span_t){(const char *)message->payload + start, i - start};
      ++found;
      start = i + 1;
    }
  }
  return found == count;
}

/* int(text, base) of a number the device prints without a sign. */
static bool parse_number(jb_json_span_t text, unsigned base, uint64_t *out) {
  bool negative = false;
  return jh_python_int(text, base, UINT64_MAX, &negative, out) && !negative;
}

/* The ready event names the build and the session of the stream. */
static void check_ready(run_t *run) {
  message_t message;
  jb_json_span_t fields[5];
  uint64_t session = 0;
  next_message(run, &message);
  expect_message(run, &message, MESSAGE_EVENT, "peripheral.ready",
                 ENCODING_TEXT, STATUS_NONE);
  if (!jh_ble_stream_ok(&run->stream))
    return;
  if (!split_payload(&message, fields, COUNTOF(fields)) ||
      !parse_number(fields[4], 16, &session)) {
    fail_payload(run, "malformed ready event: ", &message);
    return;
  }
  if (!jh_span_equal(fields[0], jh_span("JBC1")) ||
      !jh_span_equal(fields[1], run->options->assembly_target) ||
      !jh_span_equal(fields[2], run->options->assembly_board) ||
      !jh_span_equal(fields[3], jh_span(run->options->runtime)))
    fail_payload(run, "ready identity mismatch: ", &message);
  else if (session != jh_ble_stream_session_number(&run->stream))
    jh_ble_stream_fail(&run->stream, "ready event session identifier mismatch");
}

/* The device asks the host for an echo and reports what came back. */
static void check_peripheral_request(run_t *run) {
  static const char wanted[] = "peripheral-to-central";
  message_t asked, result;
  next_message(run, &asked);
  expect_message(run, &asked, MESSAGE_REQUEST, "host.echo", ENCODING_BINARY,
                 STATUS_NONE);
  if (!jh_ble_stream_ok(&run->stream))
    return;
  if (asked.size != sizeof wanted - 1 ||
      memcmp(asked.payload, wanted, asked.size) != 0) {
    fail_payload(run, "unexpected Peripheral request: ", &asked);
    return;
  }
  asked.type = MESSAGE_RESPONSE;
  asked.status = STATUS_OK;
  asked.name[0] = '\0';
  send_message(run, &asked);
  next_message(run, &result);
  expect_message(run, &result, MESSAGE_EVENT, "peripheral.result",
                 ENCODING_TEXT, STATUS_NONE);
  if (jh_ble_stream_ok(&run->stream) &&
      (result.size != 4 || memcmp(result.payload, "PASS", 4) != 0))
    fail_payload(run, "Peripheral result event failed: ", &result);
}

/* The text and numbers of a metadata response; false for another form. */
static bool parse_metadata(const message_t *response, jb_json_span_t *fields,
                           uint64_t *numbers) {
  /* The base of each number after the marker and the source. */
  static const unsigned bases[META_FIELDS] = {0,  0,  16, 16, 16, 10,
                                              10, 10, 10, 10, 10, 10};
  bool parsed = split_payload(response, fields, META_FIELDS);
  for (size_t i = META_SECURITY; parsed && i < META_FIELDS; ++i)
    parsed = parse_number(fields[i], bases[i], &numbers[i]);
  return parsed;
}

/* What the metadata get wrong about the session, or NULL. */
static const char *metadata_problem(const run_t *run,
                                    const jb_json_span_t *fields,
                                    const uint64_t *numbers) {
  if (!jh_span_equal(fields[META_MARKER], jh_span("JBCM1")) ||
      !jh_span_equal(fields[META_SOURCE], jh_span("BLE_STREAM")))
    return "metadata source mismatch: ";
  if (numbers[META_SECURITY] != SECURITY_ALL || numbers[META_PEER] == 0 ||
      numbers[META_SESSION] != jh_ble_stream_session_number(&run->stream))
    return "metadata security or identity mismatch: ";
  if (numbers[META_CONNECTION] == 0 ||
      numbers[META_MTU] < JH_BLE_STREAM_MTU_MIN)
    return "metadata link values are invalid: ";
  if (numbers[META_BLE_GENERATION] == 0 ||
      numbers[META_STREAM_GENERATION] == 0 || numbers[META_CALL] == 0)
    return "metadata counters are invalid: ";
  return NULL;
}

/* What the router knows about the call that asked for it. */
static void check_metadata(run_t *run, const message_t *response) {
  jb_json_span_t fields[META_FIELDS];
  uint64_t numbers[META_FIELDS] = {0};
  char text[112];
  if (!jh_ble_stream_ok(&run->stream))
    return;
  if (response->status != STATUS_OK || response->encoding != ENCODING_TEXT) {
    fail_payload(run, "metadata response failed: ", response);
    return;
  }
  if (!parse_metadata(response, fields, numbers)) {
    fail_payload(run, "malformed metadata response: ", response);
    return;
  }
  const char *problem = metadata_problem(run, fields, numbers);
  const uint64_t counter = run->stream.tx_counter;
  if (problem != NULL)
    fail_payload(run, problem, response);
  else if (numbers[META_FIRST_COUNTER] != counter ||
           numbers[META_LAST_COUNTER] != counter) {
    (void)snprintf(text, sizeof text,
                   "metadata DATA counter mismatch: expected %" PRIu64
                   ", got %" PRIu64 "-%" PRIu64,
                   counter, numbers[META_FIRST_COUNTER],
                   numbers[META_LAST_COUNTER]);
    jh_ble_stream_fail(&run->stream, text);
  }
}

/* A request the device must refuse with status and without a payload. */
static void check_refused(run_t *run, uint32_t id, const char *name, int status,
                          const char *failure) {
  message_t response;
  request(run, id, name, ENCODING_TEXT, NULL, 0, &response);
  if (jh_ble_stream_ok(&run->stream) &&
      (response.status != status || response.size != 0)) {
    char text[96];
    (void)snprintf(text, sizeof text, "%s: status=%d payload=", failure,
                   response.status);
    fail_payload(run, text, &response);
  }
}

static void check_router(run_t *run, uint32_t generation, bool full) {
  const size_t size = full ? FULL_PAYLOAD : SHORT_PAYLOAD;
  uint8_t payload[FULL_PAYLOAD];
  message_t response;
  for (size_t i = 0; i < size; ++i)
    payload[i] = (uint8_t)(i * 29u + generation * 17u + (i >> 8));
  request(run, 0x1000u + generation, "echo", ENCODING_BINARY, payload, size,
          &response);
  const uint32_t request_chunks = run->sent_chunks;
  const uint32_t response_chunks = run->received_chunks;
  if (!jh_ble_stream_ok(&run->stream))
    return;
  if (response.status != STATUS_OK || response.encoding != ENCODING_BINARY ||
      response.size != size || memcmp(response.payload, payload, size) != 0) {
    jh_ble_stream_fail(&run->stream, "binary echo response mismatch");
    return;
  }
  request(run, 0x2000u + generation, "metadata", ENCODING_TEXT, NULL, 0,
          &response);
  check_metadata(run, &response);
  if (!full)
    return;
  check_refused(run, 0x3000u + generation, "ble-forbidden", STATUS_EPERM,
                "source policy was not enforced");
  check_refused(run, 0x4000u + generation, "missing-command", STATUS_ENOENT,
                "unknown command result mismatch");
  run->router[0] = (int64_t)size;
  run->router[1] = request_chunks;
  run->router[2] = response_chunks;
}

/* A new authenticated session and what the device does in it. */
static void run_session(run_t *run, uint32_t generation, bool full) {
  jh_ble_stream_connect(&run->stream);
  if (!jh_ble_stream_ok(&run->stream))
    return;
  const uint32_t mtu =
      run->stream.mtu != 0 ? run->stream.mtu : JH_BLE_STREAM_MTU_MIN;
  if (mtu <= STREAM_DATA_OVERHEAD) {
    char text[64];
    (void)snprintf(text, sizeof text, "ATT MTU %" PRIu32 " cannot carry DATA",
                   mtu);
    jh_ble_stream_fail(&run->stream, text);
    return;
  }
  run->chunk = mtu - STREAM_DATA_OVERHEAD < JH_BLE_STREAM_PAYLOAD_MAX
                   ? mtu - STREAM_DATA_OVERHEAD
                   : JH_BLE_STREAM_PAYLOAD_MAX;
  jb_vector_clear(&run->received);
  check_ready(run);
  check_peripheral_request(run);
  check_router(run, generation, full);
}

/* The values of a run that passed. */
static void add_values(run_t *run) {
  static const char *const names[] = {"payload", "requestChunks",
                                      "responseChunks"};
  jh_verify_result_t *result = run->stream.result;
  if (!jh_ble_stream_ok(&run->stream))
    return;
  jh_ble_stream_keep(
      &run->stream,
      jh_verify_add_text(result, "target", run->options->assembly_target));
  jh_ble_stream_keep(
      &run->stream,
      jh_verify_add_text(result, "assembly", jh_span(run->options->assembly)));
  jh_ble_stream_keep(
      &run->stream,
      jh_verify_add_text(result, "board", run->options->assembly_board));
  jh_ble_stream_keep(
      &run->stream,
      jh_verify_add_text(result, "runtime", jh_span(run->options->runtime)));
  jh_ble_stream_keep(&run->stream, jh_verify_add_number(result, "reconnects",
                                                        run->ble->reconnects));
  jh_ble_stream_keep(
      &run->stream,
      jh_verify_add_number(result, "sessions",
                           (int64_t)jh_ble_stream_handshakes(&run->stream)));
  jh_ble_stream_keep(&run->stream,
                     jh_verify_add_group(result, "router", names, run->router,
                                         COUNTOF(names)));
}

static hal_status_t run_link(const jh_ble_link_t *link,
                             const jh_verify_options_t *options,
                             jh_verify_result_t *result) {
  run_t run = {.options = options, .ble = options->ble};
  char text[64];
  hal_status_t status = jb_vector_init(&run.received, 1, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_ble_stream_init(&run.stream, link, options->timeout_ms, result);
  if (status == HAL_OK) {
    run_session(&run, 1, true);
    for (uint32_t cycle = 1;
         cycle <= run.ble->reconnects && jh_ble_stream_ok(&run.stream);
         ++cycle) {
      jh_ble_stream_disconnect(&run.stream);
      run_session(&run, cycle + 1u, false);
      (void)snprintf(text, sizeof text, "reconnect %" PRIu32 " of %" PRIu32,
                     cycle, run.ble->reconnects);
      if (jh_ble_stream_ok(&run.stream) && options->prompt != NULL)
        options->prompt(text);
    }
    add_values(&run);
    jh_ble_stream_close(&run.stream);
    status = run.stream.status;
    jh_ble_stream_destroy(&run.stream);
  }
  jb_vector_destroy(&run.received);
  return status;
}

static hal_status_t check(const jh_verify_options_t *options,
                          jb_string_t *message) {
  if (options->timeout_ms >= TIMEOUT_MIN_MS)
    return HAL_OK;
  const hal_status_t status =
      jh_append(message, "--timeout-ms must be at least 1000");
  return status == HAL_OK ? HAL_EINVAL : status;
}

/* No fact, but the target and board of --assembly. */
static const jh_verify_fact_t assembly_ids[] = {{0}};

const jh_verify_fixture_t jh_verify_bluetooth_stream_commands = {
    .name = "bluetooth_stream_commands",
    .accepted = JH_VERIFY_OPT_ROOT | JH_VERIFY_OPT_ASSEMBLY |
                JH_VERIFY_OPT_RUNTIME | JH_VERIFY_OPT_TIMEOUT |
                JH_VERIFY_OPT_BLE,
    .required =
        JH_VERIFY_OPT_ROOT | JH_VERIFY_OPT_ASSEMBLY | JH_VERIFY_OPT_RUNTIME,
    .runtimes = runtimes,
    .timeout_ms = 10000u,
    .facts = assembly_ids,
    .check = check,
    .project = "examples/26_ble_stream",
    .ble = {.name = "JH Commands", .reconnects = 1u},
    .run_link = run_link,
};
