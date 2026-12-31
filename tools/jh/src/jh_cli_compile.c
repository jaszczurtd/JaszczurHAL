/* jh compile: the model and plan of a VS Code firmware build, its configure
 * step and the build (jh_compile.h). C11. */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "jh_cli_ide_upload.h"
#include "jh_cli_internal.h"
#include "jh_compile.h"
#include "jh_esp_internal.h"
#include "jh_host_tools.h"
#include "jh_ide_state.h"
#include "jh_json_digest.h"
#include "jh_process_support.h"
#include "jh_python_repr.h"
#include <jb/filesystem.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

#define EDITOR_SETTINGS ".vscode/c_cpp_properties.json"
#define EDITOR_SETTINGS_SHA256 "intelliSenseSha256"

/* The path of this executable, or an empty string when the system cannot
 * name it. */
static const char *self_path(jh_cli_t *ctx) {
#ifdef _WIN32
  wchar_t wide[32768];
  const DWORD length = GetModuleFileNameW(NULL, wide, 32768);
  if (length == 0 || length >= 32768)
    return "";
  char text[4 * 32768];
  const int bytes =
      WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, (int)length,
                          text, (int)sizeof text, NULL, NULL);
  return bytes > 0 ? jh_cli_text(
                         ctx, JH_PARTS(((jb_json_span_t){text, (size_t)bytes})))
                   : "";
#elif defined(__linux__)
  char text[4096];
  const ssize_t length = readlink("/proc/self/exe", text, sizeof text);
  return length > 0 && (size_t)length < sizeof text
             ? jh_cli_text(ctx,
                           JH_PARTS(((jb_json_span_t){text, (size_t)length})))
             : "";
#else
  (void)ctx;
  return "";
#endif
}

/* Path equality of two resolved paths: case-insensitive on Windows. */
static bool same_path(const char *a, const char *b) {
#ifdef _WIN32
  return _stricmp(a, b) == 0;
#else
  return strcmp(a, b) == 0;
#endif
}

/* The jh the configure verifies: JH_EXECUTABLE when it names a file of this
 * checkout (JH_EXECUTABLE_ROOT empty or this checkout), else this program. */
const char *jh_cli_executable(jh_cli_t *ctx, const char *root) {
  const char *given = jh_host_env(ctx, "JH_EXECUTABLE");
  const char *given_root = jh_host_env(ctx, "JH_EXECUTABLE_ROOT");
  jb_fs_info_t info = {0};
  if (given[0] != '\0' && jb_fs_status(given, true, &info) == HAL_OK &&
      info.kind == JB_FS_REGULAR &&
      (given_root[0] == '\0' ||
       same_path(jh_cli_path(ctx, given_root, ctx->base, true),
                 jh_cli_path(ctx, root, ctx->base, true))))
    return given;
  return self_path(ctx);
}

static bool editor_settings(jh_cli_t *ctx, jb_json_span_t module,
                            jb_json_span_t database, bool cmake,
                            esp_json_t *json) {
  jh_esp_t writer = {.failure = &ctx->failure};
  if (esp_json_begin(&writer, json)) {
    esp_json_array(json, "configurations");
    esp_json_object(json, NULL);
    esp_json_string(json, "name", module);
    esp_json_string(json, "compileCommands", database);
    esp_json_string(json, "compilerPath", jh_span(""));
    esp_json_string(json, "cStandard", jh_span("c11"));
    esp_json_string(json, "cppStandard", jh_span("gnu++17"));
    if (cmake)
      esp_json_string(json, "intelliSenseMode", jh_span("gcc-arm"));
    esp_json_object_end(json);
    esp_json_array_end(json);
    esp_json_u64(json, "version", 4);
  }
  esp_json_end(json);
  return jh_cli_ok(ctx, json->status) &&
         jh_cli_ok(ctx, jh_append(&json->text, "\n"));
}

/* An automatic refresh replaces only what the last refresh has written, so
 * a single path that the user has changed stays. */
static bool may_replace_settings(jh_cli_t *ctx, const char *project,
                                 const char *path, jb_json_span_t next) {
  jb_file_data_t file = {0};
  const hal_status_t status = jb_file_read(path, JH_ESP_MAX_BYTES, &file);
  if (status != HAL_OK)
    return status == HAL_ENOENT;
  const jb_json_span_t current = {(const char *)file.data, file.length};
  char sha256[65];
  jh_sha256_data_hex(current.data, current.length, sha256);
  const bool same = jh_span_equal(current, next);
  jb_file_release(&file);
  return same || jh_ide_state_has(ctx, project, EDITOR_SETTINGS_SHA256, sha256);
}

