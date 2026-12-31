#include "hal/impl/.mock/hal_mock.h"
#include "hal/network/websocket/hal_websocket.h"
#include "support/network_test_helpers.h"
#include "utils/unity.h"

#include <stdio.h>
#include <string.h>

static hal_websocket_client_t s_connected[HAL_WEBSOCKET_MAX_CLIENTS];
static size_t s_connected_count;
static hal_websocket_client_t s_last_message_client;
static hal_websocket_message_type_t s_last_message_type;
static uint8_t s_last_message[HAL_WEBSOCKET_MAX_PAYLOAD_SIZE];
static size_t s_last_message_len;
static hal_websocket_client_t s_last_disconnect_client;
static uint16_t s_last_disconnect_code;
static bool s_close_from_message;
static bool s_stop_from_message;

void setUp(void) {
  hal_mock_serial_reset();
  hal_mock_tcp_reset();
  hal_mock_set_millis(0u);
  hal_websocket_server_stop();
  hal_websocket_server_set_callbacks(NULL, NULL);
  memset(s_connected, 0xff, sizeof(s_connected));
  s_connected_count = 0u;
  s_last_message_client = HAL_WEBSOCKET_INVALID_CLIENT;
  s_last_message_type = HAL_WEBSOCKET_MESSAGE_TEXT;
  memset(s_last_message, 0, sizeof(s_last_message));
  s_last_message_len = 0u;
  s_last_disconnect_client = HAL_WEBSOCKET_INVALID_CLIENT;
  s_last_disconnect_code = 0u;
  s_close_from_message = false;
  s_stop_from_message = false;
}

void tearDown(void) {
  hal_websocket_server_stop();
  hal_websocket_server_set_callbacks(NULL, NULL);
}

static void on_connect(hal_websocket_client_t client, void *user) {
  (void)user;
  if (s_connected_count < HAL_WEBSOCKET_MAX_CLIENTS) {
    s_connected[s_connected_count++] = client;
  }
}

static void on_message(hal_websocket_client_t client,
                       hal_websocket_message_type_t type, const uint8_t *data,
                       size_t len, void *user) {
  (void)user;
  s_last_message_client = client;
  s_last_message_type = type;
  s_last_message_len = len;
  if (len > sizeof(s_last_message)) {
    len = sizeof(s_last_message);
  }
  if (len > 0u) {
    memcpy(s_last_message, data, len);
  }
  if (s_close_from_message) {
    TEST_ASSERT_EQUAL_INT(HAL_OK, hal_websocket_close(client, 1000u));
  }
  if (s_stop_from_message) {
    hal_websocket_server_stop();
  }
}

static void on_disconnect(hal_websocket_client_t client, uint16_t close_code,
                          void *user) {
  (void)user;
  s_last_disconnect_client = client;
  s_last_disconnect_code = close_code;
}

static void install_callbacks(void) {
  hal_websocket_callbacks_t callbacks = {};
  callbacks.on_connect = on_connect;
  callbacks.on_message = on_message;
  callbacks.on_disconnect = on_disconnect;
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        hal_websocket_server_set_callbacks(&callbacks, NULL));
}

static hal_tcp_socket_t connect_client(uint16_t port, const char *path) {
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_websocket_server_start(port, path));
  hal_tcp_listener_t listener = hal_mock_tcp_listener_find_by_port(port);
  TEST_ASSERT_NOT_NULL(listener);

  hal_net_endpoint_t remote = make_endpoint(192u, 168u, 1u, 60u, 52000u);
  TEST_ASSERT_TRUE(hal_mock_tcp_listener_inject_client(listener, &remote));
  hal_websocket_server_poll();

  hal_tcp_socket_t socket = hal_mock_tcp_get_last_accepted_socket();
  TEST_ASSERT_NOT_NULL(socket);
  return socket;
}

static void send_handshake(hal_tcp_socket_t socket, const char *path,
                           const char *key) {
  char request[256];
  int written = snprintf(request, sizeof(request),
                         "GET %s HTTP/1.1\r\n"
                         "Host: unit\r\n"
                         "Upgrade: websocket\r\n"
                         "Connection: Upgrade\r\n"
                         "Sec-WebSocket-Key: %s\r\n"
                         "Sec-WebSocket-Version: 13\r\n\r\n",
                         path, key);
  TEST_ASSERT_GREATER_THAN(0, written);
  TEST_ASSERT_LESS_THAN((int)sizeof(request), written);

  hal_mock_tcp_inject_rx(socket, (const uint8_t *)request,
                         (uint16_t)strlen(request));
  hal_websocket_server_poll();
}

