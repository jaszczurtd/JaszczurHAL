/* The host side of the network fixture against real sockets on this host: the
 * servers with a client of their protocol, the certificates with the TLS
 * client of HAL, and the whole verifier with a board made of HAL's own HTTP,
 * WebSocket and net console servers. */
#include "hal/core/jh_endian.h"
#include "hal/network/hal_tcp.h"
#include "hal/network/hal_udp.h"
#include "hal/network/http/hal_http_files.h"
#include "hal/network/http/hal_http_server.h"
#include "hal/network/net_console/hal_net_console.h"
#include "hal/network/tls/hal_tls.h"
#include "hal/network/websocket/hal_websocket.h"
#include "hal/system/hal_system.h"
#include "jh_failure.h"
#include "jh_net_peers.h"
#include "jh_net_probes.h"
#include "jh_test_support.h"
#include "jh_verify.h"
#include "jh_verify_network.h"
#include <jb/array.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define WAIT_MS 5000u

static const uint8_t loopback[] = {127, 0, 0, 1};

/* ---- Servers of the host ----------------------------------------------- */

static hal_net_endpoint_t at(const uint8_t address[4], uint16_t port) {
  hal_net_endpoint_t endpoint = {.family = HAL_NET_AF_INET,
                                 .addr_len = HAL_NET_IPV4_ADDR_LEN,
                                 .port = port};
  memcpy(endpoint.addr, address, HAL_NET_IPV4_ADDR_LEN);
  return endpoint;
}

/* Ports that no address of the host listens on: the system chose each for a
 * listener, and all of them were open together. */
static bool free_ports(uint16_t *ports, size_t count) {
  static const uint8_t any[4] = {0};
  const hal_net_endpoint_t local = at(any, 0);
  hal_tcp_listener_t probes[8] = {NULL};
  bool found = count <= COUNTOF(probes);
  for (size_t i = 0; i < count && found; ++i)
    found = hal_tcp_listener_open_ex(&probes[i]) == HAL_OK &&
            hal_tcp_listener_bind_ex(probes[i], &local) == HAL_OK &&
            hal_tcp_listener_listen_ex(probes[i], 1) == HAL_OK &&
            hal_tcp_listener_port_ex(probes[i], &ports[i]) == HAL_OK;
  for (size_t i = 0; i < COUNTOF(probes); ++i)
    hal_tcp_listener_close(probes[i]);
  return found;
}

/* A UDP port that is free at the address of local, or 0. hal_udp does not
 * tell which port the system chose, so this tries some. */
static uint16_t free_datagram_port(hal_net_endpoint_t local) {
  for (size_t i = 0; i < 20; ++i) {
    hal_udp_socket_t probe = NULL;
    local.port = (uint16_t)(20000u + hal_micros() % 20000u);
    const bool is_free = hal_udp_socket_open_ex(&probe) == HAL_OK &&
                         hal_udp_socket_bind_ex(probe, &local) == HAL_OK;
    hal_udp_socket_close(probe);
    if (is_free)
      return local.port;
  }
  return 0;
}

/* What the server of role sends back for request until it has sent size bytes
 * or ended the connection, which *ended tells. */
static size_t talk(jh_net_role_t role, const void *request, size_t length,
                   unsigned char *answer, size_t size, bool *ended) {
  jh_net_peers_t *peers = NULL;
  hal_tcp_socket_t socket = NULL;
  hal_net_endpoint_t local = at(loopback, 0);
  size_t got = 0, count = 0;
  *ended = false;
  if (expect(jh_net_peers_create(NULL, &peers) == HAL_OK &&
                 jh_net_peers_listen(peers, &local, role, false, &local.port) ==
                     HAL_OK &&
                 hal_tcp_socket_open_ex(&socket) == HAL_OK &&
                 hal_tcp_socket_connect_ex(socket, &local, WAIT_MS) == HAL_OK &&
                 hal_tcp_socket_send_ex(socket, request, length, &count) ==
                     HAL_OK &&
                 count == length,
             "a server takes a connection")) {
    const uint32_t started = hal_millis();
    while (got < size && !*ended &&
           !hal_millis_deadline_expired(started, WAIT_MS)) {
      (void)jh_net_peers_poll(peers);
      const hal_status_t status =
          hal_tcp_socket_recv_ex(socket, answer + got, size - got, 1, &count);
      if (status == HAL_ETIMEOUT || status == HAL_EAGAIN)
        continue;
      *ended = status != HAL_OK || count == 0;
      got += count;
    }
  }
  hal_tcp_socket_close(socket);
  jh_net_peers_destroy(peers);
  return got;
}

static void echo_case(void) {
  /* More than the buffers of a connection hold. */
  static unsigned char sent[20000], got[sizeof sent];
  bool ended = false;
  for (size_t i = 0; i < sizeof sent; ++i)
    sent[i] = (unsigned char)(i * 7u);
  expect(talk(JH_NET_ECHO, sent, sizeof sent, got, sizeof got, &ended) ==
                 sizeof sent &&
             memcmp(sent, got, sizeof sent) == 0,
         "the echo server returns every byte");
  expect(talk(JH_NET_DROP, "hello", 5, got, 1, &ended) == 0 && ended,
         "a server ends the connection after the first bytes");
}

/* The address a device gives itself (RFC 4291, appendix A), on the interface
 * of the host. */
