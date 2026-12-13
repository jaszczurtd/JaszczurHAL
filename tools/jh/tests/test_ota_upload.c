#include "hal/core/jh_endian.h"
#include "hal/network/hal_tcp.h"
#include "hal/network/hal_udp.h"
#include "hal/network/ota/jh_ota_image.h"
#include "hal/network/ota/jh_ota_protocol.h"
#include "hal/security/hal_crypto.h"
#include "jh_ota_upload.h"

#include <ctype.h>
#include <jb/array.h>
#include <jb/file.h>
#include <stdio.h>
#include <string.h>

static unsigned failures;

static bool expect(bool condition, const char *description) {
  if (!condition) {
    fprintf(stderr, "FAIL: %s\n", description);
    ++failures;
  }
  return condition;
}

static const char password[] = "fixture-password";
static const char nonce[] = "B0c0ffee00112233445566778899ABCD";
static const char normalized_nonce[] = "b0c0ffee00112233445566778899abcd";

enum behavior {
  AUTH2_OK,
  EMPTY_OK,
  SKIP_AUTH2,
  LEGACY_AUTH,
  BAD_CHALLENGE,
  BAD_INVITATION,
  BAD_CONTROL,
  WRONG_PEER,
  WRONG_PROOF,
  UPDATE_REFUSED,
  BAD_ACK,
  BAD_FINAL,
  CANCEL
};

typedef struct {
  const char *data;
  size_t size;
} reply_t;

#define REPLY(text)                                                            \
  { text, sizeof text - 1u }

/* Device replies the client must refuse: control lines with padding, bare CR,
 * control bytes or non-ASCII bytes, and acknowledgements that are zero, have
 * a sign, leading zero, padding or CR, or exceed the unacknowledged bytes. */
static const reply_t invalid_control_lines[] = {
    REPLY(" OK\n"),  REPLY("OK \n"),        REPLY("OK\r"), REPLY("OK\n\n"),
    REPLY("OK\0\n"), REPLY("OK\x1b[31m\n"), REPLY("\xff")};
/* Invitation answers that must not lead to a transfer: the pre-AUTH2 reply
 * and an AUTH2 challenge with an extra field. */
static const reply_t invalid_invitation_replies[] = {
    REPLY("200 0123456789abcdef0123456789abcdef\n"),
    REPLY("AUTH2 00112233445566778899aabbccddeeff extra\n")};
static const reply_t invalid_acknowledgements[] = {
    REPLY("0\n"),  REPLY("01\n"),  REPLY("+1\n"),
    REPLY("1 \n"), REPLY("1\r\n"), REPLY("1025\n")};

typedef struct {
  hal_udp_socket_t control;
  hal_tcp_socket_t connection;
  hal_net_endpoint_t client;
  jh_ota_invitation_t invitation;
  const unsigned char *expected;
  size_t size;
  size_t read;
  size_t acknowledged;
  size_t reported;
  unsigned phase;
  enum behavior behavior;
  const reply_t *reply; /* Sent by BAD_INVITATION, BAD_CONTROL and BAD_ACK. */
} responder_t;

static bool send_udp_bytes(responder_t *server, hal_udp_socket_t socket,
                           const char *message, size_t size) {
  size_t sent = 0u;
  return expect(hal_udp_socket_sendto_ex(socket, message, size, &server->client,
                                         &sent) == HAL_OK &&
                    sent == size,
                "send simulated OTA control reply");
}

static bool send_udp(responder_t *server, hal_udp_socket_t socket,
                     const char *message) {
  return send_udp_bytes(server, socket, message, strlen(message));
}

static bool send_tcp_bytes(responder_t *server, const char *message,
                           size_t size) {
  size_t sent = 0u;
  return expect(hal_tcp_socket_send_ex(server->connection, message, size,
                                       &sent) == HAL_OK &&
                    sent == size,
                "send simulated OTA TCP response");
}

static bool send_tcp(responder_t *server, const char *message) {
  return send_tcp_bytes(server, message, strlen(message));
}

static bool connect_to_listener(responder_t *server) {
  hal_net_endpoint_t callback = server->client;
  callback.port = server->invitation.tcp_port;
  server->phase = 2u;
  if (server->behavior == WRONG_PEER) {
    /* The device answers from 127.0.0.2; connect from 127.0.0.1 instead and
     * leave the connection to the client. */
    static const uint8_t loopback[] = {127u, 0u, 0u, 1u};
    memcpy(callback.addr, loopback, sizeof loopback);
    server->phase = 3u;
  }
  return expect(hal_tcp_socket_open_ex(&server->connection) == HAL_OK &&
                    hal_tcp_socket_connect_ex(server->connection, &callback,
                                              1000u) == HAL_OK,
                "device can connect to the advertised callback port");
}

