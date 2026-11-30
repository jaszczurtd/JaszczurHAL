/* The C API of the library commands around their child processes:
 * jh_library_install runs `cmake --install` of a fixture build directory.
 * The cancellation callback receives the caller's own context, a true result
 * stops the child with exit code 130, and no callback runs it to the end.
 * Check the ESP-IDF library model and generated project contract without
 * running the SDK.
 * Usage: jh_library_test <work dir> <cmake executable> <HAL root> */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "jh_build_support.h"
#include "jh_esp_internal.h"
#include "jh_json_check.h"
#include "jh_json_file.h"
#include "jh_library_build.h"
#include "jh_process_support.h"
#include <jb/filesystem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
  const char *old = getenv("PATH");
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
  e->repo_root = esp_resolve(e, root, work);
  const char *project =
      project_dir != NULL
          ? project_dir
          : esp_join(e, e->repo_root, "link_libraries/esp32_lib");
  return esp_ok(e) && esp_load_tables(e) &&
         esp_resolve_model(e, project, "esp32_lib");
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

int main(int argc, char **argv) {
  if (argc != 4)
    return 64;
  jb_string_t work = {0}, build = {0}, rules = {0}, prefix = {0}, archive = {0};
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
  if (!prepend_path(argv[2]) ||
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
done:
  expect(remove_tree(jb_string_data(&work)), "remove the fixtures");
  jb_string_destroy(&archive);
  jb_string_destroy(&prefix);
  jb_string_destroy(&rules);
  jb_string_destroy(&build);
  jb_string_destroy(&work);
  return failures == 0 ? 0 : 1;
}