static void link_local_case(void) {
  static const uint8_t mac[] = {0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE};
  static const uint8_t wanted[] = {0xFE, 0x80, 0,    0,    0,    0,
                                   0,    0,    0x36, 0x56, 0x78, 0xFF,
                                   0xFE, 0x9A, 0xBC, 0xDE};
  static const uint8_t foreign[] = {192, 0, 2, 1};
  hal_net_endpoint_t address = {0};
  expect(jh_net_link_local(mac, loopback, &address) == HAL_OK &&
             address.family == HAL_NET_AF_INET6 &&
             memcmp(address.addr, wanted, sizeof wanted) == 0 &&
             address.addr_len == sizeof wanted && address.scope_id != 0,
         "the link-local address of a device");
  expect(jh_net_link_local(mac, foreign, &address) == HAL_ENOENT,
         "an address of no interface of the host");
}

static void mqtt_case(void) {
  /* CONNECT, SUBSCRIBE with a length of two bytes, PUBLISH with the retain
   * flag, PINGREQ and DISCONNECT in one piece. */
  unsigned char request[256] = {0x10, 14, 0, 4,  'M', 'Q', 'T', 'T',
                                4,    2,  0, 60, 0,   2,   'j', 'h'};
  static const unsigned char tail[] = {0x31, 5,    0, 1,    't', 'h',
                                       'i',  0xC0, 0, 0xE0, 0};
  static const unsigned char wanted[] = {0x20, 2,    0,   0,    0x90, 3,
                                         0x12, 0x34, 0,   0x30, 5,    0,
                                         1,    't',  'h', 'i',  0xD0, 0};
  size_t length = 16;
  const unsigned char subscribe[] = {0x82, 0x82, 0x01, 0x12, 0x34, 0, 125};
  memcpy(request + length, subscribe, sizeof subscribe);
  memset(request + length + sizeof subscribe, 'x', 126);
  length += 3 + 130;
  memcpy(request + length, tail, sizeof tail);
  length += sizeof tail;
  unsigned char got[64];
  bool ended = false;
  const size_t count =
      talk(JH_NET_MQTT, request, length, got, sizeof got, &ended);
  expect(ended && count == sizeof wanted &&
             memcmp(got, wanted, sizeof wanted) == 0,
         "the MQTT broker answers and ends the session");

  /* A length without an end, one that no buffer holds, and a SUBSCRIBE
   * without its identifier. */
  static const unsigned char endless[] = {0x30, 0xFF, 0xFF, 0xFF, 0xFF, 1};
  static const unsigned char large[] = {0x30, 0xFF, 0xFF, 0x03, 0};
  expect(talk(JH_NET_MQTT, endless, sizeof endless, got, 1, &ended) == 0 &&
             ended &&
             talk(JH_NET_MQTT, large, sizeof large, got, 1, &ended) == 0 &&
             ended,
         "the MQTT broker refuses a packet it cannot hold");
  /* Every empty SUBSCRIBE is shorter than its answer. */
  static unsigned char empty[8192], answers[5 * sizeof empty / 2];
  for (size_t i = 0; i < sizeof empty; ++i)
    empty[i] = i % 2 == 0 ? 0x82 : 0;
  expect(talk(JH_NET_MQTT, empty, sizeof empty, answers, sizeof answers,
              &ended) == sizeof answers,
         "answers longer than their packets");
}

static void ntp_case(void) {
  jh_net_peers_t *peers = NULL;
  hal_udp_socket_t socket = NULL;
  const hal_net_endpoint_t any = at(loopback, 0);
  const hal_net_endpoint_t server = at(loopback, free_datagram_port(any));
  unsigned char packet[48] = {0x23, 0, 6};
  hal_net_endpoint_t sender;
  size_t count = 0;
  hal_status_t status = jh_net_peers_create(NULL, &peers);
  memcpy(packet + 40, "ORIGINAL", 8);
  if (expect(status == HAL_OK &&
                 jh_net_peers_datagrams(peers, &server, JH_NET_NTP) == HAL_OK &&
                 hal_udp_socket_open_ex(&socket) == HAL_OK &&
                 hal_udp_socket_bind_ex(socket, &any) == HAL_OK &&
                 hal_udp_socket_sendto_ex(socket, packet, sizeof packet,
                                          &server, &count) == HAL_OK,
             "an NTP request")) {
    const uint32_t started = hal_millis();
    do {
      (void)jh_net_peers_poll(peers);
      status = hal_udp_socket_recvfrom_ex(socket, packet, sizeof packet,
                                          &sender, 1, &count);
    } while (status != HAL_OK &&
             !hal_millis_deadline_expired(started, WAIT_MS));
    const int64_t unix_time =
        (int64_t)jh_load_be32(packet + 40) - INT64_C(2208988800);
    const int64_t drift = unix_time - (int64_t)time(NULL);
    expect(status == HAL_OK && count == 48 && packet[0] == 0x24 &&
               packet[1] == 1 && packet[2] == 6 &&
               memcmp(packet + 24, "ORIGINAL", 8) == 0 && drift >= -2 &&
               drift <= 2,
           "the NTP server gives the time of the host");
  }
  hal_udp_socket_close(socket);
  jh_net_peers_destroy(peers);
}

/* ---- Certificates ------------------------------------------------------ */

/* 2049-06-01 and 2050-06-01: the dates of the certificates need both time
 * formats of X.509. */
#define NOT_BEFORE UINT64_C(2506118400)
#define NOT_AFTER UINT64_C(2537654400)

typedef struct {
  jh_net_peers_t *peers;
  uint64_t now;
} tls_context_t;

static hal_status_t tls_time(void *context, uint64_t *out) {
  *out = ((tls_context_t *)context)->now;
  return HAL_OK;
}

