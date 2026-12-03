#include "jh_failure.h"
#include "jh_json_file.h"
#include "jh_python_repr.h"
#include "jh_serial.h"
#include <jb/json_tree.h>
#include <jb/unicode.h>
#include <jb/utf8.h>
#include <string.h>

static jb_string_t *text_field(jh_serial_expectation_t *e, size_t index) {
  jb_string_t *fields[] = {&e->manufacturer, &e->product,  &e->serial_number,
                           &e->interface,    &e->location, &e->by_id_hint};
  return fields[index];
}

hal_status_t jh_serial_expectation_init(jh_serial_expectation_t *expected) {
  memset(expected, 0, sizeof *expected);
  for (size_t i = 0; i < 6u; ++i) {
    const hal_status_t status =
        jb_string_init(text_field(expected, i), jb_heap_allocator());
    if (status != HAL_OK)
      return status;
  }
  return HAL_OK;
}

void jh_serial_expectation_destroy(jh_serial_expectation_t *expected) {
  for (size_t i = 0; i < 6u; ++i)
    jb_string_destroy(text_field(expected, i));
  memset(expected, 0, sizeof *expected);
}

bool jh_serial_expectation_configured(const jh_serial_expectation_t *e) {
  return jb_string_size(&e->manufacturer) || jb_string_size(&e->product) ||
         jb_string_size(&e->serial_number) || jb_string_size(&e->interface) ||
         jb_string_size(&e->location) || jb_string_size(&e->by_id_hint) ||
         e->has_vid || e->has_pid;
}

/* _optional_text(): str(value).strip(), or "" for null and absent members. */
static hal_status_t optional_text(jb_json_tree_view_t object, const char *key,
                                  jb_string_t *out) {
  jb_string_clear(out);
  jb_json_tree_view_t value = {0};
  if (!jh_json_member(object, key, &value) ||
      jh_json_type(value) == JB_JSON_NULL)
    return HAL_OK;
  jb_string_t text = {0};
  hal_status_t status = jb_string_init(&text, jb_heap_allocator());
  jb_json_span_t span = {0};
  if (status == HAL_OK && jh_json_type(value) == JB_JSON_STRING)
    status = jb_json_tree_text(value, &span);
  else if (status == HAL_OK) {
    status = jh_python_repr_json_append(&text, value);
    span = jh_string_span(&text);
  }
  jb_json_span_t stripped = span;
  if (status == HAL_OK && !jh_python_strip(span, &stripped))
    status = HAL_EPROTO;
  if (status == HAL_OK)
    status = jb_string_assign(out, stripped.data, stripped.length);
  jb_string_destroy(&text);
  return status;
}

/* _optional_usb_id(): int and bool values, or a decimal or hexadecimal
 * string; anything else is absent. */
static hal_status_t optional_usb_id(jb_json_tree_view_t object, const char *key,
                                    uint16_t *id, bool *has,
                                    jb_string_t *error) {
  *has = false;
  jb_json_tree_view_t value = {0};
  if (!jh_json_member(object, key, &value))
    return HAL_OK;
  const jb_json_type_t type = jh_json_type(value);
  bool negative = false;
  uint64_t parsed = 0;
  jb_json_span_t text = {0};
  if (type == JB_JSON_BOOL) {
    bool flag = false;
    (void)jb_json_tree_get_bool(value, &flag);
    parsed = flag ? 1u : 0u;
  } else if (type == JB_JSON_NUMBER) {
    if (jb_json_tree_text(value, &text) != HAL_OK)
      return HAL_EINVAL;
    /* json.loads makes a float of a fraction, an exponent or NaN/Infinity. */
    for (size_t i = 0; i < text.length; ++i)
      if (text.data[i] == '.' || text.data[i] == 'e' || text.data[i] == 'E' ||
          text.data[i] == 'N' || text.data[i] == 'I')
        return HAL_OK;
    if (!jh_python_int(text, 10, 0x10000u, &negative, &parsed))
      return HAL_EINVAL;
  } else if (type == JB_JSON_STRING) {
    jb_json_span_t raw = {0};
    if (jb_json_tree_text(value, &raw) != HAL_OK ||
        !jh_python_strip(raw, &text))
      return HAL_EINVAL;
    if (text.length == 0)
      return HAL_OK;
    bool ascii = true;
    size_t hex_letters = 0;
    for (size_t i = 0; i < text.length; ++i) {
      const char c = (char)(text.data[i] | 0x20);
      ascii = ascii && (unsigned char)text.data[i] < 0x80;
      hex_letters += c >= 'a' && c <= 'f';
    }
    const bool prefix =
        text.length >= 2 && text.data[0] == '0' && (text.data[1] | 0x20) == 'x';
    const unsigned base =
        prefix || text.length == 4 || hex_letters != 0 ? 16u : 10u;
    if (!ascii || !jh_python_int(text, base, 0x10000u, &negative, &parsed)) {
      (void)jb_string_assign(error, key, strlen(key));
      (void)jh_append(error,
                      " must be an integer or a USB hexadecimal identifier");
      return HAL_EINVAL;
    }
  } else {
    return HAL_OK;
  }
  if ((negative && parsed != 0) || parsed > 0xFFFFu) {
    (void)jb_string_assign(error, key, strlen(key));
    (void)jh_append(error, " must be in range 0..65535");
    return HAL_EINVAL;
  }
  *id = (uint16_t)parsed;
  *has = true;
  return HAL_OK;
}

