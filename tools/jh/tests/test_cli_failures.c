/* Real CLI paths with failed filesystem/configuration calls, and the ESP-IDF
 * artifact manifest checks of jh compile after a backend build that left a
 * prepared artifact directory. The separately compiled command objects
 * redirect only these calls, on Unix and MSVC alike.
 */
/* Keep the serial API declarations ahead of the Windows interface macro. */
#include "jh_serial.h"
#define main tested_main
#define wmain tested_wmain
#include "../src/main.c"
#undef main
#undef wmain
#include "jh_esp_build.h"
#include "jh_json_digest.h"
#include "jh_project_config.h"
#include <jb/filesystem.h>

static enum {
  no_fault,
  read_fault,
  mkdir_fault,
  stat_fault,
  cache_fault
} fault;
static hal_status_t stat_error;
static bool stat_follow, stat_link;
static unsigned hits, failures;
/* The CMake cache that cache_fault removes before the first directory a
 * command creates. */
static const char *race_cache;
/* With esp_stub the ESP-IDF build succeeds without running and leaves the
 * artifact directory to the test. */
static bool esp_stub;
static unsigned esp_builds;
static char esp_manifest_sha256[65];

/* The real CLI and serial selection run with two deterministic COM records.
 * The tests can check the public JSON decisions on hosts without boards. */
static hal_status_t visit_serial_ports(jb_serial_port_fn visit, void *context) {
  const jb_serial_port_info_t board = {.device = "COM8",
                                       .serial_number = "fixture-A"};
  const jb_serial_port_info_t other = {.device = "COM9",
                                       .serial_number = "fixture-B"};
  hal_status_t status = visit(context, &board);
  return status == HAL_OK ? visit(context, &other) : status;
}

static const jh_serial_source_t serial_source = {.platform = JH_SERIAL_WINDOWS,
                                                 .visit = visit_serial_ports};

hal_status_t jh_test_serial_list(const jh_serial_source_t *source,
                                 jb_vector_t *records) {
  return jh_serial_list(source ? source : &serial_source, records);
}

hal_status_t
jh_test_serial_check(const jh_serial_source_t *source, const char *port,
                     const jh_serial_expectation_t *expected, bool available,
                     jb_string_t *resolved, jb_vector_t *records, size_t *index,
                     jh_serial_match_t *match, jh_serial_decision_t *decision) {
  return jh_serial_check(source ? source : &serial_source, port, expected,
                         available, resolved, records, index, match, decision);
}

hal_status_t jh_test_esp_run(const jh_esp_options_t *request,
                             jh_esp_result_t *result, jh_failure_t *failure) {
  if (!esp_stub)
    return jh_esp_run(request, result, failure);
  ++esp_builds;
  memcpy(result->manifest_sha256, esp_manifest_sha256,
         sizeof esp_manifest_sha256);
  return request->action == JH_ESP_ACTION_BUILD ? HAL_OK
                                                : jh_fail_arguments(failure);
}

hal_status_t jh_test_fs_status(const char *path, bool follow,
                               jb_fs_info_t *info) {
  if (fault == stat_fault && jh_span_equal(jh_span_path_stem(jh_span(path)),
                                           jh_span("fault-dependency"))) {
    if (follow == stat_follow) {
      ++hits;
      return stat_error;
    }
    /* Model a link on both hosts without requiring Windows symlink rights. */
    if (stat_link && !follow) {
      const hal_status_t status = jb_fs_status(path, false, info);
      if (status == HAL_OK)
        info->kind = JB_FS_LINK;
      return status;
    }
  }
  return jb_fs_status(path, follow, info);
}

hal_status_t jh_test_fs_mkdir(const char *path, bool parents) {
  if (fault == mkdir_fault) {
    ++hits;
    return HAL_ENOMEM;
  }
  if (fault == cache_fault) {
    fault = no_fault;
    ++hits;
    (void)jb_fs_remove(race_cache, false);
  }
  return jb_fs_mkdir(path, parents);
}

