#include "hal/core/hal_target.h"
#if HAL_TARGET_IS_MOCK
#include "hal/core/hal_config.h"

/* The host backend uses the shared TCP facade over operating system sockets. */
#if defined(HAL_ENABLE_TCP) && !defined(HAL_NETWORK_BACKEND_HOST)

#include "hal/network/hal_tcp.h"
#include "hal/network/jh_net_address_utils.h"
#include "hal/network/jh_net_nonblocking.h"
#include "hal/network/jh_net_validation.h"
#include "hal/serial/hal_serial.h"
#include "hal/system/hal_system.h"
#include "hal_mock.h"

#include <string.h>

#define MOCK_TCP_PAYLOAD_BUF_SIZE 512u
#define MOCK_TCP_PENDING_RX_MAX 8u
#define MOCK_TCP_CONNECT_STATUS_MAX 8u

struct hal_tcp_socket_impl_t {
  bool in_use;
  bool connected;
  bool connecting;
  uint32_t connect_polls_left;
  hal_status_t connect_status;
  hal_net_endpoint_t remote_endpoint;

  uint8_t rx_payload[MOCK_TCP_PAYLOAD_BUF_SIZE];
  uint16_t rx_len;
  uint16_t rx_pos;
  uint16_t unread_len;

  uint8_t tx_payload[MOCK_TCP_PAYLOAD_BUF_SIZE];
  uint16_t tx_len;
  size_t send_capacity;
  hal_status_t send_status;
};

struct hal_tcp_listener_impl_t {
  bool in_use;
  bool bound;
  bool listening;
  hal_net_endpoint_t local_endpoint;
  uint8_t backlog;
  hal_net_endpoint_t pending[HAL_TCP_LISTENER_BACKLOG_MAX];
  bool pending_ended[HAL_TCP_LISTENER_BACKLOG_MAX];
  uint8_t pending_head;
  uint8_t pending_count;
};

static hal_tcp_socket_impl_t s_tcp_pool[HAL_TCP_SOCKET_MAX_INSTANCES];
static hal_tcp_listener_impl_t
    s_tcp_listener_pool[HAL_TCP_LISTENER_MAX_INSTANCES];
static bool s_connect_result = true;
static uint32_t s_connect_pending_polls = 0u;
static uint32_t s_connect_step_ms = 0u;
static hal_status_t s_connect_statuses[MOCK_TCP_CONNECT_STATUS_MAX];
static uint8_t s_connect_status_head = 0u;
static uint8_t s_connect_status_count = 0u;
static hal_tcp_socket_t s_last_accepted_socket = NULL;
static hal_tcp_socket_t s_last_opened_socket = NULL;
static uint8_t s_pending_rx_payloads[MOCK_TCP_PENDING_RX_MAX]
                                    [MOCK_TCP_PAYLOAD_BUF_SIZE];
static uint16_t s_pending_rx_lengths[MOCK_TCP_PENDING_RX_MAX];
static uint8_t s_pending_rx_head = 0u;
static uint8_t s_pending_rx_count = 0u;

static void reset_endpoint(hal_net_endpoint_t *endpoint) {
  if (!endpoint) {
    return;
  }
  memset(endpoint, 0, sizeof(*endpoint));
  endpoint->family = HAL_NET_AF_UNSPEC;
}

static hal_status_t validate_endpoint(const hal_net_endpoint_t *endpoint,
                                      bool allow_unspecified_address,
                                      const char *fn, const char *name) {
  return jh_net_validate_supported_endpoint_logged(
      endpoint, allow_unspecified_address, fn, name);
}

static uint8_t capped_backlog(uint8_t backlog) {
  if ((size_t)backlog > (size_t)HAL_TCP_LISTENER_BACKLOG_MAX) {
    return (uint8_t)HAL_TCP_LISTENER_BACKLOG_MAX;
  }
  return backlog;
}

