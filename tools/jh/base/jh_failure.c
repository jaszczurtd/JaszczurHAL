#include "jh_failure.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void jh_failure_init(jh_failure_t *failure) {
  const jh_failure_t empty = {.status = HAL_OK};
  *failure = empty;
  // Initialization only checks its arguments, which are valid here.
  (void)jb_string_init(&failure->message, jb_heap_allocator());
  (void)jb_string_init(&failure->code, jb_heap_allocator());
  (void)jb_string_init(&failure->source, jb_heap_allocator());
  (void)jb_string_init(&failure->pointer, jb_heap_allocator());
  (void)jb_string_init(&failure->detail, jb_heap_allocator());
  (void)jb_string_init(&failure->related, jb_heap_allocator());
  (void)jb_string_init(&failure->argument, jb_heap_allocator());
}

void jh_failure_destroy(jh_failure_t *failure) {
  const jh_failure_t empty = {.status = HAL_NONE};
  jb_string_destroy(&failure->message);
  jb_string_destroy(&failure->code);
  jb_string_destroy(&failure->source);
  jb_string_destroy(&failure->pointer);
  jb_string_destroy(&failure->detail);
  jb_string_destroy(&failure->related);
  jb_string_destroy(&failure->argument);
  *failure = empty;
}

hal_status_t jh_fail(jh_failure_t *failure, hal_status_t status, int exit_code,
                     const jb_json_span_t *parts, size_t count) {
  // Parts may quote the previous message: the new one is built aside.
  jb_string_t message = {0};
  hal_status_t stored = jb_string_init(&message, jb_heap_allocator());
  for (size_t index = 0; stored == HAL_OK && index < count; ++index)
    if (parts[index].length != 0)
      stored =
          jb_string_append(&message, parts[index].data, parts[index].length);
  if (stored != HAL_OK) {
    jb_string_destroy(&message);
    return jh_fail_storage(failure, stored);
  }
  jb_string_destroy(&failure->message);
  failure->message = message;
  jb_string_clear(&failure->code);
  jb_string_clear(&failure->source);
  jb_string_clear(&failure->pointer);
  jb_string_clear(&failure->detail);
  jb_string_clear(&failure->related);
  jb_string_clear(&failure->argument);
  failure->line = failure->column = 0;
  failure->status = status;
  failure->exit_code = status == HAL_ENOMEM ? 4 : exit_code;
  return status;
}

hal_status_t jh_fail_coded(jh_failure_t *failure, hal_status_t status,
                           int exit_code, const char *code,
                           jb_json_span_t source, const jb_json_span_t *parts,
                           size_t count) {
  // source and the parts may quote the record: everything is built aside.
  jb_string_t message = {0}, place = {0}, name = {0};
  hal_status_t stored = jb_string_init(&message, jb_heap_allocator());
  if (stored == HAL_OK)
    stored = jb_string_init(&place, jb_heap_allocator());
  if (stored == HAL_OK)
    stored = jb_string_init(&name, jb_heap_allocator());
  jh_put_span(&place, &stored, source);
  jh_put(&name, &stored, code);
  jh_put_span(&message, &stored, source);
  jh_put(&message, &stored, ": [");
  jh_put(&message, &stored, code);
  jh_put(&message, &stored, "] ");
  for (size_t index = 0; index < count; ++index)
    jh_put_span(&message, &stored, parts[index]);
  if (stored == HAL_OK) {
    jb_string_destroy(&failure->message);
    jb_string_destroy(&failure->code);
    jb_string_destroy(&failure->source);
    failure->message = message;
    failure->code = name;
    failure->source = place;
    jb_string_clear(&failure->pointer);
    jb_string_clear(&failure->detail);
    jb_string_clear(&failure->related);
    jb_string_clear(&failure->argument);
    failure->line = failure->column = 0;
    failure->status = status;
    failure->exit_code = status == HAL_ENOMEM ? 4 : exit_code;
    return status;
  }
  jb_string_destroy(&name);
  jb_string_destroy(&place);
  jb_string_destroy(&message);
  return jh_fail_storage(failure, stored);
}

