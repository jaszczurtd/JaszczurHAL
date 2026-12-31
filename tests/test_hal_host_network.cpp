// HAL_NETWORK_BACKEND_HOST over the operating system's loopback interface:
// TCP and UDP on the sockets of jhbase, the resolver, and the HTTP and
// WebSocket servers bound to 127.0.0.1. Real sockets and real time; no other
// host is contacted. jhbase tests the sockets themselves.
#include "hal/core/hal_array.h"
#include "hal/core/hal_mutex_once.h"
#include "hal/impl/.mock/hal_mock.h"
#include "hal/network/hal_net.h"
#include "hal/network/hal_tcp.h"
#include "hal/network/hal_udp.h"
#include "hal/network/hal_wifi.h"
#include "hal/network/http/hal_http_server.h"
#include "hal/network/jh_net_address_utils.h"
#include "hal/network/jh_net_nonblocking.h"
#include "hal/network/jh_network_backend.h"
#include "hal/network/native_sockets/jh_native_sockets.h"
#include "hal/network/websocket/hal_websocket.h"
#include "hal/system/hal_system.h"
#include "utils/unity.h"

#include <atomic>
#include <chrono>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <thread>

extern "C" void
check_host_udp_failed_bind(hal_udp_socket_t socket,
                           const hal_net_endpoint_t *destination);
extern "C" void check_host_udp_broadcast(hal_udp_socket_t socket,
                                         const hal_net_endpoint_t *destination);
extern "C" void test_host_ipv4_interfaces(void);
extern "C" void test_host_ipv4_entry_broadcast_address(void);
extern "C" void
check_host_udp_unreachable_peer(hal_udp_socket_t socket,
                                const hal_net_endpoint_t *closed);

#if defined(JH_TEST_WRAPPED_SYSTEM_CALLS)
#include "jb/thread.h"

#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif

namespace {

using Clock = std::chrono::steady_clock;

constexpr uint32_t kWaitMs = 2000u;
// A busy Windows shows a new or an ended connection to the listener only some
// milliseconds after the call of the client returned.
constexpr uint32_t kSettleMs = 50u;

// Tests bind fixed ports; start from a per-run offset and step past ports in
// use, which the backend reports as HAL_EBUSY. The range stays below the
// ephemeral ports of Linux (32768+) and Windows (49152+), which other
// programs receive for their outgoing connections at any moment.
constexpr uint16_t kFirstPort = 20000u;
constexpr uint16_t kPortCount = 12000u;
uint16_t s_next_port = 0u;

uint16_t next_port(void) {
  if (s_next_port == 0u) {
    const auto ticks = Clock::now().time_since_epoch().count();
    s_next_port = static_cast<uint16_t>(kFirstPort + (ticks % kPortCount));
  }
  const uint16_t port = s_next_port;
  s_next_port = static_cast<uint16_t>(
      port + 1u >= kFirstPort + kPortCount ? kFirstPort : port + 1u);
  return port;
}

hal_net_endpoint_t loopback(uint16_t port) {
  hal_net_endpoint_t endpoint = {};
  endpoint.family = HAL_NET_AF_INET;
  endpoint.addr_len = HAL_NET_IPV4_ADDR_LEN;
  endpoint.addr[0] = 127u;
  endpoint.addr[3] = 1u;
  endpoint.port = port;
  return endpoint;
}

uint32_t elapsed_ms(Clock::time_point start) {
  return static_cast<uint32_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() -
                                                            start)
          .count());
}

// Open a listener on a free loopback port and return the port.
hal_tcp_listener_t open_listener(uint16_t *out_port) {
  hal_tcp_listener_t listener = NULL;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tcp_listener_open_ex(&listener));
  for (int attempt = 0; attempt < 64; ++attempt) {
    const uint16_t port = next_port();
    const hal_net_endpoint_t local = loopback(port);
    const hal_status_t status = hal_tcp_listener_bind_ex(listener, &local);
    if (status == HAL_OK) {
      TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tcp_listener_listen_ex(listener, 2u));
      *out_port = port;
      return listener;
    }
    TEST_ASSERT_EQUAL_INT(HAL_EBUSY, status);
    hal_tcp_listener_close(listener);
    TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tcp_listener_open_ex(&listener));
  }
  TEST_FAIL_MESSAGE("no free loopback port");
  return NULL;
}

// Bind @p socket to a free loopback port and return the port.
uint16_t bind_udp_socket(hal_udp_socket_t socket) {
  for (int attempt = 0; attempt < 64; ++attempt) {
    const hal_net_endpoint_t local = loopback(next_port());
    const hal_status_t status = hal_udp_socket_bind_ex(socket, &local);
    if (status == HAL_OK) {
      return local.port;
    }
    TEST_ASSERT_EQUAL_INT(HAL_EBUSY, status);
  }
  TEST_FAIL_MESSAGE("no free loopback port");
  return 0u;
}

// A port that refuses connections: bound once, then released.
uint16_t closed_port(void) {
  uint16_t port = 0u;
  hal_tcp_listener_t listener = open_listener(&port);
  hal_tcp_listener_close(listener);
  return port;
}

hal_tcp_socket_t connect_client(uint16_t port) {
  hal_tcp_socket_t client = NULL;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tcp_socket_open_ex(&client));
  const hal_net_endpoint_t remote = loopback(port);
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        hal_tcp_socket_connect_ex(client, &remote, kWaitMs));
  return client;
}

void connected_pair(hal_tcp_listener_t *out_listener,
                    hal_tcp_socket_t *out_client,
                    hal_tcp_socket_t *out_server) {
  uint16_t port = 0u;
  *out_listener = open_listener(&port);
  *out_client = connect_client(port);
  hal_net_endpoint_t remote = {};
  TEST_ASSERT_EQUAL_INT(
      HAL_OK,
      hal_tcp_listener_accept_ex(*out_listener, &remote, kWaitMs, out_server));
  TEST_ASSERT_EQUAL_INT(HAL_NET_AF_INET, remote.family);
  TEST_ASSERT_EQUAL_UINT8(127u, remote.addr[0]);
  TEST_ASSERT_NOT_EQUAL(0u, remote.port);
}

void send_all(hal_tcp_socket_t socket, const char *text) {
  const size_t length = strlen(text);
  size_t offset = 0u;
  const Clock::time_point start = Clock::now();
  while (offset < length) {
    size_t sent = 0u;
    const hal_status_t status =
        hal_tcp_socket_send_ex(socket, text + offset, length - offset, &sent);
    TEST_ASSERT_TRUE_MESSAGE(status == HAL_OK || status == HAL_EAGAIN,
                             hal_status_to_string(status));
    offset += sent;
    TEST_ASSERT_TRUE(elapsed_ms(start) < kWaitMs);
  }
}

void poll_servers(void) {
  hal_http_server_poll();
  hal_websocket_server_poll();
}

// Let the running servers accept the clients that have connected.
void settle_servers(void) {
  hal_delay_ms(kSettleMs);
  poll_servers();
}

