/* Real CLI paths with failed filesystem/configuration calls, and the ESP-IDF
 * artifact manifest checks of jh compile after a backend build that left a
 * prepared artifact directory. The separately compiled command objects
 * redirect only these calls, on Unix and MSVC alike.
 */
/* Keep the serial API declarations ahead of the Windows interface macro. */
#include "jh_serial.h"
#define main tested_main
#define wmain tested_wmain
#include "../src/main.c"
#undef main
#undef wmain
#include "gamepad_snapshot.h"
#include "jh_bootsel.h"
#include "jh_esp_build.h"
#include "jh_ide_vscode.h"
#include "jh_json_digest.h"
#include "jh_monitor.h"
#include "jh_ota_discovery.h"
#include "jh_ota_upload.h"
#include "jh_process_support.h"
#include "jh_project_config.h"
#include "jh_test_uf2.h"
#include "jh_verify.h"
#include <jb/filesystem.h>
#include <jb/thread.h>

static enum {
  no_fault,
  read_fault,
  mkdir_fault,
  stat_fault,
  cache_fault,
  thread_fault
} fault;
static hal_status_t stat_error;
static bool stat_follow, stat_link;
static unsigned hits, failures;
/* The CMake cache that cache_fault removes before the first directory a
 * command creates. */
static const char *race_cache;
/* With esp_stub the ESP-IDF build succeeds without running and leaves the
 * artifact directory to the test. */
static bool esp_stub;
static unsigned esp_builds;
static char esp_manifest_sha256[65];
static unsigned esp_flashes, uf2_uploads;
static int uf2_exit;
static bool guid_required;
static bool neutral_image, no_drives, bypass, duplicate_esp;
static bool unsupported_host;
static bool no_scratch, selected_drive, stale_drive, other_drive;
static unsigned alias_checks, releases;
static enum { stable, disappear, swap_at_build, swap_at_release } usb_change;
static bool port_lost, swapped;
static const char volume_guid[] =
    "\\\\?\\Volume{12345678-0000-0000-0000-000000000001}\\";
static const char *esp_output;

hal_status_t jh_test_process_scratch(jb_temp_dir_t **out,
                                     jh_failure_t *failure) {
  return no_scratch
             ? jh_fail_text(failure, HAL_EIO, 1, "no temporary directory")
             : jh_process_scratch(out, failure);
}

/* The real CLI and serial selection run with two deterministic COM records.
 * The tests can check the public JSON decisions on hosts without boards. */
static hal_status_t visit_serial_ports(jb_serial_port_fn visit, void *context) {
  const jb_serial_port_info_t board = {.device = "COM8",
                                       .manufacturer = "Fixture",
                                       .has_vid = true,
                                       .vid = esp_stub ? 0x303a : 0x2e8a,
                                       .has_pid = true,
                                       .pid = esp_stub ? 0x1001 : 10,
                                       .serial_number = "fixture-A"};
  const jb_serial_port_info_t other = {.device = "COM9",
                                       .manufacturer = "Fixture",
                                       .has_vid = true,
                                       .vid = 0x2e8a,
                                       .has_pid = true,
                                       .pid = 10,
                                       .serial_number = "fixture-B"};
  hal_status_t status = visit(context, &board);
  if (status == HAL_OK && duplicate_esp) {
    jb_serial_port_info_t second = board;
    second.device = "COM11";
    status = visit(context, &second);
  }
  return status == HAL_OK ? visit(context, &other) : status;
}

hal_status_t jh_test_bootsel_scan(const jh_bootsel_control_t *control,
                                  jb_vector_t *records) {
  (void)control;
  if (stale_drive)
    return jh_bootsel_add(records, volume_guid, "E:\\", volume_guid, "RP2350",
                          "FAT");
  if (selected_drive || other_drive)
    return jh_bootsel_add(records, NULL, "/fixture/RPI-RP2", NULL, "RPI-RP2",
                          "vfat");
  return no_drives ? HAL_OK : HAL_EUNSUPPORTED;
}

hal_status_t jh_test_bootsel_upload(const jh_bootsel_host_t *host,
                                    const jh_bootsel_options_t *request,
                                    jb_string_t *destination, size_t *bytes,
                                    jh_failure_t *failure) {
  (void)host;
  (void)destination;
  (void)bytes;
  jb_file_data_t image = {0};
  const char *content = neutral_image ? "neutral" : "project";
  const bool route =
      stale_drive ? !request->port && !request->expected &&
                        (request->selected_id
                             ? !strcmp(request->selected_id, volume_guid)
                             : !guid_required)
      : selected_drive
          ? !request->port && !request->expected && request->selected_id &&
                !strcmp(request->selected_id, "/fixture/RPI-RP2")
      : bypass ? request->port && !strcmp(request->port, "COM9") &&
                     !request->expected && request->timeout_ms
               : (!other_drive ||
                  (request->selected_id &&
                   !strcmp(request->selected_id, "/fixture/OTHER"))) &&
                     request->port &&
                     (!strcmp(request->port, "COM8") ||
                      !strcmp(request->port, "rp-alias")) &&
                     request->timeout_ms && request->expected;
  const bool valid = route &&
                     jb_file_read(request->file, 512, &image) == HAL_OK &&
                     image.length == 512 &&
                     !memcmp(image.data + 32, content, strlen(content) + 1);
  jb_file_release(&image);
  if (!valid)
    return jh_fail_text(failure, HAL_ECONFIG, 4,
                        "wrong RP image, port or identity");
  ++uf2_uploads;
  if (uf2_exit)
    return jh_fail_text(failure, HAL_EIO, uf2_exit,
                        "simulated transfer failure");
  return HAL_OK;
}

static const jh_serial_source_t serial_source = {.platform = JH_SERIAL_WINDOWS,
                                                 .visit = visit_serial_ports};

hal_status_t jh_test_serial_list(const jh_serial_source_t *source,
                                 jb_vector_t *records) {
  if (unsupported_host)
    return HAL_EUNSUPPORTED;
  return jh_serial_list(source ? source : &serial_source, records);
}

hal_status_t
jh_test_serial_check(const jh_serial_source_t *source, const char *port,
                     const jh_serial_expectation_t *expected, bool available,
                     jb_string_t *resolved, jb_vector_t *records, size_t *index,
                     jh_serial_match_t *match, jh_serial_decision_t *decision) {
  const bool alias = !strcmp(port, "stable-alias");
  const bool rp_alias = !strcmp(port, "rp-alias");
  const hal_status_t status = jh_serial_check(source ? source : &serial_source,
                                              port_lost           ? "COM10"
                                              : swapped           ? "COM9"
                                              : alias || rp_alias ? "COM8"
                                                                  : port,
                                              expected, available, resolved,
                                              records, index, match, decision);
  if (alias && status == HAL_OK && *decision == JH_PORT_ACCEPTED) {
    ++alias_checks;
    return jb_string_assign(resolved,
                            alias_checks == 1   ? "COM8"
                            : alias_checks == 2 ? "COM11"
                                                : "COM12",
                            alias_checks == 1 ? 4 : 5);
  }
  return status;
}

hal_status_t jh_test_esp_run(const jh_esp_options_t *request,
                             jh_esp_result_t *result, jh_failure_t *failure) {
  if (!esp_stub)
    return jh_esp_run(request, result, failure);
  if (request->action == JH_ESP_ACTION_FLASH) {
    if (!request->require_available || (!!request->identity == bypass) ||
        !request->build_lock_held ||
        strcmp(request->port, bypass         ? "COM9"
                              : alias_checks ? "stable-alias"
                                             : "COM8") ||
        !request->output || !esp_output ||
        strcmp(request->output, esp_output) || !request->manifest_sha256 ||
        strcmp(request->manifest_sha256, esp_manifest_sha256))
      return jh_fail_arguments(failure);
    ++esp_flashes;
    return HAL_OK;
  }
  port_lost = usb_change == disappear;
  swapped = usb_change == swap_at_build;
  ++esp_builds;
  memcpy(result->manifest_sha256, esp_manifest_sha256,
         sizeof esp_manifest_sha256);
  return request->action == JH_ESP_ACTION_BUILD ? HAL_OK
                                                : jh_fail_arguments(failure);
}

hal_status_t jh_test_fs_status(const char *path, bool follow,
                               jb_fs_info_t *info) {
  if (fault == stat_fault && jh_span_equal(jh_span_path_stem(jh_span(path)),
                                           jh_span("fault-dependency"))) {
    if (follow == stat_follow) {
      ++hits;
      return stat_error;
    }
    /* Model a link on both hosts without requiring Windows symlink rights. */
    if (stat_link && !follow) {
      const hal_status_t status = jb_fs_status(path, false, info);
      if (status == HAL_OK)
        info->kind = JB_FS_LINK;
      return status;
    }
  }
  return jb_fs_status(path, follow, info);
}

hal_status_t jh_test_thread_start(jb_thread_t *thread, jb_thread_fn entry,
                                  void *context) {
  if (fault == thread_fault) {
    ++hits;
    return HAL_EAGAIN;
  }
  return jb_thread_start(thread, entry, context);
}

hal_status_t jh_test_fs_mkdir(const char *path, bool parents) {
  if (fault == thread_fault)
    return HAL_OK; /* keeps the checkout free of a log directory */
  if (fault == mkdir_fault) {
    ++hits;
    return HAL_ENOMEM;
  }
  if (fault == cache_fault) {
    fault = no_fault;
    ++hits;
    (void)jb_fs_remove(race_cache, false);
  }
  return jb_fs_mkdir(path, parents);
}

hal_status_t jh_test_config_read(const char *header, const jb_vector_t *defines,
                                 const char *preinclude,
                                 const jh_config_limits_t *limits,
                                 jh_project_config_t *config,
                                 jh_failure_t *failure) {
  if (fault == read_fault) {
    ++hits;
    return jh_fail_coded(failure, HAL_ENOMEM, 4, "JH-CFG-SCOPE",
                         jh_span(header),
                         JH_PARTS(jh_span("cannot read header")));
  }
  return jh_project_config_read(header, defines, preinclude, limits, config,
                                failure);
}

static void expect(bool ok, const char *what) {
  if (!ok) {
    fprintf(stderr, "CLI failure: %s\n", what);
    ++failures;
  }
}

static bool follow_identity;
static unsigned monitor_calls;

