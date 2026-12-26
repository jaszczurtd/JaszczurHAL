#include "jh_verify_ota.h"
#include "jh_rp_artifacts.h"
#include "jh_rp_ota_target.h"
#include <stdio.h>
#include <string.h>

/* The status is asked for this long after an answer, and a command is sent
 * again when it stays unanswered. */
#define STATUS_STEP_MS 250u
#define ASK_AGAIN_MS 1000u
/* How long a device may ignore the invitation of an upload. */
#define INVITE_MS 15000u

const jh_verify_ota_io_t jh_verify_ota_host = {
    .discover = jh_ota_discover,
    .upload = jh_ota_upload,
    .package = jh_rp_package_ota,
    .exchange = jh_verify_ota_exchange,
};

hal_status_t jh_verify_ota_password(jb_json_span_t header, jb_string_t *out,
                                    bool *found) {
  static const char pattern[] =
      "(?s)(?:.*?\\n)?[ \\t]*#[ \\t]*define[ \\t]+JH_OTA_TEST_PASSWORD[ \\t]+"
      "\"((?:[^\"\\\\\\r\\n]|\\\\[\"\\\\])+)\"[ \\t]*(?:\\r?\\n.*)?";
  jb_json_span_t text = {0};
  hal_status_t status = jh_verify_fullmatch(pattern, header, &text, 1, found);
  /* No reallocation may leave a copy of the password behind. */
  if (status == HAL_OK && *found)
    status = jb_string_reserve(out, text.length + 1u);
  jb_string_clear(out);
  for (size_t i = 0; status == HAL_OK && *found && i < text.length; ++i) {
    i += text.data[i] == '\\';
    status = jb_string_append(out, text.data + i, 1);
  }
  return status;
}

hal_status_t jh_verify_ota_offset(jb_json_span_t container, const char *target,
                                  uint32_t *offset) {
  jh_ota_image_manifest_t manifest;
  if (container.length < JH_OTA_IMAGE_HEADER_SIZE ||
      jh_ota_image_manifest_decode((const uint8_t *)container.data,
                                   &manifest) != HAL_OK)
    return HAL_EPROTO;
  *offset = manifest.program_offset;
  return manifest.target == jh_rp_ota_target(target) ? HAL_OK : HAL_ECONFIG;
}

hal_status_t jh_verify_ota_start(jh_verify_ota_run_t *run,
                                 jh_verify_session_t *session,
                                 const jh_verify_options_t *options,
                                 jh_verify_result_t *result,
                                 const jh_verify_keys_t *keys,
                                 size_t required) {
  *run = (jh_verify_ota_run_t){.session = session,
                               .ota = options->ota,
                               .result = result,
                               .prompt = options->prompt,
                               .keys = keys,
                               .required = required};
  run->error = jh_verify_keyed_init(&run->status);
  if (run->error == HAL_OK)
    run->error = jh_verify_keyed_init(&run->line);
  return run->error;
}

hal_status_t jh_verify_ota_finish(jh_verify_ota_run_t *run) {
  jh_verify_keyed_destroy(&run->status);
  jh_verify_keyed_destroy(&run->line);
  return run->error;
}

bool jh_verify_ota_going(const jh_verify_ota_run_t *run) {
  return run->error == HAL_OK && !run->ended;
}

void jh_verify_ota_end(jh_verify_ota_run_t *run, const char *text) {
  jh_verify_problem(run->result, &run->error);
  jh_put(&run->result->message, &run->error, text);
  run->ended = true;
}

void jh_verify_ota_end_status(jh_verify_ota_run_t *run, const char *text) {
  jh_verify_ota_end(run, text);
  jh_verify_keyed_put(&run->result->message, &run->error, run->keys,
                      &run->status);
}

/* End a run that cannot go on. The verdict stands when a check failed before.
 */
static void stop(jh_verify_ota_run_t *run, hal_status_t status,
                 const char *text) {
  if (status == HAL_ENOMEM)
    run->error = status;
  else if (run->result->outcome == JH_VERIFY_FAIL)
    jh_verify_ota_end(run, text);
  else
    run->error = jh_verify_stop(run->result, status, text);
}