hal_status_t jh_test_config_read(const char *header, const jb_vector_t *defines,
                                 const char *preinclude,
                                 const jh_config_limits_t *limits,
                                 jh_project_config_t *config,
                                 jh_failure_t *failure) {
  if (fault == read_fault) {
    ++hits;
    return jh_fail_coded(failure, HAL_ENOMEM, 4, "JH-CFG-SCOPE",
                         jh_span(header),
                         JH_PARTS(jh_span("cannot read header")));
  }
  return jh_project_config_read(header, defines, preinclude, limits, config,
                                failure);
}

static void expect(bool ok, const char *what) {
  if (!ok) {
    fprintf(stderr, "CLI failure: %s\n", what);
    ++failures;
  }
}

/* dispatch() of one command line in a zeroed ctx, which the caller inspects
 * and then releases with cli_destroy. */
static int cli_dispatch(jh_cli_t *ctx, size_t argc, const char *const *argv) {
  jh_failure_init(&ctx->failure);
  jh_json_location_init(&ctx->location);
  arguments_init(&ctx->args);
  (void)jh_list_init(&ctx->strings);
  (void)jb_vector_init(&ctx->workspace, 1, jb_heap_allocator());
  (void)jb_string_init(&ctx->result, jb_heap_allocator());
  return dispatch(ctx, argc, argv);
}

static void cli_destroy(jh_cli_t *ctx) {
  jb_string_destroy(&ctx->result);
  jb_vector_destroy(&ctx->workspace);
  jh_list_destroy(&ctx->strings);
  arguments_destroy(&ctx->args);
  jh_json_location_destroy(&ctx->location);
  jh_failure_destroy(&ctx->failure);
}

static void expect_read_diagnostic(size_t argc, const char *const *argv) {
  jh_cli_t ctx = {0};
  cli_dispatch(&ctx, argc, argv);
  expect(ctx.failure.status == HAL_ENOMEM && ctx.failure.exit_code == 4 &&
             strcmp(jb_string_data(&ctx.failure.code), "JH-CFG-SCOPE") == 0 &&
             strstr(jb_string_data(&ctx.failure.source),
                    "hal_project_config.h") != NULL &&
             strstr(jb_string_data(&ctx.failure.message),
                    "cannot read header") != NULL,
         "fatal lint read preserves message, code and source");
  cli_destroy(&ctx);
}

static void check_serial_commands(void) {
  const char identity[] = "{\"usbSerialNumber\":\"fixture-A\"}";
  const struct {
    const char *port, *decision;
    bool with_identity;
    int exit_code;
  } cases[] = {{"com8", "accepted", true, 0},
               {"COM8", "accepted", false, 0},
               {"COM9", "unverified", true, 1},
               {"COM7", "unknown", true, 1},
               {"COM7", "unavailable", false, 1}};
  for (size_t i = 0; i < COUNTOF(cases); ++i) {
    const char *args[] = {"jh",
                          "serial",
                          "check",
                          "--json",
                          "--require-available",
                          "--port",
                          cases[i].port,
                          "--identity-json",
                          identity};
    jh_cli_t ctx = {.json = true};
    const int rc = cli_dispatch(
        &ctx, COUNTOF(args) - (cases[i].with_identity ? 0 : 2), args);
    jb_json_tree_t *tree = NULL;
    jb_json_tree_view_t root = {0};
    jb_json_span_t decision = {0};
    expect(rc == cases[i].exit_code && ctx.failure.status == HAL_OK &&
               jh_json_loads_text(jh_string_span(&ctx.result), &tree) ==
                   HAL_OK &&
               jb_json_tree_root(tree, &root) == HAL_OK &&
               jh_json_string(jh_json_field(root, "decision"), &decision) &&
               jh_span_equal(decision, jh_span(cases[i].decision)),
           cases[i].decision);
    jb_json_tree_destroy(tree);
    cli_destroy(&ctx);
  }
  const char *args[] = {"jh",         "serial",          "list",
                        "--verified", "--identity-json", identity,
                        "--json"};
  jh_cli_t ctx = {.json = true};
  jb_json_tree_t *tree = NULL;
  jb_json_tree_view_t root = {0};
  expect(cli_dispatch(&ctx, COUNTOF(args), args) == 0 &&
             ctx.failure.status == HAL_OK &&
             jh_json_loads_text(jh_string_span(&ctx.result), &tree) == HAL_OK &&
             jb_json_tree_root(tree, &root) == HAL_OK,
         "serial list --verified");
  const jb_json_tree_view_t ports = jh_json_field(root, "ports");
  jb_json_span_t port = {0};
  expect(jh_json_count(ports) == 1 &&
             jh_json_string(jh_json_field(jh_json_item(ports, 0), "port"),
                            &port) &&
             jh_span_equal(port, jh_span("COM8")),
         "only the verified port reaches the CLI result");
  jb_json_tree_destroy(tree);
  cli_destroy(&ctx);
}

