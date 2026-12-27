#include "jh_net_probes.h"
#include "hal/core/jh_endian.h"
#include "hal/network/hal_udp.h"
#include "hal/system/hal_system.h"
#include "jh_failure.h"
#include "jh_verify.h"
#include <jb/array.h>
#include <stdio.h>
#include <string.h>

/* Longest wait for one byte; the device is polled between two waits. */
#define STEP_MS 2u
#define ANSWER_MS 5000u
#define RAW_ANSWER_MS 8000u
#define WS_CLOSE_MS 6000u
/* A client that never finishes its request must be gone by then. */
#define SLOW_MS 30000u
/* Idle clients must have made room for a real one by then. */
#define POOL_MS 20000u
#define PAUSE_MS 500u
#define STOPPED_MS 5000u
#define REFUSED_MS 2000u
#define DATAGRAM_MS 2000u
#define DATAGRAMS 5u
#define IDLE_CLIENTS 3u

#define PAGE "JH-ESP-HTTP-OK"
#define FILE_BODY "JH-ESP-FILE\n"
#define UPLOAD "JH-UPLOAD"
#define UPLOAD_TOKEN "X-JH-Token: jh-esp-upload\r\n"
#define CONSOLE_PASSWORD "jh-esp-console"
#define PING "{\"cmd\":\"ping\"}"
/* The key and its answer in RFC 6455, section 1.3. */
#define WS_KEY "dGhlIHNhbXBsZSBub25jZQ=="
#define WS_ACCEPT "s3pPLMBiTxaQ9kYGzzhZRbK+xOo="
#define WS_TEXT 0x81u
#define WS_CLOSE 0x88u

static const char *const probe_names[] = {
    "http_get",
    "http_head",
    "http_post",
    "http_404",
    "http_500",
    "http_malformed",
    "files_get",
    "files_not_modified",
    "files_upload_denied",
    "files_upload",
    "files_traversal",
    "commands_http",
    "commands_unknown",
    "commands_bad_json",
    "ws_echo",
    "ws_command",
    "ws_unmasked",
    "ws_oversize",
    "ws_pool",
    "console_auth_failure",
    "console_command",
    "console_busy",
    "ipv6_udp",
    "ipv6_tcp",
    "http_slow_client",
    "http_pool_exhaustion",
    "restart_http",
    "restart_ws",
    "stop_closes_clients",
    "stop_refuses_clients",
};
JB_STATIC_ASSERT(COUNTOF(probe_names) == JH_NET_PROBES,
                 "every probe has a name");

/* A TCP connection to the device and what it sent. */
typedef struct {
  jh_net_device_t *device;
  hal_tcp_socket_t socket;
  bool ended; /* The device closed the connection. */
  size_t size;
  char data[2048];
} client_t;

typedef struct {
  int64_t status;
  jb_json_span_t head, body; /* The head ends with the end of its last line. */
} reply_t;

const char *jh_net_probe_name(jh_net_probe_t probe) {
  return probe_names[probe];
}

void jh_net_probes_init(jh_net_device_t *device) {
  *device = (jh_net_device_t){0};
  for (size_t i = 0; i < COUNTOF(device->results); ++i)
    device->results[i] = HAL_ESTATE;
}

static hal_status_t expect(bool passed) { return passed ? HAL_OK : HAL_EPROTO; }

static void pause_ms(jh_net_device_t *device, uint32_t ms) {
  const uint32_t started = hal_millis();
  while (!hal_millis_deadline_expired(started, ms)) {
    device->wait(device->context);
    hal_delay_ms(STEP_MS);
  }
}

/* ---- Connections ------------------------------------------------------- */

static void client_close(client_t *client) {
  hal_tcp_socket_close(client->socket);
  client->socket = NULL;
}

static hal_status_t client_open(client_t *client, jh_net_device_t *device,
                                const hal_net_endpoint_t *server,
                                uint32_t timeout_ms) {
  client->device = device;
  client->socket = NULL;
  client->ended = false;
  client->size = 0;
  hal_status_t status = hal_tcp_socket_open_ex(&client->socket);
  if (status == HAL_OK)
    status = hal_tcp_socket_connect_ex(client->socket, server, timeout_ms);
  if (status == HAL_OK)
    device->wait(device->context);
  else
    client_close(client);
  return status;
}

