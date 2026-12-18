/* Configure the pinned compiler cache for the Bash gate and the native
 * example runner. Do not copy any inherited CCACHE_* settings into a build. */
#include "jh_esp_internal.h"
#include "jh_generated_output.h"
#include "jh_host_tools.h"
#include <jb/filesystem.h>
#include <string.h>

static const char *cache_tool(jh_cli_t *ctx, const char *root) {
#ifdef JH_WITH_INSTALLER
  return jh_component_ccache(ctx, root);
#else
  /* The legacy component layout is selected only at configure time. */
  const char *cmake = jh_host_program(ctx, "cmake");
  const char *script =
      jh_cli_path(ctx, "scripts/jh_components.cmake", root, false);
  uint32_t code = 1;
  if (!jh_cli_require(ctx, cmake ? HAL_OK : HAL_ENOENT, 1, "cannot find cmake"))
    return NULL;
  const char *executable = jh_cli_executable(ctx, root);
  const char *tool = jh_cli_text(
      ctx, JH_PARTS(jh_span("JH_COMPONENT_EXECUTABLE="), jh_span(executable)));
  const char *owner = jh_cli_text(
      ctx, JH_PARTS(jh_span("JH_COMPONENT_EXECUTABLE_ROOT="), jh_span(root)));
  if (ctx->failure.status != HAL_OK)
    return NULL;
  const char *const args[] = {"-E",        "env",    "JH_WITH_INSTALLER=OFF",
                              tool,        owner,    cmake,
                              "-P",        script,   "--",
                              "tool-path", "ccache", NULL};
  const char *output = jh_host_output(ctx, cmake, root, args, 120000, &code);
  if (code) {
    (void)jh_cli_error(ctx, HAL_ECONFIG, 1,
                       JH_PARTS(jh_span("cannot locate the pinned ccache: "),
                                jh_span(output)));
    return NULL;
  }
  return jh_cli_text(ctx, JH_PARTS(esp_strip(jh_span(output))));
#endif
}

static const char *cache_directory(jh_esp_t *e, const jb_vector_t *values) {
  const char *path = esp_environment_get(values, "JH_COMPILER_CACHE_DIR");
  if (path && *path)
    return esp_resolve(e, esp_expand_user(e, path), e->options->base);
#ifdef _WIN32
  path = esp_environment_get(values, "LOCALAPPDATA");
  const char *fallback = "~/AppData/Local";
#else
  path = esp_environment_get(values, "XDG_CACHE_HOME");
  const char *fallback = "~/.cache";
#endif
  path = esp_expand_user(e, path && *path ? path : fallback);
  return esp_resolve(e, esp_join(e, path, "jaszczurhal/ccache"),
                     e->options->base);
}

/* .build may be a link, e.g. to another disk, as the Python helper allowed.
 * Follow only that link: the generated-path check below its target still
 * rejects links. */
