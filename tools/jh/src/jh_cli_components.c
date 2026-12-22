/* Git sources work independently of the optional archive installer. */
#include "jh_cli_internal.h"
#include "jh_component_git.h"
#include "jh_host_tools.h"
#include <string.h>

#ifdef JH_WITH_INSTALLER
#include "jh_component_archive.h"
#include "jh_component_install.h"
#include "jh_esp_internal.h"
#include "jh_process_support.h"
#include <jb/archive.h>
#include <jb/file.h>
#include <jb/filesystem.h>
#include <jb/installer.h>
#include <jb/installer_source.h>
#include <stdio.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/utsname.h>
#include <unistd.h>
#endif

typedef struct {
  jh_cli_t *cli;
  jh_component_field_t *fields;
  size_t count;
} component_pin_t;

typedef struct {
  jh_cli_t *cli;
  const char *url, *digest, *cache, *version, *binary;
  jb_archive_format_t format;
} component_archive_t;

static hal_status_t read_field(void *context, const char *key,
                               const char *value) {
  component_pin_t *pin = context;
  for (size_t i = 0; i < pin->count; ++i) {
    if (strcmp(pin->fields[i].key, key) == 0) {
      pin->fields[i].value = jh_cli_text(pin->cli, JH_PARTS(jh_span(value)));
      return pin->cli->failure.status;
    }
  }
  return HAL_OK;
}

bool jh_component_read_pin(jh_cli_t *ctx, const char *path,
                           jh_component_field_t *fields, size_t count) {
  if (ctx->failure.status != HAL_OK)
    return false;
  component_pin_t pin = {ctx, fields, count};
  const hal_status_t status = jb_install_read_pin(path, read_field, &pin);
  if (status != HAL_OK)
    return jh_cli_error(ctx, status, 3,
                        JH_PARTS(jh_span("cannot read pin: "), jh_span(path)));
  for (size_t i = 0; i < count; ++i)
    if (fields[i].value == NULL)
      return jh_cli_error(ctx, HAL_ECONFIG, 3,
                          JH_PARTS(jh_span("missing pin "),
                                   jh_span(fields[i].key), jh_span(" in "),
                                   jh_span(path)));
  return true;
}

static const char *selected_root(jh_cli_t *ctx, const char *env,
                                 const char *fallback) {
  jb_string_t value = {0};
  bool found = false;
  const char *result = fallback;
  if (jh_cli_ok(ctx, jb_string_init(&value, jb_heap_allocator())) &&
      jh_cli_ok(ctx, jh_process_environment(env, &value, &found)) && found &&
      jb_string_size(&value) != 0)
    result = jh_cli_path(ctx, jb_string_data(&value), ctx->base, true);
  jb_string_destroy(&value);
  return result;
}

bool jh_component_roots(jh_cli_t *ctx, const char *root, const char **jhbase,
                        const char **tools) {
  const char *dependencies = selected_root(ctx, "JH_DEPENDENCY_ROOT", root);
  jh_component_field_t pin = {"JHBASE_DIR", NULL};
  if (!jh_component_read_pin(
          ctx, jh_cli_path(ctx, "third_party/jhbase_version.conf", root, false),
          &pin, 1))
    return false;
  *jhbase = selected_root(ctx, "JH_JHBASE_DIR",
                          jh_cli_path(ctx, pin.value, dependencies, false));
  *tools = selected_root(
      ctx, "JHBASE_TOOLS_ROOT",
      jh_cli_path(ctx, JH_SHARED_TOOLS_DIRECTORY, dependencies, false));
  return ctx->failure.status == HAL_OK;
}

jb_tool_host_t jh_component_host(void) {
#ifdef _WIN32
  SYSTEM_INFO system;
  GetNativeSystemInfo(&system);
  return system.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64
             ? JB_TOOL_WINDOWS_X64
             : JB_TOOL_WINDOWS_OTHER;
#else
  struct utsname system;
  if (uname(&system) != 0 || strcmp(system.sysname, "Linux") != 0)
    return JB_TOOL_LINUX_OTHER;
  if (strcmp(system.machine, "x86_64") == 0)
    return JB_TOOL_LINUX_X86_64;
  if (strcmp(system.machine, "aarch64") == 0 ||
      strcmp(system.machine, "arm64") == 0)
    return JB_TOOL_LINUX_AARCH64;
  return JB_TOOL_LINUX_OTHER;
#endif
}

