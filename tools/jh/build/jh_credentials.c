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

static bool read_host(jh_esp_t *e, const char *project,
                      const char *explicit_path, jb_json_tree_t **tree,
                      jb_json_tree_view_t *root) {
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

static const char *program(jh_esp_t *e, const char *name,
                           const char *explicit_path, const char *managed) {
  const char *const candidates[] = {explicit_path, managed};
  for (size_t i = 0; i < COUNTOF(candidates) && esp_ok(e); ++i) {
    if (candidates[i] != NULL && candidates[i][0] != '\0') {
      const char *path = resolved(e, candidates[i]);
      if (esp_is_file(path))
        return path;
    }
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

static const char *toolchain(jh_esp_t *e,
                             const jh_credentials_build_options_t *o,
                             jb_json_tree_view_t host, bool riscv) {
  const char *compiler =
      riscv ? "riscv32-unknown-elf-gcc" : "arm-none-eabi-gcc";
  const char *legacy = strcmp(o->target, "rp2040") == 0 ? "RP2040_TOOLCHAIN_BIN"
                       : strcmp(o->target, "stm32g474") == 0
                           ? "STM32_TOOLCHAIN_BIN"
                           : NULL;
  const char *managed = host_field(e, host, riscv ? "riscv" : "gnu-arm");
  const char *const candidates[] = {
      o->toolchain_bin,
      legacy != NULL ? esp_environment_get(&e->environment, legacy) : NULL,
      esp_environment_get(&e->environment, "CREDENTIALS_TOOLCHAIN_BIN"),
      *managed != '\0' ? esp_parent(e, resolved(e, managed)) : NULL,
      riscv ? esp_join(e, e->repo_root, "third_party/riscv-toolchain") : NULL,
  };
  for (size_t i = 0; i < COUNTOF(candidates) && esp_ok(e); ++i) {
    const char *found = compiler_in(e, candidates[i], compiler);
    if (found != NULL)
      return found;
  }
  if (!riscv) {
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
      return esp_storage(e, jb_file_write_atomic(marker, signature,
                                                 sizeof signature - 1, false,
                                                 &changed));
    }
    if (status != HAL_OK)
      return esp_storage(e, status);
  } else if (read != HAL_OK && read != HAL_EOVERFLOW) {
    return esp_storage(e, read);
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
  if (!read_host(&e, project, o->host_environment, &host, &host_root))
    goto done;
  const char *cmake =
      program(&e, "cmake", o->cmake, host_field(&e, host_root, "cmake"));
  const char *ninja =
      program(&e, "ninja", o->ninja, host_field(&e, host_root, "ninja"));
  const char *recipe = esp_join(&e, e.repo_root, "link_libraries/credentials");
  const char *output =
      o->build_dir != NULL
          ? resolved(&e, o->build_dir)
          : esp_join(&e, esp_join(&e, project, "build"), o->target);
  e.build_dir = output;
  const char *archive = esp_join(&e, output, "libCredentials.a");
  if (!esp_ok(&e))
    goto done;
  if (!o->dry_run) {
    if (!esp_is_file(esp_join(&e, project, "Credentials.cpp")) ||
        !esp_is_file(esp_join(&e, project, "config/CredentialsData.local.h")) ||
        !esp_is_file(
            esp_join(&e, project, "config/MacHostMapping.local.cpp"))) {
      (void)ESP_FAIL(
          &e,
          jh_span("Credentials sources or local configuration are missing in "),
          jh_span(project));
      goto done;
    }
    hal_status_t status = jb_fs_mkdir(output, true);
    if (status == HAL_OK)
      status = jb_file_lock_acquire(esp_join(&e, output, ".jh-build.lock"),
                                    UINT32_MAX, o->canceled, NULL, &lock);
    if (status != HAL_OK) {
      (void)jh_fail(
          failure, status, status == HAL_ECANCELED ? 130 : 1,
          JH_PARTS(jh_span("Cannot lock Credentials build directory: "),
                   jh_span(output)));
      goto done;
    }
  }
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
  if (esp_ok(&e) &&
      esp_storage(&e,
                  jb_string_append(&plan->archive, archive, strlen(archive))) &&
      !o->dry_run && verify_build_tree(&e, tree, &plan->configure) &&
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

static bool copy_template(jh_esp_t *e, const char *source,
                          const char *destination) {
  jb_fs_info_t source_info = {0};
  if (jb_fs_status(source, false, &source_info) != HAL_OK ||
      source_info.kind != JB_FS_REGULAR)
    return ESP_FAIL(e,
                    jh_span("Expected a regular Credentials template file: "),
                    jh_span(source));
  jb_file_data_t data = {0};
  bool changed = false;
  if (esp_read(e, source, &data))
    (void)esp_storage(e, jb_file_write_atomic(destination, data.data,
                                              data.length, false, &changed));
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

static bool generate_local(jh_esp_t *e, const char *config, bool test,
                           bool staged) {
  const char *const names[] = {"CredentialsData", "MacHostMapping"};
  const char *const suffixes[] = {".h", ".cpp"};
  const char *destinations[COUNTOF(names)] = {0};
  bool missing[COUNTOF(names)] = {0};
  bool need_write = false;
  for (size_t i = 0; i < COUNTOF(names) && esp_ok(e); ++i) {
    destinations[i] = esp_join(e, config,
                               ESP_TEXT(e, jh_span(names[i]), jh_span(".local"),
                                        jh_span(suffixes[i])));
    missing[i] = !check_local(e, destinations[i], test);
    need_write = need_write || missing[i];
  }
  if (!esp_ok(e) || !need_write)
    return esp_ok(e);

  jb_file_lock_t *lock = NULL;
  if (!staged) {
    const char *lock_path = esp_join(e, config, ".jh-configure.lock");
    if (!esp_ok(e) ||
        !esp_storage(
            e, jb_file_lock_acquire(lock_path, UINT32_MAX, NULL, NULL, &lock)))
      return false;
    for (size_t i = 0; i < COUNTOF(names) && esp_ok(e); ++i)
      missing[i] = !check_local(e, destinations[i], test);
  }
  for (size_t i = 0; i < COUNTOF(names) && esp_ok(e); ++i) {
    if (!missing[i] || check_local(e, destinations[i], test))
      continue;
    const char *source = esp_join(e, config,
                                  ESP_TEXT(e, jh_span(names[i]),
                                           jh_span(test ? ".test" : ".example"),
                                           jh_span(suffixes[i])));
    (void)copy_template(e, source, destinations[i]);
  }
  if (lock != NULL)
    (void)esp_storage(e, jb_file_lock_release(&lock));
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
  jb_temp_dir_t *staging = NULL;
  if (!esp_ok(e) || !esp_storage(e, jb_fs_mkdir(parent, true)) ||
      !esp_storage(e, jb_temp_dir_create(parent, &staging)))
    return false;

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
  if (esp_ok(e) &&
      generate_local(e, esp_join(e, payload, "config"), test, true))
    (void)esp_storage(e, jb_fs_rename(payload, destination));
  (void)esp_storage(e, jb_temp_dir_remove(&staging));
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
  (void)generate_local(&e, config, test, false);
done:
  jh_list_destroy(&e.strings);
  return failure->status;
}
