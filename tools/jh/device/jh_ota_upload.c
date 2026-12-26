#include "jh_failure.h"
#include "jh_ota_client.h"
#include "jh_rp_ota_target.h"

#include "hal/core/jh_endian.h"
#include "hal/security/hal_crypto.h"
#include "hal/security/jh_secure_random.h"

#include <jb/file.h>
#include <jb/filesystem.h>
#include <stdio.h>
#include <string.h>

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

static int esp_chip_id(const char *name) {
  if (strcmp(name, "esp32s3") == 0)
    return ESP_CHIP_ID_ESP32S3;
  if (strcmp(name, "esp32") == 0)
    return ESP_CHIP_ID_ESP32;
  return ESP_CHIP_ID_UNKNOWN;
}

static hal_status_t validate_esp_image(jh_ota_client_t *client,
                                       const jb_file_data_t *image,
                                       int chip_id) {
  const unsigned char *data = image->data;
  if (image->length < ESP_APP_DESC_OFFSET + ESP_APP_DESC_SIZE ||
      data[0] != ESP_IMAGE_MAGIC || data[1] == 0 ||
      data[1] > ESP_IMAGE_MAX_SEGMENTS)
    return jh_ota_client_failed(
        client, "invalid ESP-IDF application image header", HAL_EPROTO);

  const uint32_t first_segment =
      jh_load_le32(data + ESP_FIRST_SEGMENT_SIZE_OFFSET);
  if (first_segment < ESP_APP_DESC_SIZE ||
      first_segment > image->length - ESP_APP_DESC_OFFSET ||
      jh_load_le32(data + ESP_APP_DESC_OFFSET) != UINT32_C(0xABCD5432))
    return jh_ota_client_failed(
        client, "invalid ESP-IDF application descriptor", HAL_EPROTO);
  if (jh_load_le16(data + ESP_CHIP_ID_OFFSET) != chip_id)
    return jh_ota_client_failed(
        client, "ESP-IDF application chip ID differs from --target",
        HAL_ECONFIG);
  return HAL_OK;
}

static hal_status_t sign_rp_image(jh_ota_client_t *client,
                                  jb_file_data_t *image,
                                  jh_ota_target_t target) {
  jh_ota_image_manifest_t manifest = {0};
  *client->operation = "invalid RP OTA container header or payload size";
  if (image->length <= JH_OTA_IMAGE_HEADER_SIZE)
    return HAL_EPROTO;
  hal_status_t status = jh_ota_image_manifest_decode(image->data, &manifest);
  if (status != HAL_OK)
    return status;
  const size_t payload_size = image->length - JH_OTA_IMAGE_HEADER_SIZE;
  if (payload_size != manifest.payload_size)
    return HAL_EPROTO;
  if (manifest.target != target)
    return jh_ota_client_failed(
        client, "RP OTA container target differs from --target", HAL_ECONFIG);
  uint8_t digest[JH_OTA_SHA256_BYTES];
  if (!hal_sha256(image->data + JH_OTA_IMAGE_HEADER_SIZE, payload_size,
                  digest) ||
      memcmp(digest, manifest.sha256, sizeof digest) != 0)
    return jh_ota_client_failed(
        client, "RP OTA container payload SHA-256 mismatch", HAL_EPROTO);
  *client->operation = "cannot sign RP OTA container";
  const size_t key_length =
      client->options->password[0] ? JH_OTA_MD5_HEX_CHARS : 0u;
  status = jh_ota_image_manifest_sign(&manifest, (const uint8_t *)client->key,
                                      key_length);
  return status == HAL_OK ? jh_ota_image_manifest_encode(&manifest, image->data)
                          : status;
}

static hal_status_t check_image_digest(jh_ota_client_t *client,
                                       const jb_file_data_t *image) {
  const char *text = client->options->sha256;
  uint8_t expected[JH_OTA_SHA256_BYTES], digest[JH_OTA_SHA256_BYTES];
  if (strlen(text) != 2u * sizeof expected)
    return jh_ota_client_failed(client, "invalid OTA image SHA-256",
                                HAL_EINVAL);
  for (size_t i = 0; i < sizeof expected; ++i) {
    const int high = jh_hex_digit(text[2u * i]);
    const int low = jh_hex_digit(text[2u * i + 1u]);
    if (high < 0 || low < 0)
      return jh_ota_client_failed(client, "invalid OTA image SHA-256",
                                  HAL_EINVAL);
    expected[i] = (uint8_t)(16 * high + low);
  }
  if (!hal_sha256(image->data, image->length, digest) ||
      memcmp(digest, expected, sizeof digest) != 0)
    return jh_ota_client_failed(client, "OTA image SHA-256 mismatch",
                                HAL_EPROTO);
  return HAL_OK;
}