static hal_tcp_socket_t accept_client(uint16_t port, const char *path,
                                      const char *key) {
  hal_tcp_socket_t socket = connect_client(port, path);
  send_handshake(socket, path, key);
  return socket;
}

static size_t make_masked_frame(uint8_t opcode, const uint8_t *payload,
                                size_t len, uint8_t *out, size_t out_size) {
  const uint8_t mask[4] = {0x12u, 0x34u, 0x56u, 0x78u};
  TEST_ASSERT_LESS_OR_EQUAL_UINT(HAL_WEBSOCKET_MAX_PAYLOAD_SIZE, len);
  const size_t header_len = len <= 125u ? 2u : 4u;
  TEST_ASSERT_GREATER_OR_EQUAL_UINT(len + header_len + 4u, out_size);
  out[0] = (uint8_t)(0x80u | opcode);
  size_t pos = 2u;
  if (len <= 125u) {
    out[1] = (uint8_t)(0x80u | len);
  } else {
    out[1] = 0xfeu;
    out[pos++] = (uint8_t)(len >> 8u);
    out[pos++] = (uint8_t)len;
  }
  memcpy(out + pos, mask, sizeof(mask));
  pos += sizeof(mask);
  for (size_t i = 0u; i < len; ++i) {
    out[pos + i] = (uint8_t)(payload[i] ^ mask[i & 3u]);
  }
  return len + pos;
}

static void assert_tx_contains(hal_tcp_socket_t socket, const char *needle) {
  char text[512];
  uint16_t len = hal_mock_tcp_get_last_tx_len(socket);
  TEST_ASSERT_LESS_THAN(sizeof(text), len);
  memcpy(text, hal_mock_tcp_get_last_tx_payload(socket), len);
  text[len] = '\0';
  TEST_ASSERT_NOT_NULL(strstr(text, needle));
}

void test_handshake_accepts_upgrade_and_calls_connect(void) {
  install_callbacks();
  hal_tcp_socket_t socket =
      accept_client(8090u, "/ws", "dGhlIHNhbXBsZSBub25jZQ==");

  TEST_ASSERT_EQUAL_UINT(1u, s_connected_count);
  TEST_ASSERT_TRUE(hal_websocket_client_is_connected(s_connected[0]));
  TEST_ASSERT_EQUAL_UINT(1u, hal_websocket_client_count());
  assert_tx_contains(socket, "HTTP/1.1 101 Switching Protocols\r\n");
  assert_tx_contains(socket, "Sec-WebSocket-Accept: "
                             "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n");
}

void test_text_frame_is_unmasked_and_delivered(void) {
  install_callbacks();
  hal_tcp_socket_t socket =
      accept_client(8091u, "/ws", "dGhlIHNhbXBsZSBub25jZQ==");
  uint8_t frame[32];
  const uint8_t payload[] = {'h', 'e', 'l', 'l', 'o'};
  size_t frame_len =
      make_masked_frame(0x1u, payload, sizeof(payload), frame, sizeof(frame));

  hal_mock_tcp_inject_rx(socket, frame, (uint16_t)frame_len);
  hal_websocket_server_poll();

  TEST_ASSERT_EQUAL_UINT(s_connected[0], s_last_message_client);
  TEST_ASSERT_EQUAL_INT(HAL_WEBSOCKET_MESSAGE_TEXT, s_last_message_type);
  TEST_ASSERT_EQUAL_UINT(sizeof(payload), s_last_message_len);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(payload, s_last_message, sizeof(payload));
}

