#include "hal/impl/.mock/hal_mock.h"
#include "hal/network/hal_tcp.h"
#include "hal/network/net_console/hal_net_console.h"
#include "hal/serial/hal_serial.h"
#include "support/network_test_helpers.h"
#include "utils/unity.h"

#include <stdio.h>
#include <string.h>

static hal_net_console_client_t s_last_event_client;
static hal_net_console_event_t s_last_event;
static unsigned s_connect_events;
static unsigned s_auth_events;
static unsigned s_disconnect_events;
static hal_net_console_client_t s_last_line_client;
static char s_last_line[64];
static bool s_close_from_disconnect;

void setUp(void) {
  hal_mock_serial_reset();
  hal_mock_tcp_reset();
  hal_mock_set_millis(0u);
  hal_net_console_stop();
  hal_net_console_set_callbacks(NULL, NULL, NULL);
  s_last_event_client = HAL_NET_CONSOLE_INVALID_CLIENT;
  s_last_event = HAL_NET_CONSOLE_EVENT_DISCONNECT;
  s_connect_events = 0u;
  s_auth_events = 0u;
  s_disconnect_events = 0u;
  s_last_line_client = HAL_NET_CONSOLE_INVALID_CLIENT;
  s_last_line[0] = '\0';
  s_close_from_disconnect = false;
}

void tearDown(void) {
  hal_net_console_stop();
  hal_net_console_set_callbacks(NULL, NULL, NULL);
}

static void on_event(hal_net_console_client_t client,
                     hal_net_console_event_t event, void *user) {
  (void)user;
  s_last_event_client = client;
  s_last_event = event;
  if (event == HAL_NET_CONSOLE_EVENT_CONNECT) {
    ++s_connect_events;
  } else if (event == HAL_NET_CONSOLE_EVENT_AUTHENTICATED) {
    ++s_auth_events;
  } else if (event == HAL_NET_CONSOLE_EVENT_DISCONNECT) {
    ++s_disconnect_events;
    if (s_close_from_disconnect) {
      hal_net_console_close(client);
    }
  }
}

static hal_status_t on_line(hal_net_console_client_t client, const char *line,
                            void *user) {
  (void)user;
  s_last_line_client = client;
  snprintf(s_last_line, sizeof(s_last_line), "%s", line ? line : "");
  return hal_net_console_write_text_to(client, "reply:ok\r\n");
}

static void install_callbacks(void) {
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        hal_net_console_set_callbacks(on_event, on_line, NULL));
}

static void assert_tx_contains(hal_tcp_socket_t socket, const char *needle) {
  char text[512];
  uint16_t len = hal_mock_tcp_get_last_tx_len(socket);
  TEST_ASSERT_LESS_THAN(sizeof(text), len);
  memcpy(text, hal_mock_tcp_get_last_tx_payload(socket), len);
  text[len] = '\0';
  TEST_ASSERT_NOT_NULL(strstr(text, needle));
}

static hal_tcp_socket_t open_client(uint16_t port, uint8_t host_octet,
                                    uint16_t remote_port) {
  hal_tcp_listener_t listener = hal_mock_tcp_listener_find_by_port(port);
  TEST_ASSERT_NOT_NULL(listener);

  hal_net_endpoint_t remote =
      make_endpoint(192u, 168u, 1u, host_octet, remote_port);
  TEST_ASSERT_TRUE(hal_mock_tcp_listener_inject_client(listener, &remote));
  hal_net_console_poll();

  hal_tcp_socket_t socket = hal_mock_tcp_get_last_accepted_socket();
  TEST_ASSERT_NOT_NULL(socket);
  TEST_ASSERT_TRUE(hal_tcp_socket_is_connected(socket));
  assert_tx_contains(socket, "Password:");
  return socket;
}

