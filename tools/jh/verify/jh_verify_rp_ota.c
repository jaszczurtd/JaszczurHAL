/* tests/hardware/rp_ota: the native OTA update of an RP board with WiFi. The
 * device refuses a wrong password, runs image A as a trial and keeps it once
 * confirmed, runs image B as a trial that refuses another upload, and rolls
 * back to A when B stays unconfirmed. A boot counter in hal_kv and a LittleFS
 * partition must survive every restart. --coexistence also needs firmware
 * that keeps BLE, WiFi and MQTT running and reports how BLE advertising went
 * during the transfer. */
#include "jh_python_repr.h"
#include "jh_verify_ota.h"
#include <jb/array.h>
#include <stdio.h>
#include <string.h>

#define VERSION_A "hw-A"
#define VERSION_B "hw-B"
#define FIRST_GENERATION 1001
#define LITTLEFS_BYTES 65536
#define DISCOVERY_MS 1000u
#define DISCOVERY_STEP_MS 250u

enum {
  TARGET,
  BOARD,
  RUNTIME,
  IPV4,
  CONFIG,
  WIFI,
  OTA,
  STATE,
  MODE,
  ATTEMPTS,
  MAX,
  PROGRAM_GENERATION,
  STAGING_GENERATION,
  PROGRAM_VERSION,
  STAGING_VERSION,
  GSPI_STATUS,
  CLK_SYS,
  GSPI_TARGET,
  GSPI_ACTUAL,
  GSPI_DIV_INT,
  GSPI_DIV_FRAC8,
  GSPI_PROGRAM,
  KV_STATUS,
  KV_COUNT,
  LITTLEFS,
  LITTLEFS_FORMAT,
  STORAGE_TOTAL,
  REQUIRED,
  COEX = REQUIRED, /* The rest comes from coexistence firmware. */
  TRANSFER_OBSERVED,
  TRANSFER_COMPLETE,
  BLE_CHECKS,
  BLE_ERRORS,
  FIELDS
};
static const char *const names[] = {"target",
                                    "board",
                                    "runtime",
                                    "ipv4",
                                    "config",
                                    "wifi",
                                    "ota",
                                    "state",
                                    "mode",
                                    "attempts",
                                    "max",
                                    "program_generation",
                                    "staging_generation",
                                    "program_version",
                                    "staging_version",
                                    "gspi_status",
                                    "clk_sys",
                                    "gspi_target",
                                    "gspi_actual",
                                    "gspi_div_int",
                                    "gspi_div_frac8",
                                    "gspi_program",
                                    "kv_status",
                                    "kv_count",
                                    "littlefs",
                                    "littlefs_format",
                                    "storage_total",
                                    "coex",
                                    "ota_transfer_observed",
                                    "ota_transfer_complete",
                                    "ota_ble_checks",
                                    "ota_ble_errors"};
#define BIT(field) (UINT64_C(1) << (field))
static const jh_verify_keys_t status_keys = {
    .prefix = "JHOTA-HW1 ",
    .names = names,
    .count = COUNTOF(names),
    .integers = (BIT(FIELDS) - 1u) &
                ~(BIT(TARGET) | BIT(BOARD) | BIT(RUNTIME) | BIT(IPV4) |
                  BIT(PROGRAM_VERSION) | BIT(STAGING_VERSION)),
    .empty_values = true};
#undef BIT

static const char *const confirm_names[] = {"status"};
static const jh_verify_keys_t confirm_keys = {.prefix = "JHOTA-CONFIRM ",
                                              .names = confirm_names,
                                              .count = 1,
                                              .integers = 1u};

/* The part of a status that an upload changes only when the device takes it. */
static const size_t state_fields[] = {
    STATE,   MODE, ATTEMPTS, MAX, PROGRAM_GENERATION, STAGING_GENERATION,
    KV_COUNT};
typedef struct {
  int64_t numbers[COUNTOF(state_fields)];
  char program_version[64], staging_version[64];
} state_t;

typedef struct {
  jh_verify_ota_run_t run;
  const jh_verify_options_t *options;
  const char *hostname;
  jh_ota_discovered_device_t device;
  int64_t boots; /* kv_count of the first status. */
  uint32_t generations[2];
} rp_ota_t;