static void reset_socket(hal_tcp_socket_impl_t *socket) {
  memset(socket, 0, sizeof(*socket));
  socket->send_capacity = SIZE_MAX;
  socket->send_status = HAL_OK;
  reset_endpoint(&socket->remote_endpoint);
}

static void reset_listener(hal_tcp_listener_impl_t *listener) {
  memset(listener, 0, sizeof(*listener));
  reset_endpoint(&listener->local_endpoint);
  for (size_t i = 0u; i < HAL_TCP_LISTENER_BACKLOG_MAX; ++i) {
    reset_endpoint(&listener->pending[i]);
  }
}

static bool is_valid_socket(hal_tcp_socket_t socket) {
  for (size_t i = 0u; i < HAL_TCP_SOCKET_MAX_INSTANCES; ++i) {
    if (socket == &s_tcp_pool[i] && s_tcp_pool[i].in_use) {
      return true;
    }
  }
  return false;
}

static bool is_pool_socket(hal_tcp_socket_t socket) {
  for (size_t i = 0u; i < HAL_TCP_SOCKET_MAX_INSTANCES; ++i) {
    if (socket == &s_tcp_pool[i]) {
      return true;
    }
  }
  return false;
}

static bool is_valid_listener(hal_tcp_listener_t listener) {
  for (size_t i = 0u; i < HAL_TCP_LISTENER_MAX_INSTANCES; ++i) {
    if (listener == &s_tcp_listener_pool[i] && s_tcp_listener_pool[i].in_use) {
      return true;
    }
  }
  return false;
}

static hal_tcp_socket_t allocate_socket(void) {
  for (size_t i = 0u; i < HAL_TCP_SOCKET_MAX_INSTANCES; ++i) {
    if (!s_tcp_pool[i].in_use) {
      reset_socket(&s_tcp_pool[i]);
      s_tcp_pool[i].in_use = true;
      return &s_tcp_pool[i];
    }
  }
  return NULL;
}

static int socket_read(hal_tcp_socket_impl_t *socket, uint8_t *buffer,
                       uint16_t max_len) {
  if (!socket->connected || max_len == 0u || socket->rx_pos >= socket->rx_len) {
    return 0;
  }

  const uint16_t available = (uint16_t)(socket->rx_len - socket->rx_pos);
  uint16_t to_copy = max_len;
  if (to_copy > available) {
    to_copy = available;
  }

  memcpy(buffer, socket->rx_payload + socket->rx_pos, to_copy);
  socket->rx_pos = (uint16_t)(socket->rx_pos + to_copy);

  if (socket->rx_pos >= socket->rx_len) {
    socket->rx_len = 0u;
    socket->rx_pos = 0u;
  }

  return (int)to_copy;
}

void hal_mock_tcp_reset(void) {
  for (size_t i = 0u; i < HAL_TCP_SOCKET_MAX_INSTANCES; ++i) {
    reset_socket(&s_tcp_pool[i]);
  }
  for (size_t i = 0u; i < HAL_TCP_LISTENER_MAX_INSTANCES; ++i) {
    reset_listener(&s_tcp_listener_pool[i]);
  }
  s_connect_result = true;
  s_connect_pending_polls = 0u;
  s_connect_step_ms = 0u;
  s_connect_status_head = 0u;
  s_connect_status_count = 0u;
  s_last_accepted_socket = NULL;
  s_last_opened_socket = NULL;
  s_pending_rx_head = 0u;
  s_pending_rx_count = 0u;
}

void hal_mock_tcp_set_connect_result(bool result) { s_connect_result = result; }

void hal_mock_tcp_set_connect_pending_polls(uint32_t polls) {
  s_connect_pending_polls = polls;
}

void hal_mock_tcp_set_connect_step_ms(uint32_t ms) { s_connect_step_ms = ms; }

bool hal_mock_tcp_queue_connect_status(hal_status_t status) {
  if (status == HAL_EAGAIN ||
      s_connect_status_count >= MOCK_TCP_CONNECT_STATUS_MAX) {
    return false;
  }
  const uint8_t tail =
      (uint8_t)((s_connect_status_head + s_connect_status_count) %
                MOCK_TCP_CONNECT_STATUS_MAX);
  s_connect_statuses[tail] = status;
  ++s_connect_status_count;
  return true;
}

