#include "jh_feature_lint.h"
#include "jh_ide_state.h"
#include "jh_ide_vscode.h"
#include "jh_json_check.h"
#include <jb/filesystem.h>
#include <string.h>

const char *jh_ide_field(jh_esp_t *e, jb_json_tree_view_t object,
                         const char *key) {
  jb_json_span_t value = {0};
  return jh_json_string(jh_json_field(object, key), &value) ? ESP_TEXT(e, value)
                                                            : "";
}

void jh_ide_member(esp_json_t *json, jb_json_tree_view_t item) {
  jb_json_span_t name = {0};
  if (json->status == HAL_OK)
    json->status = jb_json_tree_key(item, &name);
  if (json->status == HAL_OK)
    json->status = jb_json_writer_key(&json->writer, name);
  if (json->status == HAL_OK)
    json->status = jh_json_write_tree(&json->writer, item);
}

static bool path_equal(char a, char b) {
#ifdef _WIN32
  return jh_ascii_to_upper(a) == jh_ascii_to_upper(b);
#else
  return a == b;
#endif
}

static const char *relative_hal(jh_vscode_t *ide) {
  jh_esp_t *e = &ide->env;
  const char *start = esp_posix(e, ide->project);
  const char *root = esp_posix(e, e->repo_root);
  const char *a = start, *b = root;
  while (*a != '\0' && *b != '\0' && path_equal(*a, *b)) {
    ++a;
    ++b;
  }
  if (*a == '\0' && *b == '\0')
    return ".";
#ifdef _WIN32
  if (a - start < 2 || (start[0] == '/' && start[1] == '/' && a - start < 3))
    return root;
#endif
  if (!(*a == '\0' && *b == '/') && !(*b == '\0' && *a == '/')) {
    while (a > start && a[-1] != '/') {
      --a;
      --b;
    }
  }
  while (*a == '/')
    ++a;
  while (*b == '/')
    ++b;
  jb_string_t text = {0};
  hal_status_t status = jb_string_init(&text, jb_heap_allocator());
  while (*a != '\0' && status == HAL_OK) {
    if (jb_string_size(&text) > 0)
      jh_put(&text, &status, "/");
    jh_put(&text, &status, "..");
    a += strcspn(a, "/");
    if (*a == '/')
      ++a;
  }
  if (*b != '\0') {
    if (jb_string_size(&text) > 0)
      jh_put(&text, &status, "/");
    jh_put(&text, &status, b);
  }
  const char *result =
      esp_storage(e, status) ? ESP_TEXT(e, jh_string_span(&text)) : "";
  jb_string_destroy(&text);
  return result;
}

/* The picker always reflects the tracked manifest, including overrides for
 * other targets. Local options affect builds, never the default in Git. */
static bool manifest_board(jh_vscode_t *ide, jb_json_tree_view_t layer,
                           const char *target) {
  const jb_json_tree_view_t selected = jh_json_field(layer, "board");
  if (!selected.tree || jh_json_type(selected) == JB_JSON_NULL)
    return true;
  const char *name = jh_ide_field(&ide->env, layer, "board");
  const jh_board_descriptor_t *board =
      jh_board_registry_find(&ide->registry->boards.boards, jh_span(name));
  if (!board || !jh_ide_applicable_board(board->root, target))
    return ESP_FAIL(&ide->env, jh_span("invalid manifest board '"),
                    jh_span(name), jh_span("' for target "), jh_span(target));
  if (!strcmp(target, ide->target))
    ide->board = name;
  return true;
}

