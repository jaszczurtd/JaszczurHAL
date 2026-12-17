#include "jh_cli_ide_upload.h"
#include "jh_cli_internal.h"
#include "jh_cli_serial.h"
#include "jh_ide_state.h"
#include "jh_ota_discovery.h"
#include "jh_ota_upload.h"
#include "jh_process_support.h"
#include "jh_python_repr.h"
#include <string.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

static void print_devices(jh_cli_t *ctx, const jb_vector_t *devices, bool ide) {
  const size_t count = jb_vector_size(devices);
  if (!ctx->json) {
    if (!jh_cli_stdout(ctx,
                       jh_span(count ? "JaszczurHAL OTA devices:\n"
                                     : "No JaszczurHAL OTA devices found.\n")))
      return;
    for (size_t i = 0; i < count; ++i) {
      const jh_ota_discovered_device_t *device = jb_vector_const_at(devices, i);
      char line[JH_OTA_DISCOVERY_PAYLOAD_MAX + 160u];
      (void)snprintf(
          line, sizeof line,
          "  %zu. %s  %s:%u  %s  generation=%lu  slot=%lu bytes  bootMode=%u\n",
          i + 1u, device->names, device->address, (unsigned)device->port,
          device->names + device->target_offset,
          (unsigned long)device->generation, (unsigned long)device->slot_size,
          (unsigned)device->boot_mode);
      if (!jh_cli_stdout(ctx, jh_span(line)))
        return;
    }
    return;
  }

  if (count > (SIZE_MAX - 256u) / 1280u) {
    (void)jh_fail_text(&ctx->failure, HAL_EOVERFLOW, 4,
                       "OTA discovery result overflow");
    return;
  }
  if (ide) {
    jh_result_writer(ctx, count * 1280u + 256u, 16u);
    jh_result_array(ctx, NULL);
  } else {
    jh_result_begin(ctx, count * 1280u + 256u, 16u);
    jh_result_text(ctx, "command", "ota.discover");
    jh_result_text(ctx, "status", "HAL_OK");
    jh_result_array(ctx, "devices");
  }
  for (size_t i = 0; i < count; ++i) {
    const jh_ota_discovered_device_t *device = jb_vector_const_at(devices, i);
    jh_result_object(ctx, NULL);
    jh_result_text(ctx, "address", device->address);
    jh_result_text(ctx, "hostname", device->names);
    jh_result_text(ctx, "target", device->names + device->target_offset);
    jh_result_number(ctx, "port", device->port);
    jh_result_number(ctx, "slotSize", device->slot_size);
    jh_result_number(ctx, "generation", device->generation);
    jh_result_number(ctx, "bootMode", device->boot_mode);
    jh_result_object_end(ctx);
  }
  jh_result_array_end(ctx);
  if (ide)
    (void)jh_result_emit(ctx);
  else
    (void)jh_result_finish(ctx);
}

static void discover(jh_cli_t *ctx, const jh_ota_discovery_options_t *options,
                     bool ide) {
  if (ctx->failure.status != HAL_OK || !jh_cli_install_cancellation(ctx))
    return;
  jb_vector_t devices = {0};
  if (!jh_cli_ok(ctx,
                 jb_vector_init(&devices, sizeof(jh_ota_discovered_device_t),
                                jb_heap_allocator())))
    return;
  const char *operation = "OTA discovery failed";
  const hal_status_t status = jh_ota_discover(options, &devices, &operation);
  if (status == HAL_OK)
    print_devices(ctx, &devices, ide);
  else
    (void)jh_fail_text(&ctx->failure, status,
                       status == HAL_ECANCELED ? 130 : (ide ? 6 : 4),
                       operation);
  jb_vector_destroy(&devices);
}

