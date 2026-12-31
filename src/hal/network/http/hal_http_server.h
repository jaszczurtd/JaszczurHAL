#pragma once

#include "hal/core/hal_layout_check.h"

#include "hal/core/hal_config.h"

#ifdef HAL_ENABLE_HTTP_SERVER

#include "hal/core/hal_status.h"
#include "hal/network/hal_net.h"

#include <jb/http_server.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file hal_http_server.h
 * @brief Small poll-driven HTTP/1.1 server built on top of hal_tcp.
 *
 * One instance of the jhbase server (jb/http_server.h) with static memory. The
 * macros below set its limits. It accepts one request per connection,
 * dispatches an exact method/path route, sends a buffered response with
 * Content-Length and closes the connection once the complete response is
 * accepted by TCP. Partial writes and temporary send-buffer exhaustion are
 * resumed by subsequent poll calls.
 *
 * All functions belong to one task. A handler may add and remove routes and
 * stop the server.
 */

/** @brief Routes registered at once. */
#ifndef HAL_HTTP_SERVER_MAX_ROUTES
#define HAL_HTTP_SERVER_MAX_ROUTES 8u
#endif

/** @brief Connections served at once. */
#ifndef HAL_HTTP_SERVER_MAX_CLIENTS
#define HAL_HTTP_SERVER_MAX_CLIENTS 2u
#endif

/** @brief Buffer of one request; the longest one has 2 bytes less. */
#ifndef HAL_HTTP_SERVER_REQUEST_BUFFER_SIZE
#define HAL_HTTP_SERVER_REQUEST_BUFFER_SIZE 512u
#endif

/** @brief Buffer of one response body; the longest one has 1 byte less. */
#ifndef HAL_HTTP_SERVER_RESPONSE_BUFFER_SIZE
#define HAL_HTTP_SERVER_RESPONSE_BUFFER_SIZE 1024u
#endif

/** @brief Headers passed to a handler; later ones are left out. */
#ifndef HAL_HTTP_SERVER_MAX_REQUEST_HEADERS
#define HAL_HTTP_SERVER_MAX_REQUEST_HEADERS 12u
#endif

/** @brief Headers that hal_http_response_set_header() can add. */
#ifndef HAL_HTTP_SERVER_MAX_RESPONSE_HEADERS
#define HAL_HTTP_SERVER_MAX_RESPONSE_HEADERS 8u
#endif

/** @brief Buffer of the status line and all headers of a response, at least
 *         129; the longest ones have 1 byte less. Content-Length always counts
 *         with as many digits as the longest body needs, so a shorter body
 *         leaves no more room for other headers. */
#ifndef HAL_HTTP_SERVER_RESPONSE_HEADER_SIZE
#define HAL_HTTP_SERVER_RESPONSE_HEADER_SIZE 512u
#endif

/** @brief Size of a response header name with its NUL. */
#ifndef HAL_HTTP_SERVER_RESPONSE_HEADER_NAME_MAX
#define HAL_HTTP_SERVER_RESPONSE_HEADER_NAME_MAX 32u
#endif

/** @brief Size of a response header value with its NUL. */
#ifndef HAL_HTTP_SERVER_RESPONSE_HEADER_VALUE_MAX
#define HAL_HTTP_SERVER_RESPONSE_HEADER_VALUE_MAX 128u
#endif

/** @brief Pending connections requested from the TCP listener. */
#ifndef HAL_HTTP_SERVER_DEFAULT_BACKLOG
#define HAL_HTTP_SERVER_DEFAULT_BACKLOG 2u
#endif

/** @brief Size of a route path with its NUL. */
#ifndef HAL_HTTP_SERVER_ROUTE_PATH_MAX
#define HAL_HTTP_SERVER_ROUTE_PATH_MAX 128u
#endif

/** @brief Milliseconds from the accept to the first byte; 0 disables it. */
#ifndef HAL_HTTP_SERVER_FIRST_BYTE_TIMEOUT_MS
#define HAL_HTTP_SERVER_FIRST_BYTE_TIMEOUT_MS 5000u
#endif

/** @brief Milliseconds from the accept to the whole request; 0 disables it. */
#ifndef HAL_HTTP_SERVER_REQUEST_TIMEOUT_MS
#define HAL_HTTP_SERVER_REQUEST_TIMEOUT_MS 15000u
#endif

/** @brief Milliseconds since the last byte in either direction; 0 disables
 *         it. */
#ifndef HAL_HTTP_SERVER_IDLE_TIMEOUT_MS
#define HAL_HTTP_SERVER_IDLE_TIMEOUT_MS 5000u
#endif

