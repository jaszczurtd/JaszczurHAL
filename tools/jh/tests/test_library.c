/* The C API of the library commands around their child processes:
 * jh_library_install runs `cmake --install` of a fixture build directory.
 * The cancellation callback receives the caller's own context, a true result
 * stops the child with exit code 130, and no callback runs it to the end.
 * Check the ESP-IDF library model and generated project contract without
 * running the SDK. Credentials configure runs on a separately compiled
 * jh_credentials.c whose status checks and publication this program
 * redirects: a local file that appears after its check stays, a failed
 * write names its file, a missing example stops configure before its first
 * publication, and a configure in another process waits for a --test run.
 * Usage: jh_library_test <work dir> <cmake executable> <HAL root>
 * With "-P <script> -- component" the program stands in for the
 * CMake component launcher instead (check_library.cmake), and
 * `jh_library_test <base> configure <project>` runs Credentials configure. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "jh_build_support.h"
#include "jh_credentials.h"
#include "jh_esp_internal.h"
#include "jh_json_check.h"
#include "jh_json_file.h"
#include "jh_library_build.h"
#include "jh_process_support.h"
#include <jb/filesystem.h>
#include <jb/process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#endif

static jb_vector_t fixture_environment;

static const char *fixture_env(const char *name) {
  return esp_environment_get(&fixture_environment, name);
}

static unsigned failures;

static void expect(bool condition, const char *message) {
  if (!condition) {
    (void)fprintf(stderr, "library: %s\n", message);
    ++failures;
  }
}

typedef struct {
  unsigned calls, foreign;
  bool cancel;
} cancel_state_t;

static cancel_state_t *expected_state;

static bool canceled(void *context) {
  if (context != expected_state)
    ++expected_state->foreign;
  ++expected_state->calls;
  return expected_state->cancel;
}

/* A missing tree counts as removed. */
static bool remove_tree(const char *path) {
  const hal_status_t status = jb_fs_remove(path, true);
  return status == HAL_OK || status == HAL_ENOENT;
}

static bool write_text(const char *path, const char *text) {
  FILE *file = fopen(path, "wb");
  if (file == NULL)
    return false;
  const bool written = fputs(text, file) >= 0;
  return fclose(file) == 0 && written;
}

/* jh_library_install finds cmake on PATH; put the one of this build first. */
static bool prepend_path(const char *cmake) {
  const char *slash = strrchr(cmake, '/');
#ifdef _WIN32
  const char *backslash = strrchr(cmake, '\\');
  if (backslash != NULL && (slash == NULL || backslash > slash))
    slash = backslash;
  const char separator = ';';
#else
  const char separator = ':';
#endif
  if (slash == NULL)
    return true;
  const char *old = fixture_env("PATH");
  jb_string_t path = {0};
  bool ok = jb_string_init(&path, jb_heap_allocator()) == HAL_OK &&
            jb_string_append(&path, cmake, (size_t)(slash - cmake)) == HAL_OK &&
            jb_string_append(&path, &separator, 1) == HAL_OK &&
            jb_string_append(&path, old != NULL ? old : "",
                             old != NULL ? strlen(old) : 0) == HAL_OK;
#ifdef _WIN32
  ok = ok && _putenv_s("PATH", jb_string_data(&path)) == 0;
#else
  ok = ok && setenv("PATH", jb_string_data(&path), 1) == 0;
#endif
  jb_string_destroy(&path);
  return ok;
}

/* Stand-in for scripts/jh_components.cmake: append the arguments after the
 * script, separated by tabs, as one line to JH_TEST_COMPONENT_LOG and exit
 * with JH_TEST_COMPONENT_EXIT (0 when unset). Windows passes the arguments
 * in the ANSI code page, so check_library.cmake matches their ASCII parts. */
