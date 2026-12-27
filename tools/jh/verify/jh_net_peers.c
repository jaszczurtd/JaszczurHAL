#include "jh_net_peers.h"
#include "hal/core/jh_endian.h"
#include "hal/network/hal_tcp.h"
#include "hal/network/hal_udp.h"
#include "hal/network/jh_net_address_utils.h"
#include "hal/network/tls/BearSSL/jh_bearssl_engine.h"
#include "hal/network/tls/BearSSL/jh_bearssl_hal_tcp_io.h"
#include "hal/system/hal_system.h"
#include "jh_verify.h"
#include <jb/allocator.h>
#include <jb/array.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define BUFFER_BYTES 4096u
#define LISTENER_LIMIT 12u
#define DATAGRAM_LIMIT 3u
#define CONNECTION_LIMIT 32u
#define BACKLOG 8u
/* A client that starts a request and stops is dropped after this long. */
#define IDLE_MS 30000u
/* Records one poll of a TLS connection moves at most. */
#define TLS_STEPS 16u
#define NTP_BYTES 48u
/* Seconds from 1900, where NTP starts, to 1970. */
#define NTP_EPOCH_OFFSET 2208988800u

typedef struct {
  br_ssl_server_context server;
  jh_bearssl_hal_tcp_transport_t transport;
  bool closing; /* The close_notify alert was requested. */
  unsigned char records[BR_SSL_BUFSIZE_BIDI];
} tls_t;

typedef struct {
  hal_tcp_socket_t socket; /* NULL for a free place. */
  tls_t *tls;              /* NULL in the clear. */
  jh_net_role_t role;
  uint32_t active_ms;       /* When bytes last moved. */
  bool ended;               /* Closes once out is sent. */
  size_t received, pending; /* Bytes at the start of in and of out. */
  unsigned char in[BUFFER_BYTES], out[BUFFER_BYTES];
} connection_t;

typedef struct {
  hal_tcp_listener_t socket;
  jh_net_role_t role;
  bool tls;
} listener_t;

typedef struct {
  hal_udp_socket_t socket;
  jh_net_datagram_role_t role;
} datagrams_t;

struct jh_net_peers {
  const jh_test_identity_t *identity;
  size_t listening, bound;
  listener_t listeners[LISTENER_LIMIT];
  datagrams_t datagrams[DATAGRAM_LIMIT];
  connection_t connections[CONNECTION_LIMIT];
};

static void *allocate(size_t size) {
  const jb_allocator_t *heap = jb_heap_allocator();
  return heap->allocate(heap->context, size);
}

static void release(void *data) {
  const jb_allocator_t *heap = jb_heap_allocator();
  if (data != NULL)
    heap->release(heap->context, data);
}

bool jh_net_ipv4(jb_json_span_t host, uint16_t port, hal_net_endpoint_t *out) {
  char text[16] = "";
  *out = (hal_net_endpoint_t){.family = HAL_NET_AF_INET,
                              .addr_len = HAL_NET_IPV4_ADDR_LEN,
                              .port = port};
  if (host.length >= sizeof text)
    return false;
  memcpy(text, host.data, host.length);
  return jh_net_parse_ipv4_literal(text, out->addr);
}

/* ---- Connections ------------------------------------------------------- */

static void drop(connection_t *c) {
  hal_tcp_socket_close(c->socket);
  release(c->tls);
  c->socket = NULL;
  c->tls = NULL;
}

/* Send and receive what the records of c allow. */
static hal_status_t pump(tls_t *tls, jh_bearssl_poll_result_t *result) {
  return jh_bearssl_engine_poll_for_read(
      &tls->server.eng, &tls->transport.transport, TLS_STEPS, result);
}