static bool handle_invitation(responder_t *server, const uint8_t *request,
                              size_t length) {
  char md5[JH_OTA_MD5_HEX_BUFFER_SIZE];
  if (!expect(
          jh_ota_parse_invitation(request, length, &server->invitation) ==
                  HAL_OK &&
              server->invitation.command == 0u &&
              server->invitation.image_size == server->size &&
              hal_md5_hex(server->expected, server->size, md5, sizeof md5) &&
              strcmp(md5, server->invitation.image_md5) == 0,
          "advertise command 0 and the exact image size and MD5"))
    return false;
  server->phase = 1u;
  switch (server->behavior) {
  case LEGACY_AUTH:
    return send_udp(server, server->control, "AUTH 123456");
  case SKIP_AUTH2:
    return send_udp(server, server->control, "OK");
  case BAD_CHALLENGE:
    return send_udp(server, server->control, "AUTH2 invalid");
  case BAD_INVITATION:
    return send_udp_bytes(server, server->control, server->reply->data,
                          server->reply->size);
  case EMPTY_OK:
    return send_udp(server, server->control, "OK") &&
           connect_to_listener(server);
  case CANCEL:
    return true;
  default:
    break;
  }

  hal_udp_socket_t unrelated = NULL;
  const hal_net_endpoint_t local = {.family = HAL_NET_AF_INET,
                                    .addr_len = HAL_NET_IPV4_ADDR_LEN};
  if (expect(hal_udp_socket_open_ex(&unrelated) == HAL_OK &&
                 hal_udp_socket_bind_ex(unrelated, &local) == HAL_OK,
             "bind a second UDP endpoint")) {
    (void)send_udp(server, unrelated, "AUTH outdated");
  }
  if (unrelated) {
    hal_udp_socket_close(unrelated);
  }
  char reply[64];
  (void)snprintf(reply, sizeof reply, "AUTH2 %s\r\n", nonce);
  return send_udp(server, server->control, reply);
}

static bool handle_proof(responder_t *server, const uint8_t *request,
                         size_t length) {
  jh_ota_auth_response_t proof = {0};
  if (!expect(jh_ota_parse_auth_response(request, length, &proof) == HAL_OK,
              "send an AUTH2 response in the device format"))
    return false;
  char key[JH_OTA_MD5_HEX_BUFFER_SIZE];
  char transcript[JH_OTA_AUTH_TRANSCRIPT_BUFFER_SIZE];
  char expected[JH_OTA_AUTH_TAG_HEX_BUFFER_SIZE];
  const int count = snprintf(
      transcript, sizeof transcript, "JHOTA-AUTH-2:0:%u:%lu:%s:%s:%s",
      (unsigned)server->invitation.tcp_port,
      (unsigned long)server->invitation.image_size,
      server->invitation.image_md5, normalized_nonce, proof.client_nonce);
  if (!expect(hal_md5_hex((const uint8_t *)password, strlen(password), key,
                          sizeof key) &&
                  count > 0 && (size_t)count < sizeof transcript &&
                  hal_hmac_sha256_hex((const uint8_t *)key, strlen(key),
                                      (const uint8_t *)transcript,
                                      (size_t)count, expected, sizeof expected),
              "calculate the expected AUTH2 proof"))
    return false;
  const bool valid = strcmp(proof.response, expected) == 0;
  if (!expect(valid == (server->behavior != WRONG_PROOF),
              "bind the password proof to the invitation and both nonces"))
    return false;
  if (!valid)
    return send_udp(server, server->control, "Authentication Failed");
  if (server->behavior == UPDATE_REFUSED)
    return send_udp(server, server->control, "ERR: Update Begin");
  /* A lax parser would read these as "OK" or as a rejection (HAL_EAUTH). */
  if (server->behavior == BAD_CONTROL)
    return send_udp_bytes(server, server->control, server->reply->data,
                          server->reply->size);
  return send_udp(server, server->control, "OK\n") &&
         connect_to_listener(server);
}