static const char *build_directory(jh_cli_t *ctx, jh_esp_t *e,
                                   const char *root) {
  const char *build = esp_join(e, root, ".build");
  jb_fs_info_t info = {0};
  if (!esp_ok(e) || jb_fs_status(build, false, &info) != HAL_OK ||
      info.kind != JB_FS_LINK)
    return build;
  jb_string_t target = {0};
  hal_status_t status = jb_string_init(&target, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_resolved_path(build, &target);
  if (status == HAL_OK &&
      jb_fs_status(jb_string_data(&target), false, &info) == HAL_OK &&
      info.kind != JB_FS_LINK)
    build = ESP_TEXT(e, jh_string_span(&target));
  else
    (void)jh_cli_error(ctx, status == HAL_OK ? HAL_ENOENT : status, 3,
                       JH_PARTS(jh_span("cannot resolve the build directory: "),
                                jh_span(build)));
  jb_string_destroy(&target);
  return build;
}

static bool configuration(jh_cli_t *ctx, const char *base, const char *file,
                          const char *log) {
  jb_string_t text = {0};
  hal_status_t status = jb_string_init(&text, jb_heap_allocator());
  jh_put(&text, &status,
         "compiler_check = content\n"
         "direct_mode = false\n"
         "hash_dir = false\nbase_dir = ");
  for (const char *p = base; *p && status == HAL_OK; ++p) {
    if (*p == '$')
      jh_put(&text, &status, "$");
    if (status == HAL_OK)
      status = jb_string_append(&text, p, 1);
  }
  jh_put(&text, &status, "\nmax_size = 5G\nnamespace = jaszczurhal\n");
  bool changed = false;
  const bool ready =
      jh_cli_ok(ctx, status) &&
      jh_cli_ok(ctx, jh_write_generated(file, jh_string_span(&text), &changed,
                                        &ctx->failure)) &&
      jh_cli_ok(ctx,
                jh_write_generated(log, jh_span(""), &changed, &ctx->failure));
  jb_string_destroy(&text);
  return ready;
}

/* Assign a quoted value to a fixed environment name. Never evaluate text
 * from the checkout, the tool or the inherited PATH as a shell command. */
static void export_value(jb_string_t *script, hal_status_t *status,
                         const char *key, const char *value) {
  jh_put(script, status, "export ");
  jh_put(script, status, key);
  jh_put(script, status, "='");
  for (const char *p = value; *p && *status == HAL_OK; ++p)
    if (*p == '\'')
      jh_put(script, status, "'\\''");
    else
      *status = jb_string_append(script, p, 1);
  jh_put(script, status, "'\n");
}

static bool inherited_cache(const char *entry) {
#ifdef _WIN32
  return _strnicmp(entry, "CCACHE_", 7) == 0;
#else
  return strncmp(entry, "CCACHE_", 7) == 0;
#endif
}

bool jh_cache_environment(jh_cli_t *ctx, const char *root, const char *name,
                          jb_vector_t *values) {
  if (!jh_cli_require(ctx,
                      *name && !strpbrk(name, "/\\\r\n:") &&
                              !strpbrk(root, "\r\n")
                          ? HAL_OK
                          : HAL_EINVAL,
                      2, "invalid compiler cache label or root"))
    return false;
  const char *tool = cache_tool(ctx, root);
  if (!jh_cli_require(ctx, tool && *tool ? HAL_OK : HAL_ENOENT, 1,
                      "cannot find the pinned compiler cache"))
    return false;
  const jh_esp_options_t options = {.base = ctx->base};
  jh_esp_t env = {.options = &options, .failure = &ctx->failure};
  if (!esp_list_init(&env, &env.strings))
    return false;
  const char *cache = cache_directory(&env, values);
  const char *build = build_directory(ctx, &env, root);
  const char *logs = esp_join(&env, build, "compiler-cache");
  const char *config = esp_join(&env, logs, "ccache.conf");
  const char *log =
      esp_join(&env, logs, ESP_TEXT(&env, jh_span(name), jh_span(".log")));
  const char *relative_log = ESP_TEXT(&env, jh_span("compiler-cache/"),
                                      jh_span(name), jh_span(".log"));
  if (!esp_ok(&env) ||
      !jh_cli_ok(ctx,
                 jh_generated_destination(build, "compiler-cache/ccache.conf",
                                          &ctx->failure)) ||
      !jh_cli_ok(
          ctx, jh_generated_destination(build, relative_log, &ctx->failure)) ||
      !configuration(ctx, esp_posix(&env, root), config, log))
    goto done;
  fprintf(stderr, "compiler cache: %s (statistics: %s)\n", cache, log);
  const char *path = esp_environment_get(values, "PATH");
#ifdef _WIN32
  const char *separator = ";";
#else
  const char *separator = ":";
#endif
  const char *search = ESP_TEXT(&env, jh_span(esp_parent(&env, tool)),
                                jh_span(separator), jh_span(path ? path : ""));
  const struct {
    const char *key, *value;
  } settings[] = {{"PATH", search},
                  {"CCACHE_CONFIGPATH", config},
                  {"CCACHE_DIR", cache},
                  {"CCACHE_STATSLOG", log},
                  {"IDF_CCACHE_ENABLE", "0"},
                  {"CMAKE_C_COMPILER_LAUNCHER", tool},
                  {"CMAKE_CXX_COMPILER_LAUNCHER", tool}};
  const bool emit = !strcmp(ctx->command->name, "compiler-cache");
  jb_string_t script = {0};
  hal_status_t status = jb_string_init(&script, jb_heap_allocator());
  if (emit && ctx->json) {
    jh_result_begin(
        ctx, 8192 + strlen(search) + 32 * (strlen(config) + strlen(tool)), 32);
    jh_result_text(ctx, "command", "compiler-cache");
    jh_result_text(ctx, "status", "HAL_OK");
    jh_result_array(ctx, "unset");
  }
  for (size_t i = jb_vector_size(values); i && esp_ok(&env); --i) {
    jb_string_t *entry = jb_vector_at(values, i - 1);
    const char *raw = jb_string_data(entry);
    if (!inherited_cache(raw))
      continue;
    if (emit) {
      const size_t length = strcspn(raw, "=");
      if (ctx->json)
        jh_result_item(ctx, (jb_json_span_t){raw, length});
      else {
        /* Only Bash identifiers can be unset. A malformed inherited key
         * must not introduce arithmetic subscripts into unset. */
        const char *identifier =
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_";
        if (!jh_cli_require(
                ctx, strspn(raw, identifier) == length ? HAL_OK : HAL_EINVAL, 2,
                "invalid inherited compiler cache variable"))
          break;
        jh_put(&script, &status, "unset -- ");
        jh_put_span(&script, &status, (jb_json_span_t){raw, length});
        jh_put(&script, &status, "\n");
      }
    }
    jb_string_destroy(entry);
    (void)esp_storage(&env, jb_vector_erase(values, i - 1, 1));
  }
  if (emit && ctx->json) {
    jh_result_array_end(ctx);
    jh_result_object(ctx, "environment");
  }
  for (size_t i = 0; i < COUNTOF(settings) && esp_ok(&env); ++i) {
    const char *key = settings[i].key;
    const char *value = settings[i].value;
    (void)esp_environment_set(&env, values, key, value);
    if (emit && ctx->json)
      jh_result_text(ctx, key, value);
    else if (emit)
      export_value(&script, &status, key, value);
  }
  if (emit && ctx->json) {
    jh_result_object_end(ctx);
    (void)jh_result_finish(ctx);
  } else if (emit && jh_cli_ok(ctx, status))
    (void)jh_cli_stdout(ctx, jh_string_span(&script));
  jb_string_destroy(&script);
done:
  jh_list_destroy(&env.strings);
  return ctx->failure.status == HAL_OK;
}

int jh_cli_compiler_cache(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_root, "compiler-cache requires --root") ||
      !jh_cli_value(ctx, opt_name, "compiler-cache requires --name"))
    return 0;
  const jh_esp_options_t options = {.base = ctx->base};
  jh_esp_t env = {.options = &options, .failure = &ctx->failure};
  jb_vector_t values = {0};
  if (esp_list_init(&env, &env.strings) &&
      esp_environment_capture(&env, &values))
    (void)jh_cache_environment(ctx, jh_cli_checkout(ctx),
                               ctx->args.values[opt_name], &values);
  jh_list_destroy(&values);
  jh_list_destroy(&env.strings);
  return 0;
}
