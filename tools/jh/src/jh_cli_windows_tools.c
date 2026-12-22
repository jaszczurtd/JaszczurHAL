#include "jh_build_support.h"
#include "jh_component_archive.h"
#include "jh_component_install.h"
#include "jh_esp_internal.h"
#include "jh_host_tools.h"
#include "jh_json_digest.h"
#include <jb/archive.h>
#include <jb/filesystem.h>
#include <jb/installer.h>
#include <jb/installer_source.h>
#include <string.h>

#ifdef _WIN32
#include <ctype.h>
#include <stdlib.h>
#include <windows.h>

typedef struct {
  const char *name, *prefix, *probe;
} win_recipe_t;

static const win_recipe_t recipes[] = {{"cmake", "CMAKE", "--version"},
                                       {"ninja", "NINJA", "--version"},
                                       {"gnu-arm", "GNU_ARM", "--version"},
                                       {"openocd", "OPENOCD", "--version"},
                                       {"picotool", "PICOTOOL", "version"}};

typedef struct {
  jh_cli_t *ctx;
  const win_recipe_t *recipe;
  const char *version, *asset, *digest, *name, *exclude, *cache;
  const char *staging;
} win_tool_t;

static bool file_exists(const char *path) {
  jb_fs_info_t info = {0};
  return jb_fs_status(path, true, &info) == HAL_OK &&
         info.kind == JB_FS_REGULAR;
}

static const char *parent(jh_cli_t *ctx, const char *path) {
  return jh_cli_path(ctx, "..", path, false);
}

static bool siblings(jh_cli_t *ctx, const char *program,
                     const char *const *names, size_t count) {
  const char *dir = parent(ctx, program);
  for (size_t i = 0; i < count; ++i)
    if (!file_exists(jh_cli_path(ctx, names[i], dir, false)))
      return false;
  return true;
}

static const char *probe_output(jh_cli_t *ctx, const char *program,
                                const char *arg, bool include_error) {
  const char *const args[] = {arg, NULL};
  jh_process_capture_t output = {0};
  uint32_t code;
  const hal_status_t status =
      jh_host_capture(program, ctx->base, args, 15000, &output, &code);
  const char *combined = NULL;
  if (status == HAL_OK && code == 0) {
    const jb_json_span_t extra =
        include_error ? jh_string_span(&output.error) : jh_span("");
    combined = jh_cli_text(
        ctx, JH_PARTS(jh_string_span(&output.out), jh_span("\n"), extra));
  }
  jh_host_capture_destroy(&output);
  return combined;
}

static bool word_char(char c) { return isalnum((unsigned char)c) || c == '_'; }

/* The private installer accepts mixed-case banners and picotool commands
 * listed as individual words in either output stream. */
static bool mentions(const char *text, const char *term, bool whole_word) {
  const size_t n = strlen(term);
  for (const char *p = text; *p; ++p) {
    if (_strnicmp(p, term, n) != 0)
      continue;
    if (!whole_word || ((p == text || !word_char(p[-1])) && !word_char(p[n])))
      return true;
  }
  return false;
}

static bool picotool_ready(win_tool_t *tool, const char *program,
                           const char *combined, bool shared) {
  const char *tag = strstr(combined, "picotool v");
  if (tag == NULL || mentions(combined, "without usb support", false))
    return false;
  tag += strlen("picotool v");
  const size_t length = strspn(tool->version, "0123456789.");
  if (!length || strspn(tag, "0123456789.") != length ||
      strncmp(tag, tool->version, length) != 0)
    return false;
  const char *lines = probe_output(tool->ctx, program, "help", !shared);
  if (!lines)
    return false;
  if (shared)
    return strstr(lines, "picotool load ") &&
           strstr(lines, "picotool verify ") &&
           strstr(lines, "picotool reboot ") && strstr(lines, "picotool seal ");
  return mentions(lines, "load", true) && mentions(lines, "verify", true) &&
         mentions(lines, "reboot", true) && mentions(lines, "seal", true);
}

