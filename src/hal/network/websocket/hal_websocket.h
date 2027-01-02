#pragma once

#include "hal/core/hal_layout_check.h"

#include "hal/core/hal_config.h"

#ifdef HAL_ENABLE_WEBSOCKET

#include "hal/core/hal_status.h"
#include "hal/network/hal_net.h"
#include <jb/websocket.h>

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
 * HAL supplies a TCP listener and static storage for one jhbase server.
 * Use it from one task. After HTTP Upgrade the server accepts masked
 * single-frame text and binary messages. It does not negotiate extensions.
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

typedef jb_websocket_client_t hal_websocket_client_t;
typedef jb_websocket_message_type_t hal_websocket_message_type_t;
typedef jb_websocket_callbacks_t hal_websocket_callbacks_t;
#define HAL_WEBSOCKET_MESSAGE_TEXT JB_WEBSOCKET_MESSAGE_TEXT
#define HAL_WEBSOCKET_MESSAGE_BINARY JB_WEBSOCKET_MESSAGE_BINARY

/**
 * @brief Replace the callbacks, including while the server is running.
 * @param callbacks Copied by value. NULL clears all callbacks.
 * @param user Context passed to callbacks, valid until replaced.
 * @return HAL_OK.
 *
 * A callback may send, close a client or stop the server. Message data is
 * valid until on_message returns. A client index may be reused after
 * on_disconnect. Stopping the server keeps the installed callbacks.
 */
hal_status_t
hal_websocket_server_set_callbacks(const hal_websocket_callbacks_t *callbacks,
                                   void *user);

/**
 * @brief Start the server on all IPv4 interfaces and copy the accepted path.
 *
 * Same as hal_websocket_server_start_ex() with the address 0.0.0.0. The caller
 * may release or modify @p path after this function returns.
 * @param port Nonzero local TCP port.
 * @param path Request path without a query string.
 * @return Same status as hal_websocket_server_start_ex().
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

/** Close clients and the listener. Open clients get disconnect code 1000. */
void hal_websocket_server_stop(void);
/** @return Whether the server has a listener. */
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

/** @return Number of clients that completed the handshake. */
size_t hal_websocket_client_count(void);
/** @param client Client index.
 * @return Whether the client is open and its TCP socket is connected. */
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
/** @param client Open client.
 * @param text NUL-terminated string, sent without the terminator.
 * @return As hal_websocket_send(), HAL_EINVAL for NULL text. */
hal_status_t hal_websocket_send_text(hal_websocket_client_t client,
                                     const char *text);
/** Send to each open client in index order.
 * @param type Text or binary.
 * @param data Payload, NULL allowed for zero length.
 * @param len Payload length in bytes.
 * @param sent_count Successful sends, may be NULL.
 * @return First error from hal_websocket_send(), otherwise HAL_OK. */
hal_status_t hal_websocket_broadcast(hal_websocket_message_type_t type,
                                     const void *data, size_t len,
                                     size_t *sent_count);
/** @param text NUL-terminated string, sent without the terminator.
 * @param sent_count Successful sends, may be NULL.
 * @return As hal_websocket_broadcast(), HAL_EINVAL for NULL text. */
hal_status_t hal_websocket_broadcast_text(const char *text, size_t *sent_count);

/** Attempt a close frame, then release the client.
 * @param client Open client.
 * @param close_code Code passed to on_disconnect.
 * @return HAL_OK or HAL_ENOENT if the client is not connected. */
hal_status_t hal_websocket_close(hal_websocket_client_t client,
                                 uint16_t close_code);

#ifdef __cplusplus
}
#endif

#endif /* HAL_ENABLE_WEBSOCKET */