hal_status_t jh_fail_pointer(jh_failure_t *failure, const char *code,
                             jb_json_span_t source, jb_json_span_t pointer,
                             const jb_json_span_t *parts, size_t count) {
  jh_failure_t next;
  jh_failure_init(&next);
  hal_status_t stored = HAL_OK;
  jh_put(&next.code, &stored, code);
  jh_put_span(&next.source, &stored, source);
  jh_put_span(&next.pointer, &stored, pointer);
  jh_put(&next.message, &stored, "[");
  jh_put(&next.message, &stored, code);
  jh_put(&next.message, &stored, "] ");
  jh_put_span(&next.message, &stored, source);
  jh_put(&next.message, &stored, ":");
  jh_put_span(&next.message, &stored,
              pointer.length == 0 ? jh_span("/") : pointer);
  jh_put(&next.message, &stored, ": ");
  for (size_t i = 0; i < count; ++i) {
    jh_put_span(&next.message, &stored, parts[i]);
    jh_put_span(&next.detail, &stored, parts[i]);
  }
  if (stored != HAL_OK) {
    jh_failure_destroy(&next);
    return jh_fail_storage(failure, stored);
  }
  next.status = HAL_ECONFIG;
  next.exit_code = 2;
  jh_failure_destroy(failure);
  *failure = next;
  return HAL_ECONFIG;
}

hal_status_t jh_fail_text(jh_failure_t *failure, hal_status_t status,
                          int exit_code, const char *message) {
  const jb_json_span_t part = jh_span(message);
  return jh_fail(failure, status, exit_code, &part, 1);
}

hal_status_t jh_fail_storage(jh_failure_t *failure, hal_status_t status) {
  if (status == HAL_OK)
    return HAL_OK;
  jb_string_clear(&failure->message);
  jb_string_clear(&failure->code);
  jb_string_clear(&failure->source);
  jb_string_clear(&failure->pointer);
  jb_string_clear(&failure->detail);
  jb_string_clear(&failure->related);
  jb_string_clear(&failure->argument);
  failure->line = failure->column = 0;
  failure->status = status;
  failure->exit_code = status == HAL_ENOMEM || status == HAL_EOVERFLOW ? 4 : 3;
  return status;
}

hal_status_t jh_fail_arguments(jh_failure_t *failure) {
  return failure == NULL ? HAL_EINVAL
                         : jh_fail_text(failure, HAL_EINVAL, 3,
                                        "missing required argument");
}

hal_status_t jh_require(jh_failure_t *failure, hal_status_t status,
                        int exit_code, const char *message) {
  return status == HAL_OK ? HAL_OK
                          : jh_fail_text(failure, status, exit_code, message);
}

jb_json_span_t jh_span(const char *text) {
  const jb_json_span_t result = {text, strlen(text)};
  return result;
}

bool jh_ascii_is_upper(char c) { return c >= 'A' && c <= 'Z'; }
bool jh_ascii_is_lower(char c) { return c >= 'a' && c <= 'z'; }
bool jh_ascii_is_digit(char c) { return c >= '0' && c <= '9'; }
char jh_ascii_to_upper(char c) {
  return jh_ascii_is_lower(c) ? (char)(c - 'a' + 'A') : c;
}

bool jh_span_equal(jb_json_span_t a, jb_json_span_t b) {
  return a.length == b.length &&
         (a.length == 0 || memcmp(a.data, b.data, a.length) == 0);
}

jb_json_span_t jh_string_span(const jb_string_t *text) {
  const jb_json_span_t span = {jb_string_data(text), jb_string_size(text)};
  return span;
}

hal_status_t jh_append(jb_string_t *out, const char *text) {
  return jb_string_append(out, text, strlen(text));
}

hal_status_t jh_append_span(jb_string_t *out, jb_json_span_t text) {
  return text.length == 0 ? HAL_OK
                          : jb_string_append(out, text.data, text.length);
}

