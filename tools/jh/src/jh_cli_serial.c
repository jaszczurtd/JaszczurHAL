#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L /* sigaction */
#endif
#include "jh_cli_serial.h"
#include "jh_ide_state.h"
#include "jh_monitor.h"
#include "jh_process_support.h"
#include "jh_python_repr.h"
#include <jb/serial.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define NOMINMAX
/* Without objbase.h, whose interface macro would rename
 * jh_serial_record_t.interface. The console API stays. */
#define WIN32_LEAN_AND_MEAN
#include <io.h>
#include <windows.h>
#else
#include <signal.h>
#include <stdatomic.h>
#endif

/* The project identity of --identity-json, or an unconfigured one. */
bool jh_cli_serial_expectation(jh_cli_t *ctx,
                               jh_serial_expectation_t *expected) {
  if (!jh_cli_ok(ctx, jh_serial_expectation_init(expected)))
    return false;
  if (!ctx->args.present[opt_identity_json])
    return true;
  jb_string_t error = {0};
  if (!jh_cli_ok(ctx, jb_string_init(&error, jb_heap_allocator())))
    return false;
  const char *text = ctx->args.values[opt_identity_json];
  const hal_status_t status =
      jh_serial_expectation_parse(text, strlen(text), expected, &error);
  if (status != HAL_OK)
    (void)jh_cli_error(
        ctx, status, 2,
        JH_PARTS(jh_span("invalid --identity-json: "), jh_string_span(&error)));
  jb_string_destroy(&error);
  return status == HAL_OK;
}

bool jh_cli_config_boolean(jb_json_tree_view_t value) {
  bool flag = false;
  jb_json_span_t text = {0};
  if (jb_json_tree_get_bool(value, &flag) == HAL_OK)
    return flag;
  if (jh_json_string(value, &text) && jh_python_strip(text, &text)) {
    const size_t length = text.length;
    char upper[sizeof "TRUE"] = {0};
    if (length >= sizeof upper)
      return false;
    for (size_t i = 0; i < length; ++i)
      upper[i] = jh_ascii_to_upper(text.data[i]);
    return strcmp(upper, "TRUE") == 0 || strcmp(upper, "ON") == 0 ||
           strcmp(upper, "1") == 0 || strcmp(upper, "YES") == 0;
  }
  if (jh_json_type(value) == JB_JSON_NUMBER &&
      jb_json_tree_text(value, &text) == HAL_OK) {
    double number = 0;
    return jh_python_float(text, &number) == HAL_OK && number != 0;
  }
  return jh_json_count(value) != 0;
}

bool jh_cli_project_identity(jh_cli_t *ctx, jb_json_tree_view_t config,
                             jh_serial_expectation_t *expected) {
  if (!jh_cli_ok(ctx, jh_serial_expectation_init(expected)))
    return false;
  const jb_json_tree_view_t identity = jh_json_field(config, "identity");
  if (jh_json_type(identity) != JB_JSON_OBJECT)
    return true;
  jb_string_t text = {0}, error = {0};
  const jb_json_tree_format_t format = {16 * 1024 * 1024, 0, false, false};
  size_t written = 0;
  if (jh_cli_ok(ctx, jb_string_init(&text, jb_heap_allocator())) &&
      jh_cli_ok(ctx, jb_string_init(&error, jb_heap_allocator())) &&
      jh_cli_ok(ctx, jb_json_tree_format(identity, &format, jh_string_sink,
                                         &text, &written))) {
    const hal_status_t status = jh_serial_expectation_parse(
        jb_string_data(&text), jb_string_size(&text), expected, &error);
    if (status != HAL_OK)
      (void)jh_cli_error(ctx, status, 3,
                         JH_PARTS(jh_span("invalid project USB identity: "),
                                  jh_string_span(&error)));
  }
  jb_string_destroy(&error);
  jb_string_destroy(&text);
  return ctx->failure.status == HAL_OK;
}

jb_json_span_t jh_cli_config_port(jb_json_tree_view_t config) {
  jb_json_span_t value = {0};
  if (!jh_json_string(jh_json_field(config, "uploadPort"), &value) ||
      !value.length)
    (void)jh_json_string(jh_json_field(jh_json_field(config, "upload"), "port"),
                         &value);
  return value;
}

/* Preserve the explicit ambiguity error before a monitor or uploader opens
 * a device. Subsequent reconnects are handled by the persistent monitor. */
bool jh_cli_verified_port(jh_cli_t *ctx,
                          const jh_serial_expectation_t *expected,
                          jb_string_t *port) {
  jb_vector_t records = {0}, choices = {0};
  if (jh_cli_ok(ctx, jh_serial_records_init(&records)) &&
      jh_cli_require(ctx, jh_serial_list(NULL, &records), 3,
                     "cannot list serial ports") &&
      jh_cli_ok(ctx, jh_serial_choices(&records, expected, true, &choices))) {
    const size_t count = jb_vector_size(&choices);
    if (count > 1) {
      fprintf(stderr, "error: multiple verified serial ports match this "
                      "project identity:\n");
      for (size_t i = 0; i < count; ++i) {
        const jh_serial_choice_t *choice = jb_vector_const_at(&choices, i);
        fprintf(stderr, "  %s\n", jb_string_data(&choice->record->device));
      }
      (void)jh_cli_require(ctx, HAL_EBUSY, 4,
                           "pass --port explicitly to choose one");
    } else if (count == 1) {
      const jh_serial_choice_t *choice = jb_vector_const_at(&choices, 0);
      const jh_serial_record_t *record = choice->record;
      const jb_string_t *alias = jh_list_at(&record->aliases, 0);
      jb_json_span_t selected = jh_string_span(&record->device);
      if (alias != NULL && alias->length) {
        const char *name = jb_string_data(alias);
        if (*name == '/')
          selected = jh_string_span(alias);
        else if (record->platform == JH_SERIAL_LINUX)
          selected = jh_cli_join(ctx, JH_PARTS(jh_span("/dev/serial/by-id/"),
                                               jh_string_span(alias)));
      }
      (void)jh_cli_ok(ctx,
                      jb_string_assign(port, selected.data, selected.length));
    }
  }
  jh_serial_choices_destroy(&choices);
  jh_serial_records_destroy(&records);
  return ctx->failure.status == HAL_OK;
}

static void result_optional(jh_cli_t *ctx, const char *name,
                            const jb_string_t *value) {
  if (jb_string_size(value) != 0)
    jh_result_string(ctx, name, jh_string_span(value));
  else
    jh_result_null(ctx, name);
}

static void result_id(jh_cli_t *ctx, const char *name, bool present,
                      uint16_t value) {
  if (present)
    jh_result_number(ctx, name, value);
  else
    jh_result_null(ctx, name);
}

