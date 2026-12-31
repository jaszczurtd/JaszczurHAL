#ifndef JH_IDE_STATE_H
#define JH_IDE_STATE_H

#include "jh_cli_internal.h"
#include "jh_compile.h"
#include "jh_process_support.h"

typedef struct {
  const char *key;
  const char *value; /* NULL removes this key. */
} jh_ide_state_edit_t;

const char *jh_ide_project_directory(jh_cli_t *ctx);
/** Take the lock under which every jh changes the editor settings of
 * a project. Release it with jh_process_unlock_directory(). */
bool jh_ide_state_lock(jh_cli_t *ctx, const char *project,
                       jh_process_directory_lock_t **lock);
bool jh_ide_state_save(jh_cli_t *ctx, const char *project,
                       const jh_ide_state_edit_t *edits, size_t count);
/** As jh_ide_state_save(), for a caller that holds the lock. */
bool jh_ide_state_save_locked(jh_cli_t *ctx, const char *project,
                              const jh_ide_state_edit_t *edits, size_t count);
/** Tell whether the local state has this text under key. */
bool jh_ide_state_has(jh_cli_t *ctx, const char *project, const char *key,
                      const char *text);
bool jh_ide_state_drop_board(jh_cli_t *ctx, const char *project);
/** Refresh the saved board's base configuration. Keep a valid selection
 * when the SDK is unavailable and report the refresh result separately. */
void jh_ide_refresh_selection(jh_cli_t *ctx,
                              const jh_compile_options_t *selection,
                              jb_json_tree_view_t config);
bool jh_ide_prompt(jh_cli_t *ctx, const char *prompt, jb_string_t *answer);
bool jh_ide_selection_canceled(jb_json_span_t answer);

#endif