static hal_status_t client_send(client_t *client, const void *data,
                                size_t size) {
  const unsigned char *next = data;
  const uint32_t started = hal_millis();
  while (size != 0) {
    size_t count = 0;
    const hal_status_t status =
        hal_tcp_socket_send_ex(client->socket, next, size, &count);
    if (status != HAL_OK && status != HAL_EAGAIN)
      return status;
    next += count;
    size -= count;
    if (hal_millis_deadline_expired(started, ANSWER_MS))
      return HAL_ETIMEOUT;
    client->device->wait(client->device->context);
  }
  return HAL_OK;
}

static hal_status_t client_send_text(client_t *client, const char *text) {
  return client_send(client, text, strlen(text));
}

/* Wait until the device sends more or ends the connection, also by a reset. */
static hal_status_t client_receive(client_t *client, uint32_t started,
                                   uint32_t limit_ms) {
  size_t count = 0;
  if (client->size == sizeof client->data)
    return HAL_EOVERFLOW;
  for (;;) {
    client->device->wait(client->device->context);
    const hal_status_t status = hal_tcp_socket_recv_ex(
        client->socket, client->data + client->size,
        sizeof client->data - client->size, STEP_MS, &count);
    if (status != HAL_ETIMEOUT && status != HAL_EAGAIN)
      break;
    if (hal_millis_deadline_expired(started, limit_ms))
      return HAL_ETIMEOUT;
  }
  client->size += count;
  client->ended = count == 0;
  return HAL_OK;
}

static jb_json_span_t client_text(const client_t *client) {
  return (jb_json_span_t){client->data, client->size};
}

/* Read until the device ends the connection. */
static hal_status_t client_finish(client_t *client, uint32_t limit_ms) {
  const uint32_t started = hal_millis();
  hal_status_t status = HAL_OK;
  while (status == HAL_OK && !client->ended)
    status = client_receive(client, started, limit_ms);
  return status;
}

/* Read until the device sent marker. */
static hal_status_t client_expect(client_t *client, const char *marker) {
  const uint32_t started = hal_millis();
  hal_status_t status = HAL_OK;
  while (status == HAL_OK &&
         !jh_verify_search(client_text(client), marker, NULL))
    status =
        client->ended ? HAL_EPROTO : client_receive(client, started, ANSWER_MS);
  return status;
}

/* ---- HTTP -------------------------------------------------------------- */

/* The status and the parts of a complete answer. */
static hal_status_t parse_reply(const client_t *client, reply_t *reply) {
  static const char version[] = "HTTP/1.1 ";
  const jb_json_span_t text = client_text(client);
  size_t start = 0, end = 0;
  if (!jh_verify_search(text, "\r\n\r\n", &end) ||
      !jh_verify_search(text, version, &start) || start != 0 ||
      end < strlen(version) + 3 ||
      !jh_verify_int((jb_json_span_t){text.data + strlen(version), 3},
                     &reply->status))
    return HAL_EPROTO;
  reply->head = (jb_json_span_t){text.data, end + 2};
  reply->body = (jb_json_span_t){text.data + end + 4, text.length - end - 4};
  return HAL_OK;
}

/* Send one request with headers, complete lines, and with body unless it is
 * NULL. The parts of reply point into client. */
static hal_status_t request(jh_net_device_t *device, client_t *client,
                            const char *line, const char *headers,
                            const char *body, reply_t *reply) {
  char text[512], length[40] = "";
  if (body != NULL)
    (void)snprintf(length, sizeof length, "Content-Length: %zu\r\n",
                   strlen(body));
  const int size =
      snprintf(text, sizeof text, "%s HTTP/1.1\r\nHost: board\r\n%s%s\r\n%s",
               line, length, headers, body != NULL ? body : "");
  if (size < 0 || (size_t)size >= sizeof text)
    return HAL_EOVERFLOW;
  hal_status_t status = client_open(
      client, device, &device->servers[JH_NET_SERVER_HTTP], ANSWER_MS);
  if (status != HAL_OK)
    return status;
  status = client_send(client, text, (size_t)size);
  if (status == HAL_OK)
    status = client_finish(client, ANSWER_MS);
  client_close(client);
  return status == HAL_OK ? parse_reply(client, reply) : status;
}