static int64_t value(const jh_verify_ota_run_t *run, size_t field) {
  return jh_verify_ota_value(run, field);
}

static bool text_is(const jh_verify_ota_run_t *run, size_t field,
                    const char *wanted) {
  return jh_verify_keyed_text_is(&run->status, field, jh_span(wanted));
}

/* Coexistence firmware runs BLE, WiFi and MQTT, and after the upload of a
 * test image reports that BLE went on advertising during the transfer. */
static bool coexists(const jh_verify_ota_run_t *run) {
  if (!run->ota->coexistence)
    return true;
  if (value(run, COEX) != 1)
    return false;
  const bool uploaded = value(run, MODE) == JH_VERIFY_OTA_TRIAL &&
                        (text_is(run, PROGRAM_VERSION, VERSION_A) ||
                         text_is(run, PROGRAM_VERSION, VERSION_B));
  return !uploaded ||
         (value(run, TRANSFER_OBSERVED) == 1 &&
          value(run, TRANSFER_COMPLETE) == 1 && value(run, BLE_CHECKS) > 0 &&
          jh_verify_keyed_holds(&run->status, FIELDS) &&
          value(run, BLE_ERRORS) == 0);
}

static bool is_ready(const jh_verify_ota_run_t *run, const void *context) {
  (void)context;
  return value(run, CONFIG) == 1 && value(run, WIFI) == 1 &&
         value(run, OTA) == 1 && coexists(run);
}

static bool is_booted(const jh_verify_ota_run_t *run, const void *context) {
  (void)context;
  return value(run, STATE) == HAL_OK && coexists(run);
}

static bool is_stable(const jh_verify_ota_run_t *run, const void *context) {
  return is_booted(run, context) && value(run, MODE) == JH_VERIFY_OTA_STABLE;
}

/* The program a boot must run. */
typedef struct {
  int64_t mode, generation;
  const char *version;
} program_t;

static bool runs(const jh_verify_ota_run_t *run, const void *context) {
  const program_t *program = context;
  return is_booted(run, NULL) && value(run, MODE) == program->mode &&
         value(run, PROGRAM_GENERATION) == program->generation &&
         text_is(run, PROGRAM_VERSION, program->version);
}

static void copy_text(const jh_verify_ota_run_t *run, size_t field, char *out,
                      size_t size) {
  jb_json_span_t text = {0};
  (void)jh_verify_keyed_value(&run->status, field, &text);
  (void)snprintf(out, size, "%.*s", (int)text.length, text.data);
}

static state_t state_of(const jh_verify_ota_run_t *run) {
  state_t state;
  for (size_t i = 0; i < COUNTOF(state_fields); ++i)
    state.numbers[i] = value(run, state_fields[i]);
  copy_text(run, PROGRAM_VERSION, state.program_version,
            sizeof state.program_version);
  copy_text(run, STAGING_VERSION, state.staging_version,
            sizeof state.staging_version);
  return state;
}

static bool same_state(const state_t *a, const state_t *b) {
  return memcmp(a->numbers, b->numbers, sizeof a->numbers) == 0 &&
         strcmp(a->program_version, b->program_version) == 0 &&
         strcmp(a->staging_version, b->staging_version) == 0;
}

/* Add the state of the last status as the object group. */
static void add_state(rp_ota_t *rp, const char *group) {
  jh_verify_ota_run_t *run = &rp->run;
  if (!jh_verify_ota_going(run))
    return;
  const state_t state = state_of(run);
  const char *fields[COUNTOF(state_fields)];
  for (size_t i = 0; i < COUNTOF(state_fields); ++i)
    fields[i] = names[state_fields[i]];
  run->error = jh_verify_add_group(run->result, group, fields, state.numbers,
                                   COUNTOF(state_fields));
  if (run->error == HAL_OK)
    run->error = jh_verify_add_text(run->result, names[PROGRAM_VERSION],
                                    jh_span(state.program_version));
  if (run->error == HAL_OK)
    run->error = jh_verify_add_text(run->result, names[STAGING_VERSION],
                                    jh_span(state.staging_version));
}

