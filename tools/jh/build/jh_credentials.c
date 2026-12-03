#include "jh_credentials.h"
#include "jh_build_support.h"
#include "jh_esp_internal.h"
#include "jh_json_digest.h"
#include "jh_json_file.h"
#include "jh_process_support.h"
#include <jb/filesystem.h>
#include <jb/sha256.h>
#include <string.h>

#ifdef _WIN32
#define PATH_LIST_SEPARATOR ";"
#else
#define PATH_LIST_SEPARATOR ":"
#endif

static const char *resolved(jh_esp_t *e, const char *path) {
  return esp_resolve(e, esp_expand_user(e, path), e->options->base);
}

static const char *install_destination(jh_esp_t *e, const char *path) {
  jb_string_t absolute = {0};
  const char *result = "";
  if (esp_storage(e, jb_string_init(&absolute, jb_heap_allocator())) &&
      jh_unresolved_path(esp_expand_user(e, path), e->options->base, &absolute,
                         e->failure) == HAL_OK) {
    /* Keep the last entry intact, including an existing link with a trailing
     * slash. Resolve the parent so missing intermediate paths work as before.
     */
    const char *entry = jb_string_data(&absolute);
    jb_fs_info_t info = {0};
    if (jb_fs_status(entry, false, &info) == HAL_ENOENT) {
      size_t length = jb_string_size(&absolute);
      while (length > 1 && jh_build_separator(entry[length - 1]))
        --length;
      if (esp_storage(e, jb_string_resize(&absolute, length, '\0'))) {
        entry = jb_string_data(&absolute);
        result =
            esp_join(e, resolved(e, esp_parent(e, entry)), esp_name(entry));
      }
    } else {
      result = ESP_TEXT(e, jh_string_span(&absolute));
    }
  }
  jb_string_destroy(&absolute);
  return result;
}

static const char *host_field(jh_esp_t *e, jb_json_tree_view_t host,
                              const char *name) {
  return ESP_TEXT(e, jh_build_descriptor_text(host, "tools", name));
}

/* Record a failed file step with its path. Memory and limits exit with 4. */
static bool file_step(jh_esp_t *e, hal_status_t status, int exit_code,
                      const char *step, const char *path) {
  if (status != HAL_OK && esp_ok(e))
    (void)jh_fail(e->failure, status,
                  status == HAL_ENOMEM || status == HAL_EOVERFLOW ? 4
                                                                  : exit_code,
                  JH_PARTS(jh_span(step), jh_span(path)));
  return esp_ok(e);
}

static bool explicit_option(const char *value) {
  return value != NULL && value[0] != '\0';
}

static bool read_host(jh_esp_t *e, const char *project,
                      const char *explicit_path, jb_json_tree_t **tree,
                      jb_json_tree_view_t *root) {
  if (explicit_option(explicit_path)) {
    const char *path = resolved(e, explicit_path);
    if (esp_ok(e) && !esp_is_file(path))
      return ESP_FAIL(e, jh_span("--host-environment file not found: "),
                      jh_span(path));
  }
  const char *override =
      esp_environment_get(&e->environment, "JH_HOST_ENVIRONMENT");
  const char *compat =
      esp_environment_get(&e->environment, "JH_WINDOWS_HOST_ENVIRONMENT");
  const char *const candidates[] = {
      explicit_path,
      override,
      compat,
      esp_join(e, e->repo_root, ".build/windows/host-environment.json"),
      esp_join(e, esp_parent(e, project),
               "JaszczurHAL/.build/windows/host-environment.json"),
      esp_join(e, esp_parent(e, esp_parent(e, project)),
               "JaszczurHAL/.build/windows/host-environment.json"),
  };
  for (size_t i = 0; i < COUNTOF(candidates) && esp_ok(e); ++i) {
    if (candidates[i] == NULL || candidates[i][0] == '\0')
      continue;
    const char *path = resolved(e, candidates[i]);
    if (esp_ok(e) && esp_is_file(path)) {
      *tree =
          esp_load_json_with_limit(e, path, 16u * 1024u * 1024u, true, root);
      return esp_ok(e);
    }
  }
  return esp_ok(e);
}

