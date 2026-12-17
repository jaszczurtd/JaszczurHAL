#ifndef JH_IDE_STATE_H
#define JH_IDE_STATE_H

#include "jh_cli_internal.h"

typedef struct {
  const char *key;
  const char *value; /* NULL removes this key. */
} jh_ide_state_edit_t;

const char *jh_ide_project_directory(jh_cli_t *ctx);
bool jh_ide_state_save(jh_cli_t *ctx, const char *project,
                       const jh_ide_state_edit_t *edits, size_t count);
bool jh_ide_state_drop_board(jh_cli_t *ctx, const char *project);
bool jh_ide_prompt(jh_cli_t *ctx, const char *prompt, jb_string_t *answer);
bool jh_ide_selection_canceled(jb_json_span_t answer);

#endif
