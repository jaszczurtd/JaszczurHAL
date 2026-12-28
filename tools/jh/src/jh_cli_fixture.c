/* jh fixture verify <fixture>: check what the firmware of one tests/hardware
 * fixture reports over its serial port, or in a captured --report; a fixture
 * with two devices has two ports or two logs. Exit 0 for the expected report,
 * 1 for another report, 3 when no report arrives or a port fails. */
#include "jh_cli_fixture_ble.h"
#include "jh_cli_fixture_network.h"
#include "jh_cli_fixture_ota.h"
#include "jh_hardware.h"
#include "jh_serial.h"
#include <jb/filesystem.h>
#include <stdio.h>
#include <string.h>

static const struct {
  jh_option_id_t option;
  uint32_t bit;
  const char *name;
  bool flag; /* Takes no value. */
} fixture_options[] = {
    {opt_port, JH_VERIFY_OPT_PORT, "--port", false},
    {opt_report, JH_VERIFY_OPT_REPORT, "--report", false},
    {opt_root, JH_VERIFY_OPT_ROOT, "--root", false},
    {opt_assembly, JH_VERIFY_OPT_ASSEMBLY, "--assembly", false},
    {opt_target, JH_VERIFY_OPT_TARGET, "--target", false},
    {opt_board_option, JH_VERIFY_OPT_BOARD, "--board", false},
    {opt_runtime, JH_VERIFY_OPT_RUNTIME, "--runtime", false},
    {opt_records, JH_VERIFY_OPT_RECORDS, "--records", false},
    {opt_timeout_ms, JH_VERIFY_OPT_TIMEOUT, "--timeout-ms", false},
    {opt_require_bus, JH_VERIFY_OPT_REQUIRE_BUS, "--require-bus", true},
    {opt_size, JH_VERIFY_OPT_SIZE, "--size", false},
    {opt_pause_ms, JH_VERIFY_OPT_PAUSE, "--pause-ms", false},
    {opt_dtr_stuck_ms, JH_VERIFY_OPT_DTR_STUCK, "--dtr-stuck-ms", false},
    {opt_identity, JH_VERIFY_OPT_IDENTITY, "--identity", true},
    {opt_serial, JH_VERIFY_OPT_SERIAL, "--serial", false},
    {opt_skip_reset, JH_VERIFY_OPT_SKIP_RESET, "--skip-reset", true},
    {opt_initiator_port, JH_VERIFY_OPT_INITIATOR_PORT, "--initiator-port",
     false},
    {opt_responder_port, JH_VERIFY_OPT_RESPONDER_PORT, "--responder-port",
     false},
    {opt_initiator_log, JH_VERIFY_OPT_INITIATOR_LOG, "--initiator-log", false},
    {opt_responder_log, JH_VERIFY_OPT_RESPONDER_LOG, "--responder-log", false},
    {opt_duration_ms, JH_VERIFY_OPT_DURATION, "--duration-ms", false},
    {opt_minimum, JH_VERIFY_OPT_MINIMUM, "--minimum", false},
    {opt_resume_stability, JH_VERIFY_OPT_RESUME_STABILITY, "--resume-stability",
     true},
    {opt_output, JH_VERIFY_OPT_OUTPUT, "--output", false},
    {opt_host, JH_VERIFY_OPT_RP_OTA, "--host", false},
    {opt_ota_port, JH_VERIFY_OPT_RP_OTA, "--ota-port", false},
    {opt_password_env, JH_VERIFY_OPT_RP_OTA, "--password-env", false},
    {opt_artifact_dir, JH_VERIFY_OPT_RP_OTA, "--artifact-dir", false},
    {opt_status_only, JH_VERIFY_OPT_RP_OTA, "--status-only", true},
    {opt_coexistence, JH_VERIFY_OPT_RP_OTA, "--coexistence", true},
    {opt_expected_gspi_hz, JH_VERIFY_OPT_RP_OTA, "--expected-gspi-hz", false},
    {opt_expected_gspi_program, JH_VERIFY_OPT_RP_OTA, "--expected-gspi-program",
     false},
    {opt_image_a, JH_VERIFY_OPT_IMAGES, "--image-a", false},
    {opt_image_b, JH_VERIFY_OPT_IMAGES, "--image-b", false},
    {opt_soak_seconds, JH_VERIFY_OPT_SOAK, "--soak-seconds", false},
    {opt_address, JH_VERIFY_OPT_BLE, "--address", false},
    {opt_name, JH_VERIFY_OPT_BLE, "--name", false},
    {opt_reconnects, JH_VERIFY_OPT_BLE, "--reconnects", false},
    {opt_burst, JH_VERIFY_OPT_BLE_LOAD, "--burst", false},
    {opt_stream_seconds, JH_VERIFY_OPT_BLE_LOAD, "--stream-seconds", false},
    {opt_stream_rate, JH_VERIFY_OPT_BLE_LOAD, "--stream-rate", false},
    {opt_saturation_frames, JH_VERIFY_OPT_BLE_LOAD, "--saturation-frames",
     false},
    {opt_saturation_hold_ms, JH_VERIFY_OPT_BLE_LOAD, "--saturation-hold-ms",
     false},
};

/* The options that name what a run read, and their JSON fields. */
static const struct {
  jh_option_id_t option;
  const char *field;
} sources[] = {
    {opt_port, "port"},
    {opt_report, "report"},
    {opt_initiator_port, "initiatorPort"},
    {opt_responder_port, "responderPort"},
    {opt_initiator_log, "initiatorLog"},
    {opt_responder_log, "responderLog"},
};