static const char *ccache_host(jb_tool_host_t host) {
  switch (host) {
  case JB_TOOL_WINDOWS_X64:
    return "X64_WIN";
  case JB_TOOL_LINUX_X86_64:
    return "X86_64_LIN";
  case JB_TOOL_LINUX_AARCH64:
    return "AARCH64_LIN";
  default:
    return NULL;
  }
}

/* ccache reads its configuration even for --version; on Windows it stops
 * when LOCALAPPDATA is unset unless CCACHE_DIR names a directory. Name the
 * sealed tree, which --version leaves unchanged, so the check depends on
 * neither those variables nor the user's ccache settings. */
static hal_status_t ccache_version_output(jh_cli_t *ctx, const char *executable,
                                          const char *directory,
                                          jb_string_t *out, int *code) {
  const char *config = jh_cli_path(ctx, "ccache.conf", directory, false);
  const jh_esp_options_t options = {.base = ctx->base,
                                    .canceled = jh_cli_canceled};
  jh_esp_t e = {.options = &options, .failure = &ctx->failure};
  jb_vector_t arguments = {0}, environment = {0};
  jb_string_t err = {0};
  hal_status_t status = HAL_OK;
  if (config != NULL && esp_list_init(&e, &e.strings) &&
      esp_list_init(&e, &arguments) &&
      esp_push(&e, &arguments, jh_span("--version")) &&
      esp_environment_capture(&e, &environment) &&
      esp_environment_set(&e, &environment, "CCACHE_DIR", directory) &&
      esp_environment_set(&e, &environment, "CCACHE_CONFIGPATH", config) &&
      esp_storage(&e, jb_string_init(&err, jb_heap_allocator()))) {
    const esp_process_t process = {.program = executable,
                                   .arguments = &arguments,
                                   .directory = directory,
                                   .environment = &environment,
                                   .mode = ESP_RUN_CAPTURE,
                                   .timeout_ms = 10000,
                                   .out = out,
                                   .err = &err};
    status = esp_process(&e, &process, code);
  }
  if (ctx->failure.status != HAL_OK)
    status = ctx->failure.status;
  jb_string_destroy(&err);
  jh_list_destroy(&environment);
  jh_list_destroy(&arguments);
  jh_list_destroy(&e.strings);
  return status;
}

/* The first line of ccache --version, exactly "ccache version <version>". */
static bool ccache_version_matches(const jb_string_t *out,
                                   const char *version) {
  static const char prefix[] = "ccache version ";
  const char *text = jb_string_data(out);
  const size_t n = strlen(version);
  return jb_string_size(out) >= sizeof prefix + n &&
         strncmp(text, prefix, sizeof prefix - 1) == 0 &&
         strncmp(text + sizeof prefix - 1, version, n) == 0 &&
         strcspn(text, "\r\n") == sizeof prefix - 1 + n;
}

static hal_status_t verify_ccache(const char *directory, void *context) {
  component_archive_t *tool = context;
  jh_cli_t *ctx = tool->cli;
  const char *executable = jh_cli_path(ctx, tool->binary, directory, false);
  if (ctx->failure.status != HAL_OK)
    return ctx->failure.status;
  hal_status_t status =
      jb_tool_archive_contents(directory, true, jh_cli_canceled);
  if (status != HAL_OK)
    return status;
#ifndef _WIN32
  if (access(executable, X_OK) != 0)
    return HAL_ECONFIG;
#endif
  jb_string_t out = {0};
  int code = -1;
  status = jb_string_init(&out, jb_heap_allocator());
  if (status == HAL_OK)
    status = ccache_version_output(ctx, executable, directory, &out, &code);
  if (status == HAL_OK &&
      (code != 0 || !ccache_version_matches(&out, tool->version)))
    status = HAL_ECONFIG;
  jb_string_destroy(&out);
  return status;
}

typedef struct {
  component_archive_t *tool;
  const char *destination;
} archive_destination_t;

