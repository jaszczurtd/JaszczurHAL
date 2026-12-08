/* Flash an ESP-IDF build without giving a build target an opportunity to
 * regenerate the images between validation and the first serial write. */
#include "jh_build_metadata.h"
#include "jh_esp_internal.h"
#include "jh_json_check.h"
#include "jh_json_digest.h"
#include <jb/filesystem.h>
#include <string.h>

static bool verified_bytes(jh_esp_t *e, const char *path,
                           jb_json_span_t expected, jb_file_data_t *data) {
  char digest[65];
  if (!esp_read(e, path, data))
    return false;
  jh_sha256_data_hex(data->data, data->length, digest);
  return jh_span_equal(jh_span(digest), expected) ||
         ESP_FAIL(e, jh_span("SHA-256 differs from the verified build: "),
                  jh_span(path));
}

/* Kconfig writes one assignment per line. The selected esptool switches use
 * strings without escapes or boolean y. Strip only the surrounding quotes. */
static jb_json_span_t setting(jb_json_span_t config, const char *name) {
  jb_json_span_t value = esp_sdkconfig_value(config, name);
  if (value.length >= 2 && value.data[0] == '"' &&
      value.data[value.length - 1] == '"') {
    ++value.data;
    value.length -= 2;
  }
  return value;
}

static bool enabled(jb_json_span_t config, const char *key) {
  return jh_span_equal(setting(config, key), jh_span("y"));
}

/* Derive switches from digest-bound sdkconfig, then check the corresponding
 * SDK-generated settings. No @response file or arbitrary tokens from a
 * build directory are passed to esptool. */
static bool flash_options(jh_esp_t *e, jb_json_span_t config,
                          jb_json_tree_view_t flasher, jb_vector_t *args) {
  const jb_json_tree_view_t extra =
      jh_json_field(flasher, "extra_esptool_args");
  const jb_json_tree_view_t settings = jh_json_field(flasher, "flash_settings");
  const bool secure = enabled(config, "CONFIG_SECURE_BOOT") ||
                      enabled(config, "CONFIG_SECURE_FLASH_ENC_ENABLED");
  const bool stub = !enabled(config, "CONFIG_ESPTOOLPY_NO_STUB");
  bool sdk_stub = false;
  if (!jh_span_equal(esp_field_text(extra, "chip", NULL),
                     jh_span(e->model.idf_target)) ||
      jb_json_tree_get_bool(jh_json_field(extra, "stub"), &sdk_stub) !=
          HAL_OK ||
      sdk_stub != stub)
    return ESP_FAIL(
        e, jh_span("flasher_args.json chip or stub differs from the build"));
  struct {
    const char *option, *member;
    jb_json_span_t value;
  } fields[] = {
      {"--before=", "before", setting(config, "CONFIG_ESPTOOLPY_BEFORE")},
      {"--after=", "after",
       secure ? jh_span("no-reset")
              : setting(config, "CONFIG_ESPTOOLPY_AFTER")},
      {"--flash-mode=", "flash_mode",
       enabled(config, "CONFIG_BOOTLOADER_FLASH_DC_AWARE")
           ? jh_span("dout")
           : setting(config, "CONFIG_ESPTOOLPY_FLASHMODE")},
      {"--flash-freq=", "flash_freq",
       setting(config, "CONFIG_ESPTOOLPY_FLASHFREQ")},
      {"--flash-size=", "flash_size",
       setting(config, "CONFIG_ESPTOOLPY_FLASHSIZE")},
  };
  for (size_t i = 0; i < COUNTOF(fields) && esp_ok(e); ++i) {
    if (!fields[i].value.length ||
        !jh_span_equal(fields[i].value, esp_field_text(i < 2 ? extra : settings,
                                                       fields[i].member, NULL)))
      return ESP_FAIL(e, jh_span("flasher_args.json differs from sdkconfig: "),
                      jh_span(fields[i].member));
    if (i == 2) {
      if (!stub)
        (void)esp_push(e, args, jh_span("--no-stub"));
      (void)esp_push(e, args, jh_span("write-flash"));
    }
    (void)esp_push(
        e, args,
        jh_span(ESP_TEXT(e, jh_span(fields[i].option), fields[i].value)));
  }
  return esp_ok(e);
}

