/* Select a coherent Cortex-Debug tool set. The installer checks the same
 * scripts for every supported target, the IDE only for the selected one. */
#include "jh_compile.h"
#include "jh_esp_internal.h"
#include "jh_host_tools.h"
#include <jb/filesystem.h>
#include <jb/utf8.h>
#include <string.h>

typedef struct {
  const char *target, *probe, *chip, *board;
} debug_target_t;

static const debug_target_t targets[] = {
    {"rp2040", "interface/cmsis-dap.cfg", "target/rp2040.cfg", NULL},
    {"rp2350-arm", "interface/cmsis-dap.cfg", "target/rp2350.cfg", NULL},
    {"stm32g474", "interface/stlink.cfg", "target/stm32g4x.cfg",
     "board/st_nucleo_g4.cfg"}};

static const char *program_directory(jh_cli_t *ctx, const char *program) {
  jb_string_t path = {0};
  if (jh_cli_ok(ctx, jb_string_init(&path, jb_heap_allocator())))
    (void)jh_cli_ok(ctx, jh_path_parent(program, &path, &ctx->failure));
  const char *result = jh_cli_text(ctx, JH_PARTS(jh_string_span(&path)));
  jb_string_destroy(&path);
  return result;
}

static const char *script_directory(jh_cli_t *ctx, const char *program,
                                    const debug_target_t *required,
                                    size_t count) {
  const char *bin = program_directory(ctx, program);
  const char *roots[] = {"scripts", "../share/openocd/scripts", "../scripts"};
  for (size_t i = 0; i < COUNTOF(roots); ++i) {
    const char *root = jh_cli_path(ctx, roots[i], bin, false);
    bool complete = true;
    for (size_t j = 0; j < count && complete; ++j) {
      const debug_target_t *t = &required[j];
      complete =
          esp_is_file(jh_cli_path(ctx, t->probe, root, false)) &&
          esp_is_file(jh_cli_path(ctx, t->chip, root, false)) &&
          (!t->board || esp_is_file(jh_cli_path(ctx, t->board, root, false)));
    }
    if (complete)
      return root;
  }
  return NULL;
}

bool jh_ide_has_all_debug_scripts(jh_cli_t *ctx, const char *program) {
  return script_directory(ctx, program, targets, COUNTOF(targets)) != NULL;
}

static const char *field(jh_cli_t *ctx, jb_json_tree_view_t view,
                         const char *key) {
  jb_json_span_t value = {0};
  if (!jh_json_string(jh_json_field(view, key), &value) || !value.length)
    return NULL;
  if (memchr(value.data, '\0', value.length)) {
    (void)jh_cli_require(ctx, HAL_ECONFIG, 3, "invalid debug tool path");
    return NULL;
  }
  return jh_cli_text(ctx, JH_PARTS(value));
}

static const char *find_gdb(jh_cli_t *ctx, jb_json_tree_view_t tools) {
  const char *gcc = field(ctx, tools, "gnu-arm");
  if (gcc) {
    const char *dir = program_directory(ctx, gcc);
    const char *gdb = jh_cli_path(ctx, "arm-none-eabi-gdb.exe", dir, false);
    if (esp_is_file(gdb))
      return gdb;
  }
  const char *gdb = jh_host_program(ctx, "arm-none-eabi-gdb");
  return gdb ? gdb : jh_host_program(ctx, "gdb-multiarch");
}

