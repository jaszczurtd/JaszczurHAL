/* Enumerate the examples through the same device-tree and configuration
 * readers as jh compile. */
#include "jh_cli_internal.h"
#include "jh_example_runner.h"
#include "jh_hardware.h"
#include "jh_process_support.h"
#include "jh_project_build.h"
#include "jh_project_config.h"
#include <jb/file.h>
#include <jb/filesystem.h>
#include <string.h>

typedef struct {
  jh_cli_t *cli;
  const jh_hardware_registry_t *registry;
  const char *name, *header;
  const jh_project_config_t *declarations;
  jb_vector_t *builds;
} example_t;

typedef struct {
  const char *directory;
  jb_vector_t *names;
  jb_string_t path;
} example_list_t;

static hal_status_t collect_examples(void *context, const char *name,
                                     const jb_fs_info_t *info) {
  example_list_t *list = context;
  jb_fs_info_t target = *info;
  if (target.kind == JB_FS_LINK) {
    hal_status_t status = jh_path_join(list->directory, name, &list->path);
    if (status != HAL_OK)
      return status;
    status = jb_fs_status(jb_string_data(&list->path), true, &target);
    if (status != HAL_OK)
      return status == HAL_ENOMEM || status == HAL_EOVERFLOW ? status : HAL_OK;
  }
  return target.kind == JB_FS_DIRECTORY
             ? jh_list_push(list->names, jh_span(name))
             : HAL_OK;
}

bool jh_example_directories(jh_cli_t *ctx, const char *directory,
                            jb_vector_t *names) {
  example_list_t list = {.directory = directory, .names = names};
  if (jh_cli_ok(ctx, jb_string_init(&list.path, jb_heap_allocator())) &&
      jh_cli_ok(ctx, jh_list_init(names)) &&
      jh_cli_require(ctx, jb_fs_list(directory, collect_examples, &list), 1,
                     "cannot enumerate example directories"))
    jh_list_sort(names);
  jb_string_destroy(&list.path);
  return ctx->failure.status == HAL_OK;
}

static const char *example_text(jh_cli_t *ctx, jb_json_tree_view_t field) {
  jb_json_span_t text = {0};
  return jh_json_string(field, &text) ? jh_cli_text(ctx, JH_PARTS(text)) : "";
}

static jb_json_tree_view_t descriptor_selector(const jh_board_descriptor_t *d) {
  return jh_json_field(jh_json_field(d->root, "hal"), "targetSelector");
}

static void evaluate_axis(example_t *example, const char *target,
                          const char *assembly, const char *preinclude) {
  jh_cli_t *ctx = example->cli;
  const jh_board_descriptor_t *descriptor = jh_board_registry_find(
      &example->registry->boards.targets, jh_span(target));
  if (!jh_cli_require(
          ctx, target[0] == '\0' || descriptor != NULL ? HAL_OK : HAL_ECONFIG,
          2, "example names an unknown target"))
    return;
  const char *selector =
      descriptor != NULL ? example_text(ctx, descriptor_selector(descriptor))
                         : "";
  jb_vector_t required = {0}, extra = {0};
  (void)jh_cli_ok(ctx, jh_list_init(&required));
  (void)jh_cli_ok(ctx, jh_list_init(&extra));
  if (descriptor != NULL) {
    const jb_json_tree_view_t needed =
        jh_json_field(descriptor->root, "requiredFeatures");
    for (size_t i = 0;
         i < jh_json_count(needed) && ctx->failure.status == HAL_OK; ++i) {
      jb_json_span_t feature = {0};
      if (jh_json_string(jh_json_item(needed, i), &feature))
        (void)jh_cli_ok(ctx, jh_list_push(&required, feature));
    }
  }
  const jb_vector_t *variants = &example->declarations->variants;
  for (size_t i = 0;
       i <= jb_vector_size(variants) && ctx->failure.status == HAL_OK; ++i) {
    const jh_config_variant_t *entry =
        i == 0 ? NULL : jb_vector_const_at(variants, i - 1);
    const char *variant = entry == NULL ? "" : jb_string_data(&entry->id);
    const jh_project_build_options_t options = {
        example->header, preinclude, target, selector,
        variant,         &required,  &extra};
    jh_project_build_t result;
    jh_project_build_init(&result);
    const hal_status_t status =
        jh_project_build_evaluate(&options, &result, &ctx->failure);
    if (result.rejected) {
      jh_failure_destroy(&ctx->failure);
      jh_failure_init(&ctx->failure);
    } else if (jh_cli_ok(ctx, status)) {
      const example_build_t build = {
          example->name, target, assembly,
          jh_cli_text(ctx, JH_PARTS(jh_span(variant)))};
      if (ctx->failure.status == HAL_OK)
        (void)jh_cli_ok(ctx, jb_vector_append(example->builds, &build, 1));
    }
    jh_project_build_destroy(&result);
  }
  jh_list_destroy(&extra);
  jh_list_destroy(&required);
}