static void put_state(jh_verify_ota_run_t *run, const state_t *state) {
  jb_string_t *out = &run->result->message;
  jh_put(out, &run->error, "{");
  for (size_t i = 0; i < COUNTOF(state_fields); ++i) {
    jh_verify_put_items(out, &run->error, &names[state_fields[i]],
                        &state->numbers[i], 1);
    jh_put(out, &run->error, ", ");
  }
  const jb_json_span_t versions[] = {jh_span(state->program_version),
                                     jh_span(state->staging_version)};
  jh_verify_put_text_items(out, &run->error, &names[PROGRAM_VERSION], versions,
                           COUNTOF(versions));
  jh_put(out, &run->error, "}");
}

static void check_storage(rp_ota_t *rp, bool may_format) {
  jh_verify_ota_run_t *run = &rp->run;
  if (!jh_verify_ota_going(run))
    return;
  const int64_t formatted = value(run, LITTLEFS_FORMAT);
  if (value(run, KV_STATUS) != HAL_OK || value(run, KV_COUNT) < 1 ||
      value(run, LITTLEFS) != HAL_OK ||
      value(run, STORAGE_TOTAL) != LITTLEFS_BYTES || formatted < 0 ||
      formatted > 1)
    jh_verify_ota_end_status(run, "persistent storage failed: ");
  else if (!may_format && formatted != 0)
    jh_verify_ota_end_status(run, "LittleFS was formatted after a restart: ");
}

/* The clock of the CYW43 bus: the fastest divider at or below the target. */
static bool clock_fits(const jh_verify_ota_run_t *run) {
  const int64_t target = value(run, GSPI_TARGET);
  const int64_t actual = value(run, GSPI_ACTUAL);
  return value(run, GSPI_STATUS) == HAL_OK && target == run->ota->gspi_hz &&
         actual <= target && actual >= target * 99 / 100 &&
         value(run, GSPI_PROGRAM) == run->ota->gspi_program;
}

static void check_identity(rp_ota_t *rp) {
  jh_verify_ota_run_t *run = &rp->run;
  if (jh_verify_ota_going(run) &&
      (!text_is(run, TARGET, run->ota->target) ||
       !text_is(run, BOARD, rp->options->assembly) ||
       !text_is(run, RUNTIME, rp->options->runtime)))
    jh_verify_ota_end_status(run, "unexpected fixture identity: ");
}

static hal_status_t add_fields(jh_verify_ota_run_t *run, const size_t *fields,
                               size_t count) {
  hal_status_t status = HAL_OK;
  for (size_t i = 0; i < count && status == HAL_OK; ++i) {
    jb_json_span_t text = {0};
    (void)jh_verify_keyed_value(&run->status, fields[i], &text);
    status = jh_verify_add_text(run->result, names[fields[i]], text);
  }
  return status;
}

static void add_ready(rp_ota_t *rp) {
  static const size_t identity[] = {TARGET, BOARD, RUNTIME, IPV4};
  static const char *const clock[] = {"clkSysHz",   "targetHz",     "actualHz",
                                      "dividerInt", "dividerFrac8", "program"};
  static const char *const storage[] = {"kvBootCount", "littlefsBytes",
                                        "startupFormat"};
  jh_verify_ota_run_t *run = &rp->run;
  if (!jh_verify_ota_going(run))
    return;
  const int64_t clocks[] = {
      value(run, CLK_SYS),        value(run, GSPI_TARGET),
      value(run, GSPI_ACTUAL),    value(run, GSPI_DIV_INT),
      value(run, GSPI_DIV_FRAC8), value(run, GSPI_PROGRAM)};
  const int64_t stored[] = {value(run, KV_COUNT), value(run, STORAGE_TOTAL),
                            value(run, LITTLEFS_FORMAT)};
  run->error = add_fields(run, identity, COUNTOF(identity));
  if (run->error == HAL_OK)
    run->error = jh_verify_add_group(run->result, "gspiClock", clock, clocks,
                                     COUNTOF(clocks));
  if (run->error == HAL_OK)
    run->error = jh_verify_add_group(run->result, "storage", storage, stored,
                                     COUNTOF(stored));
}

static void check_ready(rp_ota_t *rp) {
  jh_verify_ota_run_t *run = &rp->run;
  jh_verify_ota_show(run, "waiting for WiFi and the OTA service");
  jh_verify_ota_wait(run, "WiFi and a running OTA service", is_ready, NULL);
  check_identity(rp);
  check_storage(rp, true);
  if (jh_verify_ota_going(run) && !clock_fits(run))
    jh_verify_ota_end_status(run, "unexpected automatic gSPI clock: ");
  add_ready(rp);
  rp->boots = value(run, KV_COUNT);
}