// Read until @p expected appears or the wait ends; services the servers that
// are running while waiting.
bool receive_until(hal_tcp_socket_t socket, const char *expected, char *buffer,
                   size_t capacity, size_t *out_length) {
  size_t length = 0u;
  buffer[0] = '\0';
  const Clock::time_point start = Clock::now();
  while (elapsed_ms(start) < kWaitMs) {
    poll_servers();
    size_t received = 0u;
    const hal_status_t status = hal_tcp_socket_recv_ex(
        socket, buffer + length, capacity - 1u - length, 10u, &received);
    if (status == HAL_OK) {
      if (received == 0u) {
        break;
      }
      length += received;
      buffer[length] = '\0';
      if (strstr(buffer, expected) != NULL || length + 1u >= capacity) {
        break;
      }
    } else {
      TEST_ASSERT_TRUE_MESSAGE(status == HAL_ETIMEOUT || status == HAL_EAGAIN,
                               hal_status_to_string(status));
    }
  }
  if (out_length != NULL) {
    *out_length = length;
  }
  return strstr(buffer, expected) != NULL;
}

// Read until the peer ends the connection, not resets it; returns the time it
// took. Services the servers that are running while waiting.
uint32_t receive_until_closed(hal_tcp_socket_t client, char *buffer,
                              size_t capacity) {
  const Clock::time_point start = Clock::now();
  size_t length = 0u;
  for (bool closed = false; !closed;) {
    TEST_ASSERT_TRUE(elapsed_ms(start) < kWaitMs);
    poll_servers();
    size_t received = 0u;
    const hal_status_t status = hal_tcp_socket_recv_ex(
        client, buffer + length, capacity - 1u - length, 10u, &received);
    if (status == HAL_OK) {
      closed = received == 0u;
      length += received;
    } else {
      TEST_ASSERT_EQUAL_INT_MESSAGE(HAL_ETIMEOUT, status,
                                    hal_status_to_string(status));
    }
  }
  return elapsed_ms(start);
}

// Start a server on a free loopback port; returns the port.
uint16_t start_http_server(void) {
  for (int attempt = 0; attempt < 64; ++attempt) {
    const hal_net_endpoint_t local = loopback(next_port());
    const hal_status_t status = hal_http_server_start_ex(&local);
    if (status == HAL_OK) {
      return local.port;
    }
    TEST_ASSERT_EQUAL_INT(HAL_EBUSY, status);
  }
  TEST_FAIL_MESSAGE("no free loopback port");
  return 0u;
}

uint16_t start_websocket_server(const char *path) {
  for (int attempt = 0; attempt < 64; ++attempt) {
    const hal_net_endpoint_t local = loopback(next_port());
    const hal_status_t status = hal_websocket_server_start_ex(&local, path);
    if (status == HAL_OK) {
      return local.port;
    }
    TEST_ASSERT_EQUAL_INT(HAL_EBUSY, status);
  }
  TEST_FAIL_MESSAGE("no free loopback port");
  return 0u;
}

// Connect to the WebSocket server on @p port and complete the handshake for
// "/ws"; the server then counts one open client.
hal_tcp_socket_t open_websocket_client(uint16_t port) {
  hal_tcp_socket_t client = connect_client(port);
  send_all(client, "GET /ws HTTP/1.1\r\n"
                   "Host: local\r\n"
                   "Upgrade: websocket\r\n"
                   "Connection: Upgrade\r\n"
                   "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                   "Sec-WebSocket-Version: 13\r\n\r\n");
  char response[512];
  size_t length = 0u;
  TEST_ASSERT_TRUE(
      receive_until(client, "\r\n\r\n", response, sizeof(response), &length));
  TEST_ASSERT_NOT_NULL(strstr(response, "HTTP/1.1 101"));
  TEST_ASSERT_NOT_NULL(strstr(response, "s3pPLMBiTxaQ9kYGzzhZRbK+xOo="));
  TEST_ASSERT_EQUAL_UINT(1u, hal_websocket_client_count());
  return client;
}

hal_status_t pong_handler(const hal_http_request_t *request,
                          hal_http_response_t *response, void *user) {
  (void)request;
  (void)user;
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_http_response_set_content_type(response, "text/plain"));
  return hal_http_response_write_str(response, "pong");
}

} // namespace

void setUp(void) {}

void tearDown(void) {
  hal_http_server_stop();
  hal_http_server_clear_routes();
  hal_websocket_server_stop();
}

// First: the HAL has made no lock yet. The next one fails, and a pool that
// cannot make its lock ends the program.
void test_closing_nothing_takes_no_memory(void) {
  hal_mock_mutex_fail_next_create(true);
  hal_http_server_stop();
  hal_websocket_server_stop();
  hal_tcp_socket_shutdown(NULL);
  hal_tcp_socket_close(NULL);
  hal_tcp_listener_close(NULL);
  hal_udp_socket_close(NULL);
  TEST_ASSERT_NULL(jh_hal_mutex_try_create());
}

// Second: the pool of the sockets has no lock yet.
void test_socket_without_the_lock_of_the_pool_reports_no_memory(void) {
  const jh_network_tcp_ops_t *tcp = jh_native_sockets_tcp_ops();
  void *socket = &socket;
  hal_mock_mutex_fail_next_create(true);
  const hal_status_t status = tcp->socket_open(&socket);
  hal_mock_mutex_fail_next_create(false);
  TEST_ASSERT_EQUAL_INT(HAL_ENOMEM, status);
  TEST_ASSERT_NULL(socket);
  TEST_ASSERT_EQUAL_INT(HAL_OK, tcp->socket_open(&socket));
  tcp->socket_close(socket);
}

void test_host_backend_reports_os_link_and_dual_stack(void) {
  hal_net_capabilities_t capabilities = 0u;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_net_get_capabilities_ex(&capabilities));
  TEST_ASSERT_EQUAL_UINT32(HAL_NET_CAP_IPV4 | HAL_NET_CAP_IPV6 |
                               HAL_NET_CAP_DUAL_STACK,
                           capabilities);
  // The operating system owns the link.
  TEST_ASSERT_EQUAL_INT(HAL_EUNSUPPORTED,
                        hal_wifi_set_mode_ex(HAL_WIFI_MODE_STA));
  hal_wifi_state_t state = HAL_WIFI_STATE_CONNECTED;
  TEST_ASSERT_EQUAL_INT(HAL_EUNSUPPORTED, hal_wifi_get_state_ex(&state));
  TEST_ASSERT_FALSE(hal_wifi_is_connected());
}

void test_hal_time_follows_the_host_clock(void) {
  const Clock::time_point start = Clock::now();
  const uint32_t millis = hal_millis();
  const uint64_t micros = hal_micros64();
  hal_delay_ms(60u);
  const uint32_t slept = elapsed_ms(start);
  const uint32_t hal_elapsed = hal_millis() - millis;
  TEST_ASSERT_TRUE(slept >= 60u);
  TEST_ASSERT_TRUE(hal_elapsed >= 60u);
  TEST_ASSERT_TRUE(hal_elapsed <= slept + 5u);
  TEST_ASSERT_TRUE(hal_micros64() - micros >= UINT64_C(60000));
}

