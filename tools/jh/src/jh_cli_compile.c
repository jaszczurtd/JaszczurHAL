/* jh compile: the model and plan of a VS Code firmware build, its configure
 * step and the build (jh_compile.h). C11. */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "jh_cli_internal.h"
#include "jh_compile.h"
#include "jh_process_support.h"
#include <jb/filesystem.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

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

static const char *environment(jh_cli_t *ctx, const char *name) {
  jb_string_t value = {0};
  bool found = false;
  const char *result = "";
  if (jh_cli_ok(ctx, jb_string_init(&value, jb_heap_allocator())) &&
      jh_cli_ok(ctx, jh_process_environment(name, &value, &found)) && found)
    result = jh_cli_text(ctx, JH_PARTS(jh_string_span(&value)));
  jb_string_destroy(&value);
  return result;
}

/* The jh the configure verifies: JH_EXECUTABLE when it names a file of this
 * checkout (JH_EXECUTABLE_ROOT empty or this checkout), else this program. */
const char *jh_cli_executable(jh_cli_t *ctx, const char *root) {
  const char *given = environment(ctx, "JH_EXECUTABLE");
  const char *given_root = environment(ctx, "JH_EXECUTABLE_ROOT");
  jb_fs_info_t info = {0};
  if (given[0] != '\0' && jb_fs_status(given, true, &info) == HAL_OK &&
      info.kind == JB_FS_REGULAR &&
      (given_root[0] == '\0' ||
       same_path(jh_cli_path(ctx, given_root, ctx->base, true),
                 jh_cli_path(ctx, root, ctx->base, true))))
    return given;
  return self_path(ctx);
}

int jh_cli_compile(jh_cli_t *ctx) {
  const jh_arguments_t *a = &ctx->args;
  const bool dry_run = a->present[opt_dry_run];
  const bool configure = a->present[opt_configure_only];
  const bool compile_db = a->present[opt_compile_db];
  const bool neutral_identity = a->present[opt_neutral_identity];
  const bool debug = a->present[opt_debug];
  const bool uf2_copy = a->present[opt_uf2_copy];
  const bool ota_copy = a->present[opt_ota_copy];
  const bool clean = strcmp(ctx->command->name, "project.clean") == 0;
  const bool incompatible =
      (compile_db && (configure || debug || neutral_identity)) ||
      (neutral_identity && debug) ||
      ((uf2_copy || ota_copy) && (dry_run || configure || compile_db));
  if (!jh_cli_value(ctx, opt_root,
                    clean ? "project clean requires --root"
                          : "compile requires --root") ||
      !jh_cli_value(ctx, opt_project,
                    clean ? "project clean requires --project"
                          : "compile requires --project") ||
      !jh_cli_require(
          ctx, dry_run && configure ? HAL_EINVAL : HAL_OK, 2,
          "compile takes --dry-run or --configure-only, not both") ||
      !jh_cli_require(ctx, incompatible ? HAL_EINVAL : HAL_OK, 2,
                      "incompatible compile options") ||
      (uf2_copy &&
       !jh_cli_value(ctx, opt_uf2_copy, "--uf2-copy requires a directory")) ||
      (ota_copy &&
       !jh_cli_value(ctx, opt_ota_copy, "--ota-copy requires a directory")) ||
      (!dry_run && !jh_cli_install_cancellation(ctx)))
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
  options.jh = jh_cli_executable(ctx, root);
  options.verbose = a->present[opt_verbose];
  options.debug = debug;
  options.manifest_only = a->present[opt_manifest_only];
  options.compile_db = compile_db;
  options.neutral_identity = neutral_identity;
  options.uf2_copy = a->values[opt_uf2_copy];
  options.ota_copy = a->values[opt_ota_copy];
  /* With --json stdout carries the result, so CMake writes to stderr. */
  options.log = ctx->json ? stderr : stdout;
  options.canceled = dry_run ? NULL : jh_cli_canceled;
  if (ctx->failure.status != HAL_OK)
    return 0;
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
  if (!jh_cli_ok(ctx, jh_compile_plan(&options, &compile, &ctx->failure)) ||
      (configure && !jh_cli_ok(ctx, jh_compile_configure(&options, &compile,
                                                         &ctx->failure))) ||
      (!dry_run && !configure &&
       !jh_cli_ok(ctx, jh_compile_build(&options, &compile, &ctx->failure))))
    goto done;
  jb_json_tree_view_t config = {0}, plan = {0};
  (void)jb_json_tree_root(compile.config, &config);
  (void)jb_json_tree_root(compile.plan, &plan);
  if (ctx->json) {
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
