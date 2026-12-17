#include "jh_bootsel.h"
#include "jh_cli_serial.h"

static void volume_result(jh_cli_t *ctx, const jh_bootsel_volume_t *row) {
  const struct {
    const char *name;
    const jb_string_t *field;
  } fields[] = {{"path", &row->path},
                {"mount", &row->mount},
                {"volumeGuid", &row->volume_guid},
                {"label", &row->label},
                {"filesystem", &row->filesystem}};
  jh_result_object(ctx, NULL);
  for (size_t i = 0; i < COUNTOF(fields); ++i) {
    if (fields[i].field->length)
      jh_result_string(ctx, fields[i].name, jh_string_span(fields[i].field));
    else
      jh_result_null(ctx, fields[i].name);
  }
  jh_result_object_end(ctx);
}

size_t jh_cli_bootsel_bytes(const jb_vector_t *records,
                            const jh_bootsel_selection_t *selection) {
  size_t bytes = jh_cli_list_bytes(&selection->candidates) + 256u;
  for (size_t i = 0; i < jb_vector_size(records); ++i) {
    const jh_bootsel_volume_t *r = jb_vector_const_at(records, i);
    bytes += 128u + r->path.length + r->mount.length + r->volume_guid.length +
             r->label.length + r->filesystem.length;
  }
  return bytes;
}

void jh_cli_bootsel_fields(jh_cli_t *ctx, const jb_vector_t *records,
                           const jh_bootsel_selection_t *selection) {
  jh_result_list(ctx, "bootsel", &selection->candidates);
  jh_result_array(ctx, "bootselRecords");
  for (size_t i = 0; i < jb_vector_size(&selection->rows); ++i) {
    const size_t *index = jb_vector_const_at(&selection->rows, i);
    volume_result(ctx, jb_vector_const_at(records, *index));
  }
  jh_result_array_end(ctx);
}

static const char *optional_value(const jh_cli_t *ctx, jh_option_id_t id) {
  return ctx->args.present[id] ? ctx->args.values[id] : NULL;
}

int jh_cli_bootsel_list(jh_cli_t *ctx) {
  jb_vector_t records = {0};
  jh_bootsel_selection_t selection = {0};
  const char *id = optional_value(ctx, opt_bootsel_volume);
  if (id &&
      !jh_cli_value(
          ctx, opt_bootsel_volume,
          "--bootsel-volume requires a mount, device path or volume GUID"))
    return 0;
  const jh_bootsel_control_t control = {.canceled = jh_cli_canceled,
                                        .user = ctx};
  if (jh_cli_install_cancellation(ctx) &&
      jh_cli_ok(ctx, jh_bootsel_volumes_init(&records))) {
    const hal_status_t status = jh_bootsel_scan(&control, &records);
    (void)jh_cli_require(ctx, status, status == HAL_ECANCELED ? 130 : 4,
                         "cannot enumerate BOOTSEL drives");
  }
  if (ctx->failure.status == HAL_OK &&
      jh_cli_ok(ctx, jh_bootsel_select(&records, id, NULL, &selection))) {
    if (ctx->json) {
      jh_result_begin(ctx, jh_cli_bootsel_bytes(&records, &selection), 16u);
      jh_result_text(ctx, "command", "bootsel.list");
      jh_result_text(ctx, "status", "HAL_OK");
      jh_cli_bootsel_fields(ctx, &records, &selection);
      (void)jh_result_finish(ctx);
    } else {
      const bool found = jb_vector_size(&selection.candidates) != 0;
      (void)jh_cli_stdout(
          ctx, jh_span(found ? "BOOTSEL drives:\n" : "BOOTSEL drives: none\n"));
      if (found)
        (void)jh_cli_stdout(ctx,
                            jh_cli_lines(ctx, &selection.candidates, "  "));
    }
  }
  jh_bootsel_selection_destroy(&selection);
  jh_bootsel_volumes_destroy(&records);
  return 0;
}