static hal_status_t receive_tls(tls_t *tls, unsigned char *to, size_t room,
                                size_t *count, bool *moved) {
  jh_bearssl_poll_result_t result;
  const hal_status_t status = pump(tls, &result);
  *moved = result.steps != 0;
  if (status != HAL_OK || result.event == JH_BEARSSL_EVENT_CLOSED)
    return status; /* HAL_OK without bytes: the client closed. */
  if (result.event != JH_BEARSSL_EVENT_APPLICATION_READABLE)
    return HAL_EAGAIN;
  size_t available = 0;
  const unsigned char *from =
      br_ssl_engine_recvapp_buf(&tls->server.eng, &available);
  *count = available < room ? available : room;
  memcpy(to, from, *count);
  br_ssl_engine_recvapp_ack(&tls->server.eng, *count);
  return HAL_OK;
}

/* Add what the client sent to in; ended when it closed its side. HAL_EAGAIN
 * without new bytes. */
static hal_status_t receive(connection_t *c, bool *moved) {
  unsigned char *to = c->in + c->received;
  const size_t room = sizeof c->in - c->received;
  size_t count = 0;
  if (room == 0)
    return HAL_EAGAIN;
  const hal_status_t status =
      c->tls != NULL ? receive_tls(c->tls, to, room, &count, moved)
                     : hal_tcp_socket_recv_ex(c->socket, to, room, 0, &count);
  if (status != HAL_OK)
    return status;
  c->received += count;
  c->ended = count == 0;
  *moved = true;
  return HAL_OK;
}

/* Send the records that are ready. The pump leaves them while bytes of the
 * client wait to be read, and no more bytes can be queued until they are out.
 * HAL_EAGAIN when the socket takes no more. */
static hal_status_t send_records(tls_t *tls, bool *moved) {
  br_ssl_engine_context *engine = &tls->server.eng;
  const jh_bearssl_transport_t *transport = &tls->transport.transport;
  hal_status_t status = HAL_OK;
  for (unsigned i = 0; i < TLS_STEPS && status == HAL_OK; ++i) {
    size_t length = 0, sent = 0;
    unsigned char *record = br_ssl_engine_sendrec_buf(engine, &length);
    if (record == NULL)
      break;
    status = transport->send(transport->context, record, length, &sent);
    if (status == HAL_OK) {
      br_ssl_engine_sendrec_ack(engine, sent);
      *moved = true;
    }
  }
  return status;
}

static hal_status_t transmit(connection_t *c, bool *moved) {
  size_t count = 0;
  if (c->tls != NULL) {
    br_ssl_engine_context *engine = &c->tls->server.eng;
    const hal_status_t status = send_records(c->tls, moved);
    unsigned char *to = br_ssl_engine_sendapp_buf(engine, &count);
    if (status != HAL_OK)
      return status;
    if (to == NULL)
      return HAL_EAGAIN;
    count = count < c->pending ? count : c->pending;
    memcpy(to, c->out, count);
    br_ssl_engine_sendapp_ack(engine, count);
    br_ssl_engine_flush(engine, 0);
  } else {
    const hal_status_t status =
        hal_tcp_socket_send_ex(c->socket, c->out, c->pending, &count);
    if (status != HAL_OK)
      return status;
  }
  c->pending -= count;
  memmove(c->out, c->out + count, c->pending);
  *moved = *moved || count != 0;
  return HAL_OK;
}

/* Whether c can be closed: TLS sends its close_notify alert first. */
static bool finished(connection_t *c) {
  jh_bearssl_poll_result_t result;
  if (c->tls == NULL)
    return true;
  if (!c->tls->closing)
    br_ssl_engine_close(&c->tls->server.eng);
  c->tls->closing = true;
  const hal_status_t status = pump(c->tls, &result);
  return status != HAL_EAGAIN ||
         (br_ssl_engine_current_state(&c->tls->server.eng) & BR_SSL_SENDREC) ==
             0;
}

/* ---- What the servers answer ------------------------------------------- */

static void consume(connection_t *c, size_t count) {
  c->received -= count;
  memmove(c->in, c->in + count, c->received);
}