static bool select_board(jh_cli_t *ctx, jh_vscode_t *ide) {
  jh_esp_t *e = &ide->env;
  if (ide->assemblies.tree != NULL) {
    const char *requested = ctx->args.present[opt_assembly]
                                ? ctx->args.values[opt_assembly]
                                : jh_ide_field(e, ide->manifest, "assembly");
    const char *target =
        ctx->args.present[opt_target] ? ctx->args.values[opt_target] : "";
    const char *board = ctx->args.present[opt_board_option]
                            ? ctx->args.values[opt_board_option]
                            : "";
    for (size_t i = 0; i < jh_json_count(ide->assemblies); ++i) {
      const jb_json_tree_view_t item = jh_json_item(ide->assemblies, i);
      const char *name = jh_ide_field(e, item, "name");
      const char *candidate_target = jh_ide_field(e, item, "target");
      const char *candidate_board = jh_ide_field(e, item, "board");
      if ((*requested != '\0' && strcmp(requested, name) != 0) ||
          (*target != '\0' && strcmp(target, candidate_target) != 0) ||
          (*board != '\0' && strcmp(board, candidate_board) != 0))
        continue;
      ide->assembly = name;
      ide->target = candidate_target;
      ide->board = candidate_board;
      return true;
    }
    return ESP_FAIL(e,
                    jh_span("no device-tree assembly matches the selection"));
  }
  ide->assembly = "";
  ide->target = ctx->args.present[opt_target]
                    ? ctx->args.values[opt_target]
                    : jh_ide_field(e, ide->manifest, "target");
  ide->board = ctx->args.present[opt_board_option]
                   ? ctx->args.values[opt_board_option]
                   : jh_ide_field(e, ide->manifest, "board");
  if (ide->picker_only) {
    if (!*ide->target)
      ide->target = "rp2040";
    if (!manifest_board(ide, ide->manifest, ide->target))
      return false;
    const jb_json_tree_view_t profiles =
        jh_json_field(ide->manifest, "targetProfiles");
    if (jh_json_type(profiles) == JB_JSON_OBJECT)
      for (size_t i = 0; i < jh_json_count(profiles); ++i) {
        const jb_json_tree_view_t profile = jh_json_item(profiles, i);
        if (!manifest_board(ide, profile, ESP_TEXT(e, jh_json_key(profile))))
          return false;
      }
  }
  if (*ide->target != '\0' && *ide->board == '\0') {
    const jh_board_descriptor_t *descriptor = jh_board_registry_find(
        &ide->registry->boards.targets, jh_span(ide->target));
    if (descriptor != NULL)
      ide->board = jh_ide_field(e, descriptor->root, "defaultBoard");
  }
  return *ide->target != '\0' && *ide->board != '\0'
             ? true
             : ESP_FAIL(e, jh_span("select both a target and a board"));
}

static jb_json_tree_t *load_assemblies(jh_vscode_t *ide,
                                       const char *device_tree) {
  jh_esp_t *e = &ide->env;
  jh_hardware_t hardware = {0};
  jb_string_t text = {0};
  jb_json_tree_t *tree = NULL;
  if (esp_storage(e, jb_string_init(&text, jb_heap_allocator())) &&
      jh_hardware_load(&hardware, ide->registry, device_tree, e->failure) ==
          HAL_OK &&
      jh_hardware_list(&hardware, &text, e->failure) == HAL_OK)
    tree = esp_parse_text(e, jh_string_span(&text), &ide->assemblies);
  jb_string_destroy(&text);
  jh_hardware_destroy(&hardware);
  return tree;
}

/* A JSONC object file of the project or the checkout. A failure names the
 * file, and a parse error its line and column; a file read without failure
 * is no source of later diagnostics. */
