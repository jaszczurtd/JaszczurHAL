/* tests/hardware/esp32s3_ota: OTA updates with raw ESP-IDF applications. The
 * board starts with a confirmed image A. It must refuse wrong, replayed and
 * foreign proofs of the password, a file system image, a wrong MD5, bytes that
 * are no application, an announcement larger than the slot and an upload that
 * stops halfway. Then image B runs as a trial, refuses another upload, rolls
 * back without a confirmation, stays with one, and image A returns. A failed
 * check does not end the run unless the next steps build on it. */
#include "jh_verify_ota.h"
#include <jb/array.h>
#include <stdio.h>
#include <string.h>

#define PREFIX "JH_ESP32_OTA "
#define HOSTNAME "jh-ota-esp32s3"
#define DISCOVERY_MS 2000u
/* A device that waits for the end of the stream instead of noticing it gives
 * up after its receive timeout of 5 s. */
#define GIVE_UP_MS 2000u
#define IDLE_MS 10000u
#define RESTART_MS 2000u
#define JUNK_BYTES 65536u
/* The answer of the first authentication protocol, with digests of the right
 * length. */
#define LEGACY_PROOF                                                           \
  "200 00112233445566778899aabbccddeeff ffeeddccbbaa99887766554433221100\n"

enum { IMAGE, IP, WIFI, OTA, MODE, FIELDS };
static const char *const names[] = {"image", "ip", "wifi", "ota", "mode"};
static const jh_verify_keys_t status_keys = {
    .prefix = PREFIX,
    .names = names,
    .count = COUNTOF(names),
    .integers = (1u << WIFI) | (1u << OTA) | (1u << MODE)};
static const char *const confirm_names[] = {"confirm"};
static const jh_verify_keys_t confirm_keys = {
    .prefix = PREFIX, .names = confirm_names, .count = 1};
static const char *const restart_names[] = {"restarting"};
static const jh_verify_keys_t restart_keys = {
    .prefix = PREFIX, .names = restart_names, .count = 1, .integers = 1u};

typedef struct {
  jh_verify_ota_run_t run;
  jh_ota_discovered_device_t device;
  char captured[JH_VERIFY_OTA_PROOF_SIZE]; /* A proof the device accepted. */
} esp_ota_t;

/* How an exchange ended, with the time the device then took to answer again
 * when the host ended it. */
typedef struct {
  hal_status_t status;
  jh_verify_ota_outcome_t outcome;
  bool idle;
  uint32_t idle_ms;
} attempt_t;

static bool runs(const jh_verify_ota_run_t *run, const void *context) {
  return jh_verify_ota_value(run, WIFI) == 1 &&
         jh_verify_ota_value(run, OTA) == 1 &&
         jh_verify_keyed_text_is(&run->status, IMAGE, jh_span(context));
}

/* Record a check with its detail and go on after a failure. */
static void check(esp_ota_t *esp, const char *name, bool passed,
                  jb_json_span_t detail) {
  jh_verify_ota_run_t *run = &esp->run;
  jb_string_t *out = &run->result->message;
  if (!jh_verify_ota_going(run))
    return;
  jh_verify_ota_show(run, name);
  run->error = jh_verify_add_text(run->result, name, detail);
  if (passed)
    return;
  jh_verify_problem(run->result, &run->error);
  jh_put(out, &run->error, name);
  jh_put(out, &run->error, ": ");
  jh_put_span(out, &run->error, detail);
}

/* A check of the last status, after introduction in its detail. */
static void check_after(esp_ota_t *esp, const char *name, bool passed,
                        const char *introduction) {
  jh_verify_ota_run_t *run = &esp->run;
  jb_string_t text = {0};
  if (!jh_verify_ota_going(run))
    return;
  run->error = jb_string_init(&text, jb_heap_allocator());
  jh_put(&text, &run->error, introduction);
  jh_verify_keyed_put(&text, &run->error, run->keys, &run->status);
  check(esp, name, passed, jh_string_span(&text));
  jb_string_destroy(&text);
}

static void check_status(esp_ota_t *esp, const char *name, bool passed) {
  check_after(esp, name, passed, "");
}

static bool in_mode(const esp_ota_t *esp, int64_t mode) {
  return jh_verify_ota_value(&esp->run, MODE) == mode;
}

static void wait_for_image(esp_ota_t *esp, const char *image) {
  char state[16];
  (void)snprintf(state, sizeof state, "image %s", image);
  jh_verify_ota_wait(&esp->run, state, runs, image);
}

static void start(esp_ota_t *esp) {
  wait_for_image(esp, "A");
  check_status(esp, "start_image_a", in_mode(esp, JH_VERIFY_OTA_STABLE));
}