/* Look for the device again: it restarts between the uploads. */
static void find_device(rp_ota_t *rp) {
  jh_verify_ota_run_t *run = &rp->run;
  const jh_verify_ota_options_t *ota = run->ota;
  const uint32_t started = jh_verify_now(run->session);
  size_t count = 0;
  while (jh_verify_ota_going(run)) {
    const uint32_t elapsed = jh_verify_now(run->session) - started;
    if (elapsed >= ota->step_ms) {
      char text[160];
      (void)snprintf(text, sizeof text,
                     "expected one %s/%s OTA device, found %zu", ota->target,
                     rp->hostname, count);
      jh_verify_ota_end(run, text);
      return;
    }
    const uint32_t left = ota->step_ms - elapsed;
    const jh_ota_discovery_options_t query = {
        .host = ota->host,
        .timeout_ms = left < DISCOVERY_MS ? left : DISCOVERY_MS,
        .port = ota->port,
        .listen_port = ota->port};
    jh_verify_ota_discover(run, &query, rp->hostname, &count, &rp->device);
    if (count == 1)
      return;
    jh_verify_sleep(run->session, DISCOVERY_STEP_MS);
  }
}

static void confirm(rp_ota_t *rp) {
  jh_verify_ota_run_t *run = &rp->run;
  jh_verify_keyed_t answer;
  if (!jh_verify_ota_going(run))
    return;
  run->error = jh_verify_keyed_init(&answer);
  if (jh_verify_ota_query(run, "C", &confirm_keys, 1, &answer) &&
      jh_verify_keyed_value(&answer, 0, NULL) != HAL_OK) {
    jh_verify_ota_end(run, "the device did not confirm the trial: ");
    jh_verify_keyed_put(&run->result->message, &run->error, &confirm_keys,
                        &answer);
  }
  jh_verify_keyed_destroy(&answer);
}

/* Confirm a trial that an earlier run left. */
static void settle(rp_ota_t *rp) {
  jh_verify_ota_run_t *run = &rp->run;
  if (!jh_verify_ota_going(run))
    return;
  const int64_t state = value(run, STATE);
  if (state == HAL_OK && value(run, MODE) == JH_VERIFY_OTA_TRIAL) {
    confirm(rp);
    jh_verify_ota_wait(run, "a stable program", is_stable, NULL);
  } else if (state != HAL_OK && state != HAL_ENOENT)
    jh_verify_ota_end_status(run,
                             "the device starts with an invalid OTA state: ");
}

/* Write the containers of A and B, newer than what the device holds. */
static void package_images(rp_ota_t *rp) {
  static const char *const versions[] = {VERSION_A, VERSION_B};
  jh_verify_ota_run_t *run = &rp->run;
  const jh_verify_ota_options_t *ota = run->ota;
  const int64_t program = value(run, PROGRAM_GENERATION) + 1;
  const int64_t staging = value(run, STAGING_GENERATION) + 1;
  int64_t generation = program > staging ? program : staging;
  if (generation < FIRST_GENERATION)
    generation = FIRST_GENERATION;
  if (jh_verify_ota_going(run) && generation >= UINT32_MAX)
    jh_verify_ota_end_status(run, "no newer image generation is left: ");
  for (size_t i = 0; i < COUNTOF(versions) && jh_verify_ota_going(run); ++i) {
    jh_failure_t failure = {0};
    rp->generations[i] = (uint32_t)generation + (uint32_t)i;
    const hal_status_t status = ota->io->package(
        ota->binary, ota->images[i].path, ota->target, ota->program_offset,
        rp->generations[i], versions[i], &failure);
    if (status == HAL_ENOMEM)
      run->error = status;
    else if (status != HAL_OK) {
      jh_verify_ota_end(run, "cannot package an image: ");
      jh_put_span(&run->result->message, &run->error,
                  jh_string_span(&failure.message));
    }
    jh_failure_destroy(&failure);
  }
}

