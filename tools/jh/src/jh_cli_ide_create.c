/* Build an independent, board-based VS Code project. Resolve and render all
 * documents before writing, including in --dry-run and --force modes. */
#include "jh_ide_vscode.h"
#include "jh_json_check.h"
#include <jb/filesystem.h>
#include <string.h>

typedef struct {
  const char *name, *manufacturer, *hint, *entry;
} identity_t;

static const char *option(jh_cli_t *ctx, jh_esp_t *e, jh_option_id_t id,
                          const char *fallback) {
  if (!ctx->args.present[id])
    return fallback;
  const jb_json_span_t trimmed = esp_strip(jh_span(ctx->args.values[id]));
  return trimmed.length ? ESP_TEXT(e, trimmed) : fallback;
}

static bool alphanumeric(char c) {
  return jh_ascii_is_digit(c) || jh_ascii_is_lower(c) || jh_ascii_is_upper(c);
}

/* Both spellings collapse runs of punctuation. A C module also preserves
 * interior underscores and needs a non-digit initial character. */
static const char *identifier(jh_esp_t *e, const char *value, bool module) {
  jb_string_t text = {0};
  hal_status_t status = jb_string_init(&text, jb_heap_allocator());
  bool punctuation = false;
  size_t end = 0;
  for (const char *p = value; *p && status == HAL_OK; ++p) {
    if (!alphanumeric(*p) && (!module || *p != '_')) {
      punctuation = true;
      continue;
    }
    if (!end && *p == '_')
      continue;
    if ((end && punctuation) || (!end && module && jh_ascii_is_digit(*p)))
      jh_put(&text, &status, "_");
    punctuation = false;
    if (status == HAL_OK)
      status = jb_string_append(&text, p, 1);
    if (*p != '_')
      end = jb_string_size(&text);
  }
  const char *result = module ? "example" : "Example Project";
  if (esp_storage(e, status) && end)
    result = ESP_TEXT(e, ((jb_json_span_t){jb_string_data(&text), end}));
  jb_string_destroy(&text);
  return result;
}

static hal_status_t occupied(void *context, const char *name,
                             const jb_fs_info_t *info) {
  (void)name;
  (void)info;
  *(bool *)context = true;
  return HAL_OK;
}

static bool writable(jh_vscode_t *ide, bool force) {
  jh_esp_t *e = &ide->env;
  jb_fs_info_t info = {0};
  const hal_status_t status = jb_fs_status(ide->project, false, &info);
  if (status == HAL_ENOENT)
    return true;
  if (status != HAL_OK || info.kind != JB_FS_DIRECTORY)
    return ESP_FAIL(e, jh_span("output path is not a directory: "),
                    jh_span(ide->project));
  if (force) {
    const char *vscode = esp_join(e, ide->project, ".vscode");
    const hal_status_t seen = jb_fs_status(vscode, false, &info);
    return seen == HAL_ENOENT ||
           (seen == HAL_OK && info.kind == JB_FS_DIRECTORY) ||
           ESP_FAIL(e, jh_span("expected an ordinary directory: "),
                    jh_span(vscode));
  }
  bool found = false;
  return esp_storage(e, jb_fs_list(ide->project, occupied, &found)) &&
         (!found ||
          ESP_FAIL(e, jh_span("output directory is not empty: "),
                   jh_span(ide->project),
                   jh_span("\nUse --force to overwrite generated files.")));
}