static bool version_ready(const char *text, bool cmake, bool shared) {
  const char *version = text + strcspn(text, "0123456789");
  char *tail = NULL;
  unsigned long major;
  for (;;) {
    major = strtoul(version, &tail, 10);
    if (*tail == '.' && jh_ascii_is_digit(tail[1]))
      break;
    if (shared || !*tail)
      return false;
    version = tail + strcspn(tail, "0123456789");
  }
  const unsigned long minor = strtoul(tail + 1, &tail, 10);
  if (cmake)
    return major == 3 && minor >= 20;
  const unsigned long patch = *tail == '.' && jh_ascii_is_digit(tail[1])
                                  ? strtoul(tail + 1, NULL, 10)
                                  : 0;
  return major || minor || patch;
}

static bool compatible(void *opaque, const char *program) {
  win_tool_t *tool = opaque;
  jh_cli_t *ctx = tool->ctx;
  const char *name = tool->recipe->name;
  const bool shared = !ctx->args.present[opt_riscv_gcc];
  const char *combined = probe_output(ctx, program, tool->recipe->probe, true);
  if (!combined)
    return false;
  if (strcmp(name, "picotool") == 0)
    return picotool_ready(tool, program, combined, shared);
  if (strcmp(name, "openocd") == 0) {
    const char *banner = "Open On-Chip Debugger 0.12";
    return (shared ? strstr(combined, banner) != NULL
                   : mentions(combined, banner, false)) &&
           jh_ide_has_all_debug_scripts(ctx, program);
  }
  if (!version_ready(combined, strcmp(name, "cmake") == 0, shared))
    return false;
  if (strcmp(name, "gnu-arm") == 0) {
    static const char *const suite[] = {
        "arm-none-eabi-g++.exe",     "arm-none-eabi-ar.exe",
        "arm-none-eabi-ranlib.exe",  "arm-none-eabi-objcopy.exe",
        "arm-none-eabi-objdump.exe", "arm-none-eabi-gdb.exe"};
    return (shared ? strstr(combined, "arm-none-eabi") != NULL
                   : mentions(combined, "arm-none-eabi", false)) &&
           siblings(ctx, program, suite, COUNTOF(suite));
  }
  return true;
}

typedef struct {
  win_tool_t *tool;
  const char *directory;
  const char **match;
  unsigned depth;
} lookup_t;

static hal_status_t find_entry(void *opaque, const char *name,
                               const jb_fs_info_t *info) {
  lookup_t *lookup = opaque;
  if (info->kind == JB_FS_DIRECTORY) {
    if (lookup->depth == 16)
      return HAL_EOVERFLOW;
    lookup_t subtree = {
        lookup->tool,
        jh_cli_path(lookup->tool->ctx, name, lookup->directory, false),
        lookup->match, lookup->depth + 1};
    return jb_fs_list_utf8(subtree.directory, find_entry, &subtree);
  }
  if (info->kind != JB_FS_REGULAR || _stricmp(name, lookup->tool->name) != 0)
    return HAL_OK;
  if (*lookup->match)
    return HAL_EEXIST;
  *lookup->match =
      jh_cli_path(lookup->tool->ctx, name, lookup->directory, false);
  return lookup->tool->ctx->failure.status;
}

static hal_status_t find_binary(win_tool_t *tool, const char *directory,
                                const char **path) {
  lookup_t lookup = {tool, directory, path, 0};
  const hal_status_t status = jb_fs_list_utf8(directory, find_entry, &lookup);
  return status != HAL_OK ? status : *path ? HAL_OK : HAL_ENOENT;
}

static hal_status_t extract_win_tool(const char *archive, void *opaque) {
  win_tool_t *tool = opaque;
  const char *const excluded[] = {tool->exclude, NULL};
  const jb_archive_options_t options = {.max_entries = 131072,
                                        .max_total_bytes = UINT64_C(3) << 30,
                                        .max_file_bytes = UINT64_C(1) << 29,
                                        .format = JB_ARCHIVE_ZIP,
                                        .exclusions =
                                            *tool->exclude ? excluded : NULL,
                                        .canceled = jh_cli_canceled};
  jb_archive_result_t result;
  const hal_status_t status =
      jb_archive_extract(archive, tool->staging, &options, &result);
  if (status != HAL_OK)
    fprintf(stderr, "%s: %s (%s)\n", tool->recipe->name, result.message,
            result.entry);
  return status == HAL_OK
             ? jb_tool_archive_contents(tool->staging, false, jh_cli_canceled)
             : status;
}