/* The caller holds the lock of the project. */
static bool write_settings(jh_cli_t *ctx, const char *project, const char *path,
                           jb_json_span_t contents, bool automatic,
                           bool *changed) {
  if (automatic && !may_replace_settings(ctx, project, path, contents))
    return jh_cli_require(ctx, HAL_EPERM, 1,
                          "kept a " EDITOR_SETTINGS
                          " that the last refresh did not write");
  if (!jh_cli_ok(ctx,
                 jh_write_generated(path, contents, changed, &ctx->failure))) {
    ctx->failure.exit_code = 1;
    return false;
  }
  char sha256[65];
  jh_sha256_data_hex(contents.data, contents.length, sha256);
  const jh_ide_state_edit_t edit = {EDITOR_SETTINGS_SHA256, sha256};
  return jh_ide_state_save_locked(ctx, project, &edit, 1);
}

static void report_settings(jh_cli_t *ctx, jb_json_span_t database,
                            const char *path, bool automatic, bool changed) {
  if (!ctx->json) {
    (void)jh_cli_stdout(
        ctx, jh_cli_join(ctx, JH_PARTS(jh_span("Compile database: "), database,
                                       jh_span("\nWrote "), jh_span(path),
                                       jh_span("\n"))));
    return;
  }
  if (automatic)
    return;
  jh_result_begin(ctx, 6 * (database.length + strlen(path)) + 256, 8);
  jh_result_text(ctx, "command", "ide.refresh-intellisense");
  jh_result_text(ctx, "status", "HAL_OK");
  jh_result_string(ctx, "compileDatabase", database);
  jh_result_text(ctx, "output", path);
  jh_result_boolean(ctx, "changed", changed);
  (void)jh_result_finish(ctx);
}

/* The caller holds the lock of the project. */
static void publish_intellisense(jh_cli_t *ctx, jb_json_tree_view_t config,
                                 jb_json_tree_view_t plan, bool automatic) {
  jb_json_span_t database = {0}, module = {0}, directory = {0}, toolchain = {0};
  if (!jh_cli_require(
          ctx,
          jh_json_string(jh_json_field(plan, "compileDatabase"), &database) &&
                  jh_json_string(jh_json_field(config, "module"), &module) &&
                  jh_json_string(jh_json_field(config, "_projectDir"),
                                 &directory) &&
                  jh_json_string(jh_json_field(config, "toolchain"), &toolchain)
              ? HAL_OK
              : HAL_ECONFIG,
          1, "build did not publish an IntelliSense database"))
    return;
  const char *project = jh_cli_text(ctx, JH_PARTS(directory));
  const char *path = jh_cli_path(ctx, EDITOR_SETTINGS, project, false);
  esp_json_t json = {0};
  bool changed = false;
  if (ctx->failure.status == HAL_OK &&
      editor_settings(ctx, module, database,
                      jh_span_equal(toolchain, jh_span("cmake")), &json) &&
      write_settings(ctx, project, path, jh_string_span(&json.text), automatic,
                     &changed))
    report_settings(ctx, database, path, automatic, changed);
  jb_string_destroy(&json.text);
}

static void refresh_intellisense(jh_cli_t *ctx, const char *project,
                                 jb_json_tree_view_t config,
                                 jb_json_tree_view_t plan) {
  jh_process_directory_lock_t *lock = NULL;
  if (jh_ide_state_lock(ctx, project, &lock))
    publish_intellisense(ctx, config, plan, false);
  (void)jh_process_unlock_directory(&lock);
}

typedef struct {
  jb_json_span_t name;
  jb_json_tree_view_t value;
} config_member_t;

static int config_name_order(const void *left, const void *right) {
  const config_member_t *a = left, *b = right;
  return jh_span_compare(a->name, b->name);
}