static void tree_axis(example_t *example, const char *path, const char *target,
                      const char *assembly) {
  jh_cli_t *ctx = example->cli;
  jh_hardware_t hardware = {0};
  jb_string_t text = {0};
  jb_temp_dir_t *scratch = NULL;
  if (jh_cli_ok(ctx, jb_string_init(&text, jb_heap_allocator())) &&
      jh_cli_ok(ctx, jh_hardware_load(&hardware, example->registry, path,
                                      &ctx->failure)) &&
      jh_cli_ok(ctx, jh_hardware_resolve(&hardware, target, assembly,
                                         &ctx->failure)) &&
      jh_cli_ok(ctx, jh_hardware_header(&hardware, &text, &ctx->failure)) &&
      jh_cli_ok(ctx, jh_process_scratch(&scratch, &ctx->failure))) {
    const char *header =
        jh_cli_path(ctx, "jh_hardware.h", jb_temp_dir_path(scratch), false);
    bool changed = false;
    if (ctx->failure.status == HAL_OK &&
        jh_cli_ok(ctx,
                  jb_file_write_atomic(header, jb_string_data(&text),
                                       jb_string_size(&text), false, &changed)))
      evaluate_axis(example, target, assembly, header);
  }
  if (scratch != NULL)
    (void)jh_cli_ok(ctx, jb_temp_dir_remove(&scratch));
  jb_string_destroy(&text);
  jh_hardware_destroy(&hardware);
}

static void tree_builds(example_t *example, const char *path) {
  jh_cli_t *ctx = example->cli;
  const jb_vector_t *directives = &example->declarations->directives;
  for (size_t i = 0; i < jb_vector_size(directives); ++i) {
    const jh_config_directive_t *d = jb_vector_const_at(directives, i);
    if (!d->undef && strcmp(jb_string_data(&d->file), example->header) == 0 &&
        strcmp(jb_string_data(&d->name), "JH_PROJECT_TARGETS") == 0) {
      (void)jh_fail_coded(
          &ctx->failure, HAL_ECONFIG, 2, "JH-HW-TARGETS",
          jh_span(example->header),
          JH_PARTS(jh_span("a device tree takes its targets from the "
                           "assemblies; remove JH_PROJECT_TARGETS")));
      ctx->failure.line = d->line;
      return;
    }
  }
  jh_hardware_t hardware = {0};
  jb_string_t list = {0};
  jb_json_tree_t *tree = NULL;
  jb_json_tree_view_t assemblies = {0};
  if (jh_cli_ok(ctx, jb_string_init(&list, jb_heap_allocator())) &&
      jh_cli_ok(ctx, jh_hardware_load(&hardware, example->registry, path,
                                      &ctx->failure)) &&
      jh_cli_ok(ctx, jh_hardware_list(&hardware, &list, &ctx->failure)) &&
      jh_cli_ok(ctx, jh_json_tree_from_text(jh_string_span(&list), &tree)) &&
      jh_cli_ok(ctx, jb_json_tree_root(tree, &assemblies))) {
    for (size_t i = 0;
         i < jh_json_count(assemblies) && ctx->failure.status == HAL_OK; ++i) {
      const jb_json_tree_view_t item = jh_json_item(assemblies, i);
      const char *target = example_text(ctx, jh_json_field(item, "target"));
      const char *name = example_text(ctx, jh_json_field(item, "name"));
      if (ctx->failure.status == HAL_OK)
        tree_axis(example, path, target, name);
    }
  }
  jb_json_tree_destroy(tree);
  jb_string_destroy(&list);
  jh_hardware_destroy(&hardware);
}