static hal_status_t extract_ccache(const char *archive, void *context) {
  archive_destination_t *stage = context;
  const jb_archive_options_t options = {.max_entries = 65536,
                                        .max_total_bytes = UINT64_C(1) << 30,
                                        .max_file_bytes = UINT64_C(1) << 28,
                                        .format = stage->tool->format,
                                        .canceled = jh_cli_canceled};
  jb_archive_result_t result;
  hal_status_t status =
      jb_archive_extract(archive, stage->destination, &options, &result);
  if (status != HAL_OK)
    (void)jh_cli_error(stage->tool->cli, status, 3,
                       JH_PARTS(jh_span("cannot extract ccache: "),
                                jh_span(result.message), jh_span(" "),
                                jh_span(result.entry)));
  if (status != HAL_OK)
    return status;
  return jb_tool_archive_contents(stage->destination, false, jh_cli_canceled);
}

static hal_status_t prepare_ccache(const char *directory, void *context) {
  component_archive_t *tool = context;
  archive_destination_t stage = {tool, directory};
  const jb_download_options_t options = {.max_bytes = UINT64_C(1) << 28,
                                         .canceled = jh_cli_canceled,
                                         .connect_timeout_ms = 15000,
                                         .max_attempts = 3,
                                         .max_redirects = 10,
                                         .retry_delay_ms = 1000};
  const jb_download_policy_t policy = {.idle_timeout_ms = 30000,
                                       .use_proxy_environment = true};
  jb_download_result_t result;
  hal_status_t status = jb_download_global_init();
  if (status != HAL_OK)
    return status;
  status = jb_install_fetch_with_policy(tool->url, tool->digest, tool->cache,
                                        &options, &policy, UINT32_MAX,
                                        extract_ccache, &stage, &result);
  jb_download_global_cleanup();
  if (status != HAL_OK && result.message[0] != '\0')
    (void)jh_cli_error(tool->cli, status, 3,
                       JH_PARTS(jh_span("cannot fetch pinned ccache: "),
                                jh_span(result.message)));
  return status;
}

static const char *ccache_ensure(jh_cli_t *ctx, const char *jhbase,
                                 const char *tools, jb_tool_host_t platform,
                                 bool check, bool *changed) {
  const char *host = ccache_host(platform);
  if (!jh_cli_require(ctx, host != NULL ? HAL_OK : HAL_EUNSUPPORTED, 2,
                      "no pinned ccache for this host"))
    return NULL;
  jh_component_field_t fields[] = {
      {"CCACHE_RELEASE_BASE", NULL},
      {"CCACHE_VERSION", NULL},
      {jh_cli_text(ctx, JH_PARTS(jh_span("CCACHE_ASSET_"), jh_span(host))),
       NULL},
      {jh_cli_text(ctx, JH_PARTS(jh_span("CCACHE_SHA256_"), jh_span(host))),
       NULL}};
  if (!jh_component_read_pin(
          ctx,
          jh_cli_path(ctx, "third_party/ccache_version.conf", jhbase, false),
          fields, COUNTOF(fields)))
    return NULL;

  const char *version = fields[1].value, *asset = fields[2].value;
  const char *url = jh_cli_text(ctx, JH_PARTS(jh_span(fields[0].value),
                                              jh_span("/v"), jh_span(version),
                                              jh_span("/"), jh_span(asset)));
  jb_install_archive_kind_t kind = 0;
  if (ctx->failure.status != HAL_OK ||
      !jh_cli_require(ctx, jb_install_archive_kind(url, &kind), 2,
                      "invalid ccache archive URL"))
    return NULL;
  const char *extension = kind == JB_INSTALL_ZIP ? ".zip" : ".tar.gz";
  const size_t stem =
      strlen(asset) > strlen(extension) ? strlen(asset) - strlen(extension) : 0;
  if (!jh_cli_require(
          ctx,
          stem > 0 && strcmp(asset + stem, extension) == 0 &&
                  strspn(asset,
                         "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"
                         "0123456789-_.") == strlen(asset) &&
                  kind != JB_INSTALL_TAR_XZ
              ? HAL_OK
              : HAL_ECONFIG,
          2, "unsupported ccache asset name"))
    return NULL;
  const char *binary = jh_cli_text(
      ctx,
      JH_PARTS(((jb_json_span_t){asset, stem}),
               jh_span(kind == JB_INSTALL_ZIP ? "/ccache.exe" : "/ccache")));
  const char *destination = jh_cli_path(ctx, "ccache", tools, false);
  const char *cache = jh_cli_path(ctx, "downloads", tools, false);
  const char *stamp =
      jh_cli_text(ctx, JH_PARTS(jh_span("ccache|"), jh_span(url), jh_span("|"),
                                jh_span(fields[3].value)));
  if (ctx->failure.status != HAL_OK)
    return NULL;
  component_archive_t tool = {ctx,
                              url,
                              fields[3].value,
                              cache,
                              version,
                              binary,
                              kind == JB_INSTALL_ZIP ? JB_ARCHIVE_ZIP
                                                     : JB_ARCHIVE_TAR_GZIP};
  const jb_install_options_t options = {.destination = destination,
                                        .stamp = stamp,
                                        .check_only = check,
                                        .lock_timeout_ms = UINT32_MAX,
                                        .canceled = jh_cli_canceled,
                                        .prepare = prepare_ccache,
                                        .verify = verify_ccache,
                                        .context = &tool};
  const hal_status_t status = jb_install_tree(&options, changed);
  if (status != HAL_OK) {
    (void)jh_cli_error(
        ctx, status, 3,
        JH_PARTS(jh_span("cannot ensure ccache: "), jh_span(destination)));
    return NULL;
  }
  if (options.check_only && *changed) {
    (void)jh_cli_error(
        ctx, HAL_ECONFIG, 3,
        JH_PARTS(
            jh_span("pinned ccache is missing, unsealed, or different below "),
            jh_span(destination),
            jh_span(". Rerun the same jh components ensure command without "
                    "--check.")));
    return NULL;
  }
  return jh_cli_path(ctx, binary, destination, false);
}