hal_status_t jh_test_port_exists(const jh_serial_source_t *source,
                                 const char *port, bool *exists) {
  (void)source;
  if (esp_stub) {
    expect(!strcmp(port, "COM8"), "ESP monitor inherits the upload port");
    *exists = true;
    return HAL_OK;
  }
  expect(follow_identity && !strcmp(port, "COM10"),
         "only a stale implicit preference needs a monitor availability probe");
  *exists = false;
  return HAL_OK;
}

hal_status_t jh_test_find_port(const jh_serial_source_t *source,
                               const jh_monitor_selection_t *selection,
                               jb_string_t *port, jb_string_t *reason) {
  (void)source;
  (void)port;
  (void)reason;
  ++monitor_calls;
  if (esp_stub) {
    const jh_serial_expectation_t *id = selection->expected;
    expect(selection->mode == JH_MONITOR_ESP && selection->follow_identity &&
               !strcmp(selection->preferred, "COM8") && id && id->has_vid &&
               id->vid == 0x303a && id->has_pid && id->pid == 0x1001,
           "ESP monitor follows the registry identity on the upload port");
    return HAL_EIO;
  }
  expect(selection->mode == JH_MONITOR_PICO &&
             selection->follow_identity == follow_identity &&
             !strcmp(selection->preferred, follow_identity ? "COM8" : "COM9"),
         "follow verified CDC only when no explicit monitor port was given");
  if (follow_identity)
    expect(selection->expected &&
               !strcmp(jb_string_data(&selection->expected->serial_number),
                       "fixture-A") &&
               !strcmp(jb_string_data(&selection->expected->manufacturer),
                       "Fixture"),
           "the monitor keeps the full project identity");
  return HAL_EIO; /* Stop before any device can be opened. */
}

static unsigned queries, sends;
static const char *expected_digest;
static jb_string_t sent_file;
static uint16_t listen_port;
static bool discovered;

hal_status_t jh_test_ota_discover(const jh_ota_discovery_options_t *query,
                                  jb_vector_t *devices,
                                  const char **operation) {
  (void)operation;
  ++queries;
  expect(discovered && query->host && !strcmp(query->host, "192.0.2.255") &&
             query->port == 8266 && query->listen_port == listen_port,
         "discovery uses the configured broadcast and callback port");
  const jh_ota_discovered_device_t device = {.address = "192.0.2.33",
                                             .names = "esp-kitchen\0esp32s3",
                                             .target_offset =
                                                 sizeof("esp-kitchen"),
                                             .port = 8266,
                                             .slot_size = 4096};
  return jb_vector_append(devices, &device, 1);
}

hal_status_t jh_test_ota_upload(const jh_ota_upload_options_t *upload,
                                jh_ota_upload_result_t *result,
                                const char **operation) {
  (void)result;
  (void)operation;
  ++sends;
  jb_file_data_t image = {0};
  expect(upload->file && upload->sha256 && expected_digest &&
             !strcmp(upload->sha256, expected_digest) &&
             !strcmp(upload->target, "esp32s3") &&
             jb_string_assign(&sent_file, upload->file, strlen(upload->file)) ==
                 HAL_OK &&
             jb_file_read(upload->file, 128, &image) == HAL_OK &&
             image.length == 12 &&
             !memcmp(image.data, "application\n", image.length),
         "send the private copy and its verified application digest");
  jb_file_release(&image);
  expect(upload->host &&
             !strcmp(upload->host, discovered ? "192.0.2.33" : "192.0.2.32") &&
             upload->port == 8266 && upload->listen_port == listen_port &&
             upload->slot_size == (discovered ? 4096u : 0u) &&
             upload->password &&
             !strcmp(upload->password, discovered ? "fixture-secret" : ""),
         "preserve device, port, slot size and password across discovery");
  return listen_port == 0 ? HAL_ECANCELED : HAL_OK;
}

/* dispatch() of one command line in a zeroed ctx, which the caller inspects
 * and then releases with cli_destroy. */
static int cli_dispatch(jh_cli_t *ctx, size_t argc, const char *const *argv) {
  jh_failure_init(&ctx->failure);
  jh_json_location_init(&ctx->location);
  arguments_init(&ctx->args);
  (void)jh_list_init(&ctx->strings);
  (void)jb_vector_init(&ctx->workspace, 1, jb_heap_allocator());
  (void)jb_string_init(&ctx->result, jb_heap_allocator());
  return dispatch(ctx, argc, argv);
}

static void cli_destroy(jh_cli_t *ctx) {
  jb_string_destroy(&ctx->result);
  jb_vector_destroy(&ctx->workspace);
  jh_list_destroy(&ctx->strings);
  arguments_destroy(&ctx->args);
  jh_json_location_destroy(&ctx->location);
  jh_failure_destroy(&ctx->failure);
}

#ifdef _WIN32
#include "check_windows_firewall.h"
#endif

static void expect_read_diagnostic(size_t argc, const char *const *argv) {
  jh_cli_t ctx = {0};
  cli_dispatch(&ctx, argc, argv);
  expect(ctx.failure.status == HAL_ENOMEM && ctx.failure.exit_code == 4 &&
             strcmp(jb_string_data(&ctx.failure.code), "JH-CFG-SCOPE") == 0 &&
             strstr(jb_string_data(&ctx.failure.source),
                    "hal_project_config.h") != NULL &&
             strstr(jb_string_data(&ctx.failure.message),
                    "cannot read header") != NULL,
         "fatal lint read preserves message, code and source");
  cli_destroy(&ctx);
}

static void check_serial_commands(void) {
  const char identity[] = "{\"usbSerialNumber\":\"fixture-A\"}";
  const struct {
    const char *port, *decision;
    bool with_identity;
    int exit_code;
  } cases[] = {{"com8", "accepted", true, 0},
               {"COM8", "accepted", false, 0},
               {"COM9", "unverified", true, 1},
               {"COM7", "unknown", true, 1},
               {"COM7", "unavailable", false, 1}};
  for (size_t i = 0; i < COUNTOF(cases); ++i) {
    const char *args[] = {"jh",
                          "serial",
                          "check",
                          "--json",
                          "--require-available",
                          "--port",
                          cases[i].port,
                          "--identity-json",
                          identity};
    jh_cli_t ctx = {.json = true};
    const int rc = cli_dispatch(
        &ctx, COUNTOF(args) - (cases[i].with_identity ? 0 : 2), args);
    jb_json_tree_t *tree = NULL;
    jb_json_tree_view_t root = {0};
    jb_json_span_t decision = {0};
    expect(rc == cases[i].exit_code && ctx.failure.status == HAL_OK &&
               jh_json_loads_text(jh_string_span(&ctx.result), &tree) ==
                   HAL_OK &&
               jb_json_tree_root(tree, &root) == HAL_OK &&
               jh_json_string(jh_json_field(root, "decision"), &decision) &&
               jh_span_equal(decision, jh_span(cases[i].decision)),
           cases[i].decision);
    jb_json_tree_destroy(tree);
    cli_destroy(&ctx);
  }
  const char *args[] = {"jh",         "serial",          "list",
                        "--verified", "--identity-json", identity,
                        "--json"};
  jh_cli_t ctx = {.json = true};
  jb_json_tree_t *tree = NULL;
  jb_json_tree_view_t root = {0};
  expect(cli_dispatch(&ctx, COUNTOF(args), args) == 0 &&
             ctx.failure.status == HAL_OK &&
             jh_json_loads_text(jh_string_span(&ctx.result), &tree) == HAL_OK &&
             jb_json_tree_root(tree, &root) == HAL_OK,
         "serial list --verified");
  const jb_json_tree_view_t ports = jh_json_field(root, "ports");
  jb_json_span_t port = {0};
  expect(jh_json_count(ports) == 1 &&
             jh_json_string(jh_json_field(jh_json_item(ports, 0), "port"),
                            &port) &&
             jh_span_equal(port, jh_span("COM8")),
         "only the verified port reaches the CLI result");
  jb_json_tree_destroy(tree);
  cli_destroy(&ctx);
}

static bool write_text(const char *path, const char *text) {
  FILE *file = fopen(path, "wb");
  if (file == NULL)
    return false;
  const bool written = fputs(text, file) >= 0;
  return fclose(file) == 0 && written;
}

/* A released monitor may be followed by a different USB device on the same
 * port. Use a real marker so a refusal must also clean it up. */
hal_status_t jh_test_monitor_release_upload(
    const jh_monitor_host_t *host, const char *project, const char *port,
    jb_string_t *marker, jb_string_t *report, bool *released) {
  (void)host;
  (void)report;
  ++releases;
  expect(!strcmp(port, alias_checks ? "COM11"
                       : bypass     ? "COM9"
                                    : "COM8"),
         "release the current native port, not the alias");
  if (usb_change == swap_at_release)
    swapped = true;
  char pid[16];
  (void)snprintf(pid, sizeof pid, "%lu", (unsigned long)jh_process_id());
  *released = jh_monitor_upload_marker(project, marker) == HAL_OK &&
              write_text(jb_string_data(marker), pid);
  return *released ? HAL_OK : HAL_EIO;
}

/* Simulate a competing editor changing the local target while the build
 * waits. The real replan then fails before either backend can run. */
static const char *change_on_lock;
static const char *replacement;

hal_status_t jh_test_lock_directory_mode(const char *directory, bool shared,
                                         jb_cancel_fn canceled, void *context,
                                         bool *waited, FILE *progress,
                                         jh_process_directory_lock_t **out) {
  const hal_status_t status = jh_process_lock_directory_mode(
      directory, shared, canceled, context, waited, progress, out);
  if (status == HAL_OK && shared && waited && change_on_lock) {
    *waited = write_text(change_on_lock,
                         replacement ? replacement
                                     : "{\"target\":\"removed-target\"}");
    change_on_lock = NULL;
  }
  return status;
}