static hal_tcp_socket_t connect_client(uint16_t port, uint8_t host_octet,
                                       uint16_t remote_port,
                                       const char *password) {
  hal_tcp_socket_t socket = open_client(port, host_octet, remote_port);
  char auth[96];
  int written = snprintf(auth, sizeof(auth), "%s\n", password);
  TEST_ASSERT_GREATER_THAN(0, written);
  TEST_ASSERT_LESS_THAN((int)sizeof(auth), written);
  hal_mock_tcp_inject_rx(socket, (const uint8_t *)auth, (uint16_t)strlen(auth));
  hal_net_console_poll();
  TEST_ASSERT_TRUE(hal_tcp_socket_is_connected(socket));
  assert_tx_contains(socket, "OK");
  return socket;
}

void test_start_requires_nonempty_password(void) {
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_net_console_start(0u, "secret"));
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_net_console_start(2323u, NULL));
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_net_console_start(2323u, ""));

  char too_long[HAL_NET_CONSOLE_PASSWORD_MAX + 1u];
  memset(too_long, 'x', sizeof(too_long));
  too_long[sizeof(too_long) - 1u] = '\0';
  TEST_ASSERT_EQUAL_INT(HAL_EOVERFLOW, hal_net_console_start(2323u, too_long));
}

void test_authentication_gate_keeps_logs_from_unauthenticated_clients(void) {
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_net_console_start(2324u, "secret"));
  hal_tcp_listener_t listener = hal_mock_tcp_listener_find_by_port(2324u);
  TEST_ASSERT_NOT_NULL(listener);
  hal_net_endpoint_t remote = make_endpoint(192u, 168u, 1u, 44u, 53044u);
  TEST_ASSERT_TRUE(hal_mock_tcp_listener_inject_client(listener, &remote));
  hal_net_console_poll();

  hal_tcp_socket_t socket = hal_mock_tcp_get_last_accepted_socket();
  TEST_ASSERT_NOT_NULL(socket);
  uint16_t before_len = hal_mock_tcp_get_last_tx_len(socket);
  hal_serial_println("hidden");
  hal_net_console_poll();
  TEST_ASSERT_EQUAL_UINT16(before_len, hal_mock_tcp_get_last_tx_len(socket));

  hal_mock_tcp_inject_rx(socket, (const uint8_t *)"secret\n", 7u);
  hal_net_console_poll();
  TEST_ASSERT_EQUAL_UINT(1u, hal_net_console_authenticated_count());

  hal_serial_println("visible");
  hal_net_console_poll();
  TEST_ASSERT_EQUAL_STRING("visible", hal_mock_serial_last_line());
  assert_tx_contains(socket, "visible\n");
}

void test_multiple_authenticated_clients_receive_serial_mirror(void) {
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_net_console_start(2325u, "pw"));
  hal_tcp_socket_t first = connect_client(2325u, 50u, 53050u, "pw");
  hal_tcp_socket_t second = connect_client(2325u, 51u, 53051u, "pw");
  TEST_ASSERT_EQUAL_UINT(2u, hal_net_console_authenticated_count());

  hal_serial_print("tick");
  hal_net_console_poll();

  assert_tx_contains(first, "tick");
  assert_tx_contains(second, "tick");
}

