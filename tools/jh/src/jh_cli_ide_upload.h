#ifndef JH_CLI_IDE_UPLOAD_H
#define JH_CLI_IDE_UPLOAD_H

#include "jh_cli_internal.h"
#include "jh_compile.h"

bool jh_cli_run_build(jh_cli_t *ctx, const jh_compile_options_t *options,
                      jh_compile_t *compile);
void jh_cli_ide_upload(jh_cli_t *ctx, const jh_compile_options_t *options,
                       bool ota);
void jh_cli_ide_ota_send(jh_cli_t *ctx, jb_json_tree_view_t config,
                         const char *copy, const char *sha256);

#endif
