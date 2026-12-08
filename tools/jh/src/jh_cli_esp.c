/* Command-line interface to the ESP-IDF backend. */
#include "jh_cli_serial.h"
#include "jh_esp_build.h"
#include <string.h>

int jh_cli_esp(jh_cli_t *ctx, jh_command_id_t command) {
  const char *verb = ctx->command->second;
  char root_error[48], project_error[48];
  (void)snprintf(root_error, sizeof root_error, "esp %s requires --root", verb);
  (void)snprintf(project_error, sizeof project_error,
                 "esp %s requires --project", verb);
  if (!jh_cli_value(ctx, opt_root, root_error) ||
      !jh_cli_value(ctx, opt_project, project_error) ||
      (ctx->args.present[opt_sha256] &&
       !jh_cli_value(ctx, opt_sha256, "--sha256 requires a hex digest")) ||
      !jh_cli_install_cancellation(ctx))
    return 0;
  const jh_arguments_t *a = &ctx->args;
  jh_esp_options_t options = {0};
  options.root = jh_cli_checkout(ctx);
  options.base = ctx->base;
  options.action = command == cmd_esp_build   ? JH_ESP_ACTION_BUILD
                   : command == cmd_esp_flash ? JH_ESP_ACTION_FLASH
                                              : JH_ESP_ACTION_ARTIFACTS;
  options.project = a->values[opt_project];
  options.target = a->values[opt_target];
  options.board = a->values[opt_board_option];
  options.assembly = a->values[opt_assembly];
  options.name = a->values[opt_name];
  options.output = a->values[opt_output];
  options.variant = a->values[opt_variant_option];
  options.idf_dir = a->values[opt_idf_dir];
  options.port = a->values[opt_port];
  jh_serial_expectation_t identity = {0};
  options.require_available = a->present[opt_require_available];
  if (a->present[opt_identity_json]) {
    if (!jh_cli_serial_expectation(ctx, &identity)) {
      jh_serial_expectation_destroy(&identity);
      return 0;
    }
    options.identity = &identity;
  }
  options.manifest_sha256 = a->values[opt_sha256];
  options.project_config = a->values[opt_project_config];
  options.sources = &a->lists[opt_source];
  options.include_dirs = &a->lists[opt_include_dir];
  options.link_libraries = &a->lists[opt_link_library];
  options.defines = &a->lists[opt_define];
  options.clean = a->present[opt_clean];
  options.all_features = a->present[opt_all_features];
  options.log_to_stderr = ctx->json;
  options.canceled = jh_cli_canceled;
  jh_esp_result_t result;
  jh_esp_result_init(&result);
  if (ctx->failure.status == HAL_OK &&
      jh_cli_ok(ctx, jh_esp_run(&options, &result, &ctx->failure)) &&
      ctx->json) {
    jh_result_begin(ctx, jb_string_size(&result.build_dir) * 2 + 2048, 32);
    jh_result_text(ctx, "command", ctx->command->name);
    jh_result_text(ctx, "status", "HAL_OK");
    jh_result_string(ctx, "target", jh_string_span(&result.target));
    jh_result_string(ctx, "board", jh_string_span(&result.board));
    if (result.device_tree)
      jh_result_string(ctx, "assembly", jh_string_span(&result.assembly));
    jh_result_string(ctx, "buildDir", jh_string_span(&result.build_dir));
    jh_result_number(ctx, "flashImages", result.flash_images);
    jh_result_text(ctx, "manifestSha256", result.manifest_sha256);
    (void)jh_result_finish(ctx);
  }
  jh_esp_result_destroy(&result);
  jh_serial_expectation_destroy(&identity);
  return 0;
}