static bool write_text(const char *path, const char *text) {
  FILE *file = fopen(path, "wb");
  if (file == NULL)
    return false;
  const bool written = fputs(text, file) >= 0;
  return fclose(file) == 0 && written;
}

/* ---- ESP-IDF artifact manifest of jh compile ---- */

#ifdef _WIN32
#define ESP_ABSOLUTE "C:/bootloader.bin"
#else
#define ESP_ABSOLUTE "/bootloader.bin"
#endif
#define ESP_ARTIFACTS                                                          \
  ", \"artifacts\": {\"applicationBinary\": \"application.bin\", "             \
  "\"compileCommands\": \"idf_compile_commands.json\"}"
#define ESP_IMAGES                                                             \
  ", \"flashImages\": [{\"offset\": \"0x0\", \"path\": \"bootloader.bin\"}, "  \
  "{\"offset\": \"0x10000\", \"path\": \"application.bin\"}]"

/* One manifest the stubbed build leaves: its schemaVersion and the artifacts
 * and flashImages members, whether --compile-db is given, and the expected
 * message of the failed build (exit code 5), or NULL when it succeeds. */
typedef struct {
  const char *schema, *artifacts, *images;
  bool compile_db;
  const char *failure;
} esp_case_t;

static const esp_case_t esp_cases[] = {
    {"1", ", \"artifacts\": {\"outside\": \"../outside.bin\"}", ESP_IMAGES,
     false, "ESP-IDF artifact escapes the build directory: ../outside.bin"},
    {"1", ", \"artifacts\": {\"elf\": \"" ESP_ABSOLUTE "\"}", ESP_IMAGES, false,
     "ESP-IDF artifact path must be relative: " ESP_ABSOLUTE},
    {"1", ", \"artifacts\": {\"elf\": \"application.elf\"}", ESP_IMAGES, false,
     "ESP-IDF artifact is missing: "},
    {"2", ESP_ARTIFACTS, ESP_IMAGES, false,
     "ESP-IDF artifact manifest has an unsupported schema"},
    {"1", "", ESP_IMAGES, false,
     "ESP-IDF artifact manifest is missing artifacts"},
    {"1", ESP_ARTIFACTS, ", \"flashImages\": []", false,
     "ESP-IDF artifact manifest is missing flash images"},
    {"1", ESP_ARTIFACTS,
     ", \"flashImages\": [{\"offset\": \"0x0\", \"path\": \"../outside.bin\"}]",
     false, "ESP-IDF artifact escapes the build directory: ../outside.bin"},
    {"1", ESP_ARTIFACTS,
     ", \"flashImages\": [{\"offset\": \" \", \"path\": \"bootloader.bin\"}]",
     false, "ESP-IDF artifact manifest has an invalid flash offset"},
    {"1", ESP_ARTIFACTS,
     ", \"flashImages\": [{\"offset\": \"0x0\", \"path\": \"bootloader.bin\"}, "
     "{\"offset\": \"0x10000\", \"path\": \"./bootloader.bin\"}]",
     false, "ESP-IDF artifact manifest has duplicate flash images"},
    {"1", ESP_ARTIFACTS,
     ", \"flashImages\": [{\"offset\": \"0x0\", \"path\": \"bootloader.bin\"}, "
     "{\"offset\": \"0x0\", \"path\": \"application.bin\"}]",
     false, "ESP-IDF artifact manifest has duplicate flash images"},
#ifdef _WIN32
    /* One file under two spellings, as Path compares on Windows. */
    {"1", ESP_ARTIFACTS,
     ", \"flashImages\": [{\"offset\": \"0x0\", \"path\": \"bootloader.bin\"}, "
     "{\"offset\": \"0x10000\", \"path\": \"BOOTLOADER.BIN\"}]",
     false, "ESP-IDF artifact manifest has duplicate flash images"},
#endif
    {"1", ", \"artifacts\": {\"applicationBinary\": \"application.bin\"}",
     ESP_IMAGES, true, "ESP-IDF artifact manifest omitted compileCommands"},
    {"1", ", \"artifacts\": {\"applicationBinary\": \"application.bin\"}",
     ESP_IMAGES, false, NULL},
    {"1", ESP_ARTIFACTS, ESP_IMAGES, true, NULL},
};