static uint16_t configured_port(jh_cli_t *ctx, jb_json_tree_view_t value,
                                bool listen) {
  const jb_json_type_t type = jh_json_type(value);
  if (type == JB_JSON_NULL)
    return JH_OTA_DISCOVERY_PORT;
  jb_json_span_t token = {0};
  uint64_t port = 0;
  bool valid = false;
  if (type == JB_JSON_NUMBER && jb_json_tree_text(value, &token) == HAL_OK) {
    double number = 0.0;
    valid = jh_python_float(token, &number) == HAL_OK && number > -1.0 &&
            number < (double)UINT16_MAX + 1.0;
    if (valid) {
      if (!listen && number == 0.0)
        return JH_OTA_DISCOVERY_PORT;
      port = (uint16_t)number;
    }
  } else if (type == JB_JSON_STRING && jh_json_string(value, &token)) {
    if (!listen && token.length == 0)
      return JH_OTA_DISCOVERY_PORT;
    bool negative = false;
    valid = jh_python_int(token, 10, UINT16_MAX + 1u, &negative, &port) &&
            (!negative || port == 0) && port <= UINT16_MAX;
  } else if (type == JB_JSON_BOOL) {
    bool enabled = false;
    (void)jb_json_tree_get_bool(value, &enabled);
    return enabled ? 1u : (listen ? 0u : JH_OTA_DISCOVERY_PORT);
  }
  (void)jh_cli_require(ctx, valid && (listen || port) ? HAL_OK : HAL_ECONFIG, 6,
                       listen ? "invalid OTA listenPort" : "invalid OTA port");
  return (uint16_t)port;
}

void jh_cli_ide_ota_discover(jh_cli_t *ctx, jb_json_tree_view_t config) {
  const jb_json_tree_view_t ota = jh_json_field(config, "ota");
  const char *host = ctx->args.values[opt_host];
  if (!*host) {
    const jb_json_tree_view_t direct = jh_json_field(ota, "host");
    const jb_json_tree_view_t broadcast = jh_json_field(ota, "broadcast");
    jb_json_span_t destination = {0};
    if ((!jh_json_string(direct, &destination) &&
         jh_json_type(direct) != JB_JSON_NULL) ||
        (!destination.length && !jh_json_string(broadcast, &destination) &&
         jh_json_type(broadcast) != JB_JSON_NULL)) {
      (void)jh_cli_require(ctx, HAL_ECONFIG, 6, "invalid OTA destination");
      return;
    }
    if (destination.length)
      host = jh_cli_text(ctx, JH_PARTS(destination));
  }
  const jh_ota_discovery_options_t options = {
      .host = *host ? host : NULL,
      .timeout_ms = 1000u,
      .port = configured_port(ctx, jh_json_field(ota, "port"), false),
      .listen_port =
          configured_port(ctx, jh_json_field(ota, "listenPort"), true),
      .canceled = jh_cli_canceled};
  discover(ctx, &options, true);
}

int jh_cli_ota_discover(jh_cli_t *ctx) {
  const uint16_t port =
      (uint16_t)jh_cli_count(ctx, opt_port, JH_OTA_DISCOVERY_PORT, UINT16_MAX,
                             "--port requires an integer between 1 and 65535");
  const uint16_t listen_port = (uint16_t)jh_cli_count(
      ctx, opt_listen_port, JH_OTA_DISCOVERY_PORT, UINT16_MAX,
      "--listen-port requires an integer between 0 and 65535");
  const uint32_t timeout_ms = (uint32_t)jh_cli_count(
      ctx, opt_timeout_ms, 1000u, INT32_MAX,
      "--timeout-ms requires an integer between 1 and 2147483647");
  if (ctx->failure.status == HAL_OK && (port == 0 || timeout_ms == 0))
    (void)jh_fail_text(&ctx->failure, HAL_EINVAL, 2,
                       "--port and --timeout-ms must be positive");
  if (ctx->args.present[opt_host] &&
      !jh_cli_value(ctx, opt_host, "--host requires a name or IPv4 address"))
    return 0;
  const jh_ota_discovery_options_t options = {
      .host = ctx->args.present[opt_host] ? ctx->args.values[opt_host] : NULL,
      .timeout_ms = timeout_ms,
      .port = port,
      .listen_port = listen_port,
      .canceled = jh_cli_canceled};
  discover(ctx, &options, false);
  return 0;
}

typedef struct {
  jh_cli_t *cli;
  size_t reported;
} ota_progress_t;

static void upload_progress(void *user, size_t sent, size_t total) {
  ota_progress_t *progress = user;
  if (sent != total && sent - progress->reported < 64u * 1024u)
    return;
  progress->reported = sent;
  char line[80];
  (void)snprintf(line, sizeof line, "\rOTA %zu/%zu bytes", sent, total);
  (void)jh_cli_stdout(progress->cli, jh_span(line));
}

