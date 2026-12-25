/* jh fixture verify <fixture>: check what the firmware of one tests/hardware
 * fixture reports over its serial port, or in a captured --report. Exit 0
 * for the expected report, 1 for another report, 3 when no report arrives or
 * the port fails. */
#include "jh_cli_internal.h"
#include "jh_hardware.h"
#include "jh_serial.h"
#include "jh_verify.h"
#include <jb/file.h>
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
};

/* The device tree of a fixture and the registries it was resolved with,
 * which the assembly ids of the options point into. */
typedef struct {
  jh_hardware_registry_t registry;
  jh_hardware_t hardware;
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

static bool check_options(jh_cli_t *ctx, const jh_verify_fixture_t *fixture) {
  for (size_t i = 0; i < COUNTOF(fixture_options); ++i)
    if (!check_option(ctx, fixture, i))
      return false;
  return check_source(ctx, fixture);
}

/* The count of option from 1 to maximum, or fallback when it is absent. */
static uint32_t positive(jh_cli_t *ctx, jh_option_id_t option,
                         uint32_t fallback, uint32_t maximum,
                         const char *message) {
  if (!ctx->args.present[option])
    return fallback;
  const size_t value = jh_cli_count(ctx, option, fallback, maximum, message);
  (void)jh_cli_require(ctx, value != 0 ? HAL_OK : HAL_EINVAL, 2, message);
  return (uint32_t)value;
}

static const char *value_of(const jh_cli_t *ctx, jh_option_id_t option) {
  return ctx->args.present[option] ? ctx->args.values[option] : NULL;
}

/* The echo and reset options of the port fixtures. */
static void read_port_options(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                              jh_verify_options_t *options) {
  options->size =
      positive(ctx, opt_size, fixture->size, JH_VERIFY_SIZE_MAX,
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

static bool read_options(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                         jh_verify_options_t *options) {
  if (!check_options(ctx, fixture))
    return false;
  read_port_options(ctx, fixture, options);
  options->port = value_of(ctx, opt_port);
  options->report = value_of(ctx, opt_report);
  options->require_bus = ctx->args.present[opt_require_bus];
  options->target = value_of(ctx, opt_target);
  options->board = value_of(ctx, opt_board_option);
  options->runtime = value_of(ctx, opt_runtime);
  options->timeout_ms = positive(
      ctx, opt_timeout_ms, fixture->timeout_ms, JH_VERIFY_TIMEOUT_MAX,
      "--timeout-ms requires a positive integer of at most 2147483647");
  options->records =
      positive(ctx, opt_records, fixture->records, UINT32_MAX,
               "--records requires a positive integer of at most 4294967295");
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
    jb_json_tree_view_t value =
        descriptor ? descriptor->root : (jb_json_tree_view_t){0};
    jb_json_span_t path = {"", 0};
    for (size_t k = 0; k < COUNTOF(fact->keys) && fact->keys[k] != NULL; ++k) {
      value = jh_json_field(value, fact->keys[k]);
      path = jh_cli_join(ctx, JH_PARTS(path, jh_span(k != 0 ? "." : ""),
                                       jh_span(fact->keys[k])));
    }
    if (!jh_json_int64(value, &options->facts[i]))
      return jh_cli_error(ctx, HAL_ECONFIG, 2,
                          JH_PARTS(jh_span(fact->board ? "board " : "target "),
                                   id, jh_span(" has no integer "), path));
  }
  return true;
}

/* The pins and facts the fixture names, from <--root>/tests/hardware/
 * <fixture>/device_tree.json resolved for --assembly, as its firmware
 * reports them. */
static bool read_hardware(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                          fixture_hardware_t *hardware,
                          jh_verify_options_t *options) {
  if (fixture->pins == NULL && fixture->facts == NULL)
    return true;
  const char *root =
      jh_cli_path(ctx, ctx->args.values[opt_root], ctx->base, true);
  const char *tree =
      jh_cli_path(ctx,
                  jh_cli_text(ctx, JH_PARTS(jh_span("tests/hardware/"),
                                            jh_span(fixture->name),
                                            jh_span("/device_tree.json"))),
                  root, false);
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

/* Each line of text, a list of texts joined by line feeds. */
static jb_json_span_t next_line(jb_json_span_t text, size_t *at) {
  const char *begin = text.data + *at;
  const char *feed = memchr(begin, '\n', text.length - *at);
  const size_t length =
      feed != NULL ? (size_t)(feed - begin) : text.length - *at;
  *at += length + 1u;
  return (jb_json_span_t){begin, length};
}

static void print_field(jh_cli_t *ctx, const jh_verify_field_t *field) {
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
    jh_result_item(ctx, next_line(text, &at));
  jh_result_array_end(ctx);
}

/* Whether field starts another object of values than the one open. */
static bool new_group(const char *open, const jh_verify_field_t *field) {
  return open != field->group && (open == NULL || field->group == NULL ||
                                  strcmp(open, field->group) != 0);
}

static void print_values(jh_cli_t *ctx, const jh_verify_result_t *result) {
  jh_result_object(ctx, "values");
  const char *group = NULL;
  for (size_t i = 0; i < jb_vector_size(&result->fields); ++i) {
    const jh_verify_field_t *field = jb_vector_const_at(&result->fields, i);
    if (new_group(group, field)) {
      if (group != NULL)
        jh_result_object_end(ctx);
      group = field->group;
      if (group != NULL)
        jh_result_object(ctx, group);
    }
    print_field(ctx, field);
  }
  if (group != NULL)
    jh_result_object_end(ctx);
  jh_result_object_end(ctx);
}

static void print_json(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                       const jh_verify_options_t *options,
                       const jh_verify_result_t *result) {
  const bool pass = result->outcome == JH_VERIFY_PASS;
  const char *source =
      options->report != NULL ? options->report : options->port;
  jh_result_begin(ctx, result_bytes(result) + 6 * strlen(source),
                  16 + 2 * jb_vector_size(&result->fields));
  jh_result_text(ctx, "command", "fixture.verify");
  jh_result_text(ctx, "status", "HAL_OK");
  jh_result_text(ctx, "fixture", fixture->name);
  jh_result_text(ctx, options->report != NULL ? "report" : "port", source);
  jh_result_text(ctx, "result", pass ? "pass" : "fail");
  if (!pass)
    jh_result_string(ctx, "message", jh_string_span(&result->message));
  print_values(ctx, result);
  (void)jh_result_finish(ctx);
}

/* The lines of a list of texts, indented below its name. */
static void put_lines(jb_string_t *text, hal_status_t *status,
                      const char *indent, jb_json_span_t lines) {
  for (size_t at = 0; at < lines.length;) {
    jh_put(text, status, indent);
    jh_put(text, status, "  ");
    jh_put_span(text, status, next_line(lines, &at));
    jh_put(text, status, "\n");
  }
}

/* One value per line, the values of an object indented below its name. */
static void put_values(jb_string_t *text, hal_status_t *status,
                       const jh_verify_result_t *result) {
  const char *group = NULL;
  for (size_t i = 0; i < jb_vector_size(&result->fields); ++i) {
    const jh_verify_field_t *field = jb_vector_const_at(&result->fields, i);
    if (new_group(group, field)) {
      group = field->group;
      if (group != NULL) {
        jh_put(text, status, "  ");
        jh_put(text, status, group);
        jh_put(text, status, ":\n");
      }
    }
    const char *indent = group != NULL ? "    " : "  ";
    jh_put(text, status, indent);
    jh_put(text, status, field->name);
    jh_put(text, status, field->is_lines ? ":\n" : ": ");
    if (field->is_lines)
      put_lines(text, status, indent, jh_string_span(&field->text));
    else if (field->is_text)
      jh_put_span(text, status, jh_string_span(&field->text));
    else
      jh_put_int64(text, status, field->number);
    if (!field->is_lines)
      jh_put(text, status, "\n");
  }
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
  else
    (void)jh_cli_error(ctx, status, 3,
                       JH_PARTS(jh_span(fixture->name),
                                jh_span(": serial I/O failed on "),
                                jh_span(options->port)));
}

/* The verdict of a run or replay: 1 for a report that failed. */
static int finish(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                  const jh_verify_options_t *options, hal_status_t status,
                  const jh_verify_result_t *result) {
  if (status != HAL_OK)
    report_stop(ctx, status, fixture, options, result);
  else if (ctx->json)
    print_json(ctx, fixture, options, result);
  else
    print_text(ctx, fixture, result);
  return status == HAL_OK && result->outcome != JH_VERIFY_PASS ? 1 : 0;
}

/* Open --port under the name jb_serial_open takes for it, as jh monitor does:
 * COMn on Windows, a bare by-id alias expanded on Linux. A fixture whose
 * port may be away waits for it, and the rest of the timeout is left for
 * the report. */
static bool open_port(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                      jh_verify_options_t *options,
                      jh_verify_session_t *session) {
  jb_string_t device = {0};
  hal_status_t status = jb_string_init(&device, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_serial_open_name(NULL, options->port, &device);
  if (jh_cli_ok(ctx, status)) {
    const uint32_t wait = fixture->wait_for_port ? options->timeout_ms : 0;
    status = jh_verify_open(session, jb_string_data(&device), fixture->baud,
                            !fixture->keep_lines_low, wait);
    if (status != HAL_OK)
      (void)jh_cli_error(ctx, status, 3,
                         JH_PARTS(jh_span("cannot open serial port "),
                                  jh_span(options->port)));
    else
      options->timeout_ms -= session->waited_ms < options->timeout_ms
                                 ? session->waited_ms
                                 : options->timeout_ms;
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
  if (!read_usb_serial(ctx, fixture, options) ||
      !open_port(ctx, fixture, options, &session))
    return 0;
  jh_verify_result_t result;
  hal_status_t status = jh_verify_result_init(&result);
  if (status == HAL_OK)
    status = fixture->run(&session, options, &result);
  jh_verify_close(&session);
  const int code = finish(ctx, fixture, options, status, &result);
  jh_verify_result_destroy(&result);
  return code;
}

/* --report: the bytes of a capture instead of the port. */
static int check_capture(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                         const jh_verify_options_t *options) {
  const char *path = jh_cli_path(ctx, options->report, ctx->base, false);
  jb_file_data_t capture = {0};
  hal_status_t status = ctx->failure.status == HAL_OK
                            ? jb_file_read(path, jh_cli_limit(ctx), &capture)
                            : ctx->failure.status;
  if (status != HAL_OK) {
    if (ctx->failure.status == HAL_OK && status != HAL_ENOMEM)
      (void)jh_cli_error(
          ctx, status, 3,
          JH_PARTS(jh_span("cannot read report "), jh_span(options->report)));
    else
      (void)jh_cli_ok(ctx, status);
    return 0;
  }
  jh_verify_result_t result;
  status = jh_verify_result_init(&result);
  if (status == HAL_OK)
    status = fixture->replay(
        (jb_json_span_t){capture.data != NULL ? (const char *)capture.data : "",
                         capture.length},
        options, &result);
  const int code = finish(ctx, fixture, options, status, &result);
  jh_verify_result_destroy(&result);
  jb_file_release(&capture);
  return code;
}

int jh_cli_fixture_verify(jh_cli_t *ctx) {
  const jh_verify_fixture_t *fixture = select_fixture(ctx);
  jh_verify_options_t options = {0};
  fixture_hardware_t hardware = {0};
  jh_hardware_registry_init(&hardware.registry);
  int code = 0;
  if (fixture != NULL && read_options(ctx, fixture, &options) &&
      read_hardware(ctx, fixture, &hardware, &options))
    code = options.report != NULL ? check_capture(ctx, fixture, &options)
                                  : check_port(ctx, fixture, &options);
  jh_hardware_destroy(&hardware.hardware);
  jh_hardware_registry_destroy(&hardware.registry);
  return code;
}
