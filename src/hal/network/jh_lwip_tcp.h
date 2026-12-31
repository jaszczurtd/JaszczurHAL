#pragma once

#include "hal/core/hal_layout_check.h"

#include "hal/core/hal_status.h"
#include "hal/network/hal_net.h"
#include <lwip/ip4_addr.h>
#include <lwip/pbuf.h>
#include <lwip/tcp.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef HAL_LWIP_TCP_RX_LIMIT
#define HAL_LWIP_TCP_RX_LIMIT (16u * 1024u)
#endif

#ifndef HAL_LWIP_TCP_ACCEPT_QUEUE_DEPTH
#ifdef HAL_TCP_LISTENER_BACKLOG_MAX
#define HAL_LWIP_TCP_ACCEPT_QUEUE_DEPTH HAL_TCP_LISTENER_BACKLOG_MAX
#else
#define HAL_LWIP_TCP_ACCEPT_QUEUE_DEPTH 5u
#endif
#endif

#if HAL_LWIP_TCP_ACCEPT_QUEUE_DEPTH < 1u
#error "HAL_LWIP_TCP_ACCEPT_QUEUE_DEPTH must be at least 1"
#endif

typedef enum {
  JH_LWIP_TCP_CLOSED = 0,
  JH_LWIP_TCP_CONNECTING,
  JH_LWIP_TCP_CONNECTED,
  JH_LWIP_TCP_REMOTE_CLOSED,
  JH_LWIP_TCP_ERROR,
} jh_lwip_tcp_state_t;

typedef struct {
  struct tcp_pcb *pcb;
  struct pbuf *receive_packet;
  size_t receive_length;
  jh_lwip_tcp_state_t state;
  err_t last_error;
  uint32_t attempt; /**< Number of the last connect or accept; 0 before it. */
} jh_lwip_tcp_socket_t;

typedef struct {
  jh_lwip_tcp_socket_t socket;
  ip4_addr_t remote_address;
  uint16_t remote_port;
} jh_lwip_tcp_pending_connection_t;

typedef struct {
  struct tcp_pcb *pcb;
  bool bound;
  bool listening;
  uint8_t backlog;
  jh_lwip_tcp_pending_connection_t pending[HAL_LWIP_TCP_ACCEPT_QUEUE_DEPTH];
  size_t pending_head;
  size_t pending_count;
} jh_lwip_tcp_listener_t;

void jh_lwip_tcp_socket_init(jh_lwip_tcp_socket_t *socket);
hal_status_t jh_lwip_tcp_socket_connect(jh_lwip_tcp_socket_t *socket,
                                        const ip4_addr_t *remote_address,
                                        uint16_t remote_port);
hal_status_t
jh_lwip_tcp_socket_connection_status(const jh_lwip_tcp_socket_t *socket);

/**
 * @brief Number a connect that ends the connection of the socket but cannot
 *        reach the stack, so that calls that wait for that connection learn
 *        about it. jh_lwip_tcp_socket_connect() numbers its own attempt.
 */
void jh_lwip_tcp_socket_new_attempt(jh_lwip_tcp_socket_t *socket);

/**
 * @brief Report the connection status of one attempt.
 * @param attempt Value of @c socket->attempt after the connect, or 0 for
 *                whatever the socket holds.
 * @return HAL_ECANCELED once a close or another connect has ended the attempt,
 *         HAL_OK also when the peer has already ended the connection it made,
 *         otherwise as jh_lwip_tcp_socket_connection_status().
 */
hal_status_t
jh_lwip_tcp_socket_attempt_status(const jh_lwip_tcp_socket_t *socket,
                                  uint32_t attempt);

/**
 * @brief Take one step of a connect that waits for its attempt.
 * @param attempt As for jh_lwip_tcp_socket_attempt_status().
 * @param started hal_millis() before the connect.
 * @param timeout_ms Limit of the connect or HAL_NET_TIMEOUT_FOREVER. With 0 the
 *                   connect looks once.
 * @return HAL_ETIMEOUT when the attempt is still in progress at the limit or is
 *         found connected after it; the step has closed the socket then.
 *         Otherwise as jh_lwip_tcp_socket_attempt_status().
 */
hal_status_t jh_lwip_tcp_socket_connect_step(jh_lwip_tcp_socket_t *socket,
                                             uint32_t attempt, uint32_t started,
                                             uint32_t timeout_ms);

/**
 * @brief Give bytes to the connection without waiting, also when the peer has
 *        ended its own side.
 * @return HAL_OK, HAL_EAGAIN without room for them, HAL_ESTATE without
 *         a connection or after a lost one, or another error of lwIP.
 */
hal_status_t jh_lwip_tcp_socket_send(jh_lwip_tcp_socket_t *socket,
                                     const void *data, size_t length,
                                     size_t *out_sent);

/**
 * @brief Take received bytes without waiting.
 * @return HAL_OK with zero bytes when none are left. After a lost connection
 *         HAL_EIO instead, once the bytes received before it have been taken.
 */
hal_status_t jh_lwip_tcp_socket_receive(jh_lwip_tcp_socket_t *socket,
                                        void *buffer, size_t max_length,
                                        size_t *out_received);

/**
 * @brief Take one step of a receive that waits for data.
 * @param attempt Zero before the first step, which stores the connection the
 *                receive belongs to.
 * @param started hal_millis() at the start of the receive.
 * @param timeout_ms Limit of the receive or HAL_NET_TIMEOUT_FOREVER. With 0 the
 *                   receive looks once.
 * @return HAL_EAGAIN while the open connection has no data and in every step
 *         after the limit, HAL_OK with data or with zero bytes at its end or
 *         after a close, HAL_ECANCELED once another connect or accept has ended
 *         it, also one that failed, or the error of
 *         jh_lwip_tcp_socket_receive().
 */
hal_status_t jh_lwip_tcp_socket_receive_step(
    jh_lwip_tcp_socket_t *socket, uint32_t *attempt, uint32_t started,
    uint32_t timeout_ms, void *buffer, size_t max_length, size_t *out_received);
size_t jh_lwip_tcp_socket_available(const jh_lwip_tcp_socket_t *socket);
bool jh_lwip_tcp_socket_is_connected(const jh_lwip_tcp_socket_t *socket);
bool jh_lwip_tcp_socket_can_send(const jh_lwip_tcp_socket_t *socket);
void jh_lwip_tcp_socket_close(jh_lwip_tcp_socket_t *socket);

void jh_lwip_tcp_listener_init(jh_lwip_tcp_listener_t *listener);
hal_status_t jh_lwip_tcp_listener_bind(jh_lwip_tcp_listener_t *listener,
                                       const ip4_addr_t *local_address,
                                       uint16_t local_port);
hal_status_t jh_lwip_tcp_listener_listen(jh_lwip_tcp_listener_t *listener,
                                         uint8_t backlog);
hal_status_t jh_lwip_tcp_listener_accept(jh_lwip_tcp_listener_t *listener,
                                         jh_lwip_tcp_socket_t *out_socket,
                                         ip4_addr_t *out_remote_address,
                                         uint16_t *out_remote_port);
bool jh_lwip_tcp_listener_can_accept(const jh_lwip_tcp_listener_t *listener);
void jh_lwip_tcp_listener_close(jh_lwip_tcp_listener_t *listener);

#ifdef __cplusplus
}
#endif