static hal_status_t prepare_win_tool(const char *directory, void *opaque) {
  win_tool_t *tool = opaque;
  tool->staging = directory;
  const jb_download_options_t options = {.max_bytes = UINT64_C(1) << 30,
                                         .canceled = jh_cli_canceled,
                                         .connect_timeout_ms = 15000,
                                         .max_attempts = 3,
                                         .max_redirects = 10,
                                         .retry_delay_ms = 1000};
  const jb_download_policy_t policy = {.idle_timeout_ms = 30000,
                                       .use_proxy_environment = true};
  jb_download_result_t result = {0};
  const hal_status_t status = jb_install_fetch_with_policy(
      tool->asset, tool->digest, tool->cache, &options, &policy, UINT32_MAX,
      extract_win_tool, tool, &result);
  if (status != HAL_OK && result.message[0])
    fprintf(stderr, "%s: %s\n", tool->recipe->name, result.message);
  return status;
}

static hal_status_t verify_win_tool(const char *directory, void *opaque) {
  win_tool_t *tool = opaque;
  const char *program = NULL;
  hal_status_t status =
      jb_tool_archive_contents(directory, true, jh_cli_canceled);
  if (status == HAL_OK)
    status = find_binary(tool, directory, &program);
  return status == HAL_OK && !compatible(tool, program) ? HAL_ECONFIG : status;
}

static bool win_pin(jh_cli_t *ctx, const char *root, win_tool_t *tool) {
  const char *suffix[] = {"_VERSION", "_URL", "_SHA256", "_EXECUTABLE",
                          "_EXCLUDE"};
  jh_component_field_t fields[COUNTOF(suffix)] = {0};
  for (size_t i = 0; i < COUNTOF(fields); ++i)
    fields[i].key = jh_cli_text(ctx, JH_PARTS(jh_span("WINDOWS_"),
                                              jh_span(tool->recipe->prefix),
                                              jh_span(suffix[i])));
  const size_t count = strcmp(tool->recipe->name, "openocd") == 0
                           ? COUNTOF(fields)
                           : COUNTOF(fields) - 1;
  if (!jh_component_read_pin(
          ctx,
          jh_cli_path(ctx, "third_party/windows_tools_version.conf", root,
                      false),
          fields, count))
    return false;
  tool->version = fields[0].value;
  tool->asset = fields[1].value;
  tool->digest = fields[2].value;
  tool->name = fields[3].value;
  tool->exclude = count == COUNTOF(fields) ? fields[4].value : "";
  return jh_cli_require(
      ctx,
      tool->version[0] &&
              strspn(tool->version,
                     "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnop"
                     "qrstuvwxyz0123456789._+-") == strlen(tool->version) &&
              tool->name[0] && !strpbrk(tool->name, "\\/:") &&
              strspn(tool->exclude,
                     "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnop"
                     "qrstuvwxyz0123456789./_?-") == strlen(tool->exclude)
          ? HAL_OK
          : HAL_ECONFIG,
      3, "invalid Windows archive pin");
}

/* Keep the original URL/digest pin, version stamp and content manifest for
 * installations outside the shared installer. The OpenOCD ZIP contains one
 * excluded filename, whose exact spelling is part of the stamp. */
static const char *private_tool(win_tool_t *tool, const char *root,
                                const char *directory) {
  jh_cli_t *ctx = tool->ctx;
  const char *const excluded[] = {tool->exclude, NULL};
  char digest[65];
  jh_sha256_data_hex(tool->exclude, strlen(tool->exclude), digest);
  const char *stamp = jh_cli_text(
      ctx, JH_PARTS(jh_span(tool->recipe->name), jh_span("|"),
                    jh_span(tool->version), jh_span("|"), jh_span(tool->digest),
                    jh_span("|exclude-"), jh_span(digest)));
  const jh_component_archive_t spec = {.root = root,
                                       .directory = directory,
                                       .name = tool->name,
                                       .url = tool->asset,
                                       .sha256 = tool->digest,
                                       .stamp = stamp,
                                       .exclusions =
                                           *tool->exclude ? excluded : NULL,
                                       .check = ctx->args.present[opt_check],
                                       .verify = compatible,
                                       .context = tool};
  bool changed = false;
  if (ctx->failure.status != HAL_OK)
    return NULL;
  return jh_component_archive(ctx, &spec, &changed);
}

