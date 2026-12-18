/* VS Code problem matcher for a project's device tree and bindings. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "jh_esp_internal.h"
#include "jh_hardware.h"
#include "jh_ide_state.h"
#include "jh_monitor.h"
#include "jh_process_support.h"
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#endif

#define MATCHER "jh-vscode check-hardware: "
#define TREE "device_tree.json"

typedef struct {
  jh_failure_t error;
  jb_string_t assemblies;
  size_t count;
} problem_t;

typedef struct {
  const char *root, *project, *tree;
  size_t limit;
} check_t;

static bool same_problem(const jh_failure_t *a, const jh_failure_t *b) {
  return jh_span_equal(jh_string_span(&a->source),
                       jh_string_span(&b->source)) &&
         jh_span_equal(jh_string_span(&a->pointer),
                       jh_string_span(&b->pointer)) &&
         jh_span_equal(jh_string_span(&a->code), jh_string_span(&b->code)) &&
         jh_span_equal(jh_string_span(&a->message),
                       jh_string_span(&b->message));
}

static bool report_problem(jh_cli_t *ctx, const check_t *check, problem_t *p) {
  jh_failure_t *f = &p->error;
  const char *source =
      jb_string_size(&f->source) ? jb_string_data(&f->source) : check->tree;
  jh_hardware_locate(f, check->limit);
  const size_t length = strlen(check->project);
  if (!strncmp(source, check->project, length) &&
      (source[length] == '/' || source[length] == '\\'))
    source += length + 1;
  jb_string_t path = {0};
  if (!jh_cli_ok(ctx, jb_string_init(&path, jb_heap_allocator())) ||
      !jh_cli_ok(ctx, jh_append_posix(&path, jh_span(source)))) {
    jb_string_destroy(&path);
    return false;
  }
  const bool earlier = jb_string_size(&f->related) != 0;
  bool ok =
      fprintf(stdout, "%s:%zu:%zu: error: [%s] %s%s%s%s%s%s%s\n",
              jb_string_data(&path), f->line, f->column,
              jb_string_size(&f->code) ? jb_string_data(&f->code) : "JH-HW",
              jb_string_size(&f->detail) ? jb_string_data(&f->detail)
                                         : jb_string_data(&f->message),
              earlier ? " (earlier: " : "",
              earlier ? jb_string_data(&f->related) : "", earlier ? ")" : "",
              p->count > 1 ? " (assemblies "
              : p->count   ? " (assembly "
                           : "",
              p->count ? jb_string_data(&p->assemblies) : "",
              p->count ? ")" : "") >= 0;
  jb_string_destroy(&path);
  return jh_cli_require(ctx, ok ? HAL_OK : HAL_EIO, 3, "cannot write stdout");
}

static size_t check_assemblies(jh_cli_t *ctx, const check_t *check,
                               const jh_hardware_registry_t *registry,
                               const jb_vector_t *names) {
  const size_t total = jb_vector_size(names);
  if (!total)
    return 0;
  problem_t *problems = calloc(total, sizeof(*problems));
  if (!jh_cli_ok(ctx, problems ? HAL_OK : HAL_ENOMEM))
    return 0;
  size_t count = 0;
  for (size_t i = 0; i < total && ctx->failure.status == HAL_OK; ++i) {
    const char *name = jb_string_data(jh_list_at(names, i));
    jh_failure_t *f = &problems[count].error;
    jh_failure_init(f);
    jh_hardware_t hw = {0};
    if (jh_hardware_load(&hw, registry, check->tree, f) == HAL_OK)
      (void)jh_hardware_resolve(&hw, NULL, name, f);
    jh_hardware_destroy(&hw);
    if (f->status == HAL_OK) {
      jh_failure_destroy(f);
      continue;
    }
    size_t index = 0;
    while (index < count && !same_problem(f, &problems[index].error))
      ++index;
    problem_t *p = &problems[index];
    if (index == count) {
      ++count;
      (void)jh_cli_ok(ctx, jb_string_init(&p->assemblies, jb_heap_allocator()));
    } else {
      jh_failure_destroy(f);
      (void)jh_cli_ok(ctx, jh_append(&p->assemblies, ", "));
    }
    ++p->count;
    (void)jh_cli_ok(ctx, jh_append(&p->assemblies, name));
  }
  for (size_t i = 0; i < count; ++i) {
    if (ctx->failure.status == HAL_OK)
      (void)report_problem(ctx, check, &problems[i]);
    jh_failure_destroy(&problems[i].error);
    jb_string_destroy(&problems[i].assemblies);
  }
  free(problems);
  return count;
}

static size_t problems(jh_cli_t *ctx, const check_t *check) {
  problem_t p = {0};
  jh_failure_t *f = &p.error;
  jh_failure_init(f);
  jh_hardware_registry_t registry;
  jh_hardware_registry_init(&registry);
  jh_hardware_t hw = {0};
  jb_vector_t names = {0};
  (void)jh_cli_ok(ctx, jh_list_init(&names));
  if (!esp_is_file(check->tree)) {
    (void)jh_fail_pointer(f, "JH-HW-SCHEMA", jh_span(check->tree), jh_span(""),
                          JH_PARTS(jh_span(TREE " does not exist")));
  } else if (jh_hardware_registry_load(&registry, check->root, check->limit,
                                       f) == HAL_OK &&
             jh_hardware_load(&hw, &registry, check->tree, f) == HAL_OK) {
    (void)jh_hardware_assembly_names(&hw, &names, f);
  }
  jh_hardware_destroy(&hw);
  size_t count = 1;
  if (f->status != HAL_OK)
    (void)report_problem(ctx, check, &p);
  else
    count = check_assemblies(ctx, check, &registry, &names);
  jh_list_destroy(&names);
  jh_hardware_registry_destroy(&registry);
  jh_failure_destroy(f);
  return count;
}

typedef struct {
  bool exists;
  uint64_t size, time, fraction;
} stamp_t;

static stamp_t stamp(const char *path) {
#ifdef _WIN32
  WIN32_FILE_ATTRIBUTE_DATA data = {0};
  wchar_t *wide = NULL;
  const bool found = jh_win_wide_path(path, &wide) == HAL_OK &&
                     GetFileAttributesExW(wide, GetFileExInfoStandard, &data);
  free(wide);
  if (found)
    return (stamp_t){true,
                     ((uint64_t)data.nFileSizeHigh << 32) | data.nFileSizeLow,
                     data.ftLastWriteTime.dwHighDateTime,
                     data.ftLastWriteTime.dwLowDateTime};
#else
  struct stat data;
  if (stat(path, &data) == 0)
    return (stamp_t){true, (uint64_t)data.st_size,
                     (uint64_t)data.st_mtim.tv_sec,
                     (uint64_t)data.st_mtim.tv_nsec};
#endif
  return (stamp_t){0};
}

typedef struct {
  jb_vector_t paths, stamps;
} watch_t;

static void remember(jh_cli_t *ctx, watch_t *watch, const char *path) {
  const stamp_t state = stamp(path);
  if (jh_cli_ok(ctx, jh_list_push(&watch->paths, jh_span(path))))
    (void)jh_cli_ok(ctx, jb_vector_append(&watch->stamps, &state, 1));
}

/* Observe the root before reading it and each binding before resolving any
 * assembly. A save during the check must immediately start another pass. */
