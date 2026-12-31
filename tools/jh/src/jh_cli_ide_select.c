#include "jh_compile.h"
#include "jh_ide_state.h"
#include "jh_ide_vscode.h"
#include "jh_python_repr.h"
#include <jb/filesystem.h>
#include <string.h>

typedef struct {
  const char *target, *board, *assembly, *source;
} selected_t;

static const char *field(jh_cli_t *ctx, jb_json_tree_view_t doc,
                         const char *key) {
  jb_json_span_t text = {0};
  return jh_json_string(jh_json_field(doc, key), &text)
             ? jh_cli_text(ctx, JH_PARTS(text))
             : "";
}

static bool has_text(jb_json_tree_view_t doc, const char *key,
                     const char *text) {
  jb_json_span_t value = {0};
  return jh_json_string(jh_json_field(doc, key), &value) &&
         jh_span_equal(value, jh_span(text));
}

static bool listed_target(jb_json_tree_view_t doc, bool skeleton) {
  return !has_text(jh_json_field(doc, "build"), "provider", "host") &&
         has_text(doc, "status", "skeleton") == skeleton;
}

static void load_current_assembly(jh_cli_t *ctx, const char *project,
                                  jb_json_tree_view_t items,
                                  selected_t *current) {
  const char *const paths[] = {".vscode/jaszczurhal.local.json",
                               ".vscode/jaszczurhal.project.json"};
  const char *value = "";
  const char *origin = "automatic";
  for (size_t i = 0; i < COUNTOF(paths) && !*value; ++i) {
    const char *path = jh_cli_path(ctx, paths[i], project, false);
    jb_json_tree_t *tree = NULL;
    jb_json_tree_view_t root = {0};
    bool exists = false;
    if (jh_cli_ok(ctx,
                  jh_json_read_settings(&ctx->location, path, 1024u * 1024u,
                                        &tree, &exists, &ctx->failure)) &&
        tree != NULL && jh_cli_ok(ctx, jb_json_tree_root(tree, &root))) {
      value = field(ctx, root, "assembly");
      if (*value)
        origin = paths[i];
    }
    jb_json_tree_destroy(tree);
  }
  for (size_t i = 0; i < jh_json_count(items); ++i) {
    if (has_text(jh_json_item(items, i), "name", value) ||
        (!*value && jh_json_count(items) == 1)) {
      current->assembly = field(ctx, jh_json_item(items, i), "name");
      current->source = origin;
      break;
    }
  }
}

static void target_choices(jh_cli_t *ctx, const jh_board_registry_t *registry,
                           jb_vector_t *options, bool json) {
  for (unsigned pass = 0; pass < 2; ++pass) {
    for (size_t i = 0; i < jb_vector_size(&registry->targets); ++i) {
      const jh_board_descriptor_t *target =
          jb_vector_const_at(&registry->targets, i);
      if (!listed_target(target->root, pass != 0))
        continue;
      const char *id = jb_string_data(&target->id);
      if (json) {
        jh_result_object(ctx, NULL);
        const char *fields[] = {"id", "displayName", "status", "defaultBoard"};
        for (size_t k = 0; k < COUNTOF(fields); ++k) {
          const jb_json_tree_view_t value =
              jh_json_field(target->root, fields[k]);
          if (value.tree == NULL)
            jh_result_null(ctx, fields[k]);
          else
            jh_result_tree(ctx, fields[k], value);
        }
        jh_result_array(ctx, "boards");
      }
      for (size_t k = 0; k < jb_vector_size(&registry->boards); ++k) {
        const jh_board_descriptor_t *board =
            jb_vector_const_at(&registry->boards, k);
        if (!jh_ide_applicable_board(board->root, id))
          continue;
        if (json) {
          jh_result_object(ctx, NULL);
          jh_result_tree(ctx, "id", jh_json_field(board->root, "id"));
          jh_result_tree(ctx, "displayName",
                         jh_json_field(board->root, "displayName"));
          jh_result_object_end(ctx);
        } else if (!jh_cli_ok(
                       ctx,
                       jh_list_push_parts(
                           options,
                           JH_PARTS(
                               jh_span(id), jh_span(":"),
                               jh_string_span(&board->id), jh_span(" - "),
                               jh_span(field(ctx, target->root, "displayName")),
                               jh_span(" / "),
                               jh_span(field(ctx, board->root, "displayName")),
                               jh_span(pass ? " (skeleton)" : "")))))
          return;
      }
      if (json) {
        jh_result_array_end(ctx);
        jh_result_object_end(ctx);
      }
    }
  }
}