static size_t record_bytes(const jh_serial_record_t *record) {
  size_t bytes = 1024;
  const jb_string_t *texts[] = {
      &record->device,  &record->serial_number, &record->manufacturer,
      &record->product, &record->interface,     &record->location,
      &record->hwid,    &record->description,   &record->platform_identity};
  for (size_t i = 0; i < COUNTOF(texts); ++i)
    bytes += jb_string_size(texts[i]);
  return bytes + jh_cli_list_bytes(&record->aliases);
}

/* The text lines of one port, as jh-vscode list-ports prints them. */
static bool print_record(jh_cli_t *ctx, const jh_serial_record_t *record,
                         const jh_serial_match_t *match,
                         const jb_string_t *reason, bool configured) {
  jb_string_t text = {0};
  if (!jh_cli_ok(ctx, jb_string_init(&text, jb_heap_allocator())))
    return false;
  hal_status_t status = HAL_OK;
  jh_put(&text, &status, "  ");
  jh_put_span(&text, &status, jh_string_span(&record->device));
  jh_put(&text, &status, " [");
  jh_put(&text, &status,
         configured ? jh_identity_status_name(match->status) : "detected");
  jh_put(&text, &status, "]\n");
  for (size_t i = 0; i < jb_vector_size(&record->aliases); ++i) {
    jh_put(&text, &status, "    alias: ");
    jh_put_span(&text, &status,
                jh_string_span(jh_list_at(&record->aliases, i)));
    jh_put(&text, &status, "\n");
  }
  if (jb_string_size(&record->platform_identity) != 0) {
    jh_put(&text, &status, "    platform identity: ");
    jh_put_span(&text, &status, jh_string_span(&record->platform_identity));
    jh_put(&text, &status, "\n");
  }
  char usb[16] = "?:????";
  if (record->has_vid && record->has_pid)
    (void)snprintf(usb, sizeof usb, "%04x:%04x", (unsigned)record->vid,
                   (unsigned)record->pid);
  jh_put(&text, &status, "    USB ");
  jh_put(&text, &status, usb);
  const struct {
    const char *name;
    const jb_string_t *value;
  } metadata[] = {{"serial", &record->serial_number},
                  {"manufacturer", &record->manufacturer},
                  {"product", &record->product},
                  {"interface", &record->interface},
                  {"location", &record->location}};
  for (size_t i = 0; i < COUNTOF(metadata); ++i) {
    if (jb_string_size(metadata[i].value) == 0)
      continue;
    jh_put(&text, &status, ", ");
    jh_put(&text, &status, metadata[i].name);
    jh_put(&text, &status, "=");
    jh_put_span(&text, &status, jh_string_span(metadata[i].value));
  }
  jh_put(&text, &status, "\n");
  if (configured && match->status != JH_IDENTITY_VERIFIED) {
    jh_put(&text, &status, "    identity: ");
    jh_put_span(&text, &status, jh_string_span(reason));
    jh_put(&text, &status, "\n");
  }
  const bool ok =
      jh_cli_ok(ctx, status) && jh_cli_stdout(ctx, jh_string_span(&text));
  jb_string_destroy(&text);
  return ok;
}

static void result_record(jh_cli_t *ctx, const char *name,
                          const jh_serial_record_t *record,
                          const jh_serial_match_t *match,
                          const jb_string_t *reason) {
  jh_result_object(ctx, name);
  jh_result_string(ctx, "port", jh_string_span(&record->device));
  jh_result_text(ctx, "platform", jh_serial_platform_name(record->platform));
  jh_result_list(ctx, "aliases", &record->aliases);
  result_optional(ctx, "platformIdentity", &record->platform_identity);
  result_id(ctx, "vid", record->has_vid, record->vid);
  result_id(ctx, "pid", record->has_pid, record->pid);
  result_optional(ctx, "serialNumber", &record->serial_number);
  result_optional(ctx, "manufacturer", &record->manufacturer);
  result_optional(ctx, "product", &record->product);
  result_optional(ctx, "interface", &record->interface);
  result_optional(ctx, "location", &record->location);
  result_optional(ctx, "hwid", &record->hwid);
  result_optional(ctx, "description", &record->description);
  jh_result_text(ctx, "identityStatus", jh_identity_status_name(match->status));
  jh_result_number(ctx, "identityScore", match->score);
  jh_result_string(ctx, "identityReason", jh_string_span(reason));
  jh_result_boolean(ctx, "verifiedForProject",
                    match->status == JH_IDENTITY_VERIFIED);
  jh_result_object_end(ctx);
}

int jh_cli_serial_check(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_port, "--port requires a serial port"))
    return 0;
  jh_serial_expectation_t expected = {0};
  jb_vector_t records = {0};
  jb_string_t resolved = {0}, reason = {0};
  size_t index = SIZE_MAX;
  jh_serial_match_t match = {0};
  jh_serial_decision_t decision = JH_PORT_UNKNOWN;
  int result = 0;
  if (!jh_cli_serial_expectation(ctx, &expected) ||
      !jh_cli_ok(ctx, jh_serial_records_init(&records)) ||
      !jh_cli_ok(ctx, jb_string_init(&resolved, jb_heap_allocator())) ||
      !jh_cli_ok(ctx, jb_string_init(&reason, jb_heap_allocator())))
    goto done;
  const hal_status_t status =
      jh_serial_check(NULL, ctx->args.values[opt_port],
                      ctx->args.present[opt_identity_json] ? &expected : NULL,
                      ctx->args.present[opt_require_available], &resolved,
                      &records, &index, &match, &decision);
  if (!jh_cli_require(ctx, status, 4, "cannot inspect serial port"))
    goto done;
  const jh_serial_record_t *record = jb_vector_const_at(&records, index);
  if (record && !jh_cli_ok(ctx, jh_serial_match_reason(&match, &reason)))
    goto done;
  static const char *const decisions[] = {"accepted", "unavailable", "unknown",
                                          "unverified"};
  if (ctx->json) {
    jh_result_begin(ctx,
                    256 + jb_string_size(&resolved) +
                        (record ? record_bytes(record) : 0),
                    32);
    jh_result_text(ctx, "command", "serial.check");
    jh_result_text(ctx, "status", "HAL_OK");
    jh_result_text(ctx, "decision", decisions[decision]);
    jh_result_string(ctx, "port", jh_string_span(&resolved));
    if (record)
      result_record(ctx, "record", record, &match, &reason);
    else
      jh_result_null(ctx, "record");
    (void)jh_result_finish(ctx);
  } else {
    (void)jh_cli_stdout(ctx, jh_string_span(&resolved));
    (void)jh_cli_stdout(ctx, jh_span(": "));
    (void)jh_cli_stdout(ctx, jh_span(decisions[decision]));
    (void)jh_cli_stdout(ctx, jh_span("\n"));
  }
  result = decision == JH_PORT_ACCEPTED ? 0 : 1;
