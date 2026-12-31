#pragma once

/**
 * @file jh_net_listener.h
 * @brief Listener start, accept and request limits shared by the HAL TCP
 *        services (HTTP server, WebSocket server, network console).
 */

#include "hal/core/hal_config.h"
#include "hal/core/hal_layout_check.h"

#if defined(HAL_ENABLE_TCP)

#include "hal/network/hal_tcp.h"
#include "hal/system/hal_system.h"

#include <stdint.h>
#include <string.h>

/** @brief Fill @p out with the IPv4 wildcard address 0.0.0.0 and @p port. */
static inline void jh_net_any_ipv4_endpoint(uint16_t port,
                                            hal_net_endpoint_t *out) {
  memset(out, 0, sizeof(*out));
  out->family = HAL_NET_AF_INET;
  out->addr_len = HAL_NET_IPV4_ADDR_LEN;
  out->port = port;
}

/**
 * @brief Open a TCP listener, bind it to @p local and start listening.
 *
 * @param local Local IPv4/IPv6 address and non-zero port; the unspecified
 *        address listens on every interface of that family.
 * @param backlog Pending-connection depth passed to the backend.
 * @param out_listener Receives the listener; set to NULL on failure, when the
 *        partially opened listener is already closed.
 * @return HAL_OK or the status of the failed open/bind/listen step: the bind
 *         reports HAL_EINVAL for a NULL or malformed endpoint and port 0,
 *         HAL_EBUSY for an address in use and HAL_EUNSUPPORTED for an
 *         unsupported family.
 */
static inline hal_status_t
jh_net_listener_start(const hal_net_endpoint_t *local, uint8_t backlog,
                      hal_tcp_listener_t *out_listener) {
  *out_listener = NULL;
  hal_tcp_listener_t listener = NULL;
  hal_status_t status = hal_tcp_listener_open_ex(&listener);
  if (status == HAL_OK) {
    status = hal_tcp_listener_bind_ex(listener, local);
  }
  if (status == HAL_OK) {
    status = hal_tcp_listener_listen_ex(listener, backlog);
  }
  if (status != HAL_OK) {
    if (listener != NULL) {
      hal_tcp_listener_close(listener);
    }
    return status;
  }
  *out_listener = listener;
  return HAL_OK;
}

/**
 * @brief Accept the next client and close the connections before it that have
 *        already ended.
 *
 * An ended connection would take a place or refuse the client behind it. One
 * that still has unread bytes counts as open.
 *
 * @param listener Listening listener.
 * @param budget Connections that the poll may still take. Every accepted one
 *        lowers it, so connections that keep ending do not hold the poll.
 * @param remote Receives the address of the client.
 * @return Client to serve or to refuse, or NULL when none waits or the budget
 *         is used up.
 */
static inline hal_tcp_socket_t
jh_net_accept_client(hal_tcp_listener_t listener, size_t *budget,
                     hal_net_endpoint_t *remote) {
  while (*budget > 0u && hal_tcp_listener_can_accept(listener)) {
    --*budget;
    const hal_tcp_socket_t socket =
        hal_tcp_listener_accept(listener, remote, 0u);
    if (socket == NULL || hal_tcp_socket_is_connected(socket)) {
      return socket;
    }
    hal_tcp_socket_close(socket);
  }
  return NULL;
}

/** @brief Time a client has for its request or login; 0 sets no limit. */
typedef struct {
  uint32_t first_byte_ms; /**< From the accept to the first byte. */
  uint32_t request_ms;    /**< From the accept to the last byte. */
  uint32_t idle_ms;       /**< Between two receives after the first byte. */
} jh_net_request_limits_t;

/**
 * @brief Tell whether a client that still owes a part of its request is late.
 *
 * Ask before receiving: bytes that come after a limit neither extend it nor
 * complete the request.
 *
 * @param limits Limits of the service.
 * @param begun Whether a part of the request has arrived.
 * @param accepted_ms hal_millis() of the accept.
 * @param received_ms hal_millis() of the last receive; used once @p begun.
 */
static inline bool jh_net_request_is_late(const jh_net_request_limits_t *limits,
                                          bool begun, uint32_t accepted_ms,
                                          uint32_t received_ms) {
  const uint32_t now_ms = hal_millis();
  const uint32_t pause_ms = begun ? limits->idle_ms : limits->first_byte_ms;
  return (limits->request_ms > 0u &&
          hal_elapsed_u32(now_ms, accepted_ms, limits->request_ms)) ||
         (pause_ms > 0u &&
          hal_elapsed_u32(now_ms, begun ? received_ms : accepted_ms, pause_ms));
}

#endif /* HAL_ENABLE_TCP */
