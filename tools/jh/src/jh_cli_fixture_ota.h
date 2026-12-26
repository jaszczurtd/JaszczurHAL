#ifndef JH_CLI_FIXTURE_OTA_H
#define JH_CLI_FIXTURE_OTA_H
/* What jh fixture verify reads for a fixture with OTA before its port opens:
 * the password of the device and the images to move it between. */
#include "jh_cli_internal.h"
#include "jh_verify_ota.h"
#include <jb/file.h>

typedef struct {
  jh_verify_ota_options_t options; /* Points into the other members. */
  jb_string_t password;
  jb_file_data_t images[2];
} jh_cli_fixture_ota_t;

/* Fill ota, zeroed by the caller, for a fixture with secrets, and let options
 * point to it. Release ota also after a failure. */
bool jh_cli_fixture_ota_read(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                             jh_verify_options_t *options,
                             jh_cli_fixture_ota_t *ota);
/* Wipe the password and release ota. */
void jh_cli_fixture_ota_release(jh_cli_fixture_ota_t *ota);

/* The count of option from 1 to maximum, or fallback when it is absent. */
uint32_t jh_cli_fixture_positive(jh_cli_t *ctx, jh_option_id_t option,
                                 uint32_t fallback, uint32_t maximum,
                                 const char *message);
#endif