static jb_json_tree_t *load_optional(jh_cli_t *ctx, jh_esp_t *e,
                                     const char *path, bool required,
                                     jb_json_tree_view_t *view,
                                     jb_file_data_t *source) {
  if (!esp_ok(e))
    return NULL;
  jb_fs_info_t info = {0};
  hal_status_t status = jb_fs_status(path, false, &info);
  if (status == HAL_ENOENT && !required)
    return NULL;
  if (status == HAL_OK && info.kind != JB_FS_REGULAR)
    status = HAL_ETYPE;
  if (status != HAL_OK) {
    if (jh_cli_source(ctx, path))
      (void)jh_fail(e->failure, status, 3,
                    JH_PARTS(jh_span("cannot read "), jh_span(path)));
    return NULL;
  }
  jb_json_tree_t *tree = NULL;
  bool exists = false;
  if (jh_json_read_settings_source(&ctx->location, path, JH_ESP_MAX_BYTES,
                                   &tree, &exists, source,
                                   e->failure) == HAL_OK &&
      esp_storage(e, jb_json_tree_root(tree, view))) {
    jb_string_clear(&ctx->location.source);
    return tree;
  }
  jb_json_tree_destroy(tree);
  return NULL;
}

/* The indentation of an existing file as json_indent_width of the Python
 * tools reads it, the blanks before the first indented member after the
 * first line; fallback when that is not a width the formatter writes. */
static uint32_t file_indent(const jb_file_data_t *source, uint32_t fallback) {
  if (source->data == NULL)
    return fallback;
  const char *text = (const char *)source->data;
  const char *end = text + source->length;
  for (const char *line = memchr(text, '\n', source->length); line != NULL;
       line = memchr(line, '\n', (size_t)(end - line))) {
    ++line;
    const char *member = line;
    while (member < end && (*member == ' ' || *member == '\t'))
      ++member;
    if (member != line && member < end && *member == '"') {
      const size_t width = (size_t)(member - line);
      return width == 2 || width == 4 ? (uint32_t)width : fallback;
    }
  }
  return fallback;
}

typedef struct {
  const char *name;
  void (*render)(jh_vscode_t *, esp_json_t *, jb_json_tree_view_t);
  uint32_t indent;
} ide_output_t;

/* Only projects that supply their own additions manage the reference file. */
static void project_keys(jh_vscode_t *ide, esp_json_t *json,
                         jb_json_tree_view_t current) {
  (void)current;
  esp_json_array(json, "keys");
  for (size_t i = 0; i < jh_json_count(ide->keybindings); ++i)
    esp_json_tree(json, NULL, jh_json_item(ide->keybindings, i));
  const jb_json_tree_view_t binding =
      jh_json_field(ide->project_files, "binding");
  if (binding.tree)
    esp_json_tree(json, NULL, binding);
  esp_json_array_end(json);
}

static bool valid_additions(jh_vscode_t *ide) {
  jh_esp_t *e = &ide->env;
  const jb_json_tree_view_t extra = ide->project_files;
  const jb_json_tree_view_t task = jh_json_field(extra, "task");
  const jb_json_tree_view_t binding = jh_json_field(extra, "binding");
  int64_t version = 0;
  if (!jh_json_int64(jh_json_field(extra, "schemaVersion"), &version) ||
      version != 1 || jh_json_type(ide->keybindings) != JB_JSON_ARRAY)
    return ESP_FAIL(e, jh_span("invalid VS Code project additions"));
  if (!task.tree && !binding.tree)
    return true;
  const char *label = jh_ide_field(e, task, "label");
  const char *after = jh_ide_field(e, extra, "after");
  bool anchor = false;
  for (size_t i = 0; i < jh_json_count(ide->task_template); ++i) {
    const char *name =
        jh_ide_field(e, jh_json_item(ide->task_template, i), "label");
    if (!strcmp(label, name))
      return ESP_FAIL(e, jh_span("project task overrides a managed task"));
    anchor |= !strcmp(after, name);
  }
  if (!anchor || !*label || !*jh_ide_field(e, task, "command") ||
      (binding.tree && (!*jh_ide_field(e, binding, "key") ||
                        strcmp(jh_ide_field(e, binding, "args"), label))))
    return ESP_FAIL(e, jh_span("invalid project task or keybinding"));
  return esp_ok(e);
}

static const ide_output_t outputs[] = {
    {"tasks.json", jh_ide_tasks, 2},
    {"settings.json", jh_ide_settings, 4},
    {"launch.json", jh_ide_launch, 4},
    {"keybindings.reference.json", project_keys, 4}};