static void board_builds(example_t *example, jb_json_tree_view_t manifest) {
  jh_cli_t *ctx = example->cli;
  const jb_vector_t *targets = &example->registry->boards.targets;
  const jb_vector_t *selectors = &example->declarations->targets;
  jb_vector_t names = {0};
  (void)jh_cli_ok(ctx, jh_list_init(&names));
  for (size_t i = 0;
       i < jb_vector_size(selectors) && ctx->failure.status == HAL_OK; ++i) {
    const jb_json_span_t requested = jh_string_span(jh_list_at(selectors, i));
    for (size_t j = 0; j < jb_vector_size(targets); ++j) {
      const jh_board_descriptor_t *d = jb_vector_const_at(targets, j);
      jb_json_span_t selector = {0};
      if (jh_json_string(descriptor_selector(d), &selector) &&
          jh_span_equal(requested, selector)) {
        (void)jh_cli_ok(ctx, jh_list_push(&names, jh_string_span(&d->id)));
        break;
      }
    }
  }
  if (jb_vector_size(&names) == 0 && ctx->failure.status == HAL_OK) {
    jb_json_span_t target = {0};
    if (jh_json_string(jh_json_field(manifest, "target"), &target) &&
        target.length != 0)
      (void)jh_cli_ok(ctx, jh_list_push(&names, target));
    const jb_json_tree_view_t profiles =
        jh_json_field(manifest, "targetProfiles");
    for (size_t i = 0;
         i < jh_json_count(profiles) && ctx->failure.status == HAL_OK; ++i) {
      const jb_json_span_t name = jh_json_key(jh_json_item(profiles, i));
      if (name.length != 0 && !jh_list_contains(&names, name))
        (void)jh_cli_ok(ctx, jh_list_push(&names, name));
    }
    if (jb_vector_size(&names) == 0)
      (void)jh_cli_ok(ctx, jh_list_push(&names, jh_span("")));
    jh_list_sort(&names);
  }
  for (size_t i = 0;
       i < jb_vector_size(&names) && ctx->failure.status == HAL_OK; ++i) {
    const char *target =
        jh_cli_text(ctx, JH_PARTS(jh_string_span(jh_list_at(&names, i))));
    evaluate_axis(example, target, "", "");
  }
  jh_list_destroy(&names);
}

void jh_project_matrix(jh_cli_t *ctx, const jh_hardware_registry_t *registry,
                       const char *name, const char *project,
                       bool require_manifest, jb_vector_t *builds) {
  const char *header = jh_cli_path(ctx, "hal_project_config.h", project, true);
  const char *path = jh_cli_path(ctx, "device_tree.json", project, false);
  const char *manifest_path =
      jh_cli_path(ctx, ".vscode/jaszczurhal.project.json", project, false);
  jh_project_config_t declarations = {0};
  jh_project_config_init(&declarations);
  jb_json_tree_t *manifest = NULL;
  jb_json_tree_view_t model = {0};
  jb_json_type_t kind = {0};
  jb_vector_t empty = {0};
  jb_fs_info_t info = {0};
  const hal_status_t tree_status = jb_fs_status(path, true, &info);
  const bool device_tree = tree_status == HAL_OK && info.kind == JB_FS_REGULAR;
  const bool read_manifest = require_manifest || !device_tree;
  if (jh_cli_ok(ctx, jh_list_init(&empty)) &&
      (tree_status == HAL_ENOENT || jh_cli_ok(ctx, tree_status)) &&
      (!read_manifest ||
       (jh_cli_ok(ctx, jh_json_read_value(&ctx->location, manifest_path,
                                          jh_cli_limit(ctx), &manifest,
                                          &ctx->failure)) &&
        jh_cli_ok(ctx, jb_json_tree_root(manifest, &model)) &&
        jh_cli_ok(ctx, jb_json_tree_type(model, &kind)) &&
        jh_cli_require(ctx, kind == JB_JSON_OBJECT ? HAL_OK : HAL_ETYPE, 2,
                       "project manifest must be an object"))) &&
      jh_cli_ok(ctx, jh_project_config_read(header, &empty, "", NULL,
                                            &declarations, &ctx->failure))) {
    example_t example = {ctx, registry, name, header, &declarations, builds};
    if (device_tree)
      tree_builds(&example, path);
    else
      board_builds(&example, model);
  }
  /* The manifest names the source of this project's failures only. */
  if (ctx->failure.status == HAL_OK)
    jb_string_clear(&ctx->location.source);
  jh_list_destroy(&empty);
  jb_json_tree_destroy(manifest);
  jh_project_config_destroy(&declarations);
}