static const char *shared_tool(win_tool_t *tool, const char *tools,
                               const char *directory) {
  jh_cli_t *ctx = tool->ctx;
  tool->cache = jh_cli_path(ctx, "downloads", tools, false);
  const char *stamp = jh_cli_text(
      ctx, JH_PARTS(jh_span("windows|1|"), jh_span(tool->asset), jh_span("|"),
                    jh_span(tool->digest), jh_span("|"), jh_span(tool->name),
                    jh_span("|"), jh_span(tool->exclude)));
  bool changed = false;
  const jb_install_options_t options = {.destination = directory,
                                        .stamp = stamp,
                                        .check_only =
                                            ctx->args.present[opt_check],
                                        .lock_timeout_ms = UINT32_MAX,
                                        .canceled = jh_cli_canceled,
                                        .verify = verify_win_tool,
                                        .prepare = prepare_win_tool,
                                        .context = tool};
  const char *program = NULL;
  if (ctx->failure.status != HAL_OK)
    return NULL;
  hal_status_t status = jb_install_tree(&options, &changed);
  if (status == HAL_OK && options.check_only && changed)
    status = HAL_ECONFIG;
  if (status == HAL_OK)
    status = find_binary(tool, directory, &program);
  if (status != HAL_OK) {
    (void)jh_cli_error(ctx, status, status == HAL_ECANCELED ? 130 : 3,
                       JH_PARTS(jh_span("cannot ensure Windows tool "),
                                jh_span(tool->recipe->name), jh_span(" in "),
                                jh_span(directory)));
    return NULL;
  }
  return program;
}

static const char *resolve_recipe(jh_cli_t *ctx, const char *root,
                                  const char *tools,
                                  const win_recipe_t *recipe) {
  win_tool_t tool = {.ctx = ctx, .recipe = recipe};
  if (!win_pin(ctx, root, &tool))
    return NULL;
  const char *name =
      jh_cli_text(ctx, JH_PARTS(jh_span(recipe->name), jh_span("-"),
                                jh_span(tool.version)));
  const char *directory = jh_cli_path(ctx, name, tools, false);
  const char *candidate = ctx->args.present[opt_prefer_managed]
                              ? NULL
                              : jh_host_program(ctx, tool.name);
  if (candidate && !jh_build_inside(candidate, directory)) {
    const char *resolved = jh_cli_path(ctx, candidate, ctx->base, true);
    if (ctx->failure.status == HAL_OK &&
        !jh_build_inside(resolved, directory) && compatible(&tool, candidate)) {
      fprintf(stderr, "Resolved %s (system): %s\n", recipe->name, candidate);
      return candidate;
    }
  }
  const char *program = ctx->args.present[opt_riscv_gcc]
                            ? private_tool(&tool, root, directory)
                            : shared_tool(&tool, tools, directory);
  if (program)
    fprintf(stderr, "Resolved %s (managed): %s\n", recipe->name, program);
  return program;
}

static bool arm_probe(jh_cli_t *ctx, const char *program, const char *build) {
  /* The probe exercises the real build root's path length even in --check. */
  if (!jh_cli_require(ctx, jb_fs_mkdir(build, true), 3,
                      "cannot create GNU Arm probe directory"))
    return false;
  jb_temp_dir_t *scratch = NULL;
  if (!jh_cli_require(ctx, jb_temp_dir_create(build, &scratch), 3,
                      "cannot stage GNU Arm self-check"))
    return false;
  const char *cwd = jb_temp_dir_path(scratch);
  const char *source = jh_cli_path(ctx, "cstdlib_probe.cpp", cwd, false);
  const char *object = jh_cli_path(ctx, "cstdlib_probe.o", cwd, false);
  const char *cxx =
      jh_cli_path(ctx, "arm-none-eabi-g++.exe", parent(ctx, program), false);
  static const char test[] = "#include <cstdlib>\nint main() { return 0; }\n";
  bool changed = false;
  const char *const args[] = {"-mcpu=cortex-m0plus",
                              "-mthumb",
                              "-mfloat-abi=soft",
                              "-c",
                              source,
                              "-o",
                              object,
                              NULL};
  if (jh_cli_require(
          ctx,
          jb_file_write_atomic(source, test, sizeof test - 1, false, &changed),
          3, "cannot prepare GNU Arm self-check")) {
    uint32_t code;
    const char *output = jh_host_output(ctx, cxx, cwd, args, 60000, &code);
    if (code != 0 || !file_exists(object))
      (void)jh_cli_error(
          ctx, HAL_ECONFIG, 3,
          JH_PARTS(jh_span("GNU Arm self-check could not compile <cstdlib>. "
                           "Use a shorter physical tools/build root. "),
                   jh_span(output)));
  }
  (void)jh_cli_require(ctx, jb_temp_dir_remove(&scratch), 3,
                       "cannot remove GNU Arm probe");
  return ctx->failure.status == HAL_OK;
}