/* The device tree of a fixture and the registries it was resolved with,
 * which the assembly ids of the options point into, or its reference file. */
typedef struct {
  jh_hardware_registry_t registry;
  jh_hardware_t hardware;
  jb_json_tree_t *reference;
} fixture_hardware_t;

/* The NULL-terminated choices of an option with a fixed set of values. */
static const char *const *choices_of(const jh_verify_fixture_t *fixture,
                                     uint32_t bit) {
  if (bit == JH_VERIFY_OPT_TARGET)
    return fixture->targets;
  if (bit == JH_VERIFY_OPT_BOARD)
    return fixture->boards;
  return bit == JH_VERIFY_OPT_RUNTIME ? fixture->runtimes : NULL;
}

/* Append name to a comma-separated list that already holds index names. */
static void put_name(jb_string_t *list, hal_status_t *status, size_t index,
                     const char *name) {
  if (index > 0)
    jh_put(list, status, ", ");
  jh_put(list, status, name);
}

static void fail_listing(jh_cli_t *ctx, hal_status_t status,
                         const jb_json_span_t *parts, size_t count,
                         const jb_string_t *list) {
  if (jh_cli_ok(ctx, status)) {
    const jb_json_span_t message = jh_cli_join(ctx, parts, count);
    (void)jh_cli_error(ctx, HAL_EINVAL, 2,
                       JH_PARTS(message, jh_string_span(list)));
  }
}

static const jh_verify_fixture_t *select_fixture(jh_cli_t *ctx) {
  const char *name = jb_vector_size(&ctx->args.command) == 3
                         ? jb_string_data(jh_list_at(&ctx->args.command, 2))
                         : NULL;
  const jh_verify_fixture_t *fixture = name ? jh_verify_find(name) : NULL;
  if (fixture != NULL)
    return fixture;
  jb_string_t list = {0};
  hal_status_t status = jb_string_init(&list, jb_heap_allocator());
  for (size_t i = 0; jh_verify_at(i) != NULL; ++i)
    put_name(&list, &status, i, jh_verify_at(i)->name);
  fail_listing(ctx, status,
               JH_PARTS(jh_span(name ? "unknown fixture "
                                     : "fixture verify needs a fixture name"),
                        jh_span(name ? name : ""), jh_span("; fixtures: ")),
               &list);
  jb_string_destroy(&list);
  return NULL;
}

static bool check_choice(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                         const char *name, const char *const *choices,
                         const char *value) {
  jb_string_t list = {0};
  hal_status_t status = jb_string_init(&list, jb_heap_allocator());
  bool found = false;
  for (size_t i = 0; choices[i] != NULL; ++i) {
    found = found || strcmp(choices[i], value) == 0;
    put_name(&list, &status, i, choices[i]);
  }
  if (!found)
    fail_listing(ctx, status,
                 JH_PARTS(jh_span(name), jh_span(" of fixture "),
                          jh_span(fixture->name), jh_span(" must be one of: ")),
                 &list);
  jb_string_destroy(&list);
  return found;
}

/* Option index of fixture_options: required when absent; when present,
 * accepted by the fixture, not empty and one of its choices. */
static bool check_option(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                         size_t index) {
  const jh_option_id_t option = fixture_options[index].option;
  const uint32_t bit = fixture_options[index].bit;
  const char *name = fixture_options[index].name;
  if (!ctx->args.present[option])
    return (fixture->required & bit) == 0 ||
           jh_cli_error(ctx, HAL_EINVAL, 2,
                        JH_PARTS(jh_span("fixture "), jh_span(fixture->name),
                                 jh_span(" requires "), jh_span(name)));
  if ((fixture->accepted & bit) == 0)
    return jh_cli_error(ctx, HAL_EINVAL, 2,
                        JH_PARTS(jh_span(name),
                                 jh_span(" does not apply to fixture "),
                                 jh_span(fixture->name)));
  if (fixture_options[index].flag)
    return true;
  const char *value = ctx->args.values[option];
  if (value[0] == '\0')
    return jh_cli_error(ctx, HAL_EINVAL, 2,
                        JH_PARTS(jh_span(name), jh_span(" needs a value")));
  const char *const *choices = choices_of(fixture, bit);
  return choices == NULL || check_choice(ctx, fixture, name, choices, value);
}

/* A fixture that accepts --report reads it or --port, not both. */
static bool check_source(jh_cli_t *ctx, const jh_verify_fixture_t *fixture) {
  const bool port = ctx->args.present[opt_port];
  if ((fixture->accepted & JH_VERIFY_OPT_REPORT) == 0 ||
      port != ctx->args.present[opt_report])
    return true;
  return jh_cli_error(
      ctx, HAL_EINVAL, 2,
      JH_PARTS(jh_span("fixture "), jh_span(fixture->name),
               jh_span(port ? " takes --port or --report, not both"
                            : " requires --port or --report")));
}