static jb_json_tree_t *render(jh_vscode_t *ide, const ide_output_t *output,
                              jb_json_tree_view_t current,
                              jb_json_tree_view_t *value) {
  jh_esp_t *e = &ide->env;
  esp_json_t json = {0};
  jb_json_tree_t *tree = NULL;
  if (esp_json_begin(e, &json)) {
    output->render(ide, &json, current);
    esp_json_end(&json);
    if (esp_storage(e, json.status))
      tree = esp_parse_text(e, jh_string_span(&json.text), value);
  } else
    esp_json_end(&json);
  jb_string_destroy(&json.text);
  return tree;
}

bool jh_ide_format(jh_esp_t *e, jb_json_tree_view_t value, uint32_t indent,
                   jb_string_t *text) {
  return jh_ide_format_json(e, value, indent, false, text);
}

bool jh_ide_format_json(jh_esp_t *e, jb_json_tree_view_t value, uint32_t indent,
                        bool ascii, jb_string_t *text) {
  const jb_json_tree_format_t format = {16 * 1024 * 1024, indent, false, ascii};
  size_t written = 0;
  return esp_storage(e, jb_string_init(text, jb_heap_allocator())) &&
         esp_storage(e, jb_json_tree_format(value, &format, jh_string_sink,
                                            text, &written)) &&
         esp_storage(e, jh_append(text, "\n"));
}

static bool array_fields(jh_esp_t *e, jb_json_tree_view_t document,
                         const char *const fields[], size_t count) {
  for (size_t i = 0; i < count; ++i) {
    const jb_json_tree_view_t field = jh_json_field(document, fields[i]);
    if (field.tree != NULL && jh_json_type(field) != JB_JSON_ARRAY &&
        jh_json_type(field) != JB_JSON_NULL)
      return ESP_FAIL(e, jh_span("VS Code field must be an array: "),
                      jh_span(fields[i]));
  }
  return true;
}

/* Folder-open output contains just the managed members. Preserve the order
 * and contents of every other top-level field in the original document. */
static bool apply_picker(jh_esp_t *e, jb_json_tree_t *current,
                         jb_json_tree_view_t patch) {
  bool unchanged = true;
  for (size_t i = 0; i < jh_json_count(patch) && esp_ok(e); ++i) {
    const jb_json_tree_view_t item = jh_json_item(patch, i);
    const jb_json_span_t key = jh_json_key(item);
    jb_json_tree_view_t root = {0}, old = {0};
    if (!esp_storage(e, jb_json_tree_root(current, &root)))
      break;
    (void)jb_json_tree_find(root, key, &old);
    if (!esp_tree_equal(e, old, item)) {
      (void)esp_storage(e, jb_json_tree_set(current, key, item));
      unchanged = false;
    }
  }
  return unchanged;
}