/* HAL_OK when the answer has status and, unless body is NULL, holds body:
 * all of it is body with whole. */
static hal_status_t ask(jh_net_device_t *device, const char *line,
                        const char *headers, const char *body, int64_t wanted,
                        const char *answer, bool whole) {
  client_t client;
  reply_t reply = {0};
  const hal_status_t status =
      request(device, &client, line, headers, body, &reply);
  if (status != HAL_OK)
    return status;
  return expect(
      reply.status == wanted &&
      (answer == NULL || (jh_verify_search(reply.body, answer, NULL) &&
                          (!whole || reply.body.length == strlen(answer)))));
}

static hal_status_t get_page(jh_net_device_t *device) {
  return ask(device, "GET /jh-net", "", NULL, 200, PAGE, true);
}

static hal_status_t probe_head(jh_net_device_t *device) {
  client_t client;
  reply_t reply = {0};
  const hal_status_t status =
      request(device, &client, "HEAD /jh-net", "", NULL, &reply);
  return status != HAL_OK
             ? status
             : expect(reply.status == 200 && reply.body.length == 0 &&
                      jh_verify_search(reply.head, "\r\nContent-Length: 14\r\n",
                                       NULL));
}

/* The text the device sends for bytes until it ends the connection. */
static hal_status_t exchange(jh_net_device_t *device, client_t *client,
                             const char *bytes) {
  hal_status_t status = client_open(
      client, device, &device->servers[JH_NET_SERVER_HTTP], ANSWER_MS);
  if (status == HAL_OK)
    status = client_send_text(client, bytes);
  if (status == HAL_OK)
    status = client_finish(client, RAW_ANSWER_MS);
  client_close(client);
  return status;
}

static hal_status_t probe_malformed(jh_net_device_t *device) {
  client_t client;
  reply_t reply = {0};
  hal_status_t status = exchange(device, &client, "BOGUS\r\n\r\n");
  if (status == HAL_OK)
    status = parse_reply(&client, &reply);
  return status != HAL_OK ? status : expect(reply.status == 400);
}

static void probe_http(jh_net_device_t *device) {
  hal_status_t *results = device->results;
  results[JH_NET_HTTP_GET] = get_page(device);
  results[JH_NET_HTTP_HEAD] = probe_head(device);
  results[JH_NET_HTTP_POST] =
      ask(device, "POST /echo", "", "JH-POST-BODY", 201, "JH-POST-BODY", true);
  results[JH_NET_HTTP_404] =
      ask(device, "GET /missing", "", NULL, 404, NULL, false);
  results[JH_NET_HTTP_500] =
      ask(device, "GET /fail", "", NULL, 500, NULL, false);
  results[JH_NET_HTTP_MALFORMED] = probe_malformed(device);
}

/* Get the file, then once more with its entity tag. */
static void probe_file(jh_net_device_t *device) {
  static const char name[] = "\r\nETag: ";
  hal_status_t *results = device->results;
  client_t client;
  reply_t reply = {0};
  char header[160] = "";
  size_t at = 0;
  hal_status_t status =
      request(device, &client, "GET /fs/hello.txt", "", NULL, &reply);
  if (status == HAL_OK)
    status = expect(reply.status == 200 &&
                    jh_span_equal(reply.body, jh_span(FILE_BODY)) &&
                    jh_verify_search(reply.head, name, &at));
  results[JH_NET_FILES_GET] = status;
  if (status != HAL_OK)
    return;
  const char *tag = reply.head.data + at + strlen(name);
  const size_t left = reply.head.length - at - strlen(name);
  const char *end = memchr(tag, '\r', left);
  (void)snprintf(header, sizeof header, "If-None-Match: %.*s\r\n",
                 (int)(end != NULL ? (size_t)(end - tag) : left), tag);
  results[JH_NET_FILES_NOT_MODIFIED] =
      ask(device, "GET /fs/hello.txt", header, NULL, 304, NULL, false);
}

static hal_status_t probe_traversal(jh_net_device_t *device) {
  client_t client;
  reply_t reply = {0};
  const hal_status_t status =
      request(device, &client, "GET /fs/../secret", "", NULL, &reply);
  return status != HAL_OK ? status
                          : expect(reply.status == 400 || reply.status == 403 ||
                                   reply.status == 404);
}