static hal_status_t tls_entropy(void *context, void *buffer, size_t length) {
  (void)context;
  memset(buffer, 0x5A, length); /* The test needs no secret. */
  return HAL_OK;
}

static jb_json_span_t span_of(const jb_vector_t *bytes) {
  return (jb_json_span_t){jb_vector_const_data(bytes), jb_vector_size(bytes)};
}

/* Read what the server sends into page until it ends the session. */
static hal_status_t tls_read(tls_context_t *context, hal_tls_client_t client,
                             char *page, size_t size) {
  const uint32_t started = hal_millis();
  hal_status_t status = HAL_EAGAIN;
  size_t length = 0;
  while ((status == HAL_OK || status == HAL_EAGAIN) && length + 1 < size &&
         !hal_millis_deadline_expired(started, WAIT_MS * 4)) {
    size_t count = 0;
    (void)jh_net_peers_poll(context->peers);
    status = hal_tls_client_read_ex(client, page + length, size - length - 1,
                                    &count);
    length += count;
  }
  page[length] = '\0';
  return status;
}

/* Send request to the TLS server at port as hostname, trusting ca, and read
 * its answer into page. */
static hal_status_t tls_ask(tls_context_t *context, const char *hostname,
                            uint16_t port, const jb_vector_t *ca,
                            const char *request, char *page, size_t size) {
  static hal_tls_trust_anchor_storage_t anchor;
  hal_tls_client_config_t config;
  hal_tls_client_t client = NULL;
  size_t sent = 0;
  hal_status_t status = hal_tls_trust_anchor_from_der_ex(
      jb_vector_const_data(ca), jb_vector_size(ca), &anchor);
  const hal_tls_security_config_t security = {.trust_anchors = &anchor.anchor,
                                              .trust_anchor_count = 1,
                                              .get_time = tls_time,
                                              .get_entropy = tls_entropy,
                                              .callback_context = context};
  page[0] = '\0';
  if (status == HAL_OK)
    status = hal_tls_client_config_init(&config);
  if (status == HAL_OK)
    status = hal_tls_client_create_ex(&config, &client);
  if (status == HAL_OK)
    status = hal_tls_client_configure_server_ex(client, hostname, port);
  if (status == HAL_OK)
    status = hal_tls_client_configure_security_ex(client, &security);
  if (status == HAL_OK)
    status = hal_tls_client_connect_ex(client);
  const uint32_t started = hal_millis();
  while (status == HAL_EAGAIN &&
         !hal_millis_deadline_expired(started, WAIT_MS * 4)) {
    (void)jh_net_peers_poll(context->peers);
    status = hal_tls_client_poll_ex(client);
  }
  if (status == HAL_OK)
    status = hal_tls_client_write_ex(client, request, strlen(request), &sent);
  if (status == HAL_OK && sent == strlen(request))
    status = tls_read(context, client, page, size);
  (void)hal_tls_client_close_ex(client);
  return status;
}

/* One record with more bytes than the buffers of a connection hold. */
static void tls_echo_case(jh_net_peers_t *peers, const jb_vector_t *ca) {
  static char sent[16001], got[sizeof sent];
  tls_context_t context = {peers, NOT_AFTER - 60};
  hal_net_endpoint_t local = at(loopback, 0);
  for (size_t i = 0; i + 1 < sizeof sent; ++i)
    sent[i] = (char)('a' + i % 23);
  if (!expect(jh_net_peers_listen(peers, &local, JH_NET_ECHO, true,
                                  &local.port) == HAL_OK,
              "a TLS echo server"))
    return;
  (void)tls_ask(&context, "localhost", local.port, ca, sent, got, sizeof got);
  expect(strcmp(sent, got) == 0, "the TLS echo server returns a large record");
}

static void tls_case(void) {
  static const struct {
    const char *hostname, *description;
    uint64_t now;
    bool other_ca, valid;
  } cases[] = {
      {"localhost", "a valid certificate", NOT_AFTER - 60, false, true},
      {"localhost", "an expired certificate", NOT_AFTER + 60, false, false},
      {"localhost", "a certificate of the future", NOT_BEFORE - 60, false,
       false},
      {"127.0.0.1", "a certificate for another name", NOT_AFTER - 60, false,
       false},
      {"localhost", "a certificate of another CA", NOT_AFTER - 60, true, false},
  };
  static jh_test_identity_t identity;
  jh_test_certificates_t files;
  jh_net_peers_t *peers = NULL;
  hal_net_endpoint_t local = at(loopback, 0);
  char page[512];
  if (expect(jh_test_certificates_create("localhost", loopback, NOT_BEFORE,
                                         NOT_AFTER, &files) == HAL_OK &&
                 jh_test_identity_load(&identity, span_of(&files.server),
                                       span_of(&files.ca),
                                       span_of(&files.key)) == HAL_OK &&
                 jh_net_peers_create(&identity, &peers) == HAL_OK &&
                 jh_net_peers_listen(peers, &local, JH_NET_HTTP, true,
                                     &local.port) == HAL_OK,
             "a TLS server")) {
    for (size_t i = 0; i < COUNTOF(cases); ++i) {
      tls_context_t context = {peers, cases[i].now};
      const hal_status_t status =
          tls_ask(&context, cases[i].hostname, local.port,
                  cases[i].other_ca ? &files.other_ca : &files.ca,
                  "GET / HTTP/1.1\r\n\r\n", page, sizeof page);
      const char *body = strstr(page, "\r\n\r\n");
      expect(cases[i].valid
                 ? body != NULL && strcmp(body + 4, JH_NET_PAGE_BODY) == 0
                 : status == HAL_EAUTH && page[0] == '\0',
             cases[i].description);
    }
    tls_echo_case(peers, &files.ca);
  }
  jh_net_peers_destroy(peers);
  jh_test_certificates_destroy(&files);
}

