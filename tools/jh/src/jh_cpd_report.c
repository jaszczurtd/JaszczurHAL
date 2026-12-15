#include "jh_cpd_report.h"
#include <jb/utf8.h>
#include <string.h>

typedef struct {
  jb_json_span_t name, attributes;
  bool closing, solitary;
} xml_tag_t;

static jb_json_span_t local_name(jb_json_span_t name) {
  const char *colon = memchr(name.data, ':', name.length);
  return colon == NULL
             ? name
             : (jb_json_span_t){colon + 1,
                                name.length - (size_t)(colon + 1 - name.data)};
}

static bool named(jb_json_span_t name, const char *expected) {
  return jh_span_equal(local_name(name), jh_span(expected));
}

/* Element text is ignored. Attribute values and tag boundaries are still
 * parsed, so a `>` or `<` inside a quoted value cannot introduce an element. */
static bool next_tag(jh_esp_t *e, const char **cursor, xml_tag_t *tag,
                     bool allow_text) {
  const char *at = *cursor;
  for (;;) {
    const char *start = at;
    at = strchr(start, '<');
    if (!allow_text &&
        esp_strip((jb_json_span_t){start, at != NULL ? (size_t)(at - start)
                                                     : strlen(start)})
                .length != 0)
      return ESP_FAIL(e, jh_span("unexpected text in CPD XML report"));
    if (at == NULL)
      return false;
    const char *end = NULL;
    size_t skip = 0;
    if (strncmp(at, "<!--", 4) == 0) {
      end = strstr(at + 4, "-->");
      skip = 3;
    } else if (allow_text && strncmp(at, "<![CDATA[", 9) == 0) {
      end = strstr(at + 9, "]]>");
      skip = 3;
    } else if (strncmp(at, "<?", 2) == 0) {
      end = strstr(at + 2, "?>");
      skip = 2;
    } else if (at[1] == '!') {
      return ESP_FAIL(e, jh_span("unsupported declaration in CPD XML report"));
    } else {
      break;
    }
    if (end == NULL)
      return ESP_FAIL(
          e, jh_span("unclosed declaration or comment in CPD XML report"));
    at = end + skip;
  }
  ++at;
  tag->closing = *at == '/';
  if (tag->closing)
    ++at;
  tag->name = (jb_json_span_t){at, strcspn(at, " \t\r\n/>")};
  if (tag->name.length == 0 || memchr(at, '<', tag->name.length) != NULL)
    return ESP_FAIL(e, jh_span("invalid element name in CPD XML report"));
  at += tag->name.length;
  const char *attributes = at;
  char quote = '\0';
  for (; *at != '\0'; ++at) {
    if (quote != '\0') {
      if (*at == quote)
        quote = '\0';
    } else if (*at == '"' || *at == '\'') {
      quote = *at;
    } else if (*at == '>') {
      break;
    } else if (*at == '<') {
      return ESP_FAIL(e, jh_span("nested tag in CPD XML attribute list"));
    }
  }
  if (*at != '>')
    return ESP_FAIL(e, jh_span("unclosed element in CPD XML report"));
  tag->attributes =
      esp_strip((jb_json_span_t){attributes, (size_t)(at - attributes)});
  tag->solitary = tag->attributes.length != 0 &&
                  tag->attributes.data[tag->attributes.length - 1] == '/';
  if (tag->solitary)
    --tag->attributes.length;
  if (tag->closing && (tag->solitary || tag->attributes.length != 0))
    return ESP_FAIL(e, jh_span("unexpected attributes in CPD closing tag"));
  *cursor = at + 1;
  return true;
}

static jb_json_span_t attribute(jh_esp_t *e, xml_tag_t tag, const char *key) {
  const char *at = tag.attributes.data;
  const char *end = at + tag.attributes.length;
  jb_json_span_t found = {0};
  jb_json_span_t fields[32];
  size_t count = 0;
  while (at < end) {
    while (at < end && strchr(" \t\r\n", *at) != NULL)
      ++at;
    if (at == end)
      break;
    const char *name = at;
    while (at < end && strchr("= \t\r\n", *at) == NULL)
      ++at;
    const jb_json_span_t field = {name, (size_t)(at - name)};
    if (count == COUNTOF(fields))
      goto invalid;
    for (size_t i = 0; i < count; ++i)
      if (jh_span_equal(field, fields[i]))
        goto invalid;
    fields[count++] = field;
    while (at < end && strchr(" \t\r\n", *at) != NULL)
      ++at;
    if (at == end || field.length == 0 || *at++ != '=')
      goto invalid;
    while (at < end && strchr(" \t\r\n", *at) != NULL)
      ++at;
    if (at == end || (*at != '"' && *at != '\''))
      goto invalid;
    const char delimiter = *at++;
    const char *stop = memchr(at, delimiter, (size_t)(end - at));
    if (stop == NULL || memchr(at, '<', (size_t)(stop - at)) != NULL)
      goto invalid;
    if (jh_span_equal(field, jh_span(key)))
      found = (jb_json_span_t){at, (size_t)(stop - at)};
    at = stop + 1;
  }
  return found;
invalid:
  (void)ESP_FAIL(e, jh_span("malformed or duplicate CPD XML attribute"));
  return (jb_json_span_t){0};
}

