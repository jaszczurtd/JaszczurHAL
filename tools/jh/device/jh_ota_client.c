#include "jh_ota_client.h"

#include "hal/security/hal_crypto.h"
#include "hal/security/jh_secure_random.h"
#include "hal/system/hal_system.h"

#include <jb/array.h>
#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>

#include <bcrypt.h>
#elif defined(__linux__)
#include <errno.h>
#include <sys/random.h>
#else
#include <stdlib.h>
#endif

enum { TRANSFER_CHUNK = 1024 };

static bool is_hex(const char *text, size_t length) {
  return strlen(text) == length &&
         strspn(text, "0123456789abcdefABCDEF") == length;
}

hal_status_t jh_ota_client_failed(jh_ota_client_t *client,
                                  const char *operation, hal_status_t status) {
  *client->operation = operation;
  return status;
}

hal_status_t jh_ota_client_check(jh_ota_client_t *client) {
  if (client->options->canceled &&
      client->options->canceled(client->options->user))
    return jh_ota_client_failed(client, "OTA upload canceled", HAL_ECANCELED);
  return HAL_OK;
}

hal_status_t jh_ota_client_init(jh_ota_client_t *client,
                                const jh_ota_upload_options_t *options,
                                const char **operation) {
  *client = (jh_ota_client_t){.options = options,
                              .operation = operation,
                              .device = {.family = HAL_NET_AF_INET,
                                         .addr_len = HAL_NET_IPV4_ADDR_LEN,
                                         .port = options->port}};
  *operation = "cannot derive OTA password key";
  return jh_ota_derive_password_key(options->password, client->key);
}

void jh_ota_client_close(jh_ota_client_t *client) {
  if (client->connection)
    hal_tcp_socket_close(client->connection);
  if (client->listener)
    hal_tcp_listener_close(client->listener);
  if (client->control)
    hal_udp_socket_close(client->control);
  client->connection = NULL;
  client->listener = NULL;
  client->control = NULL;
  jh_secure_zeroize(client->key, sizeof client->key);
}

hal_status_t jh_ota_client_announce(jh_ota_client_t *client,
                                    const unsigned char *image, size_t length) {
  *client->operation = "cannot calculate OTA image MD5";
  client->invitation.image_size = (uint32_t)length;
  return hal_md5_hex(image, length, client->invitation.image_md5,
                     sizeof client->invitation.image_md5)
             ? HAL_OK
             : HAL_EINTERNAL;
}

static bool wait_again(hal_status_t status) {
  return status == HAL_ETIMEOUT || status == HAL_EAGAIN;
}

static hal_status_t wait_slice(jh_ota_client_t *client, uint32_t start,
                               uint32_t timeout, uint32_t *slice) {
  const hal_status_t status = jh_ota_client_check(client);
  if (status != HAL_OK)
    return status;
  const uint32_t now = hal_millis();
  if (hal_elapsed_u32(now, start, timeout))
    return HAL_ETIMEOUT;
  const uint32_t remaining = timeout - (uint32_t)(now - start);
  *slice = remaining < 100u ? remaining : 100u;
  return HAL_OK;
}

static hal_status_t send_control(jh_ota_client_t *client, const char *message) {
  const size_t size = strlen(message);
  size_t sent = 0u;
  const hal_status_t status = hal_udp_socket_sendto_ex(
      client->control, message, size, &client->device, &sent);
  if (status != HAL_OK)
    return status;
  return sent == size ? HAL_OK : HAL_EIO;
}

/* The size bytes of reply as one control line without its LF or CRLF. */
static hal_status_t take_control_line(jh_ota_client_t *client, size_t size) {
  if (size == 0u || size > JH_OTA_CONTROL_MAX)
    return HAL_EPROTO;
  if (client->reply[size - 1u] == '\n') {
    --size;
    if (size && client->reply[size - 1u] == '\r')
      --size;
  }
  for (size_t i = 0; i < size; ++i)
    if (client->reply[i] < 0x20u || client->reply[i] > 0x7Eu)
      return HAL_EPROTO;
  if (!size || client->reply[0] == ' ' || client->reply[size - 1u] == ' ')
    return HAL_EPROTO;
  client->reply[size] = '\0';
  return HAL_OK;
}