/* ---- A board ----------------------------------------------------------- */

enum {
  /* The basic suite: three servers of the host, a port without one, and the
   * HTTP and WebSocket servers of the board. */
  PORT_ECHO,
  PORT_SINK,
  PORT_CLOSE,
  PORT_CLOSED,
  PORT_BOARD_HTTP,
  PORT_BOARD_WS,
  /* The services suite names eight servers of the host. */
  PORTS = 8
};

#define BASIC_CHECKS                                                           \
  "wifi_mode scan auth_failure no_network join dns ping udp_echo udp_timeout " \
  "tcp_echo tcp_refused tcp_peer_close tcp_backpressure concurrent_sockets "   \
  "bsd_tcp_echo bsd_udp_echo teardown_blocked_udp teardown_blocked_tcp "       \
  "teardown_rejoin stale_handle rejoin wifi_off wifi_on reinit_join "          \
  "servers_start"
#define SERVICES_CHECKS                                                        \
  "wifi_mode join tls_anchors tls_no_time wg_no_time ntp_unreachable "         \
  "ntp_fallback libc_time tls_valid tls_repeat tls_wrong_host tls_wrong_ca "   \
  "tls_expired tls_not_yet_valid tls_entropy_failure tls_cancel "              \
  "tls_transport_drop tls_timeout https_client http_client mqtt "              \
  "mqtts_configure mqtts mqtts_reconnect mqtts_wrong_host mqtts_disable "      \
  "mqtt_after_tls wg_split_handshake wg_split_udp wg_split_tcp "               \
  "wg_split_mqtt wg_split_lan wg_split_end wg_end_open_tcp wg_cycles "         \
  "wg_full_handshake wg_full_udp wg_full_tcp wg_full_end "                     \
  "wg_hostname_handshake wg_hostname_udp wg_underlay_loss wg_rejoin "          \
  "wg_recovered_handshake wg_recovered_udp wg_recovered_end tcpip_stack"

/* What a board does wrong. */
typedef struct {
  const char *skip; /* A check it never reports. */
  const char *fail; /* A check it reports as failed. */
  bool reset;       /* It resets before its result. */
  bool silent;      /* It stops before its result. */
  int clock_offset; /* Of its clock, in seconds. */
  bool soak_fails;
  bool keeps_port;  /* A server answers on the port that must refuse. */
  bool no_stop;     /* Its servers go on after STOP. */
  bool hides_error; /* It answers 200 to a request that must fail. */
} fault_t;

typedef struct {
  bool services;
  fault_t fault;
  uint8_t host[4]; /* Of this run only, so parallel runs do not meet. */
  uint16_t tcp[PORTS], udp; /* Free ports, in the order of the ready line. */
  uint16_t console_port, udp6_port, tcp6_port;
  hal_net_endpoint_t address6;
  bool serving;
  hal_udp_socket_t udp6;
  hal_tcp_listener_t listener6;
  hal_tcp_socket_t client6;
  bool in_reset;
  uint32_t now_ms; /* The clock of the session. */
  size_t shown;
  jb_string_t text; /* What the board prints, read up to at. */
  size_t at;
  char commands[96];
} board_t;

static board_t *the_board;
static char upload[64];
static size_t upload_size;

static hal_status_t page_route(const hal_http_request_t *request,
                               hal_http_response_t *response, void *user) {
  (void)request;
  (void)user;
  return hal_http_response_write_str(response, "JH-ESP-HTTP-OK");
}

static hal_status_t echo(const hal_http_request_t *request,
                         hal_http_response_t *response) {
  const hal_status_t status =
      hal_http_response_set_status(response, 201, "Created");
  return status == HAL_OK ? hal_http_response_write(response, request->body,
                                                    request->body_len)
                          : status;
}

static hal_status_t fail_route(const hal_http_request_t *request,
                               hal_http_response_t *response, void *user) {
  (void)request;
  (void)response;
  (void)user;
  return the_board->fault.hides_error ? HAL_OK : HAL_EIO;
}

static bool holds(const void *data, size_t size, const char *text) {
  return jh_verify_search((jb_json_span_t){data, size}, text, NULL);
}

/* /echo and /cmd: the server has no room for a route each. */
static hal_status_t post_route(const hal_http_request_t *request,
                               hal_http_response_t *response, void *user) {
  (void)user;
  if (strcmp(request->path, "/echo") == 0)
    return echo(request, response);
  if (holds(request->body, request->body_len, "\"ping\"}"))
    return hal_http_response_write_str(response, "{\"response\":\"pong\"}");
  return holds(request->body, request->body_len, "}")
             ? hal_http_response_set_status(response, 404, "Not Found")
             : hal_http_response_set_status(response, 400, "Bad Request");
}

static const char *file_body(const char *path, size_t *size) {
  static const char hello[] = "JH-ESP-FILE\n";
  const bool uploaded = strcmp(path, "/www/upload.txt") == 0;
  *size = uploaded ? upload_size : strlen(hello);
  if (uploaded)
    return upload_size != 0 ? upload : NULL;
  return strcmp(path, "/www/hello.txt") == 0 ? hello : NULL;
}

