#include "jh_cli_fixture_ota.h"
#include "jh_json_digest.h"
#include "jh_process_support.h"
#include <jb/filesystem.h>
#include <string.h>

/* The variable that overrides the password of the header of an RP fixture. */
#define PASSWORD_VARIABLE "JH_OTA_TEST_PASSWORD"
#define ESP_MANIFEST "jh_esp_idf_artifacts.json"

static const char *option_or(const jh_cli_t *ctx, jh_option_id_t option,
                             const char *fallback) {
  return ctx->args.present[option] ? ctx->args.values[option] : fallback;
}

static bool is_esp(const jh_verify_fixture_t *fixture) {
  return (fixture->accepted & JH_VERIFY_OPT_IMAGES) != 0;
}

/* name below the directory of the fixture. */
static const char *fixture_path(jh_cli_t *ctx,
                                const jh_verify_fixture_t *fixture,
                                const char *name) {
  return jh_cli_path(
      ctx,
      jh_cli_text(ctx,
                  JH_PARTS(jh_span("tests/hardware/"), jh_span(fixture->name),
                           jh_span("/"), jh_span(name))),
      jh_cli_path(ctx, ctx->args.values[opt_root], ctx->base, true), false);
}

static bool read_file(jh_cli_t *ctx, const char *path, jb_file_data_t *data) {
  if (ctx->failure.status != HAL_OK)
    return false;
  const hal_status_t status = jb_file_read(path, jh_cli_limit(ctx), data);
  return status == HAL_OK || status == HAL_ENOMEM
             ? jh_cli_ok(ctx, status)
             : jh_cli_error(ctx, status, 3,
                            JH_PARTS(jh_span("cannot read "), jh_span(path)));
}

static bool refuse(jh_cli_t *ctx, const char *path, const char *reason) {
  return jh_cli_error(ctx, HAL_ECONFIG, 2,
                      JH_PARTS(jh_span(path), jh_span(": "), jh_span(reason)));
}

/* The password in the header of the fixture, whose bytes are wiped. */
static bool read_header(jh_cli_t *ctx, const char *path,
                        jb_string_t *password) {
  jb_file_data_t header = {0};
  bool found = false;
  if (!read_file(ctx, path, &header))
    return false;
  const hal_status_t status = jh_verify_ota_password(
      (jb_json_span_t){(const char *)header.data, header.length}, password,
      &found);
  jh_ota_clear_password((char *)header.data, header.length);
  jb_file_release(&header);
  return jh_cli_ok(ctx, status) &&
         (found || refuse(ctx, path, "no usable JH_OTA_TEST_PASSWORD"));
}

static bool read_password(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                          jb_string_t *password) {
  if (!jh_cli_ok(ctx, jb_string_init(password, jb_heap_allocator())))
    return false;
  bool found = false;
  if (!is_esp(fixture) &&
      !jh_cli_require(ctx,
                      jh_process_environment(
                          option_or(ctx, opt_password_env, PASSWORD_VARIABLE),
                          password, &found),
                      2, "cannot read the OTA password environment variable"))
    return false;
  return jb_string_size(password) != 0 ||
         read_header(ctx, fixture_path(ctx, fixture, fixture->secrets),
                     password);
}

/* The build of the assembly and runtime, whose application the run packages
 * as A and B next to it. */
static bool read_rp_build(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                          const jh_verify_options_t *options,
                          jh_verify_ota_options_t *ota) {
  const char *build =
      ctx->args.present[opt_artifact_dir]
          ? jh_cli_path(ctx, ctx->args.values[opt_artifact_dir], ctx->base,
                        true)
          : jh_cli_path(
                ctx,
                jh_cli_text(
                    ctx,
                    JH_PARTS(jh_span(".build/hardware/"),
                             jh_span(fixture->name), jh_span("/"),
                             options->assembly_target, jh_span("/"),
                             jh_span(options->assembly),
                             jh_span(strcmp(options->runtime, "freertos") == 0
                                         ? "/variants/FREERTOS"
                                         : ""))),
                jh_cli_path(ctx, ctx->args.values[opt_root], ctx->base, true),
                false);
  const char *container = jh_cli_path(ctx, "firmware.ota", build, false);
  ota->binary = jh_cli_path(ctx, "firmware.bin", build, false);
  ota->images[0].path = jh_cli_path(ctx, "hardware-A.ota", build, false);
  ota->images[1].path = jh_cli_path(ctx, "hardware-B.ota", build, false);
  ota->images[0].signed_path =
      jh_cli_path(ctx, "hardware-A.signed.ota", build, false);
  ota->images[1].signed_path =
      jh_cli_path(ctx, "hardware-B.signed.ota", build, false);
  jb_file_data_t application = {0}, packaged = {0};
  hal_status_t status = HAL_OK;
  if (read_file(ctx, ota->binary, &application) &&
      read_file(ctx, container, &packaged))
    status = jh_verify_ota_offset(
        (jb_json_span_t){(const char *)packaged.data, packaged.length},
        ota->target, &ota->program_offset);
  jb_file_release(&packaged);
  jb_file_release(&application);
  return ctx->failure.status == HAL_OK &&
         (status == HAL_OK ||
          refuse(ctx, container,
                 status == HAL_ECONFIG ? "an OTA image of another target"
                                       : "no OTA image"));
}

/* The record of the file name in the flash images of a manifest. */
static jb_json_tree_view_t flash_image(jb_json_tree_view_t root,
                                       jb_json_span_t name) {
  const jb_json_tree_view_t images = jh_json_field(root, "flashImages");
  for (size_t i = 0; i < jh_json_count(images); ++i) {
    const jb_json_tree_view_t image = jh_json_item(images, i);
    jb_json_span_t path = {0};
    if (jh_json_string(jh_json_field(image, "path"), &path) &&
        jh_span_equal(path, name))
      return image;
  }
  return (jb_json_tree_view_t){0};
}