static void image_result(jh_cli_t *ctx, const char *command, size_t bytes,
                         const jb_string_t *destination) {
  jh_result_begin(ctx, (destination ? destination->length : 0u) + 256u, 8u);
  jh_result_text(ctx, "command", command);
  jh_result_text(ctx, "status", "HAL_OK");
  jh_result_number(ctx, "bytes", bytes);
  if (destination)
    jh_result_string(ctx, "destination", jh_string_span(destination));
  (void)jh_result_finish(ctx);
}

static size_t image_budget(jh_cli_t *ctx) {
  size_t limit =
      jh_cli_count(ctx, opt_max_bytes, JH_BOOTSEL_MAX_BYTES, SIZE_MAX,
                   "--max-bytes requires a positive byte count");
  if (!limit && ctx->failure.status == HAL_OK)
    (void)jh_fail_text(&ctx->failure, HAL_EINVAL, 2,
                       "--max-bytes requires a positive byte count");
  return limit;
}

int jh_cli_bootsel_validate(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_file, "--file requires a UF2 artifact"))
    return 0;
  jb_file_data_t image = {0};
  const size_t budget = image_budget(ctx);
  if (ctx->failure.status == HAL_OK &&
      jh_bootsel_image(ctx->args.values[opt_file], budget, &image,
                       &ctx->failure) == HAL_OK) {
    if (ctx->json)
      image_result(ctx, "bootsel.validate", image.length, NULL);
    else
      (void)jh_cli_stdout(ctx, jh_span("UF2 artifact is complete.\n"));
  }
  jb_file_release(&image);
  return 0;
}

static hal_status_t upload_progress(void *user, bool touch, const char *path) {
  jh_cli_t *ctx = user;
  if (touch)
    (void)jh_cli_stdout(ctx, jh_span("Preparing 1200-bps BOOTSEL touch on "));
  else
    (void)jh_cli_stdout(
        ctx, jh_cli_join(ctx, JH_PARTS(jh_span("Copying "),
                                       jh_span(ctx->args.values[opt_file]),
                                       jh_span(" -> "))));
  (void)jh_cli_stdout(ctx, jh_span(path));
  (void)jh_cli_stdout(ctx, jh_span("\n"));
  return ctx->failure.status;
}

int jh_cli_bootsel_upload(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_file, "--file requires a UF2 artifact"))
    return 0;
  const char *port = optional_value(ctx, opt_port),
             *id = optional_value(ctx, opt_bootsel_volume);
  if ((port && !jh_cli_value(ctx, opt_port, "--port requires a serial port")) ||
      (id &&
       !jh_cli_value(
           ctx, opt_bootsel_volume,
           "--bootsel-volume requires a mount, device path or volume GUID")))
    return 0;
  const bool require_identity = ctx->args.present[opt_identity_json];
  if (require_identity && !port) {
    (void)jh_fail_text(&ctx->failure, HAL_EINVAL, 2,
                       "--identity-json requires --port");
    return 0;
  }
  jh_serial_expectation_t expected = {0};
  jb_string_t destination = {0};
  const jh_bootsel_options_t options = {
      .file = ctx->args.values[opt_file],
      .port = port,
      .selected_id = id,
      .expected = require_identity ? &expected : NULL,
      .timeout_ms = (uint32_t)jh_cli_count(
          ctx, opt_timeout_ms, port ? 8000u : 0u, INT32_MAX,
          "--timeout-ms requires an integer from 0 to 2147483647"),
      .max_bytes = image_budget(ctx),
      .canceled = jh_cli_canceled,
      .progress = ctx->json ? NULL : upload_progress,
      .user = ctx};
  size_t bytes = 0;
  if (ctx->failure.status == HAL_OK &&
      jh_cli_serial_expectation(ctx, &expected) &&
      jh_cli_ok(ctx, jb_string_init(&destination, jb_heap_allocator())) &&
      jh_cli_install_cancellation(ctx) &&
      jh_bootsel_upload(NULL, &options, &destination, &bytes, &ctx->failure) ==
          HAL_OK &&
      ctx->json)
    image_result(ctx, "bootsel.upload", bytes, &destination);
  jb_string_destroy(&destination);
  jh_serial_expectation_destroy(&expected);
  return 0;
}