static hal_status_t next_connect_status(void) {
  if (s_connect_status_count == 0u) {
    return s_connect_result ? HAL_OK : HAL_EIO;
  }
  const hal_status_t status = s_connect_statuses[s_connect_status_head];
  s_connect_status_head =
      (uint8_t)((s_connect_status_head + 1u) % MOCK_TCP_CONNECT_STATUS_MAX);
  --s_connect_status_count;
  return status;
}

static hal_status_t begin_connect(hal_tcp_socket_t socket,
                                  const hal_net_endpoint_t *remote) {
  const hal_status_t endpoint_status =
      validate_endpoint(remote, false, "hal_tcp_socket_connect", "remote");
  if (endpoint_status != HAL_OK) {
    return endpoint_status;
  }
  if (!is_valid_socket(socket)) {
    hal_derr("hal_tcp_socket_connect: socket handle is invalid");
    return HAL_EINVAL;
  }

  socket->connected = false;
  socket->connecting = false;
  socket->remote_endpoint = *remote;
  socket->rx_len = 0u;
  socket->rx_pos = 0u;
  socket->tx_len = 0u;
  return HAL_OK;
}

static hal_status_t finish_connect(hal_tcp_socket_t socket,
                                   hal_status_t status) {
  socket->connecting = false;
  if (status != HAL_OK) {
    return status;
  }
  socket->connected = true;
  if (s_pending_rx_count > 0u) {
    memcpy(socket->rx_payload, s_pending_rx_payloads[s_pending_rx_head],
           s_pending_rx_lengths[s_pending_rx_head]);
    socket->rx_len = s_pending_rx_lengths[s_pending_rx_head];
    s_pending_rx_head =
        (uint8_t)((s_pending_rx_head + 1u) % MOCK_TCP_PENDING_RX_MAX);
    --s_pending_rx_count;
  }
  return HAL_OK;
}

hal_status_t hal_tcp_socket_open_ex(hal_tcp_socket_t *out_socket) {
  if (!out_socket) {
    return HAL_EINVAL;
  }
  *out_socket = allocate_socket();
  if (!*out_socket) {
    hal_derr("hal_tcp_socket_open: socket pool exhausted");
    return HAL_ENOMEM;
  }
  s_last_opened_socket = *out_socket;
  return HAL_OK;
}

hal_tcp_socket_t hal_tcp_socket_open(void) {
  hal_tcp_socket_t socket = NULL;
  (void)hal_tcp_socket_open_ex(&socket);
  return socket;
}

hal_status_t hal_tcp_socket_connect_ex(hal_tcp_socket_t socket,
                                       const hal_net_endpoint_t *remote,
                                       uint32_t timeout_ms) {
  (void)timeout_ms;

  const hal_status_t status = begin_connect(socket, remote);
  return status == HAL_OK ? finish_connect(socket, next_connect_status())
                          : status;
}

hal_status_t jh_tcp_socket_connect_start(hal_tcp_socket_t socket,
                                         const hal_net_endpoint_t *remote) {
  const hal_status_t status = begin_connect(socket, remote);
  hal_delay_ms(s_connect_step_ms);
  if (status != HAL_OK) {
    return status;
  }
  socket->connect_status = next_connect_status();
  if (s_connect_pending_polls == 0u) {
    return finish_connect(socket, socket->connect_status);
  }
  socket->connecting = true;
  socket->connect_polls_left = s_connect_pending_polls;
  return HAL_EAGAIN;
}

hal_status_t jh_tcp_socket_connect_poll(hal_tcp_socket_t socket) {
  if (!is_valid_socket(socket)) {
    return HAL_EINVAL;
  }
  if (!socket->connecting) {
    return socket->connected ? HAL_OK : HAL_ESTATE;
  }
  hal_delay_ms(s_connect_step_ms);
  if (socket->connect_polls_left > 0u) {
    --socket->connect_polls_left;
    return HAL_EAGAIN;
  }
  return finish_connect(socket, socket->connect_status);
}