static bool check_pair_source(jh_cli_t *ctx,
                              const jh_verify_fixture_t *fixture) {
  const bool *present = ctx->args.present;
  const bool ports = present[opt_initiator_port];
  const bool logs = present[opt_initiator_log];
  if (ports == logs || ports != present[opt_responder_port] ||
      logs != present[opt_responder_log])
    return jh_cli_error(
        ctx, HAL_EINVAL, 2,
        JH_PARTS(jh_span("fixture "), jh_span(fixture->name),
                 jh_span(" requires --initiator-port and --responder-port, or "
                         "--initiator-log and --responder-log")));
  return jh_cli_require(
      ctx,
      ports && strcmp(ctx->args.values[opt_initiator_port],
                      ctx->args.values[opt_responder_port]) == 0
          ? HAL_EINVAL
          : HAL_OK,
      2, "--initiator-port and --responder-port must be different");
}

static bool check_options(jh_cli_t *ctx, const jh_verify_fixture_t *fixture) {
  for (size_t i = 0; i < COUNTOF(fixture_options); ++i)
    if (!check_option(ctx, fixture, i))
      return false;
  return fixture->run_pair != NULL ? check_pair_source(ctx, fixture)
                                   : check_source(ctx, fixture);
}

uint32_t jh_cli_fixture_positive(jh_cli_t *ctx, jh_option_id_t option,
                                 uint32_t fallback, uint32_t maximum,
                                 const char *message) {
  if (!ctx->args.present[option])
    return fallback;
  const size_t value = jh_cli_count(ctx, option, fallback, maximum, message);
  (void)jh_cli_require(ctx, value != 0 ? HAL_OK : HAL_EINVAL, 2, message);
  return (uint32_t)value;
}

const char *jh_cli_fixture_path(jh_cli_t *ctx,
                                const jh_verify_fixture_t *fixture,
                                const char *name) {
  return jh_cli_path(
      ctx,
      jh_cli_text(
          ctx, JH_PARTS(jh_span(fixture->project != NULL ? fixture->project
                                                         : "tests/hardware/"),
                        jh_span(fixture->project != NULL ? "" : fixture->name),
                        jh_span("/"), jh_span(name))),
      jh_cli_path(ctx, ctx->args.values[opt_root], ctx->base, true), false);
}

bool jh_cli_fixture_file(jh_cli_t *ctx, const char *path,
                         jb_file_data_t *data) {
  if (ctx->failure.status != HAL_OK)
    return false;
  const hal_status_t status = jb_file_read(path, jh_cli_limit(ctx), data);
  return status == HAL_OK || status == HAL_ENOMEM
             ? jh_cli_ok(ctx, status)
             : jh_cli_error(ctx, status, 3,
                            JH_PARTS(jh_span("cannot read "), jh_span(path)));
}

static const char *value_of(const jh_cli_t *ctx, jh_option_id_t option) {
  return ctx->args.present[option] ? ctx->args.values[option] : NULL;
}

/* A line for the person at the device. */
static void show_prompt(const char *text) {
  (void)fprintf(stderr, "%s\n", text);
}

/* The echo and reset options of the port fixtures. */
static void read_port_options(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                              jh_verify_options_t *options) {
  options->size = jh_cli_fixture_positive(
      ctx, opt_size, fixture->size, JH_VERIFY_SIZE_MAX,
      "--size requires a positive integer of at most 268435456");
  options->pause_ms = (uint32_t)jh_cli_count(
      ctx, opt_pause_ms, fixture->pause_ms, JH_VERIFY_TIMEOUT_MAX,
      "--pause-ms requires an integer of at most 2147483647");
  options->dtr_stuck_ms = (uint32_t)jh_cli_count(
      ctx, opt_dtr_stuck_ms, fixture->dtr_stuck_ms, JH_VERIFY_TIMEOUT_MAX,
      "--dtr-stuck-ms requires an integer of at most 2147483647");
  options->identity = ctx->args.present[opt_identity];
  options->skip_reset = ctx->args.present[opt_skip_reset];
  options->serial = value_of(ctx, opt_serial);
}

static void read_pair_options(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                              jh_verify_options_t *options) {
  options->ports[JH_VERIFY_INITIATOR] = value_of(ctx, opt_initiator_port);
  options->ports[JH_VERIFY_RESPONDER] = value_of(ctx, opt_responder_port);
  options->logs[JH_VERIFY_INITIATOR] = value_of(ctx, opt_initiator_log);
  options->logs[JH_VERIFY_RESPONDER] = value_of(ctx, opt_responder_log);
  options->duration_ms = jh_cli_fixture_positive(
      ctx, opt_duration_ms, fixture->duration_ms, JH_VERIFY_TIMEOUT_MAX,
      "--duration-ms requires a positive integer of at most 2147483647");
  options->minimum = jh_cli_fixture_positive(
      ctx, opt_minimum, fixture->minimum, UINT32_MAX,
      "--minimum requires a positive integer of at most 4294967295");
}