done:
  jb_string_destroy(&reason);
  jb_string_destroy(&resolved);
  jh_serial_records_destroy(&records);
  jh_serial_expectation_destroy(&expected);
  return result;
}

static void print_choices(jh_cli_t *ctx, const jb_vector_t *choices,
                          bool configured) {
  jb_string_t reason = {0};
  if (!jh_cli_ok(ctx, jb_string_init(&reason, jb_heap_allocator())))
    return;
  const size_t count = jb_vector_size(choices);
  if (!ctx->json)
    (void)jh_cli_stdout(
        ctx, jh_span(count ? "Serial ports:\n" : "Serial ports: none\n"));
  for (size_t i = 0; ctx->failure.status == HAL_OK && i < count; ++i) {
    const jh_serial_choice_t *choice = jb_vector_const_at(choices, i);
    if (!jh_cli_ok(ctx, jh_serial_match_reason(&choice->match, &reason)))
      break;
    if (ctx->json)
      result_record(ctx, NULL, choice->record, &choice->match, &reason);
    else
      (void)print_record(ctx, choice->record, &choice->match, &reason,
                         configured);
  }
  jb_string_destroy(&reason);
}

static size_t choices_bytes(const jb_vector_t *choices) {
  size_t bytes = 256;
  for (size_t i = 0; i < jb_vector_size(choices); ++i) {
    const jh_serial_choice_t *choice = jb_vector_const_at(choices, i);
    bytes += record_bytes(choice->record);
  }
  return bytes;
}

int jh_cli_serial_list(jh_cli_t *ctx) {
  jh_serial_expectation_t expected;
  jb_vector_t records = {0}, choices = {0};
  if (!jh_cli_serial_expectation(ctx, &expected) ||
      !jh_cli_ok(ctx, jh_serial_records_init(&records))) {
    jh_serial_expectation_destroy(&expected);
    jh_serial_records_destroy(&records);
    return 0;
  }
  const bool configured = jh_serial_expectation_configured(&expected);
  const hal_status_t listed = jh_serial_list(NULL, &records);
  if (listed != HAL_OK)
    (void)jh_cli_require(ctx, listed, 4, "cannot list serial ports");
  if (listed == HAL_OK)
    (void)jh_cli_ok(ctx, jh_serial_choices(&records, &expected,
                                           ctx->args.present[opt_verified],
                                           &choices));
  if (ctx->json && ctx->failure.status == HAL_OK) {
    jh_result_begin(ctx, choices_bytes(&choices), 32);
    jh_result_text(ctx, "command", "serial.list");
    jh_result_text(ctx, "status", "HAL_OK");
    jh_result_text(ctx, "platform",
                   jh_serial_platform_name(jh_serial_platform(NULL)));
    jh_result_array(ctx, "ports");
  }
  if (ctx->failure.status == HAL_OK)
    print_choices(ctx, &choices, configured);
  if (ctx->json && ctx->failure.status == HAL_OK) {
    jh_result_array_end(ctx);
    (void)jh_result_finish(ctx);
  }
  jh_serial_expectation_destroy(&expected);
  jh_serial_choices_destroy(&choices);
  jh_serial_records_destroy(&records);
  return 0;
}

static hal_status_t identity_display(const jh_serial_expectation_t *identity,
                                     jb_string_t *text) {
  hal_status_t status = HAL_OK;
  jh_put(text, &status,
         identity->manufacturer.length ? jb_string_data(&identity->manufacturer)
                                       : "?");
  jh_put(text, &status, " ");
  jh_put(text, &status,
         identity->product.length ? jb_string_data(&identity->product) : "?");
  if (identity->by_id_hint.length) {
    jh_put(text, &status,
           jh_serial_platform(NULL) == JH_SERIAL_WINDOWS ? " (identity hint: "
                                                         : " (by-id hint: ");
    jh_put_span(text, &status, jh_string_span(&identity->by_id_hint));
    jh_put(text, &status, ")");
  }
  if (identity->serial_number.length) {
    jh_put(text, &status, ", serial: ");
    jh_put_span(text, &status, jh_string_span(&identity->serial_number));
  }
  if (identity->has_vid || identity->has_pid) {
    char vid[8] = "?", pid[8] = "?";
    if (identity->has_vid)
      (void)snprintf(vid, sizeof vid, "%u", (unsigned)identity->vid);
    if (identity->has_pid)
      (void)snprintf(pid, sizeof pid, "%u", (unsigned)identity->pid);
    jh_put(text, &status, ", VID:PID ");
    jh_put(text, &status, vid);
    jh_put(text, &status, ":");
    jh_put(text, &status, pid);
  }
  return status;
}

