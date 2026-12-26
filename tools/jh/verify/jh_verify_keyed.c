/* Reports of key=value tokens, as the ESP32-S3 fixtures print them, parsed
 * as parse_report() of their former Python verifiers. */
#include "jh_failure.h"
#include "jh_python_repr.h"
#include "jh_verify.h"
#include <jb/unicode.h>
#include <jb/utf8.h>
#include <stdlib.h>
#include <string.h>

hal_status_t jh_verify_keyed_init(jh_verify_keyed_t *report) {
  memset(report, 0, sizeof *report);
  const hal_status_t status =
      jb_string_init(&report->text, jb_heap_allocator());
  return status != HAL_OK
             ? status
             : jb_vector_init(&report->items, sizeof(jh_verify_item_t),
                              jb_heap_allocator());
}

void jh_verify_keyed_destroy(jh_verify_keyed_t *report) {
  jb_vector_destroy(&report->items);
  jb_string_destroy(&report->text);
}

/* The bytes of the character at of valid UTF-8 text; space tells whether
 * str.isspace() accepts it. */
static size_t character(jb_json_span_t text, size_t at, bool *space) {
  uint32_t scalar = 0;
  size_t used = 1;
  jb_unicode_properties_t properties = {0};
  *space = jb_utf8_decode(text.data + at, text.length - at, &scalar, &used) ==
               HAL_OK &&
           jb_unicode_properties(scalar, &properties) == HAL_OK &&
           properties.whitespace;
  return used != 0 ? used : 1;
}

static bool same(jb_json_span_t a, jb_json_span_t b) {
  return a.length == b.length && memcmp(a.data, b.data, a.length) == 0;
}

static size_t index_of(const jh_verify_keys_t *keys, jb_json_span_t key) {
  size_t i = 0;
  while (i < keys->count && !same(key, jh_span(keys->names[i])))
    ++i;
  return i;
}

static bool is_integer(const jh_verify_keys_t *keys, size_t index) {
  return index < keys->count && ((keys->integers >> index) & 1u) != 0;
}

bool jh_verify_int(jb_json_span_t text, int64_t *out) {
  bool negative = false;
  uint64_t magnitude = 0;
  const uint64_t limit = (uint64_t)INT64_MAX;
  if (!jh_python_int(text, 10, limit + 1u, &negative, &magnitude))
    return false;
  if (magnitude > limit)
    *out = negative ? INT64_MIN : INT64_MAX;
  else
    *out = negative ? -(int64_t)magnitude : (int64_t)magnitude;
  return true;
}

/* report[key] = value of one key=value token; valid is false where the
 * Python parser gave up on the line. */
static hal_status_t take_token(const jh_verify_keys_t *keys,
                               jb_json_span_t token, jh_verify_keyed_t *report,
                               bool *valid) {
  const char *equal = memchr(token.data, '=', token.length);
  *valid = false;
  if (equal == NULL || equal == token.data ||
      (equal + 1 == token.data + token.length && !keys->empty_values))
    return HAL_OK;
  const size_t key_length = (size_t)(equal - token.data);
  jh_verify_item_t item = {
      .key = {token.data, key_length},
      .value = {equal + 1, token.length - key_length - 1u}};
  item.index = index_of(keys, item.key);
  if (is_integer(keys, item.index) && !jh_verify_int(item.value, &item.number))
    return HAL_OK;
  *valid = true;
  for (size_t i = 0; i < jb_vector_size(&report->items); ++i) {
    jh_verify_item_t *earlier = jb_vector_at(&report->items, i);
    if (same(earlier->key, item.key)) {
      *earlier = item;
      return HAL_OK;
    }
  }
  return jb_vector_append(&report->items, &item, 1);
}

/* The whitespace-separated tokens of text. */
static hal_status_t take_tokens(const jh_verify_keys_t *keys,
                                jb_json_span_t text, jh_verify_keyed_t *report,
                                bool *matched) {
  bool space = false, valid = true;
  hal_status_t status = HAL_OK;
  for (size_t at = 0; at < text.length && status == HAL_OK && valid;) {
    size_t end = at;
    for (size_t used = 0; end < text.length; end += used) {
      used = character(text, end, &space);
      if (space)
        break;
    }
    if (end == at)
      at += character(text, at, &space);
    else {
      status = take_token(keys, (jb_json_span_t){text.data + at, end - at},
                          report, &valid);
      at = end;
    }
  }
  *matched = status == HAL_OK && valid;
  return status;
}