static bool upload_canceled(void *user) {
  const ota_progress_t *progress = user;
  return progress->cli->failure.status != HAL_OK || jh_cli_canceled(NULL);
}

static const char *ota_text(jh_cli_t *ctx, jb_json_tree_view_t ota,
                            const char *key) {
  jb_json_span_t value = {0};
  if (!jh_json_string(jh_json_field(ota, key), &value))
    return "";
  if (memchr(value.data, '\0', value.length) != NULL) {
    (void)jh_cli_error(
        ctx, HAL_EINVAL, 3,
        JH_PARTS(jh_span("invalid OTA setting: "), jh_span(key)));
    return "";
  }
  return jh_cli_text(ctx, JH_PARTS(value));
}

static bool ota_password(jh_cli_t *ctx, jb_json_tree_view_t ota,
                         jb_string_t *out) {
  const char *name = ota_text(ctx, ota, "passwordEnv");
  if (*name) {
    bool found = false;
    if (!jh_cli_require(ctx, jh_process_environment(name, out, &found), 3,
                        "cannot read the OTA password environment variable"))
      return false;
    if (!found)
      return jh_cli_error(
          ctx, HAL_ECONFIG, 3,
          JH_PARTS(jh_span("OTA password environment variable is not set: "),
                   jh_span(name)));
  } else {
    jb_json_span_t value = {0};
    if (jh_json_string(jh_json_field(ota, "password"), &value) &&
        !jh_cli_ok(ctx, jb_string_assign(out, value.data, value.length)))
      return false;
  }
  if (out->length && memchr(jb_string_data(out), '\0', out->length) != NULL)
    return jh_cli_require(ctx, HAL_EINVAL, 3, "OTA password contains NUL");
  return jh_cli_require(ctx,
                        out->length || jh_cli_config_boolean(jh_json_field(
                                           ota, "allowEmptyPassword"))
                            ? HAL_OK
                            : HAL_ECONFIG,
                        3,
                        "OTA password is empty; configure ota.passwordEnv "
                        "or explicitly set ota.allowEmptyPassword=true");
}

static bool choose_device(jh_cli_t *ctx, jb_json_tree_view_t ota,
                          jh_ota_upload_options_t *upload) {
  if (*upload->host)
    return true;
  jb_vector_t devices = {0}, candidates = {0};
  jb_string_t answer = {0};
  const char *broadcast = ota_text(ctx, ota, "broadcast");
  const char *hostname = ota_text(ctx, ota, "hostname");
  bool found = false;
  if (!jh_cli_ok(ctx,
                 jb_vector_init(&devices, sizeof(jh_ota_discovered_device_t),
                                jb_heap_allocator())) ||
      !jh_cli_ok(ctx,
                 jb_vector_init(&candidates, sizeof(jh_ota_discovered_device_t),
                                jb_heap_allocator())) ||
      !jh_cli_ok(ctx, jb_string_init(&answer, jb_heap_allocator())))
    goto done;
  const jh_ota_discovery_options_t query = {.host =
                                                *broadcast ? broadcast : NULL,
                                            .timeout_ms = 1000u,
                                            .port = upload->port,
                                            .listen_port = upload->listen_port,
                                            .canceled = jh_cli_canceled};
  const char *operation = "OTA discovery failed";
  const hal_status_t status = jh_ota_discover(&query, &devices, &operation);
  if (!jh_cli_require(ctx, status, status == HAL_ECANCELED ? 130 : 6,
                      operation))
    goto done;
  for (size_t i = 0;
       i < jb_vector_size(&devices) && ctx->failure.status == HAL_OK; ++i) {
    const jh_ota_discovered_device_t *device = jb_vector_const_at(&devices, i);
    if (strcmp(device->names + device->target_offset, upload->target) == 0 &&
        (!*hostname || strcmp(device->names, hostname) == 0))
      (void)jh_cli_ok(ctx, jb_vector_append(&candidates, device, 1));
  }
  if (ctx->failure.status != HAL_OK)
    goto done;
  const size_t count = jb_vector_size(&candidates);
  uint64_t index = 1;
  if (count != 1) {
    print_devices(ctx, &candidates, true);
#ifdef _WIN32
    const bool terminal = _isatty(_fileno(stdin)) != 0;
#else
    const bool terminal = isatty(STDIN_FILENO) != 0;
#endif
    bool negative = false;
    if (count < 2 || !terminal || !ctx->args.present[opt_interactive] ||
        !jh_ide_prompt(ctx, "Select OTA device: ", &answer) ||
        !jh_python_int(jh_string_span(&answer), 10, SIZE_MAX, &negative,
                       &index) ||
        negative || index == 0 || index > count)
      goto done;
  }
  const jh_ota_discovered_device_t *choice =
      jb_vector_const_at(&candidates, (size_t)index - 1);
  upload->host = jh_cli_text(ctx, JH_PARTS(jh_span(choice->address)));
  upload->port = choice->port;
  upload->slot_size = choice->slot_size;
  found = ctx->failure.status == HAL_OK;
done:
  if (!found && ctx->failure.status == HAL_OK)
    (void)jh_cli_require(
        ctx, HAL_ENOENT, 4,
        "no unique matching OTA device; use --host or --interactive");
  jb_string_destroy(&answer);
  jb_vector_destroy(&candidates);
  jb_vector_destroy(&devices);
  return found;
}