static void snapshot(jh_cli_t *ctx, const check_t *check, watch_t *watch) {
  if (!jh_cli_ok(ctx, jh_list_init(&watch->paths)) ||
      !jh_cli_ok(ctx, jb_vector_init(&watch->stamps, sizeof(stamp_t),
                                     jb_heap_allocator())))
    return;
  remember(ctx, watch, check->tree);
  jh_json_location_t where;
  jh_json_location_init(&where);
  jh_failure_t error;
  jh_failure_init(&error);
  jb_json_tree_t *tree = NULL;
  jb_json_tree_view_t view;
  /* A missing or malformed root is still watched. The resolver will
   * report it through the normal matcher. */
  if (jh_json_read_value(&where, check->tree, check->limit, &tree, &error) ==
          HAL_OK &&
      jb_json_tree_root(tree, &view) == HAL_OK) {
    const jb_json_tree_view_t bindings = jh_json_field(view, "bindings");
    jb_string_t path = {0}, name = {0};
    (void)jh_cli_ok(ctx, jb_string_init(&path, jb_heap_allocator()));
    (void)jh_cli_ok(ctx, jb_string_init(&name, jb_heap_allocator()));
    const size_t count =
        jh_json_type(bindings) == JB_JSON_ARRAY ? jh_json_count(bindings) : 0;
    for (size_t i = 0; i < count && ctx->failure.status == HAL_OK; ++i) {
      jb_json_span_t item;
      if (jh_json_string(jh_json_item(bindings, i), &item) && item.length &&
          !memchr(item.data, '\0', item.length) &&
          jh_cli_ok(ctx, jb_string_assign(&name, item.data, item.length)) &&
          jh_path_join(check->project, jb_string_data(&name), &path) == HAL_OK)
        remember(ctx, watch, jb_string_data(&path));
    }
    jb_string_destroy(&name);
    jb_string_destroy(&path);
  }
  jb_json_tree_destroy(tree);
  jh_failure_destroy(&error);
  jh_json_location_destroy(&where);
}

