#include "jh_ide_vscode.h"
#include <string.h>

typedef struct {
  jh_esp_t *env;
  jb_string_t *output;
  const char *newline;
} settings_edit_t;

/* The settings reader already validated the source. These walkers find byte
 * ranges in that same buffer so edits can keep the original layout and
 * comments. */
static const char *trivia(const char *text) {
  for (;;) {
    text += strspn(text, " \r\n\t");
    if (text[0] == '/' && text[1] == '/')
      text += strcspn(text, "\r\n");
    else if (text[0] == '/' && text[1] == '*')
      text = strstr(text + 2, "*/") + 2;
    else
      return text;
  }
}

static const char *string_end(const char *text) {
  for (++text; *text != '"'; ++text)
    if (*text == '\\')
      ++text;
  return text + 1;
}

static const char *value_end(const char *text) {
  if (*text == '"')
    return string_end(text);
  if (*text != '{' && *text != '[')
    return text + strcspn(text, ",}] \r\n\t/");
  size_t depth = 1;
  for (text = trivia(text + 1); depth != 0; text = trivia(text)) {
    switch (*text) {
    case '"':
      text = string_end(text);
      break;
    case '{':
    case '[':
      ++depth;
      ++text;
      break;
    case '}':
    case ']':
      --depth;
      ++text;
      break;
    default:
      ++text;
      break;
    }
    if (depth == 0)
      return text;
  }
  return text;
}

static void copy(settings_edit_t *edit, const char *start, const char *end) {
  if (esp_ok(edit->env))
    (void)esp_storage(edit->env, jb_string_append(edit->output, start,
                                                  (size_t)(end - start)));
}

static jb_json_tree_view_t find(jb_json_tree_view_t object,
                                jb_json_span_t key) {
  jb_json_tree_view_t item = {0};
  (void)jb_json_tree_find(object, key, &item);
  return item;
}

static void lookup(settings_edit_t *edit, const char *start, const char *end,
                   jb_json_tree_view_t before, jb_json_tree_view_t after,
                   jb_json_tree_view_t *old, jb_json_tree_view_t *wanted) {
  jb_json_span_t key = {start + 1, (size_t)(end - start - 2)};
  jb_json_tree_t *decoded = NULL;
  if (memchr(key.data, '\\', key.length) != NULL) {
    const jb_json_span_t literal = {start, (size_t)(end - start)};
    jb_json_tree_view_t root = {0};
    if (esp_storage(edit->env, jh_json_loads_text(literal, &decoded)) &&
        esp_storage(edit->env, jb_json_tree_root(decoded, &root)))
      (void)jh_json_string(root, &key);
  }
  *old = find(before, key);
  *wanted = find(after, key);
  jb_json_tree_destroy(decoded);
}

static bool has_later_occurrence(settings_edit_t *edit, const char *end,
                                 jb_json_tree_view_t object,
                                 jb_json_tree_view_t selected) {
  for (const char *comma = trivia(end); *comma == ',' && esp_ok(edit->env);) {
    const char *key = trivia(comma + 1);
    const char *key_end = string_end(key);
    jb_json_tree_view_t item = {0}, unused = {0};
    lookup(edit, key, key_end, object, (jb_json_tree_view_t){0}, &item,
           &unused);
    if (item.tree == selected.tree && item.index == selected.index)
      return true;
    const char *value = trivia(trivia(key_end) + 1);
    comma = trivia(value_end(value));
  }
  return false;
}

static void indent(settings_edit_t *edit, size_t depth) {
  (void)esp_storage(edit->env, jh_append(edit->output, edit->newline));
  for (size_t i = 0; i < depth && esp_ok(edit->env); ++i)
    (void)esp_storage(edit->env, jh_append(edit->output, "    "));
}

static void append_new(settings_edit_t *edit, jb_json_tree_view_t item,
                       bool comma, size_t depth) {
  esp_json_t member = {0};
  if (esp_json_begin(edit->env, &member))
    jh_ide_member(&member, item);
  esp_json_end(&member);
  if (esp_storage(edit->env, member.status)) {
    if (comma)
      (void)esp_storage(edit->env, jh_append(edit->output, ","));
    indent(edit, depth);
    const char *text = jb_string_data(&member.text);
    copy(edit, text + 1, text + jb_string_size(&member.text) - 1);
  }
  jb_string_destroy(&member.text);
}