static void print_menu_json(jh_cli_t *ctx, bool tree, const selected_t *current,
                            jb_json_tree_view_t items,
                            const jh_board_registry_t *registry) {
  jh_result_writer(ctx, 32 * 1024, 32);
  jh_result_object(ctx, NULL);
  jh_result_object(ctx, "current");
  const char *key = tree ? "assembly" : "board";
  const char *value = tree ? current->assembly : current->board;
  if (!tree)
    jh_result_text(ctx, "target", current->target);
  if (*value)
    jh_result_text(ctx, key, value);
  else
    jh_result_null(ctx, key);
  jh_result_text(ctx, "source", current->source);
  jh_result_object_end(ctx);
  if (tree)
    jh_result_tree(ctx, "assemblies", items);
  else {
    jh_result_array(ctx, "targets");
    target_choices(ctx, registry, NULL, true);
    jh_result_array_end(ctx);
  }
  jh_result_object_end(ctx);
  (void)jh_result_emit(ctx);
}

static void print_menu(jh_cli_t *ctx, const jb_vector_t *options,
                       const selected_t *current, bool tree, bool prompt) {
  const jb_json_span_t selected =
      tree ? jh_span(current->assembly)
           : jh_cli_join(ctx, JH_PARTS(jh_span(current->target), jh_span(":"),
                                       jh_span(current->board)));
  if (tree)
    (void)jh_cli_stdout(
        ctx, jh_cli_join(
                 ctx, JH_PARTS(jh_span("Current assembly: "),
                               jh_span(*current->assembly ? current->assembly
                                                          : "(none selected)"),
                               jh_span(*current->source ? " (" : ""),
                               jh_span(current->source),
                               jh_span(*current->source ? ")" : ""),
                               jh_span("\n"))));
  else
    (void)jh_cli_stdout(
        ctx,
        jh_cli_join(ctx, JH_PARTS(jh_span("Current selection: target="),
                                  jh_span(current->target), jh_span(" board="),
                                  jh_span(*current->board ? current->board
                                                          : "(target default)"),
                                  jh_span(" ("), jh_span(current->source),
                                  jh_span(")\n"))));
  (void)jh_cli_stdout(ctx, jh_span(tree ? "Assemblies of device_tree.json:\n"
                                        : "Available targets:\n"));
  for (size_t i = 0;
       i < jb_vector_size(options) && ctx->failure.status == HAL_OK; ++i) {
    const jb_json_span_t option = jh_string_span(jh_list_at(options, i));
    const char *dash = strstr(option.data, " - ");
    const jb_json_span_t key = {option.data, dash ? (size_t)(dash - option.data)
                                                  : option.length};
    char label[32] = "   ";
    if (prompt)
      (void)snprintf(label, sizeof label, "  %2zu. ", i + 1);
    (void)jh_cli_stdout(
        ctx,
        jh_cli_join(
            ctx, JH_PARTS(jh_span(label),
                          jh_span(jh_span_equal(selected, key) ? "* " : "  "),
                          option, jh_span("\n"))));
  }
}

static bool read_menu(jh_cli_t *ctx, bool tree, const jb_vector_t *options,
                      jb_string_t *answer) {
  if (!jh_cli_stdout(ctx, jh_span("  q. cancel\n")) ||
      !jh_ide_prompt(ctx, tree ? "Assembly selection> " : "Board selection> ",
                     answer))
    return false;
  if (jh_ide_selection_canceled(jh_string_span(answer))) {
    (void)jh_cli_stdout(ctx, jh_span("Selection cancelled.\n"));
    return false;
  }
  uint64_t index = 0;
  bool negative = false;
  if (jh_python_int(jh_string_span(answer), 10, SIZE_MAX, &negative, &index)) {
    if (negative || index == 0 || index > jb_vector_size(options))
      return jh_cli_error(ctx, HAL_EINVAL, 2,
                          JH_PARTS(jh_span("selection out of range: "),
                                   jh_string_span(answer)));
    const jb_string_t *choice = jh_list_at(options, (size_t)index - 1);
    return jh_cli_ok(
        ctx, jb_string_assign(answer, jb_string_data(choice), choice->length));
  }
  return true;
}