/** @brief Maximum response transmission time in milliseconds; 0 disables it. */
#ifndef HAL_HTTP_SERVER_RESPONSE_TIMEOUT_MS
#define HAL_HTTP_SERVER_RESPONSE_TIMEOUT_MS 15000u
#endif

#if HAL_HTTP_SERVER_ROUTE_PATH_MAX < 2
#error "HAL_HTTP_SERVER_ROUTE_PATH_MAX must be at least 2"
#endif

/** @brief Request method: one of the HAL_HTTP_METHOD_* values below. */
typedef jb_http_method_t hal_http_method_t;

/** @brief Any other method; the server answers it with 400. */
#define HAL_HTTP_METHOD_UNKNOWN JB_HTTP_METHOD_UNKNOWN
/** @brief GET. */
#define HAL_HTTP_METHOD_GET JB_HTTP_METHOD_GET
/** @brief HEAD; the body of the response is not sent. */
#define HAL_HTTP_METHOD_HEAD JB_HTTP_METHOD_HEAD
/** @brief POST. */
#define HAL_HTTP_METHOD_POST JB_HTTP_METHOD_POST
/** @brief PUT. */
#define HAL_HTTP_METHOD_PUT JB_HTTP_METHOD_PUT
/** @brief DELETE. */
#define HAL_HTTP_METHOD_DELETE JB_HTTP_METHOD_DELETE
/** @brief OPTIONS. */
#define HAL_HTTP_METHOD_OPTIONS JB_HTTP_METHOD_OPTIONS

/** @brief Request header with the fields name and value. */
typedef jb_http_header_t hal_http_header_t;

/**
 * @brief Request passed to a handler; its pointers are valid until the handler
 *        returns.
 *
 * Fields: method, path without the query, query after '?' or an empty string,
 * body with a NUL behind its body_len bytes, headers and header_count, and
 * remote, the address of the client.
 */
typedef jb_http_request_t hal_http_request_t;

/** @brief Response under construction; valid until the handler returns. */
typedef jb_http_response_t hal_http_response_t;

/**
 * @brief Handler of a route: request, response and the pointer given with the
 *        route.
 *
 * The response starts as an empty 200 OK of type text/plain. HAL_OK sends it;
 * any other status sends 500 Internal Server Error instead.
 */
typedef jb_http_handler_t hal_http_handler_t;

/**
 * @brief Register an exact method/path route or replace its handler.
 *
 * Routes can be registered before the server starts and stay when it stops.
 * The path is copied by the server and may be released after this call.
 * @return HAL_OK, HAL_EINVAL for an unknown method, a path without the leading
 *         '/' or a NULL handler, HAL_EOVERFLOW for a path that does not fit in
 *         HAL_HTTP_SERVER_ROUTE_PATH_MAX, or HAL_ENOMEM when
 *         HAL_HTTP_SERVER_MAX_ROUTES routes exist.
 */
hal_status_t hal_http_server_route(hal_http_method_t method, const char *path,
                                   hal_http_handler_t handler, void *user);

/**
 * @brief Register a prefix route. Exact routes are matched before prefixes and
 *        longer prefixes before shorter ones.
 *
 * "/files" matches "/files" and "/files/a", but not "/files2". The path is
 * copied by the server and may be released after this call.
 * @return Same as hal_http_server_route().
 */
hal_status_t hal_http_server_route_prefix(hal_http_method_t method,
                                          const char *path_prefix,
                                          hal_http_handler_t handler,
                                          void *user);

/** @brief Remove all registered routes. Safe while the server is stopped. */
void hal_http_server_clear_routes(void);

/**
 * @brief Start listening on all IPv4 interfaces at @p port.
 *
 * Same as hal_http_server_start_ex() with the address 0.0.0.0.
 */
hal_status_t hal_http_server_start(uint16_t port);

/**
 * @brief Start listening on one local address.
 *
 * A loopback address such as 127.0.0.1 keeps the server reachable only from
 * the same machine. The unspecified address (0.0.0.0 or ::) listens on every
 * interface of that family. Calling it while the server runs returns HAL_OK
 * and keeps the current listener.
 * @param local Local IPv4/IPv6 address and non-zero port; copied by the call.
 * @return HAL_OK, HAL_EINVAL for a NULL or malformed endpoint or port 0,
 *         HAL_EUNSUPPORTED when the backend lacks the address family,
 *         HAL_EBUSY when the address is already in use, or another status of
 *         the failed TCP listener step.
 */
hal_status_t hal_http_server_start_ex(const hal_net_endpoint_t *local);

