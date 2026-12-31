#include "jh_ide_state.h"
#include "jh_build_support.h"
#include "jh_esp_internal.h"
#include "jh_process_support.h"
#include "jh_python_repr.h"
#include <jb/filesystem.h>
#include <string.h>

#define LOCAL_STATE ".vscode/jaszczurhal.local.json"
#define LOCAL_STATE_MAX (1024u * 1024u)

const char *jh_ide_project_directory(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_project, "the IDE action requires --project"))
    return NULL;
  const char *project =
      jh_cli_path(ctx, ctx->args.values[opt_project], ctx->base, true);
  jb_fs_info_t info = {0};
  if (!jh_cli_require(ctx,
                      jb_fs_status(project, true, &info) == HAL_OK &&
                              info.kind == JB_FS_DIRECTORY
                          ? HAL_OK
                          : HAL_ENOENT,
                      3, "project directory does not exist"))
    return NULL;
  return project;
}

bool jh_ide_prompt(jh_cli_t *ctx, const char *prompt, jb_string_t *answer) {
  if (!jh_cli_stdout(ctx, jh_span(prompt)))
    return false;
  jb_string_clear(answer);
  for (;;) {
    const int next = fgetc(stdin);
    if (next == '\n' || next == EOF) {
      if (next == EOF && (ferror(stdin) || !answer->length))
        return jh_cli_require(ctx, HAL_EIO, 2,
                              "no interactive input available");
      break;
    }
    if (answer->length == 4096u || next == 0)
      return jh_cli_require(ctx, HAL_EINVAL, 2,
                            "invalid interactive selection");
    const char byte = (char)next;
    if (!jh_cli_ok(ctx, jb_string_append(answer, &byte, 1)))
      return false;
  }
  jb_json_span_t trimmed = {0};
  if (!jh_python_strip(jh_string_span(answer), &trimmed))
    return jh_cli_require(ctx, HAL_EPROTO, 2, "selection must be UTF-8 text");
  return jh_cli_ok(ctx, jb_string_assign(answer, trimmed.data, trimmed.length));
}

bool jh_ide_selection_canceled(jb_json_span_t answer) {
  char text[7] = {0};
  if (answer.length >= sizeof text)
    return false;
  for (size_t i = 0; i < answer.length; ++i)
    text[i] = jh_ascii_to_upper(answer.data[i]);
  return !*text || strcmp(text, "Q") == 0 || strcmp(text, "QUIT") == 0 ||
         strcmp(text, "CANCEL") == 0;
}

static bool git_run(const char *project, const char *const *args,
                    jb_string_t *result) {
  jb_string_t executable = {0};
  jh_process_capture_t capture = {0};
  jh_failure_t failure;
  jh_failure_init(&failure);
  bool ok = jb_string_init(&executable, jb_heap_allocator()) == HAL_OK &&
            jb_string_init(&capture.out, jb_heap_allocator()) == HAL_OK &&
            jb_string_init(&capture.error, jb_heap_allocator()) == HAL_OK &&
            jh_process_executable("git", project, false, &executable,
                                  &failure) == HAL_OK;
  if (ok) {
    const jb_process_options_t process = {.executable =
                                              jb_string_data(&executable),
                                          .arguments = args,
                                          .working_directory = project,
                                          .timeout_ms = 3000,
                                          .output = jh_process_capture,
                                          .context = &capture};
    jb_process_result_t child;
    ok = jb_process_run(&process, &child) == HAL_OK && child.exited &&
         child.exit_code == 0;
    if (ok && result != NULL) {
      jb_json_span_t trimmed = {0};
      ok = jh_python_strip(jh_string_span(&capture.out), &trimmed) &&
           jb_string_assign(result, trimmed.data, trimmed.length) == HAL_OK;
    }
  }
  jh_failure_destroy(&failure);
  jb_string_destroy(&capture.error);
  jb_string_destroy(&capture.out);
  jb_string_destroy(&executable);
  return ok;
}