void jh_verify_ota_show(const jh_verify_ota_run_t *run, const char *text) {
  if (run->prompt != NULL)
    run->prompt(text);
}

int64_t jh_verify_ota_value(const jh_verify_ota_run_t *run, size_t index) {
  return jh_verify_keyed_value(&run->status, index, NULL);
}

typedef struct {
  const char *command;
  bool asked;
  uint32_t asked_ms;
  const jh_verify_keys_t *keys;
  size_t required;
  jh_verify_keyed_t *line;
} question_t;

/* Send the command, now and then again, as a restarting device loses it. The
 * first time drops what the device sent before. */
static hal_status_t ask_again(jh_verify_session_t *session, void *context) {
  question_t *question = context;
  const uint32_t now = jh_verify_now(session);
  if (question->asked && now - question->asked_ms < ASK_AGAIN_MS)
    return HAL_OK;
  hal_status_t status =
      question->asked ? HAL_OK : jh_verify_discard_input(session);
  if (status == HAL_OK)
    status = jh_verify_write_repeated(session, question->command);
  question->asked = status == HAL_OK;
  question->asked_ms = now;
  return status;
}

static hal_status_t take_answer(void *context, const jb_string_t *line,
                                bool *done) {
  question_t *question = context;
  bool matched = false;
  const hal_status_t status = jh_verify_keyed_parse(
      question->keys, jh_string_span(line), question->line, &matched);
  *done = status == HAL_OK && matched &&
          jh_verify_keyed_holds(question->line, question->required);
  return status;
}