const char *jh_component_ccache(jh_cli_t *ctx, const char *root) {
  const char *jhbase = NULL, *tools = NULL;
  bool changed = false;
  return jh_component_roots(ctx, root, &jhbase, &tools)
             ? ccache_ensure(ctx, jhbase, tools, jh_component_host(), true,
                             &changed)
             : NULL;
}

static const char *required_program(jh_cli_t *ctx, jh_option_id_t option,
                                    const char *fallback) {
  const char *name =
      ctx->args.present[option] ? ctx->args.values[option] : fallback;
  jb_string_t executable = {0};
  (void)jh_cli_ok(ctx, jb_string_init(&executable, jb_heap_allocator()));
  if (ctx->failure.status == HAL_OK)
    (void)jh_cli_ok(ctx, jh_process_executable(name, ctx->base, false,
                                               &executable, &ctx->failure));
  const char *path = jh_cli_text(ctx, JH_PARTS(jh_string_span(&executable)));
  jb_string_destroy(&executable);
  return path;
}

#if defined(__linux__)
typedef struct {
  jh_cli_t *cli;
  const char *source, *sdk, *cmake, *jobs, *version;
  bool usb, signing;
} picotool_t;

static hal_status_t tool_stderr(void *context, jb_process_stream_t stream,
                                const unsigned char *data, size_t length) {
  (void)context;
  (void)stream;
  return fwrite(data, 1, length, stderr) == length ? HAL_OK : HAL_EIO;
}

static hal_status_t picotool_process(const char *program, const char *directory,
                                     const char *const *args,
                                     jh_process_capture_t *output) {
  const jb_process_options_t options = {
      .executable = program,
      .arguments = args,
      .working_directory = directory,
      .output = output == NULL ? tool_stderr : jh_process_capture,
      .canceled = jh_cli_canceled,
      .context = output};
  jb_process_result_t result;
  const hal_status_t status = jb_process_run(&options, &result);
  if (status != HAL_OK)
    return status;
  return result.exited && result.exit_code == 0 && result.term_signal == 0
             ? HAL_OK
             : HAL_ECONFIG;
}