void jh_put(jb_string_t *out, hal_status_t *status, const char *text) {
  if (*status == HAL_OK)
    *status = jh_append(out, text);
}

void jh_put_span(jb_string_t *out, hal_status_t *status, jb_json_span_t text) {
  if (*status == HAL_OK)
    *status = jh_append_span(out, text);
}

hal_status_t jh_join(jb_string_t *out, const jb_json_span_t *parts,
                     size_t count) {
  jb_string_clear(out);
  hal_status_t status = HAL_OK;
  for (size_t i = 0; i < count; ++i)
    jh_put_span(out, &status, parts[i]);
  return status;
}

hal_status_t jh_string_sink(void *user, const char *data, size_t length) {
  return jb_string_append(user, data, length);
}

void jh_put_int64(jb_string_t *out, hal_status_t *status, int64_t value) {
  char number[24];
  const int written = snprintf(number, sizeof number, "%" PRId64, value);
  if (*status == HAL_OK)
    *status = jb_string_append(out, number, (size_t)written);
}

int jh_span_compare(jb_json_span_t a, jb_json_span_t b) {
  const size_t shorter = a.length < b.length ? a.length : b.length;
  const int order = shorter == 0 ? 0 : memcmp(a.data, b.data, shorter);
  if (order != 0)
    return order;
  return a.length < b.length ? -1 : a.length > b.length ? 1 : 0;
}

int jh_hex_digit(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

jb_json_span_t jh_span_path_stem(jb_json_span_t path) {
  size_t begin = path.length;
  while (begin > 0 && path.data[begin - 1] != '/' &&
         path.data[begin - 1] != '\\')
    --begin;
  size_t end = path.length;
  for (size_t at = path.length; at > begin + 1; --at)
    if (path.data[at - 1] == '.') {
      end = at - 1;
      break;
    }
  const jb_json_span_t stem = {path.data + begin, end - begin};
  return stem;
}

hal_status_t jh_list_init(jb_vector_t *list) {
  return jb_vector_init(list, sizeof(jb_string_t), jb_heap_allocator());
}

const jb_string_t *jh_list_at(const jb_vector_t *list, size_t index) {
  return jb_vector_const_at(list, index);
}

hal_status_t jh_list_push(jb_vector_t *list, jb_json_span_t text) {
  return jh_list_push_parts(list, &text, 1);
}

hal_status_t jh_list_push_parts(jb_vector_t *list, const jb_json_span_t *parts,
                                size_t count) {
  jb_string_t item = {0};
  hal_status_t status = jb_string_init(&item, jb_heap_allocator());
  for (size_t i = 0; status == HAL_OK && i < count; ++i)
    if (parts[i].length != 0)
      status = jb_string_append(&item, parts[i].data, parts[i].length);
  if (status == HAL_OK)
    status = jb_vector_append(list, &item, 1);
  if (status != HAL_OK)
    jb_string_destroy(&item);
  return status;
}

static int compare_strings(const void *left, const void *right) {
  return jh_span_compare(jh_string_span(left), jh_string_span(right));
}

void jh_list_sort(jb_vector_t *list) {
  if (jb_vector_size(list) > 1)
    qsort(jb_vector_data(list), jb_vector_size(list), sizeof(jb_string_t),
          compare_strings);
}

bool jh_list_contains(const jb_vector_t *list, jb_json_span_t text) {
  for (size_t i = 0; i < jb_vector_size(list); ++i)
    if (jh_span_compare(jh_string_span(jh_list_at(list, i)), text) == 0)
      return true;
  return false;
}

hal_status_t jh_list_push_once(jb_vector_t *list, jb_json_span_t text) {
  return jh_list_contains(list, text) ? HAL_OK : jh_list_push(list, text);
}

void jh_list_destroy(jb_vector_t *list) {
  for (size_t i = 0; i < jb_vector_size(list); ++i)
    jb_string_destroy(jb_vector_at(list, i));
  jb_vector_destroy(list);
}
