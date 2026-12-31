/* The steps of jh compile over a computed plan (jh_compile.h): the build lock,
 * then configure_cmake_project and the rest of command_build of
 * vscode/runtime/jh_vscode.py (artifact invalidation, preflight, cmake
 * --build with its diagnostics, publication and the memory map overview).
 * C11. */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "jh_bootsel.h"
#include "jh_build_support.h"
#include "jh_compile_internal.h"
#include "jh_json_check.h"
#include "jh_json_digest.h"
#include "jh_json_file.h"
#include "jh_process_support.h"
#include "jh_project_build.h"
#include "jh_python_repr.h"
#include <errno.h>
#include <inttypes.h>
#include <jb/array.h>
#include <jb/file.h>
#include <jb/filesystem.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <io.h>
#include <windows.h>
#define jh_isatty _isatty
#define jh_fileno _fileno
#else
#include <unistd.h>
#define jh_isatty isatty
#define jh_fileno fileno
#endif

/* EXIT_BUILD of jh-vscode: command_build reports every failed step so. */
#define BUILD_FAILED 5
#define CACHE_KEYS_FILE ".jh-vscode-cache-keys.json"
/* run_command_capture keeps the last 250000 characters of a build's output in
 * whole lines for its diagnostics; here bytes. */
#define CAPTURE_LIMIT 250000u

static bool step_fail(jh_compile_ctx_t *c, const jb_json_span_t *parts,
                      size_t count) {
  if (cc_ok(c))
    (void)jh_fail(c->e.failure, HAL_EIO, BUILD_FAILED, parts, count);
  return false;
}
#define STEP_FAIL(c, ...) step_fail((c), JH_PARTS(__VA_ARGS__))

static const char *plan_text(jh_compile_ctx_t *c, jb_json_tree_view_t object,
                             const char *key) {
  const char *text = cc_str(c, cc_get(object, key));
  return text != NULL ? text : "";
}

static bool plan_flag(jb_json_tree_view_t object, const char *key) {
  bool flag = false;
  const jb_json_tree_view_t value = cc_get(object, key);
  return cc_is(value, JB_JSON_BOOL) &&
         jb_json_tree_get_bool(value, &flag) == HAL_OK && flag;
}

/* color_enabled: FORCE_COLOR, else not NO_COLOR and stdout is a terminal. */
static bool color_enabled(jh_compile_ctx_t *c) {
  const char *force = cc_environment(c, "FORCE_COLOR");
  if (force != NULL && force[0] != '\0')
    return true;
  const char *none = cc_environment(c, "NO_COLOR");
  if (none != NULL && none[0] != '\0')
    return false;
  return jh_isatty(jh_fileno(stdout)) != 0;
}

/* reset_stale_cmake_cache_if_needed over the plan's decision. */
static bool reset_cache(jh_compile_ctx_t *c, jb_json_tree_view_t plan,
                        const char *build) {
  const jb_json_tree_view_t reset = cc_get(plan, "resetCache");
  if (!cc_is(reset, JB_JSON_OBJECT))
    return cc_ok(c);
  const char *cached = plan_text(c, reset, "cachedSource");
  const char *requested = plan_text(c, reset, "requestedSource");
  const char *requested_toolchain = plan_text(c, reset, "requestedToolchain");
  if (!plan_flag(reset, "allowed"))
    return STEP_FAIL(c,
                     jh_span("refusing to reset stale CMake cache outside "
                             "managed artifact roots: "),
                     jh_span(build), jh_span("\n       cached source: "),
                     jh_span(cached), jh_span("\n       requested source: "),
                     jh_span(requested));
  const char *warning = CC_TEXT(
      c,
      jh_span("warning: stale CMake cache contract changed; "
              "resetting "),
      jh_span(build), jh_span(" (source "), jh_span(cached), jh_span(" -> "),
      jh_span(requested), jh_span(", generator "),
      jh_span(plan_text(c, reset, "cachedGenerator")), jh_span(" -> "),
      jh_span(plan_text(c, reset, "generator")),
      jh_span(requested_toolchain[0] != '\0'
                  ? CC_TEXT(c, jh_span(", RISC-V toolchain "),
                            jh_span(plan_text(c, reset, "cachedToolchain")),
                            jh_span(" -> "), jh_span(requested_toolchain))
                  : ""),
      jh_span(")"));
  if (!cc_ok(c))
    return false;
  const bool color = color_enabled(c);
  (void)fprintf(stderr, "%s%s%s\n", color ? "\033[33m" : "", warning,
                color ? "\033[0m" : "");
  (void)fflush(stderr);
  const char *cache = esp_join(&c->e, build, "CMakeCache.txt");
  const hal_status_t status = jb_fs_remove(cache, false);
  /* A project clean that ended after the plan and before the project lock
   * already removed the cache. */
  if (status != HAL_OK && status != HAL_ENOENT)
    return status == HAL_ENOMEM
               ? cc_storage(c, status)
               : STEP_FAIL(c, jh_span("failed to reset stale CMake cache in "),
                           jh_span(build), jh_span(": cannot remove "),
                           jh_span(cache), jh_span(": "),
                           jh_span(hal_status_to_string(status)));
  /* shutil.rmtree(..., ignore_errors=True) */
  (void)jb_fs_remove(esp_join(&c->e, build, "CMakeFiles"), true);
  return cc_ok(c);
}

/* The process environment: the current one with the entries of the plan
 * member key. */
static bool child_environment(jh_compile_ctx_t *c, jb_json_tree_view_t plan,
                              const char *key, jb_vector_t *environment) {
  if (!esp_environment_capture(&c->e, environment))
    return false;
  const jb_json_tree_view_t added = cc_get(plan, key);
  for (size_t i = 0;
       cc_is(added, JB_JSON_OBJECT) && i < jh_json_count(added) && cc_ok(c);
       ++i) {
    const jb_json_tree_view_t item = jh_json_item(added, i);
    const char *value = cc_str(c, item);
    (void)esp_environment_set(&c->e, environment, CC_TEXT(c, jh_json_key(item)),
                              value != NULL ? value : "");
  }
  return cc_ok(c);
}

/* The program subprocess starts, links kept: a path with a separator from
 * the working directory, a bare name from PATH (the child's PATH on POSIX, as
 * Popen with env does; the PATH of this process on Windows, as CreateProcess
 * does). NULL when it does not exist. */
static const char *find_program(jh_compile_ctx_t *c,
                                const jb_vector_t *environment,
                                const char *name) {
  if (name[0] == '\0')
    return NULL;
#ifdef _WIN32
  (void)environment;
#else
  if (strchr(name, '/') == NULL)
    return esp_find_program(&c->e, environment, name);
#endif
  {
    jb_string_t found = {0};
    const char *result = NULL;
    jh_failure_t lookup;
    jh_failure_init(&lookup);
    if (cc_storage(c, jb_string_init(&found, jb_heap_allocator()))) {
      const hal_status_t status =
          jh_process_executable(name, c->base, false, &found, &lookup);
      if (status == HAL_OK && esp_is_file(jb_string_data(&found)))
        result = CC_TEXT(c, jh_string_span(&found));
      else if (status == HAL_ENOMEM)
        (void)cc_storage(c, status);
    }
    jh_failure_destroy(&lookup);
    jb_string_destroy(&found);
    return result;
  }
}

/* Path(cmd[0]).name.lower() in {"cmake", "cmake.exe"} of run_command. */
static bool named_cmake(const char *program) {
  const char *name = esp_name(program);
  static const char *const names[] = {"cmake", "cmake.exe"};
  for (size_t n = 0; n < COUNTOF(names); ++n) {
    size_t i = 0;
    while (name[i] != '\0' && names[n][i] != '\0' &&
           (name[i] | (jh_ascii_is_upper(name[i]) ? 0x20 : 0)) == names[n][i])
      ++i;
    if (name[i] == '\0' && names[n][i] == '\0')
      return true;
  }
  return false;
}

hal_status_t jh_compile_command_line(jb_json_tree_view_t argv,
                                     jb_string_t *out) {
  if (out == NULL)
    return HAL_EINVAL;
  hal_status_t status = HAL_OK;
  jh_put(out, &status, "+");
  for (size_t i = 0; i < jh_json_count(argv); ++i) {
    jb_json_span_t text = {0};
    (void)jh_json_string(jh_json_item(argv, i), &text);
    jh_put(out, &status, " ");
    jh_put_span(out, &status, text);
  }
  jh_put(out, &status, "\n");
  return status;
}