void test_broadcast_text_sends_frame_to_all_open_clients(void) {
  install_callbacks();
  hal_tcp_socket_t first =
      accept_client(8092u, "/events", "dGhlIHNhbXBsZSBub25jZQ==");
  hal_tcp_socket_t second =
      accept_client(8092u, "/events", "bW9jay1rZXktMTIzNDU2Nzg5MA==");

  TEST_ASSERT_EQUAL_UINT(2u, s_connected_count);
  size_t sent_count = 0u;
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        hal_websocket_broadcast_text("tick", &sent_count));
  TEST_ASSERT_EQUAL_UINT(2u, sent_count);

  const uint8_t expected[] = {0x81u, 0x04u, 't', 'i', 'c', 'k'};
  TEST_ASSERT_EQUAL_UINT(sizeof(expected), hal_mock_tcp_get_last_tx_len(first));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(
      expected, hal_mock_tcp_get_last_tx_payload(first), sizeof(expected));
  TEST_ASSERT_EQUAL_UINT(sizeof(expected),
                         hal_mock_tcp_get_last_tx_len(second));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(
      expected, hal_mock_tcp_get_last_tx_payload(second), sizeof(expected));
}

void test_ping_gets_pong_with_same_payload(void) {
  hal_tcp_socket_t socket =
      accept_client(8093u, "/ws", "dGhlIHNhbXBsZSBub25jZQ==");
  uint8_t frame[32];
  const uint8_t payload[] = {'o', 'k'};
  size_t frame_len =
      make_masked_frame(0x9u, payload, sizeof(payload), frame, sizeof(frame));

  hal_mock_tcp_inject_rx(socket, frame, (uint16_t)frame_len);
  hal_websocket_server_poll();

  const uint8_t expected[] = {0x8au, 0x02u, 'o', 'k'};
  TEST_ASSERT_EQUAL_UINT(sizeof(expected),
                         hal_mock_tcp_get_last_tx_len(socket));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(
      expected, hal_mock_tcp_get_last_tx_payload(socket), sizeof(expected));
}

void test_close_frame_disconnects_and_reports_code(void) {
  install_callbacks();
  hal_tcp_socket_t socket =
      accept_client(8094u, "/ws", "dGhlIHNhbXBsZSBub25jZQ==");
  uint8_t frame[32];
  const uint8_t payload[] = {0x03u, 0xe8u};
  size_t frame_len =
      make_masked_frame(0x8u, payload, sizeof(payload), frame, sizeof(frame));

  hal_mock_tcp_inject_rx(socket, frame, (uint16_t)frame_len);
  hal_websocket_server_poll();

  TEST_ASSERT_EQUAL_UINT(s_connected[0], s_last_disconnect_client);
  TEST_ASSERT_EQUAL_UINT16(1000u, s_last_disconnect_code);
  TEST_ASSERT_FALSE(hal_websocket_client_is_connected(s_connected[0]));
  TEST_ASSERT_EQUAL_UINT(0u, hal_websocket_client_count());
}

void test_invalid_handshake_returns_bad_request(void) {
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_websocket_server_start(8095u, "/ws"));
  hal_tcp_listener_t listener = hal_mock_tcp_listener_find_by_port(8095u);
  TEST_ASSERT_NOT_NULL(listener);

  hal_net_endpoint_t remote = make_endpoint(192u, 168u, 1u, 61u, 52001u);
  TEST_ASSERT_TRUE(hal_mock_tcp_listener_inject_client(listener, &remote));
  hal_websocket_server_poll();

  hal_tcp_socket_t socket = hal_mock_tcp_get_last_accepted_socket();
  TEST_ASSERT_NOT_NULL(socket);
  const char request[] = "GET /ws HTTP/1.1\r\nHost: unit\r\n\r\n";
  hal_mock_tcp_inject_rx(socket, (const uint8_t *)request,
                         (uint16_t)strlen(request));
  hal_websocket_server_poll();

  assert_tx_contains(socket, "HTTP/1.1 400 Bad Request\r\n");
}

void test_api_rejects_invalid_configuration(void) {
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_websocket_server_start(0u, "/ws"));
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_websocket_server_start(8096u, NULL));
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_websocket_server_start(8096u, "ws"));
  TEST_ASSERT_EQUAL_INT(
      HAL_ENOENT, hal_websocket_send_text(HAL_WEBSOCKET_INVALID_CLIENT, "x"));
  size_t sent_count = 123u;
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL,
                        hal_websocket_broadcast_text(NULL, &sent_count));
  TEST_ASSERT_EQUAL_UINT(0u, sent_count);

  char overlong[HAL_WEBSOCKET_PATH_MAX + 1u];
  memset(overlong, 'a', sizeof(overlong));
  overlong[0] = '/';
  overlong[sizeof(overlong) - 1u] = '\0';
  TEST_ASSERT_EQUAL_INT(HAL_EOVERFLOW,
                        hal_websocket_server_start(8096u, overlong));
}