static void write_outputs(jh_cli_t *ctx, jh_vscode_t *ide, const char *vscode,
                          bool check, bool dry_run, bool templates_only) {
  jh_esp_t *e = &ide->env;
  jb_json_tree_t *trees[COUNTOF(outputs)] = {0};
  jb_json_tree_view_t values[COUNTOF(outputs)] = {0};
  const char *paths[COUNTOF(outputs)] = {0};
  jb_string_t formatted[COUNTOF(outputs)] = {{0}};
  bool unchanged[COUNTOF(outputs)] = {false};
  bool different[COUNTOF(outputs)] = {false};
  size_t changed = 0, bytes = 1024;
  for (size_t i = 0; i < COUNTOF(outputs) && esp_ok(e); ++i) {
    if ((ide->picker_only && i == 1) ||
        (outputs[i].render == project_keys && !ide->project_files.tree)) {
      unchanged[i] = true;
      continue;
    }
    paths[i] = esp_join(e, vscode, outputs[i].name);
    jb_json_tree_view_t view = {0};
    jb_file_data_t source = {0};
    jb_json_tree_t *current =
        templates_only || outputs[i].render == project_keys
            ? NULL
            : load_optional(ctx, e, paths[i], ide->picker_only && i == 0, &view,
                            &source);
    const char *const task_fields[] = {"inputs", "tasks"},
                      *const launch_fields[] = {"configurations"};
    if (esp_ok(e) && ide->picker_only && i == 0 &&
        jh_json_type(jh_json_field(view, "tasks")) != JB_JSON_ARRAY)
      (void)ESP_FAIL(e, jh_span("tasks.json field 'tasks' must be an array"));
    if (esp_ok(e) &&
        (i != 0 || array_fields(e, view, task_fields, COUNTOF(task_fields))) &&
        (i != 2 ||
         array_fields(e, view, launch_fields, COUNTOF(launch_fields))))
      trees[i] = render(ide, &outputs[i], view, &values[i]);
    if (trees[i] && outputs[i].render == project_keys)
      values[i] = jh_json_field(values[i], "keys");
    /* No probe profiles and no previous list: leave configurations absent
     * even when creating launch.json for the first time. */
    if (ide->picker_only && i == 2 && trees[i] &&
        jh_json_type(jh_json_field(view, "configurations")) == JB_JSON_NULL &&
        !jh_json_count(jh_json_field(values[i], "configurations")) &&
        esp_storage(e, jb_json_tree_erase(trees[i], jh_span("configurations"))))
      (void)esp_storage(e, jb_json_tree_root(trees[i], &values[i]));
    if (ide->picker_only && current && trees[i]) {
      unchanged[i] = apply_picker(e, current, values[i]);
      jb_json_tree_destroy(trees[i]);
      trees[i] = current;
      current = NULL;
      (void)esp_storage(e, jb_json_tree_root(trees[i], &values[i]));
    } else
      unchanged[i] = !templates_only && current != NULL && trees[i] != NULL &&
                     esp_tree_equal(e, view, values[i]);
    const uint32_t indent = file_indent(
        &source,
        ide->picker_only || (i == 0 && ide->example) ? 4u : outputs[i].indent);
    if (trees[i] != NULL &&
        (i == 1 && source.data != NULL
             ? jh_ide_edit_settings(e, &source, view, values[i], &formatted[i])
             : jh_ide_format(e, values[i], indent, &formatted[i])))
      bytes += 2 * jb_string_size(&formatted[i]);
    jb_json_tree_destroy(current);
    jb_file_release(&source);
  }
  /* Compare before writing: a check lists every stale file, and a sync has
   * its result ready before it changes the first one. */
  for (size_t i = 0; i < COUNTOF(outputs) && esp_ok(e) && !dry_run; ++i) {
    if (!unchanged[i] &&
        esp_storage(e, jb_file_write_atomic(paths[i],
                                            jb_string_data(&formatted[i]),
                                            jb_string_size(&formatted[i]), true,
                                            &different[i])) &&
        different[i]) {
      ++changed;
      if (check)
        fprintf(stderr, "out of date: %s\n", paths[i]);
    }
  }
  if (esp_ok(e) && check && changed != 0)
    (void)jh_cli_require(ctx, HAL_ECONFIG, 1, "VS Code files are out of date");
  if (esp_ok(e) && ctx->json) {
    /* Every key of the files takes at least 4 bytes of their text. */
    jh_result_begin(ctx, bytes, bytes / 4);
    jh_result_text(ctx, "command", ctx->command->name);
    jh_result_text(ctx, "status", "HAL_OK");
    jh_result_number(ctx, "changed", changed);
    jh_result_object(ctx, "files");
    for (size_t i = 0; i < COUNTOF(outputs); ++i)
      if (trees[i])
        jh_result_tree(ctx, outputs[i].name, values[i]);
    jh_result_object_end(ctx);
  }
  if (esp_ok(e) && ide->picker_only && ide->assemblies.tree)
    (void)jh_ide_state_drop_board(ctx, ide->project);
  if (esp_ok(e) && changed != 0 && !check)
    (void)esp_storage(e, jb_fs_mkdir(vscode, true));
  for (size_t i = 0; i < COUNTOF(outputs) && esp_ok(e) && !check; ++i) {
    bool written = false;
    if (different[i] &&
        esp_storage(e, jb_file_write_atomic(
                           paths[i], jb_string_data(&formatted[i]),
                           jb_string_size(&formatted[i]), false, &written)) &&
        written && (!ide->picker_only || ctx->args.present[opt_verbose]))
      fprintf(stderr, "updated: %s\n", paths[i]);
  }
  if (esp_ok(e) && ide->picker_only) {
    FILE *summary = ctx->json ? stderr : stdout;
    if (!changed)
      fprintf(summary,
              "VS Code target picker and debug profiles are current: %s\n",
              ide->project);
    else
      fprintf(summary,
              "Updated VS Code target picker and debug profiles from "
              "JaszczurHAL: %s%s%s\n",
              different[0] ? paths[0] : "", changed == 2 ? ", " : "",
              different[2] ? paths[2] : "");
  }
  if (esp_ok(e) && ctx->json)
    (void)jh_result_finish(ctx);
  for (size_t i = 0; i < COUNTOF(outputs); ++i) {
    jb_string_destroy(&formatted[i]);
    jb_json_tree_destroy(trees[i]);
  }
}