static hal_status_t file_stat(const char *path, hal_http_file_info_t *info,
                              void *user) {
  size_t size = 0;
  (void)user;
  if (file_body(path, &size) == NULL)
    return HAL_ENOENT;
  *info = (hal_http_file_info_t){
      .exists = true, .size = size, .mtime = 1, .content_type = "text/plain"};
  return HAL_OK;
}

static hal_status_t file_read(const char *path, size_t offset, void *buffer,
                              size_t limit, size_t *count, void *user) {
  size_t size = 0;
  const char *body = file_body(path, &size);
  (void)user;
  *count = offset < size ? size - offset : 0;
  if (*count > limit)
    *count = limit;
  memcpy(buffer, body + offset, *count);
  return HAL_OK;
}

static hal_status_t file_write(const char *path, size_t offset,
                               const void *data, size_t size, bool final,
                               void *user) {
  (void)path;
  (void) final;
  (void)user;
  if (offset + size > sizeof upload)
    return HAL_EOVERFLOW;
  memcpy(upload + offset, data, size);
  upload_size = offset + size;
  return HAL_OK;
}

static hal_status_t file_allowed(const hal_http_request_t *request,
                                 hal_http_file_upload_t kind, void *user) {
  const char *token = hal_http_request_get_header(request, "X-JH-Token");
  (void)kind;
  (void)user;
  return token != NULL && strcmp(token, "jh-esp-upload") == 0 ? HAL_OK
                                                              : HAL_EPERM;
}

static void ws_message(hal_websocket_client_t client,
                       hal_websocket_message_type_t type, const uint8_t *data,
                       size_t size, void *user) {
  (void)type;
  (void)user;
  (void)hal_websocket_send_text(client, holds(data, size, "\"ping\"")
                                            ? "{\"response\":\"pong\"}"
                                            : "JH-ESP-WS-OK");
}

static hal_status_t console_line(hal_net_console_client_t client,
                                 const char *line, void *user) {
  (void)user;
  return strcmp(line, "ping") == 0
             ? hal_net_console_write_text_to(client, "JH-ESP-CONSOLE-OK\r\n")
             : HAL_EINVAL;
}

/* A port that is free on every address, which the net console listens on. */
static hal_status_t start_console(uint16_t *port) {
  hal_status_t status = HAL_EBUSY;
  for (size_t i = 0; i < 20 && status == HAL_EBUSY; ++i) {
    *port = (uint16_t)(20000u + hal_micros() % 20000u);
    status = hal_net_console_start(*port, "jh-esp-console");
  }
  return status;
}

/* The echo servers of the IPv6 probes. A host without IPv6 runs them at the
 * IPv4 address of the board. */
static hal_status_t start_ipv6(board_t *board) {
  hal_net_endpoint_t local = {.family = HAL_NET_AF_INET6,
                              .addr = {[15] = 1},
                              .addr_len = HAL_NET_IPV6_ADDR_LEN};
  hal_status_t status = hal_tcp_listener_open_ex(&board->listener6);
  if (status == HAL_OK &&
      hal_tcp_listener_bind_ex(board->listener6, &local) != HAL_OK) {
    local = at(board->host, 0);
    hal_tcp_listener_close(board->listener6);
    status = hal_tcp_listener_open_ex(&board->listener6);
    if (status == HAL_OK)
      status = hal_tcp_listener_bind_ex(board->listener6, &local);
  }
  board->address6 = local;
  if (status == HAL_OK)
    status = hal_tcp_listener_listen_ex(board->listener6, 1);
  if (status == HAL_OK)
    status = hal_tcp_listener_port_ex(board->listener6, &board->tcp6_port);
  if (status == HAL_OK)
    status = hal_udp_socket_open_ex(&board->udp6);
  board->udp6_port = free_datagram_port(local);
  local.port = board->udp6_port;
  return status == HAL_OK ? hal_udp_socket_bind_ex(board->udp6, &local)
                          : status;
}

static bool start_board(board_t *board) {
  const hal_net_endpoint_t http = at(board->host, board->tcp[PORT_BOARD_HTTP]);
  const hal_net_endpoint_t ws = at(board->host, board->tcp[PORT_BOARD_WS]);
  const hal_http_files_config_t files = {.url_prefix = "/fs",
                                         .fs_root = "/www",
                                         .enable_upload = true,
                                         .stat = file_stat,
                                         .read = file_read,
                                         .write = file_write,
                                         .authorize_upload = file_allowed};
  const hal_websocket_callbacks_t callbacks = {.on_message = ws_message};
  upload_size = 0;
  board->serving = true;
  return hal_http_server_route(HAL_HTTP_METHOD_GET, "/jh-net", page_route,
                               NULL) == HAL_OK &&
         hal_http_server_route(HAL_HTTP_METHOD_HEAD, "/jh-net", page_route,
                               NULL) == HAL_OK &&
         hal_http_server_route(HAL_HTTP_METHOD_GET, "/fail", fail_route,
                               NULL) == HAL_OK &&
         hal_http_files_mount(&files) == HAL_OK &&
         hal_http_server_route_prefix(HAL_HTTP_METHOD_POST, "/", post_route,
                                      NULL) == HAL_OK &&
         hal_http_server_start_ex(&http) == HAL_OK &&
         hal_websocket_server_set_callbacks(&callbacks, NULL) == HAL_OK &&
         hal_websocket_server_start_ex(&ws, "/ws") == HAL_OK &&
         hal_net_console_set_callbacks(NULL, console_line, NULL) == HAL_OK &&
         start_console(&board->console_port) == HAL_OK &&
         start_ipv6(board) == HAL_OK;
}