static const char *signed_output(jh_cli_t *ctx, jb_json_tree_view_t config,
                                 const char *copy) {
  const char *basename = copy;
  for (const char *p = copy; *p; ++p)
    if (*p == '/' || *p == '\\')
      basename = p + 1;
  const char *dot = strrchr(basename, '.');
  const jb_json_span_t stem = {basename, dot ? (size_t)(dot - basename)
                                             : strlen(basename)};
  const char *name = jh_cli_text(ctx, JH_PARTS(stem, jh_span(".signed.ota")));
  const char *directory = ota_text(ctx, config, "buildDir");
  return jh_cli_path(ctx, name, directory, false);
}

void jh_cli_ide_ota_send(jh_cli_t *ctx, jb_json_tree_view_t config,
                         const char *copy, const char *sha256) {
  if (!jh_cli_require(ctx, copy && *copy ? HAL_OK : HAL_ENOENT, 6,
                      "build did not publish an OTA image"))
    return;
  const jb_json_tree_view_t ota = jh_json_field(config, "ota");
  const char *toolchain = ota_text(ctx, config, "toolchain");
  const bool esp = strcmp(toolchain, "esp-idf") == 0;
  const char *host = *ctx->args.values[opt_host] ? ctx->args.values[opt_host]
                                                 : ota_text(ctx, ota, "host");
  jb_string_t password = {0};
  ota_progress_t progress = {.cli = ctx};
  jh_ota_upload_options_t options = {
      .file = copy,
      .target = ota_text(ctx, config, "target"),
      .host = host,
      .port = configured_port(ctx, jh_json_field(ota, "port"), false),
      .listen_port =
          configured_port(ctx, jh_json_field(ota, "listenPort"), true),
      .sha256 = esp ? sha256 : NULL,
      .output = esp ? NULL : signed_output(ctx, config, copy),
      .canceled = upload_canceled,
      .progress = ctx->json ? NULL : upload_progress,
      .user = &progress};
  if ((!esp ||
       jh_cli_require(ctx, sha256 && *sha256 ? HAL_OK : HAL_ECONFIG, 6,
                      "ESP-IDF build omitted the OTA application SHA-256")) &&
      jh_cli_ok(ctx, jb_string_init(&password, jb_heap_allocator())) &&
      ota_password(ctx, ota, &password) && choose_device(ctx, ota, &options)) {
    options.password = jb_string_data(&password);
    jh_ota_upload_result_t result = {0};
    const char *operation = "OTA upload failed";
    const hal_status_t status = jh_ota_upload(&options, &result, &operation);
    if (progress.reported)
      (void)jh_cli_stdout(ctx, jh_span("\n"));
    if (jh_cli_require(ctx, status, status == HAL_ECANCELED ? 130 : 6,
                       operation))
      (void)jh_cli_stdout(
          ctx, jh_cli_join(ctx, JH_PARTS(jh_span("OTA image accepted by "),
                                         jh_span(result.address),
                                         jh_span("; device is rebooting.\n"))));
  }
  jh_ota_clear_password(password.data, password.length);
  jb_string_destroy(&password);
}