static void probe_files(jh_net_device_t *device) {
  hal_status_t *results = device->results;
  probe_file(device);
  results[JH_NET_FILES_UPLOAD_DENIED] =
      ask(device, "PUT /fs/upload.txt", "", UPLOAD, 403, NULL, false);
  hal_status_t status =
      ask(device, "PUT /fs/upload.txt", UPLOAD_TOKEN, UPLOAD, 201, NULL, false);
  if (status == HAL_OK)
    status = ask(device, "GET /fs/upload.txt", "", NULL, 200, UPLOAD, true);
  results[JH_NET_FILES_UPLOAD] = status;
  results[JH_NET_FILES_TRAVERSAL] = probe_traversal(device);
}

static void probe_commands(jh_net_device_t *device) {
  static const char json[] = "Content-Type: application/json\r\n";
  hal_status_t *results = device->results;
  results[JH_NET_COMMANDS_HTTP] =
      ask(device, "POST /cmd", json, PING, 200, "pong", false);
  results[JH_NET_COMMANDS_UNKNOWN] =
      ask(device, "POST /cmd", "", "{\"cmd\":\"jh-none\"}", 404, NULL, false);
  results[JH_NET_COMMANDS_BAD_JSON] =
      ask(device, "POST /cmd", "", "{\"cmd\":", 400, NULL, false);
}

/* A client that never finishes its request gets 408, and another one is served
 * meanwhile. */
static hal_status_t probe_slow_client(jh_net_device_t *device) {
  client_t client;
  reply_t reply = {0};
  hal_status_t status = client_open(
      &client, device, &device->servers[JH_NET_SERVER_HTTP], ANSWER_MS);
  if (status == HAL_OK)
    status = client_send_text(&client, "GET /jh-net HTTP/1.1\r\nHost: x\r\n");
  if (status == HAL_OK)
    status = get_page(device);
  if (status == HAL_OK)
    status = client_finish(&client, SLOW_MS);
  if (status == HAL_OK)
    status = parse_reply(&client, &reply);
  client_close(&client);
  return status != HAL_OK ? status : expect(reply.status == 408);
}

/* Idle connections fill the places for clients; the device drops them and
 * serves a real request. */
static hal_status_t probe_full_pool(jh_net_device_t *device) {
  client_t idle[IDLE_CLIENTS];
  hal_status_t status = HAL_OK;
  size_t opened = 0;
  while (status == HAL_OK && opened < COUNTOF(idle))
    status = client_open(&idle[opened++], device,
                         &device->servers[JH_NET_SERVER_HTTP], ANSWER_MS);
  const uint32_t started = hal_millis();
  while (status == HAL_OK && (status = get_page(device)) != HAL_OK &&
         !hal_millis_deadline_expired(started, POOL_MS)) {
    pause_ms(device, PAUSE_MS);
    status = HAL_OK;
  }
  while (opened > 0)
    client_close(&idle[--opened]);
  return status;
}

/* ---- WebSocket --------------------------------------------------------- */

/* Open a session. HAL_EPROTO when the device answers anything but the
 * upgrade. */
static hal_status_t ws_open(client_t *client, jh_net_device_t *device) {
  size_t end = 0;
  hal_status_t status = client_open(
      client, device, &device->servers[JH_NET_SERVER_WS], ANSWER_MS);
  if (status == HAL_OK)
    status =
        client_send_text(client, "GET /ws HTTP/1.1\r\nHost: board\r\n"
                                 "Upgrade: websocket\r\nConnection: Upgrade\r\n"
                                 "Sec-WebSocket-Key: " WS_KEY "\r\n"
                                 "Sec-WebSocket-Version: 13\r\n\r\n");
  if (status == HAL_OK)
    status = client_expect(client, "\r\n\r\n");
  const jb_json_span_t text = client_text(client);
  if (status == HAL_OK)
    status = expect(jh_verify_search(text, " 101 ", NULL) &&
                    jh_verify_search(text, WS_ACCEPT, NULL));
  if (status != HAL_OK) {
    client_close(client);
    return status;
  }
  (void)jh_verify_search(text, "\r\n\r\n", &end);
  client->size -= end + 4;
  memmove(client->data, client->data + end + 4, client->size);
  return HAL_OK;
}

