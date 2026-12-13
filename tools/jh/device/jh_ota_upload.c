#include "jh_ota_upload.h"
#include "jh_failure.h"
#include "jh_rp_ota_target.h"

#include "hal/core/jh_endian.h"
#include "hal/network/hal_tcp.h"
#include "hal/network/hal_udp.h"
#include "hal/network/ota/jh_ota_protocol.h"
#include "hal/security/hal_crypto.h"
#include "hal/security/jh_secure_random.h"
#include "hal/system/hal_system.h"

#include <jb/array.h>
#include <jb/file.h>
#include <jb/filesystem.h>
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

enum { UDP_CONTROL_MAX = 256, TRANSFER_CHUNK = 1024 };

/* ESP-IDF image header, first segment header and application descriptor. */
enum {
  ESP_IMAGE_MAGIC = 0xE9,
  ESP_IMAGE_MAX_SEGMENTS = 16,
  ESP_CHIP_ID_OFFSET = 12,
  ESP_FIRST_SEGMENT_SIZE_OFFSET = 24 + 4,
  ESP_APP_DESC_OFFSET = 24 + 8,
  ESP_APP_DESC_SIZE = 256,
  ESP_CHIP_ID_ESP32 = 0,
  ESP_CHIP_ID_ESP32S3 = 9,
  ESP_CHIP_ID_UNKNOWN = -1
};

typedef struct {
  const jh_ota_upload_options_t *options;
  const char **operation;
  hal_net_endpoint_t device;
  hal_udp_socket_t control;
  hal_tcp_listener_t listener;
  hal_tcp_socket_t connection;
  jh_ota_invitation_t invitation;
  char key[JH_OTA_MD5_HEX_BUFFER_SIZE];
  unsigned char reply[UDP_CONTROL_MAX + 1u];
} upload_t;

static bool is_hex(const char *text, size_t length) {
  return strlen(text) == length &&
         strspn(text, "0123456789abcdefABCDEF") == length;
}

static hal_status_t failed(upload_t *upload, const char *operation,
                           hal_status_t status) {
  *upload->operation = operation;
  return status;
}

static hal_status_t check_canceled(upload_t *upload) {
  if (upload->options->canceled &&
      upload->options->canceled(upload->options->user))
    return failed(upload, "OTA upload canceled", HAL_ECANCELED);
  return HAL_OK;
}

static int esp_chip_id(const char *name) {
  if (strcmp(name, "esp32s3") == 0)
    return ESP_CHIP_ID_ESP32S3;
  if (strcmp(name, "esp32") == 0)
    return ESP_CHIP_ID_ESP32;
  return ESP_CHIP_ID_UNKNOWN;
}

static hal_status_t
validate_esp_image(upload_t *upload, const jb_file_data_t *image, int chip_id) {
  const unsigned char *data = image->data;
  if (image->length < ESP_APP_DESC_OFFSET + ESP_APP_DESC_SIZE ||
      data[0] != ESP_IMAGE_MAGIC || data[1] == 0 ||
      data[1] > ESP_IMAGE_MAX_SEGMENTS)
    return failed(upload, "invalid ESP-IDF application image header",
                  HAL_EPROTO);

  const uint32_t first_segment =
      jh_load_le32(data + ESP_FIRST_SEGMENT_SIZE_OFFSET);
  if (first_segment < ESP_APP_DESC_SIZE ||
      first_segment > image->length - ESP_APP_DESC_OFFSET ||
      jh_load_le32(data + ESP_APP_DESC_OFFSET) != UINT32_C(0xABCD5432))
    return failed(upload, "invalid ESP-IDF application descriptor", HAL_EPROTO);
  if (jh_load_le16(data + ESP_CHIP_ID_OFFSET) != chip_id)
    return failed(upload, "ESP-IDF application chip ID differs from --target",
                  HAL_ECONFIG);
  return HAL_OK;
}