hal_status_t jh_serial_expectation_parse(const char *text, size_t length,
                                         jh_serial_expectation_t *expected,
                                         jb_string_t *error) {
  static const char *const keys[] = {"usbManufacturer", "usbProduct",
                                     "usbSerialNumber", "usbInterface",
                                     "usbLocation",     "byIdHint"};
  jb_json_tree_t *tree = NULL;
  hal_status_t status =
      jh_json_loads_text((jb_json_span_t){text, length}, &tree);
  if (status != HAL_OK) {
    (void)jh_append(error, "invalid JSON");
    return status;
  }
  jb_json_tree_view_t root = {0};
  status = jb_json_tree_root(tree, &root);
  if (status == HAL_OK && jh_json_type(root) != JB_JSON_OBJECT) {
    (void)jh_append(error, "--identity-json must contain an object");
    status = HAL_ETYPE;
  }
  for (size_t i = 0; status == HAL_OK && i < COUNTOF(keys); ++i)
    status = optional_text(root, keys[i], text_field(expected, i));
  if (status == HAL_OK)
    status = optional_usb_id(root, "usbVid", &expected->vid, &expected->has_vid,
                             error);
  if (status == HAL_OK)
    status = optional_usb_id(root, "usbPid", &expected->pid, &expected->has_pid,
                             error);
  jb_json_tree_destroy(tree);
  return status;
}

hal_status_t jh_identity_normalize(const char *text, size_t length,
                                   jb_string_t *out) {
  jb_string_clear(out);
  for (size_t i = 0; i < length;) {
    uint32_t scalar = 0;
    size_t width = 0;
    if (jb_utf8_decode(text + i, length - i, &scalar, &width) != HAL_OK)
      return HAL_EPROTO;
    i += width;
    jb_unicode_properties_t properties = {0};
    if (jb_unicode_properties(scalar, &properties) != HAL_OK)
      return HAL_EPROTO;
    if (!properties.alphanumeric)
      continue;
    uint32_t lower[JB_UNICODE_CASE_MAX];
    size_t count = 0;
    hal_status_t status = jb_unicode_lower(scalar, lower, &count);
    for (size_t k = 0; status == HAL_OK && k < count; ++k) {
      char encoded[4];
      size_t used = 0;
      status = jb_utf8_encode(lower[k], encoded, sizeof encoded, &used);
      if (status == HAL_OK)
        status = jb_string_append(out, encoded, used);
    }
    if (status != HAL_OK)
      return status;
  }
  return HAL_OK;
}

static hal_status_t normalized(const jb_string_t *text, jb_string_t *out) {
  return jh_identity_normalize(jb_string_data(text), jb_string_size(text), out);
}

/* expected_normalized == actual_normalized or expected in actual, both
 * nonempty. */
static hal_status_t text_matches(const jb_string_t *wanted,
                                 const jb_string_t *actual, jb_string_t *a,
                                 jb_string_t *b, bool *matches) {
  hal_status_t status = normalized(wanted, a);
  if (status == HAL_OK)
    status = normalized(actual, b);
  *matches = status == HAL_OK && jb_string_size(a) != 0 &&
             jb_string_size(b) != 0 &&
             strstr(jb_string_data(b), jb_string_data(a)) != NULL;
  return status;
}

/* Whether hint occurs in a nonempty normalized haystack, and whether any
 * haystack is nonempty: _identity_haystacks(). */