void jh_cli_ide_debug_tools(jh_cli_t *ctx, const char *root,
                            jb_json_tree_view_t config) {
  const char *name = field(ctx, config, "target");
  const debug_target_t *target = NULL;
  for (size_t i = 0; name && i < COUNTOF(targets); ++i)
    if (strcmp(targets[i].target, name) == 0)
      target = &targets[i];
  const char *scripts = NULL, *openocd = NULL, *gdb = NULL;
  if (target) {
    jb_json_tree_t *host = NULL;
    jb_json_tree_view_t view = {0};
    if (jh_cli_ok(ctx, jh_compile_host_environment(root, ctx->base, &host,
                                                   &ctx->failure)) &&
        jh_cli_ok(ctx, jb_json_tree_root(host, &view))) {
      const jb_json_tree_view_t tools = jh_json_field(view, "tools");
      openocd = field(ctx, tools, "openocd");
      if (!openocd)
        openocd = jh_host_program(ctx, "openocd");
      gdb = find_gdb(ctx, tools);
      if (openocd && gdb && esp_is_file(openocd) && esp_is_file(gdb))
        scripts = script_directory(ctx, openocd, target, 1);
    }
    jb_json_tree_destroy(host);
  }
  if (!scripts) {
    if (ctx->failure.exit_code == 2)
      ctx->failure.exit_code = 3;
    (void)jh_cli_error(
        ctx, HAL_EUNSUPPORTED, 8,
        JH_PARTS(jh_span("a verified OpenOCD, Arm-capable GDB, and matching "
                         "scripts were not found for target "),
                 jh_span(name ? name : "")));
    return;
  }
  if (ctx->json) {
    const char *dir = program_directory(ctx, gdb);
    jh_result_writer(
        ctx, strlen(dir) + strlen(gdb) + strlen(openocd) + strlen(scripts), 6);
    jh_result_object(ctx, NULL);
    jh_result_text(ctx, "openocd", openocd);
    jh_result_text(ctx, "gdb", gdb);
    jh_result_text(ctx, "armToolchainPath", dir);
    jh_result_text(ctx, "scripts", scripts);
    jh_result_text(ctx, "interfaceConfig", target->probe);
    jh_result_text(ctx, "targetConfig", target->chip);
    (void)jh_result_finish(ctx);
  } else {
    (void)jh_cli_stdout(
        ctx,
        jh_cli_join(ctx,
                    JH_PARTS(jh_span("OpenOCD:           "), jh_span(openocd),
                             jh_span("\nGNU Arm GDB:       "), jh_span(gdb),
                             jh_span("\nOpenOCD scripts:   "), jh_span(scripts),
                             jh_span("\nProbe config:      "),
                             jh_span(target->probe),
                             jh_span("\nTarget config:     "),
                             jh_span(target->chip), jh_span("\n"))));
  }
}

typedef struct {
  const char *key, *value;
  const jb_json_token_t *token;
  bool current;
} setting_t;

static bool load_settings(jh_cli_t *ctx, const char *record,
                          setting_t *settings) {
  jb_json_tree_t *host = NULL;
  jb_json_tree_view_t view;
  if (!jh_cli_ok(ctx,
                 jh_json_read_value(&ctx->location, record, jh_cli_limit(ctx),
                                    &host, &ctx->failure)))
    return false;
  const bool loaded = jh_cli_ok(ctx, jb_json_tree_root(host, &view));
  const jb_json_tree_view_t tools =
      loaded ? jh_json_field(view, "tools") : (jb_json_tree_view_t){0};
  const char *gcc = field(ctx, tools, "gnu-arm");
  const char *openocd = field(ctx, tools, "openocd");
  jb_json_tree_destroy(host);
  if (!jh_cli_require(ctx, gcc && openocd ? HAL_OK : HAL_ECONFIG, 1,
                      "invalid Windows host environment") ||
      !jh_cli_require(ctx, esp_is_file(openocd) ? HAL_OK : HAL_ENOENT, 1,
                      "resolved OpenOCD does not exist") ||
      !jh_cli_require(ctx, esp_is_file(gcc) ? HAL_OK : HAL_ENOENT, 1,
                      "resolved GNU Arm compiler does not exist"))
    return false;
  const char *suffix = strrchr(gcc, '.');
  const bool exe = suffix && strlen(suffix) == 4 &&
                   jh_ascii_to_upper(suffix[1]) == 'E' &&
                   jh_ascii_to_upper(suffix[2]) == 'X' &&
                   jh_ascii_to_upper(suffix[3]) == 'E';
  const char *dir = program_directory(ctx, gcc);
  const char *gdb = jh_cli_path(
      ctx, exe ? "arm-none-eabi-gdb.exe" : "arm-none-eabi-gdb", dir, false);
  if (!jh_cli_require(ctx, esp_is_file(gdb) ? HAL_OK : HAL_ENOENT, 1,
                      "GNU Arm GDB does not exist beside the compiler"))
    return false;
  settings[0].value = jh_cli_path(ctx, openocd, ctx->base, true);
  settings[1].value = jh_cli_path(ctx, dir, ctx->base, true);
  return ctx->failure.status == HAL_OK;
}