static void project_documents(jh_cli_t *ctx, const char *project, bool picker,
                              bool check, bool dry_run, bool templates_only,
                              const char *build, jb_string_t *documents,
                              const jh_hardware_registry_t *shared);

int jh_cli_ide_vscode(jh_cli_t *ctx) {
  if (!strcmp(ctx->command->second, "create-example")) {
    if (jh_cli_value(ctx, opt_root, "ide create-example requires --root")) {
      const char *project = ctx->args.present[opt_output]
                                ? ctx->args.values[opt_output]
                                : JH_STANDALONE_NAME;
      project_documents(ctx, project, false, false, false, true,
                        JH_VSCODE_FOLDER "/.build", NULL, NULL);
    }
    return 0;
  }
  const bool picker = !strcmp(ctx->command->second, "sync-board-picker");
  const jb_vector_t *command = &ctx->args.command;
  const char *verb = jb_vector_size(command) == 3
                         ? jb_string_data(jh_list_at(command, 2))
                         : "sync";
  const bool check = ctx->args.present[opt_check] || strcmp(verb, "check") == 0;
  const bool dry_run = ctx->args.present[opt_dry_run];
  const bool templates_only = ctx->args.present[opt_template_only];
  if (!jh_cli_value(ctx, opt_project,
                    picker ? "sync-board-picker requires --project"
                           : "ide vscode requires --project") ||
      !jh_cli_require(
          ctx,
          (strcmp(verb, "sync") == 0 || strcmp(verb, "check") == 0) &&
                  !(check && dry_run) && (!templates_only || dry_run) &&
                  (!dry_run || ctx->json)
              ? HAL_OK
              : HAL_EINVAL,
          2, "use ide vscode sync/check or --dry-run --json"))
    return 0;
  const char *project =
      jh_cli_path(ctx, ctx->args.values[opt_project], ctx->base, true);
  project_documents(ctx, project, picker, check, dry_run, templates_only, NULL,
                    NULL, NULL);
  return 0;
}

void jh_ide_example(jh_cli_t *ctx, const jh_hardware_registry_t *registry,
                    const char *project, const char *build,
                    jb_string_t documents[3]) {
  project_documents(ctx, project, false, false, true, true, build, documents,
                    registry);
}