static bool read_options(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                         jh_verify_options_t *options,
                         struct jh_verify_ble_options *ble) {
  if (!check_options(ctx, fixture))
    return false;
  read_port_options(ctx, fixture, options);
  read_pair_options(ctx, fixture, options);
  options->port = value_of(ctx, opt_port);
  options->report = value_of(ctx, opt_report);
  options->require_bus = ctx->args.present[opt_require_bus];
  options->resume_stability = ctx->args.present[opt_resume_stability];
  options->prompt = show_prompt;
  options->target = value_of(ctx, opt_target);
  options->assembly = value_of(ctx, opt_assembly);
  options->board = value_of(ctx, opt_board_option);
  options->runtime = value_of(ctx, opt_runtime);
  options->timeout_ms = jh_cli_fixture_positive(
      ctx, opt_timeout_ms, fixture->timeout_ms, JH_VERIFY_TIMEOUT_MAX,
      "--timeout-ms requires a positive integer of at most 2147483647");
  options->records = jh_cli_fixture_positive(
      ctx, opt_records, fixture->records, UINT32_MAX,
      "--records requires a positive integer of at most 4294967295");
  (void)jh_cli_fixture_ble_read(ctx, fixture, options, ble);
  if (ctx->failure.status != HAL_OK || fixture->check == NULL)
    return ctx->failure.status == HAL_OK;
  jb_string_t message = {0};
  hal_status_t status = jb_string_init(&message, jb_heap_allocator());
  if (status == HAL_OK)
    status = fixture->check(options, &message);
  if (status == HAL_EINVAL)
    (void)jh_cli_error(ctx, status, 2, JH_PARTS(jh_string_span(&message)));
  else
    (void)jh_cli_ok(ctx, status);
  jb_string_destroy(&message);
  return ctx->failure.status == HAL_OK;
}

/* The integer of fact below root, the file or descriptor of owner. */
static bool read_fact(jh_cli_t *ctx, const jh_verify_fact_t *fact,
                      jb_json_tree_view_t root, jb_json_span_t owner,
                      int64_t *out) {
  jb_json_span_t path = {"", 0};
  for (size_t k = 0; k < COUNTOF(fact->keys) && fact->keys[k] != NULL; ++k) {
    root = jh_json_field(root, fact->keys[k]);
    path = jh_cli_join(ctx, JH_PARTS(path, jh_span(k != 0 ? "." : ""),
                                     jh_span(fact->keys[k])));
  }
  uint32_t id = 0;
  if (jh_json_int64(root, out))
    return true;
  if (!jh_json_hardware_id(root, UINT32_MAX, &id))
    return jh_cli_error(ctx, HAL_ECONFIG, 2,
                        JH_PARTS(owner, jh_span(" has no integer "), path));
  *out = id;
  return true;
}

/* The integers of the fixture facts in its reference file below --root. */
static bool read_reference(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                           fixture_hardware_t *hardware,
                           jh_verify_options_t *options) {
  const char *root =
      jh_cli_path(ctx, ctx->args.values[opt_root], ctx->base, true);
  const char *path = jh_cli_path(ctx, fixture->reference, root, false);
  jb_json_tree_view_t view = {0};
  if (ctx->failure.status != HAL_OK ||
      !jh_cli_ok(ctx,
                 jh_json_read_value(&ctx->location, path, jh_cli_limit(ctx),
                                    &hardware->reference, &ctx->failure)) ||
      !jh_cli_ok(ctx, jb_json_tree_root(hardware->reference, &view)))
    return false;
  for (size_t i = 0; i < JH_VERIFY_FACT_LIMIT && fixture->facts[i].keys[0]; ++i)
    if (!read_fact(ctx, &fixture->facts[i], view, jh_span(path),
                   &options->facts[i]))
      return false;
  return true;
}

/* The integers of the fixture facts in the descriptors of the target and
 * board of the resolved assembly, whose ids go to options. */
static bool read_facts(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                       const fixture_hardware_t *hardware,
                       jh_verify_options_t *options) {
  const jb_json_tree_view_t selection =
      jh_json_field(jh_hardware_model(&hardware->hardware), "selection");
  if (!jh_json_string(jh_json_field(selection, "target"),
                      &options->assembly_target) ||
      !jh_json_string(jh_json_field(selection, "board"),
                      &options->assembly_board))
    return jh_cli_require(ctx, HAL_ESTATE, 4,
                          "the resolved assembly has no target or board");
  const jh_board_registry_t *boards = &hardware->registry.boards;
  for (size_t i = 0; i < JH_VERIFY_FACT_LIMIT && fixture->facts[i].keys[0];
       ++i) {
    const jh_verify_fact_t *fact = &fixture->facts[i];
    const jb_json_span_t id =
        fact->board ? options->assembly_board : options->assembly_target;
    const jh_board_descriptor_t *descriptor = jh_board_registry_find(
        fact->board ? &boards->boards : &boards->targets, id);
    if (!read_fact(
            ctx, fact, descriptor ? descriptor->root : (jb_json_tree_view_t){0},
            jh_cli_join(
                ctx, JH_PARTS(jh_span(fact->board ? "board " : "target "), id)),
            &options->facts[i]))
      return false;
  }
  return true;
}

/* The pins and facts the fixture names, from its reference file or from
 * <--root>/tests/hardware/<fixture>/device_tree.json resolved for --assembly,
 * as its firmware reports them. */
static bool read_hardware(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                          fixture_hardware_t *hardware,
                          jh_verify_options_t *options) {
  if (fixture->reference != NULL)
    return read_reference(ctx, fixture, hardware, options);
  if (fixture->pins == NULL && fixture->facts == NULL)
    return true;
  const char *root =
      jh_cli_path(ctx, ctx->args.values[opt_root], ctx->base, true);
  const char *tree = jh_cli_fixture_path(ctx, fixture, "device_tree.json");
  if (ctx->failure.status != HAL_OK ||
      !jh_cli_ok(ctx,
                 jh_hardware_registry_load(&hardware->registry, root,
                                           jh_cli_limit(ctx), &ctx->failure)) ||
      !jh_cli_ok(ctx, jh_hardware_load(&hardware->hardware, &hardware->registry,
                                       tree, &ctx->failure)) ||
      !jh_cli_ok(ctx, jh_hardware_resolve(&hardware->hardware, NULL,
                                          ctx->args.values[opt_assembly],
                                          &ctx->failure)))
    return false;
  for (size_t i = 0; fixture->pins != NULL && i < JH_VERIFY_PIN_LIMIT &&
                     fixture->pins[i].node != NULL;
       ++i)
    if (!jh_cli_ok(ctx,
                   jh_hardware_pin(&hardware->hardware, fixture->pins[i].node,
                                   fixture->pins[i].signal, &options->pins[i],
                                   &ctx->failure)))
      return false;
  return fixture->facts == NULL || read_facts(ctx, fixture, hardware, options);
}