static bool number(jh_esp_t *e, xml_tag_t tag, const char *key, size_t *out) {
  const jb_json_span_t value = attribute(e, tag, key);
  size_t result = 0;
  bool valid = value.length != 0;
  for (size_t i = 0; i < value.length && valid; ++i) {
    const unsigned digit = (unsigned)value.data[i] - (unsigned)'0';
    valid = digit < 10 && result <= (SIZE_MAX - digit) / 10;
    if (valid)
      result = 10 * result + digit;
  }
  *out = result;
  return valid ||
         ESP_FAIL(e, jh_span("invalid CPD report attribute "), jh_span(key));
}

static hal_status_t entity(jb_string_t *text, jb_json_span_t name) {
  static const struct {
    const char *name, value;
  } entities[] = {
      {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}};
  for (size_t i = 0; i < COUNTOF(entities); ++i)
    if (jh_span_equal(name, jh_span(entities[i].name)))
      return jb_string_append(text, &entities[i].value, 1);
  if (name.length < 2 || name.data[0] != '#')
    return HAL_EPROTO;
  const bool hex = name.data[1] == 'x';
  const unsigned radix = hex ? 16 : 10;
  uint32_t scalar = 0;
  for (size_t i = hex ? 2 : 1; i < name.length; ++i) {
    const char c = jh_ascii_to_upper(name.data[i]);
    const unsigned digit = jh_ascii_is_digit(c)   ? (unsigned)(c - '0')
                           : c >= 'A' && c <= 'F' ? (unsigned)(c - 'A') + 10
                                                  : radix;
    if (digit >= radix || scalar > (0x10ffffu - digit) / radix)
      return HAL_EPROTO;
    scalar = scalar * radix + digit;
  }
  char encoded[4];
  size_t length = 0;
  const hal_status_t status =
      scalar == 0 ? HAL_EPROTO
                  : jb_utf8_encode(scalar, encoded, sizeof encoded, &length);
  return status == HAL_OK ? jb_string_append(text, encoded, length) : status;
}

static const char *report_path(jh_esp_t *e, xml_tag_t tag) {
  const jb_json_span_t name = attribute(e, tag, "path");
  jb_string_t text = {0};
  hal_status_t status = name.length != 0
                            ? jb_string_init(&text, jb_heap_allocator())
                            : HAL_EPROTO;
  for (size_t i = 0; i < name.length && status == HAL_OK; ++i) {
    if (name.data[i] == '&') {
      const char *stop = memchr(name.data + i, ';', name.length - i);
      if (stop == NULL) {
        status = HAL_EPROTO;
        break;
      }
      const size_t end = (size_t)(stop - name.data);
      status = entity(&text, (jb_json_span_t){name.data + i + 1, end - i - 1});
      i = end;
    } else if (name.data[i] == '<') {
      status = HAL_EPROTO;
    } else {
      status = jb_string_append(&text, name.data + i, 1);
    }
  }
  const char *path = "";
  if (status == HAL_EPROTO)
    (void)ESP_FAIL(e, jh_span("invalid path in CPD XML report"));
  else if (esp_storage(e, status)) {
    path = esp_posix(e, jb_string_data(&text));
    if (esp_absolute(path)) {
      path = esp_resolve(e, path, e->repo_root);
      const char *relative = esp_relative(e, path, e->repo_root);
      if (relative != NULL)
        path = relative;
    }
  }
  jb_string_destroy(&text);
  return path;
}

static size_t file_index(const cpd_report_t *report, const char *path) {
  for (size_t i = 0; i < jb_vector_size(&report->files); ++i) {
    const cpd_file_t *file = jb_vector_const_at(&report->files, i);
    if (strcmp(file->path, path) == 0)
      return i;
  }
  return SIZE_MAX;
}