static void check_upload_replan(const char *root, const char *project,
                                const char *vscode, const char *python,
                                const char *action, int expected) {
  jb_string_t local = {0};
  if (jb_string_init(&local, jb_heap_allocator()) == HAL_OK &&
      jh_path_join(vscode, "jaszczurhal.local.json", &local) == HAL_OK) {
    const char *const args[] = {"jh",     "ide",      action,
                                "--root", root,       "--project",
                                project,  "--python", python};
    jh_cli_t ctx = {0};
    change_on_lock = jb_string_data(&local);
    (void)cli_dispatch(&ctx, COUNTOF(args) - (python ? 0 : 2), args);
    if (ctx.failure.exit_code != expected)
      fprintf(stderr, "%s replan: expected exit %d, got %d: %s\n", action,
              expected, ctx.failure.exit_code,
              jb_string_data(&ctx.failure.message));
    expect(!change_on_lock && ctx.failure.status == HAL_ECONFIG &&
               ctx.failure.exit_code == expected &&
               strstr(jb_string_data(&ctx.failure.message), "removed-target"),
           "IDE upload maps a configuration error after waiting for the lock");
    change_on_lock = NULL;
    (void)jb_fs_remove(jb_string_data(&local), false);
    cli_destroy(&ctx);
  } else
    expect(false, "prepare the upload replan fixture");
  jb_string_destroy(&local);
}

static void check_editor_serial(const char *root, const char *project) {
  jb_string_t vscode = {0}, manifest = {0}, state = {0};
  jb_json_tree_t *tree = NULL;
  jb_json_tree_view_t view = {0};
  const bool ready =
      jb_string_init(&vscode, jb_heap_allocator()) == HAL_OK &&
      jb_string_init(&manifest, jb_heap_allocator()) == HAL_OK &&
      jb_string_init(&state, jb_heap_allocator()) == HAL_OK &&
      jh_path_join(project, ".vscode", &vscode) == HAL_OK &&
      jb_fs_mkdir(jb_string_data(&vscode), true) == HAL_OK &&
      jh_path_join(jb_string_data(&vscode), "jaszczurhal.project.json",
                   &manifest) == HAL_OK &&
      jh_path_join(jb_string_data(&vscode), "jaszczurhal.local.json", &state) ==
          HAL_OK;
  expect(ready, "prepare serial workflow project");
  if (!ready)
    goto done;
  const bool written =
      write_text(
          jb_string_data(&manifest),
          "{\"target\":\"rp2040\",\"board\":\"pico\","
          "\"identity\":{\"enabled\":true,\"usbManufacturer\":\"Fixture\"}}") &&
      write_text(jb_string_data(&state), "{\"variantHint\":\"retained\"}");
  expect(written, "write identity and local state fixtures");
  if (!written)
    goto done;
  const char *const list[] = {"jh", "ide",       "list-ports", "--root",
                              root, "--project", project,      "--json"};
  jh_cli_t inventory = {.json = true};
  const int listed = cli_dispatch(&inventory, COUNTOF(list), list);
  expect(listed == 0 &&
             jh_json_loads_text(jh_string_span(&inventory.result), &tree) ==
                 HAL_OK &&
             jb_json_tree_root(tree, &view) == HAL_OK &&
             jh_json_count(jh_json_field(view, "serial")) == 2 &&
             jh_json_count(jh_json_field(view, "bootselRecords")) == 0,
         "IDE inventory preserves serial records when BOOTSEL is unavailable");
  jb_json_tree_destroy(tree);
  tree = NULL;
  cli_destroy(&inventory);

  no_drives = true;
  const char *const upload[] = {"jh", "ide",       "upload", "--root",
                                root, "--project", project};
  jh_cli_t refused = {0};
  (void)cli_dispatch(&refused, COUNTOF(upload), upload);
  expect(refused.failure.exit_code == 4 &&
             strstr(jb_string_data(&refused.failure.message), "--port"),
         "upload refuses ambiguous USB identity");
  cli_destroy(&refused);
  no_drives = false;

  const char *const monitor[] = {"jh", "ide",       "monitor", "--root",
                                 root, "--project", project};
  jh_cli_t ambiguous = {0};
  (void)cli_dispatch(&ambiguous, COUNTOF(monitor), monitor);
  expect(ambiguous.failure.exit_code == 4 &&
             ambiguous.failure.status == HAL_EBUSY,
         "IDE monitor rejects two verified devices before opening a port");
  cli_destroy(&ambiguous);

  unsupported_host = true;
  jh_cli_t unsupported = {0};
  (void)cli_dispatch(&unsupported, COUNTOF(list), list);
  expect(unsupported.failure.exit_code == 8,
         "unsupported host operations use the IDE unsupported exit code");
  cli_destroy(&unsupported);
  unsupported_host = false;

  const char *const watch[] = {
      "jh",          "vscode", "monitor", "--root", root,
      "--project",   project,  "--baud",  "115200", "--lock-policy",
      "replace-own", "--port", "COM9"};
  expect(write_text(
             jb_string_data(&manifest),
             "{\"target\":\"rp2040\",\"board\":\"pico\","
             "\"identity\":{\"enabled\":true,\"usbManufacturer\":\"Fixture\","
             "\"usbSerialNumber\":\"fixture-A\"}}") &&
             write_text(jb_string_data(&state), "{\"uploadPort\":\"COM10\"}"),
         "monitor with an obsolete COM preference");
  for (size_t i = 0; i < 3; ++i) {
    if (i == 2)
      expect(write_text(jb_string_data(&state),
                        "{\"uploadPort\":\"COM8\\u0000old\"}"),
             "a malformed preference is never passed to the monitor");
    jh_cli_t failed = {0};
    follow_identity = i != 1;
    (void)cli_dispatch(&failed, COUNTOF(watch) - (follow_identity ? 2 : 0),
                       watch);
    expect(monitor_calls == i + 1 && failed.failure.exit_code == 7,
           "failure of the selected monitor is reported as a monitor error");
    cli_destroy(&failed);
  }
  expect(write_text(jb_string_data(&manifest),
                    "{\"target\":\"rp2040\",\"board\":\"pico\","
                    "\"identity\":{\"enabled\":false}}"),
         "monitor with no USB identity");
  jh_cli_t invalid = {0};
  (void)cli_dispatch(&invalid, COUNTOF(monitor), monitor);
  expect(invalid.failure.exit_code == 7 && monitor_calls == 3,
         "without a USB identity a malformed saved monitor port fails closed");
  cli_destroy(&invalid);
  jh_cli_t cut = {0};
  (void)cli_dispatch(&cut, COUNTOF(upload), upload);
  expect(cut.failure.exit_code == 4 &&
             strstr(jb_string_data(&cut.failure.message),
                    "invalid serial upload port"),
         "never truncate the saved port to a valid COM name for upload");
  cli_destroy(&cut);
  expect(write_text(jb_string_data(&state), "{\"variantHint\":\"retained\"}"),
         "clear the invalid port preference");

  const char *const change[] = {"jh",    "ide",    "change-port", "--project",
                                project, "--port", "com8"};
  jh_cli_t changed = {0};
  expect(cli_dispatch(&changed, COUNTOF(change), change) == 0 &&
             changed.failure.status == HAL_OK,
         "change-port persists the normalized serial port");
  cli_destroy(&changed);
  jb_file_data_t data = {0};
  const bool saved =
      jb_file_read(jb_string_data(&state), 8192, &data) == HAL_OK &&
      jh_json_loads_text((jb_json_span_t){(const char *)data.data, data.length},
                         &tree) == HAL_OK &&
      jb_json_tree_root(tree, &view) == HAL_OK;
  expect(saved, "read the updated local state");
  if (saved) {
    jb_json_span_t port = {0}, hint = {0};
    expect(jh_json_string(jh_json_field(view, "uploadPort"), &port) &&
               jh_span_equal(port, jh_span("COM8")) &&
               jh_json_string(jh_json_field(view, "variantHint"), &hint) &&
               jh_span_equal(hint, jh_span("retained")),
           "changing ports preserves unrelated local settings");
  }
  jb_file_release(&data);
done:
  jb_json_tree_destroy(tree);
  jb_string_destroy(&state);
  jb_string_destroy(&manifest);
  jb_string_destroy(&vscode);
}

/* ---- ESP-IDF artifact manifest of jh compile ---- */

#ifdef _WIN32
#define ESP_ABSOLUTE "C:/bootloader.bin"
#else
#define ESP_ABSOLUTE "/bootloader.bin"
#endif
#define ESP_ARTIFACTS                                                          \
  ", \"artifacts\": {\"applicationBinary\": \"application.bin\", "             \
  "\"compileCommands\": \"idf_compile_commands.json\"}"
#define ESP_IMAGES                                                             \
  ", \"flashImages\": [{\"offset\": \"0x0\", \"path\": \"bootloader.bin\"}, "  \
  "{\"offset\": \"0x10000\", \"path\": \"application.bin\"}]"

/* One manifest the stubbed build leaves: its schemaVersion and the artifacts
 * and flashImages members, whether --compile-db is given, and the expected
 * message of the failed build (exit code 5), or NULL when it succeeds. */
typedef struct {
  const char *schema, *artifacts, *images;
  bool compile_db;
  const char *failure;
} esp_case_t;

static const esp_case_t esp_cases[] = {
    {"1", ", \"artifacts\": {\"outside\": \"../outside.bin\"}", ESP_IMAGES,
     false, "ESP-IDF artifact escapes the build directory: ../outside.bin"},
    {"1", ", \"artifacts\": {\"elf\": \"" ESP_ABSOLUTE "\"}", ESP_IMAGES, false,
     "ESP-IDF artifact path must be relative: " ESP_ABSOLUTE},
    {"1", ", \"artifacts\": {\"elf\": \"application.elf\"}", ESP_IMAGES, false,
     "ESP-IDF artifact is missing: "},
    {"2", ESP_ARTIFACTS, ESP_IMAGES, false,
     "ESP-IDF artifact manifest has an unsupported schema"},
    {"1", "", ESP_IMAGES, false,
     "ESP-IDF artifact manifest is missing artifacts"},
    {"1", ESP_ARTIFACTS, ", \"flashImages\": []", false,
     "ESP-IDF artifact manifest is missing flash images"},
    {"1", ESP_ARTIFACTS,
     ", \"flashImages\": [{\"offset\": \"0x0\", \"path\": \"../outside.bin\"}]",
     false, "ESP-IDF artifact escapes the build directory: ../outside.bin"},
    {"1", ESP_ARTIFACTS,
     ", \"flashImages\": [{\"offset\": \" \", \"path\": \"bootloader.bin\"}]",
     false, "ESP-IDF artifact manifest has an invalid flash offset"},
    {"1", ESP_ARTIFACTS,
     ", \"flashImages\": [{\"offset\": \"0x0\", \"path\": \"bootloader.bin\"}, "
     "{\"offset\": \"0x10000\", \"path\": \"./bootloader.bin\"}]",
     false, "ESP-IDF artifact manifest has duplicate flash images"},
    {"1", ESP_ARTIFACTS,
     ", \"flashImages\": [{\"offset\": \"0x0\", \"path\": \"bootloader.bin\"}, "
     "{\"offset\": \"0x0\", \"path\": \"application.bin\"}]",
     false, "ESP-IDF artifact manifest has duplicate flash images"},
#ifdef _WIN32
    /* One file under two spellings, as Path compares on Windows. */
    {"1", ESP_ARTIFACTS,
     ", \"flashImages\": [{\"offset\": \"0x0\", \"path\": \"bootloader.bin\"}, "
     "{\"offset\": \"0x10000\", \"path\": \"BOOTLOADER.BIN\"}]",
     false, "ESP-IDF artifact manifest has duplicate flash images"},
#endif
    {"1", ", \"artifacts\": {\"applicationBinary\": \"application.bin\"}",
     ESP_IMAGES, true, "ESP-IDF artifact manifest omitted compileCommands"},
    {"1", ", \"artifacts\": {\"applicationBinary\": \"application.bin\"}",
     ESP_IMAGES, false, NULL},
    {"1", ESP_ARTIFACTS, ESP_IMAGES, true, NULL},
};