static hal_status_t hint_search(const jh_serial_record_t *record,
                                const jb_string_t *hint, jb_string_t *scratch,
                                jb_string_t *joined, bool *found,
                                bool *any_haystack) {
  *found = false;
  *any_haystack = false;
  jb_string_clear(joined);
  hal_status_t status =
      jb_string_append(joined, jb_string_data(&record->manufacturer),
                       jb_string_size(&record->manufacturer));
  if (status == HAL_OK)
    status = jb_string_append(joined, " ", 1);
  if (status == HAL_OK)
    status = jb_string_append(joined, jb_string_data(&record->product),
                              jb_string_size(&record->product));
  const jb_string_t *values[] = {
      &record->manufacturer,  &record->product,           &record->interface,
      &record->serial_number, &record->location,          &record->hwid,
      &record->description,   &record->platform_identity, joined};
  const size_t aliases = jb_vector_size(&record->aliases);
  for (size_t i = 0; status == HAL_OK && i < COUNTOF(values) + aliases; ++i) {
    const jb_string_t *value =
        i < COUNTOF(values)
            ? values[i]
            : jb_vector_const_at(&record->aliases, i - COUNTOF(values));
    status = normalized(value, scratch);
    if (status != HAL_OK || jb_string_size(scratch) == 0)
      continue;
    *any_haystack = true;
    if (jb_string_size(hint) != 0 &&
        strstr(jb_string_data(scratch), jb_string_data(hint)) != NULL)
      *found = true;
  }
  return status;
}

static void add(uint8_t *list, size_t *count, jh_identity_field_t field) {
  list[(*count)++] = (uint8_t)field;
}

hal_status_t jh_serial_match(const jh_serial_record_t *record,
                             const jh_serial_expectation_t *expected,
                             jh_serial_match_t *match) {
  memset(match, 0, sizeof *match);
  match->status = JH_IDENTITY_NOT_CONFIGURED;
  if (!jh_serial_expectation_configured(expected))
    return HAL_OK;
  const struct {
    jh_identity_field_t field;
    const jb_string_t *wanted, *actual;
    unsigned weight;
  } texts[] = {
      {JH_IDENTITY_MANUFACTURER, &expected->manufacturer, &record->manufacturer,
       25},
      {JH_IDENTITY_PRODUCT, &expected->product, &record->product, 40},
      {JH_IDENTITY_SERIAL_NUMBER, &expected->serial_number,
       &record->serial_number, 100},
      {JH_IDENTITY_INTERFACE, &expected->interface, &record->interface, 15},
      {JH_IDENTITY_LOCATION, &expected->location, &record->location, 10},
  };
  jb_string_t a = {0}, b = {0}, c = {0};
  hal_status_t status = jb_string_init(&a, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&b, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&c, jb_heap_allocator());
  for (size_t i = 0; status == HAL_OK && i < COUNTOF(texts); ++i) {
    if (jb_string_size(texts[i].wanted) == 0)
      continue;
    bool matches = false;
    if (jb_string_size(texts[i].actual) == 0) {
      add(match->missing, &match->missing_count, texts[i].field);
    } else if ((status = text_matches(texts[i].wanted, texts[i].actual, &a, &b,
                                      &matches)) == HAL_OK &&
               matches) {
      add(match->matched, &match->matched_count, texts[i].field);
      match->score += texts[i].weight;
    } else if (status == HAL_OK) {
      add(match->mismatched, &match->mismatched_count, texts[i].field);
    }
  }
  const struct {
    jh_identity_field_t field;
    bool wanted_set, actual_set;
    uint16_t wanted, actual;
  } ids[] = {
      {JH_IDENTITY_VID, expected->has_vid, record->has_vid, expected->vid,
       record->vid},
      {JH_IDENTITY_PID, expected->has_pid, record->has_pid, expected->pid,
       record->pid},
  };
  for (size_t i = 0; status == HAL_OK && i < COUNTOF(ids); ++i) {
    if (!ids[i].wanted_set)
      continue;
    if (!ids[i].actual_set) {
      add(match->missing, &match->missing_count, ids[i].field);
    } else if (ids[i].wanted == ids[i].actual) {
      add(match->matched, &match->matched_count, ids[i].field);
      match->score += 30;
    } else {
      add(match->mismatched, &match->mismatched_count, ids[i].field);
    }
  }
  bool hint_matched = false, any_haystack = false;
  if (status == HAL_OK && jb_string_size(&expected->by_id_hint) != 0) {
    status = normalized(&expected->by_id_hint, &a);
    if (status == HAL_OK)
      status = hint_search(record, &a, &b, &c, &hint_matched, &any_haystack);
    if (status == HAL_OK && hint_matched) {
      add(match->matched, &match->matched_count, JH_IDENTITY_BY_ID_HINT);
      match->score += 20;
    }
  }
  const bool required = jb_string_size(&expected->manufacturer) ||
                        jb_string_size(&expected->product) ||
                        jb_string_size(&expected->serial_number) ||
                        jb_string_size(&expected->interface) ||
                        jb_string_size(&expected->location) ||
                        expected->has_vid || expected->has_pid;
  if (status == HAL_OK && !required &&
      jb_string_size(&expected->by_id_hint) != 0 && !hint_matched) {
    if (any_haystack)
      add(match->mismatched, &match->mismatched_count, JH_IDENTITY_BY_ID_HINT);
    else
      add(match->missing, &match->missing_count, JH_IDENTITY_BY_ID_HINT);
  }
  if (status == HAL_OK) {
    bool product_equal = false;
    if (record->platform == JH_SERIAL_WINDOWS && match->missing_count == 1 &&
        match->missing[0] == JH_IDENTITY_MANUFACTURER) {
      bool product = false, vid = false, pid = false;
      for (size_t i = 0; i < match->matched_count; ++i) {
        product = product || match->matched[i] == JH_IDENTITY_PRODUCT;
        vid = vid || match->matched[i] == JH_IDENTITY_VID;
        pid = pid || match->matched[i] == JH_IDENTITY_PID;
      }
      if (product && vid && pid) {
        status = normalized(&expected->product, &a);
        if (status == HAL_OK)
          status = normalized(&record->product, &b);
        product_equal = status == HAL_OK &&
                        strcmp(jb_string_data(&a), jb_string_data(&b)) == 0;
      }
    }
    match->status = match->mismatched_count ? JH_IDENTITY_MISMATCH
                    : product_equal         ? JH_IDENTITY_VERIFIED
                    : match->missing_count  ? JH_IDENTITY_MISSING_METADATA
                                            : JH_IDENTITY_VERIFIED;
  }
  jb_string_destroy(&a);
  jb_string_destroy(&b);
  jb_string_destroy(&c);
  return status;
}