static bool apply_choice(jh_cli_t *ctx, bool tree, const char *answer,
                         jh_compile_options_t *options) {
  jb_json_span_t key = {0};
  if (!jh_python_strip(jh_span(answer), &key) || !key.length)
    return jh_cli_require(ctx, HAL_EINVAL, 2, "empty board selection");
  const char *dash = strstr(key.data, " - ");
  if (dash && (size_t)(dash - key.data) + 3 <= key.length) {
    key.length = (size_t)(dash - key.data);
    (void)jh_python_strip(key, &key);
  }
  if (tree)
    options->assembly = jh_cli_text(ctx, JH_PARTS(key));
  else {
    const size_t token = strcspn(key.data, " \t\r\n");
    if (token < key.length)
      key.length = token;
    const char *split = memchr(key.data, ':', key.length);
    if (!split)
      split = memchr(key.data, '/', key.length);
    if (split == key.data)
      return jh_cli_require(ctx, HAL_EINVAL, 2, "invalid board selection");
    options->target = jh_cli_text(
        ctx, JH_PARTS(((jb_json_span_t){
                 key.data, split ? (size_t)(split - key.data) : key.length})));
    options->board =
        split ? jh_cli_text(ctx, JH_PARTS(((jb_json_span_t){
                                     split + 1, (size_t)(key.data + key.length -
                                                         split - 1)})))
              : "";
  }
  return ctx->failure.status == HAL_OK;
}

static void print_choice(jh_cli_t *ctx, const char *target, const char *board,
                         const char *assembly, bool tree) {
  if (tree)
    (void)jh_cli_stdout(
        ctx,
        jh_cli_join(
            ctx,
            JH_PARTS(
                jh_span("Selected assembly="), jh_span(assembly),
                jh_span(" (target="), jh_span(target), jh_span(" board="),
                jh_span(board),
                jh_span(
                    ")\nPersisted to .vscode/jaszczurhal.local.json "
                    "(gitignored; the manifest keeps its own choice).\n"))));
  else
    (void)jh_cli_stdout(
        ctx,
        jh_cli_join(
            ctx,
            JH_PARTS(jh_span("Selected target="), jh_span(target),
                     jh_span(" board="),
                     jh_span(*board ? board : "(target default)"),
                     jh_span("\nPersisted to .vscode/jaszczurhal.local.json "
                             "(gitignored; project default stays in the "
                             "manifest).\n"))));
}

static void persist(jh_cli_t *ctx, const jh_compile_options_t *options,
                    jb_json_tree_view_t config, bool tree) {
  const char *target = field(ctx, config, "target");
  const char *board = field(ctx, config, "board");
  const char *assembly = field(ctx, config, "assembly");
  const jh_ide_state_edit_t edits[] = {
      {"target", tree ? NULL : target},
      {"board", tree || !*options->board ? NULL : board},
      {"assembly", assembly}};
  if (!jh_ide_state_save(ctx, options->project, edits, tree ? 3 : 2))
    return;
  if (!ctx->json)
    print_choice(ctx, target, board, assembly, tree);
  if (ctx->failure.status == HAL_OK)
    jh_ide_refresh_selection(ctx, options, config);
}

static bool selector_options(jh_cli_t *ctx) {
  return jh_cli_value(ctx, opt_root, "select-board requires --root") &&
         jh_cli_require(ctx,
                        ctx->json && ctx->args.present[opt_interactive]
                            ? HAL_EINVAL
                            : HAL_OK,
                        2, "--interactive and --json cannot be combined");
}