static void stop_board(board_t *board) {
  hal_tcp_socket_close(board->client6);
  hal_tcp_listener_close(board->listener6);
  hal_udp_socket_close(board->udp6);
  board->client6 = NULL;
  board->listener6 = NULL;
  board->udp6 = NULL;
  hal_net_console_stop();
  hal_websocket_server_stop();
  hal_http_server_stop();
  hal_http_server_clear_routes();
  hal_http_files_clear();
  board->serving = false;
}

static void poll_ipv6(board_t *board) {
  unsigned char data[64];
  hal_net_endpoint_t sender;
  size_t count = 0, sent = 0;
  if (hal_udp_socket_recvfrom_ex(board->udp6, data, sizeof data, &sender, 0,
                                 &count) == HAL_OK)
    (void)hal_udp_socket_sendto_ex(board->udp6, data, count, &sender, &sent);
  if (board->client6 == NULL)
    (void)hal_tcp_listener_accept_ex(board->listener6, NULL, 0,
                                     &board->client6);
  if (board->client6 != NULL &&
      hal_tcp_socket_recv_ex(board->client6, data, sizeof data, 0, &count) ==
          HAL_OK)
    (void)hal_tcp_socket_send_ex(board->client6, data, count, &sent);
}

static void poll_board(void *context) {
  board_t *board = context;
  if (!board->serving)
    return;
  hal_http_server_poll();
  hal_websocket_server_poll();
  hal_net_console_poll();
  poll_ipv6(board);
}

/* ---- What the board prints --------------------------------------------- */

static void print(board_t *board, const char *text) {
  expect(jh_append(&board->text, text) == HAL_OK, "text of the board");
}

static bool is(const char *name, const char *wanted) {
  return wanted != NULL && strcmp(name, wanted) == 0;
}

static void print_check(board_t *board, const char *name) {
  char line[160], extra[48] = "";
  if (is(name, board->fault.skip))
    return;
  if (is(name, "ntp_fallback"))
    (void)snprintf(extra, sizeof extra, " unix=%lld",
                   (long long)time(NULL) + board->fault.clock_offset);
  const bool passed = !is(name, board->fault.fail);
  (void)snprintf(line, sizeof line,
                 "JH_ESP32_NET check=%s pass=%d status=%s%s\r\n", name, passed,
                 passed ? "HAL_OK" : "HAL_EIO", extra);
  print(board, line);
}

/* names has a space between two names. */
static void print_checks(board_t *board, const char *names) {
  while (*names != '\0') {
    char name[32];
    const size_t length = strcspn(names, " ");
    (void)snprintf(name, sizeof name, "%.*s", (int)length, names);
    print_check(board, name);
    names += length;
    names += strspn(names, " ");
  }
}

static void print_ready(board_t *board) {
  char line[320];
  const uint8_t *ip = board->host;
  const uint16_t *tcp = board->tcp;
  if (board->services)
    (void)snprintf(
        line, sizeof line,
        "JH_ESP32_NET ready=1 host=%u.%u.%u.%u suite=services tls=%u "
        "tls_drop=%u tls_silent=%u http=%u lan_tcp_echo=%u mqtt=%u mqtts=%u "
        "wg_peer=%u.%u.%u.%u wg_udp_echo=%u wg_tcp_echo=%u\r\n",
        ip[0], ip[1], ip[2], ip[3], tcp[0], tcp[1], tcp[2], tcp[3], tcp[4],
        tcp[5], tcp[6], ip[0], ip[1], ip[2], ip[3] + 1, board->udp, tcp[7]);
  else
    (void)snprintf(line, sizeof line,
                   "JH_ESP32_NET ready=1 host=%u.%u.%u.%u suite=basic "
                   "udp_echo=%u tcp_echo=%u tcp_sink=%u tcp_close=%u "
                   "tcp_closed=%u\r\n",
                   ip[0], ip[1], ip[2], ip[3], board->udp, tcp[PORT_ECHO],
                   tcp[PORT_SINK], tcp[PORT_CLOSE], tcp[PORT_CLOSED]);
  print(board, line);
}

static void print_servers(board_t *board, int phase) {
  char line[200];
  const uint8_t *ip = board->host;
  expect(start_board(board), "the servers of the board start");
  (void)snprintf(line, sizeof line,
                 "JH_ESP32_NET check=serve phase=%d ip=%u.%u.%u.%u "
                 "mac=02:00:00:00:00:01 http=%u ws=%u console=%u ipv6_udp=%u "
                 "ipv6_tcp=%u\r\n",
                 phase, ip[0], ip[1], ip[2], ip[3], board->tcp[PORT_BOARD_HTTP],
                 board->tcp[PORT_BOARD_WS], board->console_port,
                 board->udp6_port, board->tcp6_port);
  print(board, line);
}

static void print_result(board_t *board) {
  const fault_t *fault = &board->fault;
  if (fault->reset)
    print(board, "rst:0xc (RTC_SW_CPU_RST),boot:0x8\r\n");
  else if (!fault->silent)
    print(board, fault->fail != NULL
                     ? "JH_ESP32_NET check=result pass=0 passed=28 failed=1\r\n"
                     : "JH_ESP32_NET check=result pass=1 passed=29 "
                       "failed=0\r\n");
}

static void take_go(board_t *board) {
  if (board->services) {
    print_checks(board, SERVICES_CHECKS);
    print_result(board);
    return;
  }
  print_checks(board, BASIC_CHECKS);
  print_servers(board, 1);
}