void test_bidirectional_input_is_available_and_delivered_as_lines(void) {
  install_callbacks();
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_net_console_start(2326u, "pw"));
  hal_tcp_socket_t socket = connect_client(2326u, 60u, 53060u, "pw");

  const char command[] = "status\n";
  hal_mock_tcp_inject_rx(socket, (const uint8_t *)command,
                         (uint16_t)strlen(command));
  hal_net_console_poll();

  TEST_ASSERT_EQUAL_STRING("status", s_last_line);
  TEST_ASSERT_EQUAL_UINT8(0u, s_last_line_client);
  assert_tx_contains(socket, "reply:ok\r\n");
  TEST_ASSERT_EQUAL_INT((int)strlen(command), hal_net_console_available());

  char out[16] = {};
  TEST_ASSERT_EQUAL_INT((int)strlen(command),
                        hal_net_console_read(out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING(command, out);
}

void test_wrong_password_closes_session(void) {
  install_callbacks();
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_net_console_start(2327u, "secret"));
  hal_tcp_listener_t listener = hal_mock_tcp_listener_find_by_port(2327u);
  TEST_ASSERT_NOT_NULL(listener);

  hal_net_endpoint_t remote = make_endpoint(192u, 168u, 1u, 70u, 53070u);
  TEST_ASSERT_TRUE(hal_mock_tcp_listener_inject_client(listener, &remote));
  hal_net_console_poll();
  hal_tcp_socket_t socket = hal_mock_tcp_get_last_accepted_socket();
  TEST_ASSERT_NOT_NULL(socket);

  hal_mock_tcp_inject_rx(socket, (const uint8_t *)"bad\n", 4u);
  hal_net_console_poll();
  TEST_ASSERT_FALSE(hal_tcp_socket_is_connected(socket));
  TEST_ASSERT_EQUAL_UINT(1u, s_connect_events);
  TEST_ASSERT_EQUAL_UINT(0u, s_auth_events);
  TEST_ASSERT_EQUAL_UINT(1u, s_disconnect_events);
}

void test_explicit_write_requires_authenticated_client(void) {
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_net_console_start(2328u, "pw"));
  TEST_ASSERT_EQUAL_INT(HAL_ENOENT, hal_net_console_write_text("nobody"));

  hal_tcp_socket_t socket = connect_client(2328u, 80u, 53080u, "pw");
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_net_console_write_text("hello\r\n"));
  hal_net_console_poll();
  assert_tx_contains(socket, "hello\r\n");
}

void test_event_callbacks_report_connect_and_auth(void) {
  install_callbacks();
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_net_console_start(2329u, "pw"));
  (void)connect_client(2329u, 90u, 53090u, "pw");

  TEST_ASSERT_EQUAL_UINT(1u, s_connect_events);
  TEST_ASSERT_EQUAL_UINT(1u, s_auth_events);
  TEST_ASSERT_EQUAL_UINT(0u, s_disconnect_events);
  TEST_ASSERT_EQUAL_UINT8(0u, s_last_event_client);
  TEST_ASSERT_EQUAL_INT(HAL_NET_CONSOLE_EVENT_AUTHENTICATED, s_last_event);
}

void test_disconnect_callback_may_close_same_client_once(void) {
  install_callbacks();
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_net_console_start(2330u, "pw"));
  (void)connect_client(2330u, 91u, 53091u, "pw");
  s_close_from_disconnect = true;

  hal_net_console_close(0u);

  TEST_ASSERT_EQUAL_UINT(1u, s_disconnect_events);
  TEST_ASSERT_EQUAL_UINT(0u, hal_net_console_client_count());
}

void test_unauthenticated_clients_time_out_and_release_slots(void) {
  install_callbacks();
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_net_console_start(2331u, "pw"));
  hal_tcp_listener_t listener = hal_mock_tcp_listener_find_by_port(2331u);
  TEST_ASSERT_NOT_NULL(listener);
  hal_net_endpoint_t remote = make_endpoint(192u, 168u, 1u, 92u, 53092u);
  for (size_t i = 0u; i < HAL_NET_CONSOLE_MAX_CLIENTS; ++i) {
    TEST_ASSERT_TRUE(hal_mock_tcp_listener_inject_client(listener, &remote));
    hal_net_console_poll();
    hal_tcp_socket_t socket = hal_mock_tcp_get_last_accepted_socket();
    const uint8_t partial_password = 'p';
    hal_mock_tcp_inject_rx(socket, &partial_password, 1u);
    hal_net_console_poll();
  }
  TEST_ASSERT_EQUAL_UINT(HAL_NET_CONSOLE_MAX_CLIENTS,
                         hal_net_console_client_count());

  hal_mock_advance_millis(HAL_NET_CONSOLE_AUTH_IDLE_TIMEOUT_MS);
  hal_net_console_poll();
  TEST_ASSERT_EQUAL_UINT(0u, hal_net_console_client_count());
  TEST_ASSERT_EQUAL_UINT(HAL_NET_CONSOLE_MAX_CLIENTS, s_disconnect_events);

  TEST_ASSERT_TRUE(hal_mock_tcp_listener_inject_client(listener, &remote));
  hal_net_console_poll();
  hal_tcp_socket_t slow_socket = hal_mock_tcp_get_last_accepted_socket();
  for (size_t i = 0u; i < 3u; ++i) {
    hal_mock_advance_millis(HAL_NET_CONSOLE_AUTH_IDLE_TIMEOUT_MS - 1u);
    const uint8_t next_byte = (uint8_t)('a' + i);
    hal_mock_tcp_inject_rx(slow_socket, &next_byte, 1u);
    hal_net_console_poll();
  }
  hal_mock_advance_millis(HAL_NET_CONSOLE_AUTH_TIMEOUT_MS -
                          (3u * (HAL_NET_CONSOLE_AUTH_IDLE_TIMEOUT_MS - 1u)));
  hal_net_console_poll();
  TEST_ASSERT_EQUAL_UINT(0u, hal_net_console_client_count());

  (void)connect_client(2331u, 93u, 53093u, "pw");
  TEST_ASSERT_EQUAL_UINT(1u, hal_net_console_authenticated_count());
}

