/* Repository VS Code tasks use the same registry, configuration selection,
 * build key and library runners as the public library commands. */
#include "jh_build_support.h"
#include "jh_ide_state.h"
#include "jh_ide_vscode.h"
#include "jh_json_check.h"
#include "jh_library_build.h"
#include "jh_process_support.h"
#include "jh_python_repr.h"
#include <jb/filesystem.h>
#include <string.h>

typedef struct {
  jh_cli_t *ctx;
  jh_hardware_registry_t registry;
  const char *root, *state, *properties;
} workspace_t;

typedef struct {
  const char *target, *board, *provider, *config, *assembly, *variant;
  const char *label, *build, *install, *database, *archive, *relative;
} profile_t;

static bool require_profile(jh_cli_t *ctx, bool ok, const char *message) {
  return jh_cli_require(ctx, ok ? HAL_OK : HAL_ECONFIG, 3, message);
}

static const char *attribute(jh_cli_t *ctx, jb_json_tree_view_t doc,
                             const char *key) {
  const jb_json_span_t s = jh_build_descriptor_text(doc, key, NULL);
  if (s.length && memchr(s.data, 0, s.length))
    (void)require_profile(ctx, false, "invalid library profile string");
  return s.length ? jh_cli_text(ctx, JH_PARTS(s)) : "";
}

static bool provider_for(const jh_board_descriptor_t *target,
                         jb_json_span_t *provider) {
  if (!target)
    return false;
  *provider = jh_build_descriptor_text(target->root, "build", "provider");
  return jh_span_equal(*provider, jh_span("host")) ||
         jh_build_library_provider(*provider);
}

static bool select_board(workspace_t *w, profile_t *p) {
  jh_cli_t *ctx = w->ctx;
  const jh_board_registry_t *r = &w->registry.boards;
  const jh_board_descriptor_t *target =
      jh_board_registry_find(&r->targets, jh_span(p->target));
  jb_json_span_t provider = {0};
  if (!require_profile(ctx, provider_for(target, &provider),
                       "unknown library target"))
    return false;
  if (!p->board)
    p->board = attribute(ctx, target->root, "defaultBoard");
  const jh_board_descriptor_t *board =
      jh_board_registry_find(&r->boards, jh_span(p->board));
  if (!require_profile(ctx,
                       board && jh_ide_applicable_board(board->root, p->target),
                       "board is not compatible with the library target"))
    return false;
  p->provider = jh_cli_text(ctx, JH_PARTS(provider));
  return ctx->failure.status == HAL_OK;
}

static bool select_tree(workspace_t *w, profile_t *p) {
  jh_cli_t *ctx = w->ctx;
  jh_hardware_t hw = {0};
  jb_string_t selected = {0};
  jb_json_tree_t *tree = NULL;
  const char *file = jh_cli_path(ctx, "device_tree.json", p->config, false);
  if (jh_cli_ok(ctx, jb_string_init(&selected, jb_heap_allocator())) &&
      jh_cli_ok(ctx,
                jh_hardware_load(&hw, &w->registry, file, &ctx->failure)) &&
      jh_cli_ok(ctx,
                jh_hardware_select(&hw, NULL, *p->assembly ? p->assembly : NULL,
                                   &selected, &ctx->failure))) {
    const jb_json_tree_view_t selection =
        jh_cli_parse_result(ctx, &selected, &tree);
    p->assembly = attribute(ctx, selection, "name");
    p->target = attribute(ctx, selection, "target");
    p->board = attribute(ctx, selection, "board");
  }
  jb_json_tree_destroy(tree);
  jb_string_destroy(&selected);
  jh_hardware_destroy(&hw);
  if (ctx->failure.status != HAL_OK)
    return false;
  jh_project_config_t config;
  jh_project_config_init(&config);
  const char *header =
      jh_cli_path(ctx, "hal_project_config.h", p->config, false);
  bool found = !*p->variant;
  if (ctx->failure.status == HAL_OK &&
      jh_cli_ok(ctx,
                jh_project_config_read(header, &ctx->args.lists[opt_define], "",
                                       NULL, &config, &ctx->failure))) {
    for (size_t i = 0; !found && i < jb_vector_size(&config.variants); ++i) {
      const jh_config_variant_t *v = jb_vector_const_at(&config.variants, i);
      found = !strcmp(p->variant, jb_string_data(&v->id));
    }
  }
  jh_project_config_destroy(&config);
  return require_profile(ctx, found,
                         "unknown variant in library configuration");
}

