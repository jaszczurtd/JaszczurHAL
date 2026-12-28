#include "jh_verify.h"
#include "jh_failure.h"
#include "jh_python_repr.h"
#include <jb/array.h>
#include <stdio.h>
#include <string.h>

static const jh_verify_fixture_t *const fixtures[] = {
    &jh_verify_esp32s3_adc_scan,
    &jh_verify_esp32s3_phase1,
    &jh_verify_esp32s3_phase2,
    &jh_verify_flash_transaction,
    &jh_verify_freertos_smp,
    &jh_verify_gpio_irq_context,
    &jh_verify_kv_power_loss,
    &jh_verify_storage,
    &jh_verify_usb_cdc_echo,
    &jh_verify_usb_multicore,
    &jh_verify_stm32_fdcan_canhat,
    &jh_verify_stm32_storage_scan,
    &jh_verify_stm32_uart,
    &jh_verify_lora_sx1262_pair,
    &jh_verify_lora_sx1262_commands,
    &jh_verify_bluetooth_gamepad,
    &jh_verify_bluetooth_stream,
    &jh_verify_bluetooth_stream_commands,
    &jh_verify_rp_ota,
    &jh_verify_esp32s3_ota,
    &jh_verify_esp32s3_network,
};

const jh_verify_fixture_t *jh_verify_find(const char *name) {
  for (size_t i = 0; i < COUNTOF(fixtures); ++i)
    if (strcmp(fixtures[i]->name, name) == 0)
      return fixtures[i];
  return NULL;
}

const jh_verify_fixture_t *jh_verify_at(size_t index) {
  return index < COUNTOF(fixtures) ? fixtures[index] : NULL;
}

hal_status_t jh_verify_result_init(jh_verify_result_t *result) {
  memset(result, 0, sizeof *result);
  const hal_status_t status =
      jb_string_init(&result->message, jb_heap_allocator());
  return status != HAL_OK
             ? status
             : jb_vector_init(&result->fields, sizeof(jh_verify_field_t),
                              jb_heap_allocator());
}

void jh_verify_result_destroy(jh_verify_result_t *result) {
  for (size_t i = 0; i < jb_vector_size(&result->fields); ++i) {
    jh_verify_field_t *field = jb_vector_at(&result->fields, i);
    if (field->is_text)
      jb_string_destroy(&field->text);
  }
  jb_vector_destroy(&result->fields);
  jb_string_destroy(&result->message);
}

hal_status_t jh_verify_add_number(jh_verify_result_t *result, const char *name,
                                  int64_t value) {
  const jh_verify_field_t field = {
      .name = name, .group = result->group, .number = value};
  return jb_vector_append(&result->fields, &field, 1);
}

hal_status_t jh_verify_add_flag(jh_verify_result_t *result, const char *name,
                                bool value) {
  const jh_verify_field_t field = {
      .name = name, .group = result->group, .is_flag = true, .number = value};
  return jb_vector_append(&result->fields, &field, 1);
}