/* path/name in out, which must be initialized. */
static bool join_path(const char *path, const char *name, jb_string_t *out) {
  return jh_path_join(path, name, out) == HAL_OK;
}

/* jh compile of an ESP-IDF project in build_root/cli-failures esp, whose
 * stubbed build leaves each manifest of esp_cases in the artifact directory:
 * the real checks of the manifest, then the compile database publication. */
static void check_esp_manifests(const char *root, const char *build_root) {
  jb_string_t project = {0}, vscode = {0}, build = {0}, artifacts = {0};
  jb_string_t manifest = {0}, database = {0}, file = {0};
  jb_string_t *const owned[] = {&project,  &vscode,   &build, &artifacts,
                                &manifest, &database, &file};
  bool ready = true;
  for (size_t i = 0; i < COUNTOF(owned); ++i)
    ready = jb_string_init(owned[i], jb_heap_allocator()) == HAL_OK && ready;
  ready = ready && join_path(build_root, "cli-failures esp", &project) &&
          join_path(jb_string_data(&project), ".vscode", &vscode) &&
          join_path(jb_string_data(&project), ".build", &build) &&
          join_path(jb_string_data(&build), "firmware", &artifacts) &&
          join_path(jb_string_data(&artifacts), "jh_esp_idf_artifacts.json",
                    &manifest) &&
          join_path(jb_string_data(&artifacts), "compile_commands.json",
                    &database) &&
          jb_fs_mkdir(jb_string_data(&vscode), true) == HAL_OK &&
          jb_fs_mkdir(jb_string_data(&artifacts), true) == HAL_OK;
  const struct {
    const jb_string_t *parent;
    const char *name, *text;
  } files[] = {
      {&vscode, "jaszczurhal.project.json",
       "{\"project\": \"ESP fixture\", \"module\": \"app\", "
       "\"target\": \"esp32s3\", \"board\": \"waveshare-esp32-s3-zero\", "
       "\"toolchain\": \"esp-idf\", "
       "\"buildDir\": \"${project}/.build/firmware\"}\n"},
      {&project, "app.c", "void app_main(void) {}\n"},
      {&project, "hal_project_config.h", "\n"},
      {&artifacts, "bootloader.bin", "bootloader\n"},
      {&artifacts, "application.bin", "application\n"},
      {&artifacts, "idf_compile_commands.json",
       "[{\"directory\": \"build\", \"file\": \"app.c\", "
       "\"command\": \"cc -c app.c\"}]\n"},
      {&build, "outside.bin", "outside\n"},
  };
  for (size_t i = 0; i < COUNTOF(files) && ready; ++i)
    ready = join_path(jb_string_data(files[i].parent), files[i].name, &file) &&
            write_text(jb_string_data(&file), files[i].text);
  expect(ready, "ESP-IDF project fixture");
  esp_stub = true;
  esp_builds = 0;
  for (size_t i = 0; i < COUNTOF(esp_cases) && ready; ++i) {
    const esp_case_t *item = &esp_cases[i];
    static char text[1024];
    const int length = snprintf(
        text, sizeof text,
        "{\"schemaVersion\": %s, \"target\": \"esp32s3\", "
        "\"board\": \"waveshare-esp32-s3-zero\", \"assembly\": null%s%s}\n",
        item->schema, item->artifacts, item->images);
    (void)jb_fs_remove(jb_string_data(&database), false);
    if (length <= 0 || (size_t)length >= sizeof text ||
        !write_text(jb_string_data(&manifest), text)) {
      expect(false, "ESP-IDF artifact manifest fixture");
      break;
    }
    jh_sha256_data_hex(text, (size_t)length, esp_manifest_sha256);
    const char *argv[] = {"jh",          "compile",   "--root",
                          root,          "--project", jb_string_data(&project),
                          "--compile-db"};
    jh_cli_t ctx = {0};
    cli_dispatch(&ctx, COUNTOF(argv) - (item->compile_db ? 0 : 1), argv);
    const bool failed = item->failure != NULL;
    const bool reported =
        failed ? ctx.failure.status != HAL_OK && ctx.failure.exit_code == 5 &&
                     strstr(jb_string_data(&ctx.failure.message),
                            item->failure) != NULL
               : ctx.failure.status == HAL_OK;
    if (!reported)
      fprintf(stderr, "ESP-IDF manifest case %zu: %s (exit %d)\n", i,
              jb_string_size(&ctx.failure.message) != 0
                  ? jb_string_data(&ctx.failure.message)
                  : "accepted",
              ctx.failure.exit_code);
    expect(reported, failed ? item->failure : "a valid manifest");
    cli_destroy(&ctx);
    /* Only a valid manifest with --compile-db publishes the database. */
    jb_file_data_t published = {0};
    const hal_status_t read =
        jb_file_read(jb_string_data(&database), 1u << 20, &published);
    expect(failed || !item->compile_db
               ? read == HAL_ENOENT
               : read == HAL_OK &&
                     jb_string_assign(&file, (const char *)published.data,
                                      published.length) == HAL_OK &&
                     strstr(jb_string_data(&file), "\"file\": \"app.c\"") !=
                         NULL,
           "compile database of the manifest");
    jb_file_release(&published);
  }
  expect(esp_builds == COUNTOF(esp_cases),
         "each manifest check follows one ESP-IDF build");
  /* The application and its expected hash travel together, even after a
   * second build replaces the manifest. Reject bad bytes before publication. */
  static const char sha[] =
      "4a41da3db4bab17a6e180b405858397ed01d93b3b89ebdf91fdf9eb458a5b9fc";
  const char *args[] = {"jh",         "compile",
                        "--root",     root,
                        "--project",  jb_string_data(&project),
                        "--ota-copy", jb_string_data(&build),
                        "--json"};
  const struct {
    const char *feature, *image, *digest;
    int size;
    bool valid;
  } ota[] = {
      {"HAL_ENABLE_OTA", "application.bin", sha, 12, true},
      {"HAL_ENABLE_OTA", "application.bin", sha, 11, false},
      {"HAL_ENABLE_OTA", "application.bin",
       "0000000000000000000000000000000000000000000000000000000000000000", 12,
       false},
      {"HAL_ENABLE_OTA", "bootloader.bin", sha, 12, false},
      {"HAL_ENABLE_FREERTOS", "application.bin", sha, 12, false},
  };
  ready = ready && join_path(jb_string_data(&build), "application.bin", &file);
  for (size_t i = 0; i < COUNTOF(ota) && ready; ++i) {
    char text[768];
    (void)snprintf(
        text, sizeof text,
        "{\"schemaVersion\":1,\"target\":\"esp32s3\","
        "\"board\":\"waveshare-esp32-s3-zero\",\"assembly\":null" ESP_ARTIFACTS
        ",\"integration\":{\"resolvedFeatures\":[\"%s\"]},"
        "\"flashImages\":[{\"offset\":\"0x10000\",\"path\":\"%s\","
        "\"sha256\":\"%s\",\"size\":%d}]}",
        ota[i].feature, ota[i].image, ota[i].digest, ota[i].size);
    (void)jb_fs_remove(jb_string_data(&file), false);
    expect(write_text(jb_string_data(&manifest), text),
           "write ESP OTA manifest");
    jh_sha256_data_hex(text, strlen(text), esp_manifest_sha256);
    jh_cli_t ctx = {.json = true};
    cli_dispatch(&ctx, COUNTOF(args), args);
    jb_file_data_t copy = {0};
    const hal_status_t copied = jb_file_read(jb_string_data(&file), 32, &copy);
    if (ota[i].valid)
      expect(ctx.failure.status == HAL_OK && copied == HAL_OK &&
                 copy.length == 12 &&
                 memcmp(copy.data, "application\n", 12) == 0 &&
                 strstr(jb_string_data(&ctx.result), sha) != NULL &&
                 strstr(jb_string_data(&ctx.result), esp_manifest_sha256) !=
                     NULL,
             "copy the application and return its verified SHA-256");
    else
      expect(ctx.failure.exit_code == 5 && copied == HAL_ENOENT,
             "refuse an unverified ESP OTA application before publication");
    jb_file_release(&copy);
    cli_destroy(&ctx);
  }
  /* Another backend invocation can replace the manifest after the first
   * returns. The expected digest belongs to the build that just finished. */
  memset(esp_manifest_sha256, '0', 64);
  jh_cli_t replaced = {.json = true};
  cli_dispatch(&replaced, COUNTOF(args), args);
  expect(replaced.failure.exit_code == 5 &&
             strstr(jb_string_data(&replaced.failure.message),
                    "differs from the completed build") != NULL,
         "refuse the manifest from a different ESP build");
  cli_destroy(&replaced);
  esp_stub = false;
  for (size_t i = 0; i < COUNTOF(owned); ++i)
    jb_string_destroy(owned[i]);
}