static const char *build_key(jh_cli_t *ctx, const profile_t *p) {
  if (!p->config)
    return p->board;
  jb_vector_t requests = {0};
  jb_string_t key = {0};
  const char *result = "";
  if (jh_cli_ok(ctx, jh_list_init(&requests)) &&
      jh_cli_ok(ctx,
                jh_list_push_parts(&requests, JH_PARTS(jh_span("variant="),
                                                       jh_span(p->variant)))) &&
      jh_cli_ok(ctx, jb_string_init(&key, jb_heap_allocator())) &&
      jh_cli_ok(ctx, jh_library_key(p->config, ctx->base, p->assembly,
                                    &requests, &key, &ctx->failure)))
    result = jh_cli_text(ctx, JH_PARTS(jh_string_span(&key)));
  jb_string_destroy(&key);
  jh_list_destroy(&requests);
  return result;
}

static bool resolve_profile(workspace_t *w, profile_t *p) {
  jh_cli_t *ctx = w->ctx;
  if ((p->config && !select_tree(w, p)) || !select_board(w, p))
    return false;
  p->label =
      p->config
          ? jh_cli_text(ctx, JH_PARTS(jh_span(p->config), jh_span(" assembly "),
                                      jh_span(p->assembly),
                                      jh_span(*p->variant ? " variant " : ""),
                                      jh_span(p->variant)))
          : jh_cli_text(ctx, JH_PARTS(jh_span(p->target), jh_span(":"),
                                      jh_span(p->board)));
  const char *key = build_key(ctx, p);
  const char *suffix = jh_cli_text(
      ctx, JH_PARTS(jh_span(p->target), jh_span("/"), jh_span(key)));
  const char *build = jh_cli_text(
      ctx, JH_PARTS(jh_span(".build/vscode/library/"), jh_span(suffix)));
  const char *install =
      jh_cli_text(ctx, JH_PARTS(jh_span(".build/install/"), jh_span(suffix)));
  p->relative =
      jh_cli_text(ctx, JH_PARTS(jh_span("${workspaceFolder}/"), jh_span(build),
                                jh_span("/compile_commands.json")));
  p->build = jh_cli_path(ctx, build, w->root, false);
  p->install = jh_cli_path(ctx, install, w->root, false);
  p->database = jh_cli_path(ctx, "compile_commands.json", p->build, false);
  p->archive = jh_cli_path(
      ctx, !strcmp(p->provider, "host") ? "libhal_mock.a" : "libJaszczurHAL.a",
      p->build, false);
  return ctx->failure.status == HAL_OK;
}

static bool stored_profile(workspace_t *w, profile_t *p) {
  jh_cli_t *ctx = w->ctx;
  bool exists = false;
  jb_json_tree_t *tree = NULL;
  jb_json_tree_view_t view = {0};
  int64_t version = 0;
  if (jh_cli_ok(ctx,
                jh_json_read_settings(&ctx->location, w->state, 1024 * 1024,
                                      &tree, &exists, &ctx->failure))) {
    if (!exists)
      p->target = "rp2040";
    else if (jh_cli_ok(ctx, jb_json_tree_root(tree, &view)) &&
             require_profile(ctx,
                             jh_json_int64(jh_json_field(view, "schemaVersion"),
                                           &version) &&
                                 version == 1,
                             "unsupported library workspace state")) {
      if (jh_json_field(view, "configDir").tree) {
        const char *dir = attribute(ctx, view, "configDir");
        if (require_profile(ctx, *dir != 0,
                            "missing library configuration directory"))
          p->config = jh_cli_path(ctx, dir, ctx->base, true);
        p->assembly = attribute(ctx, view, "assembly");
        p->variant = attribute(ctx, view, "variant");
      } else {
        p->target = attribute(ctx, view, "target");
        p->board = attribute(ctx, view, "board");
      }
    }
  }
  jb_json_tree_destroy(tree);
  return ctx->failure.status == HAL_OK && resolve_profile(w, p);
}