static bool select_target(jh_cli_t *ctx, jh_vscode_t *ide) {
  jh_esp_t *e = &ide->env;
  ide->target = option(ctx, e, opt_target, "rp2040");
  const jh_board_descriptor_t *target = jh_board_registry_find(
      &ide->registry->boards.targets, jh_span(ide->target));
  if (!target)
    return ESP_FAIL(e, jh_span("unknown target '"), jh_span(ide->target),
                    jh_span("'"));
  ide->board = option(ctx, e, opt_board_option,
                      jh_ide_field(e, target->root, "defaultBoard"));
  if (!*ide->board)
    return ESP_FAIL(e, jh_span("no default board for target "),
                    jh_span(ide->target), jh_span(", pass --board"));
  const jh_board_descriptor_t *board = jh_board_registry_find(
      &ide->registry->boards.boards, jh_span(ide->board));
  return (board && jh_ide_applicable_board(board->root, ide->target)) ||
         ESP_FAIL(e, jh_span("unknown board '"), jh_span(ide->board),
                  jh_span("' for target '"), jh_span(ide->target),
                  jh_span("'"));
}

static const char *schema_reference(jh_vscode_t *ide) {
  const char *suffix = "/vscode/schema/jh_vscode_project.schema.json";
  jh_esp_t *e = &ide->env;
  const char *relative = ide->hal_relative;
  if (!esp_absolute(relative))
    return ESP_TEXT(e, jh_span("../"), jh_span(relative), jh_span(suffix));

  /* JSON schema paths on another Windows volume need a file URI. Percent
   * encode UTF-8 bytes, retaining the drive delimiter and UNC authority. */
  static const char hex[] = "0123456789ABCDEF";
  jb_string_t uri = {0};
  hal_status_t status = jb_string_init(&uri, jb_heap_allocator());
  jh_put(&uri, &status,
         !strncmp(relative, "//", 2) ? "file:"
         : *relative == '/'          ? "file://"
                                     : "file:///");
  for (const char *p = relative; *p && status == HAL_OK; ++p) {
    if (alphanumeric(*p) || strchr("/_.~-", *p) ||
        (p == relative + 1 && *p == ':')) {
      status = jb_string_append(&uri, p, 1);
    } else {
      const unsigned char c = (unsigned char)*p;
      const char escaped[] = {'%', hex[c >> 4], hex[c & 15]};
      status = jb_string_append(&uri, escaped, sizeof escaped);
    }
  }
  const char *result = esp_storage(e, status)
                           ? ESP_TEXT(e, jh_string_span(&uri), jh_span(suffix))
                           : "";
  jb_string_destroy(&uri);
  return result;
}

static jb_json_tree_t *manifest(jh_vscode_t *ide, const identity_t *id) {
  jh_esp_t *e = &ide->env;
  esp_json_t doc = {0};
  if (esp_json_begin(e, &doc)) {
    esp_json_string(&doc, "$schema", jh_span(schema_reference(ide)));
    esp_json_string(&doc, "project", jh_span(id->name));
    esp_json_string(&doc, "module", jh_span(ide->module));
    esp_json_string(&doc, "toolchain", jh_span("cmake"));
    esp_json_string(&doc, "target", jh_span(ide->target));
    esp_json_string(&doc, "board", jh_span(ide->board));
    esp_json_string(&doc, "buildDir", jh_span("${project}/.build"));
    esp_json_string(&doc, "cmakeBuildDir", jh_span("${project}/.build/cmake"));
    esp_json_object(&doc, "cmake");
    esp_json_string(&doc, "sourceDir",
                    jh_span("${jhRoot}/cmake/jh_firmware_project"));
    esp_json_object(&doc, "cache");
    esp_json_string(&doc, "JH_PROJECT_DIR", jh_span("${project}"));
    esp_json_string(&doc, "JH_MODULE_NAME", jh_span(ide->module));
    esp_json_object_end(&doc);
    esp_json_object_end(&doc);
    esp_json_object(&doc, "identity");
    esp_json_key(&doc, "enabled");
    if (doc.status == HAL_OK)
      doc.status = jb_json_writer_bool(&doc.writer, true);
    esp_json_string(&doc, "usbManufacturer", jh_span(id->manufacturer));
    esp_json_string(&doc, "usbProduct", jh_span(ide->usb_product));
    esp_json_string(&doc, "byIdHint", jh_span(id->hint));
    esp_json_object_end(&doc);
    esp_json_object(&doc, "artifacts");
    esp_json_string(&doc, "elf", jh_span("${buildDir}/firmware.elf"));
    esp_json_string(&doc, "uf2", jh_span("${buildDir}/firmware.uf2"));
    esp_json_string(&doc, "compileCommands",
                    jh_span("${buildDir}/compile_commands.json"));
    esp_json_object_end(&doc);
  }
  esp_json_end(&doc);
  jb_json_tree_t *tree =
      esp_storage(e, doc.status)
          ? esp_parse_text(e, jh_string_span(&doc.text), &ide->manifest)
          : NULL;
  jb_string_destroy(&doc.text);
  return tree;
}