/* ---- A project clean between the plan and the locks of jh compile ---- */

/* jh compile --configure-only plans the reset of a stale CMake cache, which
 * is gone before the first directory the build creates under its project
 * lock, as after a project clean that ended before that lock. The reset
 * still removes CMakeFiles and the configure runs. self, given as CMake and
 * Python, configures at once (main). */
static void check_cache_race(const char *root, const char *build_root,
                             const char *self) {
  jb_string_t project = {0}, vscode = {0}, file = {0}, program = {0};
  jb_string_t text = {0}, tree = {0}, cache = {0}, files = {0};
  jb_string_t *const owned[] = {&project, &vscode, &file,  &program,
                                &text,    &tree,   &cache, &files};
  bool ready = true;
  for (size_t i = 0; i < COUNTOF(owned); ++i)
    ready = jb_string_init(owned[i], jb_heap_allocator()) == HAL_OK && ready;
  ready = ready && join_path(build_root, "cli-failures cache", &project) &&
          join_path(jb_string_data(&project), ".vscode", &vscode) &&
          jb_fs_mkdir(jb_string_data(&vscode), true) == HAL_OK &&
          join_path(jb_string_data(&project), "hal_project_config.h", &file) &&
          write_text(jb_string_data(&file), "\n") &&
          jb_string_assign(&program, self, strlen(self)) == HAL_OK;
  /* A JSON string without escapes; Windows also accepts / in the path. */
  for (char *c = ready ? jb_string_mutable_data(&program) : NULL; c && *c; ++c)
    if (*c == '\\')
      *c = '/';
  ready =
      ready &&
      jh_join(&text,
              JH_PARTS(jh_span("{\"project\": \"Cache fixture\", \"module\": "
                               "\"app\", \"toolchain\": \"cmake\", "
                               "\"target\": \"rp2040\", \"board\": \"pico\", "
                               "\"buildDir\": \"${project}/.build\", "
                               "\"cmakeBuildDir\": \"${buildDir}/cmake\", "
                               "\"cmake\": {\"executable\": \""),
                       jh_string_span(&program),
                       jh_span("\", \"generator\": \"Ninja\", "
                               "\"sourceDir\": \"${project}\"}}\n"))) ==
          HAL_OK &&
      join_path(jb_string_data(&vscode), "jaszczurhal.project.json", &file) &&
      write_text(jb_string_data(&file), jb_string_data(&text));
  const char *args[] = {"jh",       "compile",   "--root",
                        root,       "--project", jb_string_data(&project),
                        "--python", self,        "--json",
                        "--dry-run"};
  jh_cli_t planned = {.json = true};
  jb_json_tree_t *result = NULL;
  jb_json_tree_view_t view = {0};
  jb_json_span_t span = {0};
  ready =
      ready && cli_dispatch(&planned, COUNTOF(args), args) == 0 &&
      planned.failure.status == HAL_OK &&
      jh_json_loads_text(jh_string_span(&planned.result), &result) == HAL_OK &&
      jb_json_tree_root(result, &view) == HAL_OK &&
      jh_json_string(
          jh_json_field(jh_json_field(view, "plan"), "cmakeBuildDir"), &span) &&
      jb_string_assign(&tree, span.data, span.length) == HAL_OK &&
      join_path(jb_string_data(&tree), "CMakeCache.txt", &cache) &&
      join_path(jb_string_data(&tree), "CMakeFiles", &files) &&
      jb_fs_mkdir(jb_string_data(&files), true) == HAL_OK &&
      write_text(jb_string_data(&cache),
                 "CMAKE_HOME_DIRECTORY:INTERNAL=/elsewhere\n"
                 "CMAKE_GENERATOR:INTERNAL=Ninja\n");
  jb_json_tree_destroy(result);
  result = NULL;
  cli_destroy(&planned);
  expect(ready, "stale CMake cache fixture");
  if (ready) {
    args[COUNTOF(args) - 1] = "--configure-only";
    race_cache = jb_string_data(&cache);
    fault = cache_fault;
    hits = 0;
    jh_cli_t ctx = {.json = true};
    cli_dispatch(&ctx, COUNTOF(args), args);
    fault = no_fault;
    jb_fs_info_t info;
    expect(hits == 1 && ctx.failure.status == HAL_OK &&
               jh_json_loads_text(jh_string_span(&ctx.result), &result) ==
                   HAL_OK &&
               jb_json_tree_root(result, &view) == HAL_OK &&
               jh_json_field(jh_json_field(view, "plan"), "resetCache").tree !=
                   NULL &&
               jb_fs_status(jb_string_data(&files), false, &info) == HAL_ENOENT,
           "a planned cache reset after a project clean");
    if (ctx.failure.status != HAL_OK)
      fprintf(stderr, "cache reset after a clean: %s\n",
              jb_string_data(&ctx.failure.message));
    jb_json_tree_destroy(result);
    cli_destroy(&ctx);
  }
  (void)jb_fs_remove(jb_string_data(&project), true);
  for (size_t i = 0; i < COUNTOF(owned); ++i)
    jb_string_destroy(owned[i]);
}

