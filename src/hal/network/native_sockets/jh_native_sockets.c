#include "hal/network/native_sockets/jh_native_sockets.h"

#if defined(HAL_ENABLE_NETWORK_CORE) &&                                        \
    (defined(HAL_NETWORK_BACKEND_ESP_IDF) ||                                   \
     defined(HAL_NETWORK_BACKEND_HOST))

#include "hal/core/hal_array.h"
#include "hal/core/hal_mutex_once.h"
#include "hal/system/hal_sync.h"
#include "hal/system/hal_system.h"

#include <jb/socket.h>
#if defined(HAL_NETWORK_BACKEND_HOST)
#include <jb/socket_host.h>
#endif

static hal_mutex_t s_pool_mutex;
static jb_socket_pool_t s_pool;

static void pool_lock(void *context) { hal_mutex_lock((hal_mutex_t)context); }

static void pool_unlock(void *context) {
  hal_mutex_unlock((hal_mutex_t)context);
}

static uint32_t pool_now_ms(void *context) {
  (void)context;
  return hal_millis();
}

static hal_status_t pool_ready(void *context) {
  (void)context;
  return jh_native_sockets_require_ready();
}

/* The first call prepares the pool, whichever task it comes from. */
static hal_status_t ensure_pool(void) {
  static const jb_socket_hooks_t hooks = {
      .lock = pool_lock,
      .unlock = pool_unlock,
      .now_ms = pool_now_ms,
      .ready = pool_ready,
  };
  static jb_socket_t sockets[HAL_TCP_SOCKET_MAX_INSTANCES +
                             HAL_TCP_LISTENER_MAX_INSTANCES +
                             HAL_UDP_SOCKET_MAX_INSTANCES];
  static bool prepared;
  hal_mutex_t mutex = jh_hal_mutex_try_create_once(&s_pool_mutex);
  if (mutex == NULL) {
    return HAL_ENOMEM;
  }
  hal_status_t status = HAL_OK;
  hal_mutex_lock(mutex);
  if (!prepared) {
    status =
        jb_socket_pool_init(&s_pool, sockets, COUNTOF(sockets), &hooks, mutex);
    prepared = status == HAL_OK;
  }
  hal_mutex_unlock(mutex);
  return status;
}

hal_status_t jh_native_sockets_initialize(void) { return ensure_pool(); }

hal_status_t jh_native_sockets_shutdown_all(void) {
  const hal_status_t status = ensure_pool();
  if (status == HAL_OK) {
    jb_socket_pool_shutdown(&s_pool);
  }
  return status;
}

#if defined(HAL_ENABLE_TCP) || defined(HAL_ENABLE_UDP)
typedef hal_status_t (*open_function_t)(const jb_socket_pool_t *pool,
                                        jb_socket_t **out_socket);

static hal_status_t open_socket(open_function_t open, void **out_socket) {
  if (out_socket == NULL) {
    return HAL_EINVAL;
  }
  jb_socket_t *socket = NULL;
  hal_status_t status = ensure_pool();
  if (status == HAL_OK) {
    status = open(&s_pool, &socket);
  }
  *out_socket = socket;
  return status;
}
#endif

#if defined(HAL_ENABLE_TCP)
static hal_status_t tcp_open(void **out_socket) {
  return open_socket(jb_tcp_open, out_socket);
}

static hal_status_t tcp_connect(void *socket, const hal_net_endpoint_t *remote,
                                uint32_t timeout_ms) {
  return jb_tcp_connect((jb_socket_t *)socket, remote, timeout_ms);
}

static hal_status_t tcp_connect_start(void *socket,
                                      const hal_net_endpoint_t *remote) {
  return jb_tcp_connect_start((jb_socket_t *)socket, remote);
}

static hal_status_t tcp_connect_poll(void *socket) {
  return jb_tcp_connect_poll((jb_socket_t *)socket);
}

static hal_status_t tcp_send(void *socket, const void *data, size_t length,
                             size_t *out_sent) {
  return jb_tcp_send((jb_socket_t *)socket, data, length, out_sent);
}

static hal_status_t tcp_receive(void *socket, void *buffer, size_t capacity,
                                uint32_t timeout_ms, size_t *out_received) {
  return jb_tcp_receive((jb_socket_t *)socket, buffer, capacity, timeout_ms,
                        out_received);
}

static bool tcp_can_receive(void *socket) {
  return jb_tcp_can_receive((jb_socket_t *)socket);
}

static bool tcp_can_send(void *socket) {
  return jb_tcp_can_send((jb_socket_t *)socket);
}

static bool tcp_is_connected(void *socket) {
  return jb_tcp_is_connected((jb_socket_t *)socket);
}

static void tcp_shutdown(void *socket) {
  jb_tcp_shutdown((jb_socket_t *)socket);
}

static void tcp_close(void *socket) { jb_tcp_close((jb_socket_t *)socket); }