/* Room for the result; an escaped control character takes six bytes. */
static size_t result_bytes(const jh_verify_result_t *result) {
  size_t bytes = 1024 + 6 * jb_string_size(&result->message);
  for (size_t i = 0; i < jb_vector_size(&result->fields); ++i) {
    const jh_verify_field_t *field = jb_vector_const_at(&result->fields, i);
    bytes += 64 + (field->is_text ? 6 * jb_string_size(&field->text) : 0);
  }
  return bytes;
}

static void print_item(jh_cli_t *ctx, const jh_verify_field_t *field,
                       jb_json_span_t item) {
  if (!field->is_integers)
    jh_result_item(ctx, item);
  else if (ctx->failure.status == HAL_OK)
    (void)jh_cli_require(ctx, jb_json_writer_number(&ctx->writer, item), 4,
                         "cannot write result number");
}

static void print_field(jh_cli_t *ctx, const jh_verify_field_t *field) {
  if (field->is_flag) {
    jh_result_boolean(ctx, field->name, field->number != 0);
    return;
  }
  if (!field->is_text) {
    jh_result_integer(ctx, field->name, field->number);
    return;
  }
  const jb_json_span_t text = jh_string_span(&field->text);
  if (!field->is_lines) {
    jh_result_string(ctx, field->name, text);
    return;
  }
  jh_result_array(ctx, field->name);
  for (size_t at = 0; at < text.length;)
    print_item(ctx, field, jh_verify_next_line(text, &at));
  jh_result_array_end(ctx);
}

/* Take the next name from *path, such as "a" from "a.b"; empty at its end. */
static jb_json_span_t next_name(const char **path) {
  const char *name = *path;
  const size_t length = strcspn(name, ".");
  *path = name + length + (name[length] == '.');
  return (jb_json_span_t){name, length};
}

/* Move past the names that both groups start with. */
static void skip_common(const char **left, const char **right) {
  for (;;) {
    const char *a = *left, *b = *right;
    const jb_json_span_t name = next_name(&a);
    if (name.length == 0 || !jh_span_equal(name, next_name(&b)))
      return;
    *left = a;
    *right = b;
  }
}

/* Close the objects of the group open that next is not in and open those of
 * next. */
static void change_group(jh_cli_t *ctx, const char *open, const char *next) {
  skip_common(&open, &next);
  while (next_name(&open).length != 0)
    jh_result_object_end(ctx);
  for (jb_json_span_t name; (name = next_name(&next)).length != 0;)
    jh_result_object(ctx, jh_cli_text(ctx, JH_PARTS(name)));
}

static const char *group_of(const jh_verify_field_t *field) {
  return field->group != NULL ? field->group : "";
}

static void put_fields(jh_cli_t *ctx, const jh_verify_result_t *result) {
  const char *group = "";
  for (size_t i = 0; i < jb_vector_size(&result->fields); ++i) {
    const jh_verify_field_t *field = jb_vector_const_at(&result->fields, i);
    change_group(ctx, group, group_of(field));
    group = group_of(field);
    print_field(ctx, field);
  }
  change_group(ctx, group, "");
}

static size_t result_keys(const jh_verify_result_t *result) {
  return 16 + 2 * jb_vector_size(&result->fields);
}

static void print_json(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                       const jh_verify_result_t *result) {
  const bool pass = result->outcome == JH_VERIFY_PASS;
  size_t bytes = result_bytes(result);
  for (size_t i = 0; i < COUNTOF(sources); ++i)
    if (ctx->args.present[sources[i].option])
      bytes += 6 * strlen(ctx->args.values[sources[i].option]);
  jh_result_begin(ctx, bytes, result_keys(result));
  jh_result_text(ctx, "command", "fixture.verify");
  jh_result_text(ctx, "status", "HAL_OK");
  jh_result_text(ctx, "fixture", fixture->name);
  for (size_t i = 0; i < COUNTOF(sources); ++i)
    if (ctx->args.present[sources[i].option])
      jh_result_text(ctx, sources[i].field,
                     ctx->args.values[sources[i].option]);
  jh_result_text(ctx, "result", pass ? "pass" : "fail");
  if (!pass)
    jh_result_string(ctx, "message", jh_string_span(&result->message));
  jh_result_object(ctx, "values");
  put_fields(ctx, result);
  jh_result_object_end(ctx);
  (void)jh_result_finish(ctx);
}

/* A list after its name: integers on the same line, or a line for each text,
 * indented below the name. */
static void put_list(jb_string_t *text, hal_status_t *status,
                     jb_json_span_t indent, const jh_verify_field_t *field) {
  const jb_json_span_t lines = jh_string_span(&field->text);
  jh_put(text, status, ":");
  for (size_t at = 0; at < lines.length;) {
    if (field->is_integers)
      jh_put(text, status, at == 0 ? " " : ", ");
    else {
      jh_put(text, status, "\n");
      jh_put_span(text, status, indent);
      jh_put(text, status, "  ");
    }
    jh_put_span(text, status, jh_verify_next_line(lines, &at));
  }
}