hal_status_t jh_verify_add_text(jh_verify_result_t *result, const char *name,
                                jb_json_span_t value) {
  jh_verify_field_t field = {
      .name = name, .group = result->group, .is_text = true};
  hal_status_t status = jb_string_init(&field.text, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_python_decode(value, false, &field.text);
  if (status == HAL_OK)
    status = jb_vector_append(&result->fields, &field, 1);
  if (status != HAL_OK)
    jb_string_destroy(&field.text);
  return status;
}

hal_status_t jh_verify_add_lines(jh_verify_result_t *result, const char *name,
                                 const jb_vector_t *lines) {
  jh_verify_field_t field = {
      .name = name, .group = result->group, .is_text = true, .is_lines = true};
  hal_status_t status = jb_string_init(&field.text, jb_heap_allocator());
  for (size_t i = 0; i < jb_vector_size(lines); ++i) {
    if (i != 0)
      jh_put(&field.text, &status, "\n");
    jh_put_span(&field.text, &status,
                jh_string_span(jb_vector_const_at(lines, i)));
  }
  if (status == HAL_OK)
    status = jb_vector_append(&result->fields, &field, 1);
  if (status != HAL_OK)
    jb_string_destroy(&field.text);
  return status;
}

hal_status_t jh_verify_add_integers(jh_verify_result_t *result,
                                    const char *name, const int64_t *values,
                                    size_t count) {
  jh_verify_field_t field = {.name = name,
                             .group = result->group,
                             .is_text = true,
                             .is_lines = true,
                             .is_integers = true};
  hal_status_t status = jb_string_init(&field.text, jb_heap_allocator());
  for (size_t i = 0; i < count; ++i) {
    if (i != 0)
      jh_put(&field.text, &status, "\n");
    jh_put_int64(&field.text, &status, values[i]);
  }
  if (status == HAL_OK)
    status = jb_vector_append(&result->fields, &field, 1);
  if (status != HAL_OK)
    jb_string_destroy(&field.text);
  return status;
}

hal_status_t jh_verify_add_group(jh_verify_result_t *result, const char *name,
                                 const char *const *names,
                                 const int64_t *values, size_t count) {
  result->group = name;
  hal_status_t status = HAL_OK;
  for (size_t i = 0; i < count && status == HAL_OK; ++i)
    status = jh_verify_add_number(result, names[i], values[i]);
  return status;
}

hal_status_t jh_verify_fail(jh_verify_result_t *result, const char *text) {
  result->outcome = JH_VERIFY_FAIL;
  return jb_string_append(&result->message, text, strlen(text));
}

void jh_verify_problem(jh_verify_result_t *result, hal_status_t *status) {
  if (result->outcome == JH_VERIFY_FAIL)
    jh_put(&result->message, status, "; ");
  result->outcome = JH_VERIFY_FAIL;
}

void jh_verify_problems(jh_verify_result_t *result, hal_status_t *status,
                        const char *prefix, const jb_vector_t *list) {
  for (size_t i = 0; i < jb_vector_size(list); ++i) {
    jh_verify_problem(result, status);
    jh_put(&result->message, status, prefix);
    jh_put_span(&result->message, status, jh_string_span(jh_list_at(list, i)));
  }
}

hal_status_t jh_verify_stop(jh_verify_result_t *result, hal_status_t status,
                            const char *text) {
  const hal_status_t assigned =
      jb_string_assign(&result->message, text, strlen(text));
  return assigned != HAL_OK ? assigned : status;
}

hal_status_t jh_verify_fail_bytes(jh_verify_result_t *result, const char *text,
                                  jb_json_span_t bytes) {
  const hal_status_t status = jh_verify_fail(result, text);
  return status != HAL_OK
             ? status
             : jh_python_bytes_repr_append(&result->message, bytes);
}

hal_status_t jh_verify_expect_line(jh_verify_session_t *session,
                                   uint32_t timeout_ms, jb_string_t *line,
                                   jh_verify_result_t *result) {
  const hal_status_t status = jh_verify_read_line(
      session, jh_verify_now(session), timeout_ms, JH_VERIFY_LINE_LIMIT, line);
  if (status != HAL_ETIMEOUT && status != HAL_EOVERFLOW)
    return status;
  const hal_status_t reason = jh_verify_read_error(
      status, line, JH_VERIFY_LINE_LIMIT, &result->message);
  return reason != HAL_OK ? reason : status;
}

jb_json_span_t jh_verify_next_line(jb_json_span_t text, size_t *at) {
  const char *begin = text.data + *at;
  const char *feed = memchr(begin, '\n', text.length - *at);
  const size_t length =
      feed != NULL ? (size_t)(feed - begin) : text.length - *at;
  *at += length + 1u;
  return (jb_json_span_t){begin, length};
}

bool jh_verify_search(jb_json_span_t text, const char *needle, size_t *at) {
  const size_t length = strlen(needle);
  for (size_t i = 0; i + length <= text.length; ++i)
    if (memcmp(text.data + i, needle, length) == 0) {
      if (at != NULL)
        *at = i;
      return true;
    }
  return false;
}

jb_json_span_t jh_verify_trim(const jb_string_t *line) {
  const char *data = jb_string_data(line);
  size_t begin = 0, end = jb_string_size(line);
  if (end != 0 && data[end - 1] == '\n')
    --end;
  while (begin < end && data[begin] == '\r')
    ++begin;
  while (end > begin && data[end - 1] == '\r')
    --end;
  return (jb_json_span_t){data + begin, end - begin};
}

hal_status_t jh_verify_recent_init(jh_verify_recent_t *recent, size_t limit) {
  recent->limit = limit;
  return jb_vector_init(&recent->lines, sizeof(jb_string_t),
                        jb_heap_allocator());
}

void jh_verify_recent_destroy(jh_verify_recent_t *recent) {
  for (size_t i = 0; i < jb_vector_size(&recent->lines); ++i)
    jb_string_destroy(jb_vector_at(&recent->lines, i));
  jb_vector_destroy(&recent->lines);
}

hal_status_t jh_verify_recent_add(jh_verify_recent_t *recent,
                                  jb_json_span_t line) {
  jb_string_t text = {0};
  hal_status_t status = jb_string_init(&text, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_python_decode(line, false, &text);
  if (status == HAL_OK && jb_vector_size(&recent->lines) >= recent->limit) {
    jb_string_destroy(jb_vector_at(&recent->lines, 0));
    status = jb_vector_erase(&recent->lines, 0, 1);
  }
  if (status == HAL_OK)
    status = jb_vector_append(&recent->lines, &text, 1);
  if (status != HAL_OK)
    jb_string_destroy(&text);
  return status;
}

void jh_verify_recent_put(jb_string_t *out, hal_status_t *status,
                          const jh_verify_recent_t *recent, size_t count) {
  const size_t size = jb_vector_size(&recent->lines);
  const size_t first = size > count ? size - count : 0;
  jh_put(out, status, "[");
  for (size_t i = first; i < size; ++i) {
    if (i != first)
      jh_put(out, status, ", ");
    if (*status == HAL_OK)
      *status = jh_python_repr_append(
          out, jh_string_span(jb_vector_const_at(&recent->lines, i)));
  }
  jh_put(out, status, "]");
}

hal_status_t jh_verify_watch(jh_verify_session_t *session, uint32_t started_ms,
                             uint32_t timeout_ms,
                             const jh_verify_watch_t *watch,
                             jb_string_t *line) {
  for (;;) {
    hal_status_t status = jh_verify_read_line_busy(
        session, started_ms, timeout_ms, JH_VERIFY_LINE_LIMIT, watch->idle,
        watch->idle_context, line);
    if (status == HAL_OK) {
      bool done = false;
      status = watch->take(watch->context, line, &done);
      if (status != HAL_OK || done)
        return status;
    } else if (status == HAL_EOVERFLOW)
      continue;
    else if (!watch->reopen || status == HAL_ETIMEOUT || status == HAL_ENOMEM)
      return status;
    else if ((status = jh_verify_reopen(session, started_ms, timeout_ms)) !=
             HAL_OK)
      return status;
  }
}

bool jh_verify_passing(hal_status_t status, const jh_verify_result_t *result) {
  return status == HAL_OK && result->outcome == JH_VERIFY_PASS;
}

hal_status_t jh_verify_drop_stale(jh_verify_session_t *session,
                                  jh_verify_result_t *result) {
  const hal_status_t status = jh_verify_discard_input(session);
  if (status != HAL_EOVERFLOW)
    return status;
  char text[96];
  (void)snprintf(text, sizeof text,
                 "the device kept sending after %u stale bytes were dropped",
                 JH_VERIFY_DISCARD_LIMIT);
  const hal_status_t reason = jh_append(&result->message, text);
  return reason != HAL_OK ? reason : status;
}

hal_status_t jh_verify_send(jh_verify_session_t *session, const char *request,
                            jh_verify_result_t *result) {
  const hal_status_t status = jh_verify_drop_stale(session, result);
  return status != HAL_OK ? status
                          : jh_verify_write(session, request, strlen(request));
}

hal_status_t jh_verify_command(jh_verify_session_t *session,
                               const char *request, uint32_t timeout_ms,
                               jb_string_t *line, jh_verify_result_t *result) {
  const hal_status_t status = jh_verify_send(session, request, result);
  return status != HAL_OK
             ? status
             : jh_verify_expect_line(session, timeout_ms, line, result);
}

hal_status_t jh_verify_parse(const jh_verify_report_t *report,
                             const jb_string_t *line, const char *invalid,
                             jb_json_span_t *groups, int64_t *values,
                             jh_verify_result_t *result) {
  bool matched = false;
  const jb_json_span_t text = jh_string_span(line);
  const hal_status_t status =
      jh_verify_match_report(report, text, groups, values, &matched);
  return status != HAL_OK || matched
             ? status
             : jh_verify_fail_bytes(result, invalid, text);
}

void jh_verify_put_items(jb_string_t *out, hal_status_t *status,
                         const char *const *names, const int64_t *values,
                         size_t count) {
  for (size_t i = 0; i < count; ++i) {
    jh_put(out, status, i > 0 ? ", '" : "'");
    jh_put(out, status, names[i]);
    jh_put(out, status, "': ");
    jh_put_int64(out, status, values[i]);
  }
}

void jh_verify_put_text_items(jb_string_t *out, hal_status_t *status,
                              const char *const *names,
                              const jb_json_span_t *texts, size_t count) {
  for (size_t i = 0; i < count; ++i) {
    jh_put(out, status, i > 0 ? ", '" : "'");
    jh_put(out, status, names[i]);
    jh_put(out, status, "': ");
    if (*status == HAL_OK)
      *status = jh_python_repr_append(out, texts[i]);
  }
}

hal_status_t jh_verify_fail_dict(jh_verify_result_t *result, const char *text,
                                 const char *const *names,
                                 const int64_t *values, size_t count) {
  hal_status_t status = jh_verify_fail(result, text);
  jh_put(&result->message, &status, "{");
  jh_verify_put_items(&result->message, &status, names, values, count);
  jh_put(&result->message, &status, "}");
  return status;
}

hal_status_t jh_verify_fail_mismatch(jh_verify_result_t *result,
                                     const char *what, const char *const *names,
                                     const int64_t *expected,
                                     const int64_t *got, size_t count) {
  jb_string_t *out = &result->message;
  hal_status_t status = jh_verify_fail(result, what);
  jh_put(out, &status, ": expected {");
  jh_verify_put_items(out, &status, names, expected, count);
  jh_put(out, &status, "}, got {");
  jh_verify_put_items(out, &status, names, got, count);
  jh_put(out, &status, "}");
  return status;
}