hal_status_t jh_serial_matches_identity(const jh_serial_record_t *record,
                                        const jb_vector_t *tokens,
                                        const jh_serial_expectation_t *expected,
                                        bool *matches) {
  *matches = false;
  if (expected != NULL && jh_serial_expectation_configured(expected)) {
    jh_serial_match_t match;
    const hal_status_t status = jh_serial_match(record, expected, &match);
    *matches = status == HAL_OK && match.status == JH_IDENTITY_VERIFIED;
    return status;
  }
  jb_string_t joined = {0}, identity = {0};
  hal_status_t status = jb_string_init(&joined, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&identity, jb_heap_allocator());
  const jb_string_t *fields[] = {&record->description, &record->manufacturer,
                                 &record->product, &record->interface,
                                 &record->hwid};
  for (size_t i = 0; status == HAL_OK && i < COUNTOF(fields); ++i) {
    if (i != 0)
      status = jb_string_append(&joined, " ", 1);
    if (status == HAL_OK)
      status = jb_string_append(&joined, jb_string_data(fields[i]),
                                jb_string_size(fields[i]));
  }
  if (status == HAL_OK)
    status = normalized(&joined, &identity);
  const size_t count = tokens != NULL ? jb_vector_size(tokens) : 0;
  for (size_t i = 0; status == HAL_OK && jb_string_size(&identity) != 0 &&
                     !*matches && i < count;
       ++i) {
    const jb_string_t *token = jh_list_at(tokens, i);
    *matches = jb_string_size(token) != 0 &&
               strstr(jb_string_data(&identity), jb_string_data(token)) != NULL;
  }
  jb_string_destroy(&joined);
  jb_string_destroy(&identity);
  return status;
}

const char *jh_identity_status_name(jh_identity_status_t status) {
  switch (status) {
  case JH_IDENTITY_VERIFIED:
    return "verified";
  case JH_IDENTITY_MISMATCH:
    return "mismatch";
  case JH_IDENTITY_MISSING_METADATA:
    return "missing-metadata";
  default:
    return "not-configured";
  }
}

const char *jh_identity_field_name(jh_identity_field_t field) {
  static const char *const names[] = {
      "manufacturer", "product", "serialNumber", "interface",
      "location",     "vid",     "pid",          "byIdHint"};
  return (size_t)field < COUNTOF(names) ? names[field] : "";
}

hal_status_t jh_serial_match_reason(const jh_serial_match_t *match,
                                    jb_string_t *out) {
  jb_string_clear(out);
  const uint8_t *list = NULL;
  size_t count = 0;
  const char *prefix = "no USB identity configured";
  if (match->status == JH_IDENTITY_VERIFIED) {
    prefix = "matched ";
    list = match->matched;
    count = match->matched_count;
  } else if (match->status == JH_IDENTITY_MISSING_METADATA) {
    prefix = "missing ";
    list = match->missing;
    count = match->missing_count;
  } else if (match->status == JH_IDENTITY_MISMATCH) {
    prefix = "mismatched ";
    list = match->mismatched;
    count = match->mismatched_count;
  }
  hal_status_t status = jh_append(out, prefix);
  for (size_t i = 0; status == HAL_OK && i < count; ++i) {
    if (i != 0)
      status = jh_append(out, ", ");
    if (status == HAL_OK)
      status = jh_append(out, jh_identity_field_name(list[i]));
  }
  return status;
}