static hal_status_t sign_rp_image(upload_t *upload, jb_file_data_t *image,
                                  jh_ota_target_t target) {
  jh_ota_image_manifest_t manifest = {0};
  *upload->operation = "invalid RP OTA container header or payload size";
  if (image->length <= JH_OTA_IMAGE_HEADER_SIZE)
    return HAL_EPROTO;
  hal_status_t status = jh_ota_image_manifest_decode(image->data, &manifest);
  if (status != HAL_OK)
    return status;
  const size_t payload_size = image->length - JH_OTA_IMAGE_HEADER_SIZE;
  if (payload_size != manifest.payload_size)
    return HAL_EPROTO;
  if (manifest.target != target)
    return failed(upload, "RP OTA container target differs from --target",
                  HAL_ECONFIG);
  uint8_t digest[JH_OTA_SHA256_BYTES];
  if (!hal_sha256(image->data + JH_OTA_IMAGE_HEADER_SIZE, payload_size,
                  digest) ||
      memcmp(digest, manifest.sha256, sizeof digest) != 0)
    return failed(upload, "RP OTA container payload SHA-256 mismatch",
                  HAL_EPROTO);
  *upload->operation = "cannot sign RP OTA container";
  const size_t key_length =
      upload->options->password[0] ? JH_OTA_MD5_HEX_CHARS : 0u;
  status = jh_ota_image_manifest_sign(&manifest, (const uint8_t *)upload->key,
                                      key_length);
  return status == HAL_OK ? jh_ota_image_manifest_encode(&manifest, image->data)
                          : status;
}

static hal_status_t check_image_digest(upload_t *upload,
                                       const jb_file_data_t *image) {
  const char *text = upload->options->sha256;
  uint8_t expected[JH_OTA_SHA256_BYTES], digest[JH_OTA_SHA256_BYTES];
  if (strlen(text) != 2u * sizeof expected)
    return failed(upload, "invalid OTA image SHA-256", HAL_EINVAL);
  for (size_t i = 0; i < sizeof expected; ++i) {
    const int high = jh_hex_digit(text[2u * i]);
    const int low = jh_hex_digit(text[2u * i + 1u]);
    if (high < 0 || low < 0)
      return failed(upload, "invalid OTA image SHA-256", HAL_EINVAL);
    expected[i] = (uint8_t)(16 * high + low);
  }
  if (!hal_sha256(image->data, image->length, digest) ||
      memcmp(digest, expected, sizeof digest) != 0)
    return failed(upload, "OTA image SHA-256 mismatch", HAL_EPROTO);
  return HAL_OK;
}

static hal_status_t prepare_image(upload_t *upload, jb_file_data_t *image) {
  const jh_ota_upload_options_t *options = upload->options;
  const jh_ota_target_t target = jh_rp_ota_target(options->target);
  const int chip_id = esp_chip_id(options->target);
  const bool esp = chip_id != ESP_CHIP_ID_UNKNOWN;
  if (!esp && target == JH_OTA_TARGET_UNKNOWN)
    return failed(upload, "unsupported OTA image target", HAL_EUNSUPPORTED);
  if (esp && options->output)
    return failed(upload, "--output requires an RP OTA container", HAL_EINVAL);

  /* The RP slot holds the payload. The wire size also counts its header and
   * must fit the 32-bit size in the invitation. */
  const size_t header_size = esp ? 0u : JH_OTA_IMAGE_HEADER_SIZE;
  const bool slot_limited =
      options->slot_size && options->slot_size <= UINT32_MAX - header_size;
  const size_t limit =
      slot_limited ? options->slot_size + header_size : UINT32_MAX;
  *upload->operation = "cannot read OTA image";
  hal_status_t status = jb_file_read(options->file, limit, image);
  if (status == HAL_EOVERFLOW)
    return failed(upload,
                  slot_limited ? "OTA image exceeds the device slot"
                               : "OTA image exceeds the maximum transfer size",
                  status);
  if (status != HAL_OK)
    return status;
  if (!image->length)
    return failed(upload, "OTA image is empty", HAL_EINVAL);

  if (options->sha256) {
    status = check_image_digest(upload, image);
    if (status != HAL_OK)
      return status;
  }
  if (esp)
    return validate_esp_image(upload, image, chip_id);

  status = sign_rp_image(upload, image, target);
  if (status != HAL_OK || !options->output)
    return status;
  *upload->operation = "cannot write signed OTA container";
  bool same = false;
  status = jb_fs_equivalent(options->file, options->output, &same);
  if (status != HAL_OK && status != HAL_ENOENT)
    return status;
  if (same)
    return failed(upload, "signed output must differ from the input image",
                  HAL_EINVAL);
  bool changed = false;
  return jb_file_write_atomic(options->output, image->data, image->length,
                              false, &changed);
}

static bool wait_again(hal_status_t status) {
  return status == HAL_ETIMEOUT || status == HAL_EAGAIN;
}