static bool changed(const watch_t *watch) {
  for (size_t i = 0; i < jb_vector_size(&watch->stamps); ++i) {
    const stamp_t *old = jb_vector_const_at(&watch->stamps, i);
    const stamp_t now = stamp(jb_string_data(jh_list_at(&watch->paths, i)));
    if (now.exists != old->exists || now.size != old->size ||
        now.time != old->time || now.fraction != old->fraction)
      return true;
  }
  return false;
}

static size_t report(jh_cli_t *ctx, const check_t *check) {
  if (!jh_cli_require(ctx,
                      fprintf(stdout, MATCHER "checking %s\n", check->tree) >=
                                  0 &&
                              fflush(stdout) == 0
                          ? HAL_OK
                          : HAL_EIO,
                      3, "cannot write stdout"))
    return 0;
  size_t count = problems(ctx, check);
  if (count == 0)
    (void)jh_cli_stdout(ctx, jh_span(MATCHER "no problems\n"));
  else
    (void)jh_cli_require(ctx,
                         fprintf(stdout, MATCHER "%zu problem%s\n", count,
                                 count == 1 ? "" : "s") >= 0 &&
                                 fflush(stdout) == 0
                             ? HAL_OK
                             : HAL_EIO,
                         3, "cannot write stdout");
  return count;
}

int jh_cli_ide_check_hardware(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_root, "check-hardware requires --root") ||
      !jh_cli_value(ctx, opt_project,
                    "check-hardware requires --project <path>"))
    return 0;
  const char *project = jh_ide_project_directory(ctx);
  if (!project)
    return 0;
  const check_t check = {jh_cli_checkout(ctx), project,
                         jh_cli_path(ctx, TREE, project, false),
                         jh_cli_limit(ctx)};
  if (ctx->failure.status != HAL_OK)
    return 0;
  if (!ctx->args.present[opt_watch])
    return report(ctx, &check) ? 3 : 0;
  if (!jh_cli_install_cancellation(ctx))
    return 0;
  while (!jh_cli_canceled(NULL) && ctx->failure.status == HAL_OK) {
    watch_t watch = {0};
    snapshot(ctx, &check, &watch);
    if (ctx->failure.status == HAL_OK)
      (void)report(ctx, &check);
    while (ctx->failure.status == HAL_OK && !jh_cli_canceled(NULL) &&
           !changed(&watch))
      jh_monitor_pause(NULL, 500);
    jh_list_destroy(&watch.paths);
    jb_vector_destroy(&watch.stamps);
  }
  return 1;
}
