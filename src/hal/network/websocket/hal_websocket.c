/** @file WebSocket server over HAL TCP with static storage. */
#include "hal/network/websocket/hal_websocket.h"

#ifdef HAL_ENABLE_WEBSOCKET
#include "hal/network/jh_net_address_utils.h"
#include "hal/network/jh_net_listener.h"
#include "hal/network/jh_tcp_transport.h"

#include <string.h>

JB_STATIC_ASSERT(HAL_WEBSOCKET_MAX_CLIENTS > 0u &&
                     HAL_WEBSOCKET_MAX_CLIENTS <= HAL_WEBSOCKET_INVALID_CLIENT,
                 "WebSocket client indices must fit below the invalid index");
JB_STATIC_ASSERT(HAL_WEBSOCKET_REQUEST_BUFFER_SIZE > 2u,
                 "WebSocket needs room for a request and its terminator");

static hal_tcp_listener_t s_listener;
static char s_path[HAL_WEBSOCKET_PATH_MAX] = "/";

/* The original parser rejected a request filling the last byte before NUL. */
#define MAX_REQUEST (HAL_WEBSOCKET_REQUEST_BUFFER_SIZE - 2u)

static jb_websocket_t *instance(void) {
  static const jb_websocket_config_t config = {
      .transport = &jh_tcp_transport,
      .transport_context = (void *)&s_listener,
      .path = s_path,
      .max_clients = HAL_WEBSOCKET_MAX_CLIENTS,
      .max_request = MAX_REQUEST,
      .max_payload = HAL_WEBSOCKET_MAX_PAYLOAD_SIZE,
      .frame_capacity = HAL_WEBSOCKET_FRAME_BUFFER_SIZE,
      .first_byte_timeout_ms = HAL_WEBSOCKET_FIRST_BYTE_TIMEOUT_MS,
      .handshake_timeout_ms = HAL_WEBSOCKET_HANDSHAKE_TIMEOUT_MS,
      .idle_timeout_ms = HAL_WEBSOCKET_HANDSHAKE_IDLE_TIMEOUT_MS,
  };
  static _Alignas(void *) unsigned char memory[JB_WEBSOCKET_MEMORY_SIZE(
      HAL_WEBSOCKET_MAX_CLIENTS, MAX_REQUEST, HAL_WEBSOCKET_MAX_PAYLOAD_SIZE,
      HAL_WEBSOCKET_FRAME_BUFFER_SIZE)];
  static jb_websocket_t server;
  if (server.config == NULL &&
      jb_websocket_init(&server, &config, memory, sizeof(memory)) != HAL_OK) {
    return NULL;
  }
  return &server;
}

hal_status_t
hal_websocket_server_set_callbacks(const hal_websocket_callbacks_t *callbacks,
                                   void *user) {
  return jb_websocket_set_callbacks(instance(), callbacks, user);
}

hal_status_t hal_websocket_server_start_ex(const hal_net_endpoint_t *local,
                                           const char *path) {
  if (s_listener) {
    return HAL_OK;
  }
  const hal_status_t endpoint_status =
      jh_net_validate_endpoint_shape(local, true, true);
  if (endpoint_status != HAL_OK) {
    return endpoint_status;
  }
  if (!path || path[0] != '/') {
    return HAL_EINVAL;
  }
  const size_t path_len = strlen(path);
  if (path_len >= HAL_WEBSOCKET_PATH_MAX) {
    return HAL_EOVERFLOW;
  }
  if (instance() == NULL) {
    return HAL_EOVERFLOW;
  }
  const hal_status_t status =
      jh_net_listener_start(local, HAL_WEBSOCKET_DEFAULT_BACKLOG, &s_listener);
  if (status != HAL_OK) {
    return status;
  }
  memcpy(s_path, path, path_len + 1u);
  return HAL_OK;
}

hal_status_t hal_websocket_server_start(uint16_t port, const char *path) {
  hal_net_endpoint_t local;
  jh_net_any_ipv4_endpoint(port, &local);
  return hal_websocket_server_start_ex(&local, path);
}

void hal_websocket_server_stop(void) {
  jb_websocket_close_clients(instance());
  if (s_listener != NULL) {
    hal_tcp_listener_close(s_listener);
    s_listener = NULL;
  }
}

bool hal_websocket_server_is_running(void) { return s_listener != NULL; }

void hal_websocket_server_poll(void) {
  if (s_listener != NULL) {
    jb_websocket_poll(instance());
  }
}

size_t hal_websocket_client_count(void) {
  return jb_websocket_client_count(instance());
}

bool hal_websocket_client_is_connected(hal_websocket_client_t client) {
  return jb_websocket_is_connected(instance(), client);
}

hal_status_t hal_websocket_send(hal_websocket_client_t client,
                                hal_websocket_message_type_t type,
                                const void *data, size_t len) {
  return jb_websocket_send(instance(), client, type, data, len);
}

hal_status_t hal_websocket_send_text(hal_websocket_client_t client,
                                     const char *text) {
  return text ? hal_websocket_send(client, HAL_WEBSOCKET_MESSAGE_TEXT, text,
                                   strlen(text))
              : HAL_EINVAL;
}

hal_status_t hal_websocket_broadcast(hal_websocket_message_type_t type,
                                     const void *data, size_t len,
                                     size_t *sent_count) {
  return jb_websocket_broadcast(instance(), type, data, len, sent_count);
}

hal_status_t hal_websocket_broadcast_text(const char *text,
                                          size_t *sent_count) {
  if (text == NULL) {
    if (sent_count != NULL) {
      *sent_count = 0u;
    }
    return HAL_EINVAL;
  }
  return hal_websocket_broadcast(HAL_WEBSOCKET_MESSAGE_TEXT, text, strlen(text),
                                 sent_count);
}

hal_status_t hal_websocket_close(hal_websocket_client_t client,
                                 uint16_t close_code) {
  return jb_websocket_close(instance(), client, close_code);
}
#endif
