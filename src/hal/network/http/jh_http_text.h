#ifndef JH_HTTP_TEXT_H
#define JH_HTTP_TEXT_H

#include "hal/network/hal_tcp.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static inline char jh_http_lower_ascii(char value) {
  return value >= 'A' && value <= 'Z' ? (char)(value + ('a' - 'A')) : value;
}

static inline bool jh_http_str_ieq(const char *left, const char *right) {
  if (left == NULL || right == NULL) {
    return false;
  }
  while (*left != '\0' && *right != '\0') {
    if (jh_http_lower_ascii(*left++) != jh_http_lower_ascii(*right++)) {
      return false;
    }
  }
  return *left == '\0' && *right == '\0';
}

static inline bool jh_http_append_text(char *out, size_t out_size, size_t *pos,
                                       const char *text) {
  const size_t len = strlen(text);
  if (*pos + len >= out_size) {
    return false;
  }
  memcpy(out + *pos, text, len);
  *pos += len;
  out[*pos] = '\0';
  return true;
}

#ifdef HAL_ENABLE_TCP
static inline bool jh_http_send_all(hal_tcp_socket_t socket, const void *data,
                                    size_t len) {
  const uint8_t *bytes = (const uint8_t *)data;
  size_t sent = 0u;
  while (sent < len) {
    const int result = hal_tcp_socket_send(socket, bytes + sent, len - sent);
    if (result <= 0) {
      return false;
    }
    sent += (size_t)result;
  }
  return true;
}
#endif

#endif