/* path/name in out, which must be initialized. */
static bool join_path(const char *path, const char *name, jb_string_t *out) {
  return jh_path_join(path, name, out) == HAL_OK;
}

static void check_esp_refresh(const char *root, const char *project,
                              const char *vscode, const char *database) {
  const char *const args[] = {"jh",     "vscode", "refresh-intellisense",
                              "--root", root,     "--project",
                              project};
  jh_cli_t ctx = {0};
  jb_string_t path = {0};
  jb_json_tree_t *tree = NULL;
  jb_json_tree_view_t properties = {0};
  bool exists = false;
  (void)cli_dispatch(&ctx, COUNTOF(args), args);
  const bool ready =
      ctx.failure.status == HAL_OK &&
      jb_string_init(&path, jb_heap_allocator()) == HAL_OK &&
      join_path(vscode, "c_cpp_properties.json", &path) &&
      jh_json_read_settings(&ctx.location, jb_string_data(&path), 8192, &tree,
                            &exists, &ctx.failure) == HAL_OK &&
      exists && jb_json_tree_root(tree, &properties) == HAL_OK;
  expect(ready, "read the refreshed ESP-IDF IntelliSense configuration");
  if (ready) {
    const jb_json_tree_view_t config =
        jh_json_item(jh_json_field(properties, "configurations"), 0);
    jb_json_span_t compile_commands = {0};
    expect(
        jh_json_string(jh_json_field(config, "compileCommands"),
                       &compile_commands) &&
            jh_span_equal(
                compile_commands,
                jh_span(jh_cli_path(&ctx, database, ctx.base, true))) &&
            !jh_json_field(config, "intelliSenseMode").tree,
        "ESP-IDF IntelliSense uses the published database without an Arm mode");
  }
  jb_json_tree_destroy(tree);
  jb_string_destroy(&path);
  cli_destroy(&ctx);
}

static void check_upload(const char *root, const char *project,
                         const char *self, const char *action, const char *port,
                         int expected) {
  const char *args[16] = {"jh", "vscode",    action, "--root",
                          root, "--project", project};
  size_t argc = 7;
  if (bypass)
    args[argc++] = "--allow-unverified-port";
  if (guid_required) {
    args[argc++] = "--target";
    args[argc++] = "rp2350-arm";
    args[argc++] = "--bootsel-volume";
    args[argc++] = volume_guid;
  }
  if (port) {
    args[argc++] = "--port";
    args[argc++] = port;
  }
  if (self) {
    args[argc++] = "--python";
    args[argc++] = self;
  }
  jh_cli_t ctx = {0};
  const int rc = cli_dispatch(&ctx, argc, args);
  int actual = ctx.failure.status == HAL_OK ? rc : ctx.failure.exit_code;
  if (actual != expected)
    fprintf(stderr, "%s on %s: expected %d, got %d: %s\n", action,
            port ? port : "automatic", expected, actual,
            jb_string_data(&ctx.failure.message));
  expect(actual == expected, "IDE upload result");
  jb_string_t marker = {0};
  jb_fs_info_t info = {0};
  expect(jb_string_init(&marker, jb_heap_allocator()) == HAL_OK &&
             jh_monitor_upload_marker(project, &marker) == HAL_OK &&
             jb_fs_status(jb_string_data(&marker), false, &info) == HAL_ENOENT,
         "monitor can reconnect after every upload result");
  jb_string_destroy(&marker);
  cli_destroy(&ctx);
}

static void check_esp_ota(const char *root, const char *project,
                          const char *vscode, const char *base,
                          const char *sha) {
  const struct {
    const char *config;
    uint16_t listen;
    int status;
  } cases[] = {
      {"\"host\":\"192.0.2.32\",\"allowEmptyPassword\":true", 8266, 0},
      {"\"host\":\"192.0.2.32\",\"listenPort\":0,\"allowEmptyPassword\":true",
       0, 130},
      {"\"broadcast\":\"192.0.2.255\",\"listenPort\":9100,"
       "\"passwordEnv\":\"JH_TEST_OTA_SECRET\"",
       9100, 0}};
  jb_string_t manifest = {0};
  expected_digest = sha;
  bool ok = jb_string_init(&sent_file, jb_heap_allocator()) == HAL_OK &&
            jb_string_init(&manifest, jb_heap_allocator()) == HAL_OK &&
            join_path(vscode, "jaszczurhal.project.json", &manifest);
  for (size_t i = 0; ok && i < COUNTOF(cases); ++i) {
    char config[1024];
    const int size = snprintf(config, sizeof config, "{\"ota\":{%s},%s",
                              cases[i].config, base + 1);
    ok = size > 0 && (size_t)size < sizeof config &&
         write_text(jb_string_data(&manifest), config);
    if (!ok)
      break;
    listen_port = cases[i].listen;
    discovered = listen_port == 9100;
    jb_string_clear(&sent_file);
    check_upload(root, project, NULL, "upload-ota", NULL, cases[i].status);
    jb_fs_info_t info;
    expect(
        sends == i + 1 && queries == (discovered ? 1u : 0u) &&
            sent_file.length &&
            jb_fs_status(jb_string_data(&sent_file), false, &info) ==
                HAL_ENOENT,
        "OTA sends the verified copy once and cleans it even on cancellation");
  }
  expect(ok && write_text(jb_string_data(&manifest), base),
         "restore ESP OTA project");
  jb_string_destroy(&manifest);
  jb_string_destroy(&sent_file);
  expected_digest = NULL;
}

static void check_esp_editor(const char *root, const char *project,
                             const char *vscode) {
  const char *args[] = {"jh", "vscode",    "build", "--root",
                        root, "--project", project};
  const unsigned before = esp_builds;
  jh_cli_t build = {0};
  (void)cli_dispatch(&build, COUNTOF(args), args);
  expect(build.failure.status == HAL_OK && esp_builds == before + 1,
         "editor build runs the native ESP backend once");
  cli_destroy(&build);

  jb_string_t local = {0};
  if (jb_string_init(&local, jb_heap_allocator()) == HAL_OK &&
      join_path(vscode, "jaszczurhal.local.json", &local) &&
      write_text(jb_string_data(&local), "{\"uploadPort\":\"COM8\"}")) {
    jh_cli_t watch = {0};
    args[2] = "monitor";
    (void)cli_dispatch(&watch, COUNTOF(args), args);
    expect(watch.failure.exit_code == 7 && monitor_calls == 1,
           "ESP monitor reaches port selection before the simulated error");
    cli_destroy(&watch);
    monitor_calls = 0;
    (void)jb_fs_remove(jb_string_data(&local), false);
  } else
    expect(false, "ESP editor local upload port fixture");
  jb_string_destroy(&local);
}

/* Older generated manifests point at a removed file in this checkout.
 * Only that exact path uses native flash. Keep project extensions intact. */
static void check_esp_runners(const char *root, const char *project,
                              const char *self, const char *path,
                              const char *original) {
  const unsigned before = esp_flashes;
  const char *const runners[] = {"custom-flash.py", "scripts/build_esp_idf.py"};
  for (size_t i = 0; i < COUNTOF(runners); ++i) {
    char config[4096];
    const int size = snprintf(
        config, sizeof config, "{\"espIdf\":{\"runner\":\"%s%s%s\"},%s",
        i ? root : "", i ? "/" : "", runners[i], original + 1);
    if (size <= 0 || (size_t)size >= sizeof config ||
        !write_text(path, config)) {
      expect(false, "prepare the ESP flash runner");
      break;
    }
    check_upload(root, project, self, "upload", "COM8", 0);
    expect(esp_flashes == before + i,
           i ? "historical HAL runner path uses native flash"
             : "project flash runner replaces native ESP flash");
  }
  expect(write_text(path, original), "restore ESP fixture");
}