static const char *find_on_path(jh_esp_t *e, const char *name) {
  if (!esp_ok(e))
    return NULL;
  jb_string_t path = {0};
  jh_failure_t lookup = {0};
  jh_failure_init(&lookup);
  const char *result = NULL;
  if (esp_storage(e, jb_string_init(&path, jb_heap_allocator()))) {
    const hal_status_t status =
        jh_process_executable(name, e->options->base, false, &path, &lookup);
    if (status == HAL_OK)
      result = ESP_TEXT(e, jh_string_span(&path));
    else if (status != HAL_ENOENT)
      (void)esp_storage(e, status);
  }
  jh_failure_destroy(&lookup);
  jb_string_destroy(&path);
  return result;
}

/* The --<name> option, which must name a file, else the managed record's
 * tool, else the one on PATH. */
static const char *program(jh_esp_t *e, const char *name,
                           const char *explicit_path, const char *managed) {
  if (explicit_option(explicit_path)) {
    const char *path = resolved(e, explicit_path);
    if (esp_ok(e) && !esp_is_file(path))
      (void)ESP_FAIL(e, jh_span("--"), jh_span(name),
                     jh_span(" executable not found: "), jh_span(path));
    return esp_ok(e) ? path : "";
  }
  if (managed[0] != '\0') {
    const char *path = resolved(e, managed);
    if (esp_is_file(path))
      return path;
  }
  const char *path = find_on_path(e, name);
  if (path != NULL)
    return resolved(e, path);
  (void)ESP_FAIL(e, jh_span(name), jh_span(" executable was not found"));
  return "";
}

static const char *compiler_in(jh_esp_t *e, const char *candidate,
                               const char *compiler) {
  if (candidate == NULL || candidate[0] == '\0' || !esp_ok(e))
    return NULL;
  const char *directory = resolved(e, candidate);
  const char *locations[] = {directory, esp_join(e, directory, "bin")};
  for (size_t i = 0; i < COUNTOF(locations) && esp_ok(e); ++i) {
    const char *path = esp_join(e, locations[i], compiler);
    if (esp_is_file(path) ||
        esp_is_file(ESP_TEXT(e, jh_span(path), jh_span(".exe"))))
      return locations[i];
  }
  return NULL;
}

typedef hal_status_t (*library_directory_fn)(
    const jh_library_build_options_t *options, bool prepare, jb_string_t *out,
    jh_failure_t *failure);

/* A directory the library build resolves (jh_library_pico_sdk or
 * jh_library_riscv_toolchain), prepared unless this is a dry run. */
static const char *library_directory(jh_esp_t *e,
                                     const jh_credentials_build_options_t *o,
                                     library_directory_fn resolve) {
  const jh_library_build_options_t library = {.root = o->root,
                                              .base = o->base,
                                              .log_to_stderr = o->log_to_stderr,
                                              .canceled = o->canceled};
  jb_string_t directory = {0};
  const char *result = "";
  if (esp_storage(e, jb_string_init(&directory, jb_heap_allocator())) &&
      resolve(&library, !o->dry_run, &directory, e->failure) == HAL_OK)
    result = resolved(e, jb_string_data(&directory));
  jb_string_destroy(&directory);
  return result;
}

