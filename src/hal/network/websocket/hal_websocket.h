#pragma once

#include "hal/core/hal_layout_check.h"

#include "hal/core/hal_config.h"

#ifdef HAL_ENABLE_WEBSOCKET

#include "hal/core/hal_status.h"
#include "hal/network/hal_net.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file hal_websocket.h
 * @brief Small poll-driven WebSocket server built on top of hal_tcp.
 *
 * The server performs the HTTP Upgrade handshake internally, then parses
 * single-frame text/binary messages from masked clients. It is intended for
 * embedded telemetry/control channels rather than as a full RFC 6455 stack.
 */

#ifndef HAL_WEBSOCKET_MAX_CLIENTS
#define HAL_WEBSOCKET_MAX_CLIENTS 2u
#endif

#ifndef HAL_WEBSOCKET_REQUEST_BUFFER_SIZE
#define HAL_WEBSOCKET_REQUEST_BUFFER_SIZE 512u
#endif

#ifndef HAL_WEBSOCKET_MAX_PAYLOAD_SIZE
#define HAL_WEBSOCKET_MAX_PAYLOAD_SIZE 256u
#endif

#ifndef HAL_WEBSOCKET_FRAME_BUFFER_SIZE
#define HAL_WEBSOCKET_FRAME_BUFFER_SIZE (HAL_WEBSOCKET_MAX_PAYLOAD_SIZE + 8u)
#endif

#ifndef HAL_WEBSOCKET_DEFAULT_BACKLOG
#define HAL_WEBSOCKET_DEFAULT_BACKLOG 2u
#endif

#ifndef HAL_WEBSOCKET_PATH_MAX
#define HAL_WEBSOCKET_PATH_MAX 128u
#endif

#ifndef HAL_WEBSOCKET_FIRST_BYTE_TIMEOUT_MS
#define HAL_WEBSOCKET_FIRST_BYTE_TIMEOUT_MS 5000u
#endif

#ifndef HAL_WEBSOCKET_HANDSHAKE_TIMEOUT_MS
#define HAL_WEBSOCKET_HANDSHAKE_TIMEOUT_MS 15000u
#endif

#ifndef HAL_WEBSOCKET_HANDSHAKE_IDLE_TIMEOUT_MS
#define HAL_WEBSOCKET_HANDSHAKE_IDLE_TIMEOUT_MS 5000u
#endif

#if HAL_WEBSOCKET_MAX_PAYLOAD_SIZE < 1
#error "HAL_WEBSOCKET_MAX_PAYLOAD_SIZE must be at least 1"
#endif

#if HAL_WEBSOCKET_FRAME_BUFFER_SIZE < (HAL_WEBSOCKET_MAX_PAYLOAD_SIZE + 8u)
#error "HAL_WEBSOCKET_FRAME_BUFFER_SIZE must hold payload and frame overhead"
#endif

#if HAL_WEBSOCKET_PATH_MAX < 2
#error "HAL_WEBSOCKET_PATH_MAX must be at least 2"
#endif

#define HAL_WEBSOCKET_INVALID_CLIENT 0xffu

typedef uint8_t hal_websocket_client_t;

typedef enum {
  HAL_WEBSOCKET_MESSAGE_TEXT = 1,
  HAL_WEBSOCKET_MESSAGE_BINARY = 2
} hal_websocket_message_type_t;

typedef struct {
  void (*on_connect)(hal_websocket_client_t client, void *user);
  void (*on_message)(hal_websocket_client_t client,
                     hal_websocket_message_type_t type, const uint8_t *data,
                     size_t len, void *user);
  void (*on_disconnect)(hal_websocket_client_t client, uint16_t close_code,
                        void *user);
} hal_websocket_callbacks_t;

hal_status_t
hal_websocket_server_set_callbacks(const hal_websocket_callbacks_t *callbacks,
                                   void *user);

/**
 * @brief Start the server on all IPv4 interfaces and copy the accepted path.
 *
 * Same as hal_websocket_server_start_ex() with the address 0.0.0.0. The caller
 * may release or modify @p path after this function returns.
 */
hal_status_t hal_websocket_server_start(uint16_t port, const char *path);

/**
 * @brief Start the server on one local address and copy the accepted path.
 *
 * A loopback address such as 127.0.0.1 keeps the server reachable only from
 * the same machine; the unspecified address (0.0.0.0 or ::) listens on every
 * interface of that family. Calling it while the server runs returns HAL_OK
 * and keeps the current listener and path.
 * @param local Local IPv4/IPv6 address and non-zero port; copied by the call.
 * @param path Upgrade request path starting with '/', shorter than
 *        HAL_WEBSOCKET_PATH_MAX; copied by the call.
 * @return HAL_OK, HAL_EINVAL for a NULL or malformed endpoint, port 0 or an
 *         invalid path, HAL_EOVERFLOW for a too long path, HAL_EUNSUPPORTED
 *         when the backend lacks the address family, HAL_EBUSY when the
 *         address is already in use, or another status of the failed TCP
 *         listener step.
 */
hal_status_t hal_websocket_server_start_ex(const hal_net_endpoint_t *local,
                                           const char *path);
void hal_websocket_server_stop(void);
bool hal_websocket_server_is_running(void);

/**
 * @brief Service accepts, handshakes and open clients.
 *
 * Call regularly from the application loop. A handshake whose last bytes the
 * server finds after HAL_WEBSOCKET_FIRST_BYTE_TIMEOUT_MS,
 * HAL_WEBSOCKET_HANDSHAKE_TIMEOUT_MS or HAL_WEBSOCKET_HANDSHAKE_IDLE_TIMEOUT_MS
 * gets 408; 0 disables each limit.
 *
 * A client that has ended its connection before the accept gets no place. One
 * call accepts at most HAL_WEBSOCKET_MAX_CLIENTS + 1 connections.
 */
void hal_websocket_server_poll(void);

size_t hal_websocket_client_count(void);
bool hal_websocket_client_is_connected(hal_websocket_client_t client);

/**
 * @brief Send one text or binary message as a single frame.
 *
 * The frame goes out whole or not at all. A frame that TCP accepted only in
 * part cannot be completed without corrupting the stream, so the server then
 * closes the client and reports close code 1006 to on_disconnect.
 * @param client Open client.
 * @param type HAL_WEBSOCKET_MESSAGE_TEXT or HAL_WEBSOCKET_MESSAGE_BINARY.
 * @param data Payload; may be NULL only when @p len is zero.
 * @param len Payload length, at most HAL_WEBSOCKET_MAX_PAYLOAD_SIZE.
 * @return HAL_OK; HAL_EAGAIN when TCP took no byte (client stays open, retry
 *         later); HAL_EIO when the client was closed after a partial write or
 *         a socket error; HAL_ENOENT for a client that is not open;
 *         HAL_ESTATE when its socket is disconnected; HAL_EINVAL or
 *         HAL_EOVERFLOW for invalid arguments.
 */
hal_status_t hal_websocket_send(hal_websocket_client_t client,
                                hal_websocket_message_type_t type,
                                const void *data, size_t len);
hal_status_t hal_websocket_send_text(hal_websocket_client_t client,
                                     const char *text);
hal_status_t hal_websocket_broadcast(hal_websocket_message_type_t type,
                                     const void *data, size_t len,
                                     size_t *sent_count);
hal_status_t hal_websocket_broadcast_text(const char *text, size_t *sent_count);

hal_status_t hal_websocket_close(hal_websocket_client_t client,
                                 uint16_t close_code);

#ifdef __cplusplus
}
#endif

#endif /* HAL_ENABLE_WEBSOCKET */
