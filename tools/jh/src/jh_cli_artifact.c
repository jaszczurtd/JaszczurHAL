#include "jh_build_metadata.h"
#include "jh_cli_internal.h"
#include "jh_rp_artifacts.h"

static bool unsigned_option(jh_cli_t *ctx, jh_option_id_t option, uint64_t max,
                            uint64_t *value, const char *message) {
  return jh_cli_require(
      ctx,
      jh_metadata_unsigned(jh_span(ctx->args.values[option]), value) &&
              *value <= max
          ? HAL_OK
          : HAL_EINVAL,
      2, message);
}

static void package_ota(jh_cli_t *ctx) {
  uint64_t offset, generation;
  if (!jh_cli_value(ctx, opt_file, "package-ota requires --file") ||
      !jh_cli_value(ctx, opt_output, "package-ota requires --output") ||
      !jh_cli_value(ctx, opt_target, "package-ota requires --target") ||
      !unsigned_option(ctx, opt_program_offset, UINT32_MAX, &offset,
                       "package-ota requires an unsigned --program-offset") ||
      !unsigned_option(ctx, opt_generation, UINT32_MAX, &generation,
                       "package-ota requires an unsigned --generation") ||
      !jh_cli_require(
          ctx, ctx->args.present[opt_image_version] ? HAL_OK : HAL_EINVAL, 2,
          "package-ota requires --image-version"))
    return;
  const char *const *v = ctx->args.values;
  (void)jh_rp_package_ota(v[opt_file], v[opt_output], v[opt_target],
                          (uint32_t)offset, (uint32_t)generation,
                          v[opt_image_version], &ctx->failure);
}

static void merge_uf2(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_boot, "merge-uf2 requires --boot") ||
      !jh_cli_value(ctx, opt_application, "merge-uf2 requires --application") ||
      !jh_cli_value(ctx, opt_output, "merge-uf2 requires --output"))
    return;
  const char *const *v = ctx->args.values;
  (void)jh_rp_merge_uf2(v[opt_boot], v[opt_application], v[opt_output],
                        &ctx->failure);
}

static void check_range(jh_cli_t *ctx) {
  uint64_t start, end;
  if (!jh_cli_value(ctx, opt_file, "check-uf2-range requires --file") ||
      !unsigned_option(ctx, opt_start, UINT32_MAX, &start,
                       "check-uf2-range requires an unsigned --start") ||
      !unsigned_option(ctx, opt_end, UINT64_C(0x100000000), &end,
                       "check-uf2-range requires an unsigned --end"))
    return;
  (void)jh_rp_check_uf2_range(ctx->args.values[opt_file], (uint32_t)start, end,
                              &ctx->failure);
}

int jh_cli_artifact(jh_cli_t *ctx, jh_command_id_t command) {
  switch (command) {
  case cmd_artifact_package_ota:
    package_ota(ctx);
    break;
  case cmd_artifact_merge_uf2:
    merge_uf2(ctx);
    break;
  default:
    check_range(ctx);
    break;
  }
  if (ctx->failure.status == HAL_OK && ctx->json) {
    jh_result_begin(ctx, 128, 16);
    jh_result_text(ctx, "command", ctx->command->name);
    jh_result_text(ctx, "status", "HAL_OK");
    (void)jh_result_finish(ctx);
  }
  return 0;
}