/* "+ <argv>" of run_command with verbose, on the log stream. */
static bool echo(jh_compile_ctx_t *c, jb_json_tree_view_t argv) {
  jb_string_t line = {0};
  hal_status_t status = jb_string_init(&line, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_compile_command_line(argv, &line);
  if (cc_storage(c, status) &&
      (fwrite(jb_string_data(&line), 1, jb_string_size(&line), c->e.log) !=
           jb_string_size(&line) ||
       fflush(c->e.log) != 0))
    (void)jh_fail_text(c->e.failure, HAL_EIO, 3, "cannot write the log");
  jb_string_destroy(&line);
  return cc_ok(c);
}

/* Start program with argv[1:] in the working directory and environment
 * ("NAME=VALUE" strings). Without capture as run_command: a program named
 * cmake has stderr=STDOUT on the log stream, any other keeps stderr. With
 * capture as run_command_capture: both streams reach the log stream and
 * capture. A failure to start fails the step; *code is the exit code. */
static bool start(jh_compile_ctx_t *c, const char *program, const char *name,
                  jb_json_tree_view_t argv, const jb_vector_t *environment,
                  jb_string_t *capture, int *code) {
  jb_vector_t arguments = {0};
  if (!esp_list_init(&c->e, &arguments))
    return false;
  for (size_t i = 1; i < jh_json_count(argv) && cc_ok(c); ++i) {
    const char *item = cc_str(c, jh_json_item(argv, i));
    (void)esp_push(&c->e, &arguments, jh_span(item != NULL ? item : ""));
  }
  hal_status_t status = HAL_OK;
  if (cc_ok(c)) {
    const int mode =
        capture != NULL || named_cmake(name) ? ESP_RUN_MERGE : ESP_RUN_FORWARD;
    const esp_process_t process = {
        program, &arguments, NULL,    environment, mode,         true,
        false,   0,          capture, NULL,        CAPTURE_LIMIT};
    status = esp_process(&c->e, &process, code);
  }
  jh_list_destroy(&arguments);
  if (!cc_ok(c))
    return false;
  if (status == HAL_ENOENT)
    return STEP_FAIL(c, jh_span("command not found: "), jh_span(name));
  if (status != HAL_OK)
    return STEP_FAIL(c, jh_span("failed to run "), jh_span(name), jh_span(": "),
                     jh_span(hal_status_to_string(status)));
  return true;
}

/* One CMake step of the plan: the command of member key with the environment
 * of member environment_key, echoed first when the plan is verbose. *code is
 * its exit code; a missing program or a failed start fails the step. */
static bool run_step(jh_compile_ctx_t *c, jb_json_tree_view_t plan,
                     const char *key, const char *environment_key,
                     jb_string_t *capture, int *code) {
  const jb_json_tree_view_t argv = cc_get(plan, key);
  if (!cc_is(argv, JB_JSON_ARRAY) || jh_json_count(argv) == 0)
    return STEP_FAIL(c, jh_span("the plan has no "), jh_span(key),
                     jh_span(" command"));
  const char *name = cc_str(c, jh_json_item(argv, 0));
  if (name == NULL)
    name = "";
  jb_vector_t environment = {0};
  *code = -1;
  if (child_environment(c, plan, environment_key, &environment) &&
      (!plan_flag(plan, "verbose") || echo(c, argv))) {
    const char *program = find_program(c, &environment, name);
    if (program != NULL)
      (void)start(c, program, name, argv, &environment, capture, code);
    else if (cc_ok(c))
      (void)STEP_FAIL(c, jh_span("command not found: "), jh_span(name));
  }
  jh_list_destroy(&environment);
  return cc_ok(c);
}

static bool step_code(jh_compile_ctx_t *c, const char *what, int code) {
  return code == 0 || STEP_FAIL(c, jh_span("CMake "), jh_span(what),
                                jh_span(" failed with exit code "),
                                jh_span(esp_decimal(&c->e, (uint64_t)code)));
}

static bool run_esp(jh_compile_ctx_t *c, jb_json_tree_view_t config,
                    jb_json_tree_view_t plan, char manifest_sha256[65],
                    const jh_compile_upload_t *flash) {
  jb_vector_t includes = {0}, libraries = {0};
  static const jb_vector_t empty = {0};
  const jb_json_tree_view_t inputs = cc_get(plan, "espInputs");
  const jb_json_tree_view_t environment = cc_get(plan, "buildEnvironment");
  const char *assembly = plan_text(c, config, "assembly");
  const jh_esp_options_t options = {
      .root = c->options->root,
      .base = c->base,
      .action = flash ? JH_ESP_ACTION_FLASH : JH_ESP_ACTION_BUILD,
      .build_lock_held = true,
      .project = plan_text(c, config, "_projectDir"),
      .target = plan_text(c, config, "target"),
      .board = assembly[0] == '\0' ? plan_text(c, config, "board") : "",
      .assembly = assembly,
      .name = "",
      .output = plan_text(c, plan, "artifactDir"),
      .variant = plan_text(c, config, "variant"),
      .idf_dir = "",
      .port = flash ? flash->port : "",
      .identity = flash ? flash->identity : NULL,
      .require_available = flash != NULL,
      .manifest_sha256 = flash ? manifest_sha256 : NULL,
      .project_config = "",
      .sources = &empty,
      .include_dirs = &includes,
      .link_libraries = &libraries,
      .defines = &empty,
      .log = c->e.log,
      .verbose = plan_flag(plan, "verbose"),
      .component_python = plan_text(c, environment, "JH_COMPONENT_PYTHON"),
      .managed_build_root = plan_text(c, environment, "JH_MANAGED_BUILD_ROOT"),
      .canceled = c->options->canceled,
      .cancel_context = c->options->cancel_context,
  };
  const char *const names[] = {"includeDirs", "linkLibraries"};
  jb_vector_t *const lists[] = {&includes, &libraries};
  for (size_t i = 0; i < COUNTOF(names) && cc_ok(c); ++i) {
    const jb_json_tree_view_t paths = cc_get(inputs, names[i]);
    if (esp_list_init(&c->e, lists[i]))
      for (size_t j = 0; j < jh_json_count(paths) && cc_ok(c); ++j)
        (void)esp_push(&c->e, lists[i],
                       jh_span(cc_str(c, jh_json_item(paths, j))));
  }
  jh_esp_result_t result;
  jh_esp_result_init(&result);
  if (cc_ok(c) && jh_esp_run(&options, &result, c->e.failure) != HAL_OK &&
      c->e.failure->exit_code != 130 && c->e.failure->exit_code != 4)
    c->e.failure->exit_code = BUILD_FAILED;
  if (cc_ok(c) && !flash)
    memcpy(manifest_sha256, result.manifest_sha256,
           sizeof result.manifest_sha256);
  jh_esp_result_destroy(&result);
  jh_list_destroy(&libraries);
  jh_list_destroy(&includes);
  return cc_ok(c);
}

static bool manifest_text(jb_json_tree_view_t value, jb_json_span_t *text) {
  jb_json_span_t trimmed = {0};
  return jh_json_string(value, text) &&
         memchr(text->data, '\0', text->length) == NULL &&
         jh_python_strip(*text, &trimmed) && trimmed.length != 0;
}

static const char *manifest_artifact(jh_compile_ctx_t *c, const char *directory,
                                     jb_json_tree_view_t value) {
  jb_json_span_t text = {0};
  if (!manifest_text(value, &text)) {
    (void)STEP_FAIL(c,
                    jh_span("ESP-IDF artifact manifest has an invalid path"));
    return NULL;
  }
  const char *relative = CC_TEXT(c, text);
  if (esp_absolute(relative)) {
    (void)STEP_FAIL(c, jh_span("ESP-IDF artifact path must be relative: "),
                    text);
    return NULL;
  }
  const char *path =
      esp_resolve(&c->e, esp_join(&c->e, directory, relative), c->base);
  if (cc_ok(c) && !esp_inside(path, directory))
    (void)STEP_FAIL(
        c, jh_span("ESP-IDF artifact escapes the build directory: "), text);
  if (cc_ok(c) && !esp_is_file(path))
    (void)STEP_FAIL(c, jh_span("ESP-IDF artifact is missing: "), jh_span(path));
  return cc_ok(c) ? path : NULL;
}

typedef struct {
  const char *path;
  const char *sha256;
  uint64_t size;
} esp_ota_image_t;

/* Validate all paths while the build owns the artifact lock. For OTA retain
 * the flash record for applicationBinary from this same manifest. */
static bool
validate_esp_manifest(jh_compile_ctx_t *c, jb_json_tree_view_t config,
                      jb_json_tree_view_t plan, const char *expected_sha256,
                      const char **database, esp_ota_image_t *application) {
  const char *manifest = plan_text(c, plan, "artifactManifest");
  const bool for_ota = c->options->ota_copy && c->options->ota_copy[0];
  const char *directory =
      esp_resolve(&c->e, plan_text(c, plan, "artifactDir"), c->base);
  if (!cc_ok(c))
    return false;
  jb_file_data_t data = {0};
  jb_json_tree_t *tree = NULL;
  hal_status_t status = jb_file_read(manifest, JH_ESP_MAX_BYTES, &data);
  if (status == HAL_ENOENT)
    return STEP_FAIL(c, jh_span("ESP-IDF artifact manifest is missing: "),
                     jh_span(manifest));
  if (status == HAL_OK) {
    char digest[65];
    jh_sha256_data_hex(data.data, data.length, digest);
    if (strcmp(digest, expected_sha256) != 0)
      (void)STEP_FAIL(
          c,
          jh_span(
              "ESP-IDF artifact manifest differs from the completed build: "),
          jh_span(manifest));
    else
      status = jh_json_loads_text(
          (jb_json_span_t){(const char *)data.data, data.length}, &tree);
  }
  jb_file_release(&data);
  if (status != HAL_OK)
    (void)jh_fail(
        c->e.failure, status,
        status == HAL_ENOMEM || status == HAL_EOVERFLOW ? 4 : BUILD_FAILED,
        JH_PARTS(jh_span("cannot read ESP-IDF artifact manifest: "),
                 jh_span(manifest), jh_span(": "),
                 jh_span(hal_status_to_string(status))));
  if (!cc_ok(c))
    return false;
  const jb_json_tree_view_t root = cc_root(tree);
  int64_t schema = 0;
  if (cc_ok(c) &&
      (!jh_json_int64(cc_get(root, "schemaVersion"), &schema) || schema != 1))
    (void)STEP_FAIL(
        c, jh_span("ESP-IDF artifact manifest has an unsupported schema"));
  static const char *const fields[] = {"target", "board", "assembly"};
  for (size_t i = 0; i < COUNTOF(fields) && cc_ok(c); ++i) {
    const jb_json_tree_view_t actual = cc_get(root, fields[i]);
    const jb_json_tree_view_t expected = cc_get(config, fields[i]);
    jb_json_span_t a = {0}, b = {0};
    if (jh_json_type(expected) == JB_JSON_NULL
            ? jh_json_type(actual) != JB_JSON_NULL
            : (!jh_json_string(actual, &a) || !jh_json_string(expected, &b) ||
               !jh_span_equal(a, b)))
      (void)STEP_FAIL(c, jh_span("ESP-IDF artifact manifest "),
                      jh_span(fields[i]), jh_span(" does not match the build"));
  }
  const jb_json_tree_view_t artifacts = cc_get(root, "artifacts");
  if (cc_ok(c) && !cc_is(artifacts, JB_JSON_OBJECT))
    (void)STEP_FAIL(c,
                    jh_span("ESP-IDF artifact manifest is missing artifacts"));
  for (size_t i = 0; i < jh_json_count(artifacts) && cc_ok(c); ++i) {
    const jb_json_tree_view_t member = jh_json_item(artifacts, i);
    const char *path = manifest_artifact(c, directory, member);
    if (jh_span_equal(jh_json_key(member), jh_span("compileCommands")))
      *database = path;
    else if (jh_span_equal(jh_json_key(member), jh_span("applicationBinary")))
      application->path = path;
  }
  const jb_json_tree_view_t images = cc_get(root, "flashImages");
  const size_t count = jh_json_count(images);
  if (cc_ok(c) && (!cc_is(images, JB_JSON_ARRAY) || count == 0))
    (void)STEP_FAIL(
        c, jh_span("ESP-IDF artifact manifest is missing flash images"));
  jb_vector_t paths = {0}, offsets = {0};
  if (cc_ok(c) && esp_list_init(&c->e, &paths) &&
      esp_list_init(&c->e, &offsets)) {
    for (size_t i = 0; i < count && cc_ok(c); ++i) {
      const jb_json_tree_view_t image = jh_json_item(images, i);
      jb_json_span_t offset = {0};
      if (!manifest_text(cc_get(image, "offset"), &offset)) {
        (void)STEP_FAIL(
            c,
            jh_span("ESP-IDF artifact manifest has an invalid flash offset"));
        break;
      }
      const char *path = manifest_artifact(c, directory, cc_get(image, "path"));
      if (path == NULL)
        break;
      if (for_ota && application->path &&
          cc_same_path(application->path, path)) {
        int64_t size = 0;
        jb_json_span_t digest = {0};
        if (!jh_json_int64(cc_get(image, "size"), &size) || size <= 0 ||
            !jh_json_string(cc_get(image, "sha256"), &digest) ||
            digest.length != 64) {
          (void)STEP_FAIL(
              c, jh_span("invalid ESP-IDF OTA application size or SHA-256"));
          break;
        }
        application->sha256 = CC_TEXT(c, digest);
        application->size = (uint64_t)size;
      }
      if (jh_list_contains(&paths, jh_span(path)) ||
          jh_list_contains(&offsets, offset))
        (void)STEP_FAIL(
            c, jh_span("ESP-IDF artifact manifest has duplicate flash images"));
      else if (esp_push(&c->e, &paths, jh_span(path)))
        (void)esp_push(&c->e, &offsets, offset);
    }
  }
  if (cc_ok(c) && for_ota) {
    if (!jh_json_lists(cc_get(cc_get(root, "integration"), "resolvedFeatures"),
                       "HAL_ENABLE_OTA"))
      (void)STEP_FAIL(
          c, jh_span("ESP-IDF artifact was not built with HAL_ENABLE_OTA"));
    else if (application->sha256 == NULL)
      (void)STEP_FAIL(c, jh_span("ESP-IDF manifest does not identify its "
                                 "application flash image"));
  }
  if (cc_ok(c) && c->options->compile_db && *database == NULL)
    (void)STEP_FAIL(
        c, jh_span("ESP-IDF artifact manifest omitted compileCommands"));
  if (cc_ok(c))
    (void)fprintf(c->e.log, "ESP-IDF artifacts: %s (%zu flash images)\n",
                  manifest, count);
  jh_list_destroy(&offsets);
  jh_list_destroy(&paths);
  jb_json_tree_destroy(tree);
  return cc_ok(c);
}

static bool publish_compile_database(jh_compile_ctx_t *c,
                                     jb_json_tree_view_t plan,
                                     const char *source,
                                     bool can_publish_directly) {
  const char *destination = plan_text(c, plan, "compileDatabase");
  bool direct_fallback = false;
  if (source == NULL) {
    const char *tree = plan_text(c, plan, "cmakeBuildDir");
    source = esp_join(&c->e, tree, "compile_commands.json");
    if (cc_ok(c) && !esp_is_file(source)) {
      const char *artifacts = plan_text(c, plan, "artifactDir");
      const char *fallback =
          esp_join(&c->e, artifacts, "compile_commands.json");
      if (cc_ok(c) &&
          (can_publish_directly || !cc_same_path(destination, fallback)) &&
          esp_is_file(fallback)) {
        source = fallback;
        direct_fallback = true;
      } else if (cc_ok(c))
        (void)STEP_FAIL(c, jh_span("compile database was not generated: "),
                        jh_span(source));
    }
  }
  if (!cc_ok(c))
    return false;

  jb_json_tree_view_t root = {0};
  jb_json_tree_t *database =
      esp_load_json_with_limit(&c->e, source, SIZE_MAX, false, &root);
  if (cc_ok(c) && !cc_is(root, JB_JSON_ARRAY))
    (void)ESP_FAIL(&c->e, jh_span("compile database root must be an array: "),
                   jh_span(source));

  /* ESP-IDF and some CMake manifests place the artifacts alongside the
   * generated database. Leave the build tool's file intact in that case. */
  if (cc_ok(c) && !direct_fallback && cc_same_path(destination, source)) {
    jb_json_tree_destroy(database);
    return true;
  }

  const jb_json_tree_format_t format = {SIZE_MAX, 2, false, true};
  jb_string_t text = {0};
  size_t written = 0;
  if (cc_ok(c) && cc_storage(c, jb_string_init(&text, jb_heap_allocator())) &&
      cc_storage(c, jb_json_tree_format(root, &format, jh_string_sink, &text,
                                        &written)) &&
      cc_storage(c, jh_append(&text, "\n"))) {
    jh_failure_t error;
    jh_failure_init(&error);
    jh_esp_t writer = {.failure = &error};
    if (cc_ok(c) &&
        !esp_write_text(&writer, destination, jh_string_span(&text))) {
      if (error.status == HAL_ENOMEM)
        (void)cc_storage(c, error.status);
      else
        (void)ESP_FAIL(&c->e, jh_span("failed to write compile database: "),
                       jh_string_span(&error.message));
    }
    jh_failure_destroy(&error);
  }
  jb_string_destroy(&text);
  jb_json_tree_destroy(database);
  return cc_ok(c);
}

/* record_cmake_cache_keys: json.dumps(sorted keys, indent=2) and a newline,
 * written in text mode. */
static bool record_keys(jh_compile_ctx_t *c, jb_json_tree_view_t plan,
                        const char *build) {
  const jb_json_tree_view_t keys = cc_get(plan, "cacheKeys");
  if (!cc_is(keys, JB_JSON_ARRAY))
    return STEP_FAIL(c, jh_span("the plan has no cache keys"));
  const jb_json_tree_format_t format = {SIZE_MAX / 2, 2, false, true};
  jb_string_t text = {0};
  size_t written = 0;
  hal_status_t status = jb_string_init(&text, jb_heap_allocator());
  if (status == HAL_OK)
    status =
        jb_json_tree_format(keys, &format, jh_string_sink, &text, &written);
  if (status == HAL_OK)
    status = jh_append(&text, "\n");
#ifdef _WIN32
  jb_string_t translated = {0};
  if (status == HAL_OK)
    status = jb_string_init(&translated, jb_heap_allocator());
  for (size_t i = 0; i < jb_string_size(&text) && status == HAL_OK; ++i)
    status = jb_string_data(&text)[i] == '\n'
                 ? jb_string_append(&translated, "\r\n", 2)
                 : jb_string_append(&translated, jb_string_data(&text) + i, 1);
  if (status == HAL_OK) {
    jb_string_t swap = text;
    text = translated;
    translated = swap;
  }
  jb_string_destroy(&translated);
#endif
  if (cc_storage(c, status)) {
    const char *path = esp_join(&c->e, build, CACHE_KEYS_FILE);
    jh_failure_t error;
    jh_failure_init(&error);
    bool changed = false;
    if (cc_ok(c) && jh_project_build_write(path, jh_string_span(&text),
                                           &changed, &error) != HAL_OK) {
      if (error.status == HAL_ENOMEM)
        (void)cc_storage(c, error.status);
      else
        (void)STEP_FAIL(
            c, jh_span("failed to record managed CMake cache keys in "),
            jh_span(build), jh_span(": "), jh_string_span(&error.message));
    }
    jh_failure_destroy(&error);
  }
  jb_string_destroy(&text);
  return cc_ok(c);
}

/* ---- The build lock and the stable artifacts ---- */

/* The uploadable files of the artifact directory (STABLE_FIRMWARE_ARTIFACTS).
 */
static const char *const stable_artifacts[] = {"firmware.elf", "firmware.bin",
                                               "firmware.hex", "firmware.map",
                                               "firmware.uf2", "firmware.ota"};

/* .jh-build.lock of the artifact directory, created with its parents. A
 * lock another build holds is announced on stderr, then awaited without a
 * time limit (cancellation still stops the wait); *waited tells. */
static bool lock_build(jh_compile_ctx_t *c, jb_json_tree_view_t plan,
                       jb_file_lock_t **lock, bool *waited) {
  const char *artifacts = plan_text(c, plan, "artifactDir");
  const char *path = plan_text(c, plan, "lockFile");
  if (!cc_ok(c))
    return false;
  if (artifacts[0] == '\0' || path[0] == '\0')
    return STEP_FAIL(c, jh_span("the plan has no build lock"));
  hal_status_t status = jb_fs_mkdir(artifacts, true);
  if (status != HAL_OK)
    return status == HAL_ENOMEM
               ? cc_storage(c, status)
               : STEP_FAIL(c, jh_span("cannot create "), jh_span(artifacts),
                           jh_span(": "),
                           jh_span(hal_status_to_string(status)));
  const jh_compile_options_t *o = c->options;
  status = jh_process_lock_build(path, artifacts, stderr, o->canceled,
                                 o->cancel_context, waited, lock);
  if (status == HAL_ECANCELED) {
    (void)jh_fail_text(c->e.failure, status, 130, "canceled");
    return false;
  }
  if (status != HAL_OK)
    return status == HAL_ENOMEM
               ? cc_storage(c, status)
               : STEP_FAIL(c, jh_span("cannot lock "), jh_span(path),
                           jh_span(": "),
                           jh_span(jh_process_lock_reason(status)));
  return true;
}

/* A run that waited for a lock, named by lock and held on path, plans again:
 * the other build may have reset the cache or recorded other cache keys
 * meanwhile, and a stale plan would reset its fresh tree again. The new plan
 * must keep the same build lock. A run that locks at once keeps its plan,
 * which reads the CMake tree in its last milliseconds; another configure and
 * build cannot fit between that read and the lock, and planning twice would
 * cost every build about half a second. */
static bool replan(jh_compile_ctx_t *c, jh_compile_t *compile,
                   jb_json_tree_view_t *config, jb_json_tree_view_t *plan,
                   const char *lock, const char *path) {
  const char *locked = plan_text(c, *plan, "lockFile");
  const char *toolchain = plan_text(c, *plan, "toolchain");
  jh_compile_t fresh;
  jh_compile_init(&fresh);
  if (cc_ok(c) && jh_compile_plan(c->options, &fresh, c->e.failure) == HAL_OK) {
    jh_compile_destroy(compile);
    *compile = fresh;
    *config = cc_root(compile->config);
    *plan = cc_root(compile->plan);
    if (strcmp(plan_text(c, *plan, "lockFile"), locked) != 0)
      (void)STEP_FAIL(c,
                      jh_span("the build directory changed while waiting "
                              "for the "),
                      jh_span(lock), jh_span(" lock "), jh_span(path));
    if (strcmp(plan_text(c, *plan, "toolchain"), toolchain) != 0)
      (void)STEP_FAIL(c,
                      jh_span("the toolchain changed while waiting for the "),
                      jh_span(lock), jh_span(" lock "), jh_span(path));
  } else {
    jh_compile_destroy(&fresh);
  }
  return cc_ok(c);
}

/* Withdraw uploadable artifacts until the build succeeds. Keeping regular
 * files under private names lets a no-op build retain their timestamps. */
static bool invalidate(jh_compile_ctx_t *c, jb_json_tree_view_t plan,
                       const char **saved) {
  const char *artifacts = plan_text(c, plan, "artifactDir");
  /* The build lock protects this directory, including recovery after a kill. */
  const char *withdrawn = esp_join(&c->e, artifacts, ".jh-withdrawn");
  if (!cc_ok(c))
    return false;
  const hal_status_t cleaned = jb_fs_remove(withdrawn, true);
  if (cleaned != HAL_OK && cleaned != HAL_ENOENT)
    return STEP_FAIL(c, jh_span("cannot remove withdrawn artifacts: "),
                     jh_span(withdrawn), jh_span(": "),
                     jh_span(hal_status_to_string(cleaned)));

  for (size_t i = 0; i < COUNTOF(stable_artifacts) && cc_ok(c); ++i) {
    const char *name = stable_artifacts[i];
    const char *path = esp_join(&c->e, artifacts, name);
    if (!cc_ok(c) || !esp_is_file(path))
      continue;
    jb_fs_info_t info = {0};
    hal_status_t status = jb_fs_status(path, false, &info);
    if (status == HAL_OK && info.kind == JB_FS_REGULAR) {
      if (*saved == NULL) {
        status = jb_fs_mkdir(withdrawn, false);
        if (status == HAL_OK)
          *saved = withdrawn;
      }
      if (status == HAL_OK) {
        const char *previous = esp_join(&c->e, *saved, name);
        if (!cc_ok(c))
          return false;
        status = jb_fs_rename(path, previous);
      }
    } else if (status == HAL_OK) {
      status = jb_fs_remove(path, false);
    }
    if (status != HAL_OK)
      return status == HAL_ENOMEM
                 ? cc_storage(c, status)
                 : STEP_FAIL(c,
                             jh_span("failed to invalidate firmware artifacts: "
                                     "cannot withdraw "),
                             jh_span(path), jh_span(": "),
                             jh_span(hal_status_to_string(status)));
  }
  return cc_ok(c);
}

/* ---- Diagnostics ---- */

/* print_build_diagnostics: a blank line, the yellow title and the messages
 * (jb_string_t) on stderr. */
static void print_diagnostics(jh_compile_ctx_t *c,
                              const jb_vector_t *messages) {
  if (jb_vector_size(messages) == 0)
    return;
  const bool color = color_enabled(c);
  (void)fprintf(stderr, "\n%sJaszczurHAL diagnostics:%s\n",
                color ? "\033[33m" : "", color ? "\033[0m" : "");
  for (size_t i = 0; i < jb_vector_size(messages); ++i)
    (void)fprintf(stderr, "  - %s\n", esp_at(messages, i));
  (void)fflush(stderr);
}

/* A name in matching quotes of the linker, [`'][^`']+[`'], at text[at]: its
 * end, or 0 without one. */
static size_t quoted(jb_json_span_t text, size_t at, jb_json_span_t *name) {
  if (at >= text.length || (text.data[at] != '`' && text.data[at] != '\''))
    return 0;
  size_t end = at + 1;
  while (end < text.length && text.data[end] != '`' && text.data[end] != '\'')
    ++end;
  if (end == at + 1 || end == text.length)
    return 0;
  *name = (jb_json_span_t){text.data + at + 1, end - at - 1};
  return end + 1;
}

/* One match of the linker message at text[at]: region `R' overflowed by N
 * bytes (overflow) or section `S' will not fit in region `R'. Returns its
 * end, or 0. */
static size_t linker_match(jb_json_span_t text, size_t at, bool overflow,
                           jb_json_span_t *section, jb_json_span_t *region,
                           uint64_t *bytes) {
  size_t i = at + strlen(overflow ? "region " : "section ");
  i = quoted(text, i, overflow ? region : section);
  if (i == 0)
    return 0;
  if (!overflow) {
    if (!cc_literal_at(text, i, " will not fit in region "))
      return 0;
    return quoted(text, i + strlen(" will not fit in region "), region);
  }
  if (!cc_literal_at(text, i, " overflowed by "))
    return 0;
  i += strlen(" overflowed by ");
  const size_t digits = i;
  uint64_t value = 0;
  while (i < text.length && text.data[i] >= '0' && text.data[i] <= '9') {
    const uint64_t digit = (uint64_t)(text.data[i] - '0');
    value = value > (UINT64_MAX - digit) / 10 ? UINT64_MAX : value * 10 + digit;
    ++i;
  }
  if (i == digits || !cc_literal_at(text, i, " bytes"))
    return 0;
  *bytes = value;
  return i + strlen(" bytes");
}

/* diagnose_build_output over the captured output: each overflowed region
 * once, then each region a section will not fit, unless it overflowed. */
static void diagnose(jh_compile_ctx_t *c, jb_json_span_t output,
                     const char *display, jb_vector_t *messages) {
  jb_vector_t overflowed = {0}, sections = {0};
  if (!esp_list_init(&c->e, &overflowed) || !esp_list_init(&c->e, &sections))
    goto done;
  for (int pass = 0; pass < 2 && cc_ok(c); ++pass) {
    const bool overflow = pass == 0;
    const char *prefix = overflow ? "region " : "section ";
    for (size_t at = 0; at < output.length && cc_ok(c);) {
      if (!cc_literal_at(output, at, prefix)) {
        ++at;
        continue;
      }
      jb_json_span_t section = {0}, region = {0};
      uint64_t bytes = 0;
      const size_t end =
          linker_match(output, at, overflow, &section, &region, &bytes);
      if (end == 0) {
        ++at;
        continue;
      }
      at = end;
      const char *name = CC_TEXT(c, region);
      jb_vector_t *seen = overflow ? &overflowed : &sections;
      if (!cc_ok(c) || jh_list_contains(seen, jh_span(name)) ||
          (!overflow && jh_list_contains(&overflowed, jh_span(name))))
        continue;
      (void)esp_push(&c->e, seen, jh_span(name));
      (void)esp_push(
          &c->e, messages,
          overflow
              ? jh_span(CC_TEXT(
                    c, jh_span("axis-3: firmware does not fit "),
                    jh_span(display), jh_span(" region "), region,
                    jh_span("; linker reports overflow by "),
                    jh_span(cc_format_size(c, bytes)), jh_span(" ("),
                    jh_span(esp_decimal(&c->e, bytes)), jh_span(" bytes).")))
              : jh_span(CC_TEXT(c, jh_span("axis-3: section "), section,
                                jh_span(" will not fit "), jh_span(display),
                                jh_span(" region "), region, jh_span("."))));
    }
  }
done:
  jh_list_destroy(&sections);
  jh_list_destroy(&overflowed);
}

/* The preflight messages of the plan stop the build before CMake runs. */
static bool check_preflight(jh_compile_ctx_t *c, jb_json_tree_view_t plan) {
  const jb_json_tree_view_t found = cc_get(plan, "preflight");
  jb_vector_t messages = {0};
  if (esp_list_init(&c->e, &messages)) {
    for (size_t i = 0; i < jh_json_count(found) && cc_ok(c); ++i) {
      const char *message = cc_str(c, jh_json_item(found, i));
      if (message != NULL)
        (void)esp_push(&c->e, &messages, jh_span(message));
    }
    if (cc_ok(c) && jb_vector_size(&messages) != 0) {
      print_diagnostics(c, &messages);
      (void)STEP_FAIL(c, jh_span("the build preflight stopped the build"));
      if (c->options->upload)
        c->e.failure->exit_code = 6;
    }
  }
  jh_list_destroy(&messages);
  return cc_ok(c);
}

/* cmake --build of the plan; on a failure the diagnostics of the linker
 * messages in the end of its output. */
static bool run_build(jh_compile_ctx_t *c, jb_json_tree_view_t config,
                      jb_json_tree_view_t plan) {
  jb_string_t output = {0};
  jb_vector_t messages = {0};
  int code = -1;
  if (!cc_storage(c, jb_string_init(&output, jb_heap_allocator())) ||
      !esp_list_init(&c->e, &messages))
    goto done;
  if (run_step(c, plan, "build", "buildEnvironment", &output, &code) &&
      code != 0) {
    const jb_json_span_t text = jh_string_span(&output);
    const size_t start = esp_tail(text, CAPTURE_LIMIT);
    diagnose(c, (jb_json_span_t){text.data + start, text.length - start},
             cc_display_name(c, config), &messages);
    if (cc_ok(c))
      print_diagnostics(c, &messages);
    (void)step_code(c, "build", code);
  }
done:
  jh_list_destroy(&messages);
  jb_string_destroy(&output);
  return cc_ok(c);
}

/* ---- Publication ---- */

/* The size limit of one published artifact. */
#define ARTIFACT_LIMIT ((size_t)1024 * 1024 * 1024)

static bool sync_fail(jh_compile_ctx_t *c, const char *what, const char *path,
                      hal_status_t status) {
  return status == HAL_ENOMEM
             ? cc_storage(c, status)
             : STEP_FAIL(c,
                         jh_span("failed to synchronize firmware artifacts: "),
                         jh_span(what), jh_span(path), jh_span(": "),
                         jh_span(hal_status_to_string(status)));
}

/* Use the compare-and-write API on a withdrawn artifact when the build did
 * not publish a new copy. Identical content keeps its timestamp, and only
 * the verified content is renamed back into the public directory. */
static bool copy_artifact(jh_compile_ctx_t *c, const jb_file_data_t *data,
                          const char *destination, const char *previous) {
  jh_failure_t error;
  jh_failure_init(&error);
  bool changed = false;
  const bool use_previous =
      previous != NULL && esp_is_file(previous) && !esp_is_file(destination);
  const char *output = use_previous ? previous : destination;
  if (jh_project_build_write(
          output, (jb_json_span_t){(const char *)data->data, data->length},
          &changed, &error) != HAL_OK)
    (void)sync_fail(c, "cannot write ", destination, error.status);
  if (cc_ok(c) && use_previous) {
    const hal_status_t renamed = jb_fs_rename(previous, destination);
    if (renamed != HAL_OK)
      (void)sync_fail(c, "cannot publish ", destination, renamed);
  }
  jh_failure_destroy(&error);
  return cc_ok(c);
}

static hal_status_t read_artifact(jh_compile_ctx_t *c, const char *source,
                                  uint32_t family, jb_file_data_t *data) {
  if (!family)
    return jb_file_read(source, ARTIFACT_LIMIT, data);
  const hal_status_t status =
      jh_bootsel_firmware(source, family, data, c->e.failure);
  if (status != HAL_OK)
    c->e.failure->exit_code = BUILD_FAILED;
  return status;
}

/* Check the image before publishing any file. Publish the exact snapshot
 * checked here, including when Ninja found no work to do. */
static void publish_files(jh_compile_ctx_t *c, const jb_vector_t *sources,
                          const jb_vector_t *names, const char *artifacts,
                          const char *saved, const char *tree,
                          uint32_t family) {
  jb_file_data_t uf2 = {0};
  if (family) {
    const char *path = esp_join(&c->e, tree, "firmware.uf2");
    if (!cc_ok(c) || read_artifact(c, path, family, &uf2) != HAL_OK)
      return;
  }
  for (size_t i = 0; i < jb_vector_size(sources) && cc_ok(c); ++i) {
    const char *source = esp_at(sources, i);
    const char *name = esp_at(names, i);
    const char *destination = esp_join(&c->e, artifacts, name);
    const char *previous = saved != NULL ? esp_join(&c->e, saved, name) : NULL;
    if (!cc_ok(c) || cc_same_path(esp_resolve(&c->e, source, c->base),
                                  esp_resolve(&c->e, destination, c->base)))
      continue;
    jb_file_data_t data = {0};
    const bool verified = family && !strcmp(name, "firmware.uf2");
    const hal_status_t status =
        verified ? HAL_OK : jb_file_read(source, ARTIFACT_LIMIT, &data);
    if (status == HAL_OK)
      (void)copy_artifact(c, verified ? &uf2 : &data, destination, previous);
    else
      (void)sync_fail(c, "cannot read ", source, status);
    jb_file_release(&data);
  }
  jb_file_release(&uf2);
}

/* synchronize_cmake_firmware_artifacts: every published file of the plan
 * comes from the CMake tree (firmware.map also as firmware.elf.map), also
 * after a build that changed nothing; a UF2 or OTA image the plan does not
 * publish leaves the artifact directory. */
static bool publish(jh_compile_ctx_t *c, jb_json_tree_view_t config,
                    jb_json_tree_view_t plan, const char *saved) {
  const char *tree = plan_text(c, plan, "cmakeBuildDir");
  const char *artifacts = plan_text(c, plan, "artifactDir");
  const jb_json_tree_view_t published = cc_get(plan, "artifacts");
  const jb_json_tree_view_t target = cc_get(config, "target");
  jb_vector_t sources = {0}, names = {0};
  if (!esp_list_init(&c->e, &sources) || !esp_list_init(&c->e, &names))
    goto done;
  for (size_t i = 0; i < jh_json_count(published) && cc_ok(c); ++i) {
    const char *name = cc_str(c, jh_json_item(published, i));
    if (name == NULL)
      continue;
    const char *candidates[] = {
        name, strcmp(name, "firmware.map") == 0 ? "firmware.elf.map" : NULL};
    const char *source = NULL;
    for (size_t k = 0; k < COUNTOF(candidates) && source == NULL; ++k) {
      const char *path =
          candidates[k] != NULL ? esp_join(&c->e, tree, candidates[k]) : NULL;
      if (path != NULL && esp_is_file(path))
        source = path;
    }
    if (source == NULL) {
      (void)STEP_FAIL(c, jh_span("successful "),
                      jh_span(cc_truthy(target) ? cc_pystr(c, target) : ""),
                      jh_span(" build omitted "), jh_span(name),
                      jh_span(" in "), jh_span(tree));
      goto done;
    }
    (void)esp_push(&c->e, &sources, jh_span(source));
    (void)esp_push(&c->e, &names, jh_span(name));
  }
  if (cc_ok(c))
    publish_files(c, &sources, &names, artifacts, saved, tree,
                  jh_bootsel_family(cc_str(c, target)));
  static const char *const optional[] = {"firmware.uf2", "firmware.ota"};
  for (size_t i = 0; i < COUNTOF(optional) && cc_ok(c); ++i) {
    const char *stale = esp_join(&c->e, artifacts, optional[i]);
    if (!jh_list_contains(&names, jh_span(optional[i])) && cc_ok(c) &&
        esp_is_file(stale)) {
      const hal_status_t status = jb_fs_remove(stale, false);
      if (status != HAL_OK)
        (void)sync_fail(c, "cannot remove ", stale, status);
    }
  }
done:
  jh_list_destroy(&names);
  jh_list_destroy(&sources);
  return cc_ok(c);
}

static bool wanted(const char *directory) {
  return directory != NULL && directory[0] != '\0';
}

/* Keep the spelling of the source basename (including symbolic links).
 * A drive-relative Windows path uses that drive's working directory. */
static const char *image_path(jh_compile_ctx_t *c, const char *path) {
  path = esp_expand_user(&c->e, path);
  jb_string_t joined = {0};
  hal_status_t status = jb_string_init(&joined, jb_heap_allocator());
#ifdef _WIN32
  if (status == HAL_OK && path[0] && path[1] == ':' &&
      !jh_build_separator(path[2])) {
    if (c->base[0] && c->base[1] == ':' &&
        jh_ascii_to_upper(c->base[0]) == jh_ascii_to_upper(path[0])) {
      path = path[2] ? path + 2 : ".";
    } else {
      wchar_t *wide = NULL;
      status = jh_win_wide_path(path, &wide);
      wchar_t *full = status == HAL_OK ? _wfullpath(NULL, wide, 0) : NULL;
      if (status == HAL_OK)
        status = full ? jh_win_utf8_text(full, &joined) : HAL_EIO;
      free(full);
      free(wide);
    }
  }
#endif
  if (status == HAL_OK && !joined.length)
    status = jh_unresolved_path(path, c->base, &joined, c->e.failure);
  const char *result =
      cc_storage(c, status) ? CC_TEXT(c, jh_string_span(&joined)) : "";
  jb_string_destroy(&joined);
  return result;
}

typedef struct {
  const char *kind, *source, *directory, *destination;
  char **out;
  uint32_t family;
} image_copy_t;

/* Both final files may still be missing. Compare their existing directories
 * by identity and their final components using the platform's name rules. */
static bool image_alias(jh_compile_ctx_t *c, const char *left,
                        const char *right) {
  bool same = false;
  hal_status_t status = jb_fs_equivalent(left, right, &same);
  if (status == HAL_OK)
    return same;
  if (status != HAL_ENOENT) {
    (void)sync_fail(c, "cannot compare ", left, status);
    return false;
  }
  const char *a = esp_parent(&c->e, left), *b = esp_parent(&c->e, right);
  if (!cc_ok(c))
    return false;
  status = jb_fs_equivalent(a, b, &same);
  if (status == HAL_ENOENT)
    return false;
  if (status != HAL_OK) {
    (void)sync_fail(c, "cannot compare ", a, status);
    return false;
  }
  if (!same)
    return false;
#ifdef _WIN32
  wchar_t *x = NULL, *y = NULL;
  status = jh_win_wide_path(esp_name(left), &x);
  if (status == HAL_OK)
    status = jh_win_wide_path(esp_name(right), &y);
  const int compared =
      status == HAL_OK ? CompareStringOrdinal(x, -1, y, -1, TRUE) : 0;
  if (status == HAL_OK && !compared)
    status = HAL_EIO;
  free(x);
  free(y);
  return cc_storage(c, status) && compared == CSTR_EQUAL;
#else
  return strcmp(esp_name(left), esp_name(right)) == 0;
#endif
}

static bool check_copy_directory(jh_compile_ctx_t *c, jb_json_tree_view_t plan,
                                 const char *dir) {
  if (!cc_ok(c))
    return false;
  if (!esp_is_dir(dir))
    return STEP_FAIL(c,
                     jh_span("artifact copy requires an existing directory: "),
                     jh_span(dir));
  const jb_json_tree_view_t project = cc_get(plan, "projectBuildDirs");
  const char *roots[] = {
      plan_text(c, plan, "artifactDir"),  plan_text(c, plan, "cmakeBuildDir"),
      plan_text(c, project, "artifacts"), plan_text(c, project, "cmake"),
      plan_text(c, project, "variants"),  plan_text(c, project, "neutral")};
  for (size_t i = 0; i < COUNTOF(roots) && cc_ok(c); ++i)
    if (*roots[i] && cc_path_within(c, dir, roots[i]))
      return STEP_FAIL(
          c,
          jh_span("artifact copy directory overlaps the managed build tree: "),
          jh_span(dir));
  return cc_ok(c);
}

static bool prepare_copy(jh_compile_ctx_t *c, jb_json_tree_view_t plan,
                         image_copy_t *image) {
  if (image->source == NULL || !esp_is_file(image->source))
    return STEP_FAIL(c, jh_span(image->kind),
                     jh_span(" artifact not found after the build: "),
                     jh_span(image->source != NULL ? image->source : ""));
  const char *dir = image_path(c, image->directory);
  if (!check_copy_directory(c, plan, dir))
    return false;
  image->destination = esp_join(&c->e, dir, esp_name(image->source));
  return cc_ok(c);
}

static bool distinct_image(jh_compile_ctx_t *c, const char *destination,
                           const char *other) {
  if (image_alias(c, destination, other))
    return STEP_FAIL(c, jh_span("artifact copy path overlaps another image: "),
                     jh_span(destination), jh_span(" and "), jh_span(other));
  return cc_ok(c);
}

typedef struct {
  const char *backup;
  bool original, changed;
} copy_rollback_t;

/* Reserve a sibling on the destination filesystem. A failed restoration
 * leaves the original at this named path for recovery by the caller. */
static hal_status_t backup_copy(jh_compile_ctx_t *c, const char *destination,
                                const char *other, copy_rollback_t *undo) {
#ifdef _WIN32
  /* MoveFileExW can rename a read-only source to the backup. Replacing the
   * original in place would fail even when its directory is writable. */
  wchar_t *target = NULL;
  const hal_status_t converted = jh_win_wide_path(destination, &target);
  if (converted != HAL_OK)
    return converted;
  const DWORD attributes = GetFileAttributesW(target);
  free(target);
  if (attributes == INVALID_FILE_ATTRIBUTES)
    return HAL_EIO;
  if (attributes & FILE_ATTRIBUTE_READONLY)
    return HAL_EPERM;
#endif
  const char *parent = esp_parent(&c->e, destination);
  for (unsigned i = 0; i < 1024 && cc_ok(c); ++i) {
    char name[64];
    snprintf(name, sizeof name, ".jh-copy-%" PRIu32 "-%u.bak", jh_process_id(),
             i);
    const char *path = esp_join(&c->e, parent, name);
    if (image_alias(c, path, other))
      continue;
    if (!cc_ok(c))
      return c->e.failure->status;
#ifdef _WIN32
    wchar_t *wide = NULL;
    hal_status_t status = jh_win_wide_path(path, &wide);
    if (status != HAL_OK)
      return status;
    HANDLE slot = CreateFileW(wide, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    const DWORD error = GetLastError();
    free(wide);
    if (slot == INVALID_HANDLE_VALUE) {
      if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS)
        continue;
      return error == ERROR_ACCESS_DENIED ? HAL_EPERM : HAL_EIO;
    }
    undo->backup = path;
    if (!CloseHandle(slot))
      return HAL_EIO;
#else
    FILE *slot = fopen(path, "wbx");
    const int error = errno;
    if (!slot) {
      if (error == EEXIST)
        continue;
      return error == EACCES ? HAL_EPERM : HAL_EIO;
    }
    undo->backup = path;
    if (fclose(slot) != 0)
      return HAL_EIO;
#endif
    const hal_status_t moved = jb_fs_rename(destination, path);
    undo->original = moved == HAL_OK;
    return moved;
  }
  return cc_ok(c) ? HAL_EEXIST : c->e.failure->status;
}

/* Begin the replacement while the original is still there so the writer
 * retains its permissions. A byte-identical copy keeps the original inode. */
static hal_status_t write_paired_copy(jh_compile_ctx_t *c, const char *path,
                                      const char *other,
                                      const jb_file_data_t *data,
                                      copy_rollback_t *undo) {
  bool differs = false;
  hal_status_t status =
      jb_file_write_atomic(path, data->data, data->length, true, &differs);
  if (status != HAL_OK || !differs)
    return status;
  jb_fs_info_t info = {0};
  status = jb_fs_status(path, false, &info);
  const bool exists = status == HAL_OK;
  if (!exists && status != HAL_ENOENT)
    return status;
  jb_file_writer_t *writer = NULL;
  status = jb_file_writer_begin(path, data->length, &writer);
  if (status == HAL_OK)
    status = jb_file_writer_write(writer, data->data, data->length);
  if (status == HAL_OK && exists)
    status = backup_copy(c, path, other, undo);
  if (status == HAL_OK)
    return jb_file_writer_commit(&writer, &undo->changed);
  const hal_status_t aborted = jb_file_writer_abort(&writer);
  if (aborted != HAL_OK) {
    (void)sync_fail(c, "cannot discard staged copy for ", path, aborted);
    return aborted;
  }
  return status;
}

static void finish_copy(jh_compile_ctx_t *c, const char *path,
                        copy_rollback_t *undo, bool success) {
  hal_status_t status = HAL_OK;
  if (!success && undo->original)
    status = jb_fs_rename(undo->backup, path);
  else {
    if (!success && undo->changed)
      status = jb_fs_remove(path, false);
    if (status == HAL_OK && undo->backup)
      status = jb_fs_remove(undo->backup, false);
  }
  if (status != HAL_OK)
    (void)jh_fail(c->e.failure, status, BUILD_FAILED,
                  JH_PARTS(jh_span("cannot recover or clean up image copy "),
                           jh_span(undo->backup ? undo->backup : path),
                           jh_span(": "),
                           jh_span(hal_status_to_string(status))));
}

static bool write_image(jh_compile_ctx_t *c, const image_copy_t *image,
                        uint64_t expected_size, const char *expected_sha256,
                        const char *other, copy_rollback_t *undo) {
  jb_file_data_t data = {0};
  hal_status_t status = read_artifact(c, image->source, image->family, &data);
  if (status == HAL_OK && expected_sha256) {
    char digest[65];
    jh_sha256_data_hex(data.data, data.length, digest);
    if (data.length != expected_size || strcmp(digest, expected_sha256) != 0) {
      jb_file_release(&data);
      return STEP_FAIL(c,
                       jh_span("application binary differs from the ESP-IDF "
                               "artifact manifest: "),
                       jh_span(image->source));
    }
  }
  bool changed = false;
  const size_t length = strlen(image->destination);
  char *result = NULL;
  if (status == HAL_OK) {
    result = malloc(length + 1);
    if (!result)
      status = HAL_ENOMEM;
    else if (undo)
      status = write_paired_copy(c, image->destination, other, &data, undo);
    else
      status = jb_file_write_atomic(image->destination, data.data, data.length,
                                    false, &changed);
  }
  jb_file_release(&data);
  if (status != HAL_OK) {
    free(result);
    return status == HAL_ENOMEM
               ? cc_storage(c, status)
               : STEP_FAIL(c, jh_span("cannot copy the "), jh_span(image->kind),
                           jh_span(" artifact "), jh_span(image->source),
                           jh_span(" to "), jh_span(image->destination),
                           jh_span(": "),
                           jh_span(hal_status_to_string(status)));
  }
  memcpy(result, image->destination, length + 1);
  *image->out = result;
  return true;
}

static bool keep_esp_application(jh_compile_ctx_t *c, jb_json_tree_view_t plan,
                                 const char *source, const char *directory,
                                 char **out, uint64_t expected_size,
                                 const char *expected_sha256) {
  image_copy_t copy = {"OTA", source, directory, NULL, out, 0};
  return prepare_copy(c, plan, &copy) &&
         distinct_image(c, copy.destination, copy.source) &&
         write_image(c, &copy, expected_size, expected_sha256, NULL, NULL);
}

static const char *configured_image(jh_compile_ctx_t *c,
                                    jb_json_tree_view_t config,
                                    const char *key) {
  const jb_json_tree_view_t value = cc_get(cc_get(config, "artifacts"), key);
  return cc_truthy(value) ? image_path(c, cc_pystr(c, value)) : NULL;
}

/* A custom file inside a managed build tree must be produced by this build.
 * Keep its old bytes beside it until the build has actually replaced it.
 * The deterministic location also recovers the original after interruption. */
typedef struct {
  const char *path, *directory, *backup;
  bool held;
} held_image_t;

static hal_status_t restore_generated(const held_image_t *image) {
  jb_fs_info_t output = {0};
  if (jb_fs_status(image->path, false, &output) == HAL_OK &&
      output.kind == JB_FS_LINK) {
    /* A failed producer can leave a link in place of its output. Remove the
     * link itself before restoring the regular file that was held aside. */
    const hal_status_t removed = jb_fs_remove(image->path, false);
    if (removed != HAL_OK && removed != HAL_ENOENT)
      return removed;
  }
  return jb_fs_rename(image->backup, image->path);
}

static bool hold_generated(jh_compile_ctx_t *c, const char *path,
                           const char *slot, held_image_t *image) {
  image->path = path;
  image->directory = esp_join(&c->e, esp_parent(&c->e, path), slot);
  image->backup = esp_join(&c->e, image->directory, esp_name(path));
  if (!cc_ok(c))
    return false;
  hal_status_t status = HAL_OK;
  if (esp_is_file(image->backup))
    status = restore_generated(image);
  if (status == HAL_OK && !esp_is_file(path))
    return true;
  if (status == HAL_OK)
    status = jb_fs_mkdir(image->directory, true);
  if (status == HAL_OK)
    status = jb_fs_rename(path, image->backup);
  image->held = status == HAL_OK;
  return image->held || sync_fail(c, "cannot withdraw ", path, status);
}

static void finish_generated(jh_compile_ctx_t *c, held_image_t *image,
                             bool published) {
  if (!image->held)
    return;
  hal_status_t status = published && esp_is_file(image->path)
                            ? jb_fs_remove(image->backup, false)
                            : restore_generated(image);
  if (status == HAL_OK)
    status = jb_fs_remove(image->directory, false);
  if (status != HAL_OK) {
    (void)jh_fail(
        c->e.failure, status, BUILD_FAILED,
        JH_PARTS(jh_span("cannot recover or clean up withdrawn image "),
                 jh_span(image->backup), jh_span(": "),
                 jh_span(hal_status_to_string(status))));
  }
}

/* A CMake project may emit its database in the artifact directory during
 * configuration or through its build target. Withdraw the old publication
 * before either phase if it would otherwise be mistaken for this output. */
static bool hold_direct_database(jh_compile_ctx_t *c, jb_json_tree_view_t plan,
                                 const char *tree, held_image_t *previous,
                                 bool *direct) {
  const char *destination = plan_text(c, plan, "compileDatabase");
  const char *artifacts = plan_text(c, plan, "artifactDir");
  const char *fallback = esp_join(&c->e, artifacts, "compile_commands.json");
  const char *raw = esp_join(&c->e, tree, "compile_commands.json");
  if (cc_ok(c) && cc_same_path(destination, fallback) &&
      !image_alias(c, destination, raw) && cc_ok(c))
    *direct = hold_generated(c, destination, ".jh-previous-database", previous);
  return cc_ok(c);
}

/* The regular firmware files are already checked by publish. Their sources
 * in the CMake tree are the build system's incremental outputs. */
static bool hold_custom_images(jh_compile_ctx_t *c, jb_json_tree_view_t config,
                               jb_json_tree_view_t plan, held_image_t held[3]) {
  const char *artifacts = plan_text(c, plan, "artifactDir");
  const char *tree = plan_text(c, plan, "cmakeBuildDir");
  const char *keys[] = {"uf2", "ota"};
  const char *options[] = {c->options->uf2_copy, c->options->ota_copy};
  for (size_t i = 0; i < COUNTOF(keys) && cc_ok(c); ++i) {
    if (!wanted(options[i]))
      continue;
    const char *source = configured_image(c, config, keys[i]);
    if (source == NULL)
      continue;
    const char *path = esp_resolve(&c->e, source, c->base);
    if (!cc_path_within(c, path, artifacts) && !cc_path_within(c, path, tree))
      continue;
    const jb_json_tree_view_t published = cc_get(plan, "artifacts");
    const char *basename = esp_name(path);
    bool standard = false;
    for (size_t k = 0; k < jh_json_count(published) && !standard && cc_ok(c);
         ++k) {
      const char *name = cc_str(c, jh_json_item(published, k));
      if (name && cc_same_path(name, basename)) {
        const char *parent = esp_parent(&c->e, path);
        standard =
            image_alias(c, parent, tree) || image_alias(c, parent, artifacts);
      }
    }
    if (!standard && cc_ok(c) &&
        !hold_generated(c, path,
                        i == 0 ? ".jh-previous-uf2" : ".jh-previous-ota",
                        &held[i]))
      return false;
  }
  return cc_ok(c);
}

/* CMake may attach a custom image to POST_BUILD without listing it as an
 * OUTPUT. If the normal build did no work, relink firmware once so that its
 * producer can run. Never send an abandoned image if the rule went away. */
static bool retry_custom_images(jh_compile_ctx_t *c, jb_json_tree_view_t config,
                                jb_json_tree_view_t plan,
                                held_image_t held[3]) {
  if ((!held[0].held || esp_is_file(held[0].path)) &&
      (!held[1].held || esp_is_file(held[1].path)))
    return true;
  const char *elf =
      esp_join(&c->e, plan_text(c, plan, "cmakeBuildDir"), "firmware.elf");
  if (!cc_ok(c) || !esp_is_file(elf))
    return cc_ok(c);
  return hold_generated(c, elf, ".jh-previous-elf", &held[2]) &&
         run_build(c, config, plan);
}

typedef struct {
  jh_compile_ctx_t *c;
  const char *directory, *nested, *direct, *cmake_variants, *cmake_neutral;
  size_t depth, matches, direct_matches;
} ota_search_t;

/* Path.rglob("*.ota") skips directory links and find_ota excludes signed
 * containers. The build lock temporarily keeps old images in .jh-withdrawn. */
static hal_status_t ota_entry(void *context, const char *name,
                              const jb_fs_info_t *info) {
  ota_search_t *s = context;
  if (info->kind == JB_FS_DIRECTORY) {
    if (!strcmp(name, ".jh-withdrawn") || !strcmp(name, ".jh-previous-uf2") ||
        !strcmp(name, ".jh-previous-ota") || !strcmp(name, ".jh-previous-elf"))
      return HAL_OK;
    const char *parent = s->directory;
    const char *child = esp_join(&s->c->e, parent, name);
    const bool variants = cc_same_path(name, "variants");
    const bool neutral = cc_same_path(name, "neutral_identity");
    if ((variants || neutral) &&
        (!s->depth ||
         (variants && cc_path_within(s->c, child, s->cmake_variants)) ||
         (neutral && *s->cmake_neutral &&
          cc_path_within(s->c, child, s->cmake_neutral))))
      return HAL_OK;
    s->directory = child;
    ++s->depth;
    hal_status_t status = cc_ok(s->c)
                              ? jb_fs_list_utf8(s->directory, ota_entry, s)
                              : s->c->e.failure->status;
    --s->depth;
    s->directory = parent;
    return status;
  }
  const size_t length = strlen(name);
  if (length < 4 || !cc_same_path(name + length - 4, ".ota") ||
      (length >= 11 && !strcmp(name + length - 11, ".signed.ota")))
    return HAL_OK;
  const char *path = esp_join(&s->c->e, s->directory, name);
  if (!cc_ok(s->c))
    return s->c->e.failure->status;
  if (info->kind == JB_FS_REGULAR ||
      (info->kind == JB_FS_LINK && esp_is_file(path))) {
    s->nested = path;
    ++s->matches;
    if (!s->depth) {
      s->direct = path;
      ++s->direct_matches;
    }
  }
  return HAL_OK;
}

static const char *ota_fallback(jh_compile_ctx_t *c, jb_json_tree_view_t plan,
                                const char *directory) {
  const jb_json_tree_view_t project = cc_get(plan, "projectBuildDirs");
  ota_search_t search = {.c = c,
                         .directory = directory,
                         .cmake_variants = plan_text(c, project, "variants"),
                         .cmake_neutral = plan_text(c, project, "neutral")};
  const hal_status_t status = jb_fs_list_utf8(directory, ota_entry, &search);
  if (status != HAL_OK)
    (void)sync_fail(c, "cannot list ", directory, status);
  if (search.matches == 1)
    return search.nested;
  if (search.direct_matches == 1)
    return search.direct;
  if (search.matches)
    (void)STEP_FAIL(c, jh_span("multiple OTA artifacts found in "),
                    jh_span(directory));
  return esp_join(&c->e, directory, "firmware.ota");
}

static bool keep_images(jh_compile_ctx_t *c, jb_json_tree_view_t config,
                        jb_json_tree_view_t plan, jh_compile_t *compile) {
  image_copy_t images[] = {
      {"UF2", NULL, c->options->uf2_copy, NULL, &compile->uf2,
       jh_bootsel_family(plan_text(c, config, "target"))},
      {"OTA", NULL, c->options->ota_copy, NULL, &compile->ota, 0}};
  const char *directory = plan_text(c, plan, "artifactDir");
  for (size_t i = 0; i < COUNTOF(images) && cc_ok(c); ++i) {
    image_copy_t *image = &images[i];
    if (!wanted(image->directory))
      continue;
    image->source = configured_image(c, config, i == 0 ? "uf2" : "ota");
    if (image->source == NULL)
      image->source = i == 0 ? esp_join(&c->e, directory, "firmware.uf2")
                             : ota_fallback(c, plan, directory);
    if (!cc_ok(c) || !prepare_copy(c, plan, image))
      return false;
  }
  for (size_t i = 0; i < COUNTOF(images) && cc_ok(c); ++i) {
    if (!images[i].destination)
      continue;
    for (size_t k = 0; k < COUNTOF(images); ++k) {
      if (!images[k].destination)
        continue;
      if (!distinct_image(c, images[i].destination, images[k].source) ||
          (k < i &&
           !distinct_image(c, images[i].destination, images[k].destination)))
        return false;
    }
  }
  copy_rollback_t undo[COUNTOF(images)] = {0};
  const bool pair = images[0].destination && images[1].destination;
  for (size_t i = 0; i < COUNTOF(images) && cc_ok(c); ++i)
    if (images[i].destination)
      (void)write_image(c, &images[i], 0, NULL, images[1 - i].destination,
                        pair ? &undo[i] : NULL);
  const bool success = cc_ok(c);
  for (size_t i = COUNTOF(images); pair && i-- > 0;) {
    finish_copy(c, images[i].destination, &undo[i], success);
    if (!success) {
      free(*images[i].out);
      *images[i].out = NULL;
    }
  }
  return cc_ok(c);
}

/* ---- Entry ---- */

/* A project runner takes the arguments after "jh esp flash --root <root>".
 * The native backend checks the manifest digest and the USB identity again. */
static void flash_esp(jh_compile_ctx_t *c, jb_json_tree_view_t config,
                      jb_json_tree_view_t plan, char sha256[65],
                      const char *port) {
  const char *runner = plan_text(c, plan, "flashRunner");
  if (!*runner) {
    (void)run_esp(c, config, plan, sha256, c->options->upload);
    return;
  }
  const jb_json_tree_view_t flash = cc_get(plan, "flash");
  jb_json_tree_t *argv = cc_array(c), *extension = cc_object(c);
  cc_append_text(c, argv, plan_text(c, plan, "flashPython"));
  cc_append_text(c, argv, runner);
  cc_append_text(c, argv, "flash");
  for (size_t i = 5; i < jh_json_count(flash) && cc_ok(c); ++i)
    cc_append(c, argv, jh_json_item(flash, i));
  cc_append_text(c, argv, "--port");
  cc_append_text(c, argv, port);
  cc_set(c, extension, "flash", cc_root(argv));
  cc_set(c, extension, "verbose", cc_get(plan, "verbose"));
  int code = -1;
  if (cc_ok(c) &&
      run_step(c, cc_root(extension), "flash", "buildEnvironment", NULL,
               &code) &&
      code != 0)
    (void)STEP_FAIL(c, jh_span("project flash runner failed"));
  jb_json_tree_destroy(extension);
  jb_json_tree_destroy(argv);
}

static void transfer(jh_compile_ctx_t *c, jb_json_tree_view_t config,
                     jb_json_tree_view_t plan, char *sha256) {
  const jh_compile_upload_t *upload = c->options->upload;
  const char *port = upload->prepare(upload->context, config);
  if (!port || !cc_ok(c)) {
    if (cc_ok(c))
      (void)jh_fail_text(c->e.failure, HAL_ECONFIG, 4,
                         "upload canceled by project check");
    return;
  }
  if (sha256)
    flash_esp(c, config, plan, sha256, port);
  else if (run_build(c, config, plan))
    (void)cc_memory_overview(c, plan_text(c, plan, "cmakeBuildDir"),
                             cc_str(c, cc_get(plan, "objdump")));
  if (!cc_ok(c) && c->e.failure->exit_code != 130 &&
      c->e.failure->exit_code != 4)
    c->e.failure->exit_code = 6;
}

static void report_firmware(jh_compile_ctx_t *c, jb_json_tree_view_t config,
                            jb_json_tree_view_t plan, bool build,
                            bool published) {
  if (!build || c->options->compile_db || !cc_ok(c))
    return;
  const char *target = plan_text(c, config, "target");
  const char *board = plan_text(c, config, "board");
  const char *cpu = plan_text(c, plan, "cpuArchName");
  const char *platform = plan_text(c, plan, "uf2Platform");
  const uint32_t family = published ? jh_bootsel_family(target) : 0;
  if (!cc_ok(c) || !*cpu)
    return;
  FILE *log = c->e.log;
  bool failed = fprintf(log, "Firmware: %s / %s | %s", target, board, cpu) < 0;
  if (family)
    failed |= fprintf(log, " | UF2 family verified: %s (0x%08" PRIx32 ")",
                      platform, family) < 0;
  if (failed || fputc('\n', log) == EOF || fflush(log) != 0)
    (void)jh_fail_text(c->e.failure, HAL_EIO, 3, "cannot write the log");
}

static hal_status_t run(const jh_compile_options_t *options,
                        jh_compile_t *compile, jh_failure_t *failure,
                        bool build) {
  if (options == NULL || compile == NULL || failure == NULL ||
      options->root == NULL || options->base == NULL ||
      compile->config == NULL || compile->plan == NULL ||
      (options->upload &&
       (!build || !options->upload->prepare || options->compile_db ||
        wanted(options->uf2_copy) || wanted(options->ota_copy))))
    return jh_fail_arguments(failure);
  jh_compile_ctx_t c = {0};
  static const jb_vector_t empty_list = {0};
  c.esp_options.root = options->root;
  c.esp_options.base = options->base;
  c.esp_options.sources = &empty_list;
  c.esp_options.canceled = options->canceled;
  c.esp_options.cancel_context = options->cancel_context;
  c.e.options = &c.esp_options;
  c.e.failure = failure;
  /* The log stream of the echo and of the child's stdout (esp_process). */
  c.e.log = options->log != NULL ? options->log : stdout;
  c.options = options;
  c.base = options->base;
  jh_board_registry_init(&c.e.boards);
  jh_feature_registry_init(&c.e.features);
  jh_hardware_registry_init(&c.e.hardware);
  jb_json_tree_view_t config = cc_root(compile->config);
  jb_json_tree_view_t plan = cc_root(compile->plan);
  jb_file_lock_t *lock = NULL;
  jh_process_directory_lock_t *project_lock = NULL;
  const char *saved = NULL;
  held_image_t held[3] = {0};
  held_image_t previous_database = {0};
  bool direct_database = false, database_published = false;
  bool project_runner = false;
  bool published = false;
  bool waited = false;
  bool waited_project = false;
  int code = -1;
  if (esp_list_init(&c.e, &c.e.strings)) {
    const char *project = plan_text(&c, config, "_projectDir");
    const hal_status_t guard =
        cc_ok(&c)
            ? jh_process_lock_directory_mode(
                  project, true, options->canceled, options->cancel_context,
                  &waited_project, stderr, &project_lock)
            : failure->status;
    if (guard != HAL_OK)
      (void)jh_fail(failure, guard, guard == HAL_ECANCELED ? 130 : 5,
                    JH_PARTS(jh_span("cannot lock project "), jh_span(project),
                             jh_span(": "),
                             jh_span(jh_process_lock_reason(guard))));
    if (waited_project && cc_ok(&c))
      (void)replan(&c, compile, &config, &plan, "project", project);
    const char *toolchain = cc_str(&c, cc_get(plan, "toolchain"));
    const bool esp = toolchain != NULL && strcmp(toolchain, "esp-idf") == 0;
    if (!cc_ok(&c)) {
      /* The failure of the project lock or of the new plan stands. */
    } else if ((!esp || !build) &&
               (toolchain == NULL || strcmp(toolchain, "cmake") != 0))
      (void)jh_fail_text(
          failure, HAL_EUNSUPPORTED, 2,
          build ? "unsupported firmware build toolchain"
                : "--configure-only applies to CMake projects; an ESP-IDF "
                  "project configures in jh esp build");
    else if (wanted(options->uf2_copy) &&
             (esp || !build || options->compile_db))
      (void)jh_fail_text(failure, HAL_EUNSUPPORTED, 2,
                         "--uf2-copy applies to the firmware build of a "
                         "CMake project");
    else if (wanted(options->ota_copy) && (!build || options->compile_db))
      (void)jh_fail_text(failure, HAL_EUNSUPPORTED, 2,
                         "--ota-copy applies to a firmware build");
    else if (cc_ok(&c) && lock_build(&c, plan, &lock, &waited) &&
             (!waited || replan(&c, compile, &config, &plan, "build",
                                plan_text(&c, plan, "lockFile"))) &&
             (!wanted(options->uf2_copy) ||
              check_copy_directory(&c, plan,
                                   image_path(&c, options->uf2_copy))) &&
             (!wanted(options->ota_copy) ||
              check_copy_directory(&c, plan,
                                   image_path(&c, options->ota_copy)))) {
      const char *tree = plan_text(&c, plan, "cmakeBuildDir");
      if (esp) {
        const char *database = NULL;
        esp_ota_image_t application = {0};
        if (check_preflight(&c, plan) &&
            run_esp(&c, config, plan, compile->esp_flash_manifest_sha256,
                    NULL) &&
            validate_esp_manifest(&c, config, plan,
                                  compile->esp_flash_manifest_sha256, &database,
                                  &application)) {
          if (options->upload) {
            project_runner = cc_has(plan, "flashRunner");
            if (!project_runner)
              transfer(&c, config, plan, compile->esp_flash_manifest_sha256);
          } else if (options->compile_db)
            (void)publish_compile_database(&c, plan, database, false);
          else if (wanted(options->ota_copy) &&
                   keep_esp_application(&c, plan, application.path,
                                        options->ota_copy, &compile->ota,
                                        application.size, application.sha256))
            memcpy(compile->ota_sha256, application.sha256,
                   sizeof compile->ota_sha256);
        }
      } else if ((!build || options->compile_db ||
                  ((options->upload || invalidate(&c, plan, &saved)) &&
                   check_preflight(&c, plan))) &&
                 reset_cache(&c, plan, tree) &&
                 (!build || options->compile_db || options->upload ||
                  hold_custom_images(&c, config, plan, held)) &&
                 (!build || !options->compile_db ||
                  hold_direct_database(&c, plan, tree, &previous_database,
                                       &direct_database)) &&
                 run_step(&c, plan, "configure", "configureEnvironment", NULL,
                          &code) &&
                 step_code(&c, "configure", code) &&
                 record_keys(&c, plan, tree) && build) {
        if (options->upload)
          transfer(&c, config, plan, NULL);
        else if (options->compile_db) {
          if (run_build(&c, config, plan))
            database_published =
                publish_compile_database(&c, plan, NULL, direct_database);
        } else if (run_build(&c, config, plan) &&
                   retry_custom_images(&c, config, plan, held) &&
                   publish(&c, config, plan, saved)) {
          published = true;
          if (keep_images(&c, config, plan, compile))
            (void)cc_memory_overview(&c, tree,
                                     cc_str(&c, cc_get(plan, "objdump")));
        }
      }
    }
  }
  for (size_t i = 0; i < COUNTOF(held); ++i)
    finish_generated(&c, &held[i], published);
  if (previous_database.held)
    finish_generated(&c, &previous_database, database_published);
  else if (direct_database && !database_published) {
    const hal_status_t status = jb_fs_remove(previous_database.path, false);
    if (status != HAL_OK && status != HAL_ENOENT)
      (void)sync_fail(&c, "cannot discard failed database output ",
                      previous_database.path, status);
  }
  const hal_status_t cleaned =
      saved != NULL ? jb_fs_remove(saved, true) : HAL_OK;
  if (cleaned != HAL_OK && cleaned != HAL_ENOENT && failure->status == HAL_OK)
    (void)STEP_FAIL(&c, jh_span("cannot remove withdrawn artifacts: "),
                    jh_span(saved), jh_span(": "),
                    jh_span(hal_status_to_string(cleaned)));
  const hal_status_t released = jb_file_lock_release(&lock);
  if (released != HAL_OK && failure->status == HAL_OK)
    (void)STEP_FAIL(&c, jh_span("cannot release the build lock: "),
                    jh_span(hal_status_to_string(released)));
  if (jh_process_unlock_directory(&project_lock) != HAL_OK)
    (void)jh_fail_text(failure, HAL_EIO, 5, "cannot release project lock");
  /* A project script may acquire these locks itself, e.g. via jh esp flash. */
  if (project_runner && cc_ok(&c))
    transfer(&c, config, plan, compile->esp_flash_manifest_sha256);
  report_firmware(&c, config, plan, build, published);
  jh_list_destroy(&c.e.strings);
  jh_hardware_registry_destroy(&c.e.hardware);
  jh_feature_registry_destroy(&c.e.features);
  jh_board_registry_destroy(&c.e.boards);
  return failure->status;
}

hal_status_t jh_compile_configure(const jh_compile_options_t *options,
                                  jh_compile_t *compile,
                                  jh_failure_t *failure) {
  return run(options, compile, failure, false);
}

hal_status_t jh_compile_build(const jh_compile_options_t *options,
                              jh_compile_t *compile, jh_failure_t *failure) {
  if (compile != NULL) {
    free(compile->uf2);
    free(compile->ota);
    compile->uf2 = NULL;
    compile->ota = NULL;
    compile->ota_sha256[0] = '\0';
    compile->esp_flash_manifest_sha256[0] = '\0';
  }
  const hal_status_t status = run(options, compile, failure, true);
  if (status != HAL_OK && compile != NULL)
    compile->esp_flash_manifest_sha256[0] = '\0';
  return status;
}