static void edit_object(settings_edit_t *edit, const char *start,
                        const char *end, jb_json_tree_view_t before,
                        jb_json_tree_view_t after, size_t depth) {
  copy(edit, start, start + 1);
  const char *gap = start + 1;
  const char *key = trivia(gap);
  const char *comma = NULL;
  bool retained = false;
  while (*key == '"' && esp_ok(edit->env)) {
    const char *key_end = string_end(key);
    const char *colon = trivia(key_end);
    const char *value = trivia(colon + 1);
    const char *last = value_end(value);
    jb_json_tree_view_t old = {0}, wanted = {0};
    lookup(edit, key, key_end, before, after, &old, &wanted);
    if (comma != NULL) {
      copy(edit, gap, comma);
      gap = comma + (retained && wanted.tree != NULL ? 0 : 1);
    }
    copy(edit, gap, key);
    if (wanted.tree == NULL) {
      copy(edit, key_end, colon);
      copy(edit, colon + 1, value);
    } else {
      copy(edit, key, value);
      if (esp_tree_equal(edit->env, old, wanted) ||
          has_later_occurrence(edit, last, before, old))
        copy(edit, value, last);
      else if (*value == '{' && jh_json_type(old) == JB_JSON_OBJECT &&
               jh_json_type(wanted) == JB_JSON_OBJECT)
        edit_object(edit, value, last, old, wanted, depth + 1);
      else {
        const jb_json_tree_format_t format = {JH_ESP_MAX_BYTES, 0, false,
                                              false};
        size_t written = 0;
        (void)esp_storage(edit->env,
                          jb_json_tree_format(wanted, &format, jh_string_sink,
                                              edit->output, &written));
      }
      retained = true;
    }
    gap = last;
    comma = trivia(gap);
    key = *comma == ',' ? trivia(comma + 1) : comma;
  }
  bool inserted = false;
  for (size_t i = 0; i < jh_json_count(after) && esp_ok(edit->env); ++i) {
    const jb_json_tree_view_t item = jh_json_item(after, i);
    jb_json_span_t name = {0};
    if (esp_storage(edit->env, jb_json_tree_key(item, &name)) &&
        find(before, name).tree == NULL) {
      if (!inserted) {
        const char *closing_space = end - 1;
        while (closing_space > gap && strchr(" \r\n\t", closing_space[-1]))
          --closing_space;
        if (retained)
          (void)esp_storage(edit->env, jh_append(edit->output, ","));
        copy(edit, gap, closing_space);
        gap = closing_space;
      }
      append_new(edit, item, inserted, depth + 1);
      retained = inserted = true;
    }
  }
  if (inserted && gap == end - 1)
    indent(edit, depth);
  copy(edit, gap, end);
}

bool jh_ide_edit_settings(jh_esp_t *env, const jb_file_data_t *input,
                          jb_json_tree_view_t before, jb_json_tree_view_t after,
                          jb_string_t *output) {
  jb_string_t terminated = {0};
  if (!esp_storage(env, jb_string_init(&terminated, jb_heap_allocator())) ||
      !esp_storage(env, jb_string_assign(&terminated, (const char *)input->data,
                                         input->length)) ||
      !esp_storage(env, jb_string_init(output, jb_heap_allocator()))) {
    jb_string_destroy(&terminated);
    return false;
  }
  const char *text = jb_string_data(&terminated);
  settings_edit_t edit = {env, output,
                          strstr(text, "\r\n") == NULL ? "\n" : "\r\n"};
  const char *root = trivia(text);
  const char *end = value_end(root);
  copy(&edit, text, root);
  edit_object(&edit, root, end, before, after, 0);
  copy(&edit, end, text + input->length);
  jb_string_destroy(&terminated);
  return esp_ok(env);
}