/* An upload the device refused must leave its state as it was before. */
static void check_unchanged(rp_ota_t *rp, const state_t *before,
                            const char *what) {
  jh_verify_ota_run_t *run = &rp->run;
  if (!jh_verify_ota_query(run, "S", run->keys, run->required, &run->status))
    return;
  const state_t after = state_of(run);
  if (!coexists(run)) {
    jh_verify_ota_end_status(run, "BLE, WiFi and MQTT stopped: ");
  } else if (!same_state(before, &after)) {
    jh_verify_ota_end(run, what);
    jh_put(&run->result->message, &run->error,
           " changed the OTA state: before=");
    put_state(run, before);
    jh_put(&run->result->message, &run->error, ", after=");
    put_state(run, &after);
  }
}

/* An upload of image A that the device must refuse with wanted. */
static void refuse_upload(rp_ota_t *rp, const char *password,
                          hal_status_t wanted, const char *group,
                          const char *what) {
  jh_verify_ota_run_t *run = &rp->run;
  const state_t before = state_of(run);
  const char *operation = "";
  find_device(rp);
  if (!jh_verify_ota_going(run))
    return;
  jh_verify_ota_show(run, what);
  const hal_status_t status = jh_verify_ota_upload(
      run, &run->ota->images[0], &rp->device, password, false, &operation);
  if (jh_verify_ota_going(run) && status != wanted) {
    jh_verify_ota_end(run, "the device did not refuse ");
    jh_put(&run->result->message, &run->error, what);
    jh_put(&run->result->message, &run->error, ": ");
    jh_verify_ota_put_status(run, status, operation);
  }
  check_unchanged(rp, &before, what);
  if (!jh_verify_ota_going(run))
    return;
  run->result->group = group;
  run->error = jh_verify_add_text(run->result, "status",
                                  jh_span(hal_status_to_string(status)));
  if (run->error == HAL_OK)
    run->error = jh_verify_add_flag(run->result, "stateUnchanged", true);
}

static void refuse_wrong_password(rp_ota_t *rp) {
  jb_string_t wrong = {0};
  if (!jh_verify_ota_wrong_password(&rp->run, &wrong))
    return;
  refuse_upload(rp, jb_string_data(&wrong), HAL_EAUTH, "wrongPassword",
                "an upload with a wrong password");
  jh_ota_clear_password(wrong.data, wrong.length);
  jb_string_destroy(&wrong);
}

/* Upload image index and wait until it runs as a trial. */
static void try_image(rp_ota_t *rp, size_t index, const char *version,
                      const char *group) {
  jh_verify_ota_run_t *run = &rp->run;
  const program_t trial = {JH_VERIFY_OTA_TRIAL, rp->generations[index],
                           version};
  const char *operation = "";
  char text[64];
  find_device(rp);
  if (!jh_verify_ota_going(run))
    return;
  (void)snprintf(text, sizeof text, "uploading %s", version);
  jh_verify_ota_show(run, text);
  const hal_status_t status =
      jh_verify_ota_upload(run, &run->ota->images[index], &rp->device,
                           run->ota->password, true, &operation);
  if (jh_verify_ota_going(run) && status != HAL_OK) {
    (void)snprintf(text, sizeof text, "the upload of %s failed: ", version);
    jh_verify_ota_end(run, text);
    jh_verify_ota_put_status(run, status, operation);
  }
  (void)snprintf(text, sizeof text, "the trial of %s", version);
  jh_verify_ota_wait(run, text, runs, &trial);
  check_storage(rp, false);
  add_state(rp, group);
}

static void keep_image_a(rp_ota_t *rp) {
  const program_t stable = {JH_VERIFY_OTA_STABLE, rp->generations[0],
                            VERSION_A};
  confirm(rp);
  jh_verify_ota_wait(&rp->run, "a stable " VERSION_A, runs, &stable);
  check_storage(rp, false);
  add_state(rp, "stableA");
}

static void restart(rp_ota_t *rp) {
  jh_verify_ota_run_t *run = &rp->run;
  if (!jh_verify_ota_going(run))
    return;
  /* The port may fail before the write returns: the board restarts. */
  if (jh_verify_write(run->session, "R", 1) == HAL_ENOMEM)
    run->error = HAL_ENOMEM;
  /* The watchdog resets the board 10 ms after R, before it answers again. */
  jh_verify_ota_reopen(run, JH_VERIFY_RECONNECT_PAUSE_MS);
  jh_verify_ota_wait(run, "a valid OTA state after a restart", is_booted, NULL);
  check_storage(rp, false);
}