static size_t read_index(jh_cli_t *ctx, const char *prompt, size_t count) {
  jb_string_t answer = {0};
  uint64_t value = 0;
  bool negative = false;
  if (jh_cli_ok(ctx, jb_string_init(&answer, jb_heap_allocator())) &&
      jh_ide_prompt(ctx, prompt, &answer)) {
    (void)require_profile(ctx,
                          jh_python_int(jh_string_span(&answer), 10, count + 1,
                                        &negative, &value) &&
                              !negative && value > 0 && value <= count,
                          "selection cancelled or invalid");
  }
  jb_string_destroy(&answer);
  return ctx->failure.status == HAL_OK ? (size_t)value - 1 : SIZE_MAX;
}

static void choose_tree(workspace_t *w, profile_t *p) {
  jh_cli_t *ctx = w->ctx;
  jb_vector_t builds = {0};
  if (jh_cli_ok(ctx, jb_vector_init(&builds, sizeof(example_build_t),
                                    jb_heap_allocator())))
    jh_project_matrix(ctx, &w->registry, "", p->config, false, &builds);
  for (size_t i = 0; i < jb_vector_size(&builds); ++i) {
    const example_build_t *b = jb_vector_const_at(&builds, i);
    printf("%2zu. %s (%s) variant %s\n", i + 1, b->assembly, b->target,
           *b->variant ? b->variant : "base");
  }
  if (ctx->failure.status == HAL_OK) {
    const size_t index = read_index(
        ctx, "Select assembly/variant number: ", jb_vector_size(&builds));
    if (index != SIZE_MAX) {
      const example_build_t *b = jb_vector_const_at(&builds, index);
      p->assembly = b->assembly;
      p->variant = b->variant;
    }
  }
  jb_vector_destroy(&builds);
}

static void choose_board(workspace_t *w, profile_t *p,
                         const profile_t *previous) {
  jh_cli_t *ctx = w->ctx;
  const jh_board_registry_t *r = &w->registry.boards;
  size_t count = 0;
  if (previous)
    printf("Active library profile: %s\n", previous->label);
  for (unsigned pass = 0; pass < 2; ++pass) {
    size_t index = 0;
    for (size_t i = 0; i < jb_vector_size(&r->targets); ++i) {
      const jh_board_descriptor_t *t = jb_vector_const_at(&r->targets, i);
      jb_json_span_t provider = {0};
      if (!provider_for(t, &provider))
        continue;
      const char *id = jb_string_data(&t->id);
      for (size_t k = 0; k < jb_vector_size(&r->boards); ++k) {
        const jh_board_descriptor_t *b = jb_vector_const_at(&r->boards, k);
        if (!jh_ide_applicable_board(b->root, id))
          continue;
        const char *board = jb_string_data(&b->id);
        if (pass && index == count) {
          p->target = id;
          p->board = board;
          return;
        }
        if (!pass)
          printf("%2zu. %s:%s - %s%s%s\n", index + 1, id, board,
                 attribute(ctx, b->root, "displayName"),
                 !strcmp(attribute(ctx, b->root, "status"), "experimental")
                     ? " (experimental)"
                     : "",
                 previous && !previous->config &&
                         !strcmp(previous->target, id) &&
                         !strcmp(previous->board, board)
                     ? " *"
                     : "");
        ++index;
      }
    }
    count = read_index(ctx, "Select target/board number: ", index);
    if (count == SIZE_MAX)
      return;
  }
}