int jh_cli_ide_select_board(jh_cli_t *ctx) {
  const char *project = jh_ide_project_directory(ctx);
  if (project == NULL || !selector_options(ctx))
    return 0;
  const char *hal = jh_cli_checkout(ctx);
  const char *tree_path = jh_cli_path(ctx, "device_tree.json", project, false);
  jb_fs_info_t info = {0};
  const bool tree = jb_fs_status(tree_path, true, &info) == HAL_OK &&
                    info.kind == JB_FS_REGULAR;
  jh_compile_options_t options = {.root = hal,
                                  .base = ctx->base,
                                  .project = project,
                                  .target = ctx->args.values[opt_target],
                                  .board = ctx->args.values[opt_board_option],
                                  .assembly = ctx->args.values[opt_assembly],
                                  .variant = "",
                                  .port = "",
                                  .bootsel_volume = "",
                                  .python = "",
                                  .jh = ""};
  if (tree && *options.board) {
    (void)jh_cli_require(ctx, HAL_ECONFIG, 3,
                         "[JH-HW-BOARD] device_tree.json selects the board "
                         "through its assemblies; use --assembly");
    return 0;
  }
  if (!tree && *options.assembly) {
    (void)jh_cli_require(ctx, HAL_ECONFIG, 3,
                         "[JH-HW-ASSEMBLY] --assembly needs device_tree.json");
    return 0;
  }
  jb_json_tree_t *config = NULL, *assemblies = NULL;
  jb_json_tree_view_t view = {0}, items = {0};
  jb_vector_t choices = {0};
  jb_string_t answer = {0}, text = {0};
  jh_hardware_registry_t registry;
  jh_hardware_registry_init(&registry);
  if (ctx->args.present[opt_selection] &&
      !apply_choice(ctx, tree, ctx->args.values[opt_selection], &options))
    goto done;
  if (!*options.target && !*options.assembly) {
    selected_t current = {"", "", "", ""};
    if (!jh_cli_ok(ctx, jh_list_init(&choices)) ||
        !jh_cli_ok(ctx, jb_string_init(&text, jb_heap_allocator())))
      goto done;
    if (tree) {
      jh_hardware_t hardware = {0};
      const bool loaded =
          jh_hardware_registry_load(&registry, hal, JH_ESP_MAX_BYTES,
                                    &ctx->failure) == HAL_OK &&
          jh_hardware_load(&hardware, &registry, tree_path, &ctx->failure) ==
              HAL_OK &&
          jh_hardware_list(&hardware, &text, &ctx->failure) == HAL_OK;
      jh_hardware_destroy(&hardware);
      if (!loaded)
        goto done;
      items = jh_cli_parse_result(ctx, &text, &assemblies);
      load_current_assembly(ctx, project, items, &current);
      for (size_t i = 0;
           i < jh_json_count(items) && ctx->failure.status == HAL_OK; ++i) {
        const jb_json_tree_view_t item = jh_json_item(items, i);
        (void)jh_cli_ok(
            ctx, jh_list_push_parts(
                     &choices,
                     JH_PARTS(jh_span(field(ctx, item, "name")), jh_span(" - "),
                              jh_span(field(ctx, item, "target")), jh_span("/"),
                              jh_span(field(ctx, item, "board")))));
      }
    } else {
      jh_compile_options_t current_options = options;
      current_options.board = "";
      if (!jh_cli_ok(ctx, jh_compile_config(&current_options, false, &config,
                                            &ctx->failure)) ||
          !jh_cli_ok(ctx, jb_json_tree_root(config, &view)))
        goto done;
      current.target = field(ctx, view, "target");
      current.board = field(ctx, view, "board");
      current.source = field(ctx, jh_json_field(view, "_sources"), "target");
      (void)jh_cli_load_boards(ctx, "select-board", &registry.boards);
      if (ctx->failure.status == HAL_OK)
        target_choices(ctx, &registry.boards, &choices, false);
    }
    if (ctx->failure.status != HAL_OK)
      goto done;
    const bool interactive = ctx->args.present[opt_interactive];
    if (!interactive && ctx->json)
      print_menu_json(ctx, tree, &current, items, &registry.boards);
    else
      print_menu(ctx, &choices, &current, tree, interactive);
    if (!interactive ||
        !jh_cli_ok(ctx, jb_string_init(&answer, jb_heap_allocator())) ||
        !read_menu(ctx, tree, &choices, &answer) ||
        !apply_choice(ctx, tree, jb_string_data(&answer), &options))
      goto done;
    jb_json_tree_destroy(config);
    config = NULL;
  }
  options.manifest_only = true;
  if (jh_cli_ok(ctx,
                jh_compile_config(&options, false, &config, &ctx->failure)) &&
      jh_cli_ok(ctx, jb_json_tree_root(config, &view)))
    persist(ctx, &options, view, tree);
done:
  if (ctx->failure.exit_code == 2 && ctx->failure.status == HAL_ECONFIG)
    ctx->failure.exit_code = 3;
  jh_hardware_registry_destroy(&registry);
  jb_json_tree_destroy(config);
  jb_json_tree_destroy(assemblies);
  jb_string_destroy(&answer);
  jb_string_destroy(&text);
  jh_list_destroy(&choices);
  return 0;
}