static hal_status_t wait_slice(upload_t *upload, uint32_t start,
                               uint32_t timeout, uint32_t *slice) {
  const hal_status_t status = check_canceled(upload);
  if (status != HAL_OK)
    return status;
  const uint32_t now = hal_millis();
  if (hal_elapsed_u32(now, start, timeout))
    return HAL_ETIMEOUT;
  const uint32_t remaining = timeout - (uint32_t)(now - start);
  *slice = remaining < 100u ? remaining : 100u;
  return HAL_OK;
}

static hal_status_t send_control(upload_t *upload, const char *message) {
  const size_t size = strlen(message);
  size_t sent = 0u;
  const hal_status_t status = hal_udp_socket_sendto_ex(
      upload->control, message, size, &upload->device, &sent);
  if (status != HAL_OK)
    return status;
  return sent == size ? HAL_OK : HAL_EIO;
}

static hal_status_t receive_control(upload_t *upload) {
  const uint32_t start = hal_millis();
  const uint32_t timeout =
      upload->options->timeout_ms ? upload->options->timeout_ms : 5000u;
  for (;;) {
    uint32_t slice = 0u;
    hal_status_t status = wait_slice(upload, start, timeout, &slice);
    if (status != HAL_OK)
      return status;
    hal_net_endpoint_t peer;
    size_t size = 0u;
    status =
        hal_udp_socket_recvfrom_ex(upload->control, upload->reply,
                                   sizeof upload->reply, &peer, slice, &size);
    if (wait_again(status))
      continue;
    if (status != HAL_OK)
      return status;
    if (!jh_ota_endpoint_equal(&upload->device, &peer))
      continue;
    if (size == 0u || size > UDP_CONTROL_MAX)
      return HAL_EPROTO;
    if (upload->reply[size - 1u] == '\n') {
      --size;
      if (size && upload->reply[size - 1u] == '\r')
        --size;
    }
    for (size_t i = 0; i < size; ++i)
      if (upload->reply[i] < 0x20u || upload->reply[i] > 0x7Eu)
        return HAL_EPROTO;
    if (!size || upload->reply[0] == ' ' || upload->reply[size - 1u] == ' ')
      return HAL_EPROTO;
    upload->reply[size] = '\0';
    return HAL_OK;
  }
}

