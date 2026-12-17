#include "jh_cli_ide_upload.h"
#include "jh_cli_serial.h"
#include "jh_esp_internal.h"
#include "jh_monitor.h"
#include "jh_process_support.h"
#include "jh_python_repr.h"
#include <jb/filesystem.h>
#include <string.h>

typedef enum { UF2, NEUTRAL, OTA, CMAKE_UPLOAD, ESP_FLASH } transport_t;

typedef struct {
  jh_cli_t *ctx;
  const jh_compile_options_t *options;
  jb_json_tree_view_t initial;
  transport_t transport;
  const char *project, *volume, *port, *resolved;
  jh_serial_expectation_t identity;
  const jh_serial_expectation_t *expected;
  jb_string_t marker;
} upload_t;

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

/* Ignore only a field whose effective value the caller pins explicitly. */
static bool same_except(jh_esp_t *env, jb_json_tree_view_t a,
                        jb_json_tree_view_t b, const char *field) {
  if (jh_json_type(a) != JB_JSON_OBJECT || jh_json_type(b) != JB_JSON_OBJECT)
    return equal_value(env, a, b);
  if (jh_json_count(a) - (jh_json_field(a, field).tree != NULL) !=
      jh_json_count(b) - (jh_json_field(b, field).tree != NULL))
    return false;
  for (size_t i = 0; i < jh_json_count(a); ++i) {
    const jb_json_tree_view_t value = jh_json_item(a, i);
    jb_json_span_t key = {0};
    jb_json_tree_view_t peer = {0};
    if (jb_json_tree_key(value, &key) != HAL_OK ||
        (!jh_span_equal(key, jh_span(field)) &&
         (jb_json_tree_find(b, key, &peer) != HAL_OK ||
          !equal_value(env, value, peer))))
      return false;
  }
  return true;
}

static bool uses_native_port(const upload_t *u) {
  return u->resolved && (u->transport == UF2 || u->transport == CMAKE_UPLOAD);
}

static bool same_upload(upload_t *u, jb_json_tree_view_t after, bool built) {
  jh_cli_t *ctx = u->ctx;
  const jb_json_tree_view_t before = u->initial;
  const bool ota = u->transport == OTA;
  jh_esp_t env = {.failure = &ctx->failure};
  if (!esp_list_init(&env, &env.strings))
    return false;
  const char *const keys[] = {
      "toolchain", "target",        "board",    "assembly",
      "variant",   "identity",      "upload",   "uploadPort",
      "cmake",     "cmakeBuildDir", "buildDir", "featureResolution",
      "espIdf"};
  bool equal = true;
  for (size_t i = 0; i < COUNTOF(keys) && equal; ++i) {
    /* Only the neutral build replaces these fields. The fresh project
     * selection must still match all the original values. */
    if (built && u->transport == NEUTRAL &&
        (!strcmp(keys[i], "identity") || !strcmp(keys[i], "cmake") ||
         !strcmp(keys[i], "cmakeBuildDir") || !strcmp(keys[i], "buildDir")))
      continue;
    const jb_json_tree_view_t a = jh_json_field(before, keys[i]);
    const jb_json_tree_view_t b = jh_json_field(after, keys[i]);
    if (built && uses_native_port(u) && !strcmp(keys[i], "upload"))
      equal = is(b, "port", u->resolved) && same_except(&env, a, b, "port");
    else if (built && uses_native_port(u) && !strcmp(keys[i], "uploadPort"))
      equal = is(after, "uploadPort", u->resolved);
    else
      equal = equal_value(&env, a, b);
  }
  const char *const image = ota ? "ota" : "uf2";
  if (equal && (ota || u->transport == UF2))
    equal = equal_value(
        &env, jh_json_field(jh_json_field(before, "artifacts"), image),
        jh_json_field(jh_json_field(after, "artifacts"), image));
  if (equal && ota) {
    const jb_json_tree_view_t first = jh_json_field(before, "ota"),
                              second = jh_json_field(after, "ota");
    /* A CLI destination is part of the transfer even if the configured host
     * changes. Keep every other OTA field in the comparison. */
    equal = *ctx->args.values[opt_host]
                ? same_except(&env, first, second, "host")
                : equal_value(&env, first, second);
  }
  jh_list_destroy(&env.strings);
  return jh_cli_require(ctx, equal ? HAL_OK : HAL_ECONFIG, 4,
                        "project configuration changed before upload");
}