int jh_cli_ota_upload(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_file, "--file requires an OTA image path") ||
      !jh_cli_value(ctx, opt_target, "--target requires a target ID") ||
      !jh_cli_value(ctx, opt_host, "--host requires a name or IPv4 address"))
    return 0;
  if ((ctx->args.present[opt_output] &&
       !jh_cli_value(ctx, opt_output, "--output requires a signed OTA path")) ||
      (ctx->args.present[opt_sha256] &&
       !jh_cli_value(ctx, opt_sha256, "--sha256 requires a hex digest")) ||
      (ctx->args.present[opt_password_env] &&
       !jh_cli_value(ctx, opt_password_env, "--password-env requires a name")))
    return 0;
  jh_ota_upload_options_t options = {
      .file = ctx->args.values[opt_file],
      .target = ctx->args.values[opt_target],
      .host = ctx->args.values[opt_host],
      .output =
          ctx->args.present[opt_output] ? ctx->args.values[opt_output] : NULL,
      .sha256 =
          ctx->args.present[opt_sha256] ? ctx->args.values[opt_sha256] : NULL,
      .port = (uint16_t)jh_cli_count(
          ctx, opt_port, JH_OTA_DISCOVERY_PORT, UINT16_MAX,
          "--port requires an integer between 1 and 65535"),
      .listen_port = (uint16_t)jh_cli_count(
          ctx, opt_listen_port, JH_OTA_DISCOVERY_PORT, UINT16_MAX,
          "--listen-port requires an integer between 0 and 65535"),
      .slot_size = (uint32_t)jh_cli_count(
          ctx, opt_slot_size, 0u, UINT32_MAX,
          "--slot-size requires an integer between 1 and 4294967295"),
      .timeout_ms = (uint32_t)jh_cli_count(
          ctx, opt_timeout_ms, 0u, INT32_MAX,
          "--timeout-ms requires an integer between 1 and 2147483647")};
  if (ctx->failure.status == HAL_OK &&
      (!options.port ||
       (ctx->args.present[opt_slot_size] && !options.slot_size) ||
       (ctx->args.present[opt_timeout_ms] && !options.timeout_ms)))
    (void)jh_fail_text(&ctx->failure, HAL_EINVAL, 2,
                       "--port, --slot-size and --timeout-ms must be positive");
  if (ctx->failure.status != HAL_OK || !jh_cli_install_cancellation(ctx))
    return 0;

  jb_string_t password = {0};
  bool found = false;
  const char *password_env = ctx->args.present[opt_password_env]
                                 ? ctx->args.values[opt_password_env]
                                 : NULL;
  hal_status_t status = jb_string_init(&password, jb_heap_allocator());
  const char *operation = "cannot read the OTA password environment variable";
  if (status == HAL_OK && password_env) {
    status = jh_process_environment(password_env, &password, &found);
    if (status == HAL_OK && !found) {
      operation = "OTA password environment variable is unset";
      status = HAL_ECONFIG;
    }
  }
  if (status == HAL_OK && !password.length &&
      !ctx->args.present[opt_allow_empty_password]) {
    operation = "set --password-env or authorize an empty password";
    status = HAL_ECONFIG;
  }
  ota_progress_t progress = {.cli = ctx};
  jh_ota_upload_result_t result = {0};
  if (status == HAL_OK) {
    options.password = jb_string_data(&password);
    options.canceled = upload_canceled;
    options.progress = ctx->json ? NULL : upload_progress;
    options.user = &progress;
    status = jh_ota_upload(&options, &result, &operation);
  }
  jh_ota_clear_password(password.data, password.length);
  jb_string_destroy(&password);
  if (progress.reported)
    (void)jh_cli_stdout(ctx, jh_span("\n"));
  if (status != HAL_OK) {
    const int exit_code = status == HAL_ECANCELED                         ? 130
                          : status == HAL_ECONFIG || status == HAL_EINVAL ? 2
                                                                          : 4;
    (void)jh_fail_text(&ctx->failure, status, exit_code, operation);
  } else if (ctx->json) {
    jh_result_begin(ctx, 512u, 8u);
    jh_result_text(ctx, "command", "ota.upload");
    jh_result_text(ctx, "status", "HAL_OK");
    jh_result_text(ctx, "address", result.address);
    jh_result_number(ctx, "bytes", result.bytes);
    (void)jh_result_finish(ctx);
  } else {
    char line[128];
    (void)snprintf(line, sizeof line,
                   "OTA image accepted by %s; device is rebooting.\n",
                   result.address);
    (void)jh_cli_stdout(ctx, jh_span(line));
  }
  return 0;
}