static const char *toolchain(jh_esp_t *e,
                             const jh_credentials_build_options_t *o,
                             jb_json_tree_view_t host, bool riscv) {
  const char *compiler =
      riscv ? "riscv32-unknown-elf-gcc" : "arm-none-eabi-gcc";
  if (explicit_option(o->toolchain_bin)) {
    const char *found = compiler_in(e, o->toolchain_bin, compiler);
    if (found == NULL)
      (void)ESP_FAIL(e, jh_span("--toolchain-bin has no "), jh_span(compiler),
                     jh_span(": "), jh_span(resolved(e, o->toolchain_bin)));
    return esp_ok(e) ? found : "";
  }
  const char *legacy = strcmp(o->target, "rp2040") == 0 ? "RP2040_TOOLCHAIN_BIN"
                       : strcmp(o->target, "stm32g474") == 0
                           ? "STM32_TOOLCHAIN_BIN"
                           : NULL;
  const char *managed = host_field(e, host, riscv ? "riscv" : "gnu-arm");
  const char *const candidates[] = {
      legacy != NULL ? esp_environment_get(&e->environment, legacy) : NULL,
      esp_environment_get(&e->environment, "CREDENTIALS_TOOLCHAIN_BIN"),
      *managed != '\0' ? esp_parent(e, resolved(e, managed)) : NULL,
  };
  for (size_t i = 0; i < COUNTOF(candidates) && esp_ok(e); ++i) {
    const char *found = compiler_in(e, candidates[i], compiler);
    if (found != NULL)
      return found;
  }
  if (riscv) {
    /* The RISC-V toolchain of a Pico SDK library build. */
    const char *found = compiler_in(
        e, library_directory(e, o, jh_library_riscv_toolchain), compiler);
    if (found != NULL)
      return found;
  } else {
    const char *on_path = find_on_path(e, compiler);
    if (on_path != NULL)
      return resolved(e, esp_parent(e, on_path));
  }
  (void)ESP_FAIL(e, jh_span(riscv ? "RISC-V" : "ARM"),
                 jh_span(" toolchain was not found for "), jh_span(o->target));
  return "";
}

static void definition(jh_esp_t *e, jb_vector_t *argv, const char *key,
                       const char *value) {
  (void)esp_push(e, argv,
                 jh_span(ESP_TEXT(e, jh_span("-D"), jh_span(key), jh_span("="),
                                  jh_span(value))));
}

static bool compiler_args(jh_esp_t *e, const jh_credentials_build_options_t *o,
                          jb_json_tree_view_t host, jb_json_tree_view_t target,
                          jb_vector_t *argv) {
  const jb_json_span_t provider =
      jh_build_descriptor_text(target, "build", "provider");
  const bool pico = jh_span_equal(provider, jh_span("pico-sdk"));
  const bool stm32 = jh_span_equal(provider, jh_span("jh-stm32-baremetal"));
  if (jh_span_equal(provider, jh_span("esp-idf"))) {
    if (!esp_library_sdk(e, !o->dry_run))
      return false;
    const jb_json_span_t chip =
        jh_build_descriptor_text(target, "build", "idfTarget");
    const char *file =
        ESP_TEXT(e, jh_span("tools/cmake/toolchain-"), chip, jh_span(".cmake"));
    definition(e, argv, "CMAKE_TOOLCHAIN_FILE",
               esp_posix(e, esp_join(e, e->idf_dir, file)));
    definition(e, argv, "CREDENTIALS_IDF_TARGET", ESP_TEXT(e, chip));
    return esp_ok(e);
  }
  if (!pico && !stm32)
    return ESP_FAIL(e, jh_span("Target has no Credentials toolchain: "),
                    jh_span(o->target));

  const bool riscv =
      jh_span_equal(jh_build_descriptor_text(target, "architecture", "isa"),
                    jh_span("riscv32"));
  /* The Pico SDK of a Pico SDK library build, checked first as there. */
  const char *sdk = pico ? library_directory(e, o, jh_library_pico_sdk) : "";
  const char *bin = toolchain(e, o, host, riscv);
  if (!esp_ok(e))
    return false;
  const char *path = esp_environment_get(&e->environment, "PATH");
  const char *child_path =
      path != NULL && path[0] != '\0'
          ? ESP_TEXT(e, jh_span(bin), jh_span(PATH_LIST_SEPARATOR),
                     jh_span(path))
          : bin;
  (void)esp_environment_set(e, &e->environment, "PATH", child_path);
  if (pico) {
    definition(
        e, argv, "PICO_PLATFORM",
        ESP_TEXT(e, jh_build_descriptor_text(target, "build", "platform")));
    definition(e, argv, "PICO_SDK_PATH", esp_posix(e, sdk));
    definition(e, argv, "PICO_TOOLCHAIN_PATH", esp_posix(e, bin));
    return esp_ok(e);
  }

  definition(
      e, argv, "CMAKE_TOOLCHAIN_FILE",
      esp_posix(
          e, esp_join(e, e->repo_root,
                      "link_libraries/stm32_lib/toolchain_stm32g474.cmake")));
  const char *const keys[] = {"CMAKE_C_COMPILER", "CMAKE_CXX_COMPILER",
                              "CMAKE_AR", "CMAKE_RANLIB"};
  const char *const tools[] = {"gcc", "g++", "ar", "ranlib"};
  const char *suffix =
      esp_is_file(esp_join(e, bin, "arm-none-eabi-gcc.exe")) ? ".exe" : "";
  for (size_t i = 0; i < COUNTOF(keys) && esp_ok(e); ++i) {
    const char *name = ESP_TEXT(e, jh_span("arm-none-eabi-"), jh_span(tools[i]),
                                jh_span(suffix));
    definition(e, argv, keys[i], esp_posix(e, esp_join(e, bin, name)));
  }
  return esp_ok(e);
}