bool hal_tcp_socket_connect(hal_tcp_socket_t socket,
                            const hal_net_endpoint_t *remote,
                            uint32_t timeout_ms) {
  return hal_status_to_bool(
      hal_tcp_socket_connect_ex(socket, remote, timeout_ms));
}

hal_status_t hal_tcp_socket_send_ex(hal_tcp_socket_t socket, const void *data,
                                    size_t len, size_t *out_sent) {
  if (out_sent) {
    *out_sent = 0u;
  }
  if (!out_sent) {
    return HAL_EINVAL;
  }
  if (len > 0u && data == NULL) {
    hal_derr("hal_tcp_socket_send: data is NULL while len > 0");
    return HAL_EINVAL;
  }
  if (!is_valid_socket(socket)) {
    hal_derr("hal_tcp_socket_send: socket is invalid");
    return HAL_EINVAL;
  }
  if (!socket->connected) {
    hal_derr("hal_tcp_socket_send: socket is not connected");
    return HAL_ESTATE;
  }
  if (len == 0u) {
    return HAL_OK;
  }
  if (socket->send_status != HAL_OK) {
    return socket->send_status;
  }
  if (socket->send_capacity == 0u) {
    return HAL_EAGAIN;
  }

  size_t to_copy = len;
  if (to_copy > socket->send_capacity) {
    to_copy = socket->send_capacity;
  }
  if (to_copy > MOCK_TCP_PAYLOAD_BUF_SIZE) {
    to_copy = MOCK_TCP_PAYLOAD_BUF_SIZE;
  }

  if (to_copy > 0u) {
    memcpy(socket->tx_payload, data, to_copy);
  }
  socket->tx_len = (uint16_t)to_copy;
  if (socket->send_capacity != SIZE_MAX) {
    socket->send_capacity -= to_copy;
  }

  *out_sent = to_copy;
  return HAL_OK;
}

int hal_tcp_socket_send(hal_tcp_socket_t socket, const void *data, size_t len) {
  size_t sent = 0u;
  return hal_status_is_ok(hal_tcp_socket_send_ex(socket, data, len, &sent))
             ? (int)sent
             : -1;
}

hal_status_t hal_mock_tcp_set_send_capacity(hal_tcp_socket_t socket,
                                            size_t capacity) {
  if (!is_valid_socket(socket)) {
    return HAL_EINVAL;
  }
  socket->send_capacity = capacity;
  return HAL_OK;
}

hal_status_t hal_mock_tcp_set_send_status(hal_tcp_socket_t socket,
                                          hal_status_t status) {
  if (!is_valid_socket(socket)) {
    return HAL_EINVAL;
  }
  socket->send_status = status;
  return HAL_OK;
}

hal_status_t hal_tcp_socket_recv_ex(hal_tcp_socket_t socket, void *buffer,
                                    size_t max_len, uint32_t timeout_ms,
                                    size_t *out_received) {
  (void)timeout_ms;
  if (out_received) {
    *out_received = 0u;
  }
  if (!out_received) {
    return HAL_EINVAL;
  }
  if (max_len > 0u && buffer == NULL) {
    hal_derr("hal_tcp_socket_recv: buffer is NULL while max_len > 0");
    return HAL_EINVAL;
  }
  if (!is_valid_socket(socket)) {
    hal_derr("hal_tcp_socket_recv: socket is invalid");
    return HAL_EINVAL;
  }
  if (!socket->connected) {
    hal_derr("hal_tcp_socket_recv: socket is not connected");
    return HAL_ESTATE;
  }
  if (max_len == 0u) {
    return HAL_OK;
  }

  size_t read_max = max_len;
  if (read_max > 65535u) {
    read_max = 65535u;
  }
  *out_received =
      (size_t)socket_read(socket, (uint8_t *)buffer, (uint16_t)read_max);
  return HAL_OK;
}