/* Queue size bytes, for which out has room. */
static void reply(connection_t *c, const void *data, size_t size) {
  memcpy(c->out + c->pending, data, size);
  c->pending += size;
}

static void answer_echo(connection_t *c) {
  const size_t room = sizeof c->out - c->pending;
  const size_t count = c->received < room ? c->received : room;
  reply(c, c->in, count);
  consume(c, count);
}

static void answer_http(connection_t *c) {
  const jb_json_span_t request = {(const char *)c->in, c->received};
  char text[160];
  if (jh_verify_search(request, "\r\n\r\n", NULL)) {
    const int length =
        snprintf(text, sizeof text,
                 "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n"
                 "Content-Length: %zu\r\nConnection: close\r\n\r\n%s",
                 strlen(JH_NET_PAGE_BODY), JH_NET_PAGE_BODY);
    reply(c, text, (size_t)length);
    c->ended = true;
  } else if (c->received == sizeof c->in)
    c->ended = true;
}

/* The bytes of the MQTT packet at the start of in, *body of them before its
 * body, or 0 while it is not complete. A packet that in cannot hold ends the
 * connection. */
static size_t mqtt_packet(connection_t *c, size_t *body) {
  size_t length = 0, at = 1;
  for (unsigned shift = 0;; shift += 7) {
    if (at >= c->received)
      return 0;
    const unsigned char digit = c->in[at++];
    length |= (size_t)(digit & 0x7Fu) << shift;
    if ((digit & 0x80u) == 0)
      break;
    if (shift == 21) {
      c->ended = true;
      return 0;
    }
  }
  *body = at;
  c->ended = c->ended || at + length > sizeof c->in;
  return at + length <= c->received ? at + length : 0;
}

static void answer_mqtt_packet(connection_t *c, size_t size, size_t body) {
  static const unsigned char accepted[] = {0x20, 2, 0, 0};
  static const unsigned char alive[] = {0xD0, 0};
  unsigned char subscribed[] = {0x90, 3, 0, 0, 0};
  switch (c->in[0] >> 4) {
  case 1: /* CONNECT */
    reply(c, accepted, sizeof accepted);
    break;
  case 3: /* PUBLISH comes back with QoS 0. */
    c->in[0] = 0x30;
    reply(c, c->in, size);
    break;
  case 8: /* SUBSCRIBE: its body starts with the packet identifier. */
    memcpy(subscribed + 2, c->in + body, 2);
    reply(c, subscribed, sizeof subscribed);
    break;
  case 12: /* PINGREQ */
    reply(c, alive, sizeof alive);
    break;
  case 14: /* DISCONNECT */
    c->ended = true;
    break;
  default:
    break;
  }
}

/* An answer takes the bytes of its packet, or at most 5. */
static void answer_mqtt(connection_t *c) {
  size_t size, body = 0;
  while (!c->ended && (size = mqtt_packet(c, &body)) != 0 &&
         sizeof c->out - c->pending >= (size > 5u ? size : 5u)) {
    answer_mqtt_packet(c, size, body);
    consume(c, size);
  }
}

static void answer(connection_t *c) {
  if (c->role == JH_NET_ECHO)
    answer_echo(c);
  else if (c->role == JH_NET_HTTP)
    answer_http(c);
  else if (c->role == JH_NET_MQTT)
    answer_mqtt(c);
  else
    c->ended = true;
}

/* Whether an echo still holds bytes that it read before its client closed its
 * side. TLS ends both sides at once. */
static bool owes_echo(const connection_t *c) {
  return c->role == JH_NET_ECHO && c->tls == NULL && c->received != 0;
}

/* Whether c ends after status: it failed, was idle for too long or has sent
 * its last bytes. */
static bool is_over(connection_t *c, hal_status_t status) {
  if (status != HAL_OK && status != HAL_EAGAIN)
    return true;
  if (c->role != JH_NET_ECHO &&
      hal_millis_deadline_expired(c->active_ms, IDLE_MS))
    return true;
  return c->ended && c->pending == 0 && !owes_echo(c) && finished(c);
}