void jh_cli_ide_list_ports(jh_cli_t *ctx, jb_json_tree_view_t config) {
  jh_serial_expectation_t expected = {0};
  jb_vector_t records = {0}, choices = {0}, volumes = {0};
  jh_bootsel_selection_t selection = {0};
  jb_string_t identity = {0};
  const bool show_identity = jh_cli_config_boolean(
      jh_json_field(jh_json_field(config, "identity"), "enabled"));
  if (!jh_cli_project_identity(ctx, config, &expected) ||
      !jh_cli_ok(ctx, jb_string_init(&identity, jb_heap_allocator())) ||
      (show_identity &&
       !jh_cli_ok(ctx, identity_display(&expected, &identity))) ||
      !jh_cli_ok(ctx, jh_serial_records_init(&records)))
    goto done;
  const hal_status_t listed = jh_serial_list(NULL, &records);
  if (!jh_cli_require(ctx, listed, listed == HAL_EUNSUPPORTED ? 8 : 3,
                      "cannot list serial ports") ||
      !jh_cli_ok(ctx,
                 jh_serial_choices(&records, &expected, false, &choices)) ||
      !jh_cli_ok(ctx, jh_bootsel_volumes_init(&volumes)) ||
      !jh_cli_install_cancellation(ctx))
    goto done;
  const jh_bootsel_control_t control = {.canceled = jh_cli_canceled};
  const hal_status_t scanned = jh_bootsel_scan(&control, &volumes);
  const bool supported = scanned != HAL_EUNSUPPORTED;
  if ((supported &&
       !jh_cli_require(ctx, scanned, scanned == HAL_ECANCELED ? 130 : 3,
                       "cannot enumerate BOOTSEL drives")) ||
      !jh_cli_ok(ctx, jh_bootsel_select(&volumes, NULL, NULL, &selection)))
    goto done;
  const jb_json_tree_view_t project = jh_json_field(config, "_projectDir");
  jb_json_span_t path = {0};
  (void)jh_json_string(project, &path);
  if (ctx->json) {
    jh_result_writer(ctx,
                     choices_bytes(&choices) +
                         jh_cli_bootsel_bytes(&volumes, &selection) +
                         jb_string_size(&identity) + path.length,
                     32);
    jh_result_object(ctx, NULL);
    if (path.length)
      jh_result_string(ctx, "project", path);
    else
      jh_result_null(ctx, "project");
    if (show_identity)
      jh_result_string(ctx, "expectedIdentity", jh_string_span(&identity));
    else
      jh_result_null(ctx, "expectedIdentity");
    jh_result_array(ctx, "serial");
    print_choices(ctx, &choices, path.length != 0);
    jh_result_array_end(ctx);
    jh_cli_bootsel_fields(ctx, &volumes, &selection);
    jh_result_boolean(ctx, "bootselSupported", supported);
    jh_result_object_end(ctx);
    (void)jh_result_emit(ctx);
  } else {
    if (show_identity)
      (void)jh_cli_stdout(
          ctx,
          jh_cli_join(ctx, JH_PARTS(jh_span("Expected identity: "),
                                    jh_string_span(&identity), jh_span("\n"))));
    print_choices(ctx, &choices, path.length != 0);
    const bool found = jb_vector_size(&selection.candidates) != 0;
    (void)jh_cli_stdout(
        ctx,
        jh_span(!supported ? "BOOTSEL candidates: unavailable on this host\n"
                : found    ? "BOOTSEL candidates:\n"
                           : "BOOTSEL candidates: none\n"));
    if (found)
      (void)jh_cli_stdout(ctx, jh_cli_lines(ctx, &selection.candidates, "  "));
  }
done:
  jb_string_destroy(&identity);
  jh_serial_expectation_destroy(&expected);
  jh_serial_choices_destroy(&choices);
  jh_serial_records_destroy(&records);
  jh_bootsel_selection_destroy(&selection);
  jh_bootsel_volumes_destroy(&volumes);
}

static bool choose_port(jh_cli_t *ctx, jb_string_t *port) {
  jb_vector_t records = {0};
  bool ok = jh_cli_ok(ctx, jh_serial_records_init(&records)) &&
            jh_cli_require(ctx, jh_serial_list(NULL, &records), 3,
                           "cannot list serial ports");
  const size_t count = jb_vector_size(&records);
  if (ok)
    ok = jh_cli_require(
        ctx, count ? HAL_OK : HAL_ENOENT, 3,
        "no serial ports found; connect a device or pass --port <path>");
  if (ok)
    (void)jh_cli_stdout(ctx, jh_span("Select serial port:\n"));
  for (size_t i = 0; ok && i < count; ++i) {
    const jh_serial_record_t *record = jb_vector_const_at(&records, i);
    char number[32];
    (void)snprintf(number, sizeof number, "  %2zu. ", i + 1);
    ok = jh_cli_stdout(
        ctx, jh_cli_join(ctx, JH_PARTS(jh_span(number),
                                       jh_string_span(&record->device))));
    for (size_t k = 0; ok && k < jb_vector_size(&record->aliases); ++k) {
      ok = jh_cli_stdout(
          ctx,
          jh_cli_join(
              ctx, JH_PARTS(jh_span(k == 0 ? " (" : ", "),
                            jh_string_span(jh_list_at(&record->aliases, k)))));
    }
    if (ok)
      ok = jh_cli_stdout(
          ctx, jh_span(jb_vector_size(&record->aliases) ? ")\n" : "\n"));
  }
  if (ok)
    ok = jh_cli_stdout(ctx, jh_span("  q. cancel\n")) &&
         jh_ide_prompt(ctx, "Port selection> ", port);
  if (ok && jh_ide_selection_canceled(jh_string_span(port))) {
    jb_string_clear(port);
    (void)jh_cli_stdout(ctx, jh_span("Selection cancelled.\n"));
  } else if (ok) {
    uint64_t index = 0;
    bool negative = false;
    if (jh_python_int(jh_string_span(port), 10, SIZE_MAX, &negative, &index)) {
      if (!negative && index >= 1 && index <= count) {
        const jh_serial_record_t *record =
            jb_vector_const_at(&records, (size_t)index - 1);
        ok = jh_cli_ok(ctx,
                       jb_string_assign(port, jb_string_data(&record->device),
                                        record->device.length));
      } else
        ok = jh_cli_error(ctx, HAL_EINVAL, 2,
                          JH_PARTS(jh_span("selection out of range: "),
                                   jh_string_span(port)));
    }
  }
  jh_serial_records_destroy(&records);
  return ok;
}

int jh_cli_ide_change_port(jh_cli_t *ctx) {
  const char *project = jh_ide_project_directory(ctx);
  if (project == NULL)
    return 0;
  const char *given = ctx->args.values[opt_port];
  jb_string_t requested = {0}, resolved = {0};
  jb_vector_t records = {0};
  bool ok = jh_cli_ok(ctx, jb_string_init(&requested, jb_heap_allocator())) &&
            jh_cli_ok(ctx, jb_string_init(&resolved, jb_heap_allocator())) &&
            jh_cli_ok(ctx, jh_serial_records_init(&records));
  if (ok)
    ok = *given ? jh_cli_ok(ctx,
                            jb_string_assign(&requested, given, strlen(given)))
                : choose_port(ctx, &requested);
  if (ok && requested.length) {
    size_t index = SIZE_MAX;
    jh_serial_match_t match = {0};
    jh_serial_decision_t decision = JH_PORT_UNKNOWN;
    ok = jh_cli_require(ctx,
                        jh_serial_check(NULL, jb_string_data(&requested), NULL,
                                        true, &resolved, &records, &index,
                                        &match, &decision),
                        3, "cannot inspect serial port");
    if (ok && decision != JH_PORT_ACCEPTED)
      ok = jh_cli_error(ctx, HAL_ENOENT, 3,
                        JH_PARTS(jh_span("serial port does not exist: "),
                                 jh_string_span(&resolved)));
    if (ok) {
      const jh_ide_state_edit_t edit = {"uploadPort",
                                        jb_string_data(&resolved)};
      if (jh_ide_state_save(ctx, project, &edit, 1))
        (void)jh_cli_stdout(
            ctx,
            jh_cli_join(
                ctx,
                JH_PARTS(
                    jh_span("Selected upload/monitor port: "),
                    jh_string_span(&resolved),
                    jh_span("\nPersisted to .vscode/jaszczurhal.local.json "
                            "(user-local).\n"))));
    }
  }
  jb_string_destroy(&resolved);
  jb_string_destroy(&requested);
  jh_serial_records_destroy(&records);
  return 0;
}