void test_message_callback_may_close_client_without_corrupting_frame_state(
    void) {
  install_callbacks();
  hal_tcp_socket_t socket =
      accept_client(8097u, "/ws", "dGhlIHNhbXBsZSBub25jZQ==");
  s_close_from_message = true;
  uint8_t frame[32];
  const uint8_t payload[] = {'b', 'y', 'e'};
  size_t frame_len =
      make_masked_frame(0x1u, payload, sizeof(payload), frame, sizeof(frame));

  hal_mock_tcp_inject_rx(socket, frame, (uint16_t)frame_len);
  hal_websocket_server_poll();

  TEST_ASSERT_EQUAL_UINT(sizeof(payload), s_last_message_len);
  TEST_ASSERT_EQUAL_UINT(0u, hal_websocket_client_count());
  TEST_ASSERT_EQUAL_UINT16(1000u, s_last_disconnect_code);
}

void test_message_callback_may_stop_server_without_corrupting_frame_state(
    void) {
  install_callbacks();
  hal_tcp_socket_t socket =
      accept_client(8098u, "/ws", "dGhlIHNhbXBsZSBub25jZQ==");
  s_stop_from_message = true;
  uint8_t frame[32];
  const uint8_t payload[] = {'s', 't', 'o', 'p'};
  size_t frame_len =
      make_masked_frame(0x1u, payload, sizeof(payload), frame, sizeof(frame));

  hal_mock_tcp_inject_rx(socket, frame, (uint16_t)frame_len);
  hal_websocket_server_poll();

  TEST_ASSERT_FALSE(hal_websocket_server_is_running());
  TEST_ASSERT_EQUAL_UINT(0u, hal_websocket_client_count());
}

void test_maximum_payload_fits_frame_buffer_and_is_delivered(void) {
  install_callbacks();
  hal_tcp_socket_t socket =
      accept_client(8099u, "/ws", "dGhlIHNhbXBsZSBub25jZQ==");
  uint8_t payload[HAL_WEBSOCKET_MAX_PAYLOAD_SIZE];
  uint8_t frame[HAL_WEBSOCKET_FRAME_BUFFER_SIZE];
  for (size_t i = 0u; i < sizeof(payload); ++i) {
    payload[i] = (uint8_t)i;
  }
  size_t frame_len =
      make_masked_frame(0x2u, payload, sizeof(payload), frame, sizeof(frame));
  TEST_ASSERT_EQUAL_UINT(sizeof(frame), frame_len);

  hal_mock_tcp_inject_rx(socket, frame, (uint16_t)frame_len);
  hal_websocket_server_poll();

  TEST_ASSERT_EQUAL_UINT(sizeof(payload), s_last_message_len);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(payload, s_last_message, sizeof(payload));
  TEST_ASSERT_TRUE(hal_websocket_client_is_connected(s_connected[0]));
}

void test_server_owns_path_after_start(void) {
  char path[] = "/owned";
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_websocket_server_start(8100u, path));
  path[1] = 'x';
  install_callbacks();

  (void)accept_client(8100u, "/owned", "dGhlIHNhbXBsZSBub25jZQ==");
  TEST_ASSERT_EQUAL_UINT(1u, s_connected_count);
}