static int component_request(int argc, char **argv) {
  jb_string_t log = {0}, code = {0}, text = {0};
  jb_file_data_t previous = {0};
  bool log_set = false, code_set = false, changed = false;
  hal_status_t status = jb_string_init(&log, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&code, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&text, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_process_environment("JH_TEST_COMPONENT_LOG", &log, &log_set);
  if (status == HAL_OK)
    status = jh_process_environment("JH_TEST_COMPONENT_EXIT", &code, &code_set);
  if (status == HAL_OK && !log_set)
    status = HAL_EINVAL;
  if (status == HAL_OK) {
    const hal_status_t read =
        jb_file_read(jb_string_data(&log), 1024u * 1024u, &previous);
    if (read == HAL_OK)
      status =
          jb_string_append(&text, (const char *)previous.data, previous.length);
    else if (read != HAL_ENOENT)
      status = read;
  }
  for (int i = 2; i < argc; ++i) {
    if (i > 2)
      jh_put(&text, &status, "\t");
    jh_put(&text, &status, argv[i]);
  }
  jh_put(&text, &status, "\n");
  if (status == HAL_OK)
    status = jb_file_write_atomic(jb_string_data(&log), jb_string_data(&text),
                                  jb_string_size(&text), false, &changed);
  const int result = status != HAL_OK ? 70
                     : fixture_env("JH_TEST_ESP_RETRY") && previous.length == 0
                         ? 1
                     : code_set ? atoi(jb_string_data(&code))
                                : 0;
  jb_file_release(&previous);
  jb_string_destroy(&text);
  jb_string_destroy(&code);
  jb_string_destroy(&log);
  return result;
}

/* Redirections of the jh_credentials.c test objects. The status check of a
 * file named race_name reports it absent, and creates it once with editor
 * contents, as an editor that saves right after the check. publications
 * counts the publication calls; one of a file named fail_name fails with
 * HAL_EPERM. Once a file named concurrent_name is created, this program
 * runs configure of the same project in a child process, which has
 * concurrent_ms to finish; concurrent_status is its jb_process_run result. */
hal_status_t jh_test_credentials_status(const char *path, bool follow,
                                        jb_fs_info_t *info);
hal_status_t jh_test_credentials_publish(const char *path, const void *data,
                                         size_t length, bool *created);
static const char *race_name, *fail_name, *concurrent_name;
static unsigned publications;
static const char editor_text[] = "editor\n";
static const char *self_path, *concurrent_project, *concurrent_base;
static const uint32_t concurrent_ms = 1500u;
static hal_status_t concurrent_status;

static bool named(const char *path, const char *name) {
  if (name == NULL)
    return false;
  const size_t length = strlen(path), wanted = strlen(name);
  return length > wanted && strcmp(path + length - wanted, name) == 0 &&
         jh_build_separator(path[length - wanted - 1]);
}

hal_status_t jh_test_credentials_status(const char *path, bool follow,
                                        jb_fs_info_t *info) {
  if (!follow && named(path, race_name)) {
    if (jb_fs_status(path, false, info) == HAL_ENOENT)
      (void)write_text(path, editor_text);
    return HAL_ENOENT;
  }
  return jb_fs_status(path, follow, info);
}

hal_status_t jh_test_credentials_publish(const char *path, const void *data,
                                         size_t length, bool *created) {
  ++publications;
  if (named(path, fail_name)) {
    *created = false;
    return HAL_EPERM;
  }
  const hal_status_t status =
      jh_process_publish_new(path, data, length, created);
  if (status == HAL_OK && *created && named(path, concurrent_name)) {
    concurrent_name = NULL;
    const char *const arguments[] = {concurrent_base, "configure",
                                     concurrent_project, NULL};
    jb_process_options_t options = {0};
    options.executable = self_path;
    options.arguments = arguments;
    options.working_directory = concurrent_base;
    options.timeout_ms = concurrent_ms;
    jb_process_result_t result;
    concurrent_status = jb_process_run(&options, &result);
  }
  return status;
}

static bool file_is(const char *path, const char *text) {
  jb_file_data_t data = {0};
  const bool same =
      jb_file_read(path, 4096, &data) == HAL_OK &&
      data.length == strlen(text) &&
      (data.length == 0 || memcmp(data.data, text, data.length) == 0);
  jb_file_release(&data);
  return same;
}

static bool absent(const char *path) {
  jb_fs_info_t info;
  return jb_fs_status(path, false, &info) == HAL_ENOENT;
}

static hal_status_t count_entry(void *context, const char *name,
                                const jb_fs_info_t *info) {
  (void)info;
  (void)name;
  ++*(size_t *)context;
  return HAL_OK;
}

/* jh esp build --clean keeps its held lock file and removes every other
 * entry, also a trash directory left by an interrupted clean and, on POSIX,
 * entries whose names are not UTF-8. */
static void check_clear_directory(const char *work) {
  jb_string_t directory = {0}, lock = {0}, path = {0}, file = {0};
  bool ready =
      jb_string_init(&directory, jb_heap_allocator()) == HAL_OK &&
      jb_string_init(&lock, jb_heap_allocator()) == HAL_OK &&
      jb_string_init(&path, jb_heap_allocator()) == HAL_OK &&
      jb_string_init(&file, jb_heap_allocator()) == HAL_OK &&
      jh_path_join(work, "clear", &directory) == HAL_OK &&
      jh_path_join(jb_string_data(&directory), "lock", &lock) == HAL_OK;
  const char *root = jb_string_data(&directory);
  static const char *const nested[] = {"nested", "trash"};
  for (size_t i = 0; i < COUNTOF(nested) && ready; ++i)
    ready = jh_path_join(root, nested[i], &path) == HAL_OK &&
            jb_fs_mkdir(jb_string_data(&path), true) == HAL_OK &&
            jh_path_join(jb_string_data(&path), "file", &file) == HAL_OK &&
            write_text(jb_string_data(&file), nested[i]);
  ready = ready && write_text(jb_string_data(&lock), "held");
#ifndef _WIN32
  char raw[4096];
  ready =
      ready &&
      snprintf(raw, sizeof raw, "%s/\xff.log", root) < (int)sizeof raw &&
      write_text(raw, "log") &&
      snprintf(raw, sizeof raw, "%s/dir\xfe", root) < (int)sizeof raw &&
      mkdir(raw, 0700) == 0 &&
      snprintf(raw, sizeof raw, "%s/dir\xfe/\xfd", root) < (int)sizeof raw &&
      write_text(raw, "nested");
#endif
  size_t entries = 0;
  expect(ready && jh_process_clear_directory(root, "lock", "trash") == HAL_OK &&
             jb_fs_list(root, count_entry, &entries) == HAL_OK &&
             entries == 1 && file_is(jb_string_data(&lock), "held"),
         "clearing a build directory keeps only its lock file");
  expect(remove_tree(root), "remove the cleared directory");
  jb_string_destroy(&file);
  jb_string_destroy(&path);
  jb_string_destroy(&lock);
  jb_string_destroy(&directory);
}

/* jh_credentials_configure of project with failure; true for HAL_OK. */
static bool configure(const char *project, const char *base, bool test,
                      jh_failure_t *failure) {
  jh_failure_destroy(failure);
  jh_failure_init(failure);
  return jh_credentials_configure(project, NULL, base, test, failure) == HAL_OK;
}

static void check_credentials_configure(const char *work) {
  static const char *const sources[] = {
      "CredentialsData.example.h", "CredentialsData.test.h",
      "MacHostMapping.example.cpp", "MacHostMapping.test.cpp"};
  jb_string_t project = {0}, config = {0}, file = {0}, data = {0},
              mapping = {0};
  jh_failure_t failure;
  jh_failure_init(&failure);
  bool ready =
      jb_string_init(&project, jb_heap_allocator()) == HAL_OK &&
      jb_string_init(&config, jb_heap_allocator()) == HAL_OK &&
      jb_string_init(&file, jb_heap_allocator()) == HAL_OK &&
      jb_string_init(&data, jb_heap_allocator()) == HAL_OK &&
      jb_string_init(&mapping, jb_heap_allocator()) == HAL_OK &&
      jh_path_join(work, "credentials", &project) == HAL_OK &&
      jh_path_join(jb_string_data(&project), "config", &config) == HAL_OK &&
      jb_fs_mkdir(jb_string_data(&config), true) == HAL_OK &&
      jh_path_join(jb_string_data(&config), "CredentialsData.local.h", &data) ==
          HAL_OK &&
      jh_path_join(jb_string_data(&config), "MacHostMapping.local.cpp",
                   &mapping) == HAL_OK;
  for (size_t i = 0; i < COUNTOF(sources) && ready; ++i)
    ready =
        jh_path_join(jb_string_data(&config), sources[i], &file) == HAL_OK &&
        write_text(jb_string_data(&file), sources[i]);
  expect(ready, "Credentials fixture");
  if (!ready)
    goto done;
  const char *p = jb_string_data(&project), *d = jb_string_data(&data),
             *m = jb_string_data(&mapping);

  race_name = "MacHostMapping.local.cpp";
  expect(configure(p, work, false, &failure) && file_is(m, editor_text) &&
             file_is(d, "CredentialsData.example.h"),
         "configure keeps a local file created after its check");
  expect(jb_fs_remove(d, false) == HAL_OK && jb_fs_remove(m, false) == HAL_OK,
         "remove the local files");
  expect(!configure(p, work, true, &failure) && failure.status == HAL_EEXIST &&
             failure.exit_code == 2 && file_is(m, editor_text) && absent(d),
         "test data refuse a local file created after the check and remove "
         "the file of this run");
  race_name = NULL;

  expect(jb_fs_remove(m, false) == HAL_OK, "remove the editor file");
  fail_name = "MacHostMapping.local.cpp";
  expect(!configure(p, work, false, &failure) && failure.status == HAL_EPERM &&
             failure.exit_code == 3 &&
             strstr(jb_string_data(&failure.message),
                    "Cannot create Credentials local file: ") != NULL &&
             strstr(jb_string_data(&failure.message),
                    "MacHostMapping.local.cpp") != NULL &&
             absent(d) && absent(m),
         "a failed write names its file and leaves no local file");
  fail_name = NULL;

  publications = 0;
  expect(jh_path_join(jb_string_data(&config), "MacHostMapping.example.cpp",
                      &file) == HAL_OK &&
             jb_fs_remove(jb_string_data(&file), false) == HAL_OK &&
             !configure(p, work, false, &failure) && failure.exit_code == 1 &&
             strstr(jb_string_data(&failure.message),
                    "MacHostMapping.example.cpp") != NULL &&
             publications == 0 && absent(d) && absent(m),
         "a missing example stops configure before the first publication");

  /* Without the lock the child accepts the first test file, creates the
   * other one from its example, and the --test run then removes its own. */
  concurrent_project = p;
  concurrent_base = work;
  concurrent_name = "CredentialsData.local.h";
  concurrent_status = HAL_OK;
#ifndef _WIN32
  const mode_t mask = umask(0002);
#endif
  const bool configured =
      write_text(jb_string_data(&file), "MacHostMapping.example.cpp") &&
      configure(p, work, true, &failure);
#ifndef _WIN32
  (void)umask(mask);
#endif
  expect(configured && concurrent_status == HAL_ETIMEOUT &&
             file_is(d, "CredentialsData.test.h") &&
             file_is(m, "MacHostMapping.test.cpp"),
         "configure in another process waits for a --test run");
#ifndef _WIN32
  struct stat info;
  expect(stat(d, &info) == 0 && (info.st_mode & 0777) == 0600 &&
             stat(m, &info) == 0 && (info.st_mode & 0777) == 0600,
         "Credentials local files are private under a shared umask");
#endif
  concurrent_name = NULL;
done:
  jh_failure_destroy(&failure);
  jb_string_destroy(&mapping);
  jb_string_destroy(&data);
  jb_string_destroy(&file);
  jb_string_destroy(&config);
  jb_string_destroy(&project);
}

/* One install of the fixture with callback and context; exit code of the
 * failure, 0 on success. */
static int install(const char *build, const char *prefix, const char *base,
                   jb_cancel_fn callback, void *context, hal_status_t *status) {
  jh_failure_t failure;
  jh_failure_init(&failure);
  *status = jh_library_install(build, prefix, base, true, callback, context,
                               &failure);
  const int code = failure.exit_code;
  jh_failure_destroy(&failure);
  return code;
}

typedef struct {
  jh_failure_t failure;
  jh_esp_options_t options;
  jh_esp_t context;
} esp_library_case_t;

static bool esp_fixture_model(esp_library_case_t *test, const char *root,
                              const char *project_dir, const char *name) {
  jh_failure_init(&test->failure);
  jh_esp_t *e = &test->context;
  e->options = &test->options;
  e->failure = &test->failure;
  jh_board_registry_init(&e->boards);
  jh_feature_registry_init(&e->features);
  jh_hardware_registry_init(&e->hardware);
  esp_model_init(&e->model);
  if (!esp_list_init(e, &e->strings))
    return false;
  e->repo_root = esp_resolve(e, root, test->options.base);
  const char *project =
      project_dir != NULL
          ? project_dir
          : esp_join(e, e->repo_root, "link_libraries/esp32_lib");
  return esp_ok(e) && esp_load_tables(e) && esp_resolve_model(e, project, name);
}

static bool esp_library_model(esp_library_case_t *test, const char *root,
                              const char *work, const char *config,
                              const char *variant, bool all_features,
                              const char *project_dir) {
  static const jb_vector_t no_arguments = {0};
  test->options = (jh_esp_options_t){.base = work,
                                     .target = "esp32s3",
                                     .board = "",
                                     .assembly = "",
                                     .variant = variant,
                                     .project_config = config,
                                     .sources = &no_arguments,
                                     .defines = &no_arguments,
                                     .all_features = all_features};
  return esp_fixture_model(test, root, project_dir, "esp32_lib");
}

static void esp_library_case_destroy(esp_library_case_t *test) {
  jh_esp_t *e = &test->context;
  esp_model_destroy(&e->model);
  jb_json_tree_destroy(e->tables);
  jh_hardware_registry_destroy(&e->hardware);
  jh_feature_registry_destroy(&e->features);
  jh_board_registry_destroy(&e->boards);
  jh_list_destroy(&e->strings);
  jh_failure_destroy(&test->failure);
  *test = (esp_library_case_t){0};
}

/* Inspect the native backend on a fixture, without installing an SDK or
 * starting a build. Use real generated files and the normal validation API. */
static int esp_fixture(int argc, char **argv) {
  const char *action = argv[1], *root = argv[2], *project = argv[3],
             *out = argv[4];
  esp_library_case_t test = {0};
  jh_esp_t *e = &test.context;
  jb_vector_t defines = {0}, includes = {0}, archives = {0}, sources = {0};
  jb_vector_t *lists[] = {&defines, &includes, &archives, &sources};
  hal_status_t status = HAL_OK;
  for (size_t i = 0; i < COUNTOF(lists) && status == HAL_OK; ++i)
    status = jh_list_init(lists[i]);
  for (int i = 7; i < argc && status == HAL_OK; ++i) {
    jb_vector_t *values = &defines;
    if (strcmp(argv[i], "--include-dir") == 0)
      values = &includes;
    else if (strcmp(argv[i], "--link-library") == 0)
      values = &archives;
    else if (strcmp(argv[i], "--source") == 0)
      values = &sources;
    if (values != &defines)
      ++i;
    status = i < argc ? jh_list_push(values, jh_span(argv[i])) : HAL_EINVAL;
  }
  test.options = (jh_esp_options_t){.base = root,
                                    .project = project,
                                    .target = argv[5],
                                    .board = argv[6],
                                    .assembly = "",
                                    .variant = "",
                                    .project_config = "",
                                    .sources = &sources,
                                    .defines = &defines,
                                    .include_dirs = &includes,
                                    .link_libraries = &archives};
  if (status == HAL_OK && esp_fixture_model(&test, root, project, "firmware")) {
    e->build_dir = esp_resolve(e, out, root);
    e->log = stderr;
    if (strcmp(action, "esp-model") == 0) {
      esp_json_t json = {0};
      if (esp_materialize(e) && esp_json_begin(e, &json)) {
        const jh_esp_model_t *m = &e->model;
        esp_json_list(&json, "requestedFeatures", &m->requested);
        esp_json_list(&json, "resolvedFeatures", &m->resolved);
        esp_json_list(&json, "integrationSources", &m->integration_sources);
        esp_json_list(&json, "componentDependencies",
                      &m->component_dependencies);
        esp_json_list(&json, "privateDependencies", &m->private_dependencies);
        esp_json_list(&json, "managedFrameworks", &m->managed_frameworks);
        esp_json_end(&json);
        if (esp_storage(e, json.status))
          puts(jb_string_data(&json.text));
      }
      jb_string_destroy(&json.text);
    } else if (strcmp(action, "esp-abi") == 0) {
      jb_vector_t command = {0};
      if (esp_list_init(e, &command) && esp_abi_command(e, &command))
        puts(esp_join_list(e, &command, "\n"));
      jh_list_destroy(&command);
    } else {
      e->idf_version = fixture_env("JH_TEST_ESP_VERSION");
      e->idf_commit = fixture_env("JH_TEST_ESP_COMMIT");
      e->idf_dir = fixture_env("JH_TEST_ESP_SDK");
      if (esp_environment_capture(e, &e->environment)) {
        e->exported = true;
        if (strcmp(action, "esp-provenance") == 0)
          (void)esp_collect_toolchain(e);
        else if (strcmp(action, "esp-flash") == 0) {
          test.options.port = fixture_env("JH_TEST_ESP_PORT");
          (void)esp_flash(e, fixture_env("JH_TEST_MANIFEST_SHA256"));
        } else {
          size_t images = 0;
          char digest[65] = {0};
          (void)esp_validate_artifacts(e, &images, NULL, digest);
        }
      }
      jh_list_destroy(&e->environment);
    }
  }
  const int code = status == HAL_OK && esp_ok(e) ? 0 : 1;
  if (code != 0 && e->failure != NULL)
    fprintf(stderr, "%s\n", jb_string_data(&test.failure.message));
  esp_library_case_destroy(&test);
  for (size_t i = 0; i < COUNTOF(lists); ++i)
    jh_list_destroy(lists[i]);
  return code;
}

static bool supported_closure(const jh_esp_model_t *model) {
  const jb_json_tree_view_t supported =
      jh_json_field(model->target_descriptor->root, "supportedFeatures");
  if (jh_json_count(supported) != jb_vector_size(&model->resolved))
    return false;
  for (size_t i = 0; i < jh_json_count(supported); ++i) {
    jb_json_span_t symbol =
        jh_build_descriptor_text(jh_json_item(supported, i), NULL, NULL);
    if (symbol.length >= 2 &&
        memcmp(symbol.data + symbol.length - 2, "=1", 2) == 0)
      symbol.length -= 2;
    if (!jh_list_contains(&model->resolved, symbol))
      return false;
  }
  return true;
}

static bool external_header_contract(jh_esp_t *e, const char *work) {
  e->build_dir = esp_join(e, work, "esp-model");
  if (!esp_ok(e) || !esp_materialize(e))
    return false;
  const char *generated = esp_join(e, e->build_dir, JH_ESP_GENERATED_DIR);
  const char *contract = esp_join(e, generated, "jh_esp_idf_project.json");
  const char *header =
      esp_posix(e, esp_join(e, e->model.config_dir, "hal_project_config.h"));
  jb_json_tree_view_t root = {0};
  jb_json_tree_t *json = esp_load_json(e, contract, true, &root);
  const jb_json_span_t header_path =
      jh_build_descriptor_text(root, "projectConfigHeader", "path");
  const bool matches = esp_ok(e) && esp_absolute(header) &&
                       jh_span_equal(header_path, jh_span(header));
  jb_json_tree_destroy(json);
  return matches;
}

static void check_esp_sdkconfig_defaults(const char *root, const char *work) {
  static const char info[] = "CONFIG_LOG_DEFAULT_LEVEL_INFO=y\n";
  static const char warn[] = "CONFIG_LOG_DEFAULT_LEVEL_WARN=y\n";
  jb_string_t project = {0}, source = {0}, defaults = {0};
  (void)jb_string_init(&project, jb_heap_allocator());
  (void)jb_string_init(&source, jb_heap_allocator());
  (void)jb_string_init(&defaults, jb_heap_allocator());
  esp_library_case_t test = {0};
  const bool prepared =
      jh_path_join(work, "esp-defaults-project", &project) == HAL_OK &&
      jb_fs_mkdir(jb_string_data(&project), true) == HAL_OK &&
      jh_path_join(jb_string_data(&project), "app.c", &source) == HAL_OK &&
      jh_path_join(jb_string_data(&project), "sdkconfig.defaults", &defaults) ==
          HAL_OK &&
      write_text(jb_string_data(&source), "void app_start(void) {}\n") &&
      write_text(jb_string_data(&defaults), info) &&
      esp_library_model(&test, root, work, "", "", false,
                        jb_string_data(&project));
  expect(prepared, "ESP-IDF sdkconfig project fixture");
  if (prepared) {
    jh_esp_t *e = &test.context;
    e->build_dir = esp_join(e, work, "esp-defaults-build");
    const char *sdkconfig = esp_join(e, e->build_dir, "sdkconfig");
    expect(esp_materialize(e) && write_text(sdkconfig, info) &&
               esp_materialize(e) && esp_is_file(sdkconfig),
           "unchanged ESP-IDF defaults preserve the configured sdkconfig");
    expect(write_text(jb_string_data(&defaults), warn) && esp_materialize(e) &&
               !esp_exists(sdkconfig),
           "changed ESP-IDF defaults discard a stale sdkconfig");
  }
  esp_library_case_destroy(&test);
  jb_string_destroy(&defaults);
  jb_string_destroy(&source);
  jb_string_destroy(&project);
}

static void check_esp_device_tree_output(const char *root, const char *work) {
  esp_library_case_t test = {0};
  jb_temp_dir_t *directory = NULL;
  jb_string_t config = {0};
  jh_failure_t failure;
  jh_failure_init(&failure);
  const bool ready =
      jb_string_init(&config, jb_heap_allocator()) == HAL_OK &&
      jh_path_join(root, "tests/fixtures/device_tree/hal/library", &config) ==
          HAL_OK &&
      jh_process_scratch(&directory, &failure) == HAL_OK &&
      esp_library_model(&test, root, work, jb_string_data(&config), "", false,
                        NULL);
  expect(ready, "ESP-IDF device tree fixture");
  if (ready) {
    jh_esp_t *e = &test.context;
    e->build_dir = esp_resolve(e, jb_temp_dir_path(directory), work);
    const char *generated = esp_join(e, e->build_dir, JH_ESP_GENERATED_DIR);
    const char *hardware = esp_join(e, generated, "jh_hardware.h");
    expect(
        esp_materialize(e) && esp_is_file(hardware),
        "ESP-IDF generates device tree inputs in an approved external output");
  }
  esp_library_case_destroy(&test);
  if (directory != NULL)
    expect(jb_temp_dir_remove(&directory) == HAL_OK, "remove ESP-IDF output");
  jh_failure_destroy(&failure);
  jb_string_destroy(&config);
}

static void check_esp_library_models(const char *root, const char *work) {
  esp_library_case_t test = {0};
  const jh_esp_model_t *model = &test.context.model;
  expect(esp_library_model(&test, root, work, "", "", false, NULL) &&
             jb_vector_size(&model->requested) == 0 &&
             jh_list_contains(&model->resolved, jh_span("HAL_ENABLE_FREERTOS")),
         "ESP32-S3 library defaults resolve the required core features");
  esp_library_case_destroy(&test);

  expect(esp_library_model(&test, root, work, "", "", true, NULL) &&
             supported_closure(model),
         "ESP32-S3 all-features matches the registry closure");
  esp_library_case_destroy(&test);

  jb_string_t config = {0}, header = {0};
  (void)jb_string_init(&config, jb_heap_allocator());
  (void)jb_string_init(&header, jb_heap_allocator());
  if (jh_path_join(work, "ESP config", &config) != HAL_OK ||
      jh_path_join(jb_string_data(&config), "hal_project_config.h", &header) !=
          HAL_OK ||
      jb_fs_mkdir(jb_string_data(&config), true) != HAL_OK ||
      !write_text(
          jb_string_data(&header),
          "#pragma once\n"
          "#define JH_PROJECT_VARIANTS(X) X(WIDE, \"Wide\", EXAMPLE_WIDE=1)\n"
          "#define HAL_ENABLE_UART 1\n"
          "#if defined(EXAMPLE_WIDE)\n#define HAL_ENABLE_CRC\n#endif\n")) {
    expect(false, "ESP32-S3 external project config fixture");
    goto done;
  }

  const char *directory = jb_string_data(&config);
  expect(
      esp_library_model(&test, root, work, directory, "", false, NULL) &&
          jb_vector_size(&model->requested) == 1 &&
          jh_list_contains(&model->requested, jh_span("HAL_ENABLE_UART")) &&
          jh_list_contains(
              &model->project_include_dirs,
              jh_span(esp_posix(&test.context, model->config_dir))) &&
          external_header_contract(&test.context, work),
      "ESP32-S3 external config supplies a feature, include and header path");
  esp_library_case_destroy(&test);

  expect(esp_library_model(&test, root, work, directory, "WIDE", false, NULL) &&
             jb_vector_size(&model->requested) == 2 &&
             jh_list_contains(&model->requested, jh_span("HAL_ENABLE_CRC")) &&
             jh_list_contains(&model->requested, jh_span("HAL_ENABLE_UART")) &&
             jh_list_contains(&model->compile_definitions,
                              jh_span("EXAMPLE_WIDE=1")),
         "ESP32-S3 variant enables its definitions and features");
  esp_library_case_destroy(&test);

  expect(
      !esp_library_model(&test, root, work, directory, "NARROW", false, NULL) &&
          strstr(jb_string_data(&test.failure.message), "[JH-CFG-VARIANT]") !=
              NULL,
      "ESP32-S3 rejects an undeclared variant");
  esp_library_case_destroy(&test);
done:
  jb_string_destroy(&header);
  jb_string_destroy(&config);
  check_esp_sdkconfig_defaults(root, work);
  check_esp_device_tree_output(root, work);
}

typedef struct {
  FILE *log;
  const char *config, *text;
  jb_file_lock_t *lock;
  jh_process_directory_lock_t *project_lock;
  unsigned polls;
  bool released;
} lock_wait_t;

/* Once the build announces that it waits for the lock, change the project
 * configuration and release the lock. Give up after about ten seconds of
 * polls instead of letting a build that never announces wait forever. */
static bool lock_wait_canceled(void *context) {
  lock_wait_t *wait = context;
  if (!wait->released && wait->project_lock != NULL)
    wait->released = write_text(wait->config, wait->text) &&
                     jh_process_unlock_directory(&wait->project_lock) == HAL_OK;
  else if (!wait->released && ftell(wait->log) > 0)
    wait->released = write_text(wait->config, wait->text) &&
                     jb_file_lock_release(&wait->lock) == HAL_OK;
  return !wait->released && ++wait->polls > 2000;
}

/* esp-wait <root> <project> <output> <target> <board> <header>: jh esp build
 * of a project whose hal_project_config.h becomes the contents of header
 * while the build waits for the build lock this program holds.
 * esp-wait-flash takes the same arguments with a destination and replacement
 * file instead of board and header. Flash uses the model's default output. */
static int esp_wait_fixture(char **argv) {
  static const jb_vector_t none = {0};
  const bool flash = strcmp(argv[1], "esp-wait-flash") == 0;
  const bool project_wait = strcmp(argv[1], "esp-wait-project") == 0;
#ifdef _WIN32
  if (project_wait)
    return 64;
#endif
  jb_string_t lock = {0}, config = {0}, log = {0};
  jb_file_data_t header = {0};
  lock_wait_t wait = {0};
  jh_failure_t failure;
  jh_failure_init(&failure);
  jh_esp_result_t result;
  jh_esp_result_init(&result);
  const bool ready =
      jb_string_init(&lock, jb_heap_allocator()) == HAL_OK &&
      jb_string_init(&config, jb_heap_allocator()) == HAL_OK &&
      jb_string_init(&log, jb_heap_allocator()) == HAL_OK &&
      jh_path_join(argv[4], ".jh-build.lock", &lock) == HAL_OK &&
      (flash ? jb_string_assign(&config, argv[6], strlen(argv[6]))
             : jh_path_join(argv[3],
                            project_wait ? "device_tree.json"
                                         : "hal_project_config.h",
                            &config)) == HAL_OK &&
      jh_path_join(argv[4], "esp-wait.log", &log) == HAL_OK &&
      jb_file_read(argv[7], 4096, &header) == HAL_OK &&
      jb_fs_mkdir(argv[4], true) == HAL_OK &&
      (project_wait ? jh_process_lock_directory(argv[3], &wait.project_lock)
                    : jb_file_lock_acquire(jb_string_data(&lock), 0, NULL, NULL,
                                           &wait.lock)) == HAL_OK &&
      (wait.log = fopen(jb_string_data(&log), "w+b")) != NULL;
  int code = 70;
  if (ready) {
    jb_string_t text = {0};
    if (jb_string_init(&text, jb_heap_allocator()) == HAL_OK &&
        jb_string_append(&text, (const char *)header.data, header.length) ==
            HAL_OK) {
      wait.config = jb_string_data(&config);
      wait.text = jb_string_data(&text);
      const jh_esp_options_t options = {.root = argv[2],
                                        .base = argv[2],
                                        .action = flash ? JH_ESP_ACTION_FLASH
                                                        : JH_ESP_ACTION_BUILD,
                                        .project = argv[3],
                                        .target = argv[5],
                                        .board = flash ? "" : argv[6],
                                        .assembly = "",
                                        .name = "",
                                        .output = flash ? "" : argv[4],
                                        .variant = "",
                                        .idf_dir = "",
                                        .port = flash ? "fixture-port" : "",
                                        .project_config = "",
                                        .sources = &none,
                                        .include_dirs = &none,
                                        .link_libraries = &none,
                                        .defines = &none,
                                        .log = wait.log,
                                        .canceled = lock_wait_canceled,
                                        .cancel_context = &wait};
      (void)jh_esp_run(&options, &result, &failure);
      code = !wait.released ? 2 : failure.exit_code;
      if (failure.status != HAL_OK)
        (void)fprintf(stderr, "%s\n", jb_string_data(&failure.message));
    }
    jb_string_destroy(&text);
  }
  if (wait.log != NULL)
    (void)fclose(wait.log);
  (void)jb_file_lock_release(&wait.lock);
  (void)jh_process_unlock_directory(&wait.project_lock);
  jb_file_release(&header);
  jh_esp_result_destroy(&result);
  jh_failure_destroy(&failure);
  jb_string_destroy(&log);
  jb_string_destroy(&config);
  jb_string_destroy(&lock);
  return code;
}

/* Replace the original application just as esptool begins. Its positional
 * arguments must still point to the bytes verified from the previous build,
 * staged in TMPDIR. As under idf.py flash, esptool runs in the build
 * directory, where it reads esptool.cfg, and receives ESPPORT and ESPBAUD. */
static int fixture_esptool_write(int argc, char **argv) {
  const char *marker = fixture_env("JH_TEST_ESP_FLASH_MARKER");
  if (marker && !write_text(marker, "esptool write invoked\n"))
    return 2;
  if (!esp_is_file("sdkconfig"))
    return 5;
  if (strcmp(argv[1], "-m") != 0) {
    if (!file_is(argv[1], "# fixture wrapper"))
      return 5;
    puts("configured wrapper");
  }
  static const char *const names[] = {"ESPPORT", "ESPBAUD", "TMPDIR"};
  for (size_t i = 0; i < COUNTOF(names); ++i) {
    const char *value = fixture_env(names[i]);
    printf("%s=%s\n", names[i], value != NULL ? value : "");
  }
  const char *staged = fixture_env("TMPDIR");
  if (staged == NULL || *staged == '\0')
    return 6;
  const char *app = fixture_env("JH_TEST_ESP_ORIGINAL_APP");
  if (app && !write_text(app, "replacement application"))
    return 2;
  const char *ccache = fixture_env("JH_TEST_EXPECT_CCACHE");
  if (ccache && (!fixture_env("IDF_CCACHE_ENABLE") ||
                 strcmp(ccache, fixture_env("IDF_CCACHE_ENABLE")) != 0 ||
                 !fixture_env("PATH") ||
                 !strstr(fixture_env("PATH"), "fixture-tool-directory")))
    return 2;
  for (int i = 3; i < argc; ++i) {
    if (strncmp(argv[i], "0x", 2) != 0) {
      puts(argv[i]);
      continue;
    }
    const char *offset = argv[i];
    jb_file_data_t image = {0};
    if (++i == argc || strncmp(argv[i], staged, strlen(staged)) != 0)
      return 6;
    if (jb_file_read(argv[i], 128, &image) != HAL_OK)
      return 3;
    printf("%s ", offset);
    const bool written =
        fwrite(image.data, 1, image.length, stdout) == image.length;
    puts("");
    jb_file_release(&image);
    if (!written)
      return 4;
  }
  return fixture_env("JH_TEST_ESP_FLASH_FAIL") ? 17 : 0;
}

/* Stand in for both interpreters of esp setup. The SDK must receive a
 * separate bytecode cache, and a check must leave it untouched. */
static int setup_interpreter(int argc, char **argv, const char *installed) {
  if (argc == 4 && strcmp(argv[1], "-c") == 0) {
    if (strcmp(argv[3], "[\"esp-coredump\",\"esptool\"]") != 0)
      return 2;
    printf("{\"missing\":[],\"versions\":{\"esp-coredump\":\"%s\","
           "\"esptool\":\"5.3.1\"}}\n",
           esp_is_file(installed) ? "1.16.0" : "1.17.0");
    return 0;
  }
  if (argc > 2 && strcmp(argv[1], "-m") == 0 && strcmp(argv[2], "pip") == 0) {
    bool changed = false;
    if (jb_file_write_atomic(installed, "ok", 2, false, &changed) != HAL_OK)
      return 3;
  } else {
    const char *cache = fixture_env("PYTHONPYCACHEPREFIX");
    if (argc < 5 || strstr(argv[1], "idf_tools.py") == NULL || !cache)
      return 4;
    if (!fixture_env("PYTHONDONTWRITEBYTECODE") &&
        jb_fs_mkdir(cache, true) != HAL_OK)
      return 5;
  }
  return component_request(argc, argv);
}

static int run_fixture(int argc, char **argv) {
  /* The fixture copies this binary under SDK tool names to exercise the
   * provenance and Ninja checks through real child processes. */
  if (fixture_env("JH_TEST_ESP_SDK") != NULL) {
    const char *name = esp_name(argv[0]);
    if (argc == 7 && strstr(argv[1], "idf_tools.py") != NULL &&
        strcmp(argv[4], "export") == 0) {
      if (!fixture_env("PYTHONPYCACHEPREFIX") ||
          !fixture_env("IDF_DEACTIVATE_FILE_PATH"))
        return 2;
      printf("IDF_PYTHON_ENV_PATH=%s\nIDF_CCACHE_ENABLE=1\n",
             fixture_env("JH_TEST_ESP_SDK"));
      puts("PATH=fixture-tool-directory"
#ifdef _WIN32
           ";%PATH%"
#else
           ":$PATH"
#endif
      );
      return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--version") == 0) {
      if (strstr(name, "-gcc") != NULL)
        puts("xtensa-esp-elf-gcc fixture esp-1.2");
      else if (strncmp(name, "ninja", 5) == 0) {
        const char *version = fixture_env("JH_TEST_NINJA_VERSION");
        puts(version != NULL ? version : "1.11.2");
      } else
        puts("Python 3.12.3");
      return 0;
    }
    if (argc > 4 && strcmp(argv[2], "esptool") == 0)
      return fixture_esptool_write(argc, argv);
    if (argc == 4 && strcmp(argv[1], "-m") == 0 &&
        strcmp(argv[2], "esptool") == 0) {
      const char *version = fixture_env("JH_TEST_ESPTOOL_VERSION");
      printf("esptool v%s\n", version != NULL ? version : "5.0.0");
      return 0;
    }
    if (argc == 4 && strcmp(argv[1], "-c") == 0 &&
        strcmp(argv[3], "[\"esptool\",\"idf-monitor\"]") == 0) {
      const char *versions = fixture_env("JH_TEST_PYTHON_VERSIONS");
      if (versions == NULL)
        return 2;
      puts(versions);
      return 0;
    }
    if (strncmp(name, "ninja", 5) == 0 && argc >= 3 &&
        strcmp(argv[argc - 2], "-n") == 0 &&
        strcmp(argv[argc - 1], "firmware.elf") == 0) {
      if (!fixture_env("JH_ESP_IDF_GENERATED_DIR") ||
          !fixture_env("JH_ESP_IDF_PROJECT_CONFIG"))
        return 1;
      if (argc == 5)
        puts("ninja explain: output obj older than most recent input "
             "/src/edited.h");
      else if (fixture_env("JH_TEST_NINJA_STALE"))
        puts("[1/1] CC obj");
      else
        puts("ninja: no work to do.");
      return 0;
    }
  }
  if (argc == 8 && (strcmp(argv[1], "esp-wait") == 0 ||
                    strcmp(argv[1], "esp-wait-flash") == 0 ||
                    strcmp(argv[1], "esp-wait-project") == 0))
    return esp_wait_fixture(argv);
  if (argc >= 7 && strncmp(argv[1], "esp-", 4) == 0)
    return esp_fixture(argc, argv);
  if (argc > 5 && strcmp(argv[1], "-P") == 0 &&
      strstr(argv[2], "jh_components.cmake") != NULL &&
      strcmp(argv[3], "--") == 0 && strcmp(argv[4], "component") == 0)
    return component_request(argc - 2, argv + 2);
  if (argc > 3 && strcmp(argv[2], "component") == 0)
    return component_request(argc, argv);
  if (argc != 4)
    return 64;
  if (strcmp(argv[2], "configure") == 0) {
    jh_failure_t failure;
    jh_failure_init(&failure);
    const int code = configure(argv[3], argv[1], false, &failure)
                         ? 0
                         : (failure.exit_code != 0 ? failure.exit_code : 1);
    jh_failure_destroy(&failure);
    return code;
  }
  jb_string_t work = {0}, build = {0}, rules = {0}, prefix = {0}, archive = {0},
              cwd = {0}, self = {0};
  (void)jb_string_init(&cwd, jb_heap_allocator());
  (void)jb_string_init(&self, jb_heap_allocator());
  jh_failure_t located;
  jh_failure_init(&located);
  /* The configure child of check_credentials_configure is this program. */
  const bool found = jh_working_directory(&cwd, &located) == HAL_OK &&
                     jh_process_executable(argv[0], jb_string_data(&cwd), false,
                                           &self, &located) == HAL_OK;
  jh_failure_destroy(&located);
  self_path = jb_string_data(&self);
  (void)jb_string_init(&work, jb_heap_allocator());
  (void)jb_string_init(&build, jb_heap_allocator());
  (void)jb_string_init(&rules, jb_heap_allocator());
  (void)jb_string_init(&prefix, jb_heap_allocator());
  (void)jb_string_init(&archive, jb_heap_allocator());
  /* The install rules outlast a few polls of the callback, then write the
   * archive the install requires. */
  static const char script[] =
      "execute_process(COMMAND \"${CMAKE_COMMAND}\" -E sleep 0.5)\n"
      "file(WRITE \"${CMAKE_INSTALL_PREFIX}/lib/libJaszczurHAL.a\" "
      "\"!<arch>\\n\")\n";
  if (!found || !prepend_path(argv[2]) ||
      jh_path_join(argv[1], "library-api", &work) != HAL_OK ||
      !remove_tree(jb_string_data(&work)) ||
      jh_path_join(jb_string_data(&work), "build", &build) != HAL_OK ||
      jb_fs_mkdir(jb_string_data(&build), true) != HAL_OK ||
      jh_path_join(jb_string_data(&build), "cmake_install.cmake", &rules) !=
          HAL_OK ||
      !write_text(jb_string_data(&rules), script) ||
      jh_path_join(jb_string_data(&work), "prefix", &prefix) != HAL_OK ||
      jh_path_join(jb_string_data(&prefix), "lib/libJaszczurHAL.a", &archive) !=
          HAL_OK) {
    expect(false, "fixtures");
    goto done;
  }
  const char *b = jb_string_data(&build), *p = jb_string_data(&prefix);
  const char *base = jb_string_data(&work);
  jb_fs_info_t info;
  hal_status_t status;

  cancel_state_t running = {0, 0, false};
  expected_state = &running;
  expect(install(b, p, base, canceled, &running, &status) == 0 &&
             status == HAL_OK,
         "install with a callback that does not cancel");
  expect(running.calls > 0, "the callback is polled while cmake runs");
  expect(running.foreign == 0, "the callback receives the caller's context");
  expect(jb_fs_status(jb_string_data(&archive), false, &info) == HAL_OK,
         "the completed install wrote the archive");

  expect(remove_tree(p), "remove the installed prefix");
  cancel_state_t stop = {0, 0, true};
  expected_state = &stop;
  expect(install(b, p, base, canceled, &stop, &status) == 130 &&
             status == HAL_ECANCELED,
         "a true callback cancels with exit code 130");
  expect(stop.calls > 0 && stop.foreign == 0,
         "the canceling callback receives the caller's context");

  expect(remove_tree(p), "remove the canceled prefix");
  expect(install(b, p, base, NULL, NULL, &status) == 0 && status == HAL_OK,
         "install without a callback");
  check_esp_library_models(argv[3], base);
  check_clear_directory(base);
  check_credentials_configure(base);
done:
  expect(remove_tree(jb_string_data(&work)), "remove the fixtures");
  jb_string_destroy(&archive);
  jb_string_destroy(&prefix);
  jb_string_destroy(&rules);
  jb_string_destroy(&build);
  jb_string_destroy(&work);
  jb_string_destroy(&self);
  jb_string_destroy(&cwd);
  return failures == 0 ? 0 : 1;
}

int main(int argc, char **argv) {
  jh_failure_t failure;
  jh_failure_init(&failure);
  const jh_esp_options_t options = {0};
  jh_esp_t esp = {.options = &options, .failure = &failure};
  int result = 70;
  if (esp_environment_capture(&esp, &fixture_environment)) {
    const char *installed = fixture_env("JH_TEST_ESP_SETUP");
    result = installed ? setup_interpreter(argc, argv, installed)
                       : run_fixture(argc, argv);
  }
  jh_list_destroy(&fixture_environment);
  jh_failure_destroy(&failure);
  return result;
}