static bool stage_images(jh_esp_t *e, const char *directory,
                         jb_json_tree_view_t images, jb_vector_t *args) {
  if (!jh_json_count(images))
    return ESP_FAIL(e, jh_span("no flash images in verified manifest"));
  for (size_t i = 0; i < jh_json_count(images) && esp_ok(e); ++i) {
    const jb_json_tree_view_t image = jh_json_item(images, i);
    const char *source = esp_join(
        e, e->build_dir, ESP_TEXT(e, esp_field_text(image, "path", NULL)));
    const char *copy = esp_join(
        e, directory, ESP_TEXT(e, jh_span(esp_decimal(e, i)), jh_span(".bin")));
    jb_file_data_t bytes = {0};
    jb_json_span_t offset = esp_field_text(image, "offset", NULL);
    int64_t size = 0;
    uint64_t address = 0;
    if (verified_bytes(e, source, esp_field_text(image, "sha256", NULL),
                       &bytes)) {
      if (!jh_json_int64(jh_json_field(image, "size"), &size) || size <= 0 ||
          bytes.length != (uint64_t)size ||
          !jh_metadata_unsigned(offset, &address)) {
        (void)ESP_FAIL(e, jh_span("invalid flash address or size for "),
                       jh_span(source));
      } else {
        bool changed;
        const hal_status_t status = jb_file_write_atomic(
            copy, bytes.data, bytes.length, false, &changed);
        if (status != HAL_OK)
          (void)jh_fail(
              e->failure, status, 1,
              JH_PARTS(jh_span("cannot stage flash image "), jh_span(source)));
        (void)esp_push(e, args, jh_span(esp_hex(e, address)));
        (void)esp_push(e, args, jh_span(copy));
      }
    }
    jb_file_release(&bytes);
  }
  return esp_ok(e);
}

static bool verify_port(jh_esp_t *e) {
  if (!e->options->require_available && !e->options->identity)
    return true;
  jb_vector_t ports = {0};
  jb_string_t resolved = {0};
  if (esp_storage(e, jh_serial_records_init(&ports)) &&
      esp_storage(e, jb_string_init(&resolved, jb_heap_allocator()))) {
    size_t index;
    jh_serial_match_t match;
    jh_serial_decision_t decision;
    hal_status_t status =
        jh_serial_check(NULL, e->options->port, e->options->identity, true,
                        &resolved, &ports, &index, &match, &decision);
    if (status == HAL_OK && decision != JH_PORT_ACCEPTED)
      status = HAL_ECONFIG;
    if (status != HAL_OK)
      (void)jh_fail(
          e->failure, status, 4,
          JH_PARTS(
              jh_span("refusing flash on unavailable or unverified port: "),
              jh_span(e->options->port)));
  }
  jb_string_destroy(&resolved);
  jh_serial_records_destroy(&ports);
  return esp_ok(e);
}

/* pyserial opens a URL port (rfc2217://, socket://) itself, as idf.py passed
 * it; a device name gets the form the host opens. */
static hal_status_t port_name(const char *port, jb_string_t *out) {
  return strstr(port, "://") != NULL ? jb_string_assign(out, port, strlen(port))
                                     : jh_serial_open_name(NULL, port, out);
}