void test_incomplete_handshakes_time_out_and_release_slots(void) {
  install_callbacks();
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_websocket_server_start(8101u, "/ws"));
  hal_tcp_listener_t listener = hal_mock_tcp_listener_find_by_port(8101u);
  TEST_ASSERT_NOT_NULL(listener);
  hal_net_endpoint_t remote = make_endpoint(192u, 168u, 1u, 62u, 52002u);
  for (size_t i = 0u; i < HAL_WEBSOCKET_MAX_CLIENTS; ++i) {
    TEST_ASSERT_TRUE(hal_mock_tcp_listener_inject_client(listener, &remote));
    hal_websocket_server_poll();
    hal_tcp_socket_t socket = hal_mock_tcp_get_last_accepted_socket();
    const uint8_t partial_handshake = 'G';
    hal_mock_tcp_inject_rx(socket, &partial_handshake, 1u);
    hal_websocket_server_poll();
  }
  hal_mock_advance_millis(HAL_WEBSOCKET_HANDSHAKE_IDLE_TIMEOUT_MS);
  hal_websocket_server_poll();

  TEST_ASSERT_TRUE(hal_mock_tcp_listener_inject_client(listener, &remote));
  hal_websocket_server_poll();
  hal_tcp_socket_t slow_socket = hal_mock_tcp_get_last_accepted_socket();
  for (size_t i = 0u; i < 3u; ++i) {
    hal_mock_advance_millis(HAL_WEBSOCKET_HANDSHAKE_IDLE_TIMEOUT_MS - 1u);
    const uint8_t next_byte = (uint8_t)('G' + i);
    hal_mock_tcp_inject_rx(slow_socket, &next_byte, 1u);
    hal_websocket_server_poll();
  }
  hal_mock_advance_millis(
      HAL_WEBSOCKET_HANDSHAKE_TIMEOUT_MS -
      (3u * (HAL_WEBSOCKET_HANDSHAKE_IDLE_TIMEOUT_MS - 1u)));
  hal_websocket_server_poll();

  (void)accept_client(8101u, "/ws", "dGhlIHNhbXBsZSBub25jZQ==");
  TEST_ASSERT_EQUAL_UINT(1u, s_connected_count);
}

static void check_handshake_or_408(hal_tcp_socket_t socket, bool late) {
  assert_tx_contains(socket, late ? "HTTP/1.1 408 Request Timeout\r\n"
                                  : "HTTP/1.1 101 Switching Protocols\r\n");
  TEST_ASSERT_EQUAL_INT(!late, hal_tcp_socket_is_connected(socket));
  TEST_ASSERT_EQUAL_UINT(0u, hal_mock_tcp_get_unread_len(socket));
  TEST_ASSERT_EQUAL_UINT(late ? 0u : 1u, s_connected_count);
  s_connected_count = 0u;
  hal_websocket_server_stop();
}

/* The bytes that complete a handshake too late do not open a connection. */
void test_handshake_completed_after_a_limit_gets_408(void) {
  install_callbacks();
  complete_request_around_limits(
      "GET /ws HTTP/1.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
      "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
      "Sec-WebSocket-Version: 13\r\n\r\n",
      {HAL_WEBSOCKET_FIRST_BYTE_TIMEOUT_MS, HAL_WEBSOCKET_HANDSHAKE_TIMEOUT_MS,
       HAL_WEBSOCKET_HANDSHAKE_IDLE_TIMEOUT_MS},
      [] { return connect_client(8102u, "/ws"); }, hal_websocket_server_poll,
      check_handshake_or_408);
}

void test_limits_of_zero_never_end(void) {
  static const jh_net_request_limits_t none = {0u, 0u, 0u};
  hal_mock_set_millis(UINT32_MAX);
  TEST_ASSERT_FALSE(jh_net_request_is_late(&none, false, 0u, 0u));
  TEST_ASSERT_FALSE(jh_net_request_is_late(&none, true, 0u, 0u));
}

/* Skipped connections give their sockets back and do not hold the poll. */
void test_accept_skips_ended_connections_within_its_budget(void) {
  const hal_net_endpoint_t local = make_endpoint(127u, 0u, 0u, 1u, 8104u);
  const hal_net_endpoint_t client = make_endpoint(192u, 168u, 1u, 64u, 52004u);
  hal_tcp_listener_t listener = NULL;
  TEST_ASSERT_EQUAL_INT(
      HAL_OK,
      jh_net_listener_start(&local, HAL_TCP_LISTENER_BACKLOG_MAX, &listener));
  for (size_t i = 0u; i < HAL_TCP_LISTENER_BACKLOG_MAX; ++i) {
    TEST_ASSERT_TRUE(
        hal_mock_tcp_listener_inject_ended_client(listener, &client));
  }
  hal_net_endpoint_t remote = {};
  size_t budget = HAL_TCP_LISTENER_BACKLOG_MAX - 1u;
  TEST_ASSERT_NULL(jh_net_accept_client(listener, &budget, &remote));
  TEST_ASSERT_EQUAL_UINT(0u, budget);
  TEST_ASSERT_EQUAL_UINT(1u, hal_mock_tcp_listener_get_pending_count(listener));

  TEST_ASSERT_TRUE(hal_mock_tcp_listener_inject_client(listener, &client));
  budget = 3u;
  hal_tcp_socket_t socket = jh_net_accept_client(listener, &budget, &remote);
  TEST_ASSERT_TRUE(hal_tcp_socket_is_connected(socket));
  TEST_ASSERT_EQUAL_UINT(1u, budget);
  TEST_ASSERT_EQUAL_UINT(client.port, remote.port);
  hal_tcp_socket_close(socket);
  hal_tcp_listener_close(listener);
}