static hal_status_t listener_open(void **out_listener) {
  return open_socket(jb_tcp_listener_open, out_listener);
}

static hal_status_t listener_bind(void *listener,
                                  const hal_net_endpoint_t *local) {
  return jb_tcp_listener_bind((jb_socket_t *)listener, local);
}

static hal_status_t listener_listen(void *listener, uint8_t backlog) {
  if (backlog > HAL_TCP_LISTENER_BACKLOG_MAX) {
    backlog = HAL_TCP_LISTENER_BACKLOG_MAX;
  }
  return jb_tcp_listener_listen((const jb_socket_t *)listener, backlog);
}

static hal_status_t listener_accept(void *listener, hal_net_endpoint_t *remote,
                                    uint32_t timeout_ms, void **out_socket) {
  if (out_socket == NULL) {
    return HAL_EINVAL;
  }
  jb_socket_t *socket = NULL;
  const hal_status_t status = jb_tcp_listener_accept(
      (const jb_socket_t *)listener, remote, timeout_ms, &socket);
  *out_socket = socket;
  return status;
}

static bool listener_can_accept(void *listener) {
  return jb_tcp_listener_can_accept((const jb_socket_t *)listener);
}

static void listener_close(void *listener) {
  jb_tcp_listener_close((jb_socket_t *)listener);
}

const jh_network_tcp_ops_t *jh_native_sockets_tcp_ops(void) {
  static const jh_network_tcp_ops_t ops = {
      .socket_open = tcp_open,
      .socket_connect = tcp_connect,
      .socket_connect_start = tcp_connect_start,
      .socket_connect_poll = tcp_connect_poll,
      .socket_send = tcp_send,
      .socket_recv = tcp_receive,
      .socket_can_recv = tcp_can_receive,
      .socket_can_send = tcp_can_send,
      .socket_is_connected = tcp_is_connected,
      .socket_shutdown = tcp_shutdown,
      .socket_close = tcp_close,
      .listener_open = listener_open,
      .listener_bind = listener_bind,
      .listener_listen = listener_listen,
      .listener_accept = listener_accept,
      .listener_can_accept = listener_can_accept,
      .listener_close = listener_close,
  };
  return &ops;
}

#if defined(HAL_NETWORK_BACKEND_HOST)
hal_status_t jh_native_sockets_tcp_listener_port(void *listener,
                                                 uint16_t *out_port) {
  return jb_socket_local_port((const jb_socket_t *)listener, out_port);
}
#endif
#endif

#if defined(HAL_ENABLE_UDP)
static hal_status_t udp_open(void **out_socket) {
  return open_socket(jb_udp_open, out_socket);
}

static hal_status_t udp_bind(void *socket, const hal_net_endpoint_t *local) {
  return jb_udp_bind((jb_socket_t *)socket, local);
}

static hal_status_t udp_send(void *socket, const void *data, size_t length,
                             const hal_net_endpoint_t *remote,
                             size_t *out_sent) {
  return jb_udp_send((const jb_socket_t *)socket, data, length, remote,
                     out_sent);
}

static hal_status_t udp_receive(void *socket, void *buffer, size_t capacity,
                                hal_net_endpoint_t *remote, uint32_t timeout_ms,
                                size_t *out_received) {
  return jb_udp_receive((const jb_socket_t *)socket, buffer, capacity, remote,
                        timeout_ms, out_received);
}

static bool udp_can_receive(void *socket) {
  return jb_udp_can_receive((const jb_socket_t *)socket);
}

static bool udp_can_send(void *socket) {
  return jb_udp_can_send((const jb_socket_t *)socket);
}

static void udp_close(void *socket) { jb_udp_close((jb_socket_t *)socket); }

const jh_network_udp_ops_t *jh_native_sockets_udp_ops(void) {
  static const jh_network_udp_ops_t ops = {
      .socket_open = udp_open,
      .socket_bind = udp_bind,
      .socket_sendto = udp_send,
      .socket_recvfrom = udp_receive,
      .socket_can_recv = udp_can_receive,
      .socket_can_send = udp_can_send,
      .socket_close = udp_close,
  };
  return &ops;
}

#if defined(HAL_NETWORK_BACKEND_HOST)
hal_status_t jh_native_sockets_udp_set_broadcast(void *socket, bool enabled) {
  return jb_udp_set_broadcast((const jb_socket_t *)socket, enabled);
}
#endif
#endif

#if defined(HAL_NETWORK_BACKEND_HOST)
hal_status_t jh_native_sockets_resolve_lookup(const char *hostname,
                                              hal_net_family_t family_hint,
                                              hal_net_endpoint_t *results,
                                              size_t capacity,
                                              size_t *out_count) {
  const hal_status_t status = ensure_pool();
  return status == HAL_OK ? jb_net_resolve(&s_pool, hostname, family_hint,
                                           results, capacity, out_count)
                          : status;
}
#endif

#endif