static hal_status_t probe_picotool(const char *directory, void *context) {
  const picotool_t *tool = context;
  jh_cli_t *ctx = tool->cli;
  const char *binary = jh_cli_path(ctx, "picotool", directory, false);
  if (ctx->failure.status != HAL_OK)
    return ctx->failure.status;
  hal_status_t status =
      jb_tool_archive_contents(directory, true, jh_cli_canceled);
  if (status != HAL_OK)
    return status;
  if (access(binary, X_OK) != 0)
    return HAL_ECONFIG;
  jh_process_capture_t text = {0};
  status = jb_string_init(&text.out, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&text.error, jb_heap_allocator());
  if (status == HAL_OK)
    status = picotool_process(binary, directory,
                              (const char *const[]){"version", NULL}, &text);
  if (status == HAL_OK) {
    const char *output = jb_string_data(&text.out);
    const char *tag = strstr(output, "picotool v");
    const size_t length = strspn(tool->version, "0123456789.");
    if (tag == NULL || length == 0 ||
        strncmp(tag + 10, tool->version, length) != 0 ||
        strchr(" \r\n", tag[10 + length]) == NULL ||
        (tool->usb && strstr(output, "without USB support") != NULL))
      status = HAL_ECONFIG;
  }
  if (status == HAL_OK)
    status = jb_string_assign(&text.out, "", 0);
  if (status == HAL_OK)
    status = picotool_process(binary, directory,
                              (const char *const[]){"help", NULL}, &text);
  if (status == HAL_OK) {
    const char *help = jb_string_data(&text.out);
    if (strstr(help, "\n    picotool uf2 ") == NULL ||
        (tool->usb && (strstr(help, "\n    picotool load ") == NULL ||
                       strstr(help, "\n    picotool verify ") == NULL ||
                       strstr(help, "\n    picotool reboot ") == NULL)) ||
        (tool->signing && strstr(help, "\n    picotool seal ") == NULL))
      status = HAL_ECONFIG;
  }
  jb_string_destroy(&text.out);
  jb_string_destroy(&text.error);
  return status;
}

static hal_status_t build_picotool(const char *directory, void *context) {
  const picotool_t *tool = context;
  jh_cli_t *ctx = tool->cli;
  const char *build = jh_cli_path(ctx, "build", directory, false);
  const char *sdk = jh_cli_text(
      ctx, JH_PARTS(jh_span("-DPICO_SDK_PATH="), jh_span(tool->sdk)));
  const char *output = jh_cli_text(
      ctx, JH_PARTS(jh_span("-DCMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE="),
                    jh_span(directory)));
  if (ctx->failure.status != HAL_OK)
    return ctx->failure.status;
  const char *const configure[] = {"-E",
                                   "env",
                                   "--unset=PICO_MBEDTLS_PATH",
                                   tool->cmake,
                                   "-S",
                                   tool->source,
                                   "-B",
                                   build,
                                   "-DCMAKE_BUILD_TYPE=Release",
                                   tool->usb ? "-DPICOTOOL_NO_LIBUSB=OFF"
                                             : "-DPICOTOOL_NO_LIBUSB=ON",
                                   sdk,
                                   output,
                                   NULL};
  const char *const compile[] = {
      "-E",        "env",      "--unset=PICO_MBEDTLS_PATH",
      tool->cmake, "--build",  build,
      "--config",  "Release",  "--parallel",
      tool->jobs,  "--target", "picotool",
      NULL};
  hal_status_t status =
      picotool_process(tool->cmake, directory, configure, NULL);
  if (status == HAL_OK)
    status = picotool_process(tool->cmake, directory, compile, NULL);
  if (status == HAL_OK)
    status = jb_fs_remove(build, true);
  if (status == HAL_OK)
    status = jb_tool_archive_contents(directory, false, jh_cli_canceled);
  return status;
}