static hal_status_t receive_control(jh_ota_client_t *client) {
  const uint32_t start = hal_millis();
  const uint32_t timeout =
      client->options->timeout_ms ? client->options->timeout_ms : 5000u;
  for (;;) {
    uint32_t slice = 0u;
    hal_status_t status = wait_slice(client, start, timeout, &slice);
    if (status != HAL_OK)
      return status;
    hal_net_endpoint_t peer;
    size_t size = 0u;
    status =
        hal_udp_socket_recvfrom_ex(client->control, client->reply,
                                   sizeof client->reply, &peer, slice, &size);
    if (wait_again(status))
      continue;
    if (status != HAL_OK)
      return status;
    if (jh_ota_endpoint_equal(&client->device, &peer))
      return take_control_line(client, size);
  }
}

static hal_status_t device_refused_update(jh_ota_client_t *client) {
  return jh_ota_client_failed(client, "device refused to start the OTA update",
                              HAL_ESTATE);
}

static hal_status_t client_nonce(char out[JH_OTA_MD5_HEX_BUFFER_SIZE]) {
  uint8_t data[16];
#if defined(_WIN32)
  if (BCryptGenRandom(NULL, data, (ULONG)sizeof data,
                      BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
    return HAL_EIO;
#elif defined(__linux__)
  size_t filled = 0u;
  while (filled < sizeof data) {
    const ssize_t count = getrandom(data + filled, sizeof data - filled, 0);
    if (count < 0 && errno == EINTR)
      continue;
    if (count <= 0)
      return HAL_EIO;
    filled += (size_t)count;
  }
#else
  arc4random_buf(data, sizeof data);
#endif
  static const char hex[] = "0123456789abcdef";
  for (size_t i = 0; i < sizeof data; ++i) {
    out[2u * i] = hex[data[i] >> 4u];
    out[2u * i + 1u] = hex[data[i] & 15u];
  }
  out[2u * sizeof data] = '\0';
  return HAL_OK;
}

hal_status_t jh_ota_client_form_proof(jh_ota_client_t *client) {
  *client->operation = "cannot form OTA AUTH2 proof";
  char generated[JH_OTA_MD5_HEX_BUFFER_SIZE];
  hal_status_t status = client_nonce(generated);
  if (status != HAL_OK)
    return status;
  char transcript[JH_OTA_AUTH_TRANSCRIPT_BUFFER_SIZE];
  size_t length = 0u;
  status = jh_ota_format_auth_transcript(&client->invitation, client->nonce,
                                         generated, transcript,
                                         sizeof transcript, &length);
  if (status != HAL_OK)
    return status;
  char tag[JH_OTA_AUTH_TAG_HEX_BUFFER_SIZE];
  if (!hal_hmac_sha256_hex((const uint8_t *)client->key, JH_OTA_MD5_HEX_CHARS,
                           (const uint8_t *)transcript, length, tag,
                           sizeof tag))
    return HAL_EINTERNAL;
  (void)snprintf(client->proof, sizeof client->proof, "201 %s %s\n", generated,
                 tag);
  return HAL_OK;
}

hal_status_t jh_ota_client_send_proof(jh_ota_client_t *client) {
  *client->operation = "cannot send OTA AUTH2 proof";
  hal_status_t status = send_control(client, client->proof);
  if (status != HAL_OK)
    return status;
  *client->operation = "cannot receive OTA AUTH2 result";
  status = receive_control(client);
  if (status != HAL_OK)
    return status;
  const char *reply = (const char *)client->reply;
  if (strcmp(reply, "OK") == 0)
    return HAL_OK;
  if (strcmp(reply, "ERR: Update Begin") == 0)
    return device_refused_update(client);
  return jh_ota_client_failed(client, "device rejected OTA AUTH2", HAL_EAUTH);
}

/* What the reply to the invitation asks for. */
static hal_status_t take_answer(jh_ota_client_t *client) {
  const char *reply = (const char *)client->reply;
  if (strncmp(reply, "AUTH2 ", 6u) == 0 &&
      is_hex(reply + 6u, JH_OTA_MD5_HEX_CHARS)) {
    memcpy(client->nonce, reply + 6u, sizeof client->nonce);
    return HAL_OK;
  }
  if (strncmp(reply, "AUTH2", 5u) == 0)
    return jh_ota_client_failed(client, "invalid OTA AUTH2 challenge",
                                HAL_EPROTO);
  if (strncmp(reply, "AUTH", 4u) == 0)
    return jh_ota_client_failed(
        client, "device requested obsolete OTA authentication", HAL_EAUTH);
  if (strcmp(reply, "ERR: Update Begin") == 0)
    return device_refused_update(client);
  if (strcmp(reply, "OK") != 0)
    return jh_ota_client_failed(client, "device rejected the OTA invitation",
                                HAL_EPROTO);
  if (client->options->password[0])
    return jh_ota_client_failed(client, "device skipped required OTA AUTH2",
                                HAL_EAUTH);
  return HAL_OK;
}

hal_status_t jh_ota_client_invite(jh_ota_client_t *client) {
  const jh_ota_invitation_t *info = &client->invitation;
  char message[64];
  (void)snprintf(message, sizeof message, "%u %u %lu %s\n",
                 (unsigned)info->command, (unsigned)info->tcp_port,
                 (unsigned long)info->image_size, info->image_md5);
  client->nonce[0] = '\0';
  *client->operation = "cannot send OTA invitation";
  hal_status_t status = send_control(client, message);
  if (status != HAL_OK)
    return status;
  *client->operation = "cannot receive OTA invitation response";
  status = receive_control(client);
  return status == HAL_OK ? take_answer(client) : status;
}

static uint32_t tcp_timeout(const jh_ota_client_t *client) {
  return client->options->timeout_ms ? client->options->timeout_ms : 8000u;
}

hal_status_t jh_ota_client_accept(jh_ota_client_t *client) {
  *client->operation = "cannot accept OTA TCP connection";
  const uint32_t start = hal_millis();
  hal_net_endpoint_t peer = {0};
  hal_status_t status;
  do {
    uint32_t slice = 0u;
    status = wait_slice(client, start, tcp_timeout(client), &slice);
    if (status != HAL_OK)
      return status;
    status = hal_tcp_listener_accept_ex(client->listener, &peer, slice,
                                        &client->connection);
  } while (wait_again(status));
  if (status != HAL_OK)
    return status;
  peer.port = client->device.port;
  if (!jh_ota_endpoint_equal(&client->device, &peer))
    return jh_ota_client_failed(
        client, "OTA TCP peer differs from the selected device", HAL_EAUTH);
  return HAL_OK;
}

static hal_status_t receive_byte(jh_ota_client_t *client, uint32_t start,
                                 int *out) {
  while (client->next == client->end) {
    uint32_t slice = 0u;
    hal_status_t status =
        wait_slice(client, start, tcp_timeout(client), &slice);
    if (status != HAL_OK)
      return status;
    client->next = 0u;
    status = hal_tcp_socket_recv_ex(client->connection, client->stream,
                                    sizeof client->stream, slice, &client->end);
    if (wait_again(status))
      continue;
    if (status != HAL_OK)
      return status;
    if (!client->end) {
      client->closed = true;
      *out = EOF;
      return HAL_OK;
    }
  }
  *out = client->stream[client->next++];
  return HAL_OK;
}

static hal_status_t receive_ack(jh_ota_client_t *client, size_t remaining,
                                size_t *ack) {
  const uint32_t start = hal_millis();
  size_t count = 0u;
  for (;;) {
    int byte = 0;
    const hal_status_t status = receive_byte(client, start, &byte);
    if (status != HAL_OK)
      return status;
    if (byte == '\n' && count) {
      *ack = count;
      return HAL_OK;
    }
    if (byte < '0' || byte > '9' || (byte == '0' && !count))
      return HAL_EPROTO;
    count = 10u * count + (size_t)(byte - '0');
    if (count > remaining)
      return HAL_EPROTO;
  }
}

static hal_status_t send_chunk(jh_ota_client_t *client,
                               const unsigned char *data, size_t length) {
  const uint32_t start = hal_millis();
  size_t offset = 0u;
  while (offset < length) {
    uint32_t slice = 0u;
    hal_status_t status =
        wait_slice(client, start, tcp_timeout(client), &slice);
    if (status != HAL_OK)
      return status;
    size_t sent = 0u;
    status = hal_tcp_socket_send_ex(client->connection, data + offset,
                                    length - offset, &sent);
    if (status == HAL_EAGAIN) {
      hal_delay_ms(1u);
      continue;
    }
    if (status != HAL_OK)
      return status;
    if (!sent)
      return HAL_EIO;
    offset += sent;
  }
  return HAL_OK;
}

hal_status_t jh_ota_client_transfer(jh_ota_client_t *client,
                                    const unsigned char *image, size_t length) {
  while (client->acknowledged < length) {
    size_t remaining = length - client->acknowledged;
    if (remaining > TRANSFER_CHUNK)
      remaining = TRANSFER_CHUNK;
    *client->operation = "cannot send OTA image bytes";
    hal_status_t status =
        send_chunk(client, image + client->acknowledged, remaining);
    if (status != HAL_OK)
      return status;
    *client->operation = "invalid or missing OTA byte acknowledgement";
    while (remaining) {
      size_t ack = 0u;
      status = receive_ack(client, remaining, &ack);
      if (status != HAL_OK)
        return status;
      remaining -= ack;
      client->acknowledged += ack;
    }
    if (client->options->progress)
      client->options->progress(client->options->user, client->acknowledged,
                                length);
  }
  return HAL_OK;
}

hal_status_t jh_ota_client_confirm(jh_ota_client_t *client) {
  *client->operation = "device did not confirm OTA completion";
  const uint32_t start = hal_millis();
  const int expected[] = {'O', 'K', EOF};
  for (size_t i = 0; i < COUNTOF(expected); ++i) {
    int byte = 0;
    const hal_status_t status = receive_byte(client, start, &byte);
    if (status != HAL_OK)
      return status;
    if (byte != expected[i])
      return HAL_EPROTO;
  }
  return HAL_OK;
}

hal_status_t jh_ota_client_open_control(jh_ota_client_t *client) {
  const hal_net_endpoint_t local = {.family = HAL_NET_AF_INET,
                                    .addr_len = HAL_NET_IPV4_ADDR_LEN};
  hal_udp_socket_t control = NULL;
  *client->operation = "cannot open OTA UDP control socket";
  hal_status_t status = hal_udp_socket_open_ex(&control);
  if (status == HAL_OK)
    status = hal_udp_socket_bind_ex(control, &local);
  /* Closed only now, the former socket cannot give its port to the new one. */
  if (client->control)
    hal_udp_socket_close(client->control);
  client->control = control;
  return status;
}

hal_status_t jh_ota_client_open(jh_ota_client_t *client) {
  const jh_ota_upload_options_t *options = client->options;
  *client->operation = "cannot resolve OTA upload host";
  hal_status_t status =
      hal_net_resolve_ipv4_ex(options->host, client->device.addr);
  if (status != HAL_OK)
    return status;
  const hal_net_endpoint_t local = {.family = HAL_NET_AF_INET,
                                    .addr_len = HAL_NET_IPV4_ADDR_LEN,
                                    .port = options->listen_port};
  *client->operation = "cannot open OTA TCP listener";
  status = hal_tcp_listener_open_ex(&client->listener);
  if (status == HAL_OK)
    status = hal_tcp_listener_bind_ex(client->listener, &local);
  if (status == HAL_OK)
    status = hal_tcp_listener_listen_ex(client->listener, 1u);
  if (status == HAL_OK)
    status = hal_tcp_listener_port_ex(client->listener,
                                      &client->invitation.tcp_port);
  return status == HAL_OK ? jh_ota_client_open_control(client) : status;
}