hal_status_t jh_verify_ota_ask(jh_verify_ota_run_t *run, const char *command,
                               const jh_verify_keys_t *keys, size_t required,
                               uint32_t timeout_ms, jh_verify_keyed_t *answer) {
  question_t question = {.command = command,
                         .keys = keys,
                         .required = required,
                         .line = &run->line};
  const jh_verify_watch_t watch = {.take = take_answer,
                                   .context = &question,
                                   .idle = ask_again,
                                   .idle_context = &question,
                                   .reopen = true};
  jb_string_t line = {0};
  hal_status_t status = jb_string_init(&line, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_verify_watch(run->session, jh_verify_now(run->session),
                             timeout_ms, &watch, &line);
  if (status == HAL_OK) {
    const jh_verify_keyed_t earlier = *answer;
    *answer = run->line;
    run->line = earlier;
  }
  jb_string_destroy(&line);
  return status;
}

bool jh_verify_ota_query(jh_verify_ota_run_t *run, const char *command,
                         const jh_verify_keys_t *keys, size_t required,
                         jh_verify_keyed_t *answer) {
  if (!jh_verify_ota_going(run))
    return false;
  const hal_status_t status = jh_verify_ota_ask(run, command, keys, required,
                                                run->ota->step_ms, answer);
  if (status != HAL_OK) {
    char text[48];
    (void)snprintf(text, sizeof text, "the device did not answer %s", command);
    stop(run, status, text);
  }
  return status == HAL_OK;
}

static void not_reached(jh_verify_ota_run_t *run, const char *state) {
  jh_verify_ota_end(run, "the device did not reach ");
  jb_string_t *out = &run->result->message;
  jh_put(out, &run->error, state);
  jh_put(out, &run->error, ": ");
  jh_verify_keyed_put(out, &run->error, run->keys, &run->status);
}

void jh_verify_ota_wait(jh_verify_ota_run_t *run, const char *state,
                        jh_verify_ota_reached_t reached, const void *context) {
  const uint32_t started = jh_verify_now(run->session);
  bool reported = false;
  while (jh_verify_ota_going(run)) {
    const uint32_t elapsed = jh_verify_now(run->session) - started;
    const hal_status_t status =
        elapsed < run->ota->step_ms
            ? jh_verify_ota_ask(run, "S", run->keys, run->required,
                                run->ota->step_ms - elapsed, &run->status)
            : HAL_ETIMEOUT;
    if (status == HAL_OK && reached(run, context))
      return;
    if (status == HAL_OK) {
      reported = true;
      jh_verify_sleep(run->session, STATUS_STEP_MS);
    } else if (status == HAL_ETIMEOUT && reported)
      not_reached(run, state);
    else
      stop(run, status, "the device did not answer S");
  }
}

void jh_verify_ota_reopen(jh_verify_ota_run_t *run, uint32_t pause_ms) {
  if (!jh_verify_ota_going(run))
    return;
  const hal_status_t status =
      jh_verify_reconnect_after(run->session, pause_ms, run->ota->step_ms);
  if (status != HAL_OK)
    stop(run, status, "the port did not come back after a restart");
}

void jh_verify_ota_discover(jh_verify_ota_run_t *run,
                            const jh_ota_discovery_options_t *query,
                            const char *hostname, size_t *count,
                            jh_ota_discovered_device_t *device) {
  jb_vector_t devices = {0};
  const char *operation = "";
  *count = 0;
  hal_status_t status = jb_vector_init(
      &devices, sizeof(jh_ota_discovered_device_t), jb_heap_allocator());
  if (status == HAL_OK)
    status = run->ota->io->discover(query, &devices, &operation);
  for (size_t i = 0; i < jb_vector_size(&devices); ++i) {
    const jh_ota_discovered_device_t *found = jb_vector_const_at(&devices, i);
    if (strcmp(found->names, hostname) == 0 &&
        strcmp(found->names + found->target_offset, run->ota->target) == 0) {
      ++*count;
      *device = *found;
    }
  }
  jb_vector_destroy(&devices);
  if (status != HAL_OK)
    stop(run, status, operation);
}

bool jh_verify_ota_retry(const jh_verify_ota_run_t *run, uint32_t started_ms) {
  return jh_verify_now(run->session) - started_ms < INVITE_MS;
}

hal_status_t jh_verify_ota_upload(jh_verify_ota_run_t *run,
                                  const jh_verify_ota_image_t *image,
                                  const jh_ota_discovered_device_t *device,
                                  const char *password, bool keep_signed,
                                  const char **operation) {
  const jh_ota_upload_options_t options = {
      .file = image->path,
      .target = run->ota->target,
      .host = device->address,
      .password = password,
      .sha256 = image->sha256,
      .output = keep_signed ? image->signed_path : NULL,
      .slot_size = device->slot_size,
      .port = device->port,
      .listen_port = run->ota->port};
  const uint32_t started = jh_verify_now(run->session);
  jh_ota_upload_result_t uploaded;
  hal_status_t status;
  do {
    uploaded = (jh_ota_upload_result_t){0};
    status = run->ota->io->upload(&options, &uploaded, operation);
  } while (status == HAL_ETIMEOUT && uploaded.unanswered &&
           jh_verify_ota_retry(run, started));
  if (status == HAL_ENOMEM)
    run->error = status;
  return status;
}

bool jh_verify_ota_wrong_password(jh_verify_ota_run_t *run,
                                  jb_string_t *wrong) {
  static const char prefix[] = "wrong-";
  if (!jh_verify_ota_going(run))
    return false;
  run->error = jb_string_init(wrong, jb_heap_allocator());
  if (run->error == HAL_OK)
    run->error =
        jb_string_reserve(wrong, sizeof prefix + strlen(run->ota->password));
  jh_put(wrong, &run->error, prefix);
  jh_put(wrong, &run->error, run->ota->password);
  return run->error == HAL_OK;
}

void jh_verify_ota_put_status(jh_verify_ota_run_t *run, hal_status_t status,
                              const char *operation) {
  jb_string_t *out = &run->result->message;
  jh_put(out, &run->error, hal_status_to_string(status));
  if (status != HAL_OK) {
    jh_put(out, &run->error, ": ");
    jh_put(out, &run->error, operation);
  }
}