static hal_status_t board_write(void *context, const void *data, size_t size,
                                uint32_t timeout_ms, size_t *count) {
  board_t *board = context;
  const jb_json_span_t command = {data, size};
  const size_t used = strlen(board->commands);
  (void)timeout_ms;
  *count = size;
  if (used + size < sizeof board->commands)
    memcpy(board->commands + used, data, size);
  if (jh_span_equal(command, jh_span("GO\r\n")))
    take_go(board);
  else if (jh_span_equal(command, jh_span("RESTART\r\n"))) {
    print_checks(board, "servers_probe servers_restart");
    stop_board(board);
    print_servers(board, 2);
  } else if (jh_span_equal(command, jh_span("STOP\r\n"))) {
    print_checks(board, "servers_reprobe");
    if (!board->fault.no_stop)
      stop_board(board);
    print(board, "JH_ESP32_NET check=stopped\r\n");
  } else if (jh_span_equal(command, jh_span("DONE\r\n"))) {
    print_checks(board, "servers_stop");
    print_result(board);
  } else if (jh_span_equal(command, jh_span("SOAK 5\r\n")))
    print(board, board->fault.soak_fails
                     ? "JH_ESP32_NET soak t=60 ok=9 errors=9\r\n"
                       "JH_ESP32_NET check=soak pass=0 errors=9\r\n"
                     : "JH_ESP32_NET check=soak pass=1 errors=0\r\n");
  return HAL_OK;
}

static hal_status_t board_read(void *context, void *data, size_t size,
                               uint32_t timeout_ms, size_t *count) {
  board_t *board = context;
  const size_t left = jb_string_size(&board->text) - board->at;
  poll_board(board);
  *count = left < size ? left : size;
  if (*count == 0) {
    board->now_ms += timeout_ms;
    return HAL_ETIMEOUT;
  }
  memcpy(data, jb_string_data(&board->text) + board->at, *count);
  board->at += *count;
  return HAL_OK;
}

static uint32_t board_clock(void *context) {
  return ((board_t *)context)->now_ms;
}

static void board_sleep(void *context, uint32_t ms) {
  ((board_t *)context)->now_ms += ms;
}

/* The board finished its suite before the port opened and is silent until
 * DTR low with RTS high resets it. */
static hal_status_t board_lines(void *context, bool dtr, bool rts) {
  board_t *board = context;
  const bool reset = !dtr && rts;
  if (board->in_reset && !reset) {
    print(board, "rst:0x15 (USB_UART_CHIP_RESET),boot:0x8\r\n"
                 "JH_ESP32_NET ready=1 ho\r\n");
    print_ready(board);
  }
  board->in_reset = reset;
  return HAL_OK;
}

/* ---- The verifier ------------------------------------------------------ */

static void locate_board(void *context, const uint8_t mac[6],
                         jh_net_device_t *device) {
  static const uint8_t wanted[] = {2, 0, 0, 0, 0, 1};
  const board_t *board = context;
  if (expect(memcmp(mac, wanted, sizeof wanted) == 0, "the MAC of the board"))
    device->udp6 = device->tcp6 = board->address6;
}

static void show(const char *text) {
  the_board->shown += strstr(text, "JH_ESP32_NET ") != NULL;
}

static hal_status_t run_board(board_t *board,
                              const jh_verify_network_options_t *network,
                              jh_verify_result_t *result) {
  const jh_verify_io_t io = {.read = board_read,
                             .write = board_write,
                             .set_lines = board_lines,
                             .clock_ms = board_clock,
                             .sleep_ms = board_sleep,
                             .context = board};
  const jh_verify_options_t options = {
      .port = "COM7", .timeout_ms = 500, .prompt = show, .network = network};
  jh_verify_session_t session;
  jh_verify_attach(&session, &io);
  the_board = board;
  return jh_verify_find("esp32s3_network")->run(&session, &options, result);
}

typedef struct {
  const char *description;
  bool services;
  fault_t fault;
  uint32_t soak_s;
  hal_status_t status;
  const char *message; /* Empty for a pass. */
  const char *commands;
} case_t;

/* A host address in 127.0.0.0/8 for this run of the numbered part. */
static void choose_host(uint8_t host[4], uint8_t part) {
  struct timespec now;
  (void)timespec_get(&now, TIME_UTC);
  host[0] = 127;
  host[1] = (uint8_t)(1u + (uint32_t)now.tv_nsec / 1000u % 250u);
  host[2] = (uint8_t)(1u + (uint32_t)now.tv_nsec / 250000u % 250u);
  host[3] = part;
}

static void board_case(const case_t *wanted, const uint8_t host[4],
                       jh_verify_network_options_t network) {
  board_t board = {.services = wanted->services, .fault = wanted->fault};
  jh_verify_result_t result;
  hal_tcp_listener_t keeper = NULL;
  memcpy(board.host, host, sizeof board.host);
  network.locate = locate_board;
  network.poll = poll_board;
  network.context = &board;
  network.soak_s = wanted->soak_s;
  /* The UDP server of the services suite is at the WireGuard address. */
  hal_net_endpoint_t datagrams = at(host, 0);
  datagrams.addr[3] = (uint8_t)(host[3] + (wanted->services ? 1 : 0));
  board.udp = free_datagram_port(datagrams);
  if (!expect(jb_string_init(&board.text, jb_heap_allocator()) == HAL_OK &&
                  jh_verify_result_init(&result) == HAL_OK &&
                  free_ports(board.tcp, COUNTOF(board.tcp)) && board.udp != 0,
              wanted->description))
    return;
  if (board.fault.keeps_port) {
    const hal_net_endpoint_t closed = at(host, board.tcp[PORT_CLOSED]);
    expect(hal_tcp_listener_open_ex(&keeper) == HAL_OK &&
               hal_tcp_listener_bind_ex(keeper, &closed) == HAL_OK &&
               hal_tcp_listener_listen_ex(keeper, 1) == HAL_OK,
           "a server on the refusing port");
  }
  /* The end of a line that the board printed before the port opened. */
  print(&board, "st=basic\r\n");
  const hal_status_t status = run_board(&board, &network, &result);
  const char *message = jb_string_data(&result.message);
  expect(status == wanted->status &&
             (status != HAL_OK || (result.outcome == JH_VERIFY_PASS) ==
                                      (wanted->message[0] == '\0')),
         wanted->description);
  if (wanted->message[0] == '\0' || strstr(message, wanted->message) == NULL)
    expect_text(message, wanted->message, wanted->description);
  expect_text(board.commands, wanted->commands, wanted->description);
  expect(board.shown != 0, "the lines of the board are shown");
  if (board.serving)
    stop_board(&board);
  hal_tcp_listener_close(keeper);
  jh_verify_result_destroy(&result);
  jb_string_destroy(&board.text);
}