void test_http_server_closes_a_silent_client_on_real_time(void) {
  const uint16_t port = start_http_server();
  hal_tcp_socket_t client = connect_client(port);
  // The client sends nothing; the server's first-byte timeout (300 ms in this
  // build) runs on hal_millis(), so only polling time passes. The server
  // answers 408 and closes the connection.
  char response[256] = {};
  const uint32_t closed_after =
      receive_until_closed(client, response, sizeof(response));
  TEST_ASSERT_EQUAL_INT(0, strncmp(response, "HTTP/1.1 408", 12));
  TEST_ASSERT_TRUE(closed_after >= 250u);
  TEST_ASSERT_TRUE(closed_after < kWaitMs);
  hal_tcp_socket_close(client);
}

// The answer to a request that comes too late is followed by a clean end.
void test_servers_answer_a_late_request_without_a_reset(void) {
  const uint16_t http_port = start_http_server();
  const uint16_t websocket_port = start_websocket_server("/ws");
  hal_tcp_socket_t clients[] = {connect_client(http_port),
                                connect_client(websocket_port)};
  // The first-byte timeouts of this build start with the accept.
  settle_servers();
  hal_delay_ms(310u);
  for (hal_tcp_socket_t client : clients) {
    send_all(client, "GET /ping HTTP/1.1\r\nHost: local\r\n\r\n");
  }
  for (hal_tcp_socket_t client : clients) {
    char response[256] = {};
    (void)receive_until_closed(client, response, sizeof(response));
    TEST_ASSERT_EQUAL_INT(0, strncmp(response, "HTTP/1.1 408", 12));
    hal_tcp_socket_close(client);
  }
}

void test_tcp_round_trip_over_loopback(void) {
  hal_tcp_listener_t listener = NULL;
  hal_tcp_socket_t client = NULL;
  hal_tcp_socket_t server = NULL;
  connected_pair(&listener, &client, &server);
  TEST_ASSERT_TRUE(hal_tcp_socket_is_connected(client));
  TEST_ASSERT_TRUE(hal_tcp_socket_is_connected(server));
  TEST_ASSERT_TRUE(hal_tcp_socket_can_send(client));
  // Both ends stay connected for a later poll, also the accepted one, which
  // made no attempt of its own.
  TEST_ASSERT_EQUAL_INT(HAL_OK, jh_tcp_socket_connect_poll(client));
  TEST_ASSERT_EQUAL_INT(HAL_OK, jh_tcp_socket_connect_poll(server));
  TEST_ASSERT_TRUE(hal_tcp_socket_can_send(server));

  send_all(client, "ping");
  char buffer[32];
  TEST_ASSERT_TRUE(receive_until(server, "ping", buffer, sizeof(buffer), NULL));
  send_all(server, "pong");
  TEST_ASSERT_TRUE(receive_until(client, "pong", buffer, sizeof(buffer), NULL));

  hal_tcp_socket_close(client);
  hal_tcp_socket_close(server);
  hal_tcp_listener_close(listener);
}

void test_tcp_receive_waits_for_its_timeout(void) {
  hal_tcp_listener_t listener = NULL;
  hal_tcp_socket_t client = NULL;
  hal_tcp_socket_t server = NULL;
  connected_pair(&listener, &client, &server);

  char byte = 0;
  size_t received = 1u;
  TEST_ASSERT_EQUAL_INT(
      HAL_EAGAIN, hal_tcp_socket_recv_ex(server, &byte, 1u, 0u, &received));
  TEST_ASSERT_FALSE(hal_tcp_socket_can_recv(server));
  const Clock::time_point start = Clock::now();
  TEST_ASSERT_EQUAL_INT(
      HAL_ETIMEOUT, hal_tcp_socket_recv_ex(server, &byte, 1u, 100u, &received));
  const uint32_t waited = elapsed_ms(start);
  TEST_ASSERT_EQUAL_UINT(0u, received);
  TEST_ASSERT_TRUE(waited >= 80u);
  TEST_ASSERT_TRUE(waited < 1500u);

  hal_tcp_socket_close(client);
  hal_tcp_socket_close(server);
  hal_tcp_listener_close(listener);
}

void test_tcp_peer_close_reads_as_end_of_stream(void) {
  hal_tcp_listener_t listener = NULL;
  hal_tcp_socket_t client = NULL;
  hal_tcp_socket_t server = NULL;
  connected_pair(&listener, &client, &server);

  hal_tcp_socket_close(client);
  char byte = 0;
  size_t received = 1u;
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tcp_socket_recv_ex(server, &byte, 1u, kWaitMs, &received));
  TEST_ASSERT_EQUAL_UINT(0u, received);
  TEST_ASSERT_TRUE(hal_tcp_socket_can_recv(server));
  TEST_ASSERT_FALSE(hal_tcp_socket_is_connected(server));
  hal_tcp_socket_close(server);
  hal_tcp_listener_close(listener);
}

void test_tcp_shutdown_ends_both_sides_and_a_waiting_receive(void) {
  hal_tcp_listener_t listener = NULL;
  hal_tcp_socket_t client = NULL;
  hal_tcp_socket_t server = NULL;
  connected_pair(&listener, &client, &server);
  char byte = 0;
  size_t received = 1u;
  hal_status_t status = HAL_NONE;
  std::thread waiting([&] {
    status = hal_tcp_socket_recv_ex(client, &byte, 1u, HAL_NET_TIMEOUT_FOREVER,
                                    &received);
  });
  hal_delay_ms(50u);
  hal_tcp_socket_shutdown(client);
  waiting.join();
  TEST_ASSERT_EQUAL_INT(HAL_OK, status);
  TEST_ASSERT_EQUAL_UINT(0u, received);
  TEST_ASSERT_FALSE(hal_tcp_socket_is_connected(client));
  TEST_ASSERT_FALSE(hal_tcp_socket_can_send(client));
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tcp_socket_recv_ex(server, &byte, 1u, kWaitMs, &received));
  TEST_ASSERT_EQUAL_UINT(0u, received);
  hal_tcp_socket_close(client);
  hal_tcp_socket_close(server);
  hal_tcp_listener_close(listener);
}

void test_tcp_connect_to_closed_port_is_refused(void) {
  const uint16_t port = closed_port();
  hal_tcp_socket_t client = NULL;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tcp_socket_open_ex(&client));
  const hal_net_endpoint_t remote = loopback(port);
  // Windows retries a refused loopback connection for about two seconds.
  TEST_ASSERT_EQUAL_INT(HAL_EIO,
                        hal_tcp_socket_connect_ex(client, &remote, 10000u));
  TEST_ASSERT_FALSE(hal_tcp_socket_is_connected(client));
  hal_tcp_socket_close(client);
}