static bool uses_libusb(jh_cli_t *ctx) {
  jb_string_t executable = {0};
  jh_failure_t lookup = {0};
  jh_failure_init(&lookup);
  hal_status_t status = jb_string_init(&executable, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_process_executable("pkg-config", ctx->base, false, &executable,
                                   &lookup);
  if (status == HAL_OK)
    status = picotool_process(
        jb_string_data(&executable), ctx->base,
        (const char *const[]){"--exists", "libusb-1.0", NULL}, NULL);
  if (status != HAL_ENOENT && status != HAL_ECONFIG)
    (void)jh_cli_ok(ctx, status);
  jb_string_destroy(&executable);
  jh_failure_destroy(&lookup);
  return status == HAL_OK;
}

static const char *picotool_ensure(jh_cli_t *ctx, const char *root,
                                   const char *dependencies, bool *changed) {
  jh_component_field_t pin[] = {{"PICOTOOL_VERSION", NULL},
                                {"PICOTOOL_REF", NULL}};
  jh_component_field_t sdk_pin[] = {{"PICO_SDK_DIR", NULL},
                                    {"PICO_SDK_REF", NULL}};
  if (!jh_component_read_pin(
          ctx,
          jh_cli_path(ctx, "third_party/picotool_version.conf", root, false),
          pin, COUNTOF(pin)) ||
      !jh_component_read_pin(
          ctx,
          jh_cli_path(ctx, "third_party/pico_sdk_version.conf", root, false),
          sdk_pin, COUNTOF(sdk_pin)))
    return NULL;
  const char *sdk_path =
      ctx->args.present[opt_sdk_dir]
          ? jh_cli_path(ctx, ctx->args.values[opt_sdk_dir], ctx->base, true)
          : selected_root(
                ctx, "PICO_SDK_PATH",
                jh_cli_path(ctx, sdk_pin[0].value, dependencies, false));
  const char *sdk = NULL;
  bool sdk_changed = false;
  if (!jh_git_component(ctx, root, dependencies, "pico-sdk", sdk_path, &sdk,
                        &sdk_changed) ||
      !jh_cli_require(ctx, sdk != NULL ? HAL_OK : HAL_ECONFIG, 3,
                      "Pico SDK is required; ensure pico-sdk first"))
    return NULL;
  const char *source = NULL;
  bool source_changed = false;
  if (!jh_git_component(ctx, root, dependencies, "picotool", NULL, &source,
                        &source_changed) ||
      !jh_cli_require(ctx, source != NULL ? HAL_OK : HAL_ECONFIG, 3,
                      "picotool source specification is missing"))
    return NULL;
  const char *mbedtls = jh_cli_path(ctx, "lib/mbedtls/library", sdk, false);
  jb_fs_info_t info = {0};
  const size_t jobs = jh_cli_count(ctx, opt_jobs, 4, INT32_MAX,
                                   "--jobs needs a positive integer");
  picotool_t tool = {.cli = ctx,
                     .source = source,
                     .sdk = sdk,
                     .cmake = required_program(ctx, opt_cmake, "cmake"),
                     .jobs = jh_cli_size(ctx, jobs),
                     .version = pin[0].value,
                     .usb = uses_libusb(ctx),
                     .signing = jb_fs_status(mbedtls, true, &info) == HAL_OK &&
                                info.kind == JB_FS_DIRECTORY};
  const char *destination =
      jh_cli_path(ctx, ".build/tools/picotool", dependencies, false);
  const char *stamp = jh_cli_text(
      ctx, JH_PARTS(jh_span("picotool|2|"), jh_span(pin[1].value), jh_span("|"),
                    jh_span(sdk_pin[1].value), jh_span("|"), jh_span(sdk),
                    jh_span(tool.usb ? "|usb" : "|no-usb"),
                    jh_span(tool.signing ? "|signing" : "|no-signing")));
  if (ctx->failure.status != HAL_OK)
    return NULL;
  const jb_install_options_t options = {.destination = destination,
                                        .stamp = stamp,
                                        .check_only =
                                            ctx->args.present[opt_check],
                                        .lock_timeout_ms = UINT32_MAX,
                                        .canceled = jh_cli_canceled,
                                        .prepare = build_picotool,
                                        .verify = probe_picotool,
                                        .context = &tool};
  bool update = false;
  hal_status_t status = jb_install_tree(&options, &update);
  if (status == HAL_OK && options.check_only && update)
    status = HAL_ECONFIG;
  if (options.check_only && status == HAL_ECONFIG) {
    (void)jh_cli_error(
        ctx, status, 3,
        JH_PARTS(jh_span("picotool is missing, unsealed, or different below "),
                 jh_span(destination),
                 jh_span(". Rerun the same jh components ensure command "
                         "without --check.")));
    return NULL;
  }
  if (!jh_cli_require(ctx, status, status == HAL_ECANCELED ? 130 : 3,
                      "cannot ensure pinned picotool"))
    return NULL;
  *changed = source_changed || update;
  return jh_cli_path(ctx, "picotool", destination, false);
}
#endif

typedef struct {
  jh_cli_t *cli;
  const char *path;
  bool changed;
} tool_result_t;

static hal_status_t tool_ready(void *context, const char *path, bool changed) {
  tool_result_t *result = context;
  result->path = jh_cli_text(result->cli, JH_PARTS(jh_span(path)));
  result->changed = changed;
  return result->cli->failure.status;
}

const char *jh_component_shared_tool(jh_cli_t *ctx, const char *jhbase,
                                     const char *tools, const char *cmake,
                                     jb_tool_host_t host, jb_tool_id_t id,
                                     bool check, bool *changed) {
  const char *git = required_program(ctx, opt_git, "git");
  if (!cmake || ctx->args.present[opt_cmake])
    cmake = required_program(ctx, opt_cmake, "cmake");
  const char *cmd = NULL;
#ifdef _WIN32
  const char *system = selected_root(ctx, "SystemRoot", "C:/Windows");
  cmd = jh_cli_path(ctx, "System32/cmd.exe", system, false);
#endif
  const size_t jobs = jh_cli_count(ctx, opt_jobs, 4, INT32_MAX,
                                   "--jobs needs a positive integer");
  tool_result_t result = {ctx, NULL, false};
  bool repair_required = false;
  const jb_tool_options_t options = {.source_root = jhbase,
                                     .tools_root = tools,
                                     .git = git,
                                     .cmake = cmake,
                                     .cmd = cmd,
                                     .jobs = jh_cli_size(ctx, jobs),
                                     .host = host,
                                     .check = check,
                                     .log_to_stderr = true,
                                     .canceled = jh_cli_canceled,
                                     .ready = tool_ready,
                                     .ready_context = &result,
                                     .repair_required = &repair_required};
  if (ctx->failure.status == HAL_OK) {
    const hal_status_t status = jb_tool_run(id, &options);
    if (repair_required)
      (void)jh_cli_error(
          ctx, status, 3,
          JH_PARTS(
              jh_span("pinned "), jh_span(jb_tool_name(id)),
              jh_span(" is missing, unsealed, or different below "),
              jh_span(tools),
              jh_span(
                  ". Run jh components ensure --root <JaszczurHAL> --name "),
              jh_span(jb_tool_name(id)), jh_span(" to repair it.")));
    else if (status != HAL_OK)
      (void)jh_cli_error(ctx, status, status == HAL_ECANCELED ? 130 : 3,
                         JH_PARTS(jh_span("cannot ensure pinned "),
                                  jh_span(jb_tool_name(id))));
  }
  *changed = result.changed;
  return result.path;
}
#endif

static int component_result(jh_cli_t *ctx, const char *name, const char *tools,
                            const char *executable, bool changed) {
  if (ctx->failure.status != HAL_OK)
    return 0;
  if (ctx->json) {
    jh_result_begin(ctx, jh_cli_list_bytes(&ctx->strings) * 2 + 256, 8);
    jh_result_text(ctx, "command", ctx->command->name);
    jh_result_text(ctx, "status", "HAL_OK");
    jh_result_text(ctx, "name", name);
    if (tools != NULL)
      jh_result_text(ctx, "toolsRoot", tools);
    if (executable != NULL) {
      jh_result_text(ctx, "path", executable);
      jh_result_boolean(ctx, "changed", changed);
    }
    (void)jh_result_finish(ctx);
  } else if (executable != NULL)
    (void)jh_cli_stdout(
        ctx, jh_cli_join(ctx, JH_PARTS(jh_span(executable), jh_span("\n"))));
  return 0;
}

#ifdef JH_WITH_INSTALLER
int jh_cli_component_archive(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_root, "install-archive requires --root") ||
      !jh_cli_value(ctx, opt_component_dir,
                    "missing archive --component-dir") ||
      !jh_cli_value(ctx, opt_name, "missing archive --name") ||
      !jh_cli_value(ctx, opt_url, "missing archive --url") ||
      !jh_cli_value(ctx, opt_sha256, "missing archive --sha256") ||
      !jh_cli_value(ctx, opt_stamp, "missing archive --stamp") ||
      !jh_cli_install_cancellation(ctx))
    return 0;
  const char *excluded[] = {ctx->args.values[opt_exclude], NULL};
  const jh_component_archive_t spec = {
      .root = jh_cli_checkout(ctx),
      .directory = jh_cli_path(ctx, ctx->args.values[opt_component_dir],
                               ctx->base, false),
      .name = ctx->args.values[opt_name],
      .url = ctx->args.values[opt_url],
      .sha256 = ctx->args.values[opt_sha256],
      .stamp = ctx->args.values[opt_stamp],
      .ca_file =
          ctx->args.present[opt_ca_file] ? ctx->args.values[opt_ca_file] : NULL,
      .exclusions = ctx->args.present[opt_exclude] ? excluded : NULL,
      .check = ctx->args.present[opt_check]};
  if (ctx->failure.status != HAL_OK)
    return 0;
  bool changed = false;
  const char *path = jh_component_archive(ctx, &spec, &changed);
  return component_result(ctx, spec.name, NULL, path, changed);
}
#endif

