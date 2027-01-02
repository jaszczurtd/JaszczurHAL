#include "hal/impl/.mock/hal_mock.h"
#include "hal/network/websocket/hal_websocket.h"
#include "hal/system/hal_system.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace {

constexpr uint16_t port = 18081u;

void connect_client(uint8_t capacity) {
  hal_tcp_listener_t listener = hal_mock_tcp_listener_find_by_port(port);
  hal_net_endpoint_t remote = {};
  remote.family = HAL_NET_AF_INET;
  remote.addr_len = HAL_NET_IPV4_ADDR_LEN;
  remote.addr[0] = 127u;
  remote.addr[3] = 1u;
  remote.port = 50001u;
  if (!listener || !hal_mock_tcp_listener_inject_client(listener, &remote)) {
    return;
  }
  hal_websocket_server_poll();
  hal_tcp_socket_t socket = hal_mock_tcp_get_last_accepted_socket();
  if (socket && hal_tcp_socket_is_connected(socket)) {
    static const char request[] =
        "GET /ws HTTP/1.1\r\nHost: local\r\nUpgrade: websocket\r\n"
        "Connection: Upgrade\r\nSec-WebSocket-Key: "
        "dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n";
    hal_mock_tcp_inject_rx(socket, reinterpret_cast<const uint8_t *>(request),
                           sizeof(request) - 1u);
    hal_websocket_server_poll();
    (void)hal_mock_tcp_set_send_capacity(socket, capacity);
  }
}

void stop_on_disconnect(hal_websocket_client_t, uint16_t, void *) {
  hal_websocket_server_stop();
}

void step(uint8_t action) {
  switch (action & 7u) {
  case 0:
    (void)hal_websocket_server_start(port, "/ws");
    break;
  case 1:
    connect_client(action >> 3u);
    break;
  case 2:
    (void)hal_websocket_broadcast_text("message", nullptr);
    break;
  case 3:
    (void)hal_websocket_close(action >> 3u, 1000u);
    break;
  case 4:
    hal_mock_set_millis(hal_millis() + HAL_WEBSOCKET_FIRST_BYTE_TIMEOUT_MS);
    break;
  case 5:
    hal_websocket_server_stop();
    break;
  default:
    hal_websocket_server_poll();
    break;
  }
  if (hal_websocket_client_count() > HAL_WEBSOCKET_MAX_CLIENTS ||
      (!hal_websocket_server_is_running() && hal_websocket_client_count())) {
    std::abort();
  }
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  hal_mock_tcp_reset();
  hal_mock_set_millis(0u);
  hal_websocket_callbacks_t callbacks = {};
  if (size && (data[0] & 8u)) {
    callbacks.on_disconnect = stop_on_disconnect;
  }
  (void)hal_websocket_server_set_callbacks(&callbacks, nullptr);
  (void)hal_websocket_server_start(port, "/ws");
  for (size_t i = 0u; i < size && i < 128u; ++i) {
    step(data[i]);
  }
  hal_websocket_server_stop();
  (void)hal_websocket_server_set_callbacks(nullptr, nullptr);
  return 0;
}