#define CYAN "\033[0;36m"
#define GREEN "\033[0;32m"
#define YELLOW "\033[1;33m"
#define RED "\033[0;31m"
#define DIM "\033[2m"
#define BOLD "\033[1m"
#define NC "\033[0m"
#define RULE                                                                   \
  "------------------------------------------------------------------------"   \
  "--------"

/* Ctrl+C, and on POSIX the SIGUSR1 of release_port_for_upload(). SIGTERM
 * and SIGHUP keep their default action, as for the Python monitor, so that
 * terminating an unresponsive monitor stops it at once. */
#ifdef _WIN32
static volatile LONG monitor_interrupted = 0;
static BOOL WINAPI monitor_console(DWORD event) {
  if (event != CTRL_C_EVENT)
    return FALSE;
  InterlockedExchange(&monitor_interrupted, 1);
  return TRUE;
}
static bool interrupted(void) {
  return InterlockedCompareExchange(&monitor_interrupted, 0, 0) != 0;
}
static bool release_requested(void) { return false; }
static void clear_release_request(void) {}
static bool install_signals(void) {
  return SetConsoleCtrlHandler(monitor_console, TRUE) != FALSE;
}
#else
JB_STATIC_ASSERT(ATOMIC_INT_LOCK_FREE == 2, "signal flags must be lock-free");
static atomic_int monitor_interrupted, monitor_release;
static void on_interrupt(int signal_number) {
  (void)signal_number;
  atomic_store_explicit(&monitor_interrupted, 1, memory_order_relaxed);
}
static void on_release(int signal_number) {
  (void)signal_number;
  atomic_store_explicit(&monitor_release, 1, memory_order_relaxed);
}
static bool interrupted(void) {
  return atomic_load_explicit(&monitor_interrupted, memory_order_relaxed) != 0;
}
static bool release_requested(void) {
  return atomic_load_explicit(&monitor_release, memory_order_relaxed) != 0;
}
static void clear_release_request(void) {
  atomic_store_explicit(&monitor_release, 0, memory_order_relaxed);
}
static bool install_signals(void) {
  struct sigaction action = {0};
  (void)sigemptyset(&action.sa_mask);
  /* Writes to a blocked stdout resume after the signal, as Python retries
   * them; the waits and reads poll the flags anyway. */
  action.sa_flags = SA_RESTART;
  action.sa_handler = on_interrupt;
  bool installed = sigaction(SIGINT, &action, NULL) == 0;
  action.sa_handler = on_release;
  return sigaction(SIGUSR1, &action, NULL) == 0 && installed;
}
#endif

static bool host_canceled(void *context) {
  (void)context;
  return interrupted();
}

typedef enum {
  RESULT_QUIT,
  RESULT_REPLACED,
  RESULT_UPLOAD,
  RESULT_DISCONNECTED,
  RESULT_ERROR,
  RESULT_FAILED /* ctx->failure holds the reason */
} monitor_result_t;

typedef struct {
  jh_cli_t *ctx;
  jh_monitor_host_t host;
  jh_monitor_selection_t selection;
  jh_monitor_policy_t policy;
  uint32_t baud;
  const char *project; /* NULL without --project */
  jb_string_t text, scratch;
} monitor_t;

/* print(): the console takes UTF-16 on Windows, as Python writes it. */
static bool print_text(monitor_t *m, jb_json_span_t text) {
#ifdef _WIN32
  const HANDLE handle = (HANDLE)_get_osfhandle(_fileno(stdout));
  DWORD mode = 0;
  if (text.length != 0 && text.length <= INT32_MAX &&
      GetConsoleMode(handle, &mode) != FALSE) {
    const int count =
        MultiByteToWideChar(CP_UTF8, 0, text.data, (int)text.length, NULL, 0);
    wchar_t *wide = count > 0 ? malloc((size_t)count * sizeof *wide) : NULL;
    bool ok = wide != NULL &&
              MultiByteToWideChar(CP_UTF8, 0, text.data, (int)text.length, wide,
                                  count) == count;
    for (DWORD done = 0, written = 0; ok && done < (DWORD)count;
         done += written)
      ok = WriteConsoleW(handle, wide + done, (DWORD)count - done, &written,
                         NULL) != FALSE &&
           written != 0;
    free(wide);
    return jh_cli_require(m->ctx, ok ? HAL_OK : HAL_EIO, 3,
                          "cannot write stdout");
  }
#endif
  return jh_cli_stdout(m->ctx, text);
}

static bool print_parts(monitor_t *m, const jb_json_span_t *parts,
                        size_t count) {
  jb_string_clear(&m->text);
  hal_status_t status = HAL_OK;
  for (size_t i = 0; i < count; ++i)
    jh_put_span(&m->text, &status, parts[i]);
  return jh_cli_ok(m->ctx, status) && print_text(m, jh_string_span(&m->text));
}
#define PRINT(m, ...) print_parts((m), JH_PARTS(__VA_ARGS__))

static jb_json_span_t status_text(hal_status_t status) {
  return jh_span(hal_status_to_string(status));
}

/* wait_for_device(): port receives the found port, or stays empty when
 * Ctrl+C or a failure ends the wait. */
static bool wait_for_device(monitor_t *m, jb_string_t *port) {
  static const char spinner[] = "|/-\\";
  jb_string_t reason = {0}, suffix = {0};
  bool ok = jh_cli_ok(m->ctx, jb_string_init(&reason, jb_heap_allocator())) &&
            jh_cli_ok(m->ctx, jb_string_init(&suffix, jb_heap_allocator()));
  for (size_t i = 0; ok && !interrupted(); ++i) {
    ok = jh_cli_require(
        m->ctx,
        jh_monitor_find_port(m->host.serial, &m->selection, port, &reason), 4,
        "cannot list serial ports");
    if (ok && jb_string_size(port) != 0) {
      char blank[142];
      memset(blank, ' ', sizeof blank);
      blank[0] = blank[141] = '\r';
      ok = print_text(m, (jb_json_span_t){blank, sizeof blank});
      jh_monitor_pause(&m->host, 300);
      bool exists = false;
      if (ok)
        ok = jh_cli_require(m->ctx,
                            jh_monitor_port_exists(
                                m->host.serial, jb_string_data(port), &exists),
                            4, "cannot list serial ports");
      if (ok && exists && !interrupted()) {
        ok =
            PRINT(m, jh_span(GREEN "Found port: "), jh_string_span(port),
                  jh_span(" ["), jh_string_span(&reason), jh_span("]" NC "\n"));
        break;
      }
      jb_string_clear(port);
    }
    if (ok)
      ok = jh_cli_require(m->ctx,
                          jh_monitor_waiting_ports(m->host.serial, &suffix), 4,
                          "cannot list serial ports");
    if (ok)
      ok = PRINT(m, jh_span("\r" YELLOW "Waiting for device ["),
                 jh_span(jh_monitor_mode_name(m->selection.mode)),
                 jh_span("]... " DIM), (jb_json_span_t){spinner + i % 4, 1},
                 jh_string_span(&suffix), jh_span(NC "   "));
    if (ok)
      jh_monitor_pause(&m->host, 500);
  }
  if (!ok || interrupted())
    jb_string_clear(port);
  jb_string_destroy(&reason);
  jb_string_destroy(&suffix);
  return ok;
}