// The system reports a refused connection once. A readiness check before the
// poll must not use that report up and leave the poll with a success.
void test_tcp_connect_in_steps_keeps_a_refusal(void) {
  const uint16_t port = closed_port();
  hal_tcp_socket_t client = NULL;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tcp_socket_open_ex(&client));
  const hal_net_endpoint_t remote = loopback(port);
  hal_status_t status = jh_tcp_socket_connect_start(client, &remote);
  // Windows retries a refused loopback connection for about two seconds.
  const Clock::time_point start = Clock::now();
  while (status == HAL_EAGAIN && elapsed_ms(start) < 10000u) {
    hal_delay_ms(20u);
    TEST_ASSERT_FALSE(hal_tcp_socket_can_send(client));
    TEST_ASSERT_FALSE(hal_tcp_socket_can_recv(client));
    status = jh_tcp_socket_connect_poll(client);
  }
  TEST_ASSERT_EQUAL_INT(HAL_EIO, status);
  // The outcome stays with the socket.
  TEST_ASSERT_FALSE(hal_tcp_socket_can_send(client));
  TEST_ASSERT_EQUAL_INT(HAL_EIO, jh_tcp_socket_connect_poll(client));
  TEST_ASSERT_FALSE(hal_tcp_socket_is_connected(client));
  hal_tcp_socket_close(client);

  // A socket without an attempt has nothing to poll.
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tcp_socket_open_ex(&client));
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, jh_tcp_socket_connect_poll(client));
  hal_tcp_socket_close(client);
}

void test_tcp_listener_address_in_use_and_rebind_after_close(void) {
  uint16_t port = 0u;
  hal_tcp_listener_t listener = open_listener(&port);
  const hal_net_endpoint_t local = loopback(port);

  hal_tcp_listener_t busy = NULL;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tcp_listener_open_ex(&busy));
  TEST_ASSERT_EQUAL_INT(HAL_EBUSY, hal_tcp_listener_bind_ex(busy, &local));
  hal_tcp_listener_close(busy);

  // A tool that restarts its server binds the same port again at once, while
  // the server side of a connection it closed first is still in TIME_WAIT.
  hal_tcp_socket_t client = connect_client(port);
  hal_tcp_socket_t server = NULL;
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tcp_listener_accept_ex(listener, NULL, kWaitMs, &server));
  hal_tcp_socket_close(server);
  hal_tcp_socket_close(client);
  hal_tcp_listener_close(listener);

  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tcp_listener_open_ex(&listener));
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tcp_listener_bind_ex(listener, &local));
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tcp_listener_listen_ex(listener, 2u));
  hal_tcp_listener_close(listener);
}

// The pool has a place for every socket that the limits allow at once.
void test_every_allowed_socket_can_be_open_at_once(void) {
  hal_tcp_socket_t sockets[HAL_TCP_SOCKET_MAX_INSTANCES] = {};
  hal_tcp_listener_t listeners[HAL_TCP_LISTENER_MAX_INSTANCES] = {};
  hal_udp_socket_t datagrams[HAL_UDP_SOCKET_MAX_INSTANCES] = {};
  for (hal_tcp_socket_t &socket : sockets) {
    TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tcp_socket_open_ex(&socket));
  }
  for (hal_tcp_listener_t &listener : listeners) {
    TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tcp_listener_open_ex(&listener));
  }
  for (hal_udp_socket_t &datagram : datagrams) {
    TEST_ASSERT_EQUAL_INT(HAL_OK, hal_udp_socket_open_ex(&datagram));
  }
  hal_tcp_socket_t extra = NULL;
  TEST_ASSERT_EQUAL_INT(HAL_ENOMEM, hal_tcp_socket_open_ex(&extra));
  TEST_ASSERT_NULL(extra);
  for (hal_tcp_socket_t socket : sockets) {
    hal_tcp_socket_close(socket);
  }
  for (hal_tcp_listener_t listener : listeners) {
    hal_tcp_listener_close(listener);
  }
  for (hal_udp_socket_t datagram : datagrams) {
    hal_udp_socket_close(datagram);
  }
}

void test_udp_datagram_round_trip_reports_sender(void) {
  hal_udp_socket_t first = NULL;
  hal_udp_socket_t second = NULL;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_udp_socket_open_ex(&first));
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_udp_socket_open_ex(&second));
  const uint16_t second_port = bind_udp_socket(second);
  const hal_net_endpoint_t destination = loopback(second_port);
  check_host_udp_failed_bind(first, &destination);
  const uint16_t first_port = bind_udp_socket(first);

  size_t sent = 0u;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_udp_socket_sendto_ex(first, "probe", 5u,
                                                         &destination, &sent));
  TEST_ASSERT_EQUAL_UINT(5u, sent);

  char buffer[16] = {};
  hal_net_endpoint_t sender = {};
  size_t received = 0u;
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_udp_socket_recvfrom_ex(second, buffer, sizeof(buffer),
                                         &sender, kWaitMs, &received));
  TEST_ASSERT_EQUAL_UINT(5u, received);
  TEST_ASSERT_EQUAL_MEMORY("probe", buffer, 5u);
  TEST_ASSERT_EQUAL_UINT16(first_port, sender.port);
  TEST_ASSERT_EQUAL_UINT8(127u, sender.addr[0]);

  TEST_ASSERT_EQUAL_INT(
      HAL_ETIMEOUT, hal_udp_socket_recvfrom_ex(second, buffer, sizeof(buffer),
                                               &sender, 50u, &received));

  // A datagram longer than the buffer arrives truncated and is consumed.
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_udp_socket_sendto_ex(first, "123456789", 9u,
                                                         &destination, &sent));
  char small[4] = {};
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_udp_socket_recvfrom_ex(second, small, sizeof(small), &sender,
                                         kWaitMs, &received));
  TEST_ASSERT_EQUAL_UINT(sizeof(small), received);
  TEST_ASSERT_EQUAL_MEMORY("1234", small, sizeof(small));
  TEST_ASSERT_EQUAL_UINT16(first_port, sender.port);
  TEST_ASSERT_EQUAL_INT(HAL_ETIMEOUT,
                        hal_udp_socket_recvfrom_ex(second, small, sizeof(small),
                                                   &sender, 50u, &received));
  check_host_udp_broadcast(first, &destination);
  hal_udp_socket_close(second);
  check_host_udp_unreachable_peer(first, &destination);
  hal_udp_socket_close(first);
}

void test_resolver_handles_names_literals_and_capacity(void) {
  hal_net_endpoint_t results[8] = {};
  size_t count = 0u;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_net_resolve_ex("localhost", HAL_NET_AF_INET,
                                                   results, 8u, &count));
  TEST_ASSERT_TRUE(count >= 1u);
  const uint8_t loopback_address[HAL_NET_IPV4_ADDR_LEN] = {127u, 0u, 0u, 1u};
  bool found = false;
  for (size_t index = 0u; index < count; ++index) {
    TEST_ASSERT_EQUAL_INT(HAL_NET_AF_INET, results[index].family);
    TEST_ASSERT_EQUAL_UINT16(0u, results[index].port);
    found = found || memcmp(results[index].addr, loopback_address,
                            HAL_NET_IPV4_ADDR_LEN) == 0;
    // One entry per address: not one per socket type and not one per
    // duplicate hosts-database line (GitHub runners list localhost twice).
    for (size_t other = 0u; other < index; ++other) {
      TEST_ASSERT_TRUE(memcmp(results[index].addr, results[other].addr,
                              HAL_NET_IPV4_ADDR_LEN) != 0);
    }
  }
  TEST_ASSERT_TRUE(found);

  // Too small a result array reports the needed capacity.
  size_t needed = 0u;
  TEST_ASSERT_EQUAL_INT(
      HAL_EOVERFLOW,
      hal_net_resolve_ex("localhost", HAL_NET_AF_INET, NULL, 0u, &needed));
  TEST_ASSERT_EQUAL_UINT(count, needed);

  // IPv6 literals parse without a lookup on the host backend.
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_net_resolve_ex("::1", HAL_NET_AF_INET6, results, 1u, &count));
  TEST_ASSERT_EQUAL_UINT(1u, count);
  TEST_ASSERT_EQUAL_INT(HAL_NET_AF_INET6, results[0].family);
  TEST_ASSERT_EQUAL_UINT8(1u, results[0].addr[15]);

  // An unknown name is absent, or the resolver is offline; never success.
  const hal_status_t unknown = hal_net_resolve_ex(
      "jaszczurhal-host-test.invalid", HAL_NET_AF_UNSPEC, results, 8u, &count);
  TEST_ASSERT_TRUE_MESSAGE(unknown == HAL_ENOENT || unknown == HAL_EAGAIN,
                           hal_status_to_string(unknown));
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_net_resolve_ex("", HAL_NET_AF_UNSPEC,
                                                       results, 8u, &count));
}