static void check_esp_manifests(const char *root, const char *build_root,
                                const char *self) {
  jb_string_t project = {0}, vscode = {0}, build = {0}, artifacts = {0};
  jb_string_t manifest = {0}, database = {0}, file = {0};
  jb_string_t *const owned[] = {&project,  &vscode,   &build, &artifacts,
                                &manifest, &database, &file};
  bool ready = true;
  for (size_t i = 0; i < COUNTOF(owned); ++i)
    ready = jb_string_init(owned[i], jb_heap_allocator()) == HAL_OK && ready;
  ready = ready && join_path(build_root, "cli-failures esp", &project) &&
          join_path(jb_string_data(&project), ".vscode", &vscode) &&
          join_path(jb_string_data(&project), ".build", &build) &&
          join_path(jb_string_data(&build), "firmware", &artifacts) &&
          join_path(jb_string_data(&artifacts), "jh_esp_idf_artifacts.json",
                    &manifest) &&
          join_path(jb_string_data(&artifacts), "compile_commands.json",
                    &database) &&
          jb_fs_mkdir(jb_string_data(&vscode), true) == HAL_OK &&
          jb_fs_mkdir(jb_string_data(&artifacts), true) == HAL_OK;
  const struct {
    const jb_string_t *parent;
    const char *name, *text;
  } files[] = {
      {&vscode, "jaszczurhal.project.json",
       "{\"project\": \"ESP fixture\", \"module\": \"app\", "
       "\"target\": \"esp32s3\", \"board\": \"waveshare-esp32-s3-zero\", "
       "\"toolchain\": \"esp-idf\", "
       "\"identity\":{\"enabled\":true,\"usbSerialNumber\":\"fixture-A\"},"
       "\"buildDir\": \"${project}/.build/firmware\"}\n"},
      {&project, "app.c", "void app_main(void) {}\n"},
      {&project, "hal_project_config.h", "\n"},
      {&artifacts, "bootloader.bin", "bootloader\n"},
      {&artifacts, "application.bin", "application\n"},
      {&artifacts, "idf_compile_commands.json",
       "[{\"directory\": \"build\", \"file\": \"app.c\", "
       "\"command\": \"cc -c app.c\"}]\n"},
      {&build, "outside.bin", "outside\n"},
  };
  for (size_t i = 0; i < COUNTOF(files) && ready; ++i)
    ready = join_path(jb_string_data(files[i].parent), files[i].name, &file) &&
            write_text(jb_string_data(&file), files[i].text);
  expect(ready, "ESP-IDF project fixture");
  esp_stub = true;
  esp_builds = 0;
  for (size_t i = 0; i < COUNTOF(esp_cases) && ready; ++i) {
    const esp_case_t *item = &esp_cases[i];
    static char text[1024];
    const int length = snprintf(
        text, sizeof text,
        "{\"schemaVersion\": %s, \"target\": \"esp32s3\", "
        "\"board\": \"waveshare-esp32-s3-zero\", \"assembly\": null%s%s}\n",
        item->schema, item->artifacts, item->images);
    (void)jb_fs_remove(jb_string_data(&database), false);
    if (length <= 0 || (size_t)length >= sizeof text ||
        !write_text(jb_string_data(&manifest), text)) {
      expect(false, "ESP-IDF artifact manifest fixture");
      break;
    }
    jh_sha256_data_hex(text, (size_t)length, esp_manifest_sha256);
    const char *argv[] = {"jh",          "compile",   "--root",
                          root,          "--project", jb_string_data(&project),
                          "--compile-db"};
    jh_cli_t ctx = {0};
    cli_dispatch(&ctx, COUNTOF(argv) - (item->compile_db ? 0 : 1), argv);
    const bool failed = item->failure != NULL;
    const bool reported =
        failed ? ctx.failure.status != HAL_OK && ctx.failure.exit_code == 5 &&
                     strstr(jb_string_data(&ctx.failure.message),
                            item->failure) != NULL
               : ctx.failure.status == HAL_OK;
    if (!reported)
      fprintf(stderr, "ESP-IDF manifest case %zu: %s (exit %d)\n", i,
              jb_string_size(&ctx.failure.message) != 0
                  ? jb_string_data(&ctx.failure.message)
                  : "accepted",
              ctx.failure.exit_code);
    expect(reported, failed ? item->failure : "a valid manifest");
    cli_destroy(&ctx);
    /* Only a valid manifest with --compile-db publishes the database. */
    jb_file_data_t published = {0};
    const hal_status_t read =
        jb_file_read(jb_string_data(&database), 1u << 20, &published);
    expect(failed || !item->compile_db
               ? read == HAL_ENOENT
               : read == HAL_OK &&
                     jb_string_assign(&file, (const char *)published.data,
                                      published.length) == HAL_OK &&
                     strstr(jb_string_data(&file), "\"file\": \"app.c\"") !=
                         NULL,
           "compile database of the manifest");
    jb_file_release(&published);
  }
  expect(esp_builds == COUNTOF(esp_cases),
         "each manifest check follows one ESP-IDF build");
  if (ready) {
    check_esp_editor(root, jb_string_data(&project), jb_string_data(&vscode));
    check_esp_refresh(root, jb_string_data(&project), jb_string_data(&vscode),
                      jb_string_data(&database));
    check_upload_replan(root, jb_string_data(&project), jb_string_data(&vscode),
                        NULL, "upload-ota", 5);
    check_upload(root, jb_string_data(&project), NULL, "clear-identity", "COM8",
                 8);
    esp_output = jb_string_data(&artifacts);
    unsigned builds_before = esp_builds, releases_before = releases;
    check_upload(root, jb_string_data(&project), NULL, "upload", "COM9", 4);
    check_upload(root, jb_string_data(&project), NULL, "upload", "COM10", 4);
    duplicate_esp = true;
    check_upload(root, jb_string_data(&project), NULL, "upload", NULL, 4);
    duplicate_esp = false;
    expect(esp_builds == builds_before && releases == releases_before,
           "wrong, stale and ambiguous ESP ports stop before build or release");
    check_upload(root, jb_string_data(&project), NULL, "upload", NULL, 0);
    usb_change = disappear;
    check_upload(root, jb_string_data(&project), NULL, "upload", "COM8", 4);
    expect(port_lost, "ESP port disappeared after a successful build");
    port_lost = false;
    usb_change = swap_at_build;
    check_upload(root, jb_string_data(&project), NULL, "upload", "COM8", 4);
    expect(swapped && releases == releases_before + 1,
           "an ESP swap during build stops before monitor release");
    swapped = false;
    usb_change = swap_at_release;
    check_upload(root, jb_string_data(&project), NULL, "upload", "COM8", 4);
    expect(swapped && releases == releases_before + 2,
           "an ESP swap during release stops flash");
    swapped = false;
    usb_change = stable;
    expect(esp_flashes == 1,
           "flash only the verified ESP port with the build digest");
    check_upload(root, jb_string_data(&project), NULL, "upload", "stable-alias",
                 0);
    expect(esp_flashes == 2 && alias_checks == 3,
           "ESP rechecks the verified alias after build and monitor release");
    alias_checks = 0;
    bypass = true;
    check_upload(root, jb_string_data(&project), NULL, "upload", "COM9", 0);
    check_upload(root, jb_string_data(&project), NULL, "upload", "COM10", 4);
    expect(esp_flashes == 3,
           "explicit override still requires an available port");
    bypass = false;
    if (join_path(jb_string_data(&vscode), files[0].name, &file))
      check_esp_runners(root, jb_string_data(&project), self,
                        jb_string_data(&file), files[0].text);
    else
      expect(false, "locate the ESP fixture");
    esp_output = NULL;
  }
  /* The application and its expected hash travel together, even after a
   * second build replaces the manifest. Reject bad bytes before publication. */
  static const char sha[] =
      "4a41da3db4bab17a6e180b405858397ed01d93b3b89ebdf91fdf9eb458a5b9fc";
  const char *args[] = {"jh",         "compile",
                        "--root",     root,
                        "--project",  jb_string_data(&project),
                        "--ota-copy", jb_string_data(&build),
                        "--json"};
  const struct {
    const char *feature, *image, *digest;
    int size;
    bool valid;
  } ota[] = {
      {"HAL_ENABLE_OTA", "application.bin", sha, 12, true},
      {"HAL_ENABLE_OTA", "application.bin", sha, 11, false},
      {"HAL_ENABLE_OTA", "application.bin",
       "0000000000000000000000000000000000000000000000000000000000000000", 12,
       false},
      {"HAL_ENABLE_OTA", "bootloader.bin", sha, 12, false},
      {"HAL_ENABLE_FREERTOS", "application.bin", sha, 12, false},
  };
  ready = ready && join_path(jb_string_data(&build), "application.bin", &file);
  for (size_t i = 0; i < COUNTOF(ota) && ready; ++i) {
    char text[768];
    (void)snprintf(
        text, sizeof text,
        "{\"schemaVersion\":1,\"target\":\"esp32s3\","
        "\"board\":\"waveshare-esp32-s3-zero\",\"assembly\":null" ESP_ARTIFACTS
        ",\"integration\":{\"resolvedFeatures\":[\"%s\"]},"
        "\"flashImages\":[{\"offset\":\"0x10000\",\"path\":\"%s\","
        "\"sha256\":\"%s\",\"size\":%d}]}",
        ota[i].feature, ota[i].image, ota[i].digest, ota[i].size);
    (void)jb_fs_remove(jb_string_data(&file), false);
    expect(write_text(jb_string_data(&manifest), text),
           "write ESP OTA manifest");
    jh_sha256_data_hex(text, strlen(text), esp_manifest_sha256);
    jh_cli_t ctx = {.json = true};
    cli_dispatch(&ctx, COUNTOF(args), args);
    jb_file_data_t copy = {0};
    const hal_status_t copied = jb_file_read(jb_string_data(&file), 32, &copy);
    if (ota[i].valid)
      expect(ctx.failure.status == HAL_OK && copied == HAL_OK &&
                 copy.length == 12 &&
                 memcmp(copy.data, "application\n", 12) == 0 &&
                 strstr(jb_string_data(&ctx.result), sha) != NULL &&
                 strstr(jb_string_data(&ctx.result), esp_manifest_sha256) !=
                     NULL,
             "copy the application and return its verified SHA-256");
    else
      expect(ctx.failure.exit_code == 5 && copied == HAL_ENOENT,
             "refuse an unverified ESP OTA application before publication");
    jb_file_release(&copy);
    cli_destroy(&ctx);
    if (ota[i].valid)
      check_esp_ota(root, jb_string_data(&project), jb_string_data(&vscode),
                    files[0].text, sha);
  }
  /* Another backend invocation can replace the manifest after the first
   * returns. The expected digest belongs to the build that just finished. */
  memset(esp_manifest_sha256, '0', 64);
  jh_cli_t replaced = {.json = true};
  cli_dispatch(&replaced, COUNTOF(args), args);
  expect(replaced.failure.exit_code == 5 &&
             strstr(jb_string_data(&replaced.failure.message),
                    "differs from the completed build") != NULL,
         "refuse the manifest from a different ESP build");
  cli_destroy(&replaced);
  esp_stub = false;
  for (size_t i = 0; i < COUNTOF(owned); ++i)
    jb_string_destroy(owned[i]);
}

/* ---- A project clean between the plan and the locks of jh compile ---- */

/* jh compile --configure-only plans the reset of a stale CMake cache, which
 * is gone before the first directory the build creates under its project
 * lock, as after a project clean that ended before that lock. The reset
 * still removes CMakeFiles and the configure runs. self, given as CMake and
 * Python, configures at once (main). */