/* User profiles allow trailing commas, comments and a UTF-8 BOM. Mask
 * these on a copy, keeping byte offsets, and let the strict parser reject
 * malformed or ambiguous objects before modifying the original text. */
static bool mask_trivia(char *text, size_t length) {
  bool quoted = false;
  char previous = '\0';
  size_t comma = SIZE_MAX;
  if (length >= 3 && !memcmp(text, "\xef\xbb\xbf", 3))
    memset(text, ' ', 3);
  for (size_t i = 0; i < length; ++i) {
    if (quoted) {
      if (text[i] == '\\')
        ++i;
      else if (text[i] == '"')
        quoted = false;
      continue;
    }
    if (text[i] == '/' && i + 1 < length) {
      if (text[i + 1] == '/') {
        const size_t count = strcspn(text + i, "\r\n");
        memset(text + i, ' ', count);
        i += count - 1;
        continue;
      }
      if (text[i + 1] == '*') {
        const char *end = strstr(text + i + 2, "*/");
        if (!end)
          return false;
        const size_t count = (size_t)(end - text) + 2 - i;
        memset(text + i, ' ', count);
        i += count - 1;
        continue;
      }
    }
    if (strchr(" \t\r\n", text[i]))
      continue;
    if (comma != SIZE_MAX && (text[i] == '}' || text[i] == ']'))
      text[comma] = ' ';
    if (text[i] == ',' && strchr("[{,", previous))
      return false;
    comma = text[i] == ',' ? i : SIZE_MAX;
    quoted = text[i] == '"';
    previous = text[i];
  }
  return !quoted;
}

/* Blank the contents of the containers below the root members of masked
 * text, keeping byte offsets. Only root members are edited, and VS Code, like
 * the former Python configurator, accepts a duplicate name below the root,
 * where the later value wins. */
static void hide_nested(char *text, size_t length) {
  size_t depth = 0;
  bool quoted = false, escaped = false;
  for (size_t i = 0; i < length; ++i) {
    const size_t outer = depth;
    if (escaped)
      escaped = false;
    else if (quoted) {
      escaped = text[i] == '\\';
      quoted = text[i] != '"';
    } else if (text[i] == '"')
      quoted = true;
    else if (text[i] == '{' || text[i] == '[')
      ++depth;
    else if ((text[i] == '}' || text[i] == ']') && depth)
      --depth;
    if (outer > 1 && depth > 1)
      text[i] = ' ';
  }
}

static bool inspect_settings(jh_cli_t *ctx, const char *path,
                             jb_json_span_t input, setting_t *settings,
                             size_t count, jh_json_document_t *file) {
  jb_string_t masked = {0}, outline = {0};
  jb_json_tree_t *nested = NULL;
  size_t invalid;
  /* The strict parse of the outline rejects a duplicate root member and
   * locates root syntax errors; the parse of the whole text, which keeps
   * the last of duplicate names, checks the nested values. */
  bool valid =
      input.length &&
      jb_utf8_validate(input.data, input.length, &invalid) == HAL_OK &&
      jh_cli_ok(ctx, jb_string_init(&masked, jb_heap_allocator())) &&
      jh_cli_ok(ctx, jb_string_init(&outline, jb_heap_allocator())) &&
      jh_cli_ok(ctx, jb_string_assign(&masked, input.data, input.length)) &&
      !memchr(input.data, '\0', input.length) &&
      mask_trivia(jb_string_mutable_data(&masked), input.length) &&
      jh_cli_ok(ctx, jb_string_assign(&outline, jb_string_data(&masked),
                                      input.length));
  if (valid) {
    hide_nested(jb_string_mutable_data(&outline), input.length);
    valid = jh_cli_ok(ctx, jh_json_parse_document(
                               &ctx->location, path, jh_string_span(&outline),
                               jh_cli_limit(ctx), file, &ctx->failure)) &&
            jh_json_loads_text(jh_string_span(&masked), &nested) == HAL_OK;
  }
  jb_json_tree_destroy(nested);
  jb_string_destroy(&outline);
  jb_string_destroy(&masked);
  if (!jh_cli_require(ctx,
                      valid && file->doc.tokens[0].type == JB_JSON_OBJECT
                          ? HAL_OK
                          : HAL_ECONFIG,
                      1, "invalid VS Code settings"))
    return false;
  const jb_json_node_t root = {&file->doc, 0};
  for (size_t i = 0; i < count; ++i) {
    jb_json_node_t value;
    setting_t *s = &settings[i];
    if (jb_json_find(root, jh_span(s->key), &value) == HAL_OK) {
      s->token = &file->doc.tokens[value.index];
      if (s->token->type == JB_JSON_STRING)
        (void)jb_json_string_equal(value, jh_span(s->value), &s->current);
    }
  }
  return true;
}

