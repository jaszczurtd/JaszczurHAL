#include "jh_cli_internal.h"
#include "jh_ota_discovery.h"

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
  if (port == 0 || timeout_ms == 0)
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