static void check_cache_race(const char *root, const char *build_root,
                             const char *self) {
  jb_string_t project = {0}, vscode = {0}, file = {0}, program = {0};
  jb_string_t text = {0}, tree = {0}, cache = {0}, files = {0};
  jb_string_t *const owned[] = {&project, &vscode, &file,  &program,
                                &text,    &tree,   &cache, &files};
  bool ready = true;
  for (size_t i = 0; i < COUNTOF(owned); ++i)
    ready = jb_string_init(owned[i], jb_heap_allocator()) == HAL_OK && ready;
  ready = ready && join_path(build_root, "cli-failures cache", &project) &&
          join_path(jb_string_data(&project), ".vscode", &vscode) &&
          jb_fs_mkdir(jb_string_data(&vscode), true) == HAL_OK &&
          join_path(jb_string_data(&project), "hal_project_config.h", &file) &&
          write_text(jb_string_data(&file), "\n") &&
          jb_string_assign(&program, self, strlen(self)) == HAL_OK;
  /* A JSON string without escapes; Windows also accepts / in the path. */
  for (char *c = ready ? jb_string_mutable_data(&program) : NULL; c && *c; ++c)
    if (*c == '\\')
      *c = '/';
  ready =
      ready &&
      jh_join(&text,
              JH_PARTS(jh_span("{\"project\": \"Cache fixture\", \"module\": "
                               "\"app\", \"toolchain\": \"cmake\", "
                               "\"target\": \"rp2040\", \"board\": \"pico\", "
                               "\"upload\":{\"strategy\":\"serial\"},"
                               "\"identity\":{\"enabled\":true,"
                               "\"usbSerialNumber\":\"fixture-A\"},"
                               "\"buildDir\": \"${project}/.build\", "
                               "\"cmakeBuildDir\": \"${buildDir}/cmake\", "
                               "\"cmake\": {\"executable\": \""),
                       jh_string_span(&program),
                       jh_span("\", \"generator\": \"Ninja\", "
                               "\"targets\":{\"upload\":\"custom_upload\"},"
                               "\"sourceDir\": \"${project}\"}}\n"))) ==
          HAL_OK &&
      join_path(jb_string_data(&vscode), "jaszczurhal.project.json", &file) &&
      write_text(jb_string_data(&file), jb_string_data(&text));
  const char *args[] = {"jh",       "compile",   "--root",
                        root,       "--project", jb_string_data(&project),
                        "--python", self,        "--json",
                        "--dry-run"};
  jh_cli_t planned = {.json = true};
  jb_json_tree_t *result = NULL;
  jb_json_tree_view_t view = {0};
  jb_json_span_t span = {0};
  ready =
      ready && cli_dispatch(&planned, COUNTOF(args), args) == 0 &&
      planned.failure.status == HAL_OK &&
      jh_json_loads_text(jh_string_span(&planned.result), &result) == HAL_OK &&
      jb_json_tree_root(result, &view) == HAL_OK &&
      jh_json_string(
          jh_json_field(jh_json_field(view, "plan"), "cmakeBuildDir"), &span) &&
      jb_string_assign(&tree, span.data, span.length) == HAL_OK &&
      join_path(jb_string_data(&tree), "CMakeCache.txt", &cache) &&
      join_path(jb_string_data(&tree), "CMakeFiles", &files) &&
      jb_fs_mkdir(jb_string_data(&files), true) == HAL_OK &&
      write_text(jb_string_data(&cache),
                 "CMAKE_HOME_DIRECTORY:INTERNAL=/elsewhere\n"
                 "CMAKE_GENERATOR:INTERNAL=Ninja\n");
  jb_json_tree_destroy(result);
  result = NULL;
  cli_destroy(&planned);
  expect(ready, "stale CMake cache fixture");
  if (ready) {
    args[COUNTOF(args) - 1] = "--configure-only";
    race_cache = jb_string_data(&cache);
    fault = cache_fault;
    hits = 0;
    jh_cli_t ctx = {.json = true};
    cli_dispatch(&ctx, COUNTOF(args), args);
    fault = no_fault;
    jb_fs_info_t info;
    expect(hits == 1 && ctx.failure.status == HAL_OK &&
               jh_json_loads_text(jh_string_span(&ctx.result), &result) ==
                   HAL_OK &&
               jb_json_tree_root(result, &view) == HAL_OK &&
               jh_json_field(jh_json_field(view, "plan"), "resetCache").tree !=
                   NULL &&
               jb_fs_status(jb_string_data(&files), false, &info) == HAL_ENOENT,
           "a planned cache reset after a project clean");
    if (ctx.failure.status != HAL_OK)
      fprintf(stderr, "cache reset after a clean: %s\n",
              jb_string_data(&ctx.failure.message));
    jb_json_tree_destroy(result);
    cli_destroy(&ctx);
    check_upload_replan(root, jb_string_data(&project), jb_string_data(&vscode),
                        self, "upload-uf2", 3);
    check_upload_replan(root, jb_string_data(&project), jb_string_data(&vscode),
                        self, "upload-ota", 3);
    const char *path = jb_string_data(&project);
    check_upload(root, path, self, "upload", "COM9", 4);
    check_upload(root, path, self, "upload", "rp-alias", 0);
    if (join_path(jb_string_data(&vscode), "jaszczurhal.local.json", &file)) {
      no_drives = true;
      expect(write_text(jb_string_data(&file), "{\"uploadPort\":\"COM10\"}"),
             "select a disconnected port");
      check_upload(root, path, self, "upload", "COM10", 4);
      check_upload(root, path, self, "upload", NULL, 0);
      expect(uf2_uploads == 2,
             "only an implicit stale port can fall back to verified CDC");
      const unsigned before = releases;
      stale_drive = true;
      check_upload(root, path, self, "upload", NULL, 0);
      guid_required = true;
      expect(
          write_text(jb_string_data(&file), "{\"bootselVolume\":\"F:\\\\\"}"),
          "prefer an explicit Windows volume GUID over a stale saved drive");
      check_upload(root, path, self, "upload", "COM9", 0);
      guid_required = false;
      expect(
          uf2_uploads == 4 && releases == before,
          "stale CDC and a selected Windows BOOTSEL GUID skip serial release");
      stale_drive = false;
      (void)jb_fs_remove(jb_string_data(&file), false);
      no_drives = false;
    }
    check_upload(root, path, self, "clear-identity", "COM8", 8);
    char *strategy = strstr(jb_string_mutable_data(&text), "\"serial\"");
    if (!strategy || !join_path(jb_string_data(&vscode),
                                "jaszczurhal.project.json", &file)) {
      expect(false, "serial upload strategy in fixture");
      goto cleanup;
    }
    memcpy(strategy, "\"uf2\"   ", 8);
    expect(write_text(jb_string_data(&file), jb_string_data(&text)),
           "select UF2 before clearing identity");
    neutral_image = true;
    no_scratch = true;
    check_upload(root, path, self, "clear-identity", "COM8", 6);
    no_scratch = false;
    check_upload(root, path, self, "clear-identity", "COM8", 0);
    expect(uf2_uploads == 5,
           "RP and neutral firmware use their own verified UF2 copy");
    if (join_path(jb_string_data(&vscode), "jaszczurhal.local.json", &file)) {
      selected_drive = true;
      expect(write_text(jb_string_data(&file),
                        "{\"bootselVolume\":\"/fixture/RPI-RP2\"}"),
             "select a specific BOOTSEL volume");
      check_upload(root, path, self, "clear-identity", "COM9", 0);
      expect(uf2_uploads == 6,
             "an explicit BOOTSEL drive takes precedence over CDC");
      selected_drive = false;
      neutral_image = false;
      other_drive = true;
      const unsigned before = releases;
      expect(write_text(jb_string_data(&file),
                        "{\"bootselVolume\":\"/fixture/OTHER\"}"),
             "select a missing BOOTSEL volume with another board mounted");
      check_upload(root, path, self, "upload", NULL, 0);
      expect(uf2_uploads == 7 && releases == before + 1,
             "an unrelated BOOTSEL drive does not hide verified CDC");
      other_drive = false;
      neutral_image = true;
      (void)jb_fs_remove(jb_string_data(&file), false);
    }
    char *serial = strstr(jb_string_mutable_data(&text), "fixture-A");
    const bool can_change =
        serial &&
        join_path(jb_string_data(&vscode), "jaszczurhal.project.json", &file);
    expect(can_change, "prepare a different USB identity");
    if (can_change) {
      serial[8] = 'B';
      replacement = jb_string_data(&text);
      change_on_lock = jb_string_data(&file);
      check_upload(root, path, self, "clear-identity", "COM8", 4);
      expect(!change_on_lock && uf2_uploads == 7,
             "a changed project identity stops a neutral upload");
      change_on_lock = replacement = NULL;
      serial[8] = 'A';
      memcpy(strategy, "\"custom\"", 8);
      expect(write_text(jb_string_data(&file), jb_string_data(&text)),
             "switch to a project-defined serial flasher");
      const unsigned before = releases;
      check_upload(root, path, self, "upload", "rp-alias", 0);
      expect(
          uf2_uploads == 7 && releases == before + 1 &&
              join_path(jb_string_data(&tree), "custom_upload.ran", &file) &&
              jb_fs_status(jb_string_data(&file), false, &info) == HAL_OK,
          "a custom target gets the released port and runs in the configured "
          "tree");
      neutral_image = false;
      memcpy(strategy, "\"serial\"", 8);
      expect(join_path(jb_string_data(&vscode), "jaszczurhal.project.json",
                       &file) &&
                 write_text(jb_string_data(&file), jb_string_data(&text)),
             "restore the RP serial reset before testing transfer failures");
      const struct {
        int transfer, expected;
      } exits[] = {{0, 0}, {3, 6}, {4, 4}, {6, 6}, {8, 8}, {130, 130}};
      for (size_t i = 0; i < COUNTOF(exits); ++i) {
        uf2_exit = exits[i].transfer;
        bypass = uf2_exit == 6;
        stale_drive = guid_required = !bypass;
        check_upload(root, path, self, bypass ? "upload" : "upload-uf2",
                     bypass ? "COM9" : NULL, exits[i].expected);
      }
      stale_drive = guid_required = false;
      uf2_exit = 0;
      bypass = false;
      expect(uf2_uploads == 7 + COUNTOF(exits),
             "every simulated result came from a transfer of the expected RP "
             "image");
    }
  }
cleanup:
  (void)jb_fs_remove(jb_string_data(&project), true);
  for (size_t i = 0; i < COUNTOF(owned); ++i)
    jb_string_destroy(owned[i]);
}