/* Find the device at the address it reports; every later step needs it. */
static void discover(esp_ota_t *esp) {
  jh_verify_ota_run_t *run = &esp->run;
  if (!jh_verify_ota_going(run))
    return;
  char host[sizeof esp->device.address] = "";
  jb_json_span_t address = {0};
  (void)jh_verify_keyed_value(&run->status, IP, &address);
  if (address.length < sizeof host)
    memcpy(host, address.data, address.length);
  const jh_ota_discovery_options_t query = {.host = host,
                                            .timeout_ms = DISCOVERY_MS,
                                            .port = run->ota->port,
                                            .listen_port = run->ota->port};
  size_t count = 0;
  jh_verify_ota_discover(run, &query, HOSTNAME, &count, &esp->device);
  const jh_ota_discovered_device_t *device = &esp->device;
  char text[160];
  (void)snprintf(text, sizeof text,
                 "%zu devices, address=%s slot=%lu bootMode=%u", count,
                 device->address, (unsigned long)device->slot_size,
                 (unsigned)device->boot_mode);
  const bool passed = count == 1 && device->boot_mode == JH_VERIFY_OTA_STABLE &&
                      device->slot_size >= run->ota->images[1].size;
  check(esp, "discovery", passed, jh_span(text));
  run->ended = run->ended || !passed;
}

/* Wait until the device answers a discovery again: it does so only without an
 * exchange. */
static void wait_idle(esp_ota_t *esp, attempt_t *attempt) {
  jh_verify_ota_run_t *run = &esp->run;
  const uint32_t started = jh_verify_now(run->session);
  const jh_ota_discovery_options_t query = {.host = esp->device.address,
                                            .timeout_ms = IDLE_MS,
                                            .port = esp->device.port,
                                            .listen_port = run->ota->port,
                                            .first = true};
  jh_ota_discovered_device_t device;
  size_t count = 0;
  jh_verify_ota_discover(run, &query, HOSTNAME, &count, &device);
  attempt->idle = count != 0;
  attempt->idle_ms = jh_verify_now(run->session) - started;
}

/* Take the exchange with the device, again while it ignores the invitation.
 * Without an image, that of B is sent. */
static attempt_t attempt(esp_ota_t *esp, jh_verify_ota_exchange_t exchange) {
  jh_verify_ota_run_t *run = &esp->run;
  attempt_t made = {.status = HAL_NONE};
  if (!jh_verify_ota_going(run))
    return made;
  exchange.options.host = esp->device.address;
  exchange.options.port = esp->device.port;
  exchange.options.listen_port = run->ota->port;
  if (exchange.options.password == NULL)
    exchange.options.password = run->ota->password;
  const uint32_t started = jh_verify_now(run->session);
  do
    made.status = run->ota->io->exchange(&exchange, &made.outcome);
  while (made.status == HAL_ETIMEOUT &&
         made.outcome.step == JH_VERIFY_OTA_INVITE &&
         jh_verify_ota_retry(run, started));
  if (made.status == HAL_ENOMEM)
    run->error = made.status;
  if (made.status == HAL_OK && exchange.bytes < exchange.length)
    wait_idle(esp, &made);
  return made;
}

/* An exchange with image B. */
static jh_verify_ota_exchange_t with_b(const esp_ota_t *esp) {
  const jh_verify_ota_image_t *image = &esp->run.ota->images[1];
  return (jh_verify_ota_exchange_t){
      .image = image->data, .length = image->size, .bytes = image->size};
}

static void put_attempt(jb_string_t *out, hal_status_t *status,
                        const attempt_t *made) {
  if (made->status != HAL_OK) {
    jh_put(out, status, hal_status_to_string(made->status));
    jh_put(out, status, ": ");
    jh_put(out, status, made->outcome.operation);
  } else if (made->outcome.step == JH_VERIFY_OTA_CONFIRM) {
    jh_put(out, status, "accepted");
  } else {
    jh_put(out, status, "stopped after ");
    jh_put_int64(out, status, (int64_t)made->outcome.acknowledged);
    jh_put(out, status,
           made->idle ? " bytes, idle after " : " bytes, never idle");
    if (made->idle) {
      jh_put_int64(out, status, made->idle_ms);
      jh_put(out, status, " ms");
    }
  }
}

/* A run that has ended made no attempt, so there is no outcome to describe. */
static void check_attempt(esp_ota_t *esp, const char *name, bool passed,
                          const attempt_t *made) {
  jh_verify_ota_run_t *run = &esp->run;
  jb_string_t text = {0};
  if (!jh_verify_ota_going(run))
    return;
  run->error = jb_string_init(&text, jb_heap_allocator());
  put_attempt(&text, &run->error, made);
  check(esp, name, passed, jh_string_span(&text));
  jb_string_destroy(&text);
}