static void format_builds(jh_cli_t *ctx, jb_string_t *text, const char *name,
                          const jb_vector_t *builds, size_t start) {
  hal_status_t status = HAL_OK;
  jh_put(text, &status, name);
  jh_put(text, &status, ": ");
  for (size_t i = start; i < jb_vector_size(builds); ++i) {
    const example_build_t *build = jb_vector_const_at(builds, i);
    const example_build_t *previous =
        i == start ? NULL : jb_vector_const_at(builds, i - 1);
    if (previous != NULL && strcmp(previous->target, build->target) == 0 &&
        strcmp(previous->assembly, build->assembly) == 0) {
      jh_put(text, &status, ", ");
    } else {
      if (previous != NULL)
        jh_put(text, &status, "); ");
      jh_put(text, &status, build->target);
      if (build->assembly[0] != '\0') {
        jh_put(text, &status, "/");
        jh_put(text, &status, build->assembly);
      }
      jh_put(text, &status, " (");
    }
    jh_put(text, &status, build->variant[0] == '\0' ? "base" : build->variant);
  }
  jh_put(text, &status, jb_vector_size(builds) > start ? ")\n" : "\n");
  (void)jh_cli_ok(ctx, status);
}

static void result_builds(jh_cli_t *ctx, const char *command,
                          const jb_vector_t *builds) {
  size_t bytes = 128;
  for (size_t i = 0; i < jb_vector_size(builds); ++i) {
    const example_build_t *build = jb_vector_const_at(builds, i);
    bytes += 128 + 6 * (strlen(build->example) + strlen(build->target) +
                        strlen(build->assembly) + strlen(build->variant));
  }
  jh_result_begin(ctx, bytes, 8);
  jh_result_text(ctx, "command", command);
  jh_result_text(ctx, "status", "HAL_OK");
  jh_result_array(ctx, "builds");
  for (size_t i = 0; i < jb_vector_size(builds); ++i) {
    const example_build_t *build = jb_vector_const_at(builds, i);
    jh_result_object(ctx, NULL);
    if (build->example[0] != '\0')
      jh_result_text(ctx, "example", build->example);
    jh_result_text(ctx, "target", build->target);
    if (build->assembly[0] != '\0')
      jh_result_text(ctx, "assembly", build->assembly);
    else
      jh_result_null(ctx, "assembly");
    if (build->variant[0] != '\0')
      jh_result_text(ctx, "variant", build->variant);
    else
      jh_result_null(ctx, "variant");
    jh_result_object_end(ctx);
  }
  jh_result_array_end(ctx);
  (void)jh_result_finish(ctx);
}

int jh_cli_project_matrix(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_root, "config matrix requires --root") ||
      !jh_cli_value(ctx, opt_project, "config matrix requires --project") ||
      !jh_cli_require(ctx, ctx->json ? HAL_OK : HAL_EINVAL, 2,
                      "config matrix requires --json"))
    return 0;
  jh_hardware_registry_t registry = {0};
  jh_hardware_registry_init(&registry);
  const char *root = jh_cli_checkout(ctx);
  const char *project =
      jh_cli_path(ctx, ctx->args.values[opt_project], ctx->base, true);
  jb_vector_t builds = {0};
  if (jh_cli_ok(ctx, jb_vector_init(&builds, sizeof(example_build_t),
                                    jb_heap_allocator())) &&
      jh_cli_ok(ctx, jh_hardware_registry_load(
                         &registry, root, jh_cli_limit(ctx), &ctx->failure))) {
    jh_project_matrix(ctx, &registry, "", project, false, &builds);
    if (ctx->failure.status == HAL_OK)
      result_builds(ctx, "config.matrix", &builds);
  }
  jb_vector_destroy(&builds);
  jh_hardware_registry_destroy(&registry);
  return 0;
}