/* Restart the unconfirmed trial of B until the device runs A again. */
static void roll_back(rp_ota_t *rp) {
  jh_verify_ota_run_t *run = &rp->run;
  const program_t program = {JH_VERIFY_OTA_STABLE, rp->generations[0],
                             VERSION_A};
  const int64_t limit = value(run, MAX) + 2;
  int64_t boots = 0;
  jh_verify_ota_show(run, "restarting the unconfirmed " VERSION_B);
  do {
    restart(rp);
    ++boots;
  } while (jh_verify_ota_going(run) && boots < limit &&
           value(run, MODE) != JH_VERIFY_OTA_STABLE);
  if (jh_verify_ota_going(run) &&
      (!runs(run, &program) ||
       value(run, STAGING_GENERATION) != rp->generations[1] ||
       !text_is(run, STAGING_VERSION, VERSION_B) ||
       value(run, KV_COUNT) <= rp->boots))
    jh_verify_ota_end_status(run, "automatic rollback failed: ");
  add_state(rp, "rolledBack");
  if (jh_verify_ota_going(run))
    run->error = jh_verify_add_number(run->result, "restarts", boots);
}

static void add_device(rp_ota_t *rp) {
  static const char *const fields[] = {"port", "slotSize", "generation",
                                       "bootMode"};
  jh_verify_ota_run_t *run = &rp->run;
  find_device(rp);
  if (!jh_verify_ota_going(run))
    return;
  const jh_ota_discovered_device_t *device = &rp->device;
  const int64_t values[] = {device->port, device->slot_size, device->generation,
                            device->boot_mode};
  run->error = jh_verify_add_group(run->result, "device", fields, values,
                                   COUNTOF(values));
  if (run->error == HAL_OK)
    run->error =
        jh_verify_add_text(run->result, "address", jh_span(device->address));
  if (run->error == HAL_OK)
    run->error =
        jh_verify_add_text(run->result, "hostname", jh_span(device->names));
}

static hal_status_t run_ota(jh_verify_session_t *session,
                            const jh_verify_options_t *options,
                            jh_verify_result_t *result) {
  rp_ota_t rp = {.options = options,
                 .hostname = strcmp(options->ota->target, "rp2040") == 0
                                 ? "jh-ota-rp2040"
                                 : "jh-ota-rp2350-arm"};
  jh_verify_ota_run_t *run = &rp.run;
  if (jh_verify_ota_start(run, session, options, result, &status_keys,
                          options->ota->coexistence ? COEX + 1 : REQUIRED) ==
      HAL_OK)
    check_ready(&rp);
  if (!options->ota->status_only) {
    settle(&rp);
    package_images(&rp);
    refuse_wrong_password(&rp);
    try_image(&rp, 0, VERSION_A, "trialA");
    keep_image_a(&rp);
    try_image(&rp, 1, VERSION_B, "trialB");
    refuse_upload(&rp, options->ota->password, HAL_ESTATE, "trialUpload",
                  "an upload during the trial");
    roll_back(&rp);
    add_device(&rp);
  }
  return jh_verify_ota_finish(run);
}

static const char *const runtimes[] = {"baremetal", "freertos", NULL};
/* Only the target of the assembly is needed. */
static const jh_verify_fact_t facts[] = {{false, {NULL}}};

const jh_verify_fixture_t jh_verify_rp_ota = {
    .name = "rp_ota",
    .accepted = JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_ROOT |
                JH_VERIFY_OPT_ASSEMBLY | JH_VERIFY_OPT_RUNTIME |
                JH_VERIFY_OPT_TIMEOUT | JH_VERIFY_OPT_RP_OTA,
    .required = JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_ROOT |
                JH_VERIFY_OPT_ASSEMBLY | JH_VERIFY_OPT_RUNTIME,
    .runtimes = runtimes,
    .timeout_ms = 60000u,
    .baud = 115200u,
    .wait_for_port = true,
    .facts = facts,
    .secrets = "ota_test_secrets.h",
    .run = run_ota,
};