/* The last place goes to the client behind a connection that has ended, and
 * the next one finds no place. */
void test_ended_connections_take_no_place(void) {
  install_callbacks();
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_websocket_server_start(8103u, "/ws"));
  hal_tcp_listener_t listener = hal_mock_tcp_listener_find_by_port(8103u);
  const hal_net_endpoint_t remote = make_endpoint(192u, 168u, 1u, 63u, 52003u);
  for (size_t i = 1u; i < HAL_WEBSOCKET_MAX_CLIENTS; ++i) {
    TEST_ASSERT_TRUE(hal_mock_tcp_listener_inject_client(listener, &remote));
    hal_websocket_server_poll();
  }
  TEST_ASSERT_TRUE(
      hal_mock_tcp_listener_inject_ended_client(listener, &remote));
  TEST_ASSERT_TRUE(hal_mock_tcp_listener_inject_client(listener, &remote));
  hal_websocket_server_poll();
  hal_tcp_socket_t socket = hal_mock_tcp_get_last_accepted_socket();
  send_handshake(socket, "/ws", "dGhlIHNhbXBsZSBub25jZQ==");
  assert_tx_contains(socket, "HTTP/1.1 101 Switching Protocols\r\n");
  TEST_ASSERT_EQUAL_UINT(1u, s_connected_count);

  TEST_ASSERT_TRUE(hal_mock_tcp_listener_inject_client(listener, &remote));
  hal_websocket_server_poll();
  socket = hal_mock_tcp_get_last_accepted_socket();
  assert_tx_contains(socket, "HTTP/1.1 503 Service Unavailable\r\n");
  TEST_ASSERT_FALSE(hal_tcp_socket_is_connected(socket));
}

void test_start_ex_binds_the_requested_address(void) {
  hal_net_endpoint_t local = make_endpoint(127u, 0u, 0u, 1u, 8196u);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_websocket_server_start_ex(&local, "/ws"));
  hal_net_endpoint_t bound = mock_listener_endpoint(8196u);
  TEST_ASSERT_EQUAL_INT(HAL_NET_AF_INET, bound.family);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(local.addr, bound.addr, HAL_NET_IPV4_ADDR_LEN);

  // A running server keeps its listener.
  hal_net_endpoint_t other = make_endpoint(127u, 0u, 0u, 1u, 8197u);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_websocket_server_start_ex(&other, "/x"));
  TEST_ASSERT_NULL(hal_mock_tcp_listener_find_by_port(8197u));
  hal_websocket_server_stop();

  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_websocket_server_start(8198u, "/ws"));
  bound = mock_listener_endpoint(8198u);
  const uint8_t any[HAL_NET_IPV4_ADDR_LEN] = {0u, 0u, 0u, 0u};
  TEST_ASSERT_EQUAL_INT(HAL_NET_AF_INET, bound.family);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(any, bound.addr, HAL_NET_IPV4_ADDR_LEN);
}