static hal_status_t count_file(void *user, const char *path,
                               jb_json_span_t relative, const char *name) {
  (void)path;
  (void)relative;
  (void)name;
  ++*(unsigned *)user;
  return HAL_OK;
}

/* Simulate relative_hal() returning an absolute path, as it does when the
 * project and the HAL are on different Windows volumes. */
static void check_cross_volume(const char *root, const char *work) {
  jh_cli_t ctx = {0};
  jh_failure_init(&ctx.failure);
  const jh_esp_options_t host_options = {.base = root};
#ifdef _WIN32
#define ABSOLUTE_HAL "Q:/HAL root#1"
#define SCHEMA_BASE "file:///Q:/HAL%20root%231"
#else
#define ABSOLUTE_HAL "/HAL root#1"
#define SCHEMA_BASE "file:///HAL%20root%231"
#endif
  jh_hardware_registry_t registry = {0};
  jh_hardware_registry_init(&registry);
  jh_vscode_t ide = {.env = {.options = &host_options,
                             .failure = &ctx.failure,
                             .repo_root = root},
                     .registry = &registry,
                     .hal_relative = ABSOLUTE_HAL,
                     .generated_build = JH_VSCODE_FOLDER "/.build"};
  jh_esp_t *e = &ide.env;
  jh_project_config_init(&ide.declarations);
  jb_json_tree_t *manifest = NULL, *settings = NULL;
  if (jh_cli_ok(&ctx, jh_list_init(&ctx.strings)) &&
      esp_list_init(e, &e->strings) &&
      jh_hardware_registry_load(&registry, root, JH_ESP_MAX_BYTES,
                                &ctx.failure) == HAL_OK) {
    ide.project = esp_join(e, work, "other volume project");
    ctx.args.present[opt_force] = true;
    jh_ide_create(&ctx, &ide);
    jb_json_tree_view_t project = {0}, view = {0};
    const char *dir = esp_join(e, ide.project, ".vscode");
    manifest = esp_load_json(e, esp_join(e, dir, "jaszczurhal.project.json"),
                             true, &project);
    settings = esp_load_json(e, esp_join(e, dir, "settings.json"), true, &view);
    const jb_json_tree_view_t cache =
        jh_json_field(view, "cmake.configureSettings");
    expect(manifest && settings &&
               !strcmp(jh_ide_field(e, project, "$schema"), SCHEMA_BASE
                       "/vscode/schema/jh_vscode_project.schema.json") &&
               !strcmp(jh_ide_field(e, jh_json_field(project, "cmake"),
                                    "sourceDir"),
                       "${jhRoot}/cmake/jh_firmware_project") &&
               !strcmp(jh_ide_field(e, view, "cmake.sourceDirectory"),
                       ABSOLUTE_HAL "/cmake/jh_firmware_project") &&
               !strcmp(jh_ide_field(e, cache, "JH_ROOT"), ABSOLUTE_HAL) &&
               !strcmp(jh_ide_field(e, cache, "PICO_SDK_PATH"),
                       ABSOLUTE_HAL "/third_party/pico-sdk"),
           "cross-volume project uses a file URI and absolute CMake paths");
    (void)jb_fs_remove(ide.project, true);
  }
  expect(esp_ok(e), "cross-volume project generation");
  jb_json_tree_destroy(settings);
  jb_json_tree_destroy(manifest);
  jh_project_config_destroy(&ide.declarations);
  jh_hardware_registry_destroy(&registry);
  jh_list_destroy(&e->strings);
  jh_list_destroy(&ctx.strings);
  jh_failure_destroy(&ctx.failure);
#undef ABSOLUTE_HAL
#undef SCHEMA_BASE
}

/* The Bluetooth gamepad probe before its stability interval, which reports
 * every ten connected minutes. */
static gamepad_state_t gamepad;
static uint32_t gamepad_now;
/* A directory that appears once the port is open. */
static const char *gamepad_blocker;

static hal_status_t gamepad_read(void *context, void *data, size_t size,
                                 uint32_t timeout_ms, size_t *count) {
  static char line[2560];
  static size_t at;
  (void)context;
  *count = 0;
  if (timeout_ms == 0)
    return HAL_EAGAIN;
  if (line[at] == '\0') {
    at = 0;
    gamepad_now += 1000;
    gamepad.connected_ms += 10 * 60 * 1000;
    ++gamepad.reports;
    if (!gamepad_snapshot(line, sizeof line - 1, &gamepad))
      return HAL_EIO;
    memcpy(line + strlen(line), "\n", 2);
  }
  *count = strlen(line + at) < size ? strlen(line + at) : size;
  memcpy(data, line + at, *count);
  at += *count;
  return HAL_OK;
}

static hal_status_t gamepad_write(void *context, const void *data, size_t size,
                                  uint32_t timeout_ms, size_t *count) {
  (void)context;
  (void)data;
  (void)size;
  (void)timeout_ms;
  *count = 0;
  return HAL_EIO;
}

static hal_status_t gamepad_lines(void *context, bool dtr, bool rts) {
  (void)context;
  (void)dtr;
  (void)rts;
  return HAL_OK;
}

static uint32_t gamepad_clock(void *context) {
  (void)context;
  return gamepad_now;
}

static void gamepad_sleep(void *context, uint32_t ms) {
  (void)context;
  gamepad_now += ms;
}

hal_status_t jh_test_verify_open(jh_verify_session_t *session,
                                 const char *device, uint32_t baud, bool raise,
                                 uint32_t wait_ms) {
  static const jh_verify_io_t io = {.read = gamepad_read,
                                    .write = gamepad_write,
                                    .set_lines = gamepad_lines,
                                    .clock_ms = gamepad_clock,
                                    .sleep_ms = gamepad_sleep};
  if (strstr(device, "COM7") == NULL || baud != 115200 || !raise ||
      wait_ms != 0)
    return HAL_EINVAL;
  if (gamepad_blocker != NULL && jb_fs_mkdir(gamepad_blocker, true) != HAL_OK)
    return HAL_EIO;
  gamepad = (gamepad_state_t){.linked = gamepad.linked,
                              .seen = 0x0FFF,
                              .connections = 7,
                              .disconnections = 6,
                              .releases = 1,
                              .authorized = 1};
  jh_verify_attach(session, &io);
  return HAL_OK;
}

/* Run fixture verify bluetooth_gamepad --resume-stability with a pad that is
 * connected or not; the exit code is the one of jh. */
static int verify_gamepad(jh_cli_t *ctx, const char *root, const char *output,
                          bool connected) {
  const char *args[] = {"jh",
                        "fixture",
                        "verify",
                        "bluetooth_gamepad",
                        "--root",
                        root,
                        "--port",
                        "COM7",
                        "--output",
                        output,
                        "--resume-stability"};
  gamepad.linked = connected;
  const int code = cli_dispatch(ctx, COUNTOF(args), args);
  return ctx->failure.status != HAL_OK ? ctx->failure.exit_code : code;
}

static void expect_file(const char *path, const char *part, const char *what) {
  jb_file_data_t file = {0};
  const bool found =
      jb_file_read(path, 1024 * 1024, &file) == HAL_OK &&
      jh_verify_search((jb_json_span_t){(const char *)file.data, file.length},
                       part, NULL);
  expect(found, what);
  if (!found)
    fprintf(stderr, "%s holds:\n%.*s\n", path, (int)file.length,
            file.data != NULL ? (const char *)file.data : "");
  jb_file_release(&file);
}

static bool redirect_stdout(const char *path) {
#ifdef _WIN32
  FILE *file = NULL;
  return freopen_s(&file, path, "wb", stdout) == 0;
#else
  return freopen(path, "wb", stdout) != NULL;
#endif
}

/* The report of a run goes to --output only when it passes, and a file that
 * cannot be written any more is an error. Runs last: stdout becomes a file,
 * closed before it is read because Windows opens it for the writer alone. */
static void check_gamepad_report(const char *root, const char *directory) {
  jb_string_t output = {0}, text = {0};
  if (jb_fs_mkdir(directory, true) != HAL_OK ||
      jb_string_init(&output, jb_heap_allocator()) != HAL_OK ||
      jb_string_init(&text, jb_heap_allocator()) != HAL_OK ||
      !join_path(directory, "report.json", &output) ||
      !join_path(directory, "report.txt", &text) ||
      !write_text(jb_string_data(&output), "earlier")) {
    expect(false, "gamepad report fixture");
    goto done;
  }
  const char *path = jb_string_data(&output);
  jh_cli_t ctx = {.json = true};
  expect(verify_gamepad(&ctx, root, path, false) == 1, "a pad that is away");
  expect_file(path, "earlier", "a failed run keeps the earlier report");
  cli_destroy(&ctx);
  ctx = (jh_cli_t){.json = true};
  expect(verify_gamepad(&ctx, root, path, true) == 0 &&
             strstr(jb_string_data(&ctx.result),
                    "\"timings\":{\"preStabilityConnectedMs\":600000,"
                    "\"resumeScenarioMs\":4000,\"stabilityMs\":1800000}},"
                    "\"firmware\":{") != NULL,
         "the JSON result of a gamepad run");
  cli_destroy(&ctx);
  expect_file(path,
              "{\n  \"capture\": \"zero2_android_dinput.json\",\n"
              "  \"counters\": {\n    \"acceptedIncomingConnections\": 6,\n",
              "the sorted report of a gamepad run");
  expect_file(
      path,
      "    \"linkKeys\": {\n      \"allocationFailures\": 0,\n"
      "      \"capacity\": 1,\n      \"current\": 1,\n"
      "      \"highWater\": 1\n    }\n  },\n  \"result\": \"pass\",\n"
      "  \"scenario\": {\n    \"hostVerifierResumed\": true,\n"
      "    \"powerCycleReconnect\": true,\n    \"reconnectCycles\": 5,\n"
      "    \"releaseActiveInputOnDisconnect\": true,\n"
      "    \"stabilityRequiredMs\": 1800000,\n    \"timings\": {\n"
      "      \"preStabilityConnectedMs\": 600000,\n"
      "      \"resumeScenarioMs\": 4000,\n"
      "      \"stabilityMs\": 1800000\n    }\n  },\n"
      "  \"schemaVersion\": 1\n}\n",
      "the nested objects of a saved gamepad report");
  ctx = (jh_cli_t){.json = true};
  gamepad_blocker = path;
  expect(jb_fs_remove(path, false) == HAL_OK &&
             verify_gamepad(&ctx, root, path, true) == 3 &&
             strstr(failure_message(&ctx.failure), "cannot write") != NULL,
         "a gamepad report that cannot be written after the run");
  cli_destroy(&ctx);
  gamepad_blocker = NULL;
  ctx = (jh_cli_t){0};
  expect(jb_fs_remove(path, false) == HAL_OK &&
             redirect_stdout(jb_string_data(&text)) &&
             verify_gamepad(&ctx, root, path, true) == 0 && fclose(stdout) == 0,
         "a gamepad run with text output");
  expect_file(jb_string_data(&text),
              "bluetooth_gamepad: pass\n  schemaVersion: 1\n"
              "  capture: zero2_android_dinput.json\n  scenario:\n"
              "    hostVerifierResumed: true\n    powerCycleReconnect: true\n"
              "    releaseActiveInputOnDisconnect: true\n"
              "    reconnectCycles: 5\n    stabilityRequiredMs: 1800000\n"
              "    timings:\n      preStabilityConnectedMs: 600000\n"
              "      resumeScenarioMs: 4000\n      stabilityMs: 1800000\n"
              "  firmware:\n    btstack: 1.6.2\n",
              "the nested values of a gamepad run as text");
  expect_file(jb_string_data(&text),
              "  resources:\n    hciConnections:\n      current: 1\n"
              "      highWater: 1\n      capacity: 1\n"
              "      allocationFailures: 0\n    l2capServices:\n"
              "      current: 2\n",
              "objects of one group as text");
  cli_destroy(&ctx);
done:
  jb_string_destroy(&text);
  jb_string_destroy(&output);
}

