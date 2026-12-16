#include "jh_host_tools.h"
#include <ctype.h>
#include <jb/filesystem.h>
#include <string.h>

static bool code_program(const char *path) {
  if (path == NULL)
    return false;
#ifdef _WIN32
  const char *extension = strrchr(path, '.');
  if (!extension ||
      (_stricmp(extension, ".cmd") != 0 && _stricmp(extension, ".bat") != 0 &&
       _stricmp(extension, ".exe") != 0 && _stricmp(extension, ".com") != 0))
    return false;
#endif
  jb_fs_info_t info = {0};
  return jb_fs_status(path, true, &info) == HAL_OK &&
         info.kind == JB_FS_REGULAR;
}

const char *jh_code_find(jh_cli_t *ctx, const char *name) {
  if (*name == '~') {
    const size_t length = strcspn(name + 1, "/\\");
    const char *user =
        jh_cli_text(ctx, JH_PARTS(((jb_json_span_t){name + 1, length})));
    jb_string_t home = {0};
    bool found = false;
    if (jh_cli_ok(ctx, jb_string_init(&home, jb_heap_allocator())) &&
        jh_cli_ok(ctx,
                  jh_process_user_home(user, &home, &found, &ctx->failure)) &&
        found)
      name = jh_cli_text(
          ctx, JH_PARTS(jh_string_span(&home), jh_span(name + 1 + length)));
    jb_string_destroy(&home);
  }
#ifdef _WIN32
  if (strpbrk(name, "\\/:") == NULL) {
    jb_string_t path = {0};
    jh_failure_t failure;
    jh_failure_init(&failure);
    const char *program = NULL;
    if (jh_cli_ok(ctx, jb_string_init(&path, jb_heap_allocator()))) {
      const hal_status_t status =
          jh_process_windows_command(name, ctx->base, &path, &failure);
      if (status == HAL_OK)
        program = jh_cli_text(ctx, JH_PARTS(jh_string_span(&path)));
      else if (status == HAL_ENOMEM || status == HAL_EOVERFLOW)
        (void)jh_cli_ok(ctx, status);
    }
    jb_string_destroy(&path);
    jh_failure_destroy(&failure);
    return program;
  }
#endif
  const char *program = jh_host_program(ctx, name);
  if (code_program(program))
    return program;
#ifdef _WIN32
  const char *const extensions[] = {".cmd", ".exe", ".bat", ".com"};
  if (program != NULL) {
    for (size_t i = 0; i < COUNTOF(extensions); ++i) {
      const char *candidate =
          jh_cli_text(ctx, JH_PARTS(jh_span(program), jh_span(extensions[i])));
      if (code_program(candidate))
        return candidate;
    }
  }
#endif
  return NULL;
}

const char *jh_code_call(jh_cli_t *ctx, const char *program, const char *flag,
                         const char *value, uint32_t *code) {
#ifdef _WIN32
  if (program != NULL) {
    const char *extension = strrchr(program, '.');
    if (extension && (_stricmp(extension, ".cmd") == 0 ||
                      _stricmp(extension, ".bat") == 0)) {
      const char *path = jh_powershell_text(ctx, program);
      const char *option = jh_powershell_text(ctx, flag);
      const char *argument = value ? jh_powershell_text(ctx, value) : "";
      const char *script = jh_cli_text(
          ctx,
          JH_PARTS(jh_span("$ErrorActionPreference='Continue'; & "),
                   jh_span(path), jh_span(" "), jh_span(option), jh_span(" "),
                   jh_span(argument), jh_span("; exit $LASTEXITCODE")));
      return jh_powershell(ctx, script, code);
    }
  }
#endif
  const char *const args[] = {flag, value, NULL};
  return jh_host_output(ctx, program, ctx->base, args, 300000, code);
}

bool jh_code_has_extension(const char *list, const char *id) {
  const size_t size = strlen(id);
  for (const char *line = list; *line;) {
    const char *end = line + strcspn(line, "\n");
    const char *first = line;
    const char *last = end;
    while (first < last && isspace((unsigned char)*first))
      ++first;
    while (first < last && isspace((unsigned char)last[-1]))
      --last;
    if ((size_t)(last - first) == size) {
      size_t i = 0;
      while (i < size &&
             tolower((unsigned char)first[i]) == tolower((unsigned char)id[i]))
        ++i;
      if (i == size)
        return true;
    }
    line = *end ? end + 1 : end;
  }
  return false;
}

static const char *extension_list(jh_cli_t *ctx, const char *program) {
  uint32_t code;
  const char *text =
      jh_code_call(ctx, program, "--list-extensions", NULL, &code);
  if (code != 0)
    (void)jh_cli_error(
        ctx, HAL_EIO, 1,
        JH_PARTS(jh_span("code --list-extensions failed: "), jh_span(text)));
  return text;
}