static hal_status_t serial_read(void *context, void *data, size_t size,
                                uint32_t timeout_ms, size_t *count) {
  return jb_serial_read(context, data, size, timeout_ms, count);
}

/* open_serial(): 8N1 with an exclusive lock, HUPCL cleared on Linux, RTS
 * low and DTR high, then 0.2 s and the input received meanwhile dropped.
 * Python ignores failures of the line settings, and so does this. */
static hal_status_t open_serial(monitor_t *m, const char *port,
                                jb_serial_t **serial) {
  /* jb_serial_open takes COMn, where pyserial also opens \\.\COMn, and an
   * absolute Linux path, where pyserial also opens a relative one. */
  jb_string_t name = {0};
  hal_status_t status = jb_string_init(&name, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_serial_open_name(m->host.serial, port, &name);
  if (status == HAL_OK)
    status = interrupted()
                 ? HAL_ECANCELED
                 : jb_serial_open(jb_string_data(&name), m->baud, serial);
  jb_string_destroy(&name);
  if (status != HAL_OK)
    return status;
#ifndef _WIN32
  (void)jb_serial_set_hangup(*serial, false);
#endif
  (void)jb_serial_set_lines(*serial, true, false);
  jh_monitor_pause(&m->host, 200);
  unsigned char discard[256];
  size_t count = 0, dropped = 0;
  /* reset_input_buffer(): what came so far, bounded under a flood. */
  while (dropped < 1024u * 1024u &&
         jb_serial_read(*serial, discard, sizeof discard, 0, &count) ==
             HAL_OK &&
         count != 0)
    dropped += count;
  return HAL_OK;
}

/* monitor(): hold port until Ctrl+C, a release request or a failure. */
static monitor_result_t monitor_port(monitor_t *m, const char *port) {
  jb_serial_t *serial = NULL;
  clear_release_request();
  const char *project = m->project != NULL ? m->project : "";
  for (;;) {
    if (interrupted())
      return RESULT_QUIT;
    bool free = false;
    const hal_status_t policy = jh_monitor_lock_policy(
        &m->host, project, port, m->policy, &m->scratch, &free);
    if (interrupted())
      return RESULT_QUIT;
    if (!jh_cli_ok(m->ctx, policy))
      return RESULT_FAILED;
    if (!free) {
      if (!print_text(m, jh_string_span(&m->scratch)))
        return RESULT_FAILED;
      jh_monitor_pause(&m->host, 1000);
      continue;
    }
    const hal_status_t opened = open_serial(m, port, &serial);
    if (opened == HAL_OK)
      break;
    if (opened == HAL_ECANCELED)
      return RESULT_QUIT;
    if (opened != HAL_EBUSY) {
      return PRINT(m, jh_span(RED "Cannot open "), jh_span(port),
                   jh_span(": could not open port "), jh_span(port),
                   jh_span(": "), status_text(opened), jh_span(NC "\n"))
                 ? RESULT_ERROR
                 : RESULT_FAILED;
    }
    if (!PRINT(m, jh_span(YELLOW "Cannot lock "), jh_span(port),
               jh_span(": Could not exclusively lock port "), jh_span(port),
               jh_span(": HAL_EBUSY" NC "\n")))
      return RESULT_FAILED;
    const hal_status_t owners =
        jh_monitor_owner_lines(&m->host, project, port, &m->scratch);
    if (interrupted())
      return RESULT_QUIT;
    if (!jh_cli_ok(m->ctx, owners) ||
        (jb_string_size(&m->scratch) != 0 &&
         (!PRINT(m, jh_span(YELLOW "Port owners:" NC "\n")) ||
          !print_text(m, jh_string_span(&m->scratch)))))
      return RESULT_FAILED;
    jh_monitor_pause(&m->host, 1000);
  }
  char baud[16];
  (void)snprintf(baud, sizeof baud, "%lu", (unsigned long)m->baud);
  jh_monitor_owner_t owner;
  jb_string_t error = {0};
  hal_status_t status = jh_monitor_owner_init(&owner);
  if (status == HAL_OK)
    status = jb_string_init(&error, jb_heap_allocator());
  if (!jh_cli_ok(m->ctx, status) ||
      !PRINT(m, jh_span(GREEN "Connected to "), jh_span(port), jh_span(" @ "),
             jh_span(baud), jh_span(NC "\n" DIM RULE NC "\n"))) {
    jb_serial_close(serial);
    jh_monitor_owner_destroy(&owner);
    jb_string_destroy(&error);
    return RESULT_FAILED;
  }
  status = jh_monitor_owner_register(&m->host, project, port, jh_process_id(),
                                     &owner, &error);
  if (status != HAL_OK) {
    jb_serial_close(serial);
    const bool printed =
        status != HAL_ENOMEM &&
        PRINT(m, jh_span(RED "Cannot register monitor ownership for "),
              jh_span(port), jh_span(": "),
              jb_string_size(&error) != 0 ? jh_string_span(&error)
                                          : status_text(status),
              jh_span(NC "\n"));
    if (status == HAL_ENOMEM)
      (void)jh_cli_ok(m->ctx, status);
    jh_monitor_owner_destroy(&owner);
    jb_string_destroy(&error);
    return printed ? RESULT_ERROR : RESULT_FAILED;
  }
  jh_monitor_reader_t reader;
  jh_monitor_reader_init(&reader, serial_read, serial);
  jh_monitor_release_t action = JH_MONITOR_RELEASE_NONE;
  monitor_result_t result = RESULT_DISCONNECTED;
  /* A line cut short by a release request is dropped, as Python drops the
   * line it read when it finds the request. */
  jb_string_clear(&m->scratch);
  for (;;) {
    status = jh_monitor_release_action(&owner, &action);
    if (status != HAL_OK || action != JH_MONITOR_RELEASE_NONE ||
        release_requested() || interrupted())
      break;
    bool complete = false;
    const hal_status_t read =
        jh_monitor_readline(&reader, &m->host, &m->scratch, &complete);
    if (read != HAL_OK) {
      /* A failed read is a disconnect; no memory is a failure. */
      if (read == HAL_ENOMEM)
        (void)jh_cli_ok(m->ctx, read);
      break;
    }
    status = jh_monitor_release_action(&owner, &action);
    if (status != HAL_OK || action != JH_MONITOR_RELEASE_NONE ||
        release_requested() || interrupted())
      break;
    if (!complete)
      continue;
    status = jh_monitor_line_text(jh_string_span(&m->scratch), &error);
    jb_string_clear(&m->scratch);
    jh_put(&error, &status, "\n");
    if (!jh_cli_ok(m->ctx, status) ||
        (jb_string_size(&error) > 1 && !print_text(m, jh_string_span(&error))))
      break;
  }
  jb_serial_close(serial);
  (void)jh_monitor_owner_unregister(&owner);
  if (m->ctx->failure.status != HAL_OK)
    result = RESULT_FAILED;
  else if (interrupted())
    result = RESULT_QUIT;
  else if (action == JH_MONITOR_RELEASE_REPLACE)
    result = RESULT_REPLACED;
  else if (action == JH_MONITOR_RELEASE_UPLOAD || release_requested())
    result = RESULT_UPLOAD;
  else if (status != HAL_OK)
    result = jh_cli_ok(m->ctx, status) ? RESULT_DISCONNECTED : RESULT_FAILED;
  jh_monitor_owner_destroy(&owner);
  jb_string_destroy(&error);
  return result;
}

/* wait_for_upload_marker(). */
static bool wait_for_upload(monitor_t *m) {
  if (m->project == NULL)
    return true;
  if (!jh_cli_ok(m->ctx, jh_monitor_upload_marker(m->project, &m->scratch)))
    return false;
  while (!interrupted()) {
    bool active = false;
    const hal_status_t status = jh_monitor_upload_active(
        &m->host, jb_string_data(&m->scratch), &active);
    if (interrupted())
      return true;
    if (!jh_cli_require(m->ctx, status, 4, "cannot inspect upload marker"))
      return false;
    if (!active)
      break;
    jh_monitor_pause(&m->host, 500);
  }
  return true;
}

/* main() of core.py after its arguments. */
static void monitor_loop(monitor_t *m) {
  jb_string_t port = {0}, reason = {0};
  bool ok = jh_cli_ok(m->ctx, jb_string_init(&port, jb_heap_allocator())) &&
            jh_cli_ok(m->ctx, jb_string_init(&reason, jb_heap_allocator()));
  while (ok && !interrupted()) {
    ok = jh_cli_require(
        m->ctx,
        jh_monitor_find_port(m->host.serial, &m->selection, &port, &reason), 4,
        "cannot list serial ports");
    if (ok && jb_string_size(&port) == 0)
      ok = wait_for_device(m, &port);
    if (!ok || interrupted())
      break;
    const monitor_result_t result = monitor_port(m, jb_string_data(&port));
    if (result == RESULT_FAILED || result == RESULT_QUIT) {
      ok = result == RESULT_QUIT;
      break;
    }
    if (result == RESULT_REPLACED) {
      ok = PRINT(m, jh_span("\n" CYAN "Monitor replaced by another "
                            "JaszczurHAL session." NC "\n"));
      break;
    }
    if (result == RESULT_DISCONNECTED) {
      ok = PRINT(m,
                 jh_span("\n" DIM RULE NC "\n" YELLOW "Device disconnected: "),
                 jh_string_span(&port), jh_span(NC "\n\n"));
      jh_monitor_pause(&m->host, 500);
    } else if (result == RESULT_UPLOAD) {
      ok = PRINT(
               m,
               jh_span("\n" DIM RULE NC "\n" YELLOW "Serial monitor released "),
               jh_string_span(&port),
               jh_span(" for upload; waiting to reconnect." NC "\n\n")) &&
           wait_for_upload(m);
      jh_monitor_pause(&m->host, 500);
    } else {
      jh_monitor_pause(&m->host, 2000);
    }
  }
  if (ok && interrupted())
    (void)PRINT(m, jh_span("\n" CYAN "Done." NC "\n"));
  jb_string_destroy(&port);
  jb_string_destroy(&reason);
}

static bool print_banner(monitor_t *m, const jb_string_t *preferred,
                         const char *policy) {
  char baud[16];
  (void)snprintf(baud, sizeof baud, "%lu", (unsigned long)m->baud);
  return PRINT(m,
               jh_span("\n" BOLD CYAN "Persistent Serial Monitor" NC
                       "\n  Baud:        " GREEN),
               jh_span(baud), jh_span(NC "\n  Mode:        " GREEN),
               jh_span(jh_monitor_mode_name(m->selection.mode)),
               jh_span(NC "\n  Port:        " GREEN),
               jb_string_size(preferred) != 0 ? jh_string_span(preferred)
                                              : jh_span("auto"),
               jh_span(NC "\n")) &&
         (!m->selection.follow_identity ||
          PRINT(m, jh_span("  Follow USB:  " GREEN
                           "verified project identity" NC "\n"))) &&
         PRINT(m, jh_span("  Lock policy: " GREEN), jh_span(policy),
               jh_span(NC "\n")) &&
         (m->project == NULL || PRINT(m, jh_span("  Project:     " GREEN),
                                      jh_span(m->project), jh_span(NC "\n"))) &&
         PRINT(m, jh_span("  " YELLOW "Ctrl+C" NC " to stop\n\n"));
}

static int monitor(jh_cli_t *ctx, jb_json_tree_view_t config) {
  const jh_arguments_t *a = &ctx->args;
  const bool ide = config.tree != NULL;
  monitor_t m = {0};
  m.ctx = ctx;
  m.host.canceled = host_canceled;
  m.host.working_directory = ctx->base;
  m.selection.mode = JH_MONITOR_PICO;
  if (ide) {
    if (strcmp(ctx->command->name, "ide.monitor-probe") == 0)
      m.selection.mode = JH_MONITOR_PROBE;
    else if (strcmp(ctx->command->name, "ide.monitor-any") == 0)
      m.selection.mode = JH_MONITOR_ANY;
    else {
      jb_json_span_t toolchain = {0};
      if (jh_json_string(jh_json_field(config, "toolchain"), &toolchain) &&
          jh_span_equal(toolchain, jh_span("esp-idf")))
        m.selection.mode = JH_MONITOR_ESP;
    }
  }
  m.policy = JH_MONITOR_WAIT;
  if (ctx->json && !ide)
    (void)jh_cli_require(ctx, HAL_EINVAL, 2,
                         "monitor does not write a JSON result");
  if (a->present[opt_mode] &&
      !jh_monitor_mode_parse(a->values[opt_mode], &m.selection.mode))
    (void)jh_cli_require(ctx, HAL_EINVAL, 2,
                         "--mode requires pico, probe, esp or any");
  if (a->present[opt_lock_policy] &&
      !jh_monitor_policy_parse(a->values[opt_lock_policy], &m.policy))
    (void)jh_cli_require(ctx, HAL_EINVAL, 2,
                         "--lock-policy requires wait, replace-own or "
                         "replace-any");
  m.baud = (uint32_t)jh_cli_count(
      ctx, opt_baud, 115200, UINT32_MAX,
      "--baud requires an integer between 1 and 4294967295");
  if (m.baud == 0)
    (void)jh_cli_require(ctx, HAL_EINVAL, 2, "--baud must be positive");
  if (ctx->failure.status != HAL_OK)
    return 0;
  /* Path(args.project).resolve() if args.project else None. */
  const char *port = a->values[opt_port];
  const bool follow = ide && !*port &&
                      (m.selection.mode == JH_MONITOR_PICO ||
                       m.selection.mode == JH_MONITOR_ESP) &&
                      jh_cli_config_boolean(jh_json_field(
                          jh_json_field(config, "identity"), "enabled"));
  bool port_cut = false;
  if (ide) {
    jb_json_span_t project = {0};
    if (jh_json_string(jh_json_field(config, "_projectDir"), &project))
      m.project = jh_cli_text(ctx, JH_PARTS(project));
    if (!*port) {
      const jb_json_span_t value = jh_cli_config_port(config);
      if (value.length) {
        port_cut = memchr(value.data, '\0', value.length) != NULL;
        if (port_cut && !follow) {
          (void)jh_cli_require(
              ctx, HAL_ECONFIG, 7,
              "configured monitor port cannot be passed to jh");
          return 0;
        }
        if (!port_cut)
          port = jh_cli_text(ctx, JH_PARTS(value));
      }
    }
  } else if (a->present[opt_project] && a->values[opt_project][0] != '\0') {
    m.project = jh_cli_path(ctx, a->values[opt_project], ctx->base, true);
    if (ctx->failure.status != HAL_OK)
      return 0;
  }
  jh_serial_expectation_t expected;
  jb_vector_t tokens = {0};
  jb_string_t preferred = {0}, token = {0}, temporary = {0}, verified = {0};
  const jb_vector_t *given = &a->lists[opt_identity_token];
  bool ok = (follow ? jh_cli_project_identity(ctx, config, &expected)
                    : jh_cli_serial_expectation(ctx, &expected)) &&
            jh_cli_ok(ctx, jh_list_init(&tokens)) &&
            jh_cli_ok(ctx, jb_string_init(&preferred, jb_heap_allocator())) &&
            jh_cli_ok(ctx, jb_string_init(&token, jb_heap_allocator())) &&
            jh_cli_ok(ctx, jb_string_init(&temporary, jb_heap_allocator())) &&
            jh_cli_ok(ctx, jb_string_init(&m.text, jb_heap_allocator())) &&
            jh_cli_ok(ctx, jb_string_init(&m.scratch, jb_heap_allocator())) &&
            jh_cli_ok(ctx, jb_string_init(&verified, jb_heap_allocator()));
  /* tempfile.gettempdir() probes once and keeps the result. Without a usable
   * directory every marker operation probes again and reports the failure,
   * as each Python call raises. */
  if (ok) {
    jh_failure_t failure;
    jh_failure_init(&failure);
    const hal_status_t status = jh_process_temp_directory(&temporary, &failure);
    jh_failure_destroy(&failure);
    if (status == HAL_OK)
      m.host.temporary = jb_string_data(&temporary);
    else if (status == HAL_ENOMEM)
      ok = jh_cli_ok(ctx, status);
  }
  /* [normalize_identity_text(token) for token in args.identity_token if
   * token]: a token without alphanumerics still enables following. */
  for (size_t i = 0; ok && i < jb_vector_size(given); ++i) {
    const jb_string_t *raw = jh_list_at(given, i);
    if (jb_string_size(raw) == 0)
      continue;
    const hal_status_t status =
        jh_identity_normalize(jb_string_data(raw), jb_string_size(raw), &token);
    ok = status == HAL_OK
             ? jh_cli_ok(ctx, jh_list_push(&tokens, jh_string_span(&token)))
             : jh_cli_require(ctx, status, 2,
                              "--identity-token must be UTF-8 text");
  }
  if (ok && follow) {
    bool available = false;
    if (*port)
      ok = jh_cli_ok(ctx, jh_monitor_port_exists(NULL, port, &available));
    if (ok && !available)
      ok = jh_cli_verified_port(ctx, &expected, &verified);
    if (ok && verified.length) {
      if (*port)
        (void)jh_cli_stdout(
            ctx, jh_span("Configured serial monitor port is unavailable; using "
                         "the single verified CDC device.\n"));
      port = jb_string_data(&verified);
      port_cut = false;
    }
    if (ok && port_cut && !jh_serial_expectation_configured(&expected))
      ok = jh_cli_require(ctx, HAL_ECONFIG, 7,
                          "configured monitor port cannot be passed to jh");
  }
  if (ok)
    ok = jh_cli_ok(ctx, jh_monitor_preferred_port(port, m.project, &preferred));
  m.selection.preferred = jb_string_data(&preferred);
  m.selection.preferred_cut =
      port_cut ||
      (ok && strlen(m.selection.preferred) != jb_string_size(&preferred));
  m.selection.tokens = &tokens;
  m.selection.expected = &expected;
  m.selection.follow_identity = (follow || a->present[opt_follow_identity]) &&
                                (jb_vector_size(&tokens) != 0 ||
                                 jh_serial_expectation_configured(&expected));
  if (ok)
    ok = jh_cli_require(ctx, install_signals() ? HAL_OK : HAL_EIO, 3,
                        "cannot install the monitor signal handlers");
  if (ok)
    ok = print_banner(&m, &preferred, jh_monitor_policy_name(m.policy));
  if (ok)
    monitor_loop(&m);
  jh_serial_expectation_destroy(&expected);
  jh_list_destroy(&tokens);
  jb_string_destroy(&preferred);
  jb_string_destroy(&token);
  jb_string_destroy(&temporary);
  jb_string_destroy(&m.text);
  jb_string_destroy(&m.scratch);
  jb_string_destroy(&verified);
  return 0;
}

int jh_cli_monitor(jh_cli_t *ctx) {
  return monitor(ctx, (jb_json_tree_view_t){0});
}

void jh_cli_ide_monitor(jh_cli_t *ctx, jb_json_tree_view_t config) {
  (void)monitor(ctx, config);
  if (ctx->failure.status != HAL_OK && ctx->failure.exit_code != 2 &&
      !(ctx->failure.status == HAL_EBUSY && ctx->failure.exit_code == 4))
    ctx->failure.exit_code = 7;
}