static void add_ignore_rule(jh_cli_t *ctx, const char *project) {
  const char *const check[] = {"check-ignore", "-q", "--", LOCAL_STATE, NULL};
  if (git_run(project, check, NULL))
    return;
  const char *ignore = jh_cli_path(ctx, ".gitignore", project, false);
  const char *rule = LOCAL_STATE;
  jb_string_t git_root = {0};
  jb_file_data_t file = {0};
  jb_fs_info_t info = {0};
  jh_process_directory_lock_t *lock = NULL;
  if (jb_fs_status(ignore, false, &info) == HAL_ENOENT &&
      jb_string_init(&git_root, jb_heap_allocator()) == HAL_OK) {
    const char *const args[] = {"rev-parse", "--show-toplevel", NULL};
    if (git_run(project, args, &git_root) && git_root.length) {
      const char *base =
          jh_cli_path(ctx, jb_string_data(&git_root), project, true);
      const size_t length = strlen(base);
      const char *other = jh_cli_path(ctx, ".gitignore", base, false);
      if (jh_build_inside(project, base) && strlen(project) > length &&
          jb_fs_status(other, false, &info) == HAL_OK &&
          info.kind == JB_FS_REGULAR) {
        if (jh_process_lock_directory_mode(base, false, jh_cli_canceled, NULL,
                                           NULL, NULL, &lock) != HAL_OK)
          goto done;
        const char *relative = project + length;
        relative += strspn(relative, "\\/");
        const char *joined = jh_cli_text(
            ctx, JH_PARTS(jh_span(relative), jh_span("/" LOCAL_STATE)));
        jb_string_t posix = {0};
        if (jb_string_init(&posix, jb_heap_allocator()) != HAL_OK)
          goto done;
        hal_status_t status = HAL_OK;
        for (const char *p = joined; *p && status == HAL_OK; ++p) {
          const char byte = *p == '\\' ? '/' : *p;
          status = jb_string_append(&posix, &byte, 1);
        }
        if (status == HAL_OK)
          rule = jh_cli_text(ctx, JH_PARTS(jh_string_span(&posix)));
        jb_string_destroy(&posix);
        if (status != HAL_OK)
          goto done;
        ignore = other;
      }
    }
  }
  const hal_status_t read = jb_file_read(ignore, LOCAL_STATE_MAX, &file);
  if (read != HAL_OK && read != HAL_ENOENT)
    goto done;
  const char *text = (const char *)file.data;
  const size_t length = file.length;
  for (size_t start = 0; start < length;) {
    size_t end = start;
    while (end < length && text[end] != '\n')
      ++end;
    jb_json_span_t line = {0};
    if (jh_python_strip((jb_json_span_t){text + start, end - start}, &line) &&
        jh_span_equal(line, jh_span(rule)))
      goto done;
    start = end + 1;
  }
  jb_string_t appended = {0};
  hal_status_t status = jb_string_init(&appended, jb_heap_allocator());
  if (length)
    jh_put_span(&appended, &status, (jb_json_span_t){text, length});
  if (length && text[length - 1] != '\n')
    jh_put(&appended, &status, "\n");
  jh_put(&appended, &status, "# jh-vscode user-local active board selection\n");
  jh_put(&appended, &status, rule);
  jh_put(&appended, &status, "\n");
  if (status == HAL_OK) {
    bool changed = false;
    (void)jb_file_write_atomic(ignore, jb_string_data(&appended),
                               jb_string_size(&appended), false, &changed);
  }
  jb_string_destroy(&appended);
done:
  jb_file_release(&file);
  jb_string_destroy(&git_root);
  (void)jh_process_unlock_directory(&lock);
}

bool jh_ide_state_lock(jh_cli_t *ctx, const char *project,
                       jh_process_directory_lock_t **lock) {
  const hal_status_t locked = jh_process_lock_directory_mode(
      project, false, jh_cli_canceled, NULL, NULL, stderr, lock);
  return jh_cli_require(ctx, locked, locked == HAL_ECANCELED ? 130 : 3,
                        "cannot lock project settings");
}

bool jh_ide_state_has(jh_cli_t *ctx, const char *project, const char *key,
                      const char *text) {
  jb_json_tree_t *state = NULL;
  jb_json_tree_view_t view = {0};
  jb_json_span_t value = {0};
  bool exists = false;
  const char *path = jh_cli_path(ctx, LOCAL_STATE, project, false);
  const bool same =
      jh_cli_ok(ctx,
                jh_json_read_settings(&ctx->location, path, LOCAL_STATE_MAX,
                                      &state, &exists, &ctx->failure)) &&
      exists && jb_json_tree_root(state, &view) == HAL_OK &&
      jh_json_string(jh_json_field(view, key), &value) &&
      jh_span_equal(value, jh_span(text));
  jb_json_tree_destroy(state);
  return same;
}