/* The application of an ESP-IDF build with the manifest root, and its bytes,
 * which must be those of the manifest. */
static bool read_application(jh_cli_t *ctx, const char *build,
                             jb_json_tree_view_t root, jb_file_data_t *data,
                             jh_verify_ota_image_t *image) {
  jb_json_span_t name = {0}, sha256 = {0};
  int64_t size = 0;
  char digest[65];
  const char *manifest = jh_cli_path(ctx, ESP_MANIFEST, build, false);
  if (!jh_json_string(
          jh_json_field(jh_json_field(root, "artifacts"), "applicationBinary"),
          &name))
    return refuse(ctx, manifest, "names no application");
  const jb_json_tree_view_t record = flash_image(root, name);
  if (!jh_json_string(jh_json_field(record, "sha256"), &sha256) ||
      !jh_json_int64(jh_json_field(record, "size"), &size))
    return refuse(ctx, manifest, "describes no application image");
  if (!jh_json_lists(
          jh_json_field(jh_json_field(root, "integration"), "resolvedFeatures"),
          "HAL_ENABLE_OTA"))
    return refuse(ctx, manifest, "the build has no HAL_ENABLE_OTA");
  image->path =
      jh_cli_path(ctx, jh_cli_text(ctx, JH_PARTS(name)), build, false);
  image->sha256 = jh_cli_text(ctx, JH_PARTS(sha256));
  if (!read_file(ctx, image->path, data))
    return false;
  jh_sha256_data_hex(data->data, data->length, digest);
  if (data->length != (uint64_t)size || strcmp(digest, image->sha256) != 0)
    return refuse(ctx, image->path, "differs from its manifest");
  image->data = data->data;
  image->size = data->length;
  return true;
}

/* The ESP-IDF build of option, or of name in the fixture. Both builds of a run
 * are for the same target. */
static bool read_esp_build(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                           jh_option_id_t option, const char *name,
                           jh_cli_fixture_ota_t *ota, size_t index) {
  const char *build =
      ctx->args.present[option]
          ? jh_cli_path(ctx, ctx->args.values[option], ctx->base, true)
          : fixture_path(ctx, fixture, name);
  const char *manifest = jh_cli_path(ctx, ESP_MANIFEST, build, false);
  jb_json_tree_t *tree = NULL;
  jb_json_tree_view_t root = {0};
  jb_json_span_t target = {0};
  if (ctx->failure.status == HAL_OK &&
      jh_cli_ok(ctx, jh_check_load_object(manifest, jh_cli_limit(ctx), &tree,
                                          &root, &ctx->failure)) &&
      read_application(ctx, build, root, &ota->images[index],
                       &ota->options.images[index])) {
    if (!jh_json_string(jh_json_field(root, "target"), &target) ||
        (index != 0 && !jh_span_equal(target, jh_span(ota->options.target))))
      (void)refuse(ctx, manifest, "a build for another target");
    else
      ota->options.target = jh_cli_text(ctx, JH_PARTS(target));
  }
  jb_json_tree_destroy(tree);
  return ctx->failure.status == HAL_OK;
}

static void read_numbers(jh_cli_t *ctx, jh_verify_ota_options_t *ota) {
  ota->port = (uint16_t)jh_cli_fixture_positive(
      ctx, opt_ota_port, JH_OTA_DISCOVERY_PORT, UINT16_MAX,
      "--ota-port requires an integer between 1 and 65535");
  ota->gspi_hz = jh_cli_fixture_positive(
      ctx, opt_expected_gspi_hz, 31250000u, UINT32_MAX,
      "--expected-gspi-hz requires a positive integer of at most 4294967295");
  ota->gspi_program =
      (uint32_t)jh_cli_count(ctx, opt_expected_gspi_program, 0u, 1u,
                             "--expected-gspi-program requires 0 or 1");
}

bool jh_cli_fixture_ota_read(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                             jh_verify_options_t *options,
                             jh_cli_fixture_ota_t *ota) {
  if (fixture->secrets == NULL)
    return true;
  ota->options = (jh_verify_ota_options_t){
      .io = &jh_verify_ota_host,
      .host = option_or(ctx, opt_host, NULL),
      .step_ms = options->timeout_ms,
      .status_only = ctx->args.present[opt_status_only],
      .coexistence = ctx->args.present[opt_coexistence]};
  options->ota = &ota->options;
  read_numbers(ctx, &ota->options);
  if (!is_esp(fixture))
    ota->options.target = jh_cli_text(ctx, JH_PARTS(options->assembly_target));
  if (ctx->failure.status != HAL_OK || ota->options.status_only)
    return ctx->failure.status == HAL_OK;
  if (!read_password(ctx, fixture, &ota->password))
    return false;
  ota->options.password = jb_string_data(&ota->password);
  return is_esp(fixture) ? read_esp_build(ctx, fixture, opt_image_a,
                                          ".build/esp-idf/image-a", ota, 0) &&
                               read_esp_build(ctx, fixture, opt_image_b,
                                              ".build/esp-idf/image-b", ota, 1)
                         : read_rp_build(ctx, fixture, options, &ota->options);
}

void jh_cli_fixture_ota_release(jh_cli_fixture_ota_t *ota) {
  jh_ota_clear_password(ota->password.data, ota->password.length);
  jb_string_destroy(&ota->password);
  for (size_t i = 0; i < COUNTOF(ota->images); ++i)
    jb_file_release(&ota->images[i]);
}