/* One step of c. True when bytes moved or it closed. */
static bool serve(connection_t *c) {
  bool moved = false;
  if (c->role == JH_NET_HOLD)
    return false;
  hal_status_t status = c->ended ? HAL_EAGAIN : receive(c, &moved);
  if (status == HAL_OK || (status == HAL_EAGAIN && c->received != 0))
    answer(c);
  if ((status == HAL_OK || status == HAL_EAGAIN) && c->pending != 0)
    status = transmit(c, &moved);
  if (moved)
    c->active_ms = hal_millis();
  if (!is_over(c, status))
    return moved;
  drop(c);
  return true;
}

/* ---- Servers ----------------------------------------------------------- */

static hal_status_t start_tls(const jh_test_identity_t *identity,
                              hal_tcp_socket_t socket, tls_t **out) {
  tls_t *tls = allocate(sizeof *tls);
  if (tls == NULL)
    return HAL_ENOMEM;
  tls->closing = false;
  br_ssl_server_init_full_rsa(&tls->server, identity->chain,
                              COUNTOF(identity->chain), identity->key);
  br_ssl_engine_set_buffer(&tls->server.eng, tls->records, sizeof tls->records,
                           1);
  const hal_status_t status =
      br_ssl_server_reset(&tls->server) != 0
          ? jh_bearssl_hal_tcp_transport_init(&tls->transport, socket)
          : HAL_EIO;
  if (status == HAL_OK)
    *out = tls;
  else
    release(tls);
  return status;
}

static connection_t *free_place(jh_net_peers_t *peers) {
  for (size_t i = 0; i < COUNTOF(peers->connections); ++i)
    if (peers->connections[i].socket == NULL)
      return &peers->connections[i];
  return NULL;
}

/* Accept one connection; without room for it, it is closed. */
static bool accept_next(jh_net_peers_t *peers, const listener_t *listener) {
  hal_tcp_socket_t socket = NULL;
  tls_t *tls = NULL;
  if (hal_tcp_listener_accept_ex(listener->socket, NULL, 0, &socket) != HAL_OK)
    return false;
  connection_t *c = listener->role != JH_NET_CLOSE ? free_place(peers) : NULL;
  if (c == NULL ||
      (listener->tls && start_tls(peers->identity, socket, &tls) != HAL_OK)) {
    hal_tcp_socket_close(socket);
    return true;
  }
  c->socket = socket;
  c->tls = tls;
  c->role = listener->role;
  c->active_ms = hal_millis();
  c->ended = false;
  c->received = 0;
  c->pending = 0;
  return true;
}

/* The answer to an NTP request with the host time, in place. */
static bool answer_ntp(unsigned char *packet, size_t length) {
  struct timespec now;
  if (length < NTP_BYTES || (packet[0] & 7u) != 3u ||
      timespec_get(&now, TIME_UTC) != TIME_UTC)
    return false;
  const uint32_t seconds = (uint32_t)((uint64_t)now.tv_sec + NTP_EPOCH_OFFSET);
  const uint32_t fraction =
      (uint32_t)(((uint64_t)now.tv_nsec << 32) / 1000000000u);
  unsigned char origin[8];
  memcpy(origin, packet + 40, sizeof origin);
  const unsigned char poll = packet[2];
  memset(packet, 0, NTP_BYTES);
  packet[0] = 0x24; /* Version 4, server. */
  packet[1] = 1;    /* Stratum. */
  packet[2] = poll;
  packet[3] = 0xEC; /* A precision of about 1 us. */
  memcpy(packet + 12, "JHES", 4);
  memcpy(packet + 24, origin, sizeof origin);
  /* The reference, receive and transmit times. */
  static const size_t stamps[] = {16, 32, 40};
  for (size_t i = 0; i < COUNTOF(stamps); ++i) {
    jh_store_be32(packet + stamps[i], seconds);
    jh_store_be32(packet + stamps[i] + 4, fraction);
  }
  return true;
}

