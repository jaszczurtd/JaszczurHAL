#include "jh_component_git.h"
#include "jh_esp_build.h"
#include "jh_host_tools.h"

#include <string.h>
int jh_cli_esp_setup(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_root, "esp setup requires --root") ||
      !jh_cli_install_cancellation(ctx))
    return 0;
  if (ctx->args.present[opt_init_submodules] &&
      !jh_cli_require(
          ctx,
          ctx->args.present[opt_idf_dir] && !ctx->args.present[opt_check]
              ? HAL_OK
              : HAL_EINVAL,
          2, "--init-submodules requires --idf-dir without --check"))
    return 0;
  const char *root = jh_cli_checkout(ctx);
  const char *path = jh_host_env(ctx, "JH_DEPENDENCY_ROOT");
  const char *dependencies =
      path[0] ? jh_cli_path(ctx, path, ctx->base, true) : root;
  const char *override = NULL;
  if (ctx->args.present[opt_idf_dir])
    override = jh_cli_path(ctx, ctx->args.values[opt_idf_dir], ctx->base, true);
  const char *sdk = NULL;
  bool changed = false;
  if (ctx->failure.status == HAL_OK &&
      !jh_git_component(ctx, root, dependencies, "esp-idf", override, &sdk,
                        &changed))
    (void)jh_cli_require(ctx, HAL_ECONFIG, 3,
                         "ESP-IDF source specification is missing");
  if (ctx->failure.status != HAL_OK ||
      !jh_cli_require(ctx, sdk ? HAL_OK : HAL_ECONFIG, 3,
                      "ESP-IDF source path is missing"))
    return 0;
  const bool sources = ctx->args.present[opt_sources_only];
  const jh_esp_options_t options = {.root = root,
                                    .base = ctx->base,
                                    .idf_dir = sdk,
                                    .component_python =
                                        ctx->args.values[opt_python],
                                    .canceled = jh_cli_canceled,
                                    .log = ctx->json ? stderr : stdout,
                                    .log_to_stderr = ctx->json};
  if (!sources &&
      !jh_cli_ok(ctx, jh_esp_setup_tools(&options, ctx->args.present[opt_check],
                                         &ctx->failure)))
    return 0;
  if (ctx->json) {
    jh_result_begin(ctx, 2 * strlen(sdk) + 256, 8);
    jh_result_text(ctx, "command", "esp.setup");
    jh_result_text(ctx, "status", "HAL_OK");
    jh_result_text(ctx, "path", sdk);
    jh_result_boolean(ctx, "sourcesOnly", sources);
    (void)jh_result_finish(ctx);
  } else if (sources) {
    (void)jh_cli_stdout(
        ctx, jh_cli_join(ctx, JH_PARTS(jh_span("ESP-IDF sources ready: "),
                                       jh_span(sdk), jh_span("\n"))));
  }
  return 0;
}