int hal_tcp_socket_recv(hal_tcp_socket_t socket, void *buffer, size_t max_len,
                        uint32_t timeout_ms) {
  size_t received = 0u;
  return hal_status_is_ok(hal_tcp_socket_recv_ex(socket, buffer, max_len,
                                                 timeout_ms, &received))
             ? (int)received
             : -1;
}

bool hal_tcp_socket_can_recv(hal_tcp_socket_t socket) {
  return is_valid_socket(socket) && socket->connected &&
         socket->rx_pos < socket->rx_len;
}

bool hal_tcp_socket_can_send(hal_tcp_socket_t socket) {
  return is_valid_socket(socket) && socket->connected &&
         socket->send_capacity > 0u && socket->send_status == HAL_OK;
}

bool hal_tcp_socket_is_connected(hal_tcp_socket_t socket) {
  return is_valid_socket(socket) && socket->connected;
}

void hal_tcp_socket_shutdown(hal_tcp_socket_t socket) {
  if (!is_valid_socket(socket)) {
    return;
  }

  socket->connected = false;
  socket->rx_len = 0u;
  socket->rx_pos = 0u;
}

void hal_tcp_socket_close(hal_tcp_socket_t socket) {
  if (!is_pool_socket(socket)) {
    return;
  }

  socket->in_use = false;
  socket->connected = false;
  socket->unread_len = (uint16_t)(socket->rx_len - socket->rx_pos);
  socket->rx_len = 0u;
  socket->rx_pos = 0u;
  reset_endpoint(&socket->remote_endpoint);
}

hal_status_t hal_tcp_listener_open_ex(hal_tcp_listener_t *out_listener) {
  if (!out_listener) {
    return HAL_EINVAL;
  }
  *out_listener = NULL;
  for (size_t i = 0u; i < HAL_TCP_LISTENER_MAX_INSTANCES; ++i) {
    if (!s_tcp_listener_pool[i].in_use) {
      reset_listener(&s_tcp_listener_pool[i]);
      s_tcp_listener_pool[i].in_use = true;
      *out_listener = &s_tcp_listener_pool[i];
      return HAL_OK;
    }
  }

  hal_derr("hal_tcp_listener_open: listener pool exhausted");
  return HAL_ENOMEM;
}

hal_tcp_listener_t hal_tcp_listener_open(void) {
  hal_tcp_listener_t listener = NULL;
  (void)hal_tcp_listener_open_ex(&listener);
  return listener;
}

hal_status_t hal_tcp_listener_bind_ex(hal_tcp_listener_t listener,
                                      const hal_net_endpoint_t *local) {
  const hal_status_t endpoint_status =
      validate_endpoint(local, true, "hal_tcp_listener_bind", "local");
  if (endpoint_status != HAL_OK) {
    return endpoint_status;
  }
  if (!is_valid_listener(listener)) {
    hal_derr("hal_tcp_listener_bind: listener handle is invalid");
    return HAL_EINVAL;
  }

  listener->local_endpoint = *local;
  listener->bound = true;
  listener->listening = false;
  listener->pending_head = 0u;
  listener->pending_count = 0u;
  return HAL_OK;
}

bool hal_tcp_listener_bind(hal_tcp_listener_t listener,
                           const hal_net_endpoint_t *local) {
  return hal_status_to_bool(hal_tcp_listener_bind_ex(listener, local));
}

hal_status_t hal_tcp_listener_listen_ex(hal_tcp_listener_t listener,
                                        uint8_t backlog) {
  if (backlog == 0u) {
    hal_derr("hal_tcp_listener_listen: backlog must be > 0");
    return HAL_EINVAL;
  }
  if (!is_valid_listener(listener)) {
    hal_derr("hal_tcp_listener_listen: listener is invalid");
    return HAL_EINVAL;
  }
  if (!listener->bound) {
    hal_derr("hal_tcp_listener_listen: listener is not bound");
    return HAL_ESTATE;
  }

  listener->backlog = capped_backlog(backlog);
  listener->listening = true;
  listener->pending_head = 0u;
  listener->pending_count = 0u;
  return HAL_OK;
}