/* Send one text frame of at most 300 bytes. */
static hal_status_t ws_send(client_t *client, const char *text, size_t length,
                            bool masked) {
  static const unsigned char mask[] = {0x4A, 0x48, 0x57, 0x53};
  unsigned char frame[8 + 300] = {WS_TEXT};
  size_t at = 2;
  frame[1] = masked ? 0x80 : 0;
  if (length < 126)
    frame[1] |= (unsigned char)length;
  else {
    frame[1] |= 126;
    jh_store_be16(frame + at, (uint16_t)length);
    at += 2;
  }
  if (masked) {
    memcpy(frame + at, mask, sizeof mask);
    at += sizeof mask;
  }
  for (size_t i = 0; i < length; ++i)
    frame[at + i] =
        (unsigned char)(text[i] ^ (masked ? mask[i % sizeof mask] : 0));
  return client_send(client, frame, at + length);
}

/* Read a short text frame. */
static hal_status_t ws_read(client_t *client, jb_json_span_t *text) {
  const uint32_t started = hal_millis();
  const unsigned char *frame = (const unsigned char *)client->data;
  hal_status_t status = HAL_OK;
  while (status == HAL_OK &&
         (client->size < 2 || client->size < 2u + (frame[1] & 0x7Fu)))
    status =
        client->ended ? HAL_EPROTO : client_receive(client, started, ANSWER_MS);
  if (status != HAL_OK)
    return status;
  *text = (jb_json_span_t){client->data + 2, frame[1] & 0x7Fu};
  return expect(frame[0] == WS_TEXT);
}

/* HAL_OK when the answer to text holds answer; all of it is answer with
 * whole. */
static hal_status_t ws_ask(jh_net_device_t *device, const char *text,
                           const char *answer, bool whole) {
  client_t client;
  jb_json_span_t got = {0};
  hal_status_t status = ws_open(&client, device);
  if (status != HAL_OK)
    return status;
  status = ws_send(&client, text, strlen(text), true);
  if (status == HAL_OK)
    status = ws_read(&client, &got);
  if (status == HAL_OK)
    status = expect(jh_verify_search(got, answer, NULL) &&
                    (!whole || got.length == strlen(answer)));
  client_close(&client);
  return status;
}

static hal_status_t ws_echo(jh_net_device_t *device) {
  return ws_ask(device, "JH-ESP-WS-REQ", "JH-ESP-WS-OK", true);
}

/* The device ends the session after a frame it must refuse, with a close frame
 * or without a word. */
static hal_status_t ws_refuses(jh_net_device_t *device, const char *text,
                               size_t length, bool masked) {
  client_t client;
  hal_status_t status = ws_open(&client, device);
  if (status != HAL_OK)
    return status;
  status = ws_send(&client, text, length, masked);
  if (status == HAL_OK)
    status = client_finish(&client, WS_CLOSE_MS);
  if (status == HAL_OK)
    status =
        expect(client.size == 0 || (unsigned char)client.data[0] == WS_CLOSE);
  client_close(&client);
  return status;
}

/* Two sessions fill the server: a third client gets 503, and one more is served
 * when they are gone. The server refuses a client without reading its request.
 * One sent anyway could end in a reset, after which Windows drops the
 * answer. */
static hal_status_t probe_ws_pool(jh_net_device_t *device) {
  client_t first, second, extra;
  hal_status_t status = ws_open(&first, device);
  if (status == HAL_OK)
    status = ws_open(&second, device);
  if (status == HAL_OK) {
    status = client_open(&extra, device, &device->servers[JH_NET_SERVER_WS],
                         ANSWER_MS);
    if (status == HAL_OK)
      status = client_expect(&extra, " 503 ");
    client_close(&extra);
    client_close(&second);
  }
  client_close(&first);
  if (status != HAL_OK)
    return status;
  pause_ms(device, PAUSE_MS);
  return ws_echo(device);
}

static void probe_ws(jh_net_device_t *device) {
  static const char unmasked[] = "JH-UNMASKED";
  hal_status_t *results = device->results;
  char large[300];
  memset(large, 'x', sizeof large);
  results[JH_NET_WS_ECHO] = ws_echo(device);
  results[JH_NET_WS_COMMAND] = ws_ask(device, PING, "pong", false);
  results[JH_NET_WS_UNMASKED] =
      ws_refuses(device, unmasked, strlen(unmasked), false);
  results[JH_NET_WS_OVERSIZE] = ws_refuses(device, large, sizeof large, true);
  results[JH_NET_WS_POOL] = probe_ws_pool(device);
}