/* Called with the output directory locked, before CMake can change its cache.
 */
static bool verify_build_tree(jh_esp_t *e, const char *tree,
                              const jb_vector_t *configure) {
  jb_sha256_context_t sha;
  jb_sha256_init(&sha);
  for (size_t i = 0; i < jb_vector_size(configure); ++i) {
    const char *argument = esp_at(configure, i);
    jb_sha256_update(&sha, (const uint8_t *)argument, strlen(argument) + 1);
  }
  if (e->exported) {
    const char *tools = esp_environment_get(&e->environment, "IDF_TOOLS_PATH");
    const char *python =
        esp_environment_get(&e->environment, "IDF_PYTHON_ENV_PATH");
    const char *const sdk_tools[] = {tools, python};
    for (size_t i = 0; i < COUNTOF(sdk_tools); ++i) {
      const char *value = sdk_tools[i] != NULL ? sdk_tools[i] : "";
      jb_sha256_update(&sha, (const uint8_t *)value, strlen(value) + 1);
    }
  }
  uint8_t digest[32];
  char signature[65];
  jb_sha256_final(&sha, digest);
  jh_sha256_hex(digest, signature);

  const char *marker = esp_join(e, tree, ".jh-build-signature");
  if (!esp_ok(e))
    return false;
  jb_file_data_t stored = {0};
  const hal_status_t read = jb_file_read(marker, sizeof signature, &stored);
  const bool match = read == HAL_OK && stored.length == sizeof signature - 1 &&
                     memcmp(stored.data, signature, stored.length) == 0;
  jb_file_release(&stored);
  if (match)
    return true;
  if (read == HAL_ENOENT) {
    jb_fs_info_t info = {0};
    const hal_status_t status = jb_fs_status(tree, false, &info);
    const char *cache = esp_join(e, tree, "CMakeCache.txt");
    const char *files = esp_join(e, tree, "CMakeFiles");
    if (!esp_ok(e))
      return false;
    if (status == HAL_ENOENT ||
        (status == HAL_OK && info.kind == JB_FS_DIRECTORY &&
         jb_fs_status(cache, false, &info) == HAL_ENOENT &&
         jb_fs_status(files, false, &info) == HAL_ENOENT)) {
      bool changed = false;
      return file_step(e,
                       jb_file_write_atomic(marker, signature,
                                            sizeof signature - 1, false,
                                            &changed),
                       1, "Cannot write Credentials build signature: ", marker);
    }
    if (status != HAL_OK)
      return file_step(e, status, 1,
                       "Cannot check Credentials CMake tree: ", tree);
  } else if (read != HAL_OK && read != HAL_EOVERFLOW) {
    return file_step(e, read, 1,
                     "Cannot read Credentials build signature: ", marker);
  }
  return ESP_FAIL(
      e, jh_span("Credentials build configuration does not match "),
      jh_span(tree),
      jh_span(". Use a different --build-dir or remove this CMake tree."));
}