namespace {

// The host backend holds this many lookups that do not wait.
constexpr size_t kPendingLookups = 4u;

// Poll a started lookup until it ends. HAL_EAGAIN: it outlived kWaitMs and
// was given up.
hal_status_t finish_lookup(void *request, hal_net_endpoint_t *results,
                           size_t capacity, size_t *out_count) {
  const Clock::time_point start = Clock::now();
  hal_status_t status =
      jh_net_resolve_poll(request, results, capacity, out_count);
  while (status == HAL_EAGAIN && elapsed_ms(start) < kWaitMs) {
    hal_delay_ms(1u);
    status = jh_net_resolve_poll(request, results, capacity, out_count);
  }
  if (status == HAL_EAGAIN) {
    jh_net_resolve_cancel(request);
  }
  return status;
}

// Start a lookup, waiting up to kWaitMs for a free place.
hal_status_t start_lookup_when_free(const char *name, void **out_request) {
  const Clock::time_point start = Clock::now();
  size_t count = 0u;
  hal_status_t status = jh_net_resolve_start(name, HAL_NET_AF_INET, nullptr, 0u,
                                             &count, out_request);
  while (status == HAL_EBUSY && elapsed_ms(start) < kWaitMs) {
    hal_delay_ms(1u);
    status = jh_net_resolve_start(name, HAL_NET_AF_INET, nullptr, 0u, &count,
                                  out_request);
  }
  return status;
}

} // namespace

// First of the lookups in steps: their lock does not exist yet.
void test_resolver_start_without_its_lock_reports_no_memory(void) {
  size_t count = 0u;
  void *request = &count;
  hal_mock_mutex_fail_next_create(true);
  const hal_status_t status = jh_net_resolve_start(
      "localhost", HAL_NET_AF_INET, nullptr, 0u, &count, &request);
  // Clear the fault in case nothing took it.
  hal_mock_mutex_fail_next_create(false);
  TEST_ASSERT_EQUAL_INT(HAL_ENOMEM, status);
  TEST_ASSERT_NULL(request);
}

// The facade checks the arguments of a poll itself; a caller of the backend
// reaches its own check, which ends the lookup like every other failure.
void test_resolver_backend_poll_with_bad_arguments_ends_the_lookup(void) {
  const jh_network_resolver_ops_t *resolver =
      jh_network_backend_selected()->resolver;
  hal_net_endpoint_t results[8] = {};
  size_t count = 0u;
  for (size_t attempt = 0u; attempt < kPendingLookups; ++attempt) {
    void *request = nullptr;
    hal_status_t status = HAL_EBUSY;
    const Clock::time_point start = Clock::now();
    while (status == HAL_EBUSY && elapsed_ms(start) < kWaitMs) {
      status = resolver->resolve_start("localhost", HAL_NET_AF_INET, results,
                                       8u, &count, &request);
    }
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, status);
    count = 99u;
    TEST_ASSERT_EQUAL_INT(HAL_EINVAL,
                          resolver->resolve_poll(request, nullptr, 8u, &count));
    TEST_ASSERT_EQUAL_UINT(0u, count);
    TEST_ASSERT_EQUAL_INT(HAL_EINVAL,
                          resolver->resolve_poll(request, results, 8u, &count));
  }
  // No place stayed behind: all of them can be taken again.
  void *requests[kPendingLookups] = {};
  for (void *&request : requests) {
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN,
                          start_lookup_when_free("localhost", &request));
  }
  for (void *request : requests) {
    TEST_ASSERT_EQUAL_INT(HAL_OK, finish_lookup(request, results, 8u, &count));
  }
}

void test_resolver_steps_give_the_answer_of_the_waiting_lookup(void) {
  hal_net_endpoint_t waited[8] = {};
  size_t waited_count = 0u;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_net_resolve_ex("localhost", HAL_NET_AF_INET,
                                                   waited, 8u, &waited_count));

  // A name never ends in the start: a worker thread asks the system.
  hal_net_endpoint_t results[8] = {};
  size_t count = 99u;
  void *request = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN,
                        jh_net_resolve_start("localhost", HAL_NET_AF_INET,
                                             results, 8u, &count, &request));
  TEST_ASSERT_NOT_NULL(request);
  TEST_ASSERT_EQUAL_UINT(0u, count);
  TEST_ASSERT_EQUAL_INT(HAL_OK, finish_lookup(request, results, 8u, &count));
  TEST_ASSERT_EQUAL_UINT(waited_count, count);
  for (size_t index = 0u; index < count; ++index) {
    TEST_ASSERT_TRUE(jb_net_same_address(&waited[index], &results[index]));
    TEST_ASSERT_EQUAL_UINT16(0u, results[index].port);
  }
  // The answer released the request.
  count = 99u;
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL,
                        jh_net_resolve_poll(request, results, 8u, &count));
  TEST_ASSERT_EQUAL_UINT(0u, count);

  // Too small a result array reports the needed capacity and ends the lookup.
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN,
                        jh_net_resolve_start("localhost", HAL_NET_AF_INET,
                                             nullptr, 0u, &count, &request));
  TEST_ASSERT_EQUAL_INT(HAL_EOVERFLOW,
                        finish_lookup(request, nullptr, 0u, &count));
  TEST_ASSERT_EQUAL_UINT(waited_count, count);
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL,
                        jh_net_resolve_poll(request, nullptr, 0u, &count));

  // An address literal still ends in the start and leaves no request.
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        jh_net_resolve_start("127.0.0.1", HAL_NET_AF_INET,
                                             results, 8u, &count, &request));
  TEST_ASSERT_NULL(request);
  TEST_ASSERT_EQUAL_UINT(1u, count);

  // A name too long for the DNS is unknown without a lookup.
  char long_name[300];
  memset(long_name, 'a', sizeof(long_name) - 1u);
  long_name[sizeof(long_name) - 1u] = '\0';
  TEST_ASSERT_EQUAL_INT(HAL_ENOENT,
                        jh_net_resolve_start(long_name, HAL_NET_AF_INET,
                                             results, 8u, &count, &request));
  TEST_ASSERT_NULL(request);

  // Something that is not a request.
  count = 99u;
  TEST_ASSERT_EQUAL_INT(
      HAL_EINVAL, jh_net_resolve_poll(&waited_count, results, 8u, &count));
  TEST_ASSERT_EQUAL_UINT(0u, count);
  jh_net_resolve_cancel(&waited_count);
}