static void template_file(jh_vscode_t *ide, const identity_t *id,
                          const char *name, jb_string_t *output) {
  jh_esp_t *e = &ide->env;
  const char *input = esp_join(
      e, esp_join(e, e->repo_root, "vscode/examples/standalone"), name);
  const struct {
    const char *key, *value;
  } substitutions[] = {{"@@PROJECT_NAME@@", id->name},
                       {"@@MODULE@@", ide->module},
                       {"@@TARGET@@", ide->target},
                       {"@@BOARD@@", ide->board},
                       {"@@USB_MANUFACTURER@@", id->manufacturer},
                       {"@@USB_PRODUCT@@", ide->usb_product},
                       {"@@JH_ENTRY_REL@@", id->entry},
                       {"@@JH_ROOT_REL@@", ide->hal_relative}};
  jb_file_data_t source = {0};
  if (!esp_read(e, input, &source))
    return;
  hal_status_t status = jb_string_init(output, jb_heap_allocator());
  const char *text = (const char *)source.data;
  for (size_t i = 0; i < source.length && status == HAL_OK;) {
    if (text[i] == '\r' && i + 1 < source.length && text[i + 1] == '\n') {
      ++i;
      continue;
    }
    if (text[i] == '@' && i + 1 < source.length && text[i + 1] == '@') {
      size_t j = 0;
      for (; j < COUNTOF(substitutions); ++j) {
        const size_t n = strlen(substitutions[j].key);
        if (n <= source.length - i &&
            !memcmp(text + i, substitutions[j].key, n)) {
          jh_put(output, &status, substitutions[j].value);
          i += n;
          break;
        }
      }
      if (j == COUNTOF(substitutions)) {
        (void)ESP_FAIL(e, jh_span("unknown substitution in "), jh_span(input));
        break;
      }
    } else
      status = jb_string_append(output, text + i++, 1);
  }
  (void)esp_storage(e, status);
  jb_file_release(&source);
}

enum {
  IDE_IGNORE,
  IDE_README,
  IDE_APP,
  IDE_CONFIG,
  IDE_MANIFEST,
  IDE_TASKS,
  IDE_SETTINGS,
  IDE_LAUNCH,
  IDE_EXTENSIONS,
  IDE_KEYS,
  IDE_FILE_COUNT
};