static void check_example_workers(const char *root) {
  const char *build[] = {
      "jh",       "example", "build",     "--root",          root,
      "--target", "rp2040",  "--example", "01_core_runtime", "--example",
      "13_adc",   "--jobs",  "2"};
  jh_cli_t ctx = {.json = true};
  fault = thread_fault;
  hits = 0;
  (void)cli_dispatch(&ctx, COUNTOF(build), build);
  expect(hits == 1 && ctx.failure.status == HAL_EAGAIN &&
             ctx.failure.exit_code == 1 &&
             strcmp(jb_string_data(&ctx.failure.message),
                    "cannot start example workers") == 0,
         "report why no second example worker started");
  fault = no_fault;
  cli_destroy(&ctx);
}

int main(int argc, char **argv) {
  if (argc > 1 && strstr(argv[1], "custom-flash.py"))
    return argc >= 7 && !strcmp(argv[2], "flash") &&
                   !strcmp(argv[3], "--project") &&
                   !strcmp(argv[argc - 2], "--port") &&
                   !strcmp(argv[argc - 1], "COM8")
               ? 0
               : 1;
  /* The CMake of check_cache_race: its configure succeeds at once. */
  if (argc > 1 && strcmp(argv[1], "-S") == 0)
    return 0;
  if (argc == 5 && !strcmp(argv[1], "--build") &&
      !strcmp(argv[3], "--target") && !strcmp(argv[4], "custom_upload")) {
    jb_string_t file = {0};
    const bool ok = jb_string_init(&file, jb_heap_allocator()) == HAL_OK &&
                    join_path(argv[2], "custom_upload.ran", &file) &&
                    write_text(jb_string_data(&file), "ok");
    jb_string_destroy(&file);
    return ok ? 0 : 1;
  }
  if (argc == 5 && !strcmp(argv[1], "--build") &&
      !strcmp(argv[4], "firmware")) {
    const char *const names[] = {"firmware.elf", "firmware.hex", "firmware.bin",
                                 "firmware.map"};
    const char *label =
        strstr(argv[2], "neutral_identity") ? "neutral" : "project";
    const uint32_t family =
        strstr(argv[2], "rp2350-arm") ? 0xe48bff59 : 0xe48bff56;
    jb_string_t file = {0};
    bool ok = jb_string_init(&file, jb_heap_allocator()) == HAL_OK;
    for (size_t i = 0; ok && i < COUNTOF(names); ++i)
      ok = join_path(argv[2], names[i], &file) &&
           write_text(jb_string_data(&file), label);
    ok = ok && join_path(argv[2], "firmware.uf2", &file) &&
         write_test_uf2(jb_string_data(&file), family, label);
    jb_string_destroy(&file);
    return ok ? 0 : 1;
  }
  if (argc != 3)
    return 64;
  jb_string_t directory = {0}, header = {0}, output = {0}, dependency = {0};
  jb_string_init(&directory, jb_heap_allocator());
  jb_string_init(&header, jb_heap_allocator());
  jb_string_init(&output, jb_heap_allocator());
  jb_string_init(&dependency, jb_heap_allocator());
  if (jh_path_join(argv[2], "cli-failures", &directory) != HAL_OK ||
      jb_fs_mkdir(jb_string_data(&directory), true) != HAL_OK ||
      jh_path_join(jb_string_data(&directory), "hal_project_config.h",
                   &header) != HAL_OK ||
      jh_path_join(jb_string_data(&directory), "generated.cmake", &output) !=
          HAL_OK ||
      jh_path_join(jb_string_data(&directory), "fault-dependency.txt",
                   &dependency) != HAL_OK ||
      !write_text(jb_string_data(&header), "#define HAL_ENABLE_UNKNOWN 1\n") ||
      !write_text(jb_string_data(&dependency), "dependency\n")) {
    expect(false, "fixtures");
    goto done;
  }
  const char *lint[] = {"jh",
                        "feature",
                        "lint",
                        "--root",
                        argv[1],
                        "--input-root",
                        jb_string_data(&header),
                        "--report-only",
                        "--json"};
  expect(run(COUNTOF(lint), lint, true) == 0, "report-only control");
  fault = read_fault;
  hits = 0;
  expect(run(COUNTOF(lint), lint, true) == 4 && hits == 1,
         "report-only cannot accept an unread header after ENOMEM");
  expect_read_diagnostic(COUNTOF(lint), lint);
  fault = no_fault;
  expect(write_text(jb_string_data(&header),
                    "#define HAL_RP_CORE1_STACK_SIZE 2048\n"),
         "valid build header");
  const char *build[] = {"jh",
                         "config",
                         "cmake",
                         "--root",
                         argv[1],
                         "--target",
                         "rp2040",
                         "--config-dir",
                         jb_string_data(&directory),
                         "--output",
                         jb_string_data(&output),
                         "--json"};
  (void)jb_fs_remove(jb_string_data(&output), false);
  fault = mkdir_fault;
  hits = 0;
  expect(run(COUNTOF(build), build, true) == 4 && hits == 1,
         "mkdir ENOMEM is exit 4");
  fault = no_fault;
  jb_fs_info_t info;
  expect(jb_fs_status(jb_string_data(&output), false, &info) == HAL_ENOENT,
         "failed mkdir publishes no output");
  const char *hardware[] = {"jh",
                            "config",
                            "cmake",
                            "--root",
                            argv[1],
                            "--target",
                            "rp2040",
                            "--hardware-header",
                            jb_string_data(&dependency),
                            "--output",
                            jb_string_data(&output),
                            "--json"};
  fault = stat_fault;
  stat_follow = true;
  stat_error = HAL_ENOMEM;
  hits = 0;
  expect(run(COUNTOF(hardware), hardware, true) == 4 && hits == 1,
         "hardware header ENOMEM is not a missing file");

  jh_failure_t error;
  jh_failure_init(&error);
  for (unsigned follow = 0; follow < 2; ++follow) {
    const hal_status_t errors[] = {HAL_ENOMEM, HAL_EOVERFLOW, HAL_EIO};
    for (size_t i = 0; i < COUNTOF(errors); ++i) {
      jh_failure_destroy(&error);
      jh_failure_init(&error);
      fault = stat_fault;
      stat_follow = follow != 0;
      stat_link = stat_follow;
      stat_error = errors[i];
      hits = 0;
      unsigned visited = 0;
      const hal_status_t status =
          jh_walk_files(jb_string_data(&directory), jh_span(""), count_file,
                        &visited, &error);
      if (follow && errors[i] == HAL_EIO) {
        expect(status == HAL_OK && hits == 1 && visited == 1 &&
                   error.status == HAL_OK,
               "an unreadable link target is skipped");
      } else {
        expect(
            status == errors[i] && hits == 1 &&
                error.exit_code == (errors[i] == HAL_EIO ? 3 : 4),
            "dependency stat failure cannot publish an incomplete traversal");
        expect(strstr(jb_string_data(&error.message),
                      jb_string_data(&dependency)) != NULL,
               "dependency stat failure identifies the path");
      }
    }
  }
  fault = no_fault;
  unsigned visited = 0;
  expect(jh_walk_files(jb_string_data(&directory), jh_span(""), count_file,
                       &visited, &error) == HAL_OK &&
             visited == 2,
         "complete dependency traversal after the fault");
  jh_failure_destroy(&error);

  jh_cli_t context = {0};
  jh_failure_init(&context.failure);
  expect(!jh_cli_ok(&context, HAL_EINVAL) &&
             strcmp(failure_message(&context.failure), "operation failed") ==
                 0 &&
             report_failure(&context) == 3,
         "an unadorned helper error is not an allocation failure");
  jh_failure_destroy(&context.failure);
  check_esp_manifests(argv[1], argv[2], argv[0]);
  check_cache_race(argv[1], argv[2], argv[0]);
  check_serial_commands();
#ifdef _WIN32
  check_windows_firewall();
#endif
  jb_string_t editor = {0};
  if (jb_string_init(&editor, jb_heap_allocator()) == HAL_OK &&
      jh_path_join(argv[2], "editor serial fixture", &editor) == HAL_OK) {
    check_editor_serial(argv[1], jb_string_data(&editor));
    (void)jb_fs_remove(jb_string_data(&editor), true);
  } else
    expect(false, "allocate editor serial fixture path");
  jb_string_destroy(&editor);
  check_example_workers(argv[1]);
  check_cross_volume(argv[1], argv[2]);
  if (join_path(argv[2], "cli-failures gamepad", &output)) {
    check_gamepad_report(argv[1], jb_string_data(&output));
    (void)jb_fs_remove(jb_string_data(&output), true);
  } else
    expect(false, "allocate gamepad report path");
done:
  jb_string_destroy(&dependency);
  jb_string_destroy(&output);
  jb_string_destroy(&header);
  jb_string_destroy(&directory);
  return failures == 0 ? 0 : 1;
}