void test_resolver_holds_a_bounded_number_of_lookups(void) {
  void *requests[kPendingLookups] = {};
  for (void *&request : requests) {
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN,
                          start_lookup_when_free("localhost", &request));
    TEST_ASSERT_NOT_NULL(request);
  }
  // A finished lookup keeps its place until it is polled or given up.
  size_t count = 0u;
  void *extra = &count;
  TEST_ASSERT_EQUAL_INT(HAL_EBUSY,
                        jh_net_resolve_start("localhost", HAL_NET_AF_INET,
                                             nullptr, 0u, &count, &extra));
  TEST_ASSERT_NULL(extra);

  // Long enough for a name from the hosts file; the lookups are then given
  // up after their answer, which frees the places.
  hal_delay_ms(300u);
  for (void *request : requests) {
    jh_net_resolve_cancel(request);
  }
  for (void *&request : requests) {
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN,
                          start_lookup_when_free("localhost", &request));
  }
  hal_net_endpoint_t results[8] = {};
  for (void *request : requests) {
    TEST_ASSERT_EQUAL_INT(HAL_OK, finish_lookup(request, results, 8u, &count));
  }
}

#if defined(JH_TEST_WRAPPED_SYSTEM_CALLS)
namespace {

// Names the wrapped getaddrinfo() answers itself. The held name answers only
// once the gate opens, like a system resolver waiting for a DNS server.
const char kHeldName[] = "held.jaszczurhal-host-test.invalid";
const char kRetryName[] = "retry.jaszczurhal-host-test.invalid";
const char kManyName[] = "many.jaszczurhal-host-test.invalid";
const char kSomeName[] = "some.jaszczurhal-host-test.invalid";
// As many addresses as a lookup that does not wait holds, and one more.
constexpr size_t kSomeAddresses = JH_NET_RESOLVE_MAX_RESULTS;
constexpr size_t kManyAddresses = kSomeAddresses + 1u;
// A lookup that waits for the held name fails its test after this time
// instead of hanging.
constexpr uint32_t kHeldLimitMs = 10000u;

std::atomic<bool> s_resolver_gate_open{true};
std::atomic<bool> s_thread_start_fails{false};
// The queue length that listen() got last.
int s_backlog;
addrinfo s_many_nodes[kManyAddresses];
sockaddr_in s_many_addresses[kManyAddresses];

addrinfo *many_addresses(size_t count) {
  for (size_t index = 0u; index < count; ++index) {
    s_many_addresses[index] = {};
    s_many_addresses[index].sin_family = AF_INET;
    // 192.0.2.1 and up, of the documentation range.
    s_many_addresses[index].sin_addr.s_addr =
        htonl(0xC0000201u + static_cast<uint32_t>(index));
    s_many_nodes[index] = {};
    s_many_nodes[index].ai_family = AF_INET;
    s_many_nodes[index].ai_socktype = SOCK_STREAM;
    s_many_nodes[index].ai_addrlen = sizeof(s_many_addresses[index]);
    s_many_nodes[index].ai_addr =
        reinterpret_cast<sockaddr *>(&s_many_addresses[index]);
    s_many_nodes[index].ai_next =
        index + 1u < count ? &s_many_nodes[index + 1u] : nullptr;
  }
  return s_many_nodes;
}

} // namespace

extern "C" int __real_getaddrinfo(const char *node, const char *service,
                                  const addrinfo *hints, addrinfo **result);
extern "C" void __real_freeaddrinfo(addrinfo *result);

extern "C" int __wrap_getaddrinfo(const char *node, const char *service,
                                  const addrinfo *hints, addrinfo **result) {
  if (node != nullptr && strcmp(node, kHeldName) == 0) {
    const Clock::time_point start = Clock::now();
    while (!s_resolver_gate_open.load() && elapsed_ms(start) < kHeldLimitMs) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return EAI_NONAME;
  }
  if (node != nullptr && strcmp(node, kRetryName) == 0) {
    return EAI_AGAIN;
  }
  if (node != nullptr && strcmp(node, kManyName) == 0) {
    *result = many_addresses(kManyAddresses);
    return 0;
  }
  if (node != nullptr && strcmp(node, kSomeName) == 0) {
    *result = many_addresses(kSomeAddresses);
    return 0;
  }
  return __real_getaddrinfo(node, service, hints, result);
}

extern "C" void __wrap_freeaddrinfo(addrinfo *result) {
  if (result != s_many_nodes) {
    __real_freeaddrinfo(result);
  }
}

extern "C" hal_status_t
__real_jb_thread_start(jb_thread_t *thread, jb_thread_fn entry, void *context);

extern "C" hal_status_t
__wrap_jb_thread_start(jb_thread_t *thread, jb_thread_fn entry, void *context) {
  return s_thread_start_fails.load()
             ? HAL_EAGAIN
             : __real_jb_thread_start(thread, entry, context);
}

extern "C" int __real_listen(int descriptor, int backlog);

extern "C" int __wrap_listen(int descriptor, int backlog) {
  s_backlog = backlog;
  return __real_listen(descriptor, backlog);
}

void test_listener_backlog_is_limited(void) {
  uint16_t port = 0u;
  hal_tcp_listener_t listener = open_listener(&port);
  TEST_ASSERT_EQUAL_INT(2, s_backlog);
  TEST_ASSERT_EQUAL_INT(
      HAL_OK,
      hal_tcp_listener_listen_ex(listener, HAL_TCP_LISTENER_BACKLOG_MAX + 1u));
  TEST_ASSERT_EQUAL_INT(HAL_TCP_LISTENER_BACKLOG_MAX, s_backlog);
  hal_tcp_listener_close(listener);
}

void test_resolver_start_does_not_wait_for_the_system_resolver(void) {
  hal_net_endpoint_t results[8] = {};
  size_t count = 0u;
  void *request = nullptr;
  s_resolver_gate_open = false;
  const Clock::time_point start = Clock::now();
  const hal_status_t started = jh_net_resolve_start(
      kHeldName, HAL_NET_AF_INET, results, 8u, &count, &request);
  const uint32_t start_ms = elapsed_ms(start);
  const hal_status_t held = jh_net_resolve_poll(request, results, 8u, &count);
  // Open the gate before any assertion can leave the test.
  s_resolver_gate_open = true;

  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, started);
  TEST_ASSERT_LESS_THAN_UINT32(kWaitMs, start_ms);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, held);
  // The resolver answered: it does not know the name.
  TEST_ASSERT_EQUAL_INT(HAL_ENOENT,
                        finish_lookup(request, results, 8u, &count));
  TEST_ASSERT_EQUAL_UINT(0u, count);
}