int jh_cli_components(jh_cli_t *ctx) {
  const bool ensure = strcmp(ctx->command->second, "ensure") == 0;
  if (!jh_cli_value(ctx, opt_root,
                    ensure ? "components ensure requires --root"
                           : "components source requires --root") ||
      !jh_cli_value(ctx, opt_name,
                    ensure ? "components ensure requires --name"
                           : "components source requires --name") ||
      !jh_cli_install_cancellation(ctx))
    return 0;
  const char *name = ctx->args.values[opt_name];
  if (ctx->args.present[opt_init_submodules] &&
      !jh_cli_require(ctx,
                      ctx->args.present[opt_component_dir] &&
                              !ctx->args.present[opt_check] &&
                              (strcmp(name, "pico-sdk") == 0 ||
                               strcmp(name, "esp-idf") == 0 ||
                               strcmp(name, "freertos") == 0)
                          ? HAL_OK
                          : HAL_EINVAL,
                      2,
                      "--init-submodules requires a selected SDK or kernel "
                      "checkout and cannot be used with --check"))
    return 0;
  const char *root = jh_cli_checkout(ctx);
  const char *path = jh_host_env(ctx, "JH_DEPENDENCY_ROOT");
  const char *dependencies =
      path[0] ? jh_cli_path(ctx, path, ctx->base, true) : root;
  const char *tools = NULL;
  bool changed = false;
  const char *executable = NULL;
#ifdef JH_WITH_INSTALLER
  const bool ccache = strcmp(name, "ccache") == 0;
  jb_tool_id_t id = JB_TOOL_UNITY;
  while (id <= JB_TOOL_CMAKE_MINIMUM && strcmp(name, jb_tool_name(id)) != 0)
    ++id;
  const bool picotool = ensure && strcmp(name, "picotool") == 0;
  if (!jh_cli_require(ctx,
                      !picotool && ctx->args.present[opt_sdk_dir] ? HAL_EINVAL
                                                                  : HAL_OK,
                      2, "--sdk-dir requires picotool"))
    return 0;
  if (picotool) {
#if defined(__linux__)
    if (!jh_cli_require(ctx,
                        ctx->args.present[opt_submodules] ? HAL_EINVAL : HAL_OK,
                        2, "picotool requires the pinned Pico SDK submodules"))
      return 0;
    executable = picotool_ensure(ctx, root, dependencies, &changed);
#else
    (void)jh_cli_require(ctx, HAL_EUNSUPPORTED, 2,
                         "the native picotool source build requires Linux");
#endif
  } else if (ensure &&
             (ccache || (id <= JB_TOOL_CMAKE_MINIMUM && id != JB_TOOL_UNITY))) {
    if (!jh_cli_require(ctx,
                        ctx->args.present[opt_component_dir] ||
                                ctx->args.present[opt_submodules]
                            ? HAL_EINVAL
                            : HAL_OK,
                        2, "checkout options require a Git source component"))
      return 0;
    const char *jhbase = NULL;
    if (!jh_component_roots(ctx, root, &jhbase, &tools))
      return 0;
    const jb_tool_host_t host = jh_component_host();
    executable =
        ccache
            ? ccache_ensure(ctx, jhbase, tools, host,
                            ctx->args.present[opt_check], &changed)
            : jh_component_shared_tool(ctx, jhbase, tools, NULL, host, id,
                                       ctx->args.present[opt_check], &changed);
  } else {
#endif
    if (!jh_git_component(ctx, root, dependencies, name, NULL, &executable,
                          &changed))
      (void)jh_cli_require(ctx, HAL_EUNSUPPORTED, 2,
                           "unknown native component");
#ifdef JH_WITH_INSTALLER
  }
#endif
  return component_result(ctx, name, tools, executable, changed);
}