static void publish(jh_cli_t *ctx, jh_vscode_t *ide, const identity_t *id,
                    const jb_string_t *contents) {
  jh_esp_t *e = &ide->env;
  const bool dry = ctx->args.present[opt_dry_run];
  const struct {
    const char *name;
    size_t index;
  } files[] = {{".gitignore", IDE_IGNORE},
               {"README.md", IDE_README},
               {"app.cpp", IDE_APP},
               {"hal_project_config.h", IDE_CONFIG},
               {".vscode/jaszczurhal.project.json", IDE_MANIFEST},
               {".vscode/settings.json", IDE_SETTINGS},
               {".vscode/tasks.json", IDE_TASKS},
               {".vscode/launch.json", IDE_LAUNCH},
               {".vscode/extensions.json", IDE_EXTENSIONS},
               {".vscode/keybindings.reference.json", IDE_KEYS}};
  const char *paths[COUNTOF(files)] = {0};
  for (size_t i = 0; i < COUNTOF(files) && esp_ok(e); ++i) {
    paths[i] = esp_join(e, ide->project, files[i].name);
    if (dry || !esp_ok(e))
      continue;
    const jb_string_t *text = &contents[files[i].index];
    bool changed = false;
    const hal_status_t status = jb_file_write_atomic(
        paths[i], jb_string_data(text), jb_string_size(text), false, &changed);
    if (status != HAL_OK)
      (void)jh_cli_error(ctx, status, 1,
                         JH_PARTS(jh_span("cannot write "), jh_span(paths[i])));
  }
  if (!esp_ok(e))
    return;
  if (ctx->json) {
    jh_result_begin(ctx, 2048 + 12 * strlen(ide->project), 8);
    jh_result_text(ctx, "command", "ide.create-example");
    jh_result_text(ctx, "status", "HAL_OK");
    jh_result_boolean(ctx, "dryRun", dry);
    jh_result_text(ctx, "project", ide->project);
    jh_result_array(ctx, "files");
    for (size_t i = 0; i < COUNTOF(paths); ++i)
      jh_result_item(ctx, jh_span(paths[i]));
    jh_result_array_end(ctx);
    (void)jh_result_finish(ctx);
  } else if (dry) {
    for (size_t i = 0; i < COUNTOF(paths); ++i)
      (void)jh_cli_stdout(
          ctx, jh_cli_join(ctx, JH_PARTS(jh_span(paths[i]), jh_span("\n"))));
  } else
    (void)jh_cli_stdout(
        ctx,
        jh_cli_join(ctx,
                    JH_PARTS(jh_span("Generated JaszczurHAL VS Code example: "),
                             jh_span(ide->project), jh_span("\nRun: "),
                             jh_span(id->entry), jh_span(" build --project "),
                             jh_span(ide->project), jh_span("\n"))));
}

void jh_ide_create(jh_cli_t *ctx, jh_vscode_t *ide) {
  jh_esp_t *e = &ide->env;
  if (!writable(ide, ctx->args.present[opt_force]) || !select_target(ctx, ide))
    return;
  ide->assembly = "";
  ide->module = identifier(e, option(ctx, e, opt_module, "example"), true);
  const char *product = option(ctx, e, opt_usb_product, "");
  ide->usb_product = *product ? product : "Example Project";
  const char *hint = option(ctx, e, opt_by_id_hint, "");
  const identity_t id = {
      .name = option(ctx, e, opt_name, JH_STANDALONE_NAME),
      .manufacturer = option(ctx, e, opt_usb_manufacturer, "Jaszczur"),
      .hint = *hint ? hint
                    : identifier(e,
                                 ctx->args.present[opt_usb_product]
                                     ? product
                                     : ide->usb_product,
                                 false),
      .entry = ESP_TEXT(e, jh_span(ide->hal_relative),
                        jh_span("/vscode/entry/jh-vscode"))};
  jb_string_t files[IDE_FILE_COUNT] = {{0}};
  jb_json_tree_t *tree = manifest(ide, &id);
  if (tree && jh_ide_format(e, ide->manifest, 4, files + IDE_MANIFEST) &&
      jh_ide_recommendations(e, files + IDE_EXTENSIONS, files + IDE_KEYS)) {
    jh_ide_documents(ide, files + IDE_TASKS);
    static const char *const templates[] = {"gitignore.in", "README.md.in",
                                            "app.cpp.in",
                                            "hal_project_config.h.in"};
    for (size_t i = 0; i < COUNTOF(templates) && esp_ok(e); ++i)
      template_file(ide, &id, templates[i], files + i);
    if (esp_ok(e))
      publish(ctx, ide, &id, files);
  }
  jb_json_tree_destroy(tree);
  for (size_t i = 0; i < COUNTOF(files); ++i)
    jb_string_destroy(files + i);
}