static void check_login_or_close(hal_tcp_socket_t socket, bool late) {
  // The limits end with the login.
  hal_mock_advance_millis(HAL_NET_CONSOLE_AUTH_TIMEOUT_MS);
  hal_net_console_poll();
  TEST_ASSERT_EQUAL_INT(!late, hal_tcp_socket_is_connected(socket));
  TEST_ASSERT_EQUAL_UINT(late ? 0u : 1u, s_auth_events);
  TEST_ASSERT_EQUAL_UINT(late ? 1u : 0u, s_disconnect_events);
  s_auth_events = 0u;
  hal_net_console_stop();
  s_disconnect_events = 0u;
}

/* The right password that comes too late does not open the console. */
void test_password_completed_after_a_limit_is_refused(void) {
  install_callbacks();
  complete_request_around_limits(
      "secret\n",
      {HAL_NET_CONSOLE_AUTH_FIRST_BYTE_TIMEOUT_MS,
       HAL_NET_CONSOLE_AUTH_TIMEOUT_MS, HAL_NET_CONSOLE_AUTH_IDLE_TIMEOUT_MS},
      [] {
        TEST_ASSERT_EQUAL_INT(HAL_OK, hal_net_console_start(2332u, "secret"));
        return open_client(2332u, 94u, 53094u);
      },
      hal_net_console_poll, check_login_or_close);
}

/* A carriage return is no part of the password. */
void test_skipped_byte_does_not_extend_the_first_byte_limit(void) {
  install_callbacks();
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_net_console_start(2333u, "secret"));
  hal_tcp_socket_t socket = open_client(2333u, 95u, 53095u);
  hal_mock_advance_millis(HAL_NET_CONSOLE_AUTH_FIRST_BYTE_TIMEOUT_MS - 1u);
  const uint8_t skipped = '\r';
  hal_mock_tcp_inject_rx(socket, &skipped, 1u);
  hal_net_console_poll();
  TEST_ASSERT_TRUE(hal_tcp_socket_is_connected(socket));
  hal_mock_advance_millis(1u);
  hal_net_console_poll();
  TEST_ASSERT_FALSE(hal_tcp_socket_is_connected(socket));
}