void jh_ide_documents(jh_vscode_t *ide, jb_string_t documents[3]) {
  for (size_t i = 0; i < 3 && esp_ok(&ide->env); ++i) {
    jb_json_tree_view_t value = {0};
    jb_json_tree_t *tree =
        render(ide, &outputs[i], (jb_json_tree_view_t){0}, &value);
    if (tree)
      (void)jh_ide_format(&ide->env, value, 4, &documents[i]);
    jb_json_tree_destroy(tree);
  }
}

static void project_documents(jh_cli_t *ctx, const char *project, bool picker,
                              bool check, bool dry_run, bool templates_only,
                              const char *build, jb_string_t *documents,
                              const jh_hardware_registry_t *shared) {
  const jh_esp_options_t options = {.base = ctx->base};
  /* A batch passes the registry it loaded once from the same --root. */
  jh_hardware_registry_t owned = {0};
  jh_hardware_registry_init(&owned);
  jh_vscode_t ide = {.env = {.options = &options, .failure = &ctx->failure},
                     .picker_only = picker,
                     .generated_build = build,
                     .project = project,
                     .registry = shared != NULL ? shared : &owned};
  jh_esp_t *e = &ide.env;
  jh_project_config_init(&ide.declarations);
  jb_json_tree_t *manifest = NULL, *tasks = NULL, *launch = NULL,
                 *assemblies = NULL, *tree_check = NULL, *settings = NULL,
                 *task_aliases = NULL, *additions = NULL, *base_keys = NULL;
  if (!esp_list_init(e, &e->strings))
    goto done;
  const bool create =
      ctx->command && !strcmp(ctx->command->second, "create-example");
  if (create)
    ide.project = esp_resolve(e, esp_expand_user(e, project), ctx->base);
  const char *vscode = esp_join(e, ide.project, ".vscode");
  if (picker || ctx->args.present[opt_root])
    e->repo_root = jh_cli_checkout(ctx);
  else {
    jb_json_tree_view_t view = {0};
    settings = load_optional(ctx, e, esp_join(e, vscode, "settings.json"), true,
                             &view, NULL);
    const char *configured = jh_ide_field(e, view, "jaszczurhal.root");
    const char *prefix = JH_VSCODE_FOLDER "/";
    if (strncmp(configured, prefix, strlen(prefix)) == 0)
      configured += strlen(prefix);
    e->repo_root =
        *configured == '\0' ? "" : esp_resolve(e, configured, ide.project);
    if (*e->repo_root == '\0')
      (void)ESP_FAIL(e, jh_span("set jaszczurhal.root or pass --root"));
  }
  if (!esp_ok(e))
    goto done;
  const char *manifest_path = esp_join(e, vscode, "jaszczurhal.project.json");
  if (!create)
    manifest = load_optional(ctx, e, manifest_path,
                             documents || (!templates_only && !picker),
                             &ide.manifest, NULL);
  if (documents) {
    jb_vector_t findings = {0};
    if (esp_list_init(e, &findings) && esp_ok(e) &&
        jh_manifest_findings(ide.manifest, jh_span(manifest_path), &findings,
                             e->failure) == HAL_OK &&
        jb_vector_size(&findings))
      (void)jh_cli_error(ctx, HAL_ECONFIG, 1,
                         JH_PARTS(jh_cli_lines(ctx, &findings, "")));
    jh_list_destroy(&findings);
    if (!esp_ok(e))
      goto done;
  }
  const char *templates = esp_join(e, e->repo_root, "vscode/examples");
  jb_json_tree_view_t task_root = {0}, launch_root = {0};
  tasks = load_optional(ctx, e, esp_join(e, templates, "tasks.json"), true,
                        &task_root, NULL);
  if (!picker)
    task_aliases = load_optional(
        ctx, e,
        esp_join(e, e->repo_root, "config/tooling/vscode_task_aliases.json"),
        false, &ide.task_aliases, NULL);
  launch = load_optional(ctx, e, esp_join(e, templates, "launch.json"), true,
                         &launch_root, NULL);
  tree_check = load_optional(
      ctx, e, esp_join(e, templates, "check-device-tree.task.json"), true,
      &ide.tree_check, NULL);
  ide.task_template = jh_json_field(task_root, "tasks");
  ide.launch_template = jh_json_field(launch_root, "configurations");
  if (ctx->command && !strcmp(ctx->command->name, "ide.vscode") &&
      ctx->args.present[opt_file]) {
    const char *file = esp_resolve(e, ctx->args.values[opt_file], ctx->base);
    additions = load_optional(ctx, e, file, true, &ide.project_files, NULL);
    jb_json_tree_view_t defaults = {0};
    base_keys = load_optional(
        ctx, e, esp_join(e, e->repo_root, "config/tooling/vscode_project.json"),
        true, &defaults, NULL);
    ide.keybindings = jh_json_field(defaults, "keybindings");
    if (!esp_ok(e) || !valid_additions(&ide))
      goto done;
  }
  if (!esp_ok(e) || !jh_ide_validate_task_aliases(&ide) ||
      (shared == NULL &&
       jh_hardware_registry_load(&owned, e->repo_root, JH_ESP_MAX_BYTES,
                                 e->failure) != HAL_OK))
    goto done;
  if (create) {
    /* A new project ignores local settings and any unrelated files left in
     * the output directory by a previous user of --force. */
    ide.hal_relative = relative_hal(&ide);
    jh_ide_create(ctx, &ide);
    goto done;
  }
  const char *device_tree = esp_join(e, ide.project, "device_tree.json");
  if (esp_is_file(device_tree))
    assemblies = load_assemblies(&ide, device_tree);
  if (!select_board(ctx, &ide))
    goto done;
  ide.hal_relative = relative_hal(&ide);
  ide.example = strcmp(jh_ide_field(e, ide.manifest, "project"),
                       "JaszczurHAL examples") == 0;
  ide.module = ctx->args.present[opt_name] ? ctx->args.values[opt_name]
               : ide.example               ? ""
                             : jh_ide_field(e, ide.manifest, "module");
  ide.usb_product =
      ctx->args.present[opt_usb_product]
          ? ctx->args.values[opt_usb_product]
          : jh_ide_field(e, jh_json_field(ide.manifest, "identity"),
                         "usbProduct");
  const char *header = esp_join(e, ide.project, "hal_project_config.h");
  jb_vector_t empty = {0};
  if (!picker && esp_list_init(e, &empty))
    (void)jh_project_config_read(header, &empty, "", NULL, &ide.declarations,
                                 e->failure);
  jh_list_destroy(&empty);
  if (ide.assemblies.tree != NULL &&
      esp_storage(e, jb_vector_init(&ide.builds, sizeof(example_build_t),
                                    jb_heap_allocator())))
    jh_project_matrix(ctx, ide.registry, "", ide.project, false, &ide.builds);
  if (documents) {
    /* A batch validates and renders every project before publishing any. */
    jh_ide_documents(&ide, documents);
  } else if (esp_ok(e))
    write_outputs(ctx, &ide, vscode, check, dry_run, templates_only);
done:
  if (picker && ctx->failure.status != HAL_OK &&
      ctx->failure.exit_code != 130 && ctx->failure.status != HAL_EINVAL)
    ctx->failure.exit_code = 3;
  jb_vector_destroy(&ide.builds);
  jh_project_config_destroy(&ide.declarations);
  jh_hardware_registry_destroy(&owned);
  jb_json_tree_destroy(tree_check);
  jb_json_tree_destroy(additions);
  jb_json_tree_destroy(base_keys);
  jb_json_tree_destroy(task_aliases);
  jb_json_tree_destroy(assemblies);
  jb_json_tree_destroy(launch);
  jb_json_tree_destroy(tasks);
  jb_json_tree_destroy(settings);
  jb_json_tree_destroy(manifest);
  jh_list_destroy(&e->strings);
}