void test_start_ex_rejects_invalid_endpoints(void) {
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_websocket_server_start_ex(NULL, "/ws"));
  hal_net_endpoint_t local = make_endpoint(127u, 0u, 0u, 1u, 0u);
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL,
                        hal_websocket_server_start_ex(&local, "/ws"));
  local = make_endpoint(127u, 0u, 0u, 1u, 8199u);
  local.addr_len = HAL_NET_IPV6_ADDR_LEN;
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL,
                        hal_websocket_server_start_ex(&local, "/ws"));
  local = make_endpoint(127u, 0u, 0u, 1u, 8199u);
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL,
                        hal_websocket_server_start_ex(&local, "ws"));
  // The endpoint is checked before the path, as by
  // hal_websocket_server_start().
  char overlong[HAL_WEBSOCKET_PATH_MAX + 1u];
  memset(overlong, 'a', sizeof(overlong));
  overlong[0] = '/';
  overlong[sizeof(overlong) - 1u] = '\0';
  local = make_endpoint(127u, 0u, 0u, 1u, 0u);
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL,
                        hal_websocket_server_start_ex(&local, overlong));
  TEST_ASSERT_FALSE(hal_websocket_server_is_running());
}

static hal_websocket_client_t first_open_client(void) {
  for (hal_websocket_client_t i = 0u; i < HAL_WEBSOCKET_MAX_CLIENTS; ++i) {
    if (hal_websocket_client_is_connected(i)) {
      return i;
    }
  }
  return HAL_WEBSOCKET_INVALID_CLIENT;
}

/* Expected server frame for an unmasked text payload. */
static size_t make_server_text_frame(const uint8_t *payload, size_t len,
                                     uint8_t *out) {
  size_t pos = 0u;
  out[pos++] = 0x81u;
  if (len <= 125u) {
    out[pos++] = (uint8_t)len;
  } else {
    out[pos++] = 126u;
    out[pos++] = (uint8_t)(len >> 8u);
    out[pos++] = (uint8_t)len;
  }
  memcpy(out + pos, payload, len);
  return pos + len;
}

/* Audit F05: when TCP took only part of a frame, the client stayed open and
 * the next frame started inside the missing payload. Every cut point in the
 * header and the payload must leave a closed client and no later bytes. */
void test_partial_frame_write_closes_client(void) {
  install_callbacks();
  uint8_t payload[200];
  for (size_t i = 0u; i < sizeof(payload); ++i) {
    payload[i] = (uint8_t)('a' + (i % 26u));
  }
  const size_t lengths[] = {1u, sizeof(payload)};
  for (size_t l = 0u; l < COUNTOF(lengths); ++l) {
    uint8_t expected[4u + sizeof(payload)];
    const size_t frame_len =
        make_server_text_frame(payload, lengths[l], expected);
    for (size_t cut = 1u; cut < frame_len; ++cut) {
      hal_tcp_socket_t socket =
          accept_client(8102u, "/ws", "dGhlIHNhbXBsZSBub25jZQ==");
      const hal_websocket_client_t client = first_open_client();
      TEST_ASSERT_NOT_EQUAL(HAL_WEBSOCKET_INVALID_CLIENT, client);
      TEST_ASSERT_EQUAL_INT(HAL_OK,
                            hal_mock_tcp_set_send_capacity(socket, cut));

      TEST_ASSERT_EQUAL_INT(
          HAL_EIO, hal_websocket_send(client, HAL_WEBSOCKET_MESSAGE_TEXT,
                                      payload, lengths[l]));
      TEST_ASSERT_EQUAL_UINT(cut, hal_mock_tcp_get_last_tx_len(socket));
      TEST_ASSERT_EQUAL_UINT8_ARRAY(
          expected, hal_mock_tcp_get_last_tx_payload(socket), cut);
      TEST_ASSERT_FALSE(hal_websocket_client_is_connected(client));
      TEST_ASSERT_EQUAL_UINT(client, s_last_disconnect_client);
      TEST_ASSERT_EQUAL_UINT16(1006u, s_last_disconnect_code);
      TEST_ASSERT_EQUAL_INT(HAL_ENOENT, hal_websocket_send_text(client, "Z"));
    }
  }
}

/* No byte accepted: the stream is intact, the client stays open and the same
 * frame can be sent again once TCP has room. */
