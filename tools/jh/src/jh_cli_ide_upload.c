#include "jh_cli_ide_upload.h"
#include "jh_bootsel.h"
#include "jh_esp_internal.h"
#include "jh_process_support.h"
#include <string.h>

static bool is(jb_json_tree_view_t model, const char *name, const char *text) {
  jb_json_span_t value = {0};
  return jh_json_string(jh_json_field(model, name), &value) &&
         jh_span_equal(value, jh_span(text));
}

static bool equal_value(jh_esp_t *env, jb_json_tree_view_t a,
                        jb_json_tree_view_t b) {
  return (jh_json_type(a) == JB_JSON_NULL && jh_json_type(b) == JB_JSON_NULL) ||
         esp_tree_equal(env, a, b);
}

static bool same_upload(jh_cli_t *ctx, jb_json_tree_view_t before,
                        jb_json_tree_view_t after, bool ota) {
  jh_esp_t env = {.failure = &ctx->failure};
  if (!esp_list_init(&env, &env.strings))
    return false;
  const char *const keys[] = {
      "toolchain", "target",        "board",    "assembly",
      "variant",   "identity",      "upload",   "uploadPort",
      "cmake",     "cmakeBuildDir", "buildDir", "featureResolution",
      "espIdf"};
  bool equal = true;
  for (size_t i = 0; i < COUNTOF(keys) && equal; ++i)
    equal = equal_value(&env, jh_json_field(before, keys[i]),
                        jh_json_field(after, keys[i]));
  const char *const image = ota ? "ota" : "uf2";
  if (equal)
    equal = equal_value(
        &env, jh_json_field(jh_json_field(before, "artifacts"), image),
        jh_json_field(jh_json_field(after, "artifacts"), image));
  if (equal && ota) {
    const jb_json_tree_view_t first = jh_json_field(before, "ota"),
                              second = jh_json_field(after, "ota");
    /* A CLI destination is part of the transfer even if the configured host
     * changes. Keep every other OTA field in the comparison. */
    if (*ctx->args.values[opt_host] && jh_json_type(first) == JB_JSON_OBJECT &&
        jh_json_type(second) == JB_JSON_OBJECT) {
      equal =
          jh_json_count(first) - (jh_json_field(first, "host").tree != NULL) ==
          jh_json_count(second) - (jh_json_field(second, "host").tree != NULL);
      for (size_t i = 0; equal && i < jh_json_count(first); ++i) {
        const jb_json_tree_view_t value = jh_json_item(first, i);
        jb_json_span_t key = {0};
        jb_json_tree_view_t peer = {0};
        if (jb_json_tree_key(value, &key) != HAL_OK) {
          equal = false;
        } else if (!jh_span_equal(key, jh_span("host"))) {
          equal = jb_json_tree_find(second, key, &peer) == HAL_OK &&
                  equal_value(&env, value, peer);
        }
      }
    } else
      equal = equal_value(&env, first, second);
  }
  jh_list_destroy(&env.strings);
  return jh_cli_require(ctx, equal ? HAL_OK : HAL_ECONFIG, 4,
                        "project configuration changed before upload");
}

static void upload_uf2(jh_cli_t *ctx, jb_json_tree_view_t config,
                       const char *file) {
  jb_json_span_t volume = {0};
  (void)jh_json_string(
      jh_json_field(jh_json_field(config, "upload"), "bootselVolume"), &volume);
  if (!file || !*file ||
      (volume.length && memchr(volume.data, '\0', volume.length) != NULL)) {
    (void)jh_cli_require(ctx, HAL_ECONFIG, 6,
                         "invalid UF2 file or BOOTSEL volume");
    return;
  }
  const jh_bootsel_options_t options = {
      .file = file,
      .selected_id = volume.length ? jh_cli_text(ctx, JH_PARTS(volume)) : NULL,
      .canceled = jh_cli_canceled};
  size_t bytes = 0;
  jb_string_t destination = {0};
  if (jh_cli_ok(ctx, jb_string_init(&destination, jb_heap_allocator()))) {
    if (jh_bootsel_upload(NULL, &options, &destination, &bytes,
                          &ctx->failure) == HAL_OK)
      (void)jh_cli_stdout(
          ctx,
          jh_cli_join(
              ctx, JH_PARTS(jh_span("Copied "), jh_span(file), jh_span(" -> "),
                            jh_string_span(&destination), jh_span("\n"))));
    else if (ctx->failure.exit_code != 4 && ctx->failure.exit_code != 8 &&
             ctx->failure.exit_code != 130)
      ctx->failure.exit_code = 6;
  }
  jb_string_destroy(&destination);
}

void jh_cli_ide_upload(jh_cli_t *ctx, const jh_compile_options_t *options,
                       bool ota) {
  jb_json_tree_t *selected = NULL, *rechecked = NULL;
  jb_json_tree_view_t initial = {0}, current = {0}, built = {0};
  jb_temp_dir_t *scratch = NULL;
  jh_compile_t compile = {0};
  if (!jh_cli_ok(ctx,
                 jh_compile_config(options, true, &selected, &ctx->failure)) ||
      !jh_cli_ok(ctx, jb_json_tree_root(selected, &initial))) {
    if (ctx->failure.exit_code == 2)
      ctx->failure.exit_code = 3;
    goto done;
  }
  const bool rp = is(initial, "target", "rp2040") ||
                  is(initial, "target", "rp2350-arm") ||
                  is(initial, "target", "rp2350-riscv");
  if (!jh_cli_require(ctx,
                      rp || (ota && is(initial, "toolchain", "esp-idf"))
                          ? HAL_OK
                          : HAL_EUNSUPPORTED,
                      8,
                      ota ? "upload-ota requires a native RP or ESP-IDF target"
                          : "upload-uf2 is RP-family/UF2 only"))
    goto done;
  if (!jh_cli_ok(ctx, jh_process_scratch(&scratch, &ctx->failure)))
    goto done;
  jh_compile_options_t request = *options;
  request.log = ctx->json ? stderr : stdout;
  if (ota)
    request.ota_copy = jb_temp_dir_path(scratch);
  else
    request.uf2_copy = jb_temp_dir_path(scratch);
  if (!jh_cli_ok(ctx, jh_compile_plan(&request, &compile, &ctx->failure))) {
    if (ctx->failure.exit_code == 2)
      ctx->failure.exit_code = 3;
    goto done;
  }
  if (!jh_cli_run_build(ctx, &request, &compile))
    goto done;
  if (!jh_cli_ok(ctx,
                 jh_compile_config(options, true, &rechecked, &ctx->failure))) {
    if (ctx->failure.exit_code != 130)
      ctx->failure.exit_code = 4;
    goto done;
  }
  if (jh_cli_ok(ctx, jb_json_tree_root(rechecked, &current)) &&
      jh_cli_ok(ctx, jb_json_tree_root(compile.config, &built)) &&
      same_upload(ctx, initial, current, ota) &&
      same_upload(ctx, initial, built, ota)) {
    if (ota)
      jh_cli_ide_ota_send(ctx, current, compile.ota, compile.ota_sha256);
    else
      upload_uf2(ctx, current, compile.uf2);
  }
done:
  (void)jh_cli_ok(ctx, jb_temp_dir_remove(&scratch));
  jh_compile_destroy(&compile);
  jb_json_tree_destroy(rechecked);
  jb_json_tree_destroy(selected);
}
