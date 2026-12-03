#include "jh_cli_internal.h"
#include "jh_ota_discovery.h"
#include "jh_ota_upload.h"
#include "jh_process_support.h"

static void print_devices(jh_cli_t *ctx, const jb_vector_t *devices) {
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
  jh_result_begin(ctx, count * 1280u + 256u, 16u);
  jh_result_text(ctx, "command", "ota.discover");
  jh_result_text(ctx, "status", "HAL_OK");
  jh_result_array(ctx, "devices");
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
  (void)jh_result_finish(ctx);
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
  if (ctx->failure.status != HAL_OK || !jh_cli_install_cancellation(ctx))
    return 0;
  const jh_ota_discovery_options_t options = {
      .host = ctx->args.present[opt_host] ? ctx->args.values[opt_host] : NULL,
      .timeout_ms = timeout_ms,
      .port = port,
      .listen_port = listen_port,
      .canceled = jh_cli_canceled};
  jb_vector_t devices = {0};
  if (!jh_cli_ok(ctx,
                 jb_vector_init(&devices, sizeof(jh_ota_discovered_device_t),
                                jb_heap_allocator())))
    return 0;
  const char *operation = "OTA discovery failed";
  const hal_status_t status = jh_ota_discover(&options, &devices, &operation);
  if (status == HAL_OK)
    print_devices(ctx, &devices);
  else
    (void)jh_fail_text(&ctx->failure, status, status == HAL_ECANCELED ? 130 : 4,
                       operation);
  jb_vector_destroy(&devices);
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