void test_send_without_tcp_room_keeps_client_open(void) {
  install_callbacks();
  hal_tcp_socket_t socket =
      accept_client(8103u, "/ws", "dGhlIHNhbXBsZSBub25jZQ==");
  const hal_websocket_client_t client = s_connected[0];
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_mock_tcp_set_send_capacity(socket, 0u));
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_websocket_send_text(client, "ABCD"));
  TEST_ASSERT_TRUE(hal_websocket_client_is_connected(client));
  TEST_ASSERT_EQUAL_UINT16(0u, s_last_disconnect_code);

  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        hal_mock_tcp_set_send_capacity(socket, SIZE_MAX));
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_websocket_send_text(client, "ABCD"));
  const uint8_t expected[] = {0x81u, 0x04u, 'A', 'B', 'C', 'D'};
  TEST_ASSERT_EQUAL_UINT(sizeof(expected),
                         hal_mock_tcp_get_last_tx_len(socket));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(
      expected, hal_mock_tcp_get_last_tx_payload(socket), sizeof(expected));
}

void test_socket_send_error_closes_client(void) {
  install_callbacks();
  hal_tcp_socket_t socket =
      accept_client(8104u, "/ws", "dGhlIHNhbXBsZSBub25jZQ==");
  const hal_websocket_client_t client = s_connected[0];
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_mock_tcp_set_send_status(socket, HAL_EIO));
  TEST_ASSERT_EQUAL_INT(HAL_EIO, hal_websocket_send_text(client, "A"));
  TEST_ASSERT_FALSE(hal_websocket_client_is_connected(client));
  TEST_ASSERT_EQUAL_UINT16(1006u, s_last_disconnect_code);
}

/* PONG goes through the same path: a half-written PONG closes the client,
 * a PONG that found no room at all is dropped and the client stays open. */
void test_partial_pong_closes_client_and_unsent_pong_is_dropped(void) {
  install_callbacks();
  uint8_t frame[32];
  const uint8_t payload[] = {'o', 'k'};
  const size_t frame_len =
      make_masked_frame(0x9u, payload, sizeof(payload), frame, sizeof(frame));

  hal_tcp_socket_t socket =
      accept_client(8105u, "/ws", "dGhlIHNhbXBsZSBub25jZQ==");
  const hal_websocket_client_t client = s_connected[0];
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_mock_tcp_set_send_capacity(socket, 0u));
  hal_mock_tcp_inject_rx(socket, frame, (uint16_t)frame_len);
  hal_websocket_server_poll();
  TEST_ASSERT_TRUE(hal_websocket_client_is_connected(client));

  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_mock_tcp_set_send_capacity(socket, 1u));
  hal_mock_tcp_inject_rx(socket, frame, (uint16_t)frame_len);
  hal_websocket_server_poll();
  TEST_ASSERT_FALSE(hal_websocket_client_is_connected(client));
  TEST_ASSERT_EQUAL_UINT16(1006u, s_last_disconnect_code);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_handshake_accepts_upgrade_and_calls_connect);
  RUN_TEST(test_text_frame_is_unmasked_and_delivered);
  RUN_TEST(test_broadcast_text_sends_frame_to_all_open_clients);
  RUN_TEST(test_ping_gets_pong_with_same_payload);
  RUN_TEST(test_close_frame_disconnects_and_reports_code);
  RUN_TEST(test_invalid_handshake_returns_bad_request);
  RUN_TEST(test_api_rejects_invalid_configuration);
  RUN_TEST(test_start_ex_binds_the_requested_address);
  RUN_TEST(test_start_ex_rejects_invalid_endpoints);
  RUN_TEST(
      test_message_callback_may_close_client_without_corrupting_frame_state);
  RUN_TEST(
      test_message_callback_may_stop_server_without_corrupting_frame_state);
  RUN_TEST(test_maximum_payload_fits_frame_buffer_and_is_delivered);
  RUN_TEST(test_server_owns_path_after_start);
  RUN_TEST(test_incomplete_handshakes_time_out_and_release_slots);
  RUN_TEST(test_handshake_completed_after_a_limit_gets_408);
  RUN_TEST(test_limits_of_zero_never_end);
  RUN_TEST(test_accept_skips_ended_connections_within_its_budget);
  RUN_TEST(test_ended_connections_take_no_place);
  RUN_TEST(test_partial_frame_write_closes_client);
  RUN_TEST(test_send_without_tcp_room_keeps_client_open);
  RUN_TEST(test_socket_send_error_closes_client);
  RUN_TEST(test_partial_pong_closes_client_and_unsent_pong_is_dropped);
  return UNITY_END();
}