/* The device answered the proof with status. */
static bool answered(const attempt_t *made, hal_status_t status) {
  return made->status == status && made->outcome.step == JH_VERIFY_OTA_PROVE;
}

/* The device ended the transfer instead of confirming it. A malformed
 * acknowledgement or a silent device is no refusal. */
static bool ended(const attempt_t *made) {
  if (made->status == HAL_OK || made->status == HAL_ETIMEOUT)
    return false;
  if (made->outcome.step == JH_VERIFY_OTA_TRANSFER)
    return made->status != HAL_EPROTO || made->outcome.closed;
  return made->outcome.step == JH_VERIFY_OTA_CONFIRM;
}

static bool gave_up(const attempt_t *made) {
  return made->status == HAL_OK && made->idle && made->idle_ms < GIVE_UP_MS;
}

static void refuse_wrong_password(esp_ota_t *esp) {
  jh_verify_ota_run_t *run = &esp->run;
  jb_string_t wrong = {0};
  if (!jh_verify_ota_wrong_password(run, &wrong))
    return;
  jh_verify_ota_exchange_t exchange = with_b(esp);
  exchange.options.password = jb_string_data(&wrong);
  const attempt_t made = attempt(esp, exchange);
  check_attempt(esp, "wrong_password", answered(&made, HAL_EAUTH), &made);
  jh_ota_clear_password(wrong.data, wrong.length);
  jb_string_destroy(&wrong);
}

/* The host ends an accepted upload before its first byte. The proof of that
 * exchange is replayed next. */
static void abort_upload(esp_ota_t *esp) {
  jh_verify_ota_exchange_t exchange = with_b(esp);
  exchange.bytes = 0;
  const attempt_t made = attempt(esp, exchange);
  memcpy(esp->captured, made.outcome.proof, sizeof esp->captured);
  check_attempt(esp, "abort_closes_at_once", gave_up(&made), &made);
}

static void refuse_proof(esp_ota_t *esp, const char *name, const char *proof) {
  jh_verify_ota_exchange_t exchange = with_b(esp);
  exchange.proof = proof;
  const attempt_t made = attempt(esp, exchange);
  check_attempt(esp, name, answered(&made, HAL_EAUTH), &made);
}

/* A proof from another socket gets no answer. The device goes on waiting for
 * the one it invited and ignores the next invitations until it gives up. */
static void ignore_foreign_proof(esp_ota_t *esp) {
  jh_verify_ota_exchange_t exchange = with_b(esp);
  exchange.foreign = true;
  const attempt_t made = attempt(esp, exchange);
  check_attempt(esp, "foreign_source_auth", answered(&made, HAL_ETIMEOUT),
                &made);
}

/* Announcements the device must refuse before the transfer. */
static void refuse_announcements(esp_ota_t *esp) {
  jh_verify_ota_exchange_t files = with_b(esp), large = files;
  files.command = 100;
  const attempt_t other = attempt(esp, files);
  check_attempt(esp, "filesystem_command", answered(&other, HAL_ESTATE),
                &other);
  large.size = esp->device.slot_size + 1u;
  const attempt_t oversized = attempt(esp, large);
  check_attempt(esp, "oversized", answered(&oversized, HAL_ESTATE), &oversized);
}

static void refuse_transfers(esp_ota_t *esp) {
  static const char zeros[] = "00000000000000000000000000000000";
  jh_verify_ota_run_t *run = &esp->run;
  jh_verify_ota_exchange_t exchange = with_b(esp);
  exchange.md5 = zeros;
  const attempt_t changed = attempt(esp, exchange);
  check_attempt(esp, "md5_mismatch", ended(&changed), &changed);

  jb_vector_t junk = {0};
  if (!jh_verify_ota_going(run))
    return;
  run->error = jb_vector_init(&junk, 1, jb_heap_allocator());
  if (run->error == HAL_OK)
    run->error = jb_vector_resize(&junk, JUNK_BYTES);
  if (run->error == HAL_OK) {
    /* The first byte is 29, not the 0xE9 of an application. */
    jh_verify_pattern(jb_vector_data(&junk), JUNK_BYTES, 1);
    const attempt_t made =
        attempt(esp, (jh_verify_ota_exchange_t){.image = jb_vector_data(&junk),
                                                .length = JUNK_BYTES,
                                                .bytes = JUNK_BYTES});
    check_attempt(esp, "not_an_application", ended(&made), &made);
  }
  jb_vector_destroy(&junk);
}

static void interrupt_transfer(esp_ota_t *esp) {
  jh_verify_ota_exchange_t exchange = with_b(esp);
  exchange.bytes = exchange.length / 2u;
  const attempt_t made = attempt(esp, exchange);
  check_attempt(esp, "interrupted", gave_up(&made), &made);
}