/* The names of the objects that next is in and open is not, a line each, and
 * the indent of the values below them. */
static void put_group(jb_string_t *text, hal_status_t *status, const char *open,
                      const char *next, jb_string_t *indent) {
  const char *path = next;
  skip_common(&open, &path);
  if (*status == HAL_OK)
    *status = jb_string_assign(indent, "  ", 2);
  for (const char *at = next; next_name(&at).length != 0;) {
    if (at > path) {
      const char *name = path;
      jh_put_span(text, status, jh_string_span(indent));
      jh_put_span(text, status, next_name(&name));
      jh_put(text, status, ":\n");
      path = name;
    }
    jh_put(indent, status, "  ");
  }
}

/* One value per line, the values of an object indented below its name. */
static void put_values(jb_string_t *text, hal_status_t *status,
                       const jh_verify_result_t *result) {
  jb_string_t indent = {0};
  if (*status == HAL_OK)
    *status = jb_string_init(&indent, jb_heap_allocator());
  const char *group = "";
  for (size_t i = 0; i < jb_vector_size(&result->fields); ++i) {
    const jh_verify_field_t *field = jb_vector_const_at(&result->fields, i);
    put_group(text, status, group, group_of(field), &indent);
    group = group_of(field);
    jh_put_span(text, status, jh_string_span(&indent));
    jh_put(text, status, field->name);
    if (field->is_lines) {
      put_list(text, status, jh_string_span(&indent), field);
    } else {
      jh_put(text, status, ": ");
      if (field->is_text)
        jh_put_span(text, status, jh_string_span(&field->text));
      else if (field->is_flag)
        jh_put(text, status, field->number != 0 ? "true" : "false");
      else
        jh_put_int64(text, status, field->number);
    }
    jh_put(text, status, "\n");
  }
  jb_string_destroy(&indent);
}

static void print_text(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                       const jh_verify_result_t *result) {
  const bool pass = result->outcome == JH_VERIFY_PASS;
  jb_string_t text = {0};
  hal_status_t status = jb_string_init(&text, jb_heap_allocator());
  jh_put(&text, &status, fixture->name);
  jh_put(&text, &status, pass ? ": pass\n" : ": fail\n  ");
  if (!pass) {
    jh_put_span(&text, &status, jh_string_span(&result->message));
    jh_put(&text, &status, "\n");
  }
  put_values(&text, &status, result);
  if (jh_cli_ok(ctx, status))
    (void)jh_cli_stdout(ctx, jh_string_span(&text));
  jb_string_destroy(&text);
}

/* No verdict: the reason the fixture gave, or the failed port. */
static void report_stop(jh_cli_t *ctx, hal_status_t status,
                        const jh_verify_fixture_t *fixture,
                        const jh_verify_options_t *options,
                        const jh_verify_result_t *result) {
  if (status == HAL_ENOMEM) {
    (void)jh_cli_ok(ctx, status);
    return;
  }
  if (status == HAL_ENOENT && options->report != NULL)
    (void)jh_cli_error(ctx, status, 3,
                       JH_PARTS(jh_span(fixture->name),
                                jh_span(": no report in "),
                                jh_span(options->report)));
  else if (jb_string_size(&result->message) != 0)
    (void)jh_cli_error(ctx, status, 3,
                       JH_PARTS(jh_span(fixture->name), jh_span(": "),
                                jh_string_span(&result->message)));
  else if (options->port != NULL)
    (void)jh_cli_error(ctx, status, 3,
                       JH_PARTS(jh_span(fixture->name),
                                jh_span(": serial I/O failed on "),
                                jh_span(options->port)));
  else
    (void)jh_cli_error(
        ctx, status, 3,
        JH_PARTS(jh_span(fixture->name), jh_span(": cannot check the report")));
}

static const char *output_path(jh_cli_t *ctx) {
  return jh_cli_path(ctx, ctx->args.values[opt_output], ctx->base, true);
}

static bool check_write(jh_cli_t *ctx, hal_status_t status, const char *path) {
  return status == HAL_OK ||
         jh_cli_error(ctx, status, 3,
                      JH_PARTS(jh_span("cannot write "), jh_span(path)));
}

/* Create the temporary file of a write to path and remove it again. */
static hal_status_t try_write(const char *path) {
  jb_file_writer_t *writer = NULL;
  const hal_status_t status = jb_file_writer_begin(path, 0, &writer);
  return status == HAL_OK ? jb_file_writer_abort(&writer) : status;
}

/* Refuse an --output that cannot be written before the run, not after it. */
static bool check_output(jh_cli_t *ctx) {
  if (!ctx->args.present[opt_output])
    return true;
  const char *output = output_path(ctx);
  const char *parent = jh_cli_path(ctx, "..", output, false);
  if (ctx->failure.status != HAL_OK)
    return false;
  jb_fs_info_t info = {0};
  bool changed = false;
  hal_status_t status = jb_fs_status(parent, true, &info);
  if (status == HAL_OK)
    status = info.kind == JB_FS_DIRECTORY
                 ? jb_file_write_atomic(output, "", 0, true, &changed)
                 : HAL_ETYPE;
  if (status == HAL_OK)
    status = try_write(output);
  return check_write(ctx, status, output);
}

