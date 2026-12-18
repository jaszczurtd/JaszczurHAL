/* Generate the checked-in VS Code documents from the tooling contracts,
 * board registry and project manifests. Local settings never participate. */
#include "jh_ide_vscode.h"
#include "jh_json_check.h"
#include <string.h>

typedef struct {
  jb_string_t tasks, settings, launch, extensions, keys;
} templates_t;

typedef struct {
  const char *directory;
  jb_string_t documents[3]; /* tasks, settings, launch, in IDE render order */
} example_t;

static void task_arguments(esp_json_t *json, jb_json_tree_view_t args,
                           bool library, bool windows) {
  static const char *const powershell[] = {"-NoProfile",
                                           "-ExecutionPolicy",
                                           "Bypass",
                                           "-File",
                                           JH_VSCODE_FOLDER "/scripts/jh.ps1",
                                           "-ManagedEnvironment"};
  static const char *const command[] = {"ide", "library", "--root",
                                        JH_VSCODE_FOLDER, "--action"};
  esp_json_array(json, "args");
  if (windows)
    for (size_t i = 0; i < COUNTOF(powershell); ++i)
      esp_json_string(json, NULL, jh_span(powershell[i]));
  if (library)
    for (size_t i = 0; i < COUNTOF(command); ++i)
      esp_json_string(json, NULL, jh_span(command[i]));
  for (size_t i = 0; i < jh_json_count(args); ++i) {
    esp_json_tree(json, NULL, jh_json_item(args, i));
    if (!library && i == 0) {
      esp_json_string(json, NULL, jh_span("--project"));
      esp_json_string(json, NULL, jh_span(JH_VSCODE_FOLDER));
    }
  }
  esp_json_array_end(json);
}

static void task_document(jh_vscode_t *ide, esp_json_t *json,
                          jb_json_tree_view_t source, bool library) {
  esp_json_string(json, "version", jh_span("2.0.0"));
  esp_json_array(json, "inputs");
  jh_ide_picker(ide, json, library);
  if (library)
    esp_json_tree(json, NULL, jh_json_field(source, "configDirInput"));
  esp_json_array_end(json);
  esp_json_array(json, "tasks");
  const jb_json_tree_view_t tasks = jh_json_field(source, "tasks");
  if (!jh_json_count(tasks))
    (void)ESP_FAIL(&ide->env, jh_span("missing task definitions"));
  for (size_t i = 0; i < jh_json_count(tasks); ++i) {
    const jb_json_tree_view_t task = jh_json_item(tasks, i);
    const jb_json_tree_view_t args = jh_json_field(task, "args");
    if (jh_json_type(args) != JB_JSON_ARRAY || !jh_json_count(args)) {
      (void)ESP_FAIL(&ide->env, jh_span("missing task action"));
      break;
    }
    esp_json_object(json, NULL);
    esp_json_tree(json, "label", jh_json_field(task, "label"));
    esp_json_tree(json, "detail", jh_json_field(task, "detail"));
    esp_json_string(json, "type", jh_span(library ? "process" : "shell"));
    esp_json_string(
        json, "command",
        jh_span(library ? JH_VSCODE_FOLDER "/scripts/jh" : JH_VSCODE_COMMAND));
    esp_json_object(json, "windows");
    esp_json_string(
        json, "command",
        jh_span(library ? "powershell.exe" : JH_VSCODE_COMMAND_WIN));
    if (library)
      task_arguments(json, args, true, true);
    esp_json_object_end(json);
    task_arguments(json, args, library, false);
    if (library)
      esp_json_tree(json, "presentation",
                    jh_json_field(source, "presentation"));
    for (size_t j = 0; j < jh_json_count(task); ++j) {
      const jb_json_tree_view_t member = jh_json_item(task, j);
      const jb_json_span_t name = jh_json_key(member);
      if (!jh_span_equal(name, jh_span("label")) &&
          !jh_span_equal(name, jh_span("detail")) &&
          !jh_span_equal(name, jh_span("args")))
        jh_ide_member(json, member);
    }
    esp_json_object_end(json);
  }
  if (library)
    esp_json_tree(json, NULL, jh_json_field(source, "installHooks"));
  esp_json_array_end(json);
}

static void finish(jh_esp_t *e, esp_json_t *json, bool ascii,
                   jb_string_t *output) {
  esp_json_end(json);
  jb_json_tree_view_t value = {0};
  jb_json_tree_t *tree = NULL;
  if (esp_storage(e, json->status))
    tree = esp_parse_text(e, jh_string_span(&json->text), &value);
  if (tree)
    (void)jh_ide_format_json(e, value, 4, ascii, output);
  jb_json_tree_destroy(tree);
  jb_string_destroy(&json->text);
}