static bool run_command(jh_esp_t *e, const jb_vector_t *argv) {
  jb_vector_t args = {0};
  if (esp_list_init(e, &args))
    for (size_t i = 1; i < jb_vector_size(argv) && esp_ok(e); ++i)
      (void)esp_push(e, &args, jh_string_span(jh_list_at(argv, i)));
  int code = -1;
  const char *cmake = esp_at(argv, 0);
  const esp_process_t process = {.program = cmake,
                                 .arguments = &args,
                                 .environment = &e->environment,
                                 .mode = ESP_RUN_FORWARD};
  if (esp_ok(e)) {
    const hal_status_t status = esp_process(e, &process, &code);
    if (esp_ok(e) && (status != HAL_OK || code != 0))
      (void)jh_fail(e->failure, status == HAL_OK ? HAL_EIO : status,
                    code > 0 ? code : 1,
                    JH_PARTS(jh_span("Credentials CMake step failed: "),
                             jh_span(esp_at(argv, 1))));
  }
  jh_list_destroy(&args);
  return esp_ok(e);
}

void jh_credentials_plan_destroy(jh_credentials_plan_t *plan) {
  jh_list_destroy(&plan->configure);
  jh_list_destroy(&plan->build);
  jb_string_destroy(&plan->archive);
}

hal_status_t jh_credentials_build(const jh_credentials_build_options_t *o,
                                  const jh_board_registry_t *registry,
                                  jh_credentials_plan_t *plan,
                                  jh_failure_t *failure) {
  const jh_esp_options_t sdk = {
      .base = o->base, .idf_dir = "", .canceled = o->canceled};
  jh_esp_t e = {.options = &sdk,
                .failure = failure,
                .log = o->log_to_stderr ? stderr : stdout};
  jb_json_tree_t *host = NULL;
  jb_json_tree_view_t host_root = {0};
  jb_file_lock_t *lock = NULL;
  if (!esp_list_init(&e, &e.strings) ||
      !esp_environment_capture(&e, &e.environment) ||
      !esp_list_init(&e, &plan->configure) ||
      !esp_list_init(&e, &plan->build) ||
      !esp_storage(&e, jb_string_init(&plan->archive, jb_heap_allocator())))
    goto done;
  e.repo_root = resolved(&e, o->root);
  const char *project = resolved(&e, o->project);
  const jh_board_descriptor_t *target =
      jh_board_registry_find(&registry->targets, jh_span(o->target));
  if (target == NULL || !jh_build_library_provider(jh_build_descriptor_text(
                            target->root, "build", "provider"))) {
    jb_vector_t supported = {0};
    (void)esp_list_init(&e, &supported);
    for (size_t i = 0; i < jb_vector_size(&registry->targets) && esp_ok(&e);
         ++i) {
      const jh_board_descriptor_t *entry =
          jb_vector_const_at(&registry->targets, i);
      if (jh_build_library_provider(
              jh_build_descriptor_text(entry->root, "build", "provider")))
        (void)esp_push(&e, &supported, jh_string_span(&entry->id));
    }
    (void)jh_fail(failure, HAL_ECONFIG, 2,
                  JH_PARTS(jh_span("unknown target "), jh_span(o->target),
                           jh_span("; known targets: "),
                           jh_span(esp_join_list(&e, &supported, ", "))));
    jh_list_destroy(&supported);
    goto done;
  }
  if (!o->dry_run &&
      (!esp_is_file(esp_join(&e, project, "Credentials.cpp")) ||
       !esp_is_file(esp_join(&e, project, "config/CredentialsData.local.h")) ||
       !esp_is_file(
           esp_join(&e, project, "config/MacHostMapping.local.cpp")))) {
    (void)ESP_FAIL(
        &e,
        jh_span("Credentials sources or local configuration are missing in "),
        jh_span(project));
    goto done;
  }
  if (explicit_option(o->toolchain_bin)) {
    const char *directory = resolved(&e, o->toolchain_bin);
    if (esp_ok(&e) && !esp_is_dir(directory)) {
      (void)ESP_FAIL(&e, jh_span("--toolchain-bin directory not found: "),
                     jh_span(directory));
      goto done;
    }
  }
  if (!read_host(&e, project, o->host_environment, &host, &host_root))
    goto done;
  const char *cmake =
      program(&e, "cmake", o->cmake, host_field(&e, host_root, "cmake"));
  const char *ninja =
      program(&e, "ninja", o->ninja, host_field(&e, host_root, "ninja"));
  const char *recipe = esp_join(&e, e.repo_root, "link_libraries/credentials");
  /* An empty value selects the default, as --output does for HAL libraries. */
  const char *output =
      explicit_option(o->build_dir)
          ? resolved(&e, o->build_dir)
          : esp_join(&e, esp_join(&e, project, "build"), o->target);
  e.build_dir = output;
  const char *archive = esp_join(&e, output, "libCredentials.a");
  const char *tree = esp_join(&e, output, ".jh-cmake");
  const char *const configure[] = {cmake, "-S", recipe, "-B",
                                   tree,  "-G", "Ninja"};
  for (size_t i = 0; i < COUNTOF(configure) && esp_ok(&e); ++i)
    (void)esp_push(&e, &plan->configure, jh_span(configure[i]));
  definition(&e, &plan->configure, "CMAKE_MAKE_PROGRAM", esp_posix(&e, ninja));
  if (!compiler_args(&e, o, host_root, target->root, &plan->configure))
    goto done;
  definition(&e, &plan->configure, "CREDENTIALS_TARGET", o->target);
  definition(&e, &plan->configure, "CREDENTIALS_JASZCZURHAL_ROOT",
             esp_posix(&e, e.repo_root));
  definition(&e, &plan->configure, "CREDENTIALS_ARCHIVE_DIR",
             esp_posix(&e, output));
  definition(&e, &plan->configure, "CREDENTIALS_PROJECT_DIR",
             esp_posix(&e, project));
  const char *const build[] = {cmake, "--build", tree, "--target",
                               "Credentials"};
  for (size_t i = 0; i < COUNTOF(build) && esp_ok(&e); ++i)
    (void)esp_push(&e, &plan->build, jh_span(build[i]));
  if (!esp_ok(&e) ||
      !esp_storage(
          &e, jb_string_append(&plan->archive, archive, strlen(archive))) ||
      o->dry_run)
    goto done;
  /* Create the output only after every tool and SDK was found. */
  hal_status_t status = jb_fs_mkdir(output, true);
  if (status == HAL_OK)
    status = jb_file_lock_acquire(esp_join(&e, output, ".jh-build.lock"),
                                  UINT32_MAX, o->canceled, NULL, &lock);
  if (status != HAL_OK) {
    (void)jh_fail(failure, status, status == HAL_ECANCELED ? 130 : 1,
                  JH_PARTS(jh_span("Cannot lock Credentials build directory: "),
                           jh_span(output)));
    goto done;
  }
  if (verify_build_tree(&e, tree, &plan->configure) &&
      run_command(&e, &plan->configure) && run_command(&e, &plan->build) &&
      !esp_is_file(archive))
    (void)ESP_FAIL(&e,
                   jh_span("Expected Credentials archive was not generated: "),
                   jh_span(archive));
done:
  if (lock != NULL)
    (void)esp_storage(&e, jb_file_lock_release(&lock));
  jb_json_tree_destroy(host);
  jh_list_destroy(&e.environment);
  jh_list_destroy(&e.strings);
  return failure->status;
}