hal_status_t jh_verify_keyed_parse(const jh_verify_keys_t *keys,
                                   jb_json_span_t line,
                                   jh_verify_keyed_t *report, bool *matched) {
  *matched = false;
  jb_vector_clear(&report->items);
  const hal_status_t status = jh_python_decode(line, false, &report->text);
  jb_json_span_t text = {0};
  size_t at = 0;
  if (status != HAL_OK ||
      !jh_python_strip(jh_string_span(&report->text), &text) ||
      !jh_verify_search(text, keys->prefix, &at))
    return status;
  at += strlen(keys->prefix);
  return take_tokens(keys, (jb_json_span_t){text.data + at, text.length - at},
                     report, matched);
}

bool jh_verify_keyed_complete(const jh_verify_keys_t *keys,
                              const jh_verify_keyed_t *report) {
  if (jb_vector_size(&report->items) != keys->count)
    return false;
  for (size_t i = 0; i < jb_vector_size(&report->items); ++i) {
    const jh_verify_item_t *item = jb_vector_const_at(&report->items, i);
    if (item->index >= keys->count)
      return false;
  }
  return true;
}

static const jh_verify_item_t *find(const jh_verify_keyed_t *report,
                                    size_t index) {
  for (size_t i = 0; i < jb_vector_size(&report->items); ++i) {
    const jh_verify_item_t *item = jb_vector_const_at(&report->items, i);
    if (item->index == index)
      return item;
  }
  return NULL;
}

bool jh_verify_keyed_holds(const jh_verify_keyed_t *report, size_t count) {
  size_t held = 0;
  while (held < count && find(report, held) != NULL)
    ++held;
  return held == count;
}

int64_t jh_verify_keyed_value(const jh_verify_keyed_t *report, size_t index,
                              jb_json_span_t *text) {
  const jh_verify_item_t *item = find(report, index);
  if (text != NULL)
    *text = item != NULL ? item->value : (jb_json_span_t){"", 0};
  return item != NULL ? item->number : 0;
}

static void put_repr(jb_string_t *out, hal_status_t *status,
                     jb_json_span_t text) {
  if (*status == HAL_OK)
    *status = jh_python_repr_append(out, text);
}

void jh_verify_keyed_put(jb_string_t *out, hal_status_t *status,
                         const jh_verify_keys_t *keys,
                         const jh_verify_keyed_t *report) {
  jh_put(out, status, "{");
  for (size_t i = 0; i < jb_vector_size(&report->items); ++i) {
    const jh_verify_item_t *item = jb_vector_const_at(&report->items, i);
    if (i != 0)
      jh_put(out, status, ", ");
    put_repr(out, status, item->key);
    jh_put(out, status, ": ");
    if (is_integer(keys, item->index))
      jh_put_int64(out, status, item->number);
    else
      put_repr(out, status, item->value);
  }
  jh_put(out, status, "}");
}

static int compare_keys(const void *a, const void *b) {
  const jb_json_span_t *x = a, *y = b;
  const size_t shorter = x->length < y->length ? x->length : y->length;
  const int order = memcmp(x->data, y->data, shorter);
  if (order != 0)
    return order;
  return x->length < y->length ? -1 : x->length > y->length;
}

/* Append the spans of keys sorted as a Python list of str. */
static void put_sorted(jb_string_t *out, hal_status_t *status,
                       jb_vector_t *keys) {
  const size_t count = jb_vector_size(keys);
  if (*status == HAL_OK && count != 0)
    qsort(jb_vector_data(keys), count, sizeof(jb_json_span_t), compare_keys);
  jh_put(out, status, "[");
  for (size_t i = 0; i < count; ++i) {
    if (i != 0)
      jh_put(out, status, ", ");
    put_repr(out, status, *(const jb_json_span_t *)jb_vector_const_at(keys, i));
  }
  jh_put(out, status, "]");
}

void jh_verify_keyed_put_keys(jb_string_t *out, hal_status_t *status,
                              const jh_verify_keyed_t *report) {
  jb_vector_t keys = {0};
  if (*status == HAL_OK)
    *status =
        jb_vector_init(&keys, sizeof(jb_json_span_t), jb_heap_allocator());
  for (size_t i = 0; i < jb_vector_size(&report->items) && *status == HAL_OK;
       ++i) {
    const jh_verify_item_t *item = jb_vector_const_at(&report->items, i);
    *status = jb_vector_append(&keys, &item->key, 1);
  }
  put_sorted(out, status, &keys);
  jb_vector_destroy(&keys);
}