static void install_extensions(jh_cli_t *ctx, const char *program,
                               jb_vector_t *missing) {
  for (size_t i = 0;
       i < jb_vector_size(missing) && ctx->failure.status == HAL_OK; ++i) {
    const char *id = jb_string_data(jh_list_at(missing, i));
    uint32_t code;
    const char *text =
        jh_code_call(ctx, program, "--install-extension", id, &code);
    if (code != 0)
      (void)jh_cli_error(ctx, HAL_EIO, 1,
                         JH_PARTS(jh_span("failed to install "), jh_span(id),
                                  jh_span(": "), jh_span(text)));
  }
  if (ctx->failure.status != HAL_OK)
    return;
  const char *installed = extension_list(ctx, program);
  for (size_t i = 0;
       i < jb_vector_size(missing) && ctx->failure.status == HAL_OK; ++i) {
    const char *id = jb_string_data(jh_list_at(missing, i));
    if (!jh_code_has_extension(installed, id))
      (void)jh_cli_error(
          ctx, HAL_ECONFIG, 1,
          JH_PARTS(jh_span("VS Code did not report installed extension: "),
                   jh_span(id)));
  }
  (void)jh_cli_stdout(
      ctx, jh_span("Recommended VS Code extensions installed and verified.\n"));
}

int jh_cli_ide_extensions(jh_cli_t *ctx) {
  const bool install = ctx->args.present[opt_install];
  const bool yes = ctx->args.present[opt_yes];
  if (!jh_cli_value(ctx, opt_root, "ide extensions requires --root") ||
      !jh_cli_require(ctx, yes && !install ? HAL_EINVAL : HAL_OK, 2,
                      "--yes requires --install") ||
      (install && !jh_cli_install_cancellation(ctx)))
    return 0;
  const char *root = jh_cli_checkout(ctx);
  const char *name = ctx->args.present[opt_code]
                         ? ctx->args.values[opt_code]
                         : jh_host_env(ctx, "JH_VSCODE_CODE");
  if (name[0] == '\0')
    name = "code";
  const char *program = jh_code_find(ctx, name);
  if (program == NULL) {
    (void)jh_cli_error(
        ctx, HAL_ENOENT, 1,
        JH_PARTS(jh_span("VS Code command not found: "), jh_span(name)));
    return 0;
  }
  jb_json_tree_t *tree = NULL;
  jb_vector_t missing = {0};
  int result = 0;
  const char *config =
      jh_cli_path(ctx, "config/tooling/vscode_extensions.json", root, false);
  if (jh_cli_ok(ctx, jh_list_init(&missing)) &&
      jh_cli_ok(ctx, jh_json_read_value(&ctx->location, config, 65536, &tree,
                                        &ctx->failure))) {
    jb_json_tree_view_t view = {0};
    (void)jb_json_tree_root(tree, &view);
    const jb_json_tree_view_t recommendations =
        jh_json_field(view, "recommendations");
    if (!jh_cli_require(ctx,
                        jh_json_type(recommendations) == JB_JSON_ARRAY
                            ? HAL_OK
                            : HAL_ECONFIG,
                        1, "VS Code recommendations must be an array"))
      goto done;
    const char *installed = extension_list(ctx, program);
    for (size_t i = 0;
         i < jh_json_count(recommendations) && ctx->failure.status == HAL_OK;
         ++i) {
      jb_json_span_t id = {0};
      if (!jh_cli_require(ctx,
                          jh_json_string(jh_json_item(recommendations, i), &id)
                              ? HAL_OK
                              : HAL_ECONFIG,
                          1, "VS Code recommendation must be a string"))
        break;
      const char *text = jh_cli_text(ctx, JH_PARTS(id));
      if (!jh_cli_require(
              ctx,
              id.length && id.length == strlen(text) &&
                      strspn(text, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQ"
                                   "RSTUVWXYZ0123456789-_.") == id.length &&
                      text[0] != '-'
                  ? HAL_OK
                  : HAL_ECONFIG,
              1, "invalid VS Code extension identifier"))
        break;
      if (!jh_code_has_extension(installed, text))
        (void)jh_cli_ok(ctx, jh_list_push(&missing, id));
    }
    if (!jb_vector_size(&missing)) {
      (void)jh_cli_stdout(
          ctx, jh_span("All recommended VS Code extensions are installed.\n"));
    } else {
      (void)jh_cli_stdout(ctx, jh_span("Missing VS Code extensions:\n"));
      for (size_t i = 0; i < jb_vector_size(&missing); ++i)
        (void)jh_cli_stdout(
            ctx,
            jh_cli_join(ctx, JH_PARTS(jh_span("  "),
                                      jh_string_span(jh_list_at(&missing, i)),
                                      jh_span("\n"))));
      if (!install) {
        (void)jh_cli_stdout(
            ctx, jh_span("Run again with --install to install them.\n"));
        result = 1;
      } else if (!yes &&
                 !jh_host_confirm(ctx, "Install these extensions in the "
                                       "current VS Code profile? [y/N] ")) {
        (void)jh_cli_stdout(ctx, jh_span("Installation cancelled.\n"));
        result = 1;
      } else {
        install_extensions(ctx, program, &missing);
      }
    }
  }
done:
  jh_list_destroy(&missing);
  jb_json_tree_destroy(tree);
  return result;
}