static hal_status_t count_file(void *user, const char *path,
                               jb_json_span_t relative, const char *name) {
  (void)path;
  (void)relative;
  (void)name;
  ++*(unsigned *)user;
  return HAL_OK;
}

int main(int argc, char **argv) {
  /* The CMake of check_cache_race: its configure succeeds at once. */
  if (argc > 1 && strcmp(argv[1], "-S") == 0)
    return 0;
  if (argc != 3)
    return 64;
  jb_string_t directory = {0}, header = {0}, output = {0}, dependency = {0};
  jb_string_init(&directory, jb_heap_allocator());
  jb_string_init(&header, jb_heap_allocator());
  jb_string_init(&output, jb_heap_allocator());
  jb_string_init(&dependency, jb_heap_allocator());
  if (jh_path_join(argv[2], "cli-failures", &directory) != HAL_OK ||
      jb_fs_mkdir(jb_string_data(&directory), true) != HAL_OK ||
      jh_path_join(jb_string_data(&directory), "hal_project_config.h",
                   &header) != HAL_OK ||
      jh_path_join(jb_string_data(&directory), "generated.cmake", &output) !=
          HAL_OK ||
      jh_path_join(jb_string_data(&directory), "fault-dependency.txt",
                   &dependency) != HAL_OK ||
      !write_text(jb_string_data(&header), "#define HAL_ENABLE_UNKNOWN 1\n") ||
      !write_text(jb_string_data(&dependency), "dependency\n")) {
    expect(false, "fixtures");
    goto done;
  }
  const char *lint[] = {"jh",
                        "feature",
                        "lint",
                        "--root",
                        argv[1],
                        "--input-root",
                        jb_string_data(&header),
                        "--report-only",
                        "--json"};
  expect(run(COUNTOF(lint), lint, true) == 0, "report-only control");
  fault = read_fault;
  hits = 0;
  expect(run(COUNTOF(lint), lint, true) == 4 && hits == 1,
         "report-only cannot accept an unread header after ENOMEM");
  expect_read_diagnostic(COUNTOF(lint), lint);
  fault = no_fault;
  expect(write_text(jb_string_data(&header),
                    "#define HAL_RP_CORE1_STACK_SIZE 2048\n"),
         "valid build header");
  const char *build[] = {"jh",
                         "config",
                         "cmake",
                         "--root",
                         argv[1],
                         "--target",
                         "rp2040",
                         "--config-dir",
                         jb_string_data(&directory),
                         "--output",
                         jb_string_data(&output),
                         "--json"};
  (void)jb_fs_remove(jb_string_data(&output), false);
  fault = mkdir_fault;
  hits = 0;
  expect(run(COUNTOF(build), build, true) == 4 && hits == 1,
         "mkdir ENOMEM is exit 4");
  fault = no_fault;
  jb_fs_info_t info;
  expect(jb_fs_status(jb_string_data(&output), false, &info) == HAL_ENOENT,
         "failed mkdir publishes no output");
  const char *hardware[] = {"jh",
                            "config",
                            "cmake",
                            "--root",
                            argv[1],
                            "--target",
                            "rp2040",
                            "--hardware-header",
                            jb_string_data(&dependency),
                            "--output",
                            jb_string_data(&output),
                            "--json"};
  fault = stat_fault;
  stat_follow = true;
  stat_error = HAL_ENOMEM;
  hits = 0;
  expect(run(COUNTOF(hardware), hardware, true) == 4 && hits == 1,
         "hardware header ENOMEM is not a missing file");

  jh_failure_t error;
  jh_failure_init(&error);
  for (unsigned follow = 0; follow < 2; ++follow) {
    const hal_status_t errors[] = {HAL_ENOMEM, HAL_EOVERFLOW, HAL_EIO};
    for (size_t i = 0; i < COUNTOF(errors); ++i) {
      jh_failure_destroy(&error);
      jh_failure_init(&error);
      fault = stat_fault;
      stat_follow = follow != 0;
      stat_link = stat_follow;
      stat_error = errors[i];
      hits = 0;
      unsigned visited = 0;
      const hal_status_t status =
          jh_walk_files(jb_string_data(&directory), jh_span(""), count_file,
                        &visited, &error);
      if (follow && errors[i] == HAL_EIO) {
        expect(status == HAL_OK && hits == 1 && visited == 1 &&
                   error.status == HAL_OK,
               "an unreadable link target is skipped");
      } else {
        expect(
            status == errors[i] && hits == 1 &&
                error.exit_code == (errors[i] == HAL_EIO ? 3 : 4),
            "dependency stat failure cannot publish an incomplete traversal");
        expect(strstr(jb_string_data(&error.message),
                      jb_string_data(&dependency)) != NULL,
               "dependency stat failure identifies the path");
      }
    }
  }
  fault = no_fault;
  unsigned visited = 0;
  expect(jh_walk_files(jb_string_data(&directory), jh_span(""), count_file,
                       &visited, &error) == HAL_OK &&
             visited == 2,
         "complete dependency traversal after the fault");
  jh_failure_destroy(&error);

  jh_cli_t context = {0};
  jh_failure_init(&context.failure);
  expect(!jh_cli_ok(&context, HAL_EINVAL) &&
             strcmp(failure_message(&context.failure), "operation failed") ==
                 0 &&
             report_failure(&context) == 3,
         "an unadorned helper error is not an allocation failure");
  jh_failure_destroy(&context.failure);
  check_esp_manifests(argv[1], argv[2]);
  check_cache_race(argv[1], argv[2], argv[0]);
  check_serial_commands();
done:
  jb_string_destroy(&dependency);
  jb_string_destroy(&output);
  jb_string_destroy(&header);
  jb_string_destroy(&directory);
  return failures == 0 ? 0 : 1;
}