static bool acknowledge(responder_t *server) {
  uint8_t received_bytes[1024];
  size_t count = 0u;
  const hal_status_t status = hal_tcp_socket_recv_ex(
      server->connection, received_bytes, sizeof received_bytes, 0u, &count);
  if (status == HAL_EAGAIN || status == HAL_ETIMEOUT)
    return true;
  if (!expect(status == HAL_OK && count &&
                  count <= server->size - server->read &&
                  memcmp(received_bytes, server->expected + server->read,
                         count) == 0,
              "send only the expected bytes to the device"))
    return false;
  server->read += count;
  const size_t chunk_end = server->acknowledged + 1024u < server->size
                               ? server->acknowledged + 1024u
                               : server->size;
  if (server->read < chunk_end)
    return true;
  if (server->behavior == BAD_ACK)
    return send_tcp_bytes(server, server->reply->data, server->reply->size);
  const size_t chunk = chunk_end - server->acknowledged;
  server->acknowledged = chunk_end;
  char fragment[64];
  /* Send two ACKs for the chunk. The last TCP read can include the final
   * confirmation along with both acknowledgements. */
  (void)snprintf(fragment, sizeof fragment, "1\n%zu\n%s", chunk - 1u,
                 chunk_end < server->size
                     ? ""
                     : (server->behavior == BAD_FINAL ? "OK!" : "OK"));
  if (!send_tcp(server, fragment))
    return false;
  if (chunk_end == server->size) {
    hal_tcp_socket_close(server->connection);
    server->connection = NULL;
    server->phase = 3u;
  }
  return true;
}

/* Drive the fake device between the client's timed waits. Loopback uses the
 * real TCP/UDP implementation on both POSIX and Winsock. */
static bool drive_device(void *user) {
  responder_t *server = user;
  if (server->phase == 3u)
    return false;
  if (server->phase == 2u)
    return !acknowledge(server);
  uint8_t message[256];
  size_t length = 0u;
  const hal_status_t status = hal_udp_socket_recvfrom_ex(
      server->control, message, sizeof message, &server->client, 0u, &length);
  if (status == HAL_EAGAIN || status == HAL_ETIMEOUT)
    return false;
  if (!expect(status == HAL_OK, "receive a simulated OTA control packet"))
    return true;
  if (server->phase == 0u)
    return !handle_invitation(server, message, length) ||
           server->behavior == CANCEL;
  return !handle_proof(server, message, length);
}

static void record_progress(void *user, size_t sent, size_t total) {
  responder_t *server = user;
  (void)expect(sent == server->acknowledged && sent > server->reported &&
                   total == server->size,
               "report acknowledged progress exactly once per chunk");
  server->reported = sent;
}

static uint16_t bind_responder(hal_udp_socket_t socket, uint8_t host) {
  hal_net_endpoint_t endpoint = {.family = HAL_NET_AF_INET,
                                 .addr = {127, 0, 0, host},
                                 .addr_len = HAL_NET_IPV4_ADDR_LEN,
                                 .port = 47832u};
  for (; endpoint.port < 47864u; ++endpoint.port)
    if (hal_udp_socket_bind_ex(socket, &endpoint) == HAL_OK)
      return endpoint.port;
  return 0u;
}

static void exercise_reply(jh_ota_upload_options_t options,
                           const unsigned char *image, size_t length,
                           enum behavior behavior, const reply_t *reply,
                           hal_status_t expected_status) {
  responder_t server = {
      .expected = image, .size = length, .behavior = behavior, .reply = reply};
  if (!expect(hal_udp_socket_open_ex(&server.control) == HAL_OK,
              "open the simulated device"))
    return;
  if (behavior == WRONG_PEER)
    options.host = "127.0.0.2";
  options.port = bind_responder(server.control, behavior == WRONG_PEER ? 2 : 1);
#if defined(__APPLE__)
  /* macOS configures only 127.0.0.1 on the loopback interface. */
  if (behavior == WRONG_PEER && options.port == 0) {
    fprintf(stderr, "SKIP: 127.0.0.2 is not available for the TCP peer case\n");
    hal_udp_socket_close(server.control);
    return;
  }
#endif
  if (expect(options.port != 0, "bind the simulated device")) {
    options.user = &server;
    options.canceled = drive_device;
    options.progress = record_progress;
    jh_ota_upload_result_t result = {0};
    const char *operation = NULL;
    const hal_status_t status = jh_ota_upload(&options, &result, &operation);
    if (status != expected_status)
      fprintf(stderr, "case %d: %s (%d, wanted %d)\n", (int)behavior, operation,
              (int)status, (int)expected_status);
    (void)expect(status == expected_status, "OTA session result");
    if (expected_status == HAL_OK)
      (void)expect(result.bytes == length &&
                       strcmp(result.address, "127.0.0.1") == 0 &&
                       server.reported == length,
                   "report all accepted bytes and the resolved address");
    if (behavior == SKIP_AUTH2 || behavior == LEGACY_AUTH ||
        behavior == BAD_CHALLENGE || behavior == BAD_INVITATION ||
        behavior == BAD_CONTROL || behavior == WRONG_PROOF ||
        behavior == UPDATE_REFUSED)
      (void)expect(server.read == 0,
                   "transfer no data after control rejection");
    if (behavior == WRONG_PEER) {
      uint8_t byte = 0u;
      size_t count = 1u;
      (void)expect(server.connection &&
                       hal_tcp_socket_recv_ex(server.connection, &byte, 1u,
                                              1000u, &count) == HAL_OK &&
                       count == 0u,
                   "close a TCP peer from another address without data");
    }
  }
  if (server.connection)
    hal_tcp_socket_close(server.connection);
  hal_udp_socket_close(server.control);
}