/* ---- Net console ------------------------------------------------------- */

/* Connect with password and read the answer through marker. */
static hal_status_t console_open(client_t *client, jh_net_device_t *device,
                                 const char *password, const char *marker) {
  hal_status_t status = client_open(
      client, device, &device->servers[JH_NET_SERVER_CONSOLE], ANSWER_MS);
  if (status == HAL_OK)
    status = client_expect(client, "Password: ");
  client->size = 0;
  if (status == HAL_OK)
    status = client_send_text(client, password);
  if (status == HAL_OK)
    status = client_expect(client, marker);
  if (status != HAL_OK)
    client_close(client);
  return status;
}

static hal_status_t console_login(client_t *client, jh_net_device_t *device) {
  return console_open(client, device, CONSOLE_PASSWORD "\n", "OK\r\n> ");
}

static hal_status_t probe_console_command(jh_net_device_t *device) {
  client_t client;
  hal_status_t status = console_login(&client, device);
  if (status == HAL_OK)
    status = client_send_text(&client, "ping\n");
  if (status == HAL_OK)
    status = client_expect(&client, "JH-ESP-CONSOLE-OK");
  client_close(&client);
  return status;
}

/* Two clients fill the console; a third one is told so. */
static hal_status_t probe_console_busy(jh_net_device_t *device) {
  client_t first, second, extra;
  hal_status_t status = console_login(&first, device);
  if (status == HAL_OK)
    status = console_login(&second, device);
  if (status == HAL_OK) {
    status = client_open(&extra, device,
                         &device->servers[JH_NET_SERVER_CONSOLE], ANSWER_MS);
    if (status == HAL_OK)
      status = client_expect(&extra, "ERR busy");
    client_close(&extra);
    client_close(&second);
  }
  client_close(&first);
  return status;
}

static void probe_console(jh_net_device_t *device) {
  client_t client;
  device->results[JH_NET_CONSOLE_AUTH_FAILURE] =
      console_open(&client, device, "jh-wrong\n", "ERR auth");
  client_close(&client);
  device->results[JH_NET_CONSOLE_COMMAND] = probe_console_command(device);
  device->results[JH_NET_CONSOLE_BUSY] = probe_console_busy(device);
}

/* ---- IPv6 -------------------------------------------------------------- */

/* Send text from socket and wait for its echo. */
static hal_status_t udp6_echo(jh_net_device_t *device, hal_udp_socket_t socket,
                              const char *text) {
  char answer[64];
  size_t count = 0;
  hal_net_endpoint_t sender;
  hal_status_t status = hal_udp_socket_sendto_ex(socket, text, strlen(text),
                                                 &device->udp6, &count);
  const uint32_t started = hal_millis();
  while (status == HAL_OK) {
    device->wait(device->context);
    status = hal_udp_socket_recvfrom_ex(socket, answer, sizeof answer, &sender,
                                        STEP_MS, &count);
    if (status == HAL_OK)
      return expect(count == strlen(text) && memcmp(answer, text, count) == 0);
    if ((status == HAL_ETIMEOUT || status == HAL_EAGAIN) &&
        !hal_millis_deadline_expired(started, DATAGRAM_MS))
      status = HAL_OK;
  }
  return status;
}

/* The address of the device may still be tentative, so ask more than once. */
static hal_status_t probe_udp6(jh_net_device_t *device) {
  const hal_net_endpoint_t local = {.family = device->udp6.family,
                                    .addr_len = device->udp6.addr_len};
  hal_udp_socket_t socket = NULL;
  hal_status_t status = hal_udp_socket_open_ex(&socket);
  if (status == HAL_OK)
    status = hal_udp_socket_bind_ex(socket, &local);
  if (status == HAL_OK) {
    size_t tries = 0;
    do
      status = udp6_echo(device, socket, "JH-ESP-V6-UDP");
    while (status == HAL_ETIMEOUT && ++tries < DATAGRAMS);
  }
  hal_udp_socket_close(socket);
  return status;
}