void test_resolver_place_of_a_lookup_given_up_returns_with_the_answer(void) {
  void *requests[kPendingLookups] = {};
  hal_status_t started[kPendingLookups] = {};
  size_t count = 0u;
  void *extra = nullptr;
  s_resolver_gate_open = false;
  for (size_t index = 0u; index < kPendingLookups; ++index) {
    started[index] = jh_net_resolve_start(kHeldName, HAL_NET_AF_INET, nullptr,
                                          0u, &count, &requests[index]);
  }
  for (void *request : requests) {
    jh_net_resolve_cancel(request);
  }
  // getaddrinfo() cannot be interrupted, so the places stay taken while it
  // runs, and a request given up is no request any more.
  const hal_status_t while_held = jh_net_resolve_start(
      kHeldName, HAL_NET_AF_INET, nullptr, 0u, &count, &extra);
  const hal_status_t given_up =
      jh_net_resolve_poll(requests[0], nullptr, 0u, &count);
  s_resolver_gate_open = true;

  for (const hal_status_t status : started) {
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, status);
  }
  TEST_ASSERT_EQUAL_INT(HAL_EBUSY, while_held);
  TEST_ASSERT_NULL(extra);
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, given_up);
  // Every place returns once its thread has the answer.
  for (void *&request : requests) {
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN,
                          start_lookup_when_free(kHeldName, &request));
  }
  for (void *request : requests) {
    TEST_ASSERT_EQUAL_INT(HAL_ENOENT,
                          finish_lookup(request, nullptr, 0u, &count));
  }
}

void test_resolver_start_without_a_thread_keeps_its_place_free(void) {
  size_t count = 0u;
  void *request = &count;
  s_thread_start_fails = true;
  const hal_status_t started = jh_net_resolve_start(
      "localhost", HAL_NET_AF_INET, nullptr, 0u, &count, &request);
  s_thread_start_fails = false;
  // HAL_EAGAIN would name a pending lookup, and there is none.
  TEST_ASSERT_EQUAL_INT(HAL_EBUSY, started);
  TEST_ASSERT_NULL(request);

  void *requests[kPendingLookups] = {};
  for (void *&pending : requests) {
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN,
                          start_lookup_when_free("localhost", &pending));
  }
  for (void *pending : requests) {
    TEST_ASSERT_EQUAL_INT(HAL_EOVERFLOW,
                          finish_lookup(pending, nullptr, 0u, &count));
  }
}

void test_resolver_steps_report_a_temporary_failure_and_the_address_limit(
    void) {
  hal_net_endpoint_t results[32] = {};
  size_t count = 0u;
  void *request = nullptr;
  // HAL_EAGAIN from a poll means a pending lookup, so a temporary failure of
  // the resolver ends the lookup with another status.
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN,
                        jh_net_resolve_start(kRetryName, HAL_NET_AF_INET,
                                             results, 32u, &count, &request));
  TEST_ASSERT_EQUAL_INT(HAL_EIO, finish_lookup(request, results, 32u, &count));

  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN,
                        jh_net_resolve_start(kSomeName, HAL_NET_AF_INET,
                                             results, 32u, &count, &request));
  TEST_ASSERT_EQUAL_INT(HAL_OK, finish_lookup(request, results, 32u, &count));
  TEST_ASSERT_EQUAL_UINT(kSomeAddresses, count);

  // The waiting lookup returns every address; one that does not wait reports
  // how many the name has.
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_net_resolve_ex(kManyName, HAL_NET_AF_INET,
                                                   results, 32u, &count));
  TEST_ASSERT_EQUAL_UINT(kManyAddresses, count);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN,
                        jh_net_resolve_start(kManyName, HAL_NET_AF_INET,
                                             results, 32u, &count, &request));
  TEST_ASSERT_EQUAL_INT(HAL_EOVERFLOW,
                        finish_lookup(request, results, 32u, &count));
  TEST_ASSERT_EQUAL_UINT(kManyAddresses, count);
}

void test_a_name_with_several_addresses_gives_its_first_one(void) {
  uint8_t address[HAL_NET_IPV4_ADDR_LEN] = {};
  const uint8_t expected[HAL_NET_IPV4_ADDR_LEN] = {192u, 0u, 2u, 1u};
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_net_resolve_ipv4_ex(kSomeName, address));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, address, sizeof(address));

  const uint8_t none[HAL_NET_IPV4_ADDR_LEN] = {};
  TEST_ASSERT_EQUAL_INT(HAL_EOVERFLOW,
                        hal_net_resolve_ipv4_ex(kManyName, address));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(none, address, sizeof(address));
}
#endif

uint16_t start_ping_server(void) {
  TEST_ASSERT_EQUAL_INT(
      HAL_OK,
      hal_http_server_route(HAL_HTTP_METHOD_GET, "/ping", pong_handler, NULL));
  return start_http_server();
}

// Connect a client and wait for the answer to its request.
hal_tcp_socket_t open_ping_client(uint16_t port) {
  hal_tcp_socket_t client = connect_client(port);
  send_all(client, "GET /ping HTTP/1.1\r\nHost: local\r\n\r\n");
  char response[512];
  TEST_ASSERT_TRUE(
      receive_until(client, "pong", response, sizeof(response), NULL));
  TEST_ASSERT_EQUAL_INT(0, strncmp(response, "HTTP/1.1 200 OK\r\n", 17));
  return client;
}

void test_http_server_answers_on_loopback_address(void) {
  hal_tcp_socket_close(open_ping_client(start_ping_server()));
  hal_http_server_stop();

  // The port of a running listener is in use.
  hal_tcp_listener_t listener = NULL;
  uint16_t busy_port = 0u;
  listener = open_listener(&busy_port);
  const hal_net_endpoint_t busy = loopback(busy_port);
  TEST_ASSERT_EQUAL_INT(HAL_EBUSY, hal_http_server_start_ex(&busy));
  TEST_ASSERT_FALSE(hal_http_server_is_running());
  hal_tcp_listener_close(listener);
}

// Take all places of a server but one with silent clients, then leave a
// connection in its queue that the client has already ended. It takes no
// place, so the next client gets the last one.
template <size_t kPlaces>
void check_ended_connection_is_skipped(
    uint16_t port, hal_tcp_socket_t (*open_client)(uint16_t)) {
  hal_tcp_socket_t silent[kPlaces] = {};
  for (size_t index = 0u; index + 1u < kPlaces; ++index) {
    silent[index] = connect_client(port);
    settle_servers();
  }
  hal_tcp_socket_close(connect_client(port));
  hal_delay_ms(kSettleMs);
  hal_tcp_socket_close(open_client(port));
  for (hal_tcp_socket_t socket : silent) {
    hal_tcp_socket_close(socket);
  }
}

void test_http_server_serves_a_client_behind_an_ended_connection(void) {
  check_ended_connection_is_skipped<HAL_HTTP_SERVER_MAX_CLIENTS>(
      start_ping_server(), open_ping_client);
}

void test_websocket_server_serves_a_client_behind_an_ended_connection(void) {
  check_ended_connection_is_skipped<HAL_WEBSOCKET_MAX_CLIENTS>(
      start_websocket_server("/ws"), open_websocket_client);
}

