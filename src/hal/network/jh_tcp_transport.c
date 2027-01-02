#include "hal/core/hal_config.h"

#if defined(HAL_ENABLE_HTTP_SERVER) || defined(HAL_ENABLE_WEBSOCKET)
#include "hal/network/hal_tcp.h"
#include "hal/network/jh_tcp_transport.h"
#include "hal/system/hal_system.h"

static hal_status_t transport_accept(void *context, void **out_connection,
                                     jb_net_endpoint_t *out_remote) {
  hal_tcp_listener_t listener = *(const hal_tcp_listener_t *)context;
  hal_tcp_socket_t socket = NULL;
  const hal_status_t status =
      hal_tcp_listener_accept_ex(listener, out_remote, 0u, &socket);
  *out_connection = socket;
  return status;
}

static hal_status_t transport_receive(void *context, void *connection,
                                      void *buffer, size_t capacity,
                                      size_t *out_length) {
  (void)context;
  return hal_tcp_socket_recv_ex((hal_tcp_socket_t)connection, buffer, capacity,
                                0u, out_length);
}

static hal_status_t transport_send(void *context, void *connection,
                                   const void *data, size_t length,
                                   size_t *out_sent) {
  (void)context;
  return hal_tcp_socket_send_ex((hal_tcp_socket_t)connection, data, length,
                                out_sent);
}

static bool transport_is_connected(void *context, void *connection) {
  (void)context;
  return hal_tcp_socket_is_connected((hal_tcp_socket_t)connection);
}

static void transport_close(void *context, void *connection) {
  (void)context;
  hal_tcp_socket_close((hal_tcp_socket_t)connection);
}

static uint32_t transport_now_ms(void *context) {
  (void)context;
  return hal_millis();
}

const jb_transport_t jh_tcp_transport = {
    .accept = transport_accept,
    .receive = transport_receive,
    .send = transport_send,
    .is_connected = transport_is_connected,
    .close = transport_close,
    .now_ms = transport_now_ms,
};
#endif
