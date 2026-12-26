#ifndef JH_OTA_UPLOAD_H
#define JH_OTA_UPLOAD_H

#include <jb/status.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
  const char *file;
  const char *target;
  const char *host;
  const char *password;
  const char *sha256;
  const char *output;
  uint32_t slot_size;  /* Payload capacity in bytes, excluding the RP header.
                        * Zero when no size was advertised. */
  uint32_t timeout_ms; /* Zero selects the control and TCP defaults. */
  uint16_t port;
  uint16_t listen_port; /* Zero selects an available port. */
  bool (*canceled)(void *user);
  void (*progress)(void *user, size_t sent, size_t total);
  void *user;
} jh_ota_upload_options_t;

typedef struct {
  char address[16];
  uint32_t bytes;
  bool unanswered; /* The device ignored the invitation, as while it is busy
                    * with an earlier exchange. */
} jh_ota_upload_result_t;

/* The caller authorizes use of an empty password before entering this layer.
 * operation receives a diagnostic with static lifetime. */
hal_status_t jh_ota_upload(const jh_ota_upload_options_t *options,
                           jh_ota_upload_result_t *result,
                           const char **operation);
void jh_ota_clear_password(char *password, size_t length);

#endif