static void write_state(jh_cli_t *ctx, const char *relative, const char *root,
                        esp_json_t *json, jh_esp_t *e) {
  esp_json_end(json);
  if (!jh_cli_ok(ctx, json->status))
    return;
  const char *path = jh_cli_path(ctx, relative, root, false);
  const char *text = esp_dumps(e, jh_string_span(&json->text));
  if (ctx->failure.status == HAL_OK) {
    bool changed = false;
    const bool check = ctx->args.present[opt_check];
    hal_status_t status =
        jb_file_write_atomic(path, text, strlen(text), check, &changed);
    if (status == HAL_OK && check && changed)
      status = HAL_ECONFIG;
    (void)jh_cli_error(
        ctx, status, 3,
        JH_PARTS(jh_span("cannot verify or publish tool state: "),
                 jh_span(path)));
  }
}

static void write_tool_paths(esp_json_t *json, const char *const *paths,
                             const char *riscv) {
  for (size_t i = 0; i < COUNTOF(recipes); ++i)
    esp_json_string(json, recipes[i].name, jh_span(paths[i]));
  esp_json_string(json, "riscv", jh_span(riscv));
}

static void publish_tools(jh_cli_t *ctx, const char *root, const char *tools,
                          const char *build, const char *const *paths,
                          const char *riscv) {
  jh_esp_t e = {.failure = &ctx->failure};
  esp_json_t resolved = {0}, host = {0};
  jb_file_lock_t *lock = NULL;
  if (!ctx->args.present[opt_check]) {
    const char *path =
        jh_cli_path(ctx, ".jh-resolved-tools.lock", tools, false);
    if (ctx->failure.status != HAL_OK ||
        !jh_cli_require(ctx, jb_fs_mkdir(tools, true), 3,
                        "cannot create Windows tool root") ||
        !jh_cli_require(ctx,
                        jb_file_lock_acquire(path, UINT32_MAX, jh_cli_canceled,
                                             NULL, &lock),
                        3, "cannot lock Windows tool state"))
      return;
  }
  if (esp_list_init(&e, &e.strings) && esp_json_begin(&e, &resolved)) {
    write_tool_paths(&resolved, paths, riscv);
    write_state(ctx, "resolved-tools.json", tools, &resolved, &e);
    if (ctx->args.present[opt_python] && ctx->failure.status == HAL_OK &&
        esp_json_begin(&e, &host)) {
      esp_json_u64(&host, "schemaVersion", 1);
      esp_json_string(&host, "toolsRoot", jh_span(tools));
      esp_json_string(&host, "buildRoot", jh_span(build));
      esp_json_string(&host, "python",
                      jh_span(jh_cli_path(ctx, ctx->args.values[opt_python],
                                          ctx->base, true)));
      esp_json_object(&host, "tools");
      write_tool_paths(&host, paths, riscv);
      esp_json_object_end(&host);
      write_state(ctx, ".build/windows/host-environment.json", root, &host, &e);
    }
  }
  jb_vector_destroy(&host.workspace);
  jb_string_destroy(&host.text);
  jb_vector_destroy(&resolved.workspace);
  jb_string_destroy(&resolved.text);
  jh_list_destroy(&e.strings);
  (void)jh_cli_require(ctx, jb_file_lock_release(&lock), 3,
                       "cannot release Windows tool-state lock");
}