static bool selected_profile(workspace_t *w, profile_t *p,
                             const profile_t *previous) {
  jh_cli_t *ctx = w->ctx;
  const bool interactive = ctx->args.present[opt_interactive];
  if (ctx->args.present[opt_project_directory]) {
    p->config = jh_cli_path(ctx, ctx->args.values[opt_project_directory],
                            ctx->base, true);
    p->assembly = ctx->args.values[opt_assembly];
    p->variant = ctx->args.values[opt_variant_option];
    if (interactive)
      choose_tree(w, p);
  } else if (interactive)
    choose_board(w, p, previous);
  else {
    const char *raw = ctx->args.values[opt_selection];
    const char *label = strstr(raw, " - ");
    const size_t length = label ? (size_t)(label - raw) : strlen(raw);
    const char *sep = memchr(raw, ':', length);
    jb_json_span_t target = {0}, board = {0};
    if (!require_profile(
            ctx,
            sep &&
                jh_python_strip((jb_json_span_t){raw, (size_t)(sep - raw)},
                                &target) &&
                jh_python_strip(
                    (jb_json_span_t){sep + 1, length - (size_t)(sep - raw) - 1},
                    &board),
            "select needs --selection <target>:<board>, --interactive or "
            "--config-dir"))
      return false;
    p->target = jh_cli_text(ctx, JH_PARTS(target));
    p->board = jh_cli_text(ctx, JH_PARTS(board));
  }
  return ctx->failure.status == HAL_OK && resolve_profile(w, p);
}

static void describe(jh_cli_t *ctx, const profile_t *p, bool state) {
  if (state)
    jh_result_number(ctx, "schemaVersion", 1);
  if (!state || !p->config) {
    jh_result_text(ctx, "target", p->target);
    jh_result_text(ctx, "board", p->board);
  }
  if (p->config) {
    jh_result_text(ctx, "configDir", p->config);
    jh_result_text(ctx, "assembly", p->assembly);
    if (*p->variant)
      jh_result_text(ctx, "variant", p->variant);
    else if (!state)
      jh_result_null(ctx, "variant");
  }
}

static void properties(jh_cli_t *ctx, const profile_t *p) {
  const bool c17 =
      !strcmp(p->provider, "pico-sdk") || !strcmp(p->provider, "esp-idf");
  jh_result_array(ctx, "configurations");
  jh_result_object(ctx, NULL);
  jh_result_text(
      ctx, "name",
      jh_cli_text(ctx, JH_PARTS(jh_span("JaszczurHAL: "), jh_span(p->label))));
  jh_result_text(ctx, "compileCommands", p->relative);
  jh_result_text(ctx, "cStandard", c17 ? "c17" : "c11");
  jh_result_text(ctx, "cppStandard", "gnu++17");
  jh_result_object_end(ctx);
  jh_result_array_end(ctx);
  jh_result_number(ctx, "version", 4);
}

/* Never delete custom properties, even if they refer to our database. */
static void remove_matching(workspace_t *w, jb_json_tree_view_t expected) {
  jh_cli_t *ctx = w->ctx;
  jb_file_data_t file = {0};
  jb_json_tree_t *tree = NULL;
  jb_json_tree_view_t actual = {0};
  jh_esp_t env = {.failure = &ctx->failure};
  if (esp_list_init(&env, &env.strings) &&
      jb_file_read(w->properties, JH_ESP_MAX_BYTES, &file) == HAL_OK &&
      jh_json_loads_text((jb_json_span_t){(const char *)file.data, file.length},
                         &tree) == HAL_OK &&
      jb_json_tree_root(tree, &actual) == HAL_OK &&
      esp_tree_equal(&env, actual, expected) && ctx->failure.status == HAL_OK)
    (void)jh_cli_require(ctx, jb_fs_remove(w->properties, false), 3,
                         "cannot remove library IntelliSense settings");
  jb_json_tree_destroy(tree);
  jb_file_release(&file);
  jh_list_destroy(&env.strings);
}

typedef enum {
  save_state,
  save_properties,
  clear_properties,
  dump
} operation_t;