static bool answer_datagram(const datagrams_t *server) {
  unsigned char packet[2048];
  hal_net_endpoint_t client;
  size_t count = 0, sent = 0;
  if (hal_udp_socket_recvfrom_ex(server->socket, packet, sizeof packet, &client,
                                 0, &count) != HAL_OK)
    return false;
  if (server->role == JH_NET_NTP)
    count = answer_ntp(packet, count) ? NTP_BYTES : 0;
  /* UDP may lose an answer; the client asks again. */
  if (count != 0)
    (void)hal_udp_socket_sendto_ex(server->socket, packet, count, &client,
                                   &sent);
  return true;
}

bool jh_net_peers_poll(jh_net_peers_t *peers) {
  bool moved = false;
  for (size_t i = 0; i < peers->listening; ++i)
    moved = accept_next(peers, &peers->listeners[i]) || moved;
  for (size_t i = 0; i < peers->bound; ++i)
    moved = answer_datagram(&peers->datagrams[i]) || moved;
  for (size_t i = 0; i < COUNTOF(peers->connections); ++i)
    if (peers->connections[i].socket != NULL)
      moved = serve(&peers->connections[i]) || moved;
  return moved;
}

hal_status_t jh_net_peers_listen(jh_net_peers_t *peers,
                                 const hal_net_endpoint_t *local,
                                 jh_net_role_t role, bool tls, uint16_t *port) {
  if (peers->listening == COUNTOF(peers->listeners) ||
      (tls && peers->identity == NULL))
    return HAL_EINVAL;
  listener_t *listener = &peers->listeners[peers->listening];
  *listener = (listener_t){.role = role, .tls = tls};
  hal_status_t status = hal_tcp_listener_open_ex(&listener->socket);
  if (status == HAL_OK)
    status = hal_tcp_listener_bind_ex(listener->socket, local);
  if (status == HAL_OK)
    status = hal_tcp_listener_listen_ex(listener->socket, BACKLOG);
  if (status == HAL_OK && port != NULL)
    status = hal_tcp_listener_port_ex(listener->socket, port);
  if (status == HAL_OK)
    ++peers->listening;
  else
    hal_tcp_listener_close(listener->socket);
  return status;
}

hal_status_t jh_net_peers_datagrams(jh_net_peers_t *peers,
                                    const hal_net_endpoint_t *local,
                                    jh_net_datagram_role_t role) {
  if (peers->bound == COUNTOF(peers->datagrams))
    return HAL_EINVAL;
  datagrams_t *server = &peers->datagrams[peers->bound];
  *server = (datagrams_t){.role = role};
  hal_status_t status = hal_udp_socket_open_ex(&server->socket);
  if (status == HAL_OK)
    status = hal_udp_socket_bind_ex(server->socket, local);
  if (status == HAL_OK)
    ++peers->bound;
  else
    hal_udp_socket_close(server->socket);
  return status;
}

hal_status_t jh_net_peers_create(const jh_test_identity_t *identity,
                                 jh_net_peers_t **out) {
  jh_net_peers_t *peers = allocate(sizeof *peers);
  if (peers == NULL)
    return HAL_ENOMEM;
  memset(peers, 0, sizeof *peers);
  peers->identity = identity;
  *out = peers;
  return HAL_OK;
}

void jh_net_peers_destroy(jh_net_peers_t *peers) {
  if (peers == NULL)
    return;
  for (size_t i = 0; i < COUNTOF(peers->connections); ++i)
    if (peers->connections[i].socket != NULL)
      drop(&peers->connections[i]);
  for (size_t i = 0; i < peers->listening; ++i)
    hal_tcp_listener_close(peers->listeners[i].socket);
  for (size_t i = 0; i < peers->bound; ++i)
    hal_udp_socket_close(peers->datagrams[i].socket);
  release(peers);
}