static hal_status_t prepare_image(jh_ota_client_t *client,
                                  jb_file_data_t *image) {
  const jh_ota_upload_options_t *options = client->options;
  const jh_ota_target_t target = jh_rp_ota_target(options->target);
  const int chip_id = esp_chip_id(options->target);
  const bool esp = chip_id != ESP_CHIP_ID_UNKNOWN;
  if (!esp && target == JH_OTA_TARGET_UNKNOWN)
    return jh_ota_client_failed(client, "unsupported OTA image target",
                                HAL_EUNSUPPORTED);
  if (esp && options->output)
    return jh_ota_client_failed(client, "--output requires an RP OTA container",
                                HAL_EINVAL);

  /* The RP slot holds the payload. The wire size also counts its header and
   * must fit the 32-bit size in the invitation. */
  const size_t header_size = esp ? 0u : JH_OTA_IMAGE_HEADER_SIZE;
  const bool slot_limited =
      options->slot_size && options->slot_size <= UINT32_MAX - header_size;
  const size_t limit =
      slot_limited ? options->slot_size + header_size : UINT32_MAX;
  *client->operation = "cannot read OTA image";
  hal_status_t status = jb_file_read(options->file, limit, image);
  if (status == HAL_EOVERFLOW)
    return jh_ota_client_failed(
        client,
        slot_limited ? "OTA image exceeds the device slot"
                     : "OTA image exceeds the maximum transfer size",
        status);
  if (status != HAL_OK)
    return status;
  if (!image->length)
    return jh_ota_client_failed(client, "OTA image is empty", HAL_EINVAL);

  if (options->sha256) {
    status = check_image_digest(client, image);
    if (status != HAL_OK)
      return status;
  }
  if (esp)
    return validate_esp_image(client, image, chip_id);

  status = sign_rp_image(client, image, target);
  if (status != HAL_OK || !options->output)
    return status;
  *client->operation = "cannot write signed OTA container";
  bool same = false;
  status = jb_fs_equivalent(options->file, options->output, &same);
  if (status != HAL_OK && status != HAL_ENOENT)
    return status;
  if (same)
    return jh_ota_client_failed(
        client, "signed output must differ from the input image", HAL_EINVAL);
  bool changed = false;
  return jb_file_write_atomic(options->output, image->data, image->length,
                              false, &changed);
}

static hal_status_t answer_challenge(jh_ota_client_t *client) {
  if (!client->nonce[0])
    return HAL_OK;
  const hal_status_t status = jh_ota_client_form_proof(client);
  return status == HAL_OK ? jh_ota_client_send_proof(client) : status;
}

hal_status_t jh_ota_upload(const jh_ota_upload_options_t *options,
                           jh_ota_upload_result_t *result,
                           const char **operation) {
  jh_ota_client_t client;
  jb_file_data_t image = {0};
  *result = (jh_ota_upload_result_t){0};
  hal_status_t status = jh_ota_client_init(&client, options, operation);
  if (status == HAL_OK)
    status = jh_ota_client_check(&client);
  if (status == HAL_OK)
    status = prepare_image(&client, &image);
  if (status == HAL_OK)
    status = jh_ota_client_announce(&client, image.data, image.length);
  if (status == HAL_OK)
    status = jh_ota_client_check(&client);
  if (status == HAL_OK)
    status = jh_ota_client_open(&client);
  if (status == HAL_OK)
    status = jh_ota_client_check(&client);
  if (status == HAL_OK) {
    status = jh_ota_client_invite(&client);
    result->unanswered = status == HAL_ETIMEOUT;
  }
  if (status == HAL_OK)
    status = answer_challenge(&client);
  if (status == HAL_OK)
    status = jh_ota_client_accept(&client);
  if (status == HAL_OK)
    status = jh_ota_client_transfer(&client, image.data, image.length);
  if (status == HAL_OK)
    status = jh_ota_client_confirm(&client);
  if (status == HAL_OK) {
    const uint8_t *ip = client.device.addr;
    (void)snprintf(result->address, sizeof result->address, "%u.%u.%u.%u",
                   (unsigned)ip[0], (unsigned)ip[1], (unsigned)ip[2],
                   (unsigned)ip[3]);
    result->bytes = client.invitation.image_size;
  }
  jh_ota_client_close(&client);
  jb_file_release(&image);
  return status;
}

void jh_ota_clear_password(char *password, size_t length) {
  jh_secure_zeroize(password, length);
}