static void record_file(jh_esp_t *e, xml_tag_t tag, cpd_report_t *report,
                        cpd_group_t *group) {
  const char *path = report_path(e, tag);
  const size_t index = file_index(report, path);
  if (!esp_ok(e))
    return;
  if (group == NULL) {
    cpd_file_t file = {.path = path};
    if (index != SIZE_MAX)
      (void)ESP_FAIL(e, jh_span("duplicate file summary in CPD report: "),
                     jh_span(path));
    else if (number(e, tag, "totalNumberOfTokens", &file.tokens))
      (void)esp_storage(e, jb_vector_append(&report->files, &file, 1));
    return;
  }
  cpd_location_t location = {.file = index};
  if (index == SIZE_MAX || !number(e, tag, "line", &location.line) ||
      !number(e, tag, "begintoken", &location.begin) ||
      !number(e, tag, "endtoken", &location.end) || location.line == 0 ||
      location.end < location.begin) {
    (void)ESP_FAIL(e, jh_span("invalid duplicate occurrence in CPD report: "),
                   jh_span(path));
  } else if (esp_storage(e,
                         jb_vector_append(&report->locations, &location, 1))) {
    ++group->count;
  }
}

bool jh_cpd_read_report(jh_esp_t *e, const char *path, cpd_report_t *report) {
  jb_file_data_t input = {0};
  if (!esp_storage(e, jb_vector_init(&report->files, sizeof(cpd_file_t),
                                     jb_heap_allocator())) ||
      !esp_storage(e, jb_vector_init(&report->groups, sizeof(cpd_group_t),
                                     jb_heap_allocator())) ||
      !esp_storage(e, jb_vector_init(&report->locations, sizeof(cpd_location_t),
                                     jb_heap_allocator())) ||
      !esp_read(e, path, &input))
    return false;
  const char *cursor =
      ESP_TEXT(e, ((jb_json_span_t){(const char *)input.data, input.length}));
  if (input.length != 0 && memchr(input.data, '\0', input.length) != NULL)
    (void)ESP_FAIL(e, jh_span("NUL in CPD XML report"));
  jb_file_release(&input);
  jb_json_span_t stack[32];
  size_t depth = 0;
  bool root_seen = false;
  cpd_group_t group = {0};
  xml_tag_t tag = {0};
  while (esp_ok(e) && next_tag(e, &cursor, &tag, depth > 2)) {
    if (tag.closing) {
      if (depth == 0 || !jh_span_equal(tag.name, stack[depth - 1])) {
        (void)ESP_FAIL(e, jh_span("unmatched closing tag in CPD XML report"));
        break;
      }
      if (depth == 2 && named(tag.name, "duplication")) {
        if (group.count < 2)
          (void)ESP_FAIL(
              e, jh_span("CPD duplicate group has fewer than two occurrences"));
        else
          (void)esp_storage(e, jb_vector_append(&report->groups, &group, 1));
      }
      --depth;
      continue;
    }
    (void)attribute(e, tag, "");
    if (!esp_ok(e))
      break;
    if (depth == 0) {
      if (root_seen || !named(tag.name, "pmd-cpd")) {
        (void)ESP_FAIL(e, jh_span("CPD XML report has invalid root"));
        break;
      }
      root_seen = true;
    } else if (depth == 1 && named(tag.name, "file")) {
      record_file(e, tag, report, NULL);
    } else if (named(tag.name, "duplication")) {
      group = (cpd_group_t){.first = jb_vector_size(&report->locations)};
      if (depth != 1 || tag.solitary ||
          !number(e, tag, "tokens", &group.tokens) || group.tokens == 0)
        (void)ESP_FAIL(e, jh_span("invalid CPD duplicate group"));
    } else if (depth == 2 && named(stack[1], "duplication") &&
               named(tag.name, "file")) {
      record_file(e, tag, report, &group);
    }
    if (!tag.solitary) {
      if (depth == COUNTOF(stack)) {
        (void)ESP_FAIL(e, jh_span("CPD XML report is nested too deeply"));
        break;
      }
      stack[depth++] = tag.name;
    }
  }
  if (esp_ok(e) && (!root_seen || depth != 0))
    (void)ESP_FAIL(e, jh_span("incomplete CPD XML report"));
  return esp_ok(e);
}