void test_websocket_broadcast_reaches_loopback_client(void) {
  const uint16_t port = start_websocket_server("/ws");
  hal_tcp_socket_t client = open_websocket_client(port);

  size_t sent_count = 0u;
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        hal_websocket_broadcast_text("hello", &sent_count));
  TEST_ASSERT_EQUAL_UINT(1u, sent_count);
  const char frame[] = {'\x81', '\x05', 'h', 'e', 'l', 'l', 'o'};
  uint8_t received[16] = {};
  size_t total = 0u;
  const Clock::time_point start = Clock::now();
  while (total < sizeof(frame) && elapsed_ms(start) < kWaitMs) {
    hal_websocket_server_poll();
    size_t chunk = 0u;
    const hal_status_t status = hal_tcp_socket_recv_ex(
        client, received + total, sizeof(received) - total, 10u, &chunk);
    TEST_ASSERT_TRUE_MESSAGE(status == HAL_OK || status == HAL_ETIMEOUT,
                             hal_status_to_string(status));
    total += chunk;
  }
  TEST_ASSERT_EQUAL_UINT(sizeof(frame), total);
  TEST_ASSERT_EQUAL_MEMORY(frame, received, sizeof(frame));
  hal_tcp_socket_close(client);
}

void test_websocket_server_drops_a_client_whose_tcp_closes(void) {
  const uint16_t port = start_websocket_server("/ws");
  hal_tcp_socket_t client = open_websocket_client(port);

  // The peer closes TCP without a Close frame while the server has nothing to
  // send; polling alone must free the client slot.
  hal_tcp_socket_close(client);
  const Clock::time_point start = Clock::now();
  while (hal_websocket_client_count() > 0u && elapsed_ms(start) < kWaitMs) {
    hal_websocket_server_poll();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  TEST_ASSERT_EQUAL_UINT(0u, hal_websocket_client_count());
}

// A network teardown ends waits that other threads are blocked in, also
// where shutdown() does not wake the waiter (UDP), instead of leaving them
// blocked on a handle that is no longer valid.
void test_teardown_ends_blocked_waits_in_other_threads(void) {
  hal_udp_socket_t udp = NULL;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_udp_socket_open_ex(&udp));
  (void)bind_udp_socket(udp);
  hal_tcp_listener_t listener = NULL;
  hal_tcp_socket_t client = NULL;
  hal_tcp_socket_t server = NULL;
  connected_pair(&listener, &client, &server);

  constexpr int kWaits = 3;
  std::atomic<int> statuses[kWaits];
  for (std::atomic<int> &status : statuses) {
    status.store(HAL_NONE);
  }
  std::atomic<int> started{0};
  std::thread waits[kWaits] = {
      std::thread([&] {
        char buffer[8];
        hal_net_endpoint_t sender = {};
        size_t received = 0u;
        ++started;
        statuses[0].store(
            hal_udp_socket_recvfrom_ex(udp, buffer, sizeof(buffer), &sender,
                                       HAL_NET_TIMEOUT_FOREVER, &received));
      }),
      std::thread([&] {
        char buffer[8];
        size_t received = 0u;
        ++started;
        statuses[1].store(hal_tcp_socket_recv_ex(server, buffer, sizeof(buffer),
                                                 HAL_NET_TIMEOUT_FOREVER,
                                                 &received));
      }),
      std::thread([&] {
        hal_net_endpoint_t remote = {};
        hal_tcp_socket_t accepted = NULL;
        ++started;
        statuses[2].store(hal_tcp_listener_accept_ex(
            listener, &remote, HAL_NET_TIMEOUT_FOREVER, &accepted));
      }),
  };
  // A busy Windows starts the threads one after another.
  while (started.load() < kWaits) {
    hal_delay_ms(1u);
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  for (int index = 0; index < kWaits; ++index) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(HAL_NONE, statuses[index].load(),
                                  "a wait ended before the teardown");
  }
  const Clock::time_point down = Clock::now();
  TEST_ASSERT_EQUAL_INT(HAL_OK, jh_native_sockets_shutdown_all());
  for (std::thread &wait : waits) {
    wait.join();
  }
  TEST_ASSERT_LESS_THAN_UINT32(1000u, elapsed_ms(down));
  for (const std::atomic<int> &status : statuses) {
    TEST_ASSERT_EQUAL_INT(HAL_ECANCELED, status.load());
  }
  hal_tcp_socket_close(server);
  hal_tcp_socket_close(client);
  hal_tcp_listener_close(listener);
  hal_udp_socket_close(udp);
}

int main(void) {
  // Keep every result line when a test crashes the process.
  (void)setvbuf(stdout, NULL, _IONBF, 0);
  UNITY_BEGIN();
  RUN_TEST(test_closing_nothing_takes_no_memory);
  RUN_TEST(test_socket_without_the_lock_of_the_pool_reports_no_memory);
  RUN_TEST(test_host_backend_reports_os_link_and_dual_stack);
  RUN_TEST(test_hal_time_follows_the_host_clock);
  RUN_TEST(test_http_server_closes_a_silent_client_on_real_time);
  RUN_TEST(test_servers_answer_a_late_request_without_a_reset);
  RUN_TEST(test_tcp_round_trip_over_loopback);
  RUN_TEST(test_tcp_receive_waits_for_its_timeout);
  RUN_TEST(test_tcp_peer_close_reads_as_end_of_stream);
  RUN_TEST(test_tcp_shutdown_ends_both_sides_and_a_waiting_receive);
  RUN_TEST(test_tcp_connect_to_closed_port_is_refused);
  RUN_TEST(test_tcp_connect_in_steps_keeps_a_refusal);
  RUN_TEST(test_tcp_listener_address_in_use_and_rebind_after_close);
  RUN_TEST(test_every_allowed_socket_can_be_open_at_once);
  RUN_TEST(test_udp_datagram_round_trip_reports_sender);
  RUN_TEST(test_host_ipv4_interfaces);
  RUN_TEST(test_host_ipv4_entry_broadcast_address);
  RUN_TEST(test_resolver_handles_names_literals_and_capacity);
  RUN_TEST(test_resolver_start_without_its_lock_reports_no_memory);
  RUN_TEST(test_resolver_steps_give_the_answer_of_the_waiting_lookup);
  RUN_TEST(test_resolver_backend_poll_with_bad_arguments_ends_the_lookup);
  RUN_TEST(test_resolver_holds_a_bounded_number_of_lookups);
#if defined(JH_TEST_WRAPPED_SYSTEM_CALLS)
  RUN_TEST(test_listener_backlog_is_limited);
  RUN_TEST(test_resolver_start_does_not_wait_for_the_system_resolver);
  RUN_TEST(test_resolver_place_of_a_lookup_given_up_returns_with_the_answer);
  RUN_TEST(test_resolver_start_without_a_thread_keeps_its_place_free);
  RUN_TEST(
      test_resolver_steps_report_a_temporary_failure_and_the_address_limit);
  RUN_TEST(test_a_name_with_several_addresses_gives_its_first_one);
#endif
  RUN_TEST(test_http_server_answers_on_loopback_address);
  RUN_TEST(test_http_server_serves_a_client_behind_an_ended_connection);
  RUN_TEST(test_websocket_server_serves_a_client_behind_an_ended_connection);
  RUN_TEST(test_websocket_broadcast_reaches_loopback_client);
  RUN_TEST(test_websocket_server_drops_a_client_whose_tcp_closes);
  // Last: the teardown invalidates every open handle.
  RUN_TEST(test_teardown_ends_blocked_waits_in_other_threads);
  return UNITY_END();
}