#define BASIC_COMMANDS "GO\r\nRESTART\r\nSTOP\r\nDONE\r\n"

/* A board whose servers do what they must, and one that does two things
 * wrong. Each run waits about 10 s for the board to drop idle clients. */
static void basic_case(bool passing) {
  static const case_t good = {"a board that passes the basic suite",
                              false,
                              {0},
                              0,
                              HAL_OK,
                              "",
                              BASIC_COMMANDS};
  static const case_t bad = {
      "a board that hides an error and does not stop",
      false,
      {.no_stop = true, .hides_error = true},
      0,
      HAL_OK,
      "failed probes of the host: http_500 (HAL_EPROTO), stop_closes_clients "
      "(HAL_ETIMEOUT), stop_refuses_clients (HAL_EPROTO)",
      BASIC_COMMANDS};
  uint8_t host[4];
  choose_host(host, passing ? 1 : 2);
  board_case(passing ? &good : &bad, host, (jh_verify_network_options_t){0});
}

static void services_cases(void) {
  static const case_t cases[] = {
      {"a board that passes the services", true, {0}, 0, HAL_OK, "", "GO\r\n"},
      {"a soak run", true, {0}, 5, HAL_OK, "", "GO\r\nSOAK 5\r\n"},
      {"a failed soak run",
       true,
       {.soak_fails = true},
       5,
       HAL_OK,
       "JH_ESP32_NET check=soak pass=0 errors=9",
       "GO\r\nSOAK 5\r\n"},
      {"a failed and a missing check",
       true,
       {.fail = "mqtts", .skip = "wg_cycles"},
       0,
       HAL_OK,
       "JH_ESP32_NET check=mqtts pass=0 status=HAL_EIO; the board reports a "
       "failure; missing checks: wg_cycles",
       "GO\r\n"},
      {"a board with another time",
       true,
       {.clock_offset = -60},
       0,
       HAL_OK,
       "the board did not take the time of the host",
       "GO\r\n"},
      {"a reset during the suite",
       true,
       {.reset = true},
       0,
       HAL_OK,
       "the board reset during the suite: rst:0xc (RTC_SW_CPU_RST),boot:0x8",
       "GO\r\n"},
      {"a board that stops reporting",
       true,
       {.silent = true, .fail = "join"},
       0,
       HAL_ETIMEOUT,
       "JH_ESP32_NET check=join pass=0 status=HAL_EIO; the suite did not end "
       "in time",
       "GO\r\n"},
      {"an answer on the refusing port",
       false,
       {.keeps_port = true},
       0,
       HAL_EBUSY,
       " must refuse connections: HAL_EBUSY",
       ""},
  };
  uint8_t host[4];
  char name[JH_VERIFY_NETWORK_NAME_SIZE];
  jh_test_certificates_t files;
  choose_host(host, 3);
  jh_verify_network_name(host, name);
  const uint64_t now = (uint64_t)time(NULL);
  if (expect(jh_test_certificates_create(name, host, now, now + 3600, &files) ==
                 HAL_OK,
             "certificates")) {
    const jh_verify_network_options_t network = {.server =
                                                     span_of(&files.server),
                                                 .key = span_of(&files.key),
                                                 .ca = span_of(&files.ca)};
    static const case_t unprepared = {
        "a host without certificates",
        true,
        {0},
        0,
        HAL_ESTATE,
        "there is no certificate for the TLS servers; run jh fixture prepare",
        ""};
    static const case_t moved = {
        "certificates of another host",
        true,
        {0},
        0,
        HAL_ESTATE,
        "the certificate of the TLS servers is for another address; run jh "
        "fixture prepare",
        ""};
    for (size_t i = 0; i < COUNTOF(cases); ++i)
      board_case(&cases[i], host, network);
    board_case(&unprepared, host, (jh_verify_network_options_t){0});
    host[3] = 9;
    board_case(&moved, host, network);
  }
  jh_test_certificates_destroy(&files);
}

int main(int argc, char **argv) {
  const char *part = argc == 2 ? argv[1] : "";
  if (strcmp(part, "peers") == 0) {
    echo_case();
    link_local_case();
    mqtt_case();
    ntp_case();
    tls_case();
  } else if (strcmp(part, "services") == 0)
    services_cases();
  else
    basic_case(expect(strcmp(part, "pass") == 0 || strcmp(part, "fail") == 0,
                      "usage: test peers|services|pass|fail") &&
               strcmp(part, "pass") == 0);
  return expect_exit_status();
}