/* The values of a passing run as a JSON document with sorted names. */
static bool format_report(jh_cli_t *ctx, const jh_verify_result_t *result,
                          jb_string_t *text) {
  static const jb_json_tree_format_t format = {SIZE_MAX / 2, 2, true, true};
  jb_json_tree_t *tree = NULL;
  size_t written = 0;
  jh_result_writer(ctx, result_bytes(result), result_keys(result));
  jh_result_object(ctx, NULL);
  jh_result_text(ctx, "result", "pass");
  put_fields(ctx, result);
  jh_result_object_end(ctx);
  if (ctx->failure.status == HAL_OK)
    (void)jh_cli_ok(ctx, jb_json_writer_finish(&ctx->writer, &written));
  const jb_json_tree_view_t root =
      jh_cli_parse_result(ctx, &ctx->result, &tree);
  if (ctx->failure.status == HAL_OK &&
      jh_cli_ok(ctx, jb_json_tree_format(root, &format, jh_string_sink, text,
                                         &written)))
    (void)jh_cli_ok(ctx, jh_append(text, "\n"));
  jb_json_tree_destroy(tree);
  return ctx->failure.status == HAL_OK;
}

/* Write the report of a passing run to --output, or to stderr when that fails:
 * the run took too long to lose it. */
static bool save_report(jh_cli_t *ctx, const jh_verify_result_t *result) {
  if (!ctx->args.present[opt_output] || result->outcome != JH_VERIFY_PASS)
    return true;
  const char *output = output_path(ctx);
  jb_string_t text = {0};
  if (jh_cli_ok(ctx, jb_string_init(&text, jb_heap_allocator())) &&
      format_report(ctx, result, &text)) {
    bool changed = false;
    const size_t size = jb_string_size(&text);
    if (!check_write(ctx,
                     jb_file_write_atomic(output, jb_string_data(&text), size,
                                          false, &changed),
                     output))
      (void)fwrite(jb_string_data(&text), 1, size, stderr);
  }
  jb_string_destroy(&text);
  return ctx->failure.status == HAL_OK;
}

/* The verdict of a run or replay: 1 for a report that failed. */
static int finish(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                  const jh_verify_options_t *options, hal_status_t status,
                  const jh_verify_result_t *result) {
  if (status != HAL_OK)
    report_stop(ctx, status, fixture, options, result);
  else if (save_report(ctx, result)) {
    if (ctx->json)
      print_json(ctx, fixture, result);
    else
      print_text(ctx, fixture, result);
  }
  return status == HAL_OK && result->outcome != JH_VERIFY_PASS ? 1 : 0;
}

/* Open port under the name jb_serial_open takes for it, as jh monitor does:
 * COMn on Windows, a bare by-id alias expanded on Linux. A port that is away
 * is waited for up to wait_ms. */