bool hal_tcp_listener_listen(hal_tcp_listener_t listener, uint8_t backlog) {
  return hal_status_to_bool(hal_tcp_listener_listen_ex(listener, backlog));
}

hal_status_t hal_tcp_listener_accept_ex(hal_tcp_listener_t listener,
                                        hal_net_endpoint_t *remote,
                                        uint32_t timeout_ms,
                                        hal_tcp_socket_t *out_socket) {
  (void)timeout_ms;
  if (out_socket) {
    *out_socket = NULL;
  }
  if (!out_socket || !is_valid_listener(listener)) {
    return HAL_EINVAL;
  }
  if (!listener->listening) {
    hal_derr("hal_tcp_listener_accept: listener is not listening");
    return HAL_ESTATE;
  }
  if (listener->pending_count == 0u) {
    return HAL_EAGAIN;
  }

  hal_tcp_socket_t socket = allocate_socket();
  if (!socket) {
    hal_derr("hal_tcp_listener_accept: socket pool exhausted");
    return HAL_ENOMEM;
  }

  const hal_net_endpoint_t pending_remote =
      listener->pending[listener->pending_head];
  socket->connected = !listener->pending_ended[listener->pending_head];
  listener->pending_head =
      (uint8_t)((listener->pending_head + 1u) % HAL_TCP_LISTENER_BACKLOG_MAX);
  listener->pending_count--;

  socket->remote_endpoint = pending_remote;
  s_last_accepted_socket = socket;
  if (remote) {
    *remote = pending_remote;
  }

  *out_socket = socket;
  return HAL_OK;
}

hal_tcp_socket_t hal_tcp_listener_accept(hal_tcp_listener_t listener,
                                         hal_net_endpoint_t *remote,
                                         uint32_t timeout_ms) {
  hal_tcp_socket_t socket = NULL;
  (void)hal_tcp_listener_accept_ex(listener, remote, timeout_ms, &socket);
  return socket;
}

bool hal_tcp_listener_can_accept(hal_tcp_listener_t listener) {
  return is_valid_listener(listener) && listener->listening &&
         listener->pending_count > 0u;
}

void hal_tcp_listener_close(hal_tcp_listener_t listener) {
  if (!is_valid_listener(listener)) {
    return;
  }
  reset_listener(listener);
}

void hal_mock_tcp_inject_rx(hal_tcp_socket_t socket, const uint8_t *payload,
                            uint16_t len) {
  if (!is_valid_socket(socket)) {
    return;
  }

  socket->rx_len = len;
  if (socket->rx_len > MOCK_TCP_PAYLOAD_BUF_SIZE) {
    socket->rx_len = MOCK_TCP_PAYLOAD_BUF_SIZE;
  }
  if (payload && socket->rx_len > 0u) {
    memcpy(socket->rx_payload, payload, socket->rx_len);
  }
  socket->rx_pos = 0u;
}

void hal_mock_tcp_set_next_rx(const uint8_t *payload, uint16_t len) {
  s_pending_rx_head = 0u;
  s_pending_rx_count = 0u;
  if (payload == NULL) {
    return;
  }
  (void)hal_mock_tcp_queue_next_rx(payload, len);
}

bool hal_mock_tcp_queue_next_rx(const uint8_t *payload, uint16_t len) {
  if (payload == NULL || s_pending_rx_count >= MOCK_TCP_PENDING_RX_MAX) {
    return false;
  }
  const uint8_t index = (uint8_t)((s_pending_rx_head + s_pending_rx_count) %
                                  MOCK_TCP_PENDING_RX_MAX);
  s_pending_rx_lengths[index] = len;
  if (s_pending_rx_lengths[index] > MOCK_TCP_PAYLOAD_BUF_SIZE) {
    s_pending_rx_lengths[index] = MOCK_TCP_PAYLOAD_BUF_SIZE;
  }
  if (s_pending_rx_lengths[index] > 0u) {
    memcpy(s_pending_rx_payloads[index], payload, s_pending_rx_lengths[index]);
  }
  ++s_pending_rx_count;
  return true;
}