/* The caller holds the lock of the project. */
static bool edit_state(jh_cli_t *ctx, const char *project,
                       const jh_ide_state_edit_t *edits, size_t count,
                       bool drop_board) {
  jb_json_tree_t *state = NULL, *overlay = NULL;
  jb_json_tree_view_t view = {0};
  jb_string_t text = {0};
  bool exists = false, changed = false;
  const char *removed = "";
  size_t written = 0;
  const jb_json_tree_format_t format = {LOCAL_STATE_MAX, 2, false, false};
  const char *settings = jh_cli_path(ctx, ".vscode", project, false);
  const char *path = jh_cli_path(ctx, LOCAL_STATE, project, false);
  if (!jh_cli_ok(ctx,
                 jh_json_read_settings(&ctx->location, path, LOCAL_STATE_MAX,
                                       &state, &exists, &ctx->failure)))
    goto done;
  if (drop_board && !exists)
    goto done;
  if (!exists && state == NULL &&
      !jh_cli_ok(ctx, jh_json_loads_text(jh_span("{}"), &state)))
    goto done;
  /* Deletions alone need no overlay. In particular, dropping obsolete
   * board keys must leave the picker's prepared JSON result intact. */
  size_t bytes = 0;
  for (size_t i = 0; i < count; ++i)
    if (edits[i].value != NULL)
      bytes += strlen(edits[i].key) + 6 * strlen(edits[i].value) + 32;
  if (bytes) {
    jh_result_writer(ctx, bytes + 128, count);
    jh_result_object(ctx, NULL);
  }
  for (size_t i = 0; i < count && ctx->failure.status == HAL_OK; ++i) {
    if (edits[i].value != NULL)
      jh_result_text(ctx, edits[i].key, edits[i].value);
    else {
      if (drop_board && jh_cli_ok(ctx, jb_json_tree_root(state, &view))) {
        const jb_json_tree_view_t field = jh_json_field(view, edits[i].key);
        jb_json_span_t value = {0};
        if (field.tree) {
          if (!jh_json_string(field, &value))
            value = jh_span("?");
          removed = jh_cli_text(
              ctx, JH_PARTS(jh_span(removed), jh_span(*removed ? " " : ""),
                            jh_span(edits[i].key), jh_span("="), value));
        }
      }
      const hal_status_t erased =
          jb_json_tree_erase(state, jh_span(edits[i].key));
      if (erased != HAL_ENOENT)
        (void)jh_cli_ok(ctx, erased);
    }
  }
  if (bytes) {
    jh_result_object_end(ctx);
    if (ctx->failure.status != HAL_OK ||
        !jh_cli_ok(ctx, jb_json_writer_finish(&ctx->writer, &written)) ||
        !jh_cli_ok(
            ctx, jh_json_loads_text(jh_string_span(&ctx->result), &overlay)) ||
        !jh_cli_ok(ctx, jb_json_tree_root(overlay, &view)) ||
        !jh_cli_ok(ctx, jb_json_tree_merge(state, view)))
      goto done;
  }
  if (ctx->failure.status != HAL_OK ||
      !jh_cli_ok(ctx, jb_json_tree_root(state, &view)))
    goto done;
  if (drop_board && !*removed)
    goto done;
  if (drop_board && !jh_json_count(view)) {
    (void)jh_cli_require(ctx, jb_fs_remove(path, false), 3,
                         "cannot remove the empty local settings file");
    goto done;
  }
  if (!jh_cli_ok(ctx, jb_string_init(&text, jb_heap_allocator())) ||
      !jh_cli_ok(ctx, jb_json_tree_format(view, &format, jh_string_sink, &text,
                                          &written)) ||
      !jh_cli_ok(ctx, jh_append(&text, "\n")) ||
      !jh_cli_require(ctx, jb_fs_mkdir(settings, true), 3,
                      "cannot create the project's .vscode directory"))
    goto done;
  if (jh_cli_require(ctx,
                     jb_file_write_atomic(path, jb_string_data(&text),
                                          jb_string_size(&text), false,
                                          &changed),
                     3, "cannot save the project's local settings") &&
      !drop_board)
    add_ignore_rule(ctx, project);
done:
  if (ctx->failure.status == HAL_OK && *removed)
    fprintf(ctx->json ? stderr : stdout,
            "Removed the board path selection (%s) from " LOCAL_STATE "\n",
            removed);
  jb_string_destroy(&text);
  jb_json_tree_destroy(overlay);
  jb_json_tree_destroy(state);
  return ctx->failure.status == HAL_OK;
}

static bool lock_and_edit_state(jh_cli_t *ctx, const char *project,
                                const jh_ide_state_edit_t *edits, size_t count,
                                bool drop_board) {
  jh_process_directory_lock_t *lock = NULL;
  const bool saved = jh_cli_install_cancellation(ctx) &&
                     jh_ide_state_lock(ctx, project, &lock) &&
                     edit_state(ctx, project, edits, count, drop_board);
  (void)jh_process_unlock_directory(&lock);
  return saved;
}

bool jh_ide_state_save(jh_cli_t *ctx, const char *project,
                       const jh_ide_state_edit_t *edits, size_t count) {
  return lock_and_edit_state(ctx, project, edits, count, false);
}

bool jh_ide_state_save_locked(jh_cli_t *ctx, const char *project,
                              const jh_ide_state_edit_t *edits, size_t count) {
  return edit_state(ctx, project, edits, count, false);
}

bool jh_ide_state_drop_board(jh_cli_t *ctx, const char *project) {
  const jh_ide_state_edit_t edits[] = {{"target", NULL}, {"board", NULL}};
  return lock_and_edit_state(ctx, project, edits, COUNTOF(edits), true);
}