static hal_status_t device_refused_update(upload_t *upload) {
  return failed(upload, "device refused to start the OTA update", HAL_ESTATE);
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

static hal_status_t answer_challenge(upload_t *upload, const char *nonce) {
  if (!is_hex(nonce, JH_OTA_MD5_HEX_CHARS))
    return failed(upload, "invalid OTA AUTH2 challenge", HAL_EPROTO);
  *upload->operation = "cannot form OTA AUTH2 proof";
  char generated[JH_OTA_MD5_HEX_BUFFER_SIZE];
  hal_status_t status = client_nonce(generated);
  if (status != HAL_OK)
    return status;
  char transcript[JH_OTA_AUTH_TRANSCRIPT_BUFFER_SIZE];
  size_t length = 0u;
  status =
      jh_ota_format_auth_transcript(&upload->invitation, nonce, generated,
                                    transcript, sizeof transcript, &length);
  if (status != HAL_OK)
    return status;
  char tag[JH_OTA_AUTH_TAG_HEX_BUFFER_SIZE];
  if (!hal_hmac_sha256_hex((const uint8_t *)upload->key, JH_OTA_MD5_HEX_CHARS,
                           (const uint8_t *)transcript, length, tag,
                           sizeof tag))
    return HAL_EINTERNAL;
  char answer[4u + JH_OTA_MD5_HEX_CHARS + 1u + JH_OTA_AUTH_TAG_HEX_CHARS + 2u];
  (void)snprintf(answer, sizeof answer, "201 %s %s\n", generated, tag);
  *upload->operation = "cannot send OTA AUTH2 proof";
  status = send_control(upload, answer);
  if (status != HAL_OK)
    return status;
  *upload->operation = "cannot receive OTA AUTH2 result";
  status = receive_control(upload);
  if (status != HAL_OK)
    return status;
  const char *reply = (const char *)upload->reply;
  if (strcmp(reply, "OK") == 0)
    return HAL_OK;
  if (strcmp(reply, "ERR: Update Begin") == 0)
    return device_refused_update(upload);
  return failed(upload, "device rejected OTA AUTH2", HAL_EAUTH);
}

static hal_status_t invite(upload_t *upload) {
  const jh_ota_invitation_t *info = &upload->invitation;
  char message[64];
  (void)snprintf(message, sizeof message, "0 %u %lu %s\n",
                 (unsigned)info->tcp_port, (unsigned long)info->image_size,
                 info->image_md5);
  *upload->operation = "cannot send OTA invitation";
  hal_status_t status = send_control(upload, message);
  if (status != HAL_OK)
    return status;
  *upload->operation = "cannot receive OTA invitation response";
  status = receive_control(upload);
  if (status != HAL_OK)
    return status;
  const char *reply = (const char *)upload->reply;
  if (strncmp(reply, "AUTH2 ", 6u) == 0)
    return answer_challenge(upload, reply + 6u);
  if (strncmp(reply, "AUTH2", 5u) == 0)
    return failed(upload, "invalid OTA AUTH2 challenge", HAL_EPROTO);
  if (strncmp(reply, "AUTH", 4u) == 0)
    return failed(upload, "device requested obsolete OTA authentication",
                  HAL_EAUTH);
  if (strcmp(reply, "ERR: Update Begin") == 0)
    return device_refused_update(upload);
  if (strcmp(reply, "OK") != 0)
    return failed(upload, "device rejected the OTA invitation", HAL_EPROTO);
  if (upload->options->password[0])
    return failed(upload, "device skipped required OTA AUTH2", HAL_EAUTH);
  return HAL_OK;
}

static uint32_t tcp_timeout(const upload_t *upload) {
  return upload->options->timeout_ms ? upload->options->timeout_ms : 8000u;
}

static hal_status_t accept_device(upload_t *upload) {
  *upload->operation = "cannot accept OTA TCP connection";
  const uint32_t start = hal_millis();
  hal_net_endpoint_t peer = {0};
  hal_status_t status;
  do {
    uint32_t slice = 0u;
    status = wait_slice(upload, start, tcp_timeout(upload), &slice);
    if (status != HAL_OK)
      return status;
    status = hal_tcp_listener_accept_ex(upload->listener, &peer, slice,
                                        &upload->connection);
  } while (wait_again(status));
  if (status != HAL_OK)
    return status;
  peer.port = upload->device.port;
  if (!jh_ota_endpoint_equal(&upload->device, &peer))
    return failed(upload, "OTA TCP peer differs from the selected device",
                  HAL_EAUTH);
  return HAL_OK;
}

typedef struct {
  unsigned char data[64];
  size_t next;
  size_t length;
} tcp_reader_t;

static hal_status_t receive_byte(upload_t *upload, tcp_reader_t *reader,
                                 uint32_t start, int *out) {
  while (reader->next == reader->length) {
    uint32_t slice = 0u;
    hal_status_t status =
        wait_slice(upload, start, tcp_timeout(upload), &slice);
    if (status != HAL_OK)
      return status;
    reader->next = 0u;
    status =
        hal_tcp_socket_recv_ex(upload->connection, reader->data,
                               sizeof reader->data, slice, &reader->length);
    if (wait_again(status))
      continue;
    if (status != HAL_OK)
      return status;
    if (!reader->length) {
      *out = EOF;
      return HAL_OK;
    }
  }
  *out = reader->data[reader->next++];
  return HAL_OK;
}

static hal_status_t receive_ack(upload_t *upload, tcp_reader_t *reader,
                                size_t remaining, size_t *ack) {
  const uint32_t start = hal_millis();
  size_t count = 0u;
  for (;;) {
    int byte = 0;
    const hal_status_t status = receive_byte(upload, reader, start, &byte);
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

static hal_status_t send_chunk(upload_t *upload, const unsigned char *data,
                               size_t length) {
  const uint32_t start = hal_millis();
  size_t offset = 0u;
  while (offset < length) {
    uint32_t slice = 0u;
    hal_status_t status =
        wait_slice(upload, start, tcp_timeout(upload), &slice);
    if (status != HAL_OK)
      return status;
    size_t sent = 0u;
    status = hal_tcp_socket_send_ex(upload->connection, data + offset,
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

static hal_status_t transfer(upload_t *upload, const jb_file_data_t *image) {
  tcp_reader_t reader = {0};
  size_t offset = 0u;
  while (offset < image->length) {
    size_t length = image->length - offset;
    if (length > TRANSFER_CHUNK)
      length = TRANSFER_CHUNK;
    *upload->operation = "cannot send OTA image bytes";
    hal_status_t status = send_chunk(upload, image->data + offset, length);
    if (status != HAL_OK)
      return status;
    *upload->operation = "invalid or missing OTA byte acknowledgement";
    for (size_t remaining = length; remaining;) {
      size_t ack = 0u;
      status = receive_ack(upload, &reader, remaining, &ack);
      if (status != HAL_OK)
        return status;
      remaining -= ack;
    }
    offset += length;
    if (upload->options->progress)
      upload->options->progress(upload->options->user, offset, image->length);
  }
  *upload->operation = "device did not confirm OTA completion";
  const uint32_t start = hal_millis();
  const int expected[] = {'O', 'K', EOF};
  for (size_t i = 0; i < COUNTOF(expected); ++i) {
    int byte = 0;
    const hal_status_t status = receive_byte(upload, &reader, start, &byte);
    if (status != HAL_OK)
      return status;
    if (byte != expected[i])
      return HAL_EPROTO;
  }
  return HAL_OK;
}

static hal_status_t open_sockets(upload_t *upload) {
  const jh_ota_upload_options_t *options = upload->options;
  *upload->operation = "cannot resolve OTA upload host";
  hal_status_t status =
      hal_net_resolve_ipv4_ex(options->host, upload->device.addr);
  if (status != HAL_OK)
    return status;
  hal_net_endpoint_t local = {.family = HAL_NET_AF_INET,
                              .addr_len = HAL_NET_IPV4_ADDR_LEN,
                              .port = options->listen_port};
  *upload->operation = "cannot open OTA TCP listener";
  status = hal_tcp_listener_open_ex(&upload->listener);
  if (status == HAL_OK)
    status = hal_tcp_listener_bind_ex(upload->listener, &local);
  if (status == HAL_OK)
    status = hal_tcp_listener_listen_ex(upload->listener, 1u);
  if (status == HAL_OK)
    status = hal_tcp_listener_port_ex(upload->listener,
                                      &upload->invitation.tcp_port);
  if (status != HAL_OK)
    return status;

  *upload->operation = "cannot open OTA UDP control socket";
  local.port = 0u;
  status = hal_udp_socket_open_ex(&upload->control);
  if (status == HAL_OK)
    status = hal_udp_socket_bind_ex(upload->control, &local);
  return status;
}

hal_status_t jh_ota_upload(const jh_ota_upload_options_t *options,
                           jh_ota_upload_result_t *result,
                           const char **operation) {
  upload_t upload = {.options = options,
                     .operation = operation,
                     .device = {.family = HAL_NET_AF_INET,
                                .addr_len = HAL_NET_IPV4_ADDR_LEN,
                                .port = options->port}};
  *result = (jh_ota_upload_result_t){0};
  jb_file_data_t image = {0};
  *operation = "cannot derive OTA password key";
  hal_status_t status =
      jh_ota_derive_password_key(options->password, upload.key);
  if (status == HAL_OK)
    status = check_canceled(&upload);
  if (status == HAL_OK)
    status = prepare_image(&upload, &image);
  if (status == HAL_OK) {
    *operation = "cannot calculate OTA image MD5";
    if (!hal_md5_hex(image.data, image.length, upload.invitation.image_md5,
                     sizeof upload.invitation.image_md5))
      status = HAL_EINTERNAL;
  }
  if (status == HAL_OK)
    status = check_canceled(&upload);
  if (status == HAL_OK)
    status = open_sockets(&upload);
  if (status == HAL_OK)
    status = check_canceled(&upload);
  if (status == HAL_OK) {
    upload.invitation.image_size = (uint32_t)image.length;
    status = invite(&upload);
  }
  if (status == HAL_OK)
    status = accept_device(&upload);
  if (status == HAL_OK)
    status = transfer(&upload, &image);
  if (status == HAL_OK) {
    const uint8_t *ip = upload.device.addr;
    (void)snprintf(result->address, sizeof result->address, "%u.%u.%u.%u",
                   (unsigned)ip[0], (unsigned)ip[1], (unsigned)ip[2],
                   (unsigned)ip[3]);
    result->bytes = upload.invitation.image_size;
  }
  if (upload.connection)
    hal_tcp_socket_close(upload.connection);
  if (upload.listener)
    hal_tcp_listener_close(upload.listener);
  if (upload.control)
    hal_udp_socket_close(upload.control);
  jh_secure_zeroize(upload.key, sizeof upload.key);
  jb_file_release(&image);
  return status;
}

void jh_ota_clear_password(char *password, size_t length) {
  jh_secure_zeroize(password, length);
}