static void document(workspace_t *w, const profile_t *p, operation_t op) {
  jh_cli_t *ctx = w->ctx;
  const size_t capacity = 8 * strlen(w->root) + 6 * strlen(p->label) +
                          strlen(p->relative) * 6 + 2048;
  if (op == dump && ctx->json)
    jh_result_begin(ctx, capacity, 24);
  else {
    jh_result_writer(ctx, capacity, 24);
    jh_result_object(ctx, NULL);
  }
  if (op == save_properties || op == clear_properties)
    properties(ctx, p);
  else
    describe(ctx, p, op == save_state);
  if (op == dump) {
    jh_result_text(ctx, "provider", p->provider);
    jh_result_text(ctx, "state", w->state);
    jh_result_text(ctx, "buildDir", p->build);
    jh_result_text(ctx, "compileCommands", p->database);
    jh_result_text(ctx, "archive", p->archive);
    jh_result_text(ctx, "installDir", p->install);
    if (ctx->json) {
      (void)jh_result_finish(ctx);
      return;
    }
  }
  jh_result_object_end(ctx);
  size_t written = 0;
  if (ctx->failure.status != HAL_OK ||
      !jh_cli_ok(ctx, jb_json_writer_finish(&ctx->writer, &written)))
    return;
  jb_json_tree_t *tree = NULL;
  const jb_json_tree_view_t value =
      jh_cli_parse_result(ctx, &ctx->result, &tree);
  const jb_json_tree_format_t format = {JH_ESP_MAX_BYTES, 4, false, false};
  jb_string_t text = {0};
  if (ctx->failure.status == HAL_OK && op == clear_properties)
    remove_matching(w, value);
  else if (ctx->failure.status == HAL_OK &&
           jh_cli_ok(ctx, jb_string_init(&text, jb_heap_allocator())) &&
           jh_cli_ok(ctx, jb_json_tree_format(value, &format, jh_string_sink,
                                              &text, &written)) &&
           jh_cli_ok(ctx, jh_append(&text, "\n"))) {
    bool changed = false;
    const char *path = op == save_state ? w->state : w->properties;
    if (op == dump)
      (void)jh_cli_stdout(ctx, jh_string_span(&text));
    else if (jh_cli_require(
                 ctx,
                 jb_fs_mkdir(jh_cli_path(ctx, ".vscode", w->root, false), true),
                 3, "cannot create VS Code directory"))
      (void)jh_cli_require(ctx,
                           jb_file_write_atomic(path, jb_string_data(&text),
                                                jb_string_size(&text), false,
                                                &changed),
                           3, "cannot save library workspace settings");
  }
  jb_string_destroy(&text);
  jb_json_tree_destroy(tree);
}

static bool managed(workspace_t *w, const char *path, const char *directory) {
  const char *parent = jh_cli_path(w->ctx, directory, w->root, false);
  const char *real = jh_cli_path(w->ctx, path, w->root, true);
  return require_profile(w->ctx,
                         !strcmp(real, path) && jh_build_inside(real, parent) &&
                             !jh_build_inside(parent, real) &&
                             jh_build_inside(parent, w->root),
                         "refusing unsafe managed path");
}

static void remove_tree(jh_cli_t *ctx, const char *path) {
  jb_fs_info_t info = {0};
  const hal_status_t status = jb_fs_status(path, false, &info);
  if (status == HAL_ENOENT)
    return;
  if (jh_cli_require(ctx, status, 3, "cannot inspect managed path") &&
      require_profile(ctx, info.kind == JB_FS_DIRECTORY,
                      "expected managed directory"))
    (void)jh_cli_require(ctx, jb_fs_remove(path, true), 3,
                         "cannot remove managed directory");
}

/* Echo and run one CMake step. Its output and the compiler diagnostics reach
 * the terminal, where the problem matcher of the task reads them. */