static void print_config(jh_cli_t *ctx, jb_json_tree_view_t config) {
  const jb_json_tree_format_t format = {16 * 1024 * 1024, ctx->json ? 2 : 0,
                                        true, false};
  jb_string_t text = {0};
  size_t written = 0;
  if (!jh_cli_ok(ctx, jb_string_init(&text, jb_heap_allocator())))
    return;
  if (ctx->json) {
    if (jh_cli_ok(ctx, jb_json_tree_format(config, &format, jh_string_sink,
                                           &text, &written)) &&
        jh_cli_ok(ctx, jh_append(&text, "\n")))
      (void)jh_cli_stdout(ctx, jh_string_span(&text));
    jb_string_destroy(&text);
    return;
  }
  jb_vector_t members = {0};
  const size_t count = jh_json_count(config);
  if (jh_cli_ok(ctx, jb_vector_init(&members, sizeof(config_member_t),
                                    jb_heap_allocator())) &&
      jh_cli_ok(ctx, jb_vector_resize(&members, count))) {
    for (size_t i = 0; i < count; ++i) {
      config_member_t *member = jb_vector_at(&members, i);
      member->value = jh_json_item(config, i);
      (void)jb_json_tree_key(member->value, &member->name);
    }
    if (count > 1)
      qsort(jb_vector_data(&members), count, sizeof(config_member_t),
            config_name_order);
    const jb_json_tree_view_t sources = jh_json_field(config, "_sources");
    for (size_t i = 0; i < count && ctx->failure.status == HAL_OK; ++i) {
      const config_member_t *member = jb_vector_const_at(&members, i);
      if (member->name.length && member->name.data[0] == '_')
        continue;
      jb_string_clear(&text);
      hal_status_t status = HAL_OK;
      jh_put_span(&text, &status, member->name);
      jh_put(&text, &status, ": ");
      const jb_json_type_t type = jh_json_type(member->value);
      jb_json_span_t scalar = {0};
      if (status == HAL_OK && jh_json_string(member->value, &scalar))
        jh_put_span(&text, &status, scalar);
      else if (status == HAL_OK &&
               (type == JB_JSON_ARRAY || type == JB_JSON_OBJECT))
        status = jb_json_tree_format(member->value, &format, jh_string_sink,
                                     &text, &written);
      else if (status == HAL_OK)
        status = jh_python_repr_json_append(&text, member->value);
      jb_json_tree_view_t origin = {0};
      jb_json_span_t source = {0};
      if (jb_json_tree_find(sources, member->name, &origin) == HAL_OK &&
          jh_json_string(origin, &source) && source.length) {
        jh_put(&text, &status, "  (");
        jh_put_span(&text, &status, source);
        jh_put(&text, &status, ")");
      }
      jh_put(&text, &status, "\n");
      if (jh_cli_ok(ctx, status))
        (void)jh_cli_stdout(ctx, jh_string_span(&text));
    }
  }
  jb_vector_destroy(&members);
  jb_string_destroy(&text);
}

static void print_selection(jh_cli_t *ctx, jb_json_tree_view_t config,
                            bool refreshed) {
  jh_result_begin(ctx, jh_cli_list_bytes(&ctx->strings) + 1024, 8);
  jh_result_text(ctx, "command", ctx->command->name);
  jh_result_text(ctx, "status", "HAL_OK");
  if (!strcmp(ctx->command->name, "ide.select-board"))
    jh_result_boolean(ctx, "intelliSenseRefreshed", refreshed);
  const char *keys[] = {"target", "board", "assembly"};
  for (size_t i = 0; i < COUNTOF(keys); ++i) {
    const jb_json_tree_view_t value = jh_json_field(config, keys[i]);
    if (value.tree == NULL)
      jh_result_null(ctx, keys[i]);
    else
      jh_result_tree(ctx, keys[i], value);
  }
  (void)jh_result_finish(ctx);
}

bool jh_cli_run_build(jh_cli_t *ctx, const jh_compile_options_t *options,
                      jh_compile_t *compile) {
  if (jh_cli_ok(ctx, jh_compile_build(options, compile, &ctx->failure)))
    return true;
  const int code = ctx->failure.exit_code;
  if (strcmp(ctx->command->first, "ide") == 0 && code != 8 && code != 130 &&
      !(options->upload && (code == 4 || code == 6)) &&
      !(options->compile_db && code == 1)) {
    jb_json_tree_view_t plan = {0};
    jb_json_span_t toolchain = {0};
    (void)jb_json_tree_root(compile->plan, &plan);
    const bool esp =
        jh_json_string(jh_json_field(plan, "toolchain"), &toolchain) &&
        jh_span_equal(toolchain, jh_span("esp-idf"));
    /* VS Code reports ESP runner setup failures as build errors. */
    ctx->failure.exit_code = code == 2 && !esp ? 3 : 5;
  }
  return false;
}