/* A connection that ended while it waited has no login and no events. */
void test_ended_connections_take_no_place(void) {
  install_callbacks();
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_net_console_start(2334u, "secret"));
  for (uint8_t i = 1u; i < HAL_NET_CONSOLE_MAX_CLIENTS; ++i) {
    (void)open_client(2334u, 96u, (uint16_t)(53096u + i));
  }
  s_connect_events = 0u;
  hal_tcp_listener_t listener = hal_mock_tcp_listener_find_by_port(2334u);
  const hal_net_endpoint_t remote = make_endpoint(192u, 168u, 1u, 97u, 53097u);
  TEST_ASSERT_TRUE(
      hal_mock_tcp_listener_inject_ended_client(listener, &remote));
  (void)open_client(2334u, 98u, 53098u);
  TEST_ASSERT_EQUAL_UINT(1u, s_connect_events);
  TEST_ASSERT_EQUAL_UINT(HAL_NET_CONSOLE_MAX_CLIENTS,
                         hal_net_console_client_count());

  TEST_ASSERT_TRUE(
      hal_mock_tcp_listener_inject_ended_client(listener, &remote));
  hal_net_console_poll();
  TEST_ASSERT_EQUAL_UINT8(0u,
                          hal_mock_tcp_listener_get_pending_count(listener));
  TEST_ASSERT_EQUAL_UINT(1u, s_connect_events);
  TEST_ASSERT_EQUAL_UINT(0u, s_disconnect_events);
}

/* Skipping returns the sockets and stops at the budget. */
void test_accept_skips_a_limited_number_of_ended_connections(void) {
  hal_tcp_listener_t listener = NULL;
  hal_net_endpoint_t endpoint = {};
  jh_net_any_ipv4_endpoint(2335u, &endpoint);
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        jh_net_listener_start(&endpoint, 2u, &listener));
  endpoint = make_endpoint(192u, 168u, 1u, 99u, 53099u);
  hal_net_endpoint_t remote = {};
  for (size_t i = 0u; i <= HAL_TCP_SOCKET_MAX_INSTANCES; ++i) {
    TEST_ASSERT_TRUE(
        hal_mock_tcp_listener_inject_ended_client(listener, &endpoint));
    TEST_ASSERT_TRUE(
        hal_mock_tcp_listener_inject_ended_client(listener, &endpoint));
    size_t budget = 1u;
    TEST_ASSERT_NULL(jh_net_accept_client(listener, &budget, &remote));
    TEST_ASSERT_EQUAL_UINT8(1u,
                            hal_mock_tcp_listener_get_pending_count(listener));
    TEST_ASSERT_NULL(jh_net_accept_client(listener, &budget, &remote));
    TEST_ASSERT_EQUAL_UINT8(1u,
                            hal_mock_tcp_listener_get_pending_count(listener));
    budget = 2u;
    TEST_ASSERT_NULL(jh_net_accept_client(listener, &budget, &remote));
    TEST_ASSERT_EQUAL_UINT(1u, budget);
  }
  TEST_ASSERT_TRUE(hal_mock_tcp_listener_inject_client(listener, &endpoint));
  size_t budget = 1u;
  hal_tcp_socket_t client = jh_net_accept_client(listener, &budget, &remote);
  TEST_ASSERT_NOT_NULL(client);
  TEST_ASSERT_EQUAL_UINT(0u, budget);
  TEST_ASSERT_EQUAL_UINT16(endpoint.port, remote.port);
  hal_tcp_socket_close(client);
  hal_tcp_listener_close(listener);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_start_requires_nonempty_password);
  RUN_TEST(test_authentication_gate_keeps_logs_from_unauthenticated_clients);
  RUN_TEST(test_multiple_authenticated_clients_receive_serial_mirror);
  RUN_TEST(test_bidirectional_input_is_available_and_delivered_as_lines);
  RUN_TEST(test_wrong_password_closes_session);
  RUN_TEST(test_explicit_write_requires_authenticated_client);
  RUN_TEST(test_event_callbacks_report_connect_and_auth);
  RUN_TEST(test_disconnect_callback_may_close_same_client_once);
  RUN_TEST(test_unauthenticated_clients_time_out_and_release_slots);
  RUN_TEST(test_password_completed_after_a_limit_is_refused);
  RUN_TEST(test_skipped_byte_does_not_extend_the_first_byte_limit);
  RUN_TEST(test_ended_connections_take_no_place);
  RUN_TEST(test_accept_skips_a_limited_number_of_ended_connections);
  return UNITY_END();
}