static void exercise(jh_ota_upload_options_t options,
                     const unsigned char *image, size_t length,
                     enum behavior behavior, hal_status_t expected_status) {
  exercise_reply(options, image, length, behavior, NULL, expected_status);
}

static bool cancel_after_image_check(void *user) {
  unsigned *checks = user;
  return ++*checks > 1u;
}

static void validate_image(jh_ota_upload_options_t options,
                           hal_status_t expected_status) {
  unsigned checks = 0;
  options.canceled = cancel_after_image_check;
  options.user = &checks;
  jh_ota_upload_result_t result = {0};
  const char *operation = NULL;
  const hal_status_t status = jh_ota_upload(&options, &result, &operation);
  if (status != expected_status)
    fprintf(stderr, "%s (%d, wanted %d)\n", operation, (int)status,
            (int)expected_status);
  (void)expect(status == expected_status && !result.bytes,
               "reject an invalid image before transferring");
}

int main(int argc, char **argv) {
  jb_temp_dir_t *temporary = NULL;
  if (argc != 2 || jb_temp_dir_create(argv[1], &temporary) != HAL_OK)
    return 1;
  char image_path[2048], signed_path[2048];
  const int image_chars = snprintf(image_path, sizeof image_path,
                                   "%s/image.bin", jb_temp_dir_path(temporary));
  const int signed_chars =
      snprintf(signed_path, sizeof signed_path, "%s/signed.ota",
               jb_temp_dir_path(temporary));
  if (image_chars < 0 || (size_t)image_chars >= sizeof image_path ||
      signed_chars < 0 || (size_t)signed_chars >= sizeof signed_path) {
    (void)jb_temp_dir_remove(&temporary);
    return 1;
  }
  unsigned char image[1200] = {0xE9u, 1u};
  /* ESP32-S3 image header, first segment length and app descriptor magic. */
  jh_store_le16(image + 12u, 9u);
  jh_store_le32(image + 28u, 256u);
  jh_store_le32(image + 32u, UINT32_C(0xABCD5432));
  for (size_t i = 288u; i < sizeof image; ++i)
    image[i] = (unsigned char)(i % 251u);
  bool changed = false;
  (void)expect(jb_file_write_atomic(image_path, image, sizeof image, false,
                                    &changed) == HAL_OK,
               "write a raw ESP image for testing");
  char digest[JH_OTA_AUTH_TAG_HEX_BUFFER_SIZE] = {0};
  (void)expect(hal_sha256_hex(image, sizeof image, digest, sizeof digest),
               "hash the raw ESP test image");
  jh_ota_upload_options_t options = {.file = image_path,
                                     .target = "esp32s3",
                                     .host = "127.0.0.1",
                                     .password = password,
                                     .sha256 = digest,
                                     .slot_size = sizeof image,
                                     .timeout_ms = 2500u};
  options.target = "esp32";
  validate_image(options, HAL_ECONFIG);
  options.target = "esp32s3";
  options.sha256 = NULL;
  jh_store_le32(image + 32u, 0u);
  (void)expect(jb_file_write_atomic(image_path, image, sizeof image, false,
                                    &changed) == HAL_OK,
               "write an ESP image without an application descriptor");
  validate_image(options, HAL_EPROTO);
  jh_store_le32(image + 32u, UINT32_C(0xABCD5432));
  (void)expect(jb_file_write_atomic(image_path, image, 287u, false, &changed) ==
                   HAL_OK,
               "write an ESP image with a truncated application descriptor");
  validate_image(options, HAL_EPROTO);
  (void)expect(jb_file_write_atomic(image_path, image, sizeof image, false,
                                    &changed) == HAL_OK,
               "restore the valid ESP image");
  options.sha256 = digest;
  exercise(options, image, sizeof image, AUTH2_OK, HAL_OK);
  char uppercase[JH_OTA_AUTH_TAG_HEX_BUFFER_SIZE];
  for (size_t i = 0; i < sizeof uppercase; ++i)
    uppercase[i] = (char)toupper((unsigned char)digest[i]);
  options.sha256 = uppercase;
  exercise(options, image, sizeof image, AUTH2_OK, HAL_OK);
  uppercase[0] = 'G';
  validate_image(options, HAL_EINVAL);
  options.sha256 = digest;
  exercise(options, image, sizeof image, SKIP_AUTH2, HAL_EAUTH);
  exercise(options, image, sizeof image, LEGACY_AUTH, HAL_EAUTH);
  exercise(options, image, sizeof image, BAD_CHALLENGE, HAL_EPROTO);
  exercise(options, image, sizeof image, UPDATE_REFUSED, HAL_ESTATE);
  exercise(options, image, sizeof image, WRONG_PEER, HAL_EAUTH);
  for (size_t i = 0; i < COUNTOF(invalid_invitation_replies); ++i)
    exercise_reply(options, image, sizeof image, BAD_INVITATION,
                   &invalid_invitation_replies[i], HAL_EPROTO);
  for (size_t i = 0; i < COUNTOF(invalid_control_lines); ++i)
    exercise_reply(options, image, sizeof image, BAD_CONTROL,
                   &invalid_control_lines[i], HAL_EPROTO);
  for (size_t i = 0; i < COUNTOF(invalid_acknowledgements); ++i)
    exercise_reply(options, image, sizeof image, BAD_ACK,
                   &invalid_acknowledgements[i], HAL_EPROTO);
  exercise(options, image, sizeof image, BAD_FINAL, HAL_EPROTO);
  exercise(options, image, sizeof image, CANCEL, HAL_ECANCELED);
  options.password = "wrong-fixture-password";
  exercise(options, image, sizeof image, WRONG_PROOF, HAL_EAUTH);
  options.password = "";
  exercise(options, image, sizeof image, EMPTY_OK, HAL_OK);
  --options.slot_size;
  validate_image(options, HAL_EOVERFLOW);
  ++options.slot_size;
  options.sha256 =
      "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
  validate_image(options, HAL_EPROTO);

  jh_ota_image_manifest_t manifest = {.target = JH_OTA_TARGET_RP2040,
                                      .payload_size = sizeof image -
                                                      JH_OTA_IMAGE_HEADER_SIZE,
                                      .generation = 12u,
                                      .version = "fixture"};
  uint8_t *payload = image + JH_OTA_IMAGE_HEADER_SIZE;
  (void)expect(hal_sha256(payload, manifest.payload_size, manifest.sha256) &&
                   jh_ota_image_manifest_encode(&manifest, image) == HAL_OK &&
                   jb_file_write_atomic(image_path, image, sizeof image, false,
                                        &changed) == HAL_OK,
               "write an unsigned RP container");
  options.sha256 = NULL;
  options.password = password;
  options.slot_size = manifest.payload_size;
  options.target = "rp2350-arm";
  validate_image(options, HAL_ECONFIG);
  options.target = "rp2040";
  options.output = image_path;
  validate_image(options, HAL_EINVAL);
  options.output = NULL;
  --options.slot_size;
  validate_image(options, HAL_EOVERFLOW);
  ++options.slot_size;

  payload[0] ^= 1u;
  (void)expect(jb_file_write_atomic(image_path, image, sizeof image, false,
                                    &changed) == HAL_OK,
               "write an RP container with a changed payload byte");
  validate_image(options, HAL_EPROTO);
  payload[0] ^= 1u;
  (void)expect(jb_file_write_atomic(image_path, image, sizeof image, false,
                                    &changed) == HAL_OK,
               "restore the unsigned container");

  char key[JH_OTA_MD5_HEX_BUFFER_SIZE];
  (void)expect(jh_ota_derive_password_key(password, key) == HAL_OK &&
                   jh_ota_image_manifest_sign(&manifest, (const uint8_t *)key,
                                              strlen(key)) == HAL_OK &&
                   jh_ota_image_manifest_encode(&manifest, image) == HAL_OK,
               "calculate bytes of the signed RP container");
  options.output = signed_path;
  exercise(options, image, sizeof image, AUTH2_OK, HAL_OK);
  options.slot_size = UINT32_MAX;
  exercise(options, image, sizeof image, AUTH2_OK, HAL_OK);
  jb_file_data_t signed_image = {0};
  (void)expect(jb_file_read(signed_path, sizeof image, &signed_image) ==
                       HAL_OK &&
                   signed_image.length == sizeof image &&
                   memcmp(signed_image.data, image, sizeof image) == 0,
               "publish the exact signed image sent over TCP");
  jb_file_release(&signed_image);
  (void)expect(jb_temp_dir_remove(&temporary) == HAL_OK,
               "release the temporary images");
  return failures != 0;
}