static bool append_value(jh_cli_t *ctx, jb_string_t *output,
                         const char *value) {
  size_t written;
  jh_result_writer(ctx, strlen(value), 1);
  jh_result_item(ctx, jh_span(value));
  return ctx->failure.status == HAL_OK &&
         jh_cli_ok(ctx, jb_json_writer_finish(&ctx->writer, &written)) &&
         jh_cli_ok(ctx, jh_append_span(output, jh_string_span(&ctx->result)));
}

static bool edit_settings(jh_cli_t *ctx, jb_string_t *output,
                          const jb_json_doc_t *doc, jb_json_span_t source,
                          const setting_t *settings, size_t count) {
  const jb_json_token_t *root = &doc->tokens[0];
  size_t offset = root->offset + 1;
  hal_status_t status = jb_string_append(output, source.data, offset);
  const char *nl = memchr(source.data, '\r', source.length) ? "\r\n" : "\n";
  bool inserted = false;
  for (size_t i = 0; i < count; ++i) {
    if (settings[i].token)
      continue;
    if (inserted)
      jh_put(output, &status, ",");
    jh_put(output, &status, nl);
    jh_put(output, &status, "    \"");
    jh_put(output, &status, settings[i].key);
    jh_put(output, &status, "\": ");
    if (!jh_cli_ok(ctx, status) ||
        !append_value(ctx, output, settings[i].value))
      return false;
    inserted = true;
  }
  if (inserted) {
    if (root->child_count)
      jh_put(output, &status, ",");
    if (source.data[offset] != '\n' && source.data[offset] != '\r')
      jh_put(output, &status, nl);
  }
  for (size_t index = root->first_child; index != JB_JSON_NODE_NONE;
       index = doc->tokens[index].next_sibling) {
    const jb_json_token_t *member = &doc->tokens[index];
    for (size_t i = 0; i < count; ++i) {
      if (settings[i].token != member || settings[i].current)
        continue;
      if (!jh_cli_ok(ctx, status) ||
          !jh_cli_ok(ctx, jb_string_append(output, source.data + offset,
                                           member->offset - offset)) ||
          !append_value(ctx, output, settings[i].value))
        return false;
      offset = member->offset + member->length;
    }
  }
  return jh_cli_ok(ctx, status) &&
         jh_cli_ok(ctx, jb_string_append(output, source.data + offset,
                                         source.length - offset));
}

static bool matches_file(const char *path, jb_json_span_t text) {
  bool changed;
  return jb_file_write_atomic(path, text.data, text.length, true, &changed) ==
             HAL_OK &&
         !changed;
}