static bool cmake(workspace_t *w, jh_esp_t *e, const char *exe,
                  const char *const *args) {
  jb_vector_t list = {0};
  int code = -1;
  hal_status_t status = HAL_OK;
  if (esp_list_init(e, &list)) {
    for (size_t i = 0; args[i] != NULL && esp_ok(e); ++i)
      (void)esp_push(e, &list, jh_span(args[i]));
    const esp_process_t process = {
        .program = exe, .arguments = &list, .mode = ESP_RUN_FORWARD};
    if (esp_ok(e))
      status = esp_process(e, &process, &code);
  }
  jh_list_destroy(&list);
  return esp_ok(e) && jh_cli_require(w->ctx, status, 5, "cannot run CMake") &&
         jh_cli_require(w->ctx, code == 0 ? HAL_OK : HAL_EIO, 5,
                        "mock library build failed");
}

static void mock_build(workspace_t *w, const profile_t *p) {
  const char *configure[] = {"-S",
                             w->root,
                             "-B",
                             p->build,
                             "-DCMAKE_BUILD_TYPE=Release",
                             "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
                             NULL};
  const char *build[] = {"--build",  p->build,     "--target",
                         "hal_mock", "--parallel", NULL};
  const jh_esp_options_t options = {
      .base = w->root, .verbose = true, .canceled = jh_cli_canceled};
  jh_esp_t e = {
      .options = &options, .failure = &w->ctx->failure, .log = stdout};
  jb_string_t exe = {0};
  if (jh_cli_ok(w->ctx, jb_string_init(&exe, jb_heap_allocator())) &&
      jh_cli_ok(w->ctx, jh_process_executable("cmake", w->root, false, &exe,
                                              &w->ctx->failure)) &&
      cmake(w, &e, jb_string_data(&exe), configure))
    (void)cmake(w, &e, jb_string_data(&exe), build);
  jb_string_destroy(&exe);
}

static void build_profile(workspace_t *w, const profile_t *p, bool install) {
  jh_cli_t *ctx = w->ctx;
  const bool mock = !strcmp(p->provider, "host");
  if (install && (mock || !strcmp(p->provider, "esp-idf"))) {
    (void)jh_cli_require(ctx, HAL_ECONFIG, 4,
                         "selected profile has no install contract");
    return;
  }
  printf("Building JaszczurHAL library profile %s\n", p->label);
  if (mock)
    mock_build(w, p);
  else {
    const jh_library_build_options_t options = {
        .root = w->root,
        .base = w->root,
        .target = p->target,
        .board = p->config ? "" : p->board,
        .assembly = p->config ? p->assembly : "",
        .variant = p->config ? p->variant : "",
        .project_config = p->config,
        .defines = &ctx->args.lists[opt_define],
        .output = p->build,
        .library_only = true,
        .canceled = jh_cli_canceled};
    jh_library_build_result_t result;
    jh_library_build_result_init(&result);
    (void)jh_cli_ok(ctx, jh_library_build(&options, &w->registry.boards,
                                          &result, &ctx->failure));
    jh_library_build_result_destroy(&result);
  }
  if (ctx->failure.status == HAL_OK &&
      jh_cli_require(ctx, esp_is_file(p->archive) ? HAL_OK : HAL_ENOENT, 5,
                     "library archive was not generated") &&
      jh_cli_require(ctx, esp_is_file(p->database) ? HAL_OK : HAL_ENOENT, 5,
                     "compile database was not generated")) {
    if (install) {
      if (managed(w, p->install, ".build/install"))
        remove_tree(ctx, p->install);
      if (ctx->failure.status == HAL_OK)
        (void)jh_cli_ok(ctx, jh_library_install(p->build, p->install, w->root,
                                                false, jh_cli_canceled, NULL,
                                                &ctx->failure));
    }
    if (ctx->failure.status == HAL_OK)
      document(w, p, save_properties);
    if (ctx->failure.status == HAL_OK)
      printf("IntelliSense now uses %s\n", p->database);
    if (install && ctx->failure.status == HAL_OK)
      printf("Installed JaszczurHAL profile to %s\n", p->install);
  }
  if (ctx->failure.status != HAL_OK && ctx->failure.exit_code != 130)
    ctx->failure.exit_code = 5;
}