bool esp_flash(jh_esp_t *e, const char *manifest_sha256) {
  const char *temporary = NULL;
  jb_file_data_t bytes = {0}, config = {0};
  jb_json_tree_t *manifest = NULL, *settings = NULL;
  jb_json_tree_view_t root = {0}, flasher = {0};
  jb_vector_t args = {0}, environment = {0};
  jb_string_t log = {0}, raw = {0}, port = {0};
  if (!esp_list_init(e, &args) ||
      !esp_storage(e, jb_string_init(&raw, jb_heap_allocator())) ||
      !esp_storage(e, jb_string_init(&log, jb_heap_allocator())) ||
      !esp_storage(e, jb_string_init(&port, jb_heap_allocator())) ||
      !verified_bytes(e, esp_join(e, e->build_dir, JH_ESP_MANIFEST),
                      jh_span(manifest_sha256), &bytes))
    goto done;
  manifest = esp_parse_text(
      e, (jb_json_span_t){(const char *)bytes.data, bytes.length}, &root);
  const jb_json_tree_view_t configuration =
      jh_json_field(root, "configuration");
  if (!manifest ||
      !verified_bytes(e, esp_join(e, e->build_dir, "sdkconfig"),
                      esp_field_text(configuration, "sdkconfigSha256", NULL),
                      &config))
    goto done;
  settings = esp_load_json(e, esp_join(e, e->build_dir, "flasher_args.json"),
                           true, &flasher);
  if (!settings)
    goto done;
  const char *baud = esp_environment_get(&e->environment, "ESPBAUD");
  if (baud == NULL || !*baud)
    baud = "460800";
  /* esptool opens the selected alias, so a by-id selection keeps its device
   * identity even if a different device takes over the old tty number. */
  if (!esp_storage(e, port_name(e->options->port, &port)))
    goto done;
  const jb_json_tree_view_t wrapper =
      jh_json_field(configuration, "esptoolWrapper");
  const jb_json_span_t wrapper_path = esp_field_text(wrapper, "path", NULL);
  const char *entry = wrapper_path.length ? ESP_TEXT(e, wrapper_path) : NULL;
  const char *override =
      esp_environment_get(&e->environment, "ESPTOOL_WRAPPER");
  if (override && *override) {
    const char *selected = esp_resolve(e, override, e->build_dir);
    if (!esp_ok(e) || !jh_span_equal(jh_span(selected), wrapper_path)) {
      (void)ESP_FAIL(e, jh_span("ESPTOOL_WRAPPER differs from the configured "
                                "build; rebuild with the selected wrapper"));
      goto done;
    }
  }
  const char *prefix[] = {
      entry ? entry : "-m",
      "esptool",
      "--chip",
      e->model.idf_target,
      ESP_TEXT(e, jh_span("--port="), jh_string_span(&port)),
      ESP_TEXT(e, jh_span("--baud="), jh_span(baud))};
  for (size_t i = 0; i < COUNTOF(prefix); ++i)
    (void)esp_push(e, &args, jh_span(prefix[i]));
  /* As idf.py flash runs it: in the build directory, where esptool also
   * reads esptool.cfg, with ESPPORT and ESPBAUD of this flash and TMPDIR in
   * tmp/, which also holds the staged images. */
  if (!esp_idf_environment(e, &e->environment, &environment) ||
      !esp_environment_set(e, &environment, "ESPPORT", jb_string_data(&port)) ||
      !esp_environment_set(e, &environment, "ESPBAUD", baud))
    goto done;
  temporary = esp_temporary(e, &environment);
  if (!esp_ok(e) ||
      !flash_options(e,
                     (jb_json_span_t){(const char *)config.data, config.length},
                     flasher, &args) ||
      !stage_images(e, temporary, jh_json_field(root, "flashImages"), &args))
    goto done;
  const esp_process_t process = {esp_idf_python(e),
                                 &args,
                                 e->build_dir,
                                 &environment,
                                 ESP_RUN_MERGE,
                                 true,
                                 true,
                                 0,
                                 &raw,
                                 NULL,
                                 0};
  const char *logfile = esp_join(e, e->build_dir, JH_ESP_FLASH_LOG);
  if (!esp_ok(e) || !verify_port(e))
    goto done;
  /* Python opens the wrapper by its path, so it is checked last. Post-flash
   * artifact validation hashes it again: a change during the flash fails. */
  if (entry) {
    jb_file_data_t script = {0};
    (void)verified_bytes(e, entry, esp_field_text(wrapper, "sha256", NULL),
                         &script);
    jb_file_release(&script);
    if (!esp_ok(e))
      goto done;
  }
  int code = -1;
  hal_status_t status = esp_process(e, &process, &code);
  if (esp_ok(e) && status != HAL_OK) {
    (void)esp_write_text(
        e, logfile,
        jh_span(ESP_TEXT(e, jh_span("Cannot start ESP-IDF flash: "),
                         jh_span(hal_status_to_string(status)),
                         jh_span("\n"))));
    (void)ESP_FAIL(e, jh_span("Cannot start ESP-IDF flash: "),
                   jh_span(hal_status_to_string(status)));
  } else if (esp_ok(e) && esp_decode_text(e, jh_string_span(&raw), &log) &&
             esp_write_text(e, logfile, jh_string_span(&log)) && code != 0) {
    char message[64];
    (void)snprintf(message, sizeof message,
                   "ESP-IDF flash failed with exit code %d", code);
    (void)ESP_FAIL(e, jh_span(message));
  }
done:
  if (temporary != NULL)
    (void)jb_fs_remove(temporary, true);
  jb_string_destroy(&port);
  jb_string_destroy(&log);
  jb_string_destroy(&raw);
  jh_list_destroy(&args);
  jh_list_destroy(&environment);
  jb_json_tree_destroy(settings);
  jb_json_tree_destroy(manifest);
  jb_file_release(&config);
  jb_file_release(&bytes);
  return esp_ok(e);
}