static void upload_uf2(upload_t *u, const char *file) {
  jh_cli_t *ctx = u->ctx;
  if (!file || !*file) {
    (void)jh_cli_require(ctx, HAL_ECONFIG, 6, "invalid UF2 file");
    return;
  }
  const jh_bootsel_options_t options = {.file = file,
                                        .selected_id = u->volume,
                                        .port = u->port,
                                        .expected =
                                            u->port ? u->expected : NULL,
                                        .timeout_ms = u->port ? 8000u : 0u,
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

static bool have_drive(upload_t *u, const char *id) {
  jh_cli_t *ctx = u->ctx;
  jb_vector_t records = {0};
  jh_bootsel_selection_t selection = {0};
  const jh_bootsel_control_t control = {.canceled = jh_cli_canceled};
  bool found = false;
  if (jh_cli_ok(ctx, jh_bootsel_volumes_init(&records))) {
    const hal_status_t status = jh_bootsel_scan(&control, &records);
    if (jh_cli_require(ctx, status, status == HAL_ECANCELED ? 130 : 4,
                       "cannot enumerate BOOTSEL drives") &&
        jh_cli_ok(ctx, jh_bootsel_select(&records, id, NULL, &selection)))
      found = jb_vector_size(&selection.candidates) != 0;
  }
  jh_bootsel_selection_destroy(&selection);
  jh_bootsel_volumes_destroy(&records);
  return found;
}

/* Resolve a by-id alias afresh, including after a build or a monitor pause.
 * Never redirect an explicit selection to a different device. */
static bool inspect_port(upload_t *u, bool probe) {
  jh_cli_t *ctx = u->ctx;
  jb_vector_t records = {0};
  jb_string_t resolved = {0};
  size_t index = SIZE_MAX;
  jh_serial_match_t match = {0};
  jh_serial_decision_t decision = JH_PORT_UNKNOWN;
  bool accepted = false;
  if (jh_cli_ok(ctx, jh_serial_records_init(&records)) &&
      jh_cli_ok(ctx, jb_string_init(&resolved, jb_heap_allocator())) &&
      jh_cli_require(ctx,
                     jh_serial_check(NULL, u->port, probe ? NULL : u->expected,
                                     probe || u->transport == ESP_FLASH,
                                     &resolved, &records, &index, &match,
                                     &decision),
                     4, "cannot inspect upload port")) {
    accepted = decision == JH_PORT_ACCEPTED;
    if (!probe) {
      if (!accepted)
        (void)jh_cli_error(
            ctx, HAL_ECONFIG, 4,
            JH_PARTS(
                jh_span(decision == JH_PORT_UNVERIFIED
                            ? "refusing upload to unverified port: "
                            : "selected upload port is stale or unavailable: "),
                jh_string_span(&resolved)));
      /* ESP flash consumes the verified by-id alias. Its native tty may
       * move during the build or the monitor handoff. */
      else if (u->resolved && !(u->transport == ESP_FLASH && u->expected) &&
               strcmp(u->resolved, jb_string_data(&resolved)))
        (void)jh_cli_require(ctx, HAL_ECONFIG, 4,
                             "upload port changed during upload");
      else
        u->resolved = jh_cli_text(ctx, JH_PARTS(jh_string_span(&resolved)));
    }
  }
  jb_string_destroy(&resolved);
  jh_serial_records_destroy(&records);
  return accepted && ctx->failure.status == HAL_OK;
}

static bool release_monitor(upload_t *u) {
  jh_cli_t *ctx = u->ctx;
  const jh_monitor_host_t host = {.canceled = jh_cli_canceled,
                                  .working_directory = ctx->base};
  jb_string_t report = {0};
  bool released = false;
  if (jh_cli_ok(ctx, jb_string_init(&report, jb_heap_allocator()))) {
    const hal_status_t status = jh_monitor_release_upload(
        &host, u->project, u->resolved, &u->marker, &report, &released);
    if (report.length)
      fputs(jb_string_data(&report), stderr);
    if (jh_cli_canceled(NULL) || status == HAL_ECANCELED)
      (void)jh_cli_require(ctx, HAL_ECANCELED, 130, "upload canceled");
    else if (!released || status != HAL_OK)
      (void)jh_cli_require(
          ctx, status == HAL_OK ? HAL_EBUSY : status, 4,
          "cannot safely release the selected serial port for upload");
    else if (u->marker.length)
      fprintf(stderr, "Project monitor released %s for upload.\n", u->resolved);
  }
  jb_string_destroy(&report);
  return ctx->failure.status == HAL_OK;
}

static bool select_port(upload_t *u) {
  jh_cli_t *ctx = u->ctx;
  const bool rp = u->transport == UF2 || u->transport == NEUTRAL;
  const bool esp = u->transport == ESP_FLASH;
  const bool enabled = jh_cli_config_boolean(
      jh_json_field(jh_json_field(u->initial, "identity"), "enabled"));
  const bool allow = ctx->args.present[opt_allow_unverified_port];
  const jb_json_span_t configured = jh_cli_config_port(u->initial);
  if (configured.length && memchr(configured.data, '\0', configured.length))
    return jh_cli_require(ctx, HAL_ECONFIG, 4, "invalid serial upload port");
  const char *port =
      configured.length ? jh_cli_text(ctx, JH_PARTS(configured)) : NULL;
  if (rp && u->volume && have_drive(u, u->volume))
    return true;
  u->port = port;
  const bool stale = u->transport == UF2 && port && !*u->options->port &&
                     !inspect_port(u, true);
  /* A configured UF2 volume was already checked above. A different drive
   * must not suppress discovery of this board's verified CDC port. */
  if (!esp && (!port || stale) && !(u->transport == UF2 && u->volume) &&
      have_drive(u, NULL)) {
    u->port = NULL;
    return true;
  }
  if (ctx->failure.status != HAL_OK)
    return false;
  if (enabled) {
    if (!jh_cli_project_identity(ctx, u->initial, &u->identity))
      return false;
    if (!port || stale) {
      jb_string_t selected = {0};
      if (jh_cli_ok(ctx, jb_string_init(&selected, jb_heap_allocator())) &&
          jh_cli_verified_port(ctx, &u->identity, &selected) &&
          selected.length) {
        u->port = jh_cli_text(ctx, JH_PARTS(jh_string_span(&selected)));
        printf("Using verified serial port: %s\n", u->port);
      }
      jb_string_destroy(&selected);
      if (ctx->failure.status != HAL_OK)
        return false;
    }
    if (!allow)
      u->expected = &u->identity;
    else if (u->port)
      fputs("warning: unverified serial upload allowed by "
            "--allow-unverified-port\n",
            stderr);
  }
  if (!u->port) {
    if (esp)
      return jh_cli_require(
          ctx, HAL_EINVAL, 2,
          "ESP-IDF upload requires --port or a port selected with change-port");
    if (u->expected && u->transport != UF2)
      return jh_cli_require(ctx, HAL_ECONFIG, 4,
                            "no verified serial upload port");
    return true;
  }
  return inspect_port(u, false) && (esp || release_monitor(u));
}

static bool recheck(upload_t *u, jb_json_tree_view_t built) {
  jh_cli_t *ctx = u->ctx;
  jb_json_tree_t *fresh = NULL;
  jb_json_tree_view_t view = {0};
  bool ok = jh_cli_ok(ctx, jh_compile_config(u->options, true, &fresh,
                                             &ctx->failure)) &&
            jh_cli_ok(ctx, jb_json_tree_root(fresh, &view)) &&
            same_upload(u, view, false) && same_upload(u, built, true);
  if (!ok && ctx->failure.exit_code != 130)
    ctx->failure.exit_code = 4;
  jb_json_tree_destroy(fresh);
  return ok;
}

/* CMake's upload target and ESP flash consume the locked build tree. */
static const char *prepare_transfer(void *context, jb_json_tree_view_t built) {
  upload_t *u = context;
  if (!recheck(u, built))
    return NULL;
  if (!u->port)
    return "";
  if (u->transport == ESP_FLASH &&
      (!inspect_port(u, false) || !release_monitor(u) || !recheck(u, built)))
    return NULL;
  return inspect_port(u, false) ? u->resolved : NULL;
}

static bool choose_transport(upload_t *u) {
  jh_cli_t *ctx = u->ctx;
  const jb_json_tree_view_t config = u->initial;
  const jb_json_tree_view_t upload = jh_json_field(config, "upload");
  const bool rp = is(config, "target", "rp2040") ||
                  is(config, "target", "rp2350-arm") ||
                  is(config, "target", "rp2350-riscv");
  const bool cmake = is(config, "toolchain", "cmake");
  const bool esp = is(config, "toolchain", "esp-idf");
  const char *action = ctx->command->second;
  if (!strcmp(action, "upload-ota")) {
    u->transport = OTA;
    return jh_cli_require(ctx, rp || esp ? HAL_OK : HAL_EUNSUPPORTED, 8,
                          "upload-ota requires a native RP or ESP-IDF target");
  }
  if (!strcmp(action, "clear-identity")) {
    if (!rp || !cmake || !is(upload, "strategy", "uf2"))
      return jh_cli_require(
          ctx, HAL_EUNSUPPORTED, 8,
          "clear-identity requires a native RP target with UF2 upload");
    u->transport = NEUTRAL;
  } else if (!strcmp(action, "upload-uf2")) {
    if (!rp)
      return jh_cli_require(ctx, HAL_EUNSUPPORTED, 8,
                            "upload-uf2 is RP-family/UF2 only");
    u->transport = UF2;
  } else if (esp)
    u->transport = ESP_FLASH;
  else if (!cmake)
    return jh_cli_require(ctx, HAL_EUNSUPPORTED, 8,
                          "unsupported upload toolchain");
  else if (rp &&
           (is(upload, "strategy", "uf2") || is(upload, "strategy", "serial") ||
            !jh_json_field(upload, "strategy").tree))
    u->transport = UF2;
  else {
    u->transport = CMAKE_UPLOAD;
    if (is(upload, "strategy", "openocd"))
      return true;
  }
  jb_json_span_t volume = {0};
  if (jh_json_string(jh_json_field(upload, "bootselVolume"), &volume) &&
      jh_python_strip(volume, &volume) && volume.length) {
    if (memchr(volume.data, '\0', volume.length))
      return jh_cli_require(ctx, HAL_ECONFIG, 6, "invalid BOOTSEL volume");
    u->volume = jh_cli_text(ctx, JH_PARTS(volume));
  }
  return ctx->failure.status == HAL_OK &&
         (!strcmp(action, "upload-uf2") || select_port(u));
}

void jh_cli_ide_upload(jh_cli_t *ctx, const jh_compile_options_t *options) {
  jb_json_tree_t *selected = NULL;
  jb_json_tree_view_t built = {0};
  jb_temp_dir_t *scratch = NULL;
  jh_compile_t compile = {0};
  jh_compile_options_t request = *options;
  upload_t u = {.ctx = ctx, .options = options};
  if (!jh_cli_ok(ctx,
                 jh_compile_config(options, true, &selected, &ctx->failure)) ||
      !jh_cli_ok(ctx, jb_json_tree_root(selected, &u.initial))) {
    if (ctx->failure.exit_code == 2)
      ctx->failure.exit_code = 3;
    goto done;
  }
  u.project = jh_cli_path(ctx, options->project, ctx->base, true);
  if (!jh_cli_ok(ctx, jb_string_init(&u.marker, jb_heap_allocator())) ||
      !choose_transport(&u))
    goto done;
  request.log = ctx->json ? stderr : stdout;
  const jh_compile_upload_t transfer = {.prepare = prepare_transfer,
                                        .context = &u,
                                        .port = u.port,
                                        .identity = u.expected};
  if (u.transport == ESP_FLASH || u.transport == CMAKE_UPLOAD)
    request.upload = &transfer;
  else {
    if (!jh_cli_ok(ctx, jh_process_scratch(&scratch, &ctx->failure))) {
      if (ctx->failure.exit_code != 130)
        ctx->failure.exit_code = 6;
      goto done;
    }
    if (u.transport == OTA)
      request.ota_copy = jb_temp_dir_path(scratch);
    else {
      request.neutral_identity = u.transport == NEUTRAL;
      request.uf2_copy = jb_temp_dir_path(scratch);
    }
  }
  /* Keep the original selection for the check after the build. Only the
   * configured CMake port may be replaced with its native device name. */
  if (uses_native_port(&u))
    request.port = u.resolved;
  if (!jh_cli_ok(ctx, jh_compile_plan(&request, &compile, &ctx->failure))) {
    if (ctx->failure.exit_code == 2)
      ctx->failure.exit_code = 3;
    goto done;
  }
  if (!jh_cli_run_build(ctx, &request, &compile)) {
    /* A CMake upload target includes its own configure and build steps. */
    if (u.transport == CMAKE_UPLOAD && ctx->failure.exit_code == 5)
      ctx->failure.exit_code = 6;
    goto done;
  }
  if (request.upload ||
      !jh_cli_ok(ctx, jb_json_tree_root(compile.config, &built)) ||
      !recheck(&u, built))
    goto done;
  if (u.transport == OTA)
    jh_cli_ide_ota_send(ctx, u.initial, compile.ota, compile.ota_sha256);
  else if (!u.port || inspect_port(&u, false))
    upload_uf2(&u, compile.uf2);
done:
  if (u.marker.length) {
    const hal_status_t status =
        jh_monitor_upload_finish(jb_string_data(&u.marker));
    (void)jh_cli_require(ctx, status, 4, "cannot remove upload marker");
  }
  jb_string_destroy(&u.marker);
  jh_serial_expectation_destroy(&u.identity);
  (void)jh_cli_ok(ctx, jb_temp_dir_remove(&scratch));
  jh_compile_destroy(&compile);
  jb_json_tree_destroy(selected);
}