static bool local_exists(jh_esp_t *e, const char *path) {
  jb_fs_info_t info = {0};
  const hal_status_t status = jb_fs_status(path, false, &info);
  if (status == HAL_OK)
    return true;
  if (status != HAL_ENOENT)
    (void)jh_fail(
        e->failure, status, 2,
        JH_PARTS(jh_span("Cannot check local file: "), jh_span(path)));
  return false;
}

/* The bytes of a regular template file; a link is refused. */
static bool read_template(jh_esp_t *e, const char *source,
                          jb_file_data_t *data) {
  jb_fs_info_t info = {0};
  if (jb_fs_status(source, false, &info) != HAL_OK ||
      info.kind != JB_FS_REGULAR)
    return ESP_FAIL(e,
                    jh_span("Expected a regular Credentials template file: "),
                    jh_span(source));
  return esp_read(e, source, data);
}

static bool copy_template(jh_esp_t *e, const char *source,
                          const char *destination) {
  jb_file_data_t data = {0};
  bool changed = false;
  if (read_template(e, source, &data))
    (void)file_step(e,
                    jb_file_write_atomic(destination, data.data, data.length,
                                         false, &changed),
                    3, "Cannot write Credentials file: ", destination);
  jb_file_release(&data);
  return esp_ok(e);
}