int jh_cli_examples(jh_cli_t *ctx) {
  const bool building = strcmp(ctx->command->name, "example.build") == 0;
  if (!jh_cli_value(ctx, opt_root, "example requires --root") ||
      (building &&
       (!jh_cli_value(ctx, opt_target, "example build requires --target") ||
        !jh_cli_install_cancellation(ctx))) ||
      (ctx->args.present[opt_python] &&
       !jh_cli_value(ctx, opt_python,
                     "example build --python requires a path")))
    return 0;
  if (ctx->args.present[opt_input_root] &&
      !jh_cli_value(ctx, opt_input_root,
                    "example list --input-root requires a path"))
    return 0;
  if (!jh_cli_require(ctx,
                      jb_vector_size(&ctx->args.lists[opt_input_root]) <= 1
                          ? HAL_OK
                          : HAL_EINVAL,
                      2, "example list takes one --input-root") ||
      (ctx->args.present[opt_example] &&
       !jh_cli_value(ctx, opt_example,
                     "example list --example requires a name")))
    return 0;
  jh_hardware_registry_t registry = {0};
  jh_hardware_registry_init(&registry);
  const char *root = jh_cli_checkout(ctx);
  const char *examples =
      ctx->args.present[opt_input_root]
          ? jh_cli_path(ctx, ctx->args.values[opt_input_root], ctx->base, false)
          : jh_cli_path(ctx, "examples", root, false);
  jb_string_t text = {0};
  jb_vector_t names = {0}, builds = {0}, selection = {0};
  const jb_vector_t *requested = &ctx->args.lists[opt_example];
  if (jh_cli_ok(ctx, jb_string_init(&text, jb_heap_allocator())) &&
      jh_example_directories(ctx, examples, &names) &&
      jh_cli_ok(ctx, jh_list_init(&selection)) &&
      jh_cli_ok(ctx, jb_vector_init(&builds, sizeof(example_build_t),
                                    jb_heap_allocator())) &&
      jh_cli_ok(ctx, jh_hardware_registry_load(
                         &registry, root, jh_cli_limit(ctx), &ctx->failure))) {
    if (building &&
        jh_board_registry_find(&registry.boards.targets,
                               jh_span(ctx->args.values[opt_target])) == NULL)
      (void)jh_cli_require(ctx, HAL_EINVAL, 2, "unknown example build target");
    for (size_t i = 0;
         i < jb_vector_size(requested) && ctx->failure.status == HAL_OK; ++i) {
      const jb_json_span_t name = jh_string_span(jh_list_at(requested, i));
      if (!jh_list_contains(&names, name))
        (void)jh_cli_error(
            ctx, HAL_ENOENT, 3,
            JH_PARTS(jh_span("missing example directory: "), name));
      else if (!jh_list_contains(&selection, name))
        (void)jh_cli_ok(ctx, jh_list_push(&selection, name));
    }
    const jb_vector_t *selected =
        ctx->args.present[opt_example] ? &selection : &names;
    for (size_t i = 0;
         i < jb_vector_size(selected) && ctx->failure.status == HAL_OK; ++i) {
      const char *name = jb_string_data(jh_list_at(selected, i));
      const size_t start = jb_vector_size(&builds);
      jh_project_matrix(ctx, &registry, name,
                        jh_cli_path(ctx, name, examples, false), true, &builds);
      if (ctx->failure.status == HAL_OK) {
        if (building) {
          bool supported = false;
          const char *target = ctx->args.values[opt_target];
          for (size_t j = start; j < jb_vector_size(&builds) && !supported;
               ++j) {
            const example_build_t *entry = jb_vector_const_at(&builds, j);
            supported = strcmp(target, entry->target) == 0;
          }
          if (!supported)
            fprintf(ctx->json ? stderr : stdout,
                    "skip %s@%s (the example does not build for this target)\n",
                    name, target);
        } else if (!ctx->json) {
          format_builds(ctx, &text, name, &builds, start);
        }
      }
    }
  }
  if (ctx->failure.status == HAL_OK) {
    if (building)
      jh_example_build(ctx, root, examples, &builds);
    else if (ctx->json)
      result_builds(ctx, "example.list", &builds);
    else
      (void)jh_cli_stdout(ctx, jh_string_span(&text));
  }
  jb_vector_destroy(&builds);
  jh_list_destroy(&selection);
  jh_list_destroy(&names);
  jb_string_destroy(&text);
  jh_hardware_registry_destroy(&registry);
  return 0;
}