static hal_status_t probe_tcp6(jh_net_device_t *device) {
  client_t client;
  hal_status_t status = client_open(&client, device, &device->tcp6, ANSWER_MS);
  if (status == HAL_OK)
    status = client_send_text(&client, "JH-ESP-V6-TCP");
  if (status == HAL_OK)
    status = client_expect(&client, "JH-ESP-V6-TCP");
  client_close(&client);
  return status;
}

typedef struct {
  uint32_t address, index;
} interface_t;

static hal_status_t find_interface(const hal_net_ipv4_interface_t *entry,
                                   void *context) {
  interface_t *wanted = context;
  if (entry->address == wanted->address)
    wanted->index = entry->index;
  return HAL_OK;
}

hal_status_t jh_net_link_local(const uint8_t mac[6], const uint8_t host[4],
                               hal_net_endpoint_t *address) {
  interface_t interface = {jh_load_be32(host), 0};
  const hal_status_t status =
      hal_net_host_visit_ipv4_interfaces(find_interface, &interface);
  if (status != HAL_OK)
    return status;
  /* fe80:: and the MAC as a modified EUI-64. */
  *address = (hal_net_endpoint_t){.family = HAL_NET_AF_INET6,
                                  .addr = {0xFE, 0x80, 0, 0, 0, 0, 0, 0,
                                           mac[0] ^ 2u, mac[1], mac[2], 0xFF,
                                           0xFE, mac[3], mac[4], mac[5]},
                                  .addr_len = HAL_NET_IPV6_ADDR_LEN,
                                  .scope_id = interface.index};
  return interface.index != 0 ? HAL_OK : HAL_ENOENT;
}

/* ---- Phases ------------------------------------------------------------ */

void jh_net_probes_first(jh_net_device_t *device) {
  probe_http(device);
  probe_files(device);
  probe_commands(device);
  probe_ws(device);
  probe_console(device);
  device->results[JH_NET_IPV6_UDP] = probe_udp6(device);
  device->results[JH_NET_IPV6_TCP] = probe_tcp6(device);
  device->results[JH_NET_HTTP_SLOW_CLIENT] = probe_slow_client(device);
  device->results[JH_NET_HTTP_POOL_EXHAUSTION] = probe_full_pool(device);
}

void jh_net_probes_restarted(jh_net_device_t *device) {
  client_t client;
  device->results[JH_NET_RESTART_HTTP] = get_page(device);
  device->results[JH_NET_RESTART_WS] = ws_echo(device);
  if (client_open(&client, device, &device->servers[JH_NET_SERVER_HTTP],
                  ANSWER_MS) == HAL_OK)
    device->held[JH_NET_SERVER_HTTP] = client.socket;
  if (ws_open(&client, device) == HAL_OK)
    device->held[JH_NET_SERVER_WS] = client.socket;
  if (console_login(&client, device) == HAL_OK)
    device->held[JH_NET_SERVER_CONSOLE] = client.socket;
}

static hal_status_t held_client_ends(jh_net_device_t *device, size_t server) {
  client_t client = {.device = device, .socket = device->held[server]};
  return client.socket != NULL ? client_finish(&client, STOPPED_MS)
                               : HAL_ESTATE;
}

static hal_status_t server_refuses(jh_net_device_t *device, size_t server) {
  client_t client;
  const hal_status_t status =
      client_open(&client, device, &device->servers[server], REFUSED_MS);
  client_close(&client);
  return expect(status != HAL_OK);
}

void jh_net_probes_stopped(jh_net_device_t *device) {
  hal_status_t closes = HAL_OK, refuses = HAL_OK;
  for (size_t i = 0; i < JH_NET_SERVERS && closes == HAL_OK; ++i)
    closes = held_client_ends(device, i);
  for (size_t i = 0; i < JH_NET_SERVERS && refuses == HAL_OK; ++i)
    refuses = server_refuses(device, i);
  device->results[JH_NET_STOP_CLOSES_CLIENTS] = closes;
  device->results[JH_NET_STOP_REFUSES_CLIENTS] = refuses;
  jh_net_probes_close(device);
}

void jh_net_probes_close(jh_net_device_t *device) {
  for (size_t i = 0; i < COUNTOF(device->held); ++i) {
    hal_tcp_socket_close(device->held[i]);
    device->held[i] = NULL;
  }
}