/** @brief Stop the listener and close active client sockets. */
void hal_http_server_stop(void);

/** @brief Return true when the listener is active. */
bool hal_http_server_is_running(void);

/**
 * @brief Service accepts and active clients.
 *
 * Call regularly from the application loop. The function is non-blocking and
 * attempts at most one receive and one response write per client per call.
 * Each handler runs once per request. Pending responses are kept in per-client
 * storage and closed after HAL_HTTP_SERVER_RESPONSE_TIMEOUT_MS, or after
 * HAL_HTTP_SERVER_IDLE_TIMEOUT_MS without send progress; 0 disables each limit.
 *
 * A call takes at most HAL_HTTP_SERVER_MAX_CLIENTS + 1 new connections. One
 * that has ended before is closed and takes no place, and a client that finds
 * no free place is disconnected at once. A client that has only ended its own
 * side still gets the whole response.
 *
 * A request that cannot fit in HAL_HTTP_SERVER_REQUEST_BUFFER_SIZE gets 413 as
 * soon as its headers show it. Bytes behind a request are ignored.
 *
 * The server checks the limits of a request before it reads. A request whose
 * last bytes it finds after HAL_HTTP_SERVER_FIRST_BYTE_TIMEOUT_MS,
 * HAL_HTTP_SERVER_REQUEST_TIMEOUT_MS or HAL_HTTP_SERVER_IDLE_TIMEOUT_MS gets
 * 408 and reaches no handler, so call more often than the shortest limit.
 */
void hal_http_server_poll(void);

/**
 * @brief Set HTTP response status code and reason phrase.
 * @param status_code Code from 100 to 599.
 * @param reason Phrase without CR and LF. It is not copied and must outlive
 *        the handler, as a string literal does.
 * @return HAL_OK, HAL_EINVAL, or HAL_EOVERFLOW when the status line and headers
 *         would not fit in HAL_HTTP_SERVER_RESPONSE_HEADER_SIZE; the previous
 *         status then stays.
 */
hal_status_t hal_http_response_set_status(hal_http_response_t *response,
                                          uint16_t status_code,
                                          const char *reason);

/**
 * @brief Set Content-Type header.
 * @param content_type Value without CR and LF. It is not copied and must
 *        outlive the handler, as a string literal does.
 * @return As hal_http_response_set_status(); the previous type stays on
 *         failure.
 */
hal_status_t hal_http_response_set_content_type(hal_http_response_t *response,
                                                const char *content_type);

/**
 * @brief Set a response header or replace the one with the same name.
 * @param name Printable ASCII without spaces and ':', shorter than
 *        HAL_HTTP_SERVER_RESPONSE_HEADER_NAME_MAX; copied. The server writes
 *        Content-Type, Content-Length, Transfer-Encoding and Connection itself
 *        and refuses them here.
 * @param value Text without CR and LF, shorter than
 *        HAL_HTTP_SERVER_RESPONSE_HEADER_VALUE_MAX; copied.
 * @return HAL_OK, HAL_EINVAL, HAL_ENOMEM when
 *         HAL_HTTP_SERVER_MAX_RESPONSE_HEADERS headers exist, or HAL_EOVERFLOW
 *         for a text that is too long or headers that would not fit in
 *         HAL_HTTP_SERVER_RESPONSE_HEADER_SIZE. A failure changes nothing.
 */
hal_status_t hal_http_response_set_header(hal_http_response_t *response,
                                          const char *name, const char *value);

/**
 * @brief Append raw response body bytes.
 * @param response Response supplied to the route handler; must not be NULL.
 * @param data Bytes to copy; may be NULL only when @p len is zero.
 * @param len Number of bytes to append.
 * @return HAL_OK on success, HAL_EINVAL for invalid pointers, or HAL_EOVERFLOW
 *         if the body would exceed HAL_HTTP_SERVER_RESPONSE_BUFFER_SIZE - 1.
 *         Rejected writes leave existing body bytes and length unchanged.
 */
hal_status_t hal_http_response_write(hal_http_response_t *response,
                                     const void *data, size_t len);

/** @brief Append a null-terminated response body string. */
hal_status_t hal_http_response_write_str(hal_http_response_t *response,
                                         const char *text);

/** @brief Return a request header value by case-insensitive name, or NULL. */
const char *hal_http_request_get_header(const hal_http_request_t *request,
                                        const char *name);

/** @brief Convert an HTTP method enum to a stable uppercase name. */
const char *hal_http_method_to_string(hal_http_method_t method);

#ifdef __cplusplus
}
#endif

#endif /* HAL_ENABLE_HTTP_SERVER */