void jh_verify_keyed_put_names(jb_string_t *out, hal_status_t *status,
                               const jh_verify_keys_t *keys) {
  jb_vector_t names = {0};
  if (*status == HAL_OK)
    *status =
        jb_vector_init(&names, sizeof(jb_json_span_t), jb_heap_allocator());
  for (size_t i = 0; i < keys->count && *status == HAL_OK; ++i) {
    const jb_json_span_t name = jh_span(keys->names[i]);
    *status = jb_vector_append(&names, &name, 1);
  }
  put_sorted(out, status, &names);
  jb_vector_destroy(&names);
}

hal_status_t jh_verify_keyed_fail(jh_verify_result_t *result, const char *text,
                                  const jh_verify_keys_t *keys,
                                  const jh_verify_keyed_t *report) {
  hal_status_t status = jh_verify_fail(result, text);
  jh_verify_keyed_put(&result->message, &status, keys, report);
  return status;
}

hal_status_t jh_verify_keyed_add(jh_verify_result_t *result,
                                 const jh_verify_keys_t *keys,
                                 const jh_verify_keyed_t *report) {
  hal_status_t status = HAL_OK;
  for (size_t i = 0; i < keys->count && status == HAL_OK; ++i) {
    jb_json_span_t text = {0};
    const int64_t number = jh_verify_keyed_value(report, i, &text);
    status = is_integer(keys, i)
                 ? jh_verify_add_number(result, keys->names[i], number)
                 : jh_verify_add_text(result, keys->names[i], text);
  }
  return status;
}

bool jh_verify_keyed_text_is(const jh_verify_keyed_t *report, size_t index,
                             jb_json_span_t wanted) {
  jb_json_span_t text = {0};
  (void)jh_verify_keyed_value(report, index, &text);
  return same(text, wanted);
}

typedef struct {
  const jh_verify_keyed_wait_t *wait;
  jh_verify_keyed_t line, *last;
  bool seen, accepted;
} wait_probe_t;

static hal_status_t take_report(void *context, const jb_string_t *line,
                                bool *done) {
  wait_probe_t *probe = context;
  bool matched = false;
  const hal_status_t status = jh_verify_keyed_parse(
      probe->wait->keys, jh_string_span(line), &probe->line, &matched);
  if (status != HAL_OK || !matched)
    return status;
  const jh_verify_keyed_t earlier = *probe->last;
  *probe->last = probe->line;
  probe->line = earlier;
  probe->seen = true;
  *done = probe->accepted = probe->wait->accept(probe->last);
  return HAL_OK;
}

/* "no <prefix> report", the prefix without its trailing space. */
static hal_status_t no_report(const jh_verify_keys_t *keys,
                              jh_verify_result_t *result) {
  jb_json_span_t name = jh_span(keys->prefix);
  while (name.length != 0 && name.data[name.length - 1] == ' ')
    --name.length;
  hal_status_t status = HAL_OK;
  jh_put(&result->message, &status, "no ");
  jh_put_span(&result->message, &status, name);
  jh_put(&result->message, &status, " report");
  return status != HAL_OK ? status : HAL_ETIMEOUT;
}

hal_status_t jh_verify_keyed_wait(jh_verify_session_t *session,
                                  uint32_t timeout_ms,
                                  const jh_verify_keyed_wait_t *wait,
                                  jh_verify_keyed_t *last, bool *accepted,
                                  jh_verify_result_t *result) {
  wait_probe_t probe = {.wait = wait, .last = last};
  const jh_verify_watch_t watch = {.take = take_report,
                                   .context = &probe,
                                   .idle = wait->idle,
                                   .idle_context = wait->context,
                                   .reopen = true};
  jb_string_t line = {0};
  hal_status_t status = jh_verify_keyed_init(&probe.line);
  if (status == HAL_OK)
    status = jb_string_init(&line, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_verify_watch(session, jh_verify_now(session), timeout_ms,
                             &watch, &line);
  if (status == HAL_ETIMEOUT)
    status = probe.seen ? HAL_OK : no_report(wait->keys, result);
  *accepted = probe.accepted;
  jb_string_destroy(&line);
  jh_verify_keyed_destroy(&probe.line);
  return status;
}