static bool check_local(jh_esp_t *e, const char *path, bool test) {
  const bool present = local_exists(e, path);
  if (present && esp_ok(e)) {
    if (test)
      (void)jh_fail(e->failure, HAL_EEXIST, 2,
                    JH_PARTS(jh_span("refusing to replace existing local "
                                     "configuration with test data: "),
                             jh_span(path)));
    else if (!esp_is_file(path))
      (void)ESP_FAIL(e, jh_span("Expected a regular Credentials local file: "),
                     jh_span(path));
  }
  return present;
}

/* Create the missing local files of config from the examples, or from the
 * test data. Every source is read before the first file is created, and
 * publication never replaces a file that appears meanwhile, for example saved
 * by an editor. A failure removes the files this run created, so the caller
 * keeps other jh runs out of config until this returns: one must not accept
 * a file that a failing --test run removes again. */
static bool generate_local(jh_esp_t *e, const char *config, bool test) {
  static const char *const names[] = {"CredentialsData", "MacHostMapping"};
  static const char *const suffixes[] = {".h", ".cpp"};
  const char *destinations[COUNTOF(names)] = {0};
  bool missing[COUNTOF(names)] = {0}, created[COUNTOF(names)] = {0};
  jb_file_data_t sources[COUNTOF(names)] = {{0}};
  for (size_t i = 0; i < COUNTOF(names) && esp_ok(e); ++i) {
    destinations[i] = esp_join(e, config,
                               ESP_TEXT(e, jh_span(names[i]), jh_span(".local"),
                                        jh_span(suffixes[i])));
    missing[i] = !check_local(e, destinations[i], test);
  }
  for (size_t i = 0; i < COUNTOF(names) && esp_ok(e); ++i)
    if (missing[i])
      (void)read_template(
          e,
          esp_join(e, config,
                   ESP_TEXT(e, jh_span(names[i]),
                            jh_span(test ? ".test" : ".example"),
                            jh_span(suffixes[i]))),
          &sources[i]);
  for (size_t i = 0; i < COUNTOF(names) && esp_ok(e); ++i) {
    if (!missing[i])
      continue;
    (void)file_step(e,
                    jh_process_publish_new(destinations[i], sources[i].data,
                                           sources[i].length, &created[i]),
                    3,
                    "Cannot create Credentials local file: ", destinations[i]);
    /* A file created meanwhile stays; test data must not join it. */
    if (esp_ok(e) && !created[i] && test)
      (void)jh_fail(e->failure, HAL_EEXIST, 2,
                    JH_PARTS(jh_span("refusing to replace existing local "
                                     "configuration with test data: "),
                             jh_span(destinations[i])));
  }
  for (size_t i = 0; i < COUNTOF(names); ++i) {
    if (!esp_ok(e) && created[i])
      (void)jb_fs_remove(destinations[i], false);
    jb_file_release(&sources[i]);
  }
  return esp_ok(e);
}

/* Append directory and each missing ancestor, innermost first: the
 * directories a following jb_fs_mkdir(directory, true) creates. */
static bool missing_directories(jh_esp_t *e, const char *directory,
                                jb_vector_t *missing) {
  for (const char *path = directory; esp_ok(e);) {
    jb_fs_info_t info = {0};
    if (jb_fs_status(path, false, &info) != HAL_ENOENT ||
        !esp_push(e, missing, jh_span(path)))
      break;
    const char *parent = esp_parent(e, path);
    if (strcmp(parent, path) == 0)
      break;
    path = parent;
  }
  return esp_ok(e);
}