/* Upload image index. The next steps build on an upload that must pass. */
static void upload(esp_ota_t *esp, const char *name, size_t index,
                   hal_status_t wanted) {
  jh_verify_ota_run_t *run = &esp->run;
  const char *operation = "";
  if (!jh_verify_ota_going(run))
    return;
  const hal_status_t status =
      jh_verify_ota_upload(run, &run->ota->images[index], &esp->device,
                           run->ota->password, false, &operation);
  char text[160];
  (void)snprintf(text, sizeof text, "%s%s%s", hal_status_to_string(status),
                 status == HAL_OK ? "" : ": ",
                 status == HAL_OK ? "" : operation);
  check(esp, name, status == wanted, jh_span(text));
  run->ended = run->ended || (status != wanted && wanted == HAL_OK);
}

/* Whether the device answered command with keys. The answer goes to out. */
static bool answer(esp_ota_t *esp, const char *command,
                   const jh_verify_keys_t *keys, char *out, size_t size) {
  jh_verify_ota_run_t *run = &esp->run;
  jh_verify_keyed_t fields;
  jb_json_span_t text = {0};
  if (!jh_verify_ota_going(run))
    return false;
  run->error = jh_verify_keyed_init(&fields);
  const bool answered =
      jh_verify_ota_query(run, command, keys, keys->count, &fields);
  if (answered)
    (void)jh_verify_keyed_value(&fields, 0, &text);
  (void)snprintf(out, size, "%.*s", (int)text.length,
                 text.length != 0 ? text.data : "");
  jh_verify_keyed_destroy(&fields);
  return answered;
}

static void restart(esp_ota_t *esp, const char *image) {
  char restarting[8];
  if (answer(esp, "R", &restart_keys, restarting, sizeof restarting))
    jh_verify_ota_reopen(&esp->run, RESTART_MS);
  wait_for_image(esp, image);
}

/* Confirm the trial of image, which must then be stable. */
static void confirm(esp_ota_t *esp, const char *name, const char *image) {
  char status[32], text[48];
  wait_for_image(esp, image);
  if (!answer(esp, "C", &confirm_keys, status, sizeof status))
    return;
  wait_for_image(esp, image);
  (void)snprintf(text, sizeof text, "%s, then ", status);
  check_after(esp, name,
              strcmp(status, "HAL_OK") == 0 &&
                  in_mode(esp, JH_VERIFY_OTA_STABLE),
              text);
}

static void refuse_faults(esp_ota_t *esp) {
  refuse_wrong_password(esp);
  abort_upload(esp);
  refuse_proof(esp, "replayed_auth", esp->captured);
  ignore_foreign_proof(esp);
  refuse_proof(esp, "auth_downgrade", LEGACY_PROOF);
  refuse_announcements(esp);
  refuse_transfers(esp);
  interrupt_transfer(esp);
  wait_for_image(esp, "A");
  check_status(esp, "faults_keep_image_a", in_mode(esp, JH_VERIFY_OTA_STABLE));
}

static void update(esp_ota_t *esp) {
  upload(esp, "upload_b", 1, HAL_OK);
  wait_for_image(esp, "B");
  check_status(esp, "trial_b", in_mode(esp, JH_VERIFY_OTA_TRIAL));
  upload(esp, "trial_refuses_upload", 0, HAL_ESTATE);
  restart(esp, "A");
  check_status(esp, "rollback_to_a", in_mode(esp, JH_VERIFY_OTA_STABLE));
  upload(esp, "upload_b_again", 1, HAL_OK);
  confirm(esp, "confirm_b", "B");
  restart(esp, "B");
  check_status(esp, "confirmed_b_persists", in_mode(esp, JH_VERIFY_OTA_STABLE));
  upload(esp, "upload_a", 0, HAL_OK);
  confirm(esp, "return_to_a", "A");
}

static hal_status_t run_ota(jh_verify_session_t *session,
                            const jh_verify_options_t *options,
                            jh_verify_result_t *result) {
  esp_ota_t esp = {.captured = ""};
  if (jh_verify_ota_start(&esp.run, session, options, result, &status_keys,
                          FIELDS) == HAL_OK) {
    start(&esp);
    discover(&esp);
    refuse_faults(&esp);
    update(&esp);
  }
  return jh_verify_ota_finish(&esp.run);
}

const jh_verify_fixture_t jh_verify_esp32s3_ota = {
    .name = "esp32s3_ota",
    .accepted = JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_ROOT |
                JH_VERIFY_OPT_TIMEOUT | JH_VERIFY_OPT_IMAGES,
    .required = JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_ROOT,
    .timeout_ms = 60000u,
    .baud = 115200u,
    .keep_lines_low = true,
    .wait_for_port = true,
    .secrets = "ota_test_config.h",
    .run = run_ota,
};