const uint8_t *hal_mock_tcp_get_last_tx_payload(hal_tcp_socket_t socket) {
  if (!is_pool_socket(socket)) {
    return NULL;
  }
  return socket->tx_payload;
}

uint16_t hal_mock_tcp_get_last_tx_len(hal_tcp_socket_t socket) {
  if (!is_pool_socket(socket)) {
    return 0u;
  }
  return socket->tx_len;
}

uint16_t hal_mock_tcp_get_unread_len(hal_tcp_socket_t socket) {
  return is_pool_socket(socket) ? socket->unread_len : 0u;
}

bool hal_mock_tcp_get_remote_endpoint(hal_tcp_socket_t socket,
                                      hal_net_endpoint_t *out) {
  if (!is_valid_socket(socket) || !out) {
    return false;
  }
  *out = socket->remote_endpoint;
  return socket->remote_endpoint.family != HAL_NET_AF_UNSPEC;
}

static bool inject_client(hal_tcp_listener_t listener,
                          const hal_net_endpoint_t *remote, bool ended,
                          const char *fn) {
  if (validate_endpoint(remote, false, fn, "remote") != HAL_OK) {
    return false;
  }
  if (!is_valid_listener(listener) || !listener->listening) {
    return false;
  }
  if (listener->pending_count >= listener->backlog) {
    return false;
  }

  const uint8_t tail =
      (uint8_t)((listener->pending_head + listener->pending_count) %
                HAL_TCP_LISTENER_BACKLOG_MAX);
  listener->pending[tail] = *remote;
  listener->pending_ended[tail] = ended;
  listener->pending_count++;
  return true;
}

bool hal_mock_tcp_listener_inject_client(hal_tcp_listener_t listener,
                                         const hal_net_endpoint_t *remote) {
  return inject_client(listener, remote, false, __func__);
}

bool hal_mock_tcp_listener_inject_ended_client(
    hal_tcp_listener_t listener, const hal_net_endpoint_t *remote) {
  return inject_client(listener, remote, true, __func__);
}

uint16_t hal_mock_tcp_listener_get_local_port(hal_tcp_listener_t listener) {
  if (!is_valid_listener(listener)) {
    return 0u;
  }
  return listener->local_endpoint.port;
}

bool hal_mock_tcp_listener_get_local_endpoint(hal_tcp_listener_t listener,
                                              hal_net_endpoint_t *out) {
  if (!is_valid_listener(listener) || out == NULL) {
    return false;
  }
  *out = listener->local_endpoint;
  return true;
}

uint8_t hal_mock_tcp_listener_get_backlog(hal_tcp_listener_t listener) {
  if (!is_valid_listener(listener)) {
    return 0u;
  }
  return listener->backlog;
}

uint8_t hal_mock_tcp_listener_get_pending_count(hal_tcp_listener_t listener) {
  if (!is_valid_listener(listener)) {
    return 0u;
  }
  return listener->pending_count;
}

hal_tcp_listener_t hal_mock_tcp_listener_find_by_port(uint16_t local_port) {
  for (size_t i = 0u; i < HAL_TCP_LISTENER_MAX_INSTANCES; ++i) {
    if (s_tcp_listener_pool[i].in_use && s_tcp_listener_pool[i].bound &&
        s_tcp_listener_pool[i].local_endpoint.port == local_port) {
      return &s_tcp_listener_pool[i];
    }
  }
  return NULL;
}

hal_tcp_socket_t hal_mock_tcp_get_last_accepted_socket(void) {
  return s_last_accepted_socket;
}

hal_tcp_socket_t hal_mock_tcp_get_last_opened_socket(void) {
  return s_last_opened_socket;
}

#endif /* HAL_ENABLE_TCP */
#endif /* HAL_TARGET_IS_MOCK */