static bool recommendations(jh_esp_t *e, jb_json_tree_view_t source,
                            jb_string_t *extensions, jb_string_t *keys) {
  const char *path =
      esp_join(e, e->repo_root, "config/tooling/vscode_extensions.json");
  jb_json_tree_view_t view = {0};
  jb_json_tree_t *tree = esp_load_json(e, path, true, &view);
  if (tree) {
    esp_json_t json = {0};
    if (esp_json_begin(e, &json))
      esp_json_tree(&json, "recommendations",
                    jh_json_field(view, "recommendations"));
    finish(e, &json, false, extensions);
    (void)jh_ide_format(e, jh_json_field(source, "keybindings"), 4, keys);
    jb_json_tree_destroy(tree);
  }
  return esp_ok(e);
}

bool jh_ide_recommendations(jh_esp_t *env, jb_string_t *extensions,
                            jb_string_t *keys) {
  const char *path =
      esp_join(env, env->repo_root, "config/tooling/vscode_project.json");
  jb_json_tree_view_t source = {0};
  jb_json_tree_t *tree = esp_load_json(env, path, true, &source);
  if (tree)
    (void)recommendations(env, source, extensions, keys);
  jb_json_tree_destroy(tree);
  return esp_ok(env);
}

static void templates(jh_cli_t *ctx, const char *root, bool library,
                      const jh_hardware_registry_t *registry,
                      templates_t *out) {
  const jh_esp_options_t options = {.base = ctx->base};
  jh_vscode_t ide = {
      .env = {.options = &options, .failure = &ctx->failure, .repo_root = root},
      .hal_relative = "../../JaszczurHAL",
      .target = "rp2040",
      .board = "pico",
      .assembly = "",
      .generated_build = JH_VSCODE_FOLDER "/.build",
      .registry = registry};
  jh_esp_t *e = &ide.env;
  jb_json_tree_t *contract = NULL, *manifest = NULL;
  if (!esp_list_init(e, &e->strings))
    goto done;
  const char *tooling = esp_join(e, root, "config/tooling");
  jb_json_tree_view_t source = {0};
  contract = esp_load_json(
      e,
      esp_join(e, tooling,
               library ? "vscode_workspace.json" : "vscode_project.json"),
      true, &source);
  if (!contract)
    goto done;
  esp_json_t json = {0};
  if (library) {
    const jh_board_descriptor_t *target =
        jh_board_registry_find(&registry->boards.targets, jh_span(ide.target));
    if (target)
      ide.board = jh_ide_field(e, target->root, "defaultBoard");
    (void)jh_ide_format_json(e, jh_json_field(source, "settings"), 4, true,
                             &out->settings);
    (void)jh_ide_format_json(e, jh_json_field(source, "extensions"), 4, true,
                             &out->extensions);
    (void)jh_ide_format_json(e, jh_json_field(source, "keybindings"), 4, true,
                             &out->keys);
  } else {
    manifest = esp_load_json(
        e, esp_join(e, root, "vscode/examples/jaszczurhal.project.json"), true,
        &ide.manifest);
    if (!manifest)
      goto done;
    if (esp_json_begin(e, &json))
      jh_ide_settings(&ide, &json, (jb_json_tree_view_t){0});
    finish(e, &json, false, &out->settings);
    (void)jh_ide_format(e, jh_json_field(source, "launch"), 4, &out->launch);
    (void)recommendations(e, source, &out->extensions, &out->keys);
  }
  if (esp_json_begin(e, &json))
    task_document(&ide, &json, source, library);
  finish(e, &json, library, &out->tasks);
done:
  jb_json_tree_destroy(manifest);
  jb_json_tree_destroy(contract);
  jh_list_destroy(&e->strings);
}

typedef struct {
  jh_cli_t *ctx;
  const char *root;
  const jh_hardware_registry_t *registry;
  bool check, library;
  size_t files, changed;
} batch_t;

/* Text comparisons accept an automatic Git conversion to CRLF. New example
 * files are always written with LF. */
static bool same_text(jh_cli_t *ctx, const char *path,
                      jb_json_span_t expected) {
  jb_file_data_t existing = {0};
  const hal_status_t status = jb_file_read(path, JH_ESP_MAX_BYTES, &existing);
  if (status == HAL_ENOENT ||
      !jh_cli_require(ctx, status, 2, "cannot read VS Code output"))
    return false;
  size_t from = 0, to = 0;
  while (from < existing.length && to < expected.length) {
    uint8_t byte = existing.data[from++];
    if (byte == '\r') {
      byte = '\n';
      if (from < existing.length && existing.data[from] == '\n')
        ++from;
    }
    if (byte != (uint8_t)expected.data[to])
      break;
    ++to;
  }
  const bool same = to == expected.length && from == existing.length;
  jb_file_release(&existing);
  return same;
}

