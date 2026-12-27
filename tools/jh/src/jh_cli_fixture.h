#ifndef JH_CLI_FIXTURE_H
#define JH_CLI_FIXTURE_H
/* What the jh fixture commands share. */
#include "jh_cli_internal.h"
#include "jh_verify.h"
#include <jb/file.h>

/* The count of option from 1 to maximum, or fallback when it is absent. */
uint32_t jh_cli_fixture_positive(jh_cli_t *ctx, jh_option_id_t option,
                                 uint32_t fallback, uint32_t maximum,
                                 const char *message);
/* name below the directory of the fixture in the checkout of --root. */
const char *jh_cli_fixture_path(jh_cli_t *ctx,
                                const jh_verify_fixture_t *fixture,
                                const char *name);
/* Read the file at path, for jb_file_release. */
bool jh_cli_fixture_file(jh_cli_t *ctx, const char *path, jb_file_data_t *data);
#endif