static bool update_settings(jh_cli_t *ctx, const char *path,
                            jb_json_span_t source, bool exists,
                            const jb_json_doc_t *doc, setting_t *settings,
                            size_t count) {
  bool stale = false;
  for (size_t i = 0; i < count; ++i)
    stale = stale || !settings[i].current;
  if (!stale)
    return jh_cli_stdout(
        ctx,
        jh_span("Cortex-Debug already uses the verified Windows tools.\n"));
  if (ctx->args.present[opt_check])
    return jh_cli_require(ctx, HAL_ECONFIG, 1,
                          "VS Code Cortex-Debug settings are missing or stale");
  printf("VS Code user settings: %s\n", path);
  for (size_t i = 0; i < count; ++i)
    if (!settings[i].current)
      printf("  %s = %s\n", settings[i].key, settings[i].value);
  if (!ctx->args.present[opt_yes] &&
      !jh_host_confirm(ctx, "Apply these Cortex-Debug settings? [y/N] "))
    return jh_cli_require(ctx, HAL_ECANCELED, 1,
                          "Cortex-Debug configuration cancelled");
  jb_string_t output = {0};
  bool changed;
  jb_fs_info_t info;
  bool ok = jh_cli_ok(ctx, jb_string_init(&output, jb_heap_allocator())) &&
            edit_settings(ctx, &output, doc, source, settings, count);
  if (ok && exists) {
    const char *backup =
        jh_cli_text(ctx, JH_PARTS(jh_span(path), jh_span(".jaszczurhal.bak")));
    ok = ctx->failure.status == HAL_OK && matches_file(path, source) &&
         jb_file_write_atomic(backup, source.data, source.length, false,
                              &changed) == HAL_OK;
  } else if (ok) {
    ok = jb_fs_status(path, false, &info) == HAL_ENOENT;
  }
  ok = ok &&
       jb_file_write_atomic(path, output.data, output.length, false,
                            &changed) == HAL_OK &&
       matches_file(path, jh_string_span(&output));
  jb_string_destroy(&output);
  return jh_cli_require(ctx, ok ? HAL_OK : HAL_EIO, 1,
                        "failed to update VS Code settings") &&
         jh_cli_stdout(ctx, jh_span("Cortex-Debug configured for the verified "
                                    "Windows OpenOCD and GNU Arm tools.\n"));
}

int jh_cli_ide_configure_debug(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_root, "configure-debug requires --root") ||
      !jh_cli_require(ctx,
                      ctx->args.present[opt_check] && ctx->args.present[opt_yes]
                          ? HAL_EINVAL
                          : HAL_OK,
                      2, "--check cannot be combined with --yes"))
    return 0;
  const char *record =
      ctx->args.present[opt_host_environment]
          ? ctx->args.values[opt_host_environment]
          : jh_cli_path(ctx, ".build/windows/host-environment.json",
                        jh_cli_checkout(ctx), false);
  const char *path = ctx->args.values[opt_settings];
  if (!ctx->args.present[opt_settings]) {
    const char *profile = jh_host_env(ctx, "APPDATA");
    if (!jh_cli_require(ctx, *profile ? HAL_OK : HAL_ENOENT, 1,
                        "APPDATA is not set; pass --settings explicitly"))
      return 0;
    path = jh_cli_path(ctx, "Code/User/settings.json", profile, false);
  }
  setting_t settings[] = {{.key = "cortex-debug.openocdPath.windows"},
                          {.key = "cortex-debug.armToolchainPath.windows"}};
  jb_file_data_t input = {0};
  jh_json_document_t doc = {0};
  if (ctx->failure.status == HAL_OK && load_settings(ctx, record, settings)) {
    const hal_status_t status = jb_file_read(path, jh_cli_limit(ctx), &input);
    const bool exists = status == HAL_OK;
    const jb_json_span_t source =
        exists ? (jb_json_span_t){(const char *)input.data, input.length}
               : jh_span("{}\n");
    if (jh_cli_require(ctx, exists || status == HAL_ENOENT ? HAL_OK : status, 1,
                       "cannot read VS Code settings") &&
        inspect_settings(ctx, path, source, settings, COUNTOF(settings), &doc))
      (void)update_settings(ctx, path, source, exists, &doc.doc, settings,
                            COUNTOF(settings));
  }
  jh_json_document_destroy(&doc);
  jb_file_release(&input);
  if (ctx->failure.status != HAL_OK)
    ctx->failure.exit_code = 1;
  return 0;
}