#ifdef _WIN32
static const char *editor_python(jh_cli_t *ctx, const char *python) {
  /* The CMD launcher sets JH_COMPONENT_PYTHON for explicit and managed
   * interpreters. Try py -3 before falling back to python on PATH. */
  if (!*python && !*jh_host_env(ctx, "JH_COMPONENT_PYTHON")) {
    const char *found = jh_windows_py3(ctx, jh_host_program(ctx, "py"));
    if (found)
      return found;
  }
  return python;
}
#endif

static bool same_board(jh_cli_t *ctx, jb_json_tree_view_t selected,
                       jb_json_tree_view_t current) {
  const char *keys[] = {"target", "board", "assembly"};
  for (size_t i = 0; i < COUNTOF(keys); ++i) {
    jb_json_span_t a = {0}, b = {0};
    const bool present = jh_json_string(jh_json_field(selected, keys[i]), &a);
    if (present != jh_json_string(jh_json_field(current, keys[i]), &b) ||
        (present && !jh_span_equal(a, b)))
      return jh_cli_require(ctx, HAL_ECONFIG, 3,
                            "board selection changed during refresh");
  }
  return true;
}

/* A second picker can save a new board between the build and this write. */
static void publish_selection(jh_cli_t *ctx,
                              const jh_compile_options_t *options,
                              jb_json_tree_view_t selected,
                              const jh_compile_t *compile) {
  jh_process_directory_lock_t *lock = NULL;
  jb_json_tree_t *fresh = NULL;
  jb_json_tree_view_t current = {0}, built = {0}, plan = {0};
  if (jh_ide_state_lock(ctx, options->project, &lock) &&
      jh_cli_ok(ctx,
                jh_compile_config(options, false, &fresh, &ctx->failure)) &&
      jh_cli_ok(ctx, jb_json_tree_root(fresh, &current)) &&
      jh_cli_ok(ctx, jb_json_tree_root(compile->config, &built)) &&
      jh_cli_ok(ctx, jb_json_tree_root(compile->plan, &plan)) &&
      same_board(ctx, selected, current) && same_board(ctx, selected, built))
    publish_intellisense(ctx, built, plan, true);
  jb_json_tree_destroy(fresh);
  (void)jh_process_unlock_directory(&lock);
}

void jh_ide_refresh_selection(jh_cli_t *ctx,
                              const jh_compile_options_t *selection,
                              jb_json_tree_view_t config) {
  jh_compile_options_t options = *selection;
  options.target = options.board = options.assembly = "";
  options.manifest_only = false;
  options.compile_db = true;
  options.log = ctx->json ? stderr : stdout;
  options.canceled = jh_cli_canceled;
#ifdef _WIN32
  options.python = editor_python(ctx, "");
#endif
  options.jh = jh_cli_executable(ctx, options.root);
  jh_compile_t compile;
  jh_compile_init(&compile);
  if (ctx->failure.status == HAL_OK &&
      jh_cli_ok(ctx, jh_compile_plan(&options, &compile, &ctx->failure)) &&
      jh_cli_run_build(ctx, &options, &compile))
    publish_selection(ctx, &options, config, &compile);
  jh_compile_destroy(&compile);
  const bool refreshed = ctx->failure.status == HAL_OK;
  if (!refreshed) {
    if (ctx->failure.status == HAL_ENOMEM || ctx->failure.exit_code == 130)
      return;
    fprintf(stderr,
            "warning: board saved but IntelliSense was not refreshed: %s. "
            "Run Project: Refresh IntelliSense to retry; it "
            "replaces " EDITOR_SETTINGS ".\n",
            jb_string_size(&ctx->failure.message)
                ? jb_string_data(&ctx->failure.message)
                : hal_status_to_string(ctx->failure.status));
    jh_failure_destroy(&ctx->failure);
    jh_failure_init(&ctx->failure);
  }
  if (ctx->json)
    print_selection(ctx, config, refreshed);
}