static bool open_port(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                      const char *port, uint32_t wait_ms,
                      jh_verify_session_t *session) {
  jb_string_t device = {0};
  hal_status_t status = jb_string_init(&device, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_serial_open_name(NULL, port, &device);
  if (jh_cli_ok(ctx, status)) {
    status = jh_verify_open(session, jb_string_data(&device), fixture->baud,
                            !fixture->keep_lines_low, wait_ms);
    if (status != HAL_OK)
      (void)jh_cli_error(
          ctx, status, 3,
          JH_PARTS(jh_span("cannot open serial port "), jh_span(port)));
  }
  jb_string_destroy(&device);
  return ctx->failure.status == HAL_OK;
}

/* The USB serial number of --port in the port list, or "" when the list has
 * none, as the Python verifier took it from list_ports.comports(). */
static bool read_usb_serial(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                            jh_verify_options_t *options) {
  options->usb_serial = "";
  if (!fixture->usb_serial)
    return true;
  jb_vector_t records = {0};
  size_t index = SIZE_MAX;
  hal_status_t status = jh_serial_records_init(&records);
  if (status == HAL_OK)
    status = jh_serial_list(NULL, &records);
  if (status == HAL_OK)
    status = jh_serial_find(NULL, &records, options->port, &index);
  if (status == HAL_OK && index != SIZE_MAX) {
    const jh_serial_record_t *record = jb_vector_const_at(&records, index);
    options->usb_serial =
        jh_cli_text(ctx, JH_PARTS(jh_string_span(&record->serial_number)));
  }
  jh_serial_records_destroy(&records);
  return jh_cli_ok(ctx, status);
}

static int check_port(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                      jh_verify_options_t *options) {
  jh_verify_session_t session;
  const uint32_t wait_ms = fixture->wait_for_port ? options->timeout_ms : 0;
  if (!read_usb_serial(ctx, fixture, options) ||
      !open_port(ctx, fixture, options->port, wait_ms, &session))
    return 0;
  /* The rest of the timeout is left for the report. */
  options->timeout_ms -= session.waited_ms < options->timeout_ms
                             ? session.waited_ms
                             : options->timeout_ms;
  jh_verify_result_t result;
  hal_status_t status = jh_verify_result_init(&result);
  if (status == HAL_OK)
    status = fixture->run(&session, options, &result);
  jh_verify_close(&session);
  const int code = finish(ctx, fixture, options, status, &result);
  jh_verify_result_destroy(&result);
  return code;
}

/* Read the file name, which capture owns and text borrows. */
static bool read_capture(jh_cli_t *ctx, const char *name,
                         jb_file_data_t *capture, jb_json_span_t *text) {
  const char *path = jh_cli_path(ctx, name, ctx->base, false);
  const hal_status_t status =
      ctx->failure.status == HAL_OK
          ? jb_file_read(path, jh_cli_limit(ctx), capture)
          : ctx->failure.status;
  if (ctx->failure.status == HAL_OK && status != HAL_OK && status != HAL_ENOMEM)
    return jh_cli_error(
        ctx, status, 3,
        JH_PARTS(jh_span("cannot read report "), jh_span(name)));
  *text =
      (jb_json_span_t){capture->data != NULL ? (const char *)capture->data : "",
                       capture->length};
  return jh_cli_ok(ctx, status);
}

/* --report: the bytes of a capture instead of the port. */
static int check_capture(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                         const jh_verify_options_t *options) {
  jb_file_data_t capture = {0};
  jb_json_span_t text;
  if (!read_capture(ctx, options->report, &capture, &text))
    return 0;
  jh_verify_result_t result;
  hal_status_t status = jh_verify_result_init(&result);
  if (status == HAL_OK)
    status = fixture->replay(text, options, &result);
  const int code = finish(ctx, fixture, options, status, &result);
  jh_verify_result_destroy(&result);
  jb_file_release(&capture);
  return code;
}

static int check_pair(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                      const jh_verify_options_t *options,
                      const jh_verify_pair_t *pair) {
  jh_verify_result_t result;
  hal_status_t status = jh_verify_result_init(&result);
  if (status == HAL_OK)
    status = fixture->run_pair(pair, options, &result);
  const int code = finish(ctx, fixture, options, status, &result);
  jh_verify_result_destroy(&result);
  return code;
}

/* A run takes a minute, so its lines show on stderr as they come. */
static void echo_line(const char *role, jb_json_span_t line) {
  (void)fprintf(stderr, "[%s] %.*s\n", role, (int)line.length, line.data);
}

static int check_pair_ports(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                            const jh_verify_options_t *options) {
  jh_verify_session_t sessions[JH_VERIFY_ROLES];
  size_t opened = 0;
  while (opened < JH_VERIFY_ROLES &&
         open_port(ctx, fixture, options->ports[opened], 0, &sessions[opened]))
    ++opened;
  const int code = opened == JH_VERIFY_ROLES
                       ? check_pair(ctx, fixture, options,
                                    &(jh_verify_pair_t){.sessions = sessions,
                                                        .echo = echo_line})
                       : 0;
  while (opened > 0)
    jh_verify_close(&sessions[--opened]);
  return code;
}

static int check_pair_logs(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                           const jh_verify_options_t *options) {
  jb_file_data_t files[JH_VERIFY_ROLES] = {0};
  jh_verify_pair_t pair = {0};
  int code = 0;
  if (read_capture(ctx, options->logs[JH_VERIFY_INITIATOR],
                   &files[JH_VERIFY_INITIATOR],
                   &pair.captures[JH_VERIFY_INITIATOR]) &&
      read_capture(ctx, options->logs[JH_VERIFY_RESPONDER],
                   &files[JH_VERIFY_RESPONDER],
                   &pair.captures[JH_VERIFY_RESPONDER]))
    code = check_pair(ctx, fixture, options, &pair);
  for (size_t i = 0; i < COUNTOF(files); ++i)
    jb_file_release(&files[i]);
  return code;
}

/* A fixture the host reaches as a BLE central. */
static int check_link(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                      const jh_verify_options_t *options) {
  jh_verify_result_t result;
  hal_status_t status = jh_verify_result_init(&result);
  int code = 0;
  if (status != HAL_OK ||
      jh_cli_fixture_ble_run(ctx, fixture, options, &result, &status))
    code = finish(ctx, fixture, options, status, &result);
  jh_verify_result_destroy(&result);
  return code;
}

static int check_fixture(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                         jh_verify_options_t *options) {
  if (fixture->run_link != NULL)
    return check_link(ctx, fixture, options);
  if (fixture->run_pair != NULL)
    return options->ports[JH_VERIFY_INITIATOR] != NULL
               ? check_pair_ports(ctx, fixture, options)
               : check_pair_logs(ctx, fixture, options);
  return options->report != NULL ? check_capture(ctx, fixture, options)
                                 : check_port(ctx, fixture, options);
}

int jh_cli_fixture_verify(jh_cli_t *ctx) {
  const jh_verify_fixture_t *fixture = select_fixture(ctx);
  jh_verify_options_t options = {0};
  fixture_hardware_t hardware = {0};
  jh_cli_fixture_ota_t ota = {0};
  jh_cli_fixture_network_t network = {0};
  struct jh_verify_ble_options ble = {0};
  jh_hardware_registry_init(&hardware.registry);
  int code = 0;
  if (fixture != NULL && read_options(ctx, fixture, &options, &ble) &&
      read_hardware(ctx, fixture, &hardware, &options) &&
      jh_cli_fixture_ota_read(ctx, fixture, &options, &ota) &&
      jh_cli_fixture_network_read(ctx, fixture, &options, &network) &&
      check_output(ctx))
    code = check_fixture(ctx, fixture, &options);
  jh_cli_fixture_network_release(&network);
  jh_cli_fixture_ota_release(&ota);
  jb_json_tree_destroy(hardware.reference);
  jh_hardware_destroy(&hardware.hardware);
  jh_hardware_registry_destroy(&hardware.registry);
  return code;
}
