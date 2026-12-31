/** @file HTTP server of jhbase over HAL TCP, with the limits of the HAL. */
#include "hal/network/http/jh_http_server.h"

#ifdef HAL_ENABLE_HTTP_SERVER

#include "hal/network/hal_tcp.h"
#include "hal/network/jh_net_listener.h"
#include "hal/system/hal_system.h"

#include <string.h>

/* The sizes of the HAL include the end of a text, the limits of jhbase do
 * not. */
#define MAX_ROUTE_PATH (HAL_HTTP_SERVER_ROUTE_PATH_MAX - 1u)
#define MAX_REQUEST (HAL_HTTP_SERVER_REQUEST_BUFFER_SIZE - 2u)
#define MAX_RESPONSE_HEAD (HAL_HTTP_SERVER_RESPONSE_HEADER_SIZE - 1u)
#define MAX_RESPONSE_BODY (HAL_HTTP_SERVER_RESPONSE_BUFFER_SIZE - 1u)

JB_STATIC_ASSERT(HAL_HTTP_SERVER_MAX_ROUTES > 0u &&
                     HAL_HTTP_SERVER_MAX_CLIENTS > 0u &&
                     HAL_HTTP_SERVER_REQUEST_BUFFER_SIZE > 2u &&
                     HAL_HTTP_SERVER_RESPONSE_BUFFER_SIZE > 0u,
                 "the HTTP server needs a route, a client and buffers");
JB_STATIC_ASSERT(HAL_HTTP_SERVER_RESPONSE_HEADER_SIZE >
                     JB_HTTP_SERVER_MIN_RESPONSE_HEAD,
                 "HAL_HTTP_SERVER_RESPONSE_HEADER_SIZE must be at least 129");

static hal_tcp_listener_t s_listener;

static hal_status_t transport_accept(void *context, void **out_connection,
                                     jb_net_endpoint_t *out_remote) {
  (void)context;
  hal_tcp_socket_t socket = NULL;
  const hal_status_t status =
      hal_tcp_listener_accept_ex(s_listener, out_remote, 0u, &socket);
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

jb_http_server_t *jh_http_server_instance(void) {
  static const jb_transport_t transport = {
      .accept = transport_accept,
      .receive = transport_receive,
      .send = transport_send,
      .is_connected = transport_is_connected,
      .close = transport_close,
      .now_ms = transport_now_ms,
  };
  static const jb_http_server_config_t config = {
      .transport = &transport,
      .max_routes = HAL_HTTP_SERVER_MAX_ROUTES,
      .max_route_path = MAX_ROUTE_PATH,
      .max_clients = HAL_HTTP_SERVER_MAX_CLIENTS,
      .max_request = MAX_REQUEST,
      .max_request_headers = HAL_HTTP_SERVER_MAX_REQUEST_HEADERS,
      .max_response_headers = HAL_HTTP_SERVER_MAX_RESPONSE_HEADERS,
      .max_response_head = MAX_RESPONSE_HEAD,
      .max_response_body = MAX_RESPONSE_BODY,
      .first_byte_timeout_ms = HAL_HTTP_SERVER_FIRST_BYTE_TIMEOUT_MS,
      .request_timeout_ms = HAL_HTTP_SERVER_REQUEST_TIMEOUT_MS,
      .idle_timeout_ms = HAL_HTTP_SERVER_IDLE_TIMEOUT_MS,
      .response_timeout_ms = HAL_HTTP_SERVER_RESPONSE_TIMEOUT_MS,
  };
  static _Alignas(void *) unsigned char memory[JB_HTTP_SERVER_MEMORY_SIZE(
      HAL_HTTP_SERVER_MAX_ROUTES, MAX_ROUTE_PATH, HAL_HTTP_SERVER_MAX_CLIENTS,
      MAX_REQUEST, HAL_HTTP_SERVER_MAX_REQUEST_HEADERS, MAX_RESPONSE_HEAD,
      MAX_RESPONSE_BODY)];
  static jb_http_server_t server;
  static bool prepared;
  if (!prepared) {
    prepared =
        jb_http_server_init(&server, &config, memory, sizeof(memory)) == HAL_OK;
  }
  return prepared ? &server : NULL;
}

hal_status_t hal_http_server_route(hal_http_method_t method, const char *path,
                                   hal_http_handler_t handler, void *user) {
  return jb_http_server_route(jh_http_server_instance(), method, path, handler,
                              user);
}

hal_status_t hal_http_server_route_prefix(hal_http_method_t method,
                                          const char *path_prefix,
                                          hal_http_handler_t handler,
                                          void *user) {
  return jb_http_server_route_prefix(jh_http_server_instance(), method,
                                     path_prefix, handler, user);
}

void hal_http_server_clear_routes(void) {
  jb_http_server_clear_routes(jh_http_server_instance());
}

hal_status_t hal_http_server_start_ex(const hal_net_endpoint_t *local) {
  if (s_listener != NULL) {
    return HAL_OK;
  }
  return jh_net_listener_start(local, HAL_HTTP_SERVER_DEFAULT_BACKLOG,
                               &s_listener);
}

hal_status_t hal_http_server_start(uint16_t port) {
  hal_net_endpoint_t local;
  jh_net_any_ipv4_endpoint(port, &local);
  return hal_http_server_start_ex(&local);
}

void hal_http_server_stop(void) {
  jb_http_server_close_clients(jh_http_server_instance());
  hal_tcp_listener_close(s_listener);
  s_listener = NULL;
}

bool hal_http_server_is_running(void) { return s_listener != NULL; }

void hal_http_server_poll(void) {
  if (s_listener != NULL) {
    jb_http_server_poll(jh_http_server_instance());
  }
}

hal_status_t hal_http_response_set_status(hal_http_response_t *response,
                                          uint16_t status_code,
                                          const char *reason) {
  return jb_http_response_set_status(response, status_code, reason);
}

hal_status_t hal_http_response_set_content_type(hal_http_response_t *response,
                                                const char *content_type) {
  return jb_http_response_set_content_type(response, content_type);
}

hal_status_t hal_http_response_set_header(hal_http_response_t *response,
                                          const char *name, const char *value) {
  if (name != NULL && value != NULL &&
      (strlen(name) >= HAL_HTTP_SERVER_RESPONSE_HEADER_NAME_MAX ||
       strlen(value) >= HAL_HTTP_SERVER_RESPONSE_HEADER_VALUE_MAX)) {
    return HAL_EOVERFLOW;
  }
  return jb_http_response_set_header(response, name, value);
}

hal_status_t hal_http_response_write(hal_http_response_t *response,
                                     const void *data, size_t len) {
  return jb_http_response_write(response, data, len);
}

hal_status_t hal_http_response_write_str(hal_http_response_t *response,
                                         const char *text) {
  return jb_http_response_write_str(response, text);
}

const char *hal_http_request_get_header(const hal_http_request_t *request,
                                        const char *name) {
  return jb_http_request_get_header(request, name);
}

const char *hal_http_method_to_string(hal_http_method_t method) {
  return jb_http_method_to_string(method);
}

#endif /* HAL_ENABLE_HTTP_SERVER */