static bool install_template(jh_esp_t *e, const char *source,
                             const char *destination, bool test) {
  if (!esp_ok(e))
    return false;
  if (local_exists(e, destination)) {
    (void)jh_fail(
        e->failure, HAL_EEXIST, 2,
        JH_PARTS(jh_span("refusing to overwrite existing Credentials: "),
                 jh_span(destination)));
    return false;
  }
  const char *const directory_names[] = {"config", "src"};
  for (size_t i = 0; i < COUNTOF(directory_names) && esp_ok(e); ++i) {
    jb_fs_info_t info = {0};
    const char *directory = esp_join(e, source, directory_names[i]);
    if (jb_fs_status(directory, false, &info) != HAL_OK ||
        info.kind != JB_FS_DIRECTORY)
      return ESP_FAIL(e, jh_span("Expected a Credentials template directory: "),
                      jh_span(directory));
  }
  const char *parent = esp_parent(e, destination);
  jb_vector_t created = {0};
  jb_temp_dir_t *staging = NULL;
  if (!esp_list_init(e, &created))
    return false;
  if (!missing_directories(e, parent, &created) ||
      !file_step(e, jb_fs_mkdir(parent, true), 3,
                 "Cannot create Credentials parent directory: ", parent) ||
      !file_step(e, jb_temp_dir_create(parent, &staging), 3,
                 "Cannot create a Credentials staging directory in ", parent))
    goto done;

  // Copy only public template files. A configured template may have ignored
  // local files and archives in the same tree.
  static const char *const files[] = {
      ".gitignore",
      "Credentials.cpp",
      "Credentials.h",
      "MacHostMapping.h",
      "src/Credentials.h",
      "README.md",
      "config/CredentialsData.example.h",
      "config/CredentialsData.test.h",
      "config/MacHostMapping.example.cpp",
      "config/MacHostMapping.test.cpp",
  };
  const char *payload = esp_join(e, jb_temp_dir_path(staging), "Credentials");
  for (size_t i = 0; i < COUNTOF(files) && esp_ok(e); ++i) {
    const char *input = esp_join(e, source, files[i]);
    (void)copy_template(e, input, esp_join(e, payload, files[i]));
  }
  const char *translation = esp_join(e, source, "README.pl.md");
  if (esp_ok(e) && esp_is_file(translation))
    (void)copy_template(e, translation, esp_join(e, payload, "README.pl.md"));
  if (esp_ok(e) && generate_local(e, esp_join(e, payload, "config"), test))
    (void)file_step(e, jb_fs_rename(payload, destination), 3,
                    "Cannot install Credentials at ", destination);
done:
  if (staging != NULL) {
    const hal_status_t removed = jb_temp_dir_remove(&staging);
    (void)file_step(e, removed, 3,
                    "Cannot remove the Credentials staging directory ",
                    removed == HAL_OK ? "" : jb_temp_dir_path(staging));
  }
  /* A failed installation also removes the parents it created, while they
   * stay empty. */
  for (size_t i = 0; !esp_ok(e) && i < jb_vector_size(&created); ++i)
    if (jb_fs_remove(esp_at(&created, i), false) != HAL_OK)
      break;
  jh_list_destroy(&created);
  return esp_ok(e);
}

hal_status_t jh_credentials_configure(const char *project, const char *source,
                                      const char *base, bool test,
                                      jh_failure_t *failure) {
  const jh_esp_options_t options = {.base = base};
  jh_esp_t e = {.options = &options, .failure = failure};
  if (!esp_list_init(&e, &e.strings))
    return failure->status;
  if (source != NULL) {
    const char *destination = install_destination(&e, project);
    (void)install_template(&e, resolved(&e, source), destination, test);
    goto done;
  }
  const char *root = resolved(&e, project);
  const char *config = esp_join(&e, root, "config");
  if (!esp_is_dir(config)) {
    (void)ESP_FAIL(&e,
                   jh_span("Credentials configuration directory is missing: "),
                   jh_span(config));
    goto done;
  }
  /* The lock leaves no file in config. */
  jh_process_directory_lock_t *lock = NULL;
  if (file_step(&e, jh_process_lock_directory(config, &lock), 1,
                "Cannot lock Credentials configuration: ", config)) {
    (void)generate_local(&e, config, test);
    (void)file_step(&e, jh_process_unlock_directory(&lock), 1,
                    "Cannot unlock Credentials configuration: ", config);
  }
done:
  jh_list_destroy(&e.strings);
  return failure->status;
}