static void publish(batch_t *batch, const char *directory, const char *file,
                    const jb_string_t *content) {
  jh_cli_t *ctx = batch->ctx;
  if (ctx->failure.status != HAL_OK)
    return;
  const char *relative = jh_cli_text(
      ctx, JH_PARTS(jh_span(directory), jh_span("/"), jh_span(file)));
  const char *path = jh_cli_path(ctx, relative, batch->root, false);
  bool changed = false;
  if (ctx->failure.status != HAL_OK ||
      (!batch->check &&
       !jh_cli_ok(ctx, jh_generated_destination(batch->root, relative,
                                                &ctx->failure))))
    return;
  if (batch->library || batch->check)
    changed = !same_text(ctx, path, jh_string_span(content));
  if (!batch->check && (!batch->library || changed) &&
      ctx->failure.status == HAL_OK)
    (void)jh_cli_ok(ctx, jh_write_generated(path, jh_string_span(content),
                                            &changed, &ctx->failure));
  ++batch->files;
  if (!changed)
    return;
  ++batch->changed;
  if (batch->check)
    fprintf(stderr, "out of date: %s\n", relative);
  else if (batch->library)
    printf("Wrote %s\n", path);
}

static void publish_common(batch_t *batch, const char *directory,
                           const templates_t *docs) {
  publish(batch, directory, "extensions.json", &docs->extensions);
  publish(batch, directory, "keybindings.reference.json", &docs->keys);
}

static void generate_examples(batch_t *batch, const templates_t *docs) {
  jh_cli_t *ctx = batch->ctx;
  const char *directory = jh_cli_path(ctx, "examples", batch->root, false);
  jb_vector_t names = {0}, projects = {0};
  if (!jh_example_directories(ctx, directory, &names) ||
      !jh_cli_ok(ctx, jb_vector_init(&projects, sizeof(example_t),
                                     jb_heap_allocator())) ||
      !jh_cli_ok(ctx, jb_vector_resize(&projects, jb_vector_size(&names))))
    goto done;
  for (size_t i = 0;
       i < jb_vector_size(&names) && ctx->failure.status == HAL_OK; ++i) {
    example_t *project = jb_vector_at(&projects, i);
    const jb_json_span_t name = jh_string_span(jh_list_at(&names, i));
    project->directory = jh_cli_text(
        ctx, JH_PARTS(jh_span("examples/"), name, jh_span("/.vscode")));
    const char *path = jh_cli_path(ctx, name.data, directory, false);
    const char *build = jh_cli_text(
        ctx,
        JH_PARTS(jh_span(JH_VSCODE_FOLDER "/../../.build/examples/"), name));
    if (ctx->failure.status == HAL_OK)
      jh_ide_example(ctx, batch->registry, path, build, project->documents);
  }
  for (size_t i = 0; i < jb_vector_size(&projects); ++i) {
    example_t *project = jb_vector_at(&projects, i);
    publish(batch, project->directory, "settings.json", &project->documents[1]);
    publish(batch, project->directory, "tasks.json", &project->documents[0]);
    publish(batch, project->directory, "launch.json", &project->documents[2]);
    publish_common(batch, project->directory, docs);
    for (size_t j = 0; j < COUNTOF(project->documents); ++j)
      jb_string_destroy(&project->documents[j]);
  }
done:
  jb_vector_destroy(&projects);
  jh_list_destroy(&names);
}

int jh_cli_generate_vscode(jh_cli_t *ctx) {
  const bool library = !strcmp(ctx->command->second, "workspace");
  const char *command = library ? "generate workspace" : "generate examples";
  const char *root = jh_cli_generator(ctx, command);
  if (!jh_cli_require(ctx, ctx->json ? HAL_EINVAL : HAL_OK, 2,
                      "VS Code generation does not support --json"))
    return 0;
  /* Load the registry once for the templates and every example. */
  jh_hardware_registry_t registry = {0};
  jh_hardware_registry_init(&registry);
  batch_t batch = {.ctx = ctx,
                   .root = root,
                   .registry = &registry,
                   .library = library,
                   .check = ctx->args.present[opt_check]};
  templates_t docs = {0};
  if (ctx->failure.status == HAL_OK &&
      jh_hardware_registry_load(&registry, root, JH_ESP_MAX_BYTES,
                                &ctx->failure) == HAL_OK)
    templates(ctx, root, library, &registry, &docs);
  const char *directory = library ? ".vscode" : "vscode/examples";
  publish(&batch, directory, "settings.json", &docs.settings);
  publish(&batch, directory, "tasks.json", &docs.tasks);
  if (!library)
    publish(&batch, directory, "launch.json", &docs.launch);
  publish_common(&batch, directory, &docs);
  /* The example renderer reads the reference templates. Never consume a
   * stale template in check mode. */
  if (!library && ctx->failure.status == HAL_OK &&
      !(batch.check && batch.changed))
    generate_examples(&batch, &docs);
  jb_string_destroy(&docs.tasks);
  jb_string_destroy(&docs.settings);
  jb_string_destroy(&docs.launch);
  jb_string_destroy(&docs.keys);
  jb_string_destroy(&docs.extensions);
  jh_hardware_registry_destroy(&registry);
  if (ctx->failure.status != HAL_OK) {
    if (!library && ctx->failure.exit_code != 130)
      ctx->failure.exit_code = 1;
    return 0;
  }
  if (batch.check && batch.changed) {
    fprintf(stderr, "Run: scripts/jh %s --root . --write\n", command);
    return library ? 6 : 1;
  }
  if (!library && !batch.check)
    printf("generated %zu VS Code files\n", batch.files);
  return 0;
}