int jh_cli_compile(jh_cli_t *ctx) {
  const jh_arguments_t *a = &ctx->args;
  const bool dry_run = a->present[opt_dry_run];
  const bool configure = a->present[opt_configure_only];
  const bool refresh =
      strcmp(ctx->command->name, "ide.refresh-intellisense") == 0;
  const bool compile_db = a->present[opt_compile_db] || refresh;
  const bool neutral_identity = a->present[opt_neutral_identity];
  const bool debug = a->present[opt_debug] ||
                     strcmp(ctx->command->name, "ide.build-debug") == 0;
  const bool uf2_copy = a->present[opt_uf2_copy];
  const bool ota_copy = a->present[opt_ota_copy];
  const bool clean = strcmp(ctx->command->name, "project.clean") == 0 ||
                     strcmp(ctx->command->name, "ide.clean") == 0;
  const bool editor_build = strcmp(ctx->command->first, "ide") == 0 && !clean;
  const bool dump = strcmp(ctx->command->name, "ide.config-dump") == 0;
  const bool debug_tools = strcmp(ctx->command->name, "ide.debug-tools") == 0;
  const bool discover = strcmp(ctx->command->name, "ide.ota-discover") == 0;
  const bool selection =
      strcmp(ctx->command->name, "ide.resolve-selection") == 0;
  const bool monitor = strcmp(ctx->command->name, "ide.monitor") == 0 ||
                       strcmp(ctx->command->name, "ide.monitor-probe") == 0 ||
                       strcmp(ctx->command->name, "ide.monitor-any") == 0;
  const bool list_ports = strcmp(ctx->command->name, "ide.list-ports") == 0;
  const bool model_only =
      dump || debug_tools || discover || selection || monitor || list_ports;
  const bool incompatible =
      (compile_db && (configure || debug || neutral_identity)) ||
      (neutral_identity && debug) ||
      ((uf2_copy || ota_copy) && (dry_run || configure || compile_db));
  if (!jh_cli_value(ctx, opt_root,
                    clean ? "project clean requires --root"
                          : "compile requires --root") ||
      (!list_ports && !jh_cli_value(ctx, opt_project,
                                    clean ? "project clean requires --project"
                                          : "compile requires --project")) ||
      !jh_cli_require(
          ctx, dry_run && configure ? HAL_EINVAL : HAL_OK, 2,
          "compile takes --dry-run or --configure-only, not both") ||
      !jh_cli_require(ctx, incompatible ? HAL_EINVAL : HAL_OK, 2,
                      "incompatible compile options") ||
      (uf2_copy &&
       !jh_cli_value(ctx, opt_uf2_copy, "--uf2-copy requires a directory")) ||
      (ota_copy &&
       !jh_cli_value(ctx, opt_ota_copy, "--ota-copy requires a directory")) ||
      (selection &&
       !jh_cli_require(
           ctx,
           ctx->json && (*a->values[opt_target] || *a->values[opt_assembly])
               ? HAL_OK
               : HAL_EINVAL,
           2, "resolve-selection requires --json and a target or assembly")) ||
      (!dry_run && !model_only && !jh_cli_install_cancellation(ctx)))
    return 0;
  const char *root = jh_cli_checkout(ctx);
  if (ctx->failure.status != HAL_OK)
    return 0;
  jh_compile_options_t options = {0};
  options.root = root;
  options.base = ctx->base;
  options.project = a->values[opt_project];
  options.target = a->values[opt_target];
  options.board = a->values[opt_board_option];
  options.assembly = a->values[opt_assembly];
  options.variant = a->values[opt_variant_option];
  options.port = a->values[opt_port];
  options.bootsel_volume = a->values[opt_bootsel_volume];
  options.python = a->values[opt_python];
#ifdef _WIN32
  if (editor_build && !model_only)
    options.python = editor_python(ctx, options.python);
#endif
  options.jh = jh_cli_executable(ctx, root);
  options.verbose = a->present[opt_verbose];
  options.debug = debug;
  options.manifest_only = a->present[opt_manifest_only] || selection;
  options.compile_db = compile_db;
  options.neutral_identity = neutral_identity;
  options.uf2_copy = a->values[opt_uf2_copy];
  options.ota_copy = a->values[opt_ota_copy];
  /* With --json stdout carries the result, so CMake writes to stderr. */
  options.log = ctx->json ? stderr : stdout;
  options.canceled = dry_run ? NULL : jh_cli_canceled;
  if (ctx->failure.status != HAL_OK)
    return 0;
  if (strcmp(ctx->command->name, "ide.upload") == 0 ||
      strcmp(ctx->command->name, "ide.clear-identity") == 0 ||
      strcmp(ctx->command->name, "ide.upload-uf2") == 0 ||
      strcmp(ctx->command->name, "ide.upload-ota") == 0) {
    jh_cli_ide_upload(ctx, &options);
    return 0;
  }
  if (model_only) {
    if (list_ports && !*options.project) {
      jh_cli_ide_list_ports(ctx, (jb_json_tree_view_t){0});
      return 0;
    }
    jb_json_tree_t *config = NULL;
    if (jh_cli_ok(ctx, jh_compile_config(&options, !selection && !list_ports,
                                         &config, &ctx->failure))) {
      jb_json_tree_view_t view = {0};
      if (jh_cli_ok(ctx, jb_json_tree_root(config, &view))) {
        if (dump)
          print_config(ctx, view);
        else if (debug_tools)
          jh_cli_ide_debug_tools(ctx, root, view);
        else if (discover)
          jh_cli_ide_ota_discover(ctx, view);
        else if (monitor)
          jh_cli_ide_monitor(ctx, view);
        else if (list_ports)
          jh_cli_ide_list_ports(ctx, view);
        else
          print_selection(ctx, view, false);
      }
    } else if (ctx->failure.exit_code == 2)
      ctx->failure.exit_code = 3;
    jb_json_tree_destroy(config);
    return 0;
  }
  if (clean) {
    if (jh_cli_ok(ctx, jh_compile_clean(&options, &ctx->failure)) &&
        ctx->json) {
      jh_result_begin(ctx, 128, 4);
      jh_result_text(ctx, "command", "project.clean");
      jh_result_text(ctx, "status", "HAL_OK");
      (void)jh_result_finish(ctx);
    }
    return 0;
  }
  jh_compile_t compile;
  jh_compile_init(&compile);
  if (!jh_cli_ok(ctx, jh_compile_plan(&options, &compile, &ctx->failure))) {
    if (editor_build && ctx->failure.exit_code == 2)
      ctx->failure.exit_code = 3;
    goto done;
  }
  if (configure &&
      !jh_cli_ok(ctx, jh_compile_configure(&options, &compile, &ctx->failure)))
    goto done;
  if (!dry_run && !configure && !jh_cli_run_build(ctx, &options, &compile))
    goto done;
  jb_json_tree_view_t config = {0}, plan = {0};
  (void)jb_json_tree_root(compile.config, &config);
  (void)jb_json_tree_root(compile.plan, &plan);
  if (refresh) {
    refresh_intellisense(ctx, options.project, config, plan);
  } else if (ctx->json) {
    /* Room for the paths of the copies. */
    const size_t copy = (compile.uf2 != NULL ? 2 * strlen(compile.uf2) : 0) +
                        (compile.ota != NULL ? 2 * strlen(compile.ota) : 0);
    jh_result_begin(ctx,
                    jh_cli_tree_bytes(ctx, config) +
                        jh_cli_tree_bytes(ctx, plan) + copy + 1024,
                    32);
    jh_result_text(ctx, "command", "compile");
    jh_result_text(ctx, "status", "HAL_OK");
    jh_result_tree(ctx, "config", config);
    jh_result_tree(ctx, "plan", plan);
    if (compile.uf2 != NULL)
      jh_result_text(ctx, "uf2", compile.uf2);
    if (compile.ota != NULL)
      jh_result_text(ctx, "ota", compile.ota);
    if (compile.ota_sha256[0])
      jh_result_text(ctx, "otaSha256", compile.ota_sha256);
    if (compile.esp_flash_manifest_sha256[0])
      jh_result_text(ctx, "espFlashManifestSha256",
                     compile.esp_flash_manifest_sha256);
    (void)jh_result_finish(ctx);
  } else if (dry_run) {
    jb_string_t text = {0};
    hal_status_t status = jb_string_init(&text, jb_heap_allocator());
    static const char *const steps[] = {"configure", "build", "artifacts"};
    for (size_t i = 0; i < 3 && status == HAL_OK; ++i) {
      const jb_json_tree_view_t argv = jh_json_field(plan, steps[i]);
      if (argv.tree != NULL && jh_json_type(argv) == JB_JSON_ARRAY &&
          jh_json_count(argv) != 0 &&
          jh_json_type(jh_json_item(argv, 0)) == JB_JSON_STRING &&
          !(i == 2 && jh_json_field(plan, "configure").tree != NULL))
        status = jh_compile_command_line(argv, &text);
    }
    if (jh_cli_ok(ctx, status))
      (void)jh_cli_stdout(ctx, jh_string_span(&text));
    jb_string_destroy(&text);
  }
done:
  jh_compile_destroy(&compile);
  return 0;
}
