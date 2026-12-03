/* Real CLI paths with failed filesystem/configuration calls, and the ESP-IDF
 * artifact manifest checks of jh compile after a backend build that left a
 * prepared artifact directory. The separately compiled command objects
 * redirect only these calls, on Unix and MSVC alike.
 */
#define main tested_main
#define wmain tested_wmain
#include "../src/main.c"
#undef main
#undef wmain
#include "jh_esp_build.h"
#include "jh_project_config.h"
#include <jb/filesystem.h>

static enum { no_fault, read_fault, mkdir_fault, stat_fault } fault;
static hal_status_t stat_error;
static bool stat_follow, stat_link;
static unsigned hits, failures;
/* With esp_stub the ESP-IDF build succeeds without running and leaves the
 * artifact directory to the test. */
static bool esp_stub;
static unsigned esp_builds;

hal_status_t jh_test_esp_run(const jh_esp_options_t *request,
                             jh_esp_result_t *result, jh_failure_t *failure) {
  if (!esp_stub)
    return jh_esp_run(request, result, failure);
  ++esp_builds;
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
static void cli_dispatch(jh_cli_t *ctx, size_t argc, const char *const *argv) {
  jh_failure_init(&ctx->failure);
  jh_json_location_init(&ctx->location);
  arguments_init(&ctx->args);
  (void)jh_list_init(&ctx->strings);
  (void)jb_vector_init(&ctx->workspace, 1, jb_heap_allocator());
  (void)jb_string_init(&ctx->result, jb_heap_allocator());
  (void)dispatch(ctx, argc, argv);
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
  "\"compileCommands\": \"compile_commands.json\"}"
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
          join_path(jb_string_data(&artifacts), "compile_commands_patched.json",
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
      {&artifacts, "compile_commands.json",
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
  esp_stub = false;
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
done:
  jb_string_destroy(&dependency);
  jb_string_destroy(&output);
  jb_string_destroy(&header);
  jb_string_destroy(&directory);
  return failures == 0 ? 0 : 1;
}