static void perform(workspace_t *w, const char *action) {
  jh_cli_t *ctx = w->ctx;
  profile_t p = {0};
  if (!strcmp(action, "select")) {
    profile_t previous = {0};
    const bool valid = stored_profile(w, &previous);
    if (!valid) {
      /* A removed configuration directory must not prevent reselection. */
      if (ctx->failure.status == HAL_ENOMEM)
        return;
      jh_failure_destroy(&ctx->failure);
      jh_failure_init(&ctx->failure);
      jh_json_location_destroy(&ctx->location);
      jh_json_location_init(&ctx->location);
    }
    if (!selected_profile(w, &p, valid ? &previous : NULL))
      return;
    if (valid)
      document(w, &previous, clear_properties);
    if (ctx->failure.status == HAL_OK)
      document(w, &p, save_state);
    if (ctx->failure.status == HAL_OK)
      printf("Selected JaszczurHAL library profile %s\nRun Project: Refresh "
             "IntelliSense for the new profile.\n",
             p.label);
    return;
  }
  if (!(ctx->args.present[opt_project_directory] ? selected_profile(w, &p, NULL)
                                                 : stored_profile(w, &p)))
    return;
  if (!strcmp(action, "config-dump"))
    document(w, &p, dump);
  else if (managed(w, p.build, ".build/vscode/library") &&
           managed(w, p.install, ".build/install")) {
    if (!strcmp(action, "clean")) {
      remove_tree(ctx, p.build);
      if (ctx->failure.status == HAL_OK)
        remove_tree(ctx, p.install);
      if (ctx->failure.status == HAL_OK)
        document(w, &p, clear_properties);
      if (ctx->failure.status == HAL_OK)
        printf("Cleaned library profile %s\n", p.label);
    } else
      build_profile(w, &p, !strcmp(action, "install"));
  }
}

int jh_cli_ide_library(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_root, "ide library requires --root") ||
      !jh_cli_value(ctx, opt_action, "ide library requires --action"))
    return 2;
  const char *action = ctx->args.values[opt_action];
  bool selecting = !strcmp(action, "select"),
       tree = ctx->args.present[opt_project_directory];
  bool interactive = ctx->args.present[opt_interactive],
       selection = ctx->args.present[opt_selection];
  if ((!selecting &&
       (interactive || selection ||
        (strcmp(action, "build") && strcmp(action, "refresh-intellisense") &&
         strcmp(action, "config-dump") && strcmp(action, "clean") &&
         strcmp(action, "install")))) ||
      (selection && (interactive || tree)) ||
      (ctx->json && strcmp(action, "config-dump"))) {
    (void)jh_cli_require(ctx, HAL_EINVAL, 2,
                         "invalid library action or selection options");
    return 2;
  }
  if (!require_profile(
          ctx,
          tree || (!ctx->args.present[opt_assembly] &&
                   !ctx->args.present[opt_variant_option]),
          "--assembly and --variant need --config-dir with device_tree.json"))
    return 3;
  workspace_t w = {.ctx = ctx};
  jh_hardware_registry_init(&w.registry);
  w.root = jh_cli_path(ctx, ctx->args.values[opt_root], ctx->base, true);
  w.state =
      jh_cli_path(ctx, ".vscode/jaszczurhal.library.local.json", w.root, false);
  w.properties =
      jh_cli_path(ctx, ".vscode/c_cpp_properties.json", w.root, false);
  if (ctx->failure.status == HAL_OK &&
      require_profile(
          ctx, esp_is_file(jh_cli_path(ctx, "CMakeLists.txt", w.root, false)),
          "not a JaszczurHAL repository root") &&
      jh_cli_ok(ctx, jh_hardware_registry_load(
                         &w.registry, w.root, JH_ESP_MAX_BYTES, &ctx->failure)))
    perform(&w, action);
  jh_hardware_registry_destroy(&w.registry);
  if (ctx->failure.status != HAL_OK && ctx->failure.exit_code == 2)
    ctx->failure.exit_code = 3;
  return 0;
}