static bool resolve_tools(jh_cli_t *ctx, const char *root, const char *tools,
                          const char **paths) {
  const bool shared = !ctx->args.present[opt_riscv_gcc];
  if (shared && !jh_cli_ok(ctx, jb_download_global_init()))
    return false;
  for (size_t i = 0; i < COUNTOF(recipes) && ctx->failure.status == HAL_OK; ++i)
    paths[i] = resolve_recipe(ctx, root, tools, &recipes[i]);
  if (shared)
    jb_download_global_cleanup();
  return ctx->failure.status == HAL_OK;
}

static const char *resolve_riscv(jh_cli_t *ctx, const char *root,
                                 const char *cmake) {
  /* In the private layout jh_components.cmake already checked the archive
   * and the compiler version below the caller's tools root. */
  if (ctx->args.present[opt_riscv_gcc])
    return jh_cli_path(ctx, ctx->args.values[opt_riscv_gcc], ctx->base, true);
  const char *base = NULL, *shared = NULL;
  if (!jh_component_roots(ctx, root, &base, &shared))
    return NULL;
  bool changed = false;
  return jh_component_shared_tool(ctx, base, shared, cmake, JB_TOOL_WINDOWS_X64,
                                  JB_TOOL_RISCV, ctx->args.present[opt_check],
                                  &changed);
}

static bool riscv_ready(jh_cli_t *ctx, const char *riscv) {
  static const char *const suite[] = {
      "riscv32-unknown-elf-g++.exe", "riscv32-unknown-elf-ar.exe",
      "riscv32-unknown-elf-ranlib.exe", "riscv32-unknown-elf-objdump.exe",
      "riscv32-unknown-elf-objcopy.exe"};
  /* The private Windows layout also requires objcopy. */
  const size_t count =
      ctx->args.present[opt_riscv_gcc] ? COUNTOF(suite) : COUNTOF(suite) - 1;
  return jh_cli_require(ctx,
                        riscv && file_exists(riscv) &&
                                siblings(ctx, riscv, suite, count)
                            ? HAL_OK
                            : HAL_ECONFIG,
                        3, "resolved RISC-V toolchain is incomplete");
}
#endif

int jh_cli_windows_tools(jh_cli_t *ctx) {
#ifdef _WIN32
  SYSTEM_INFO info;
  GetNativeSystemInfo(&info);
  if (!jh_cli_require(ctx,
                      info.wProcessorArchitecture ==
                              PROCESSOR_ARCHITECTURE_AMD64
                          ? HAL_OK
                          : HAL_EUNSUPPORTED,
                      2, "windows tools requires an AMD64 Windows host") ||
      !jh_cli_value(ctx, opt_root, "windows tools requires --root") ||
      !jh_cli_value(ctx, opt_tools_root,
                    "windows tools requires --tools-root") ||
      !jh_cli_value(ctx, opt_build_dir, "windows tools requires --build-dir") ||
      (ctx->args.present[opt_riscv_gcc] &&
       !jh_cli_value(ctx, opt_riscv_gcc, "--riscv-gcc requires a path")) ||
      !jh_cli_install_cancellation(ctx))
    return 0;
  const char *root = jh_cli_checkout(ctx);
  const char *tools =
      jh_cli_path(ctx, ctx->args.values[opt_tools_root], ctx->base, true);
  const char *build =
      jh_cli_path(ctx, ctx->args.values[opt_build_dir], ctx->base, true);
  const char *paths[COUNTOF(recipes)] = {0};
  if (ctx->failure.status != HAL_OK || !resolve_tools(ctx, root, tools, paths))
    return 0;
  const char *riscv = resolve_riscv(ctx, root, paths[0]);
  if (riscv_ready(ctx, riscv) && arm_probe(ctx, paths[2], build))
    publish_tools(ctx, root, tools, build, paths, riscv);
  if (ctx->failure.status == HAL_OK && ctx->json) {
    jh_result_begin(ctx, 2 * (strlen(tools) + strlen(build)) + 256, 8);
    jh_result_text(ctx, "command", "windows.tools");
    jh_result_text(ctx, "status", "HAL_OK");
    jh_result_text(ctx, "toolsRoot", tools);
    jh_result_text(ctx, "buildRoot", build);
    jh_result_boolean(ctx, "checkOnly", ctx->args.present[opt_check]);
    (void)jh_result_finish(ctx);
  }
#else
  (void)jh_cli_require(ctx, HAL_EUNSUPPORTED, 2,
                       "windows tools requires native Windows");
#endif
  return 0;
}
