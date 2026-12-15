#include "jh_cli_internal.h"
#include "jh_esp_internal.h"
#include "jh_process_support.h"
#include <jb/filesystem.h>
#include <stdlib.h>
#include <string.h>

static hal_status_t punctuation(jb_string_t *output, jb_json_span_t line) {
  static const struct {
    const char *from, *to;
  } replacements[] = {
      {"\xc2\xa0", " "},      {"\xe2\x80\x98", "'"},  {"\xe2\x80\x99", "'"},
      {"\xe2\x80\x9c", "\""}, {"\xe2\x80\x9d", "\""}, {"\xe2\x80\x93", "-"},
      {"\xe2\x80\x94", "-"},  {"\xe2\x86\x92", "->"}, {"\xe2\x80\xa6", "..."}};
  hal_status_t status = HAL_OK;
  size_t start = 0;
  for (size_t i = 0; i < line.length && status == HAL_OK;) {
    const size_t remaining = line.length - i;
    bool replaced = false;
    if ((unsigned char)line.data[i] >= 128) {
      for (size_t j = 0; j < COUNTOF(replacements); ++j) {
        const size_t size = strlen(replacements[j].from);
        if (remaining < size ||
            memcmp(line.data + i, replacements[j].from, size) != 0)
          continue;
        status = jb_string_append(output, line.data + start, i - start);
        jh_put(output, &status, replacements[j].to);
        i += size;
        start = i;
        replaced = true;
        break;
      }
    }
    if (!replaced)
      ++i;
  }
  return status == HAL_OK
             ? jb_string_append(output, line.data + start, line.length - start)
             : status;
}

static bool normalize(jh_esp_t *e, jb_json_span_t input, bool message,
                      jb_string_t *output) {
  for (size_t from = 0; from < input.length && esp_ok(e);) {
    const char *start = input.data + from;
    const char *end = memchr(start, '\n', input.length - from);
    const size_t count =
        end == NULL ? input.length - from : (size_t)(end - start);
    jb_json_span_t line = {start, count};
    if (!message) {
      if (line.length != 0 && line.data[line.length - 1] == '\r')
        --line.length;
      while (line.length != 0 && (line.data[line.length - 1] == ' ' ||
                                  line.data[line.length - 1] == '\t'))
        --line.length;
    }
    const size_t before = jb_string_size(output);
    if (esp_storage(e, punctuation(output, line)) && message) {
      const jb_json_span_t updated = {jb_string_data(output) + before,
                                      jb_string_size(output) - before};
      const size_t indent = strspn(updated.data, " \t");
      if (jh_ascii_to_upper(updated.data[indent]) == 'C' &&
          esp_search(e, "^[ \\t]*co[ \\t_-]*authored[ \\t_-]*by[ \\t]*:",
                     updated, true, NULL, NULL)) {
        (void)esp_storage(e, jb_string_resize(output, before, '\0'));
        from += count + (end == NULL ? 0u : 1u);
        continue;
      }
    }
    if (end != NULL || !message)
      (void)esp_storage(e, jh_append(output, "\n"));
    from += count + (end == NULL ? 0u : 1u);
  }
  return esp_ok(e);
}

static bool valid_subject(jh_esp_t *e, const jb_string_t *message) {
  jb_json_span_t subject = jh_string_span(message);
  const char *lf = memchr(subject.data, '\n', subject.length);
  if (lf != NULL)
    subject.length = (size_t)(lf - subject.data);
  if (subject.length > 100)
    return ESP_FAIL(e, jh_span("Commit subject is longer than 100 bytes"));
  const char *pattern =
      "^(feat|fix|docs|style|refactor|perf|test|build|ci|chore|revert)"
      "(\\([a-z0-9._/-]+\\))?!?: [^ ].+$";
  if (!esp_search(e, pattern, subject, false, NULL, NULL))
    return ESP_FAIL(
        e,
        jh_span(
            "Invalid commit message format. Expected type(scope): subject. "
            "Types: feat, fix, docs, style, refactor, perf, test, build, ci, "
            "chore, revert."));
  return true;
}

static FILE *open_text_input(const char *path) {
#ifdef _WIN32
  wchar_t *wide = NULL;
  if (jh_win_wide_path(path, &wide) != HAL_OK)
    return NULL;
  FILE *file = _wfopen(wide, L"rb");
  free(wide);
  return file;
#else
  return fopen(path, "rb");
#endif
}

/* A file error names the hook text file; allocation failures stay as they
 * are reported elsewhere. */
static bool file_ok(jh_esp_t *e, hal_status_t status, const char *action,
                    const char *path) {
  if (status == HAL_OK || !esp_ok(e) || status == HAL_ENOMEM ||
      status == HAL_EOVERFLOW)
    return esp_storage(e, status);
  (void)jh_fail(e->failure, status, 3,
                JH_PARTS(jh_span("cannot "), jh_span(action),
                         jh_span(" hook text file "), jh_span(path)));
  return false;
}

static bool write_line(jh_esp_t *e, const char *path, jb_file_writer_t *writer,
                       jb_string_t *line, jb_string_t *formatted,
                       jb_string_t *subject) {
  return esp_storage(e, jb_string_assign(formatted, "", 0)) &&
         normalize(e, jh_string_span(line), subject != NULL, formatted) &&
         (subject == NULL || jb_string_size(subject) != 0 ||
          esp_storage(e, jb_string_assign(subject, jb_string_data(formatted),
                                          jb_string_size(formatted) > 101
                                              ? 101
                                              : jb_string_size(formatted)))) &&
         file_ok(e,
                 jb_file_writer_write(writer, jb_string_data(formatted),
                                      jb_string_size(formatted)),
                 "write", path) &&
         esp_storage(e, jb_string_assign(line, "", 0));
}

static void rewrite_file(jh_esp_t *e, const char *path, jb_string_t *subject) {
  FILE *file = open_text_input(path);
  jb_file_writer_t *writer = NULL;
  jb_string_t line = {0}, formatted = {0};
  bool binary = false;
  if (!file_ok(e, file == NULL ? HAL_EIO : HAL_OK, "read", path))
    return;
  if (esp_storage(e, jb_string_init(&line, jb_heap_allocator())) &&
      esp_storage(e, jb_string_init(&formatted, jb_heap_allocator())) &&
      file_ok(e, jb_file_writer_begin(path, UINT64_MAX, &writer), "write",
              path)) {
    char buffer[16384];
    size_t count;
    while (esp_ok(e) && (count = fread(buffer, 1, sizeof(buffer), file)) != 0) {
      if (memchr(buffer, '\0', count) != NULL) {
        binary = true;
        break;
      }
      const char *at = buffer, *const end = buffer + count;
      while (at < end && esp_ok(e)) {
        const char *newline = memchr(at, '\n', (size_t)(end - at));
        const char *next = newline != NULL ? newline + 1 : end;
        if (esp_storage(e, jb_string_append(&line, at, (size_t)(next - at))) &&
            newline != NULL)
          (void)write_line(e, path, writer, &line, &formatted, subject);
        at = next;
      }
    }
    if (ferror(file))
      (void)file_ok(e, HAL_EIO, "read", path);
    if (!binary && esp_ok(e) && jb_string_size(&line) != 0)
      (void)write_line(e, path, writer, &line, &formatted, subject);
  }
  if (fclose(file) != 0)
    (void)file_ok(e, HAL_EIO, "read", path);
  if (!binary && esp_ok(e) && writer != NULL) {
    bool changed = false;
    (void)file_ok(e, jb_file_writer_commit(&writer, &changed), "write", path);
  }
  (void)file_ok(e, jb_file_writer_abort(&writer), "write", path);
  if (binary && subject != NULL && esp_ok(e))
    (void)ESP_FAIL(e, jh_span("NUL in commit message"));
  jb_string_destroy(&formatted);
  jb_string_destroy(&line);
}

int jh_cli_hook_text(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_file, "repository hook requires --file"))
    return 0;
  const bool message =
      strcmp(ctx->command->name, "repository.check-message") == 0;
  const char *path =
      jh_cli_path(ctx, ctx->args.values[opt_file], ctx->base, false);
  if (ctx->failure.status != HAL_OK)
    return 0;
  jb_fs_info_t info = {0};
  const hal_status_t seen = jb_fs_status(path, false, &info);
  if (!message &&
      (seen == HAL_ENOENT || (seen == HAL_OK && info.kind != JB_FS_REGULAR)))
    return 0;
  const hal_status_t usable =
      seen == HAL_OK && info.kind != JB_FS_REGULAR ? HAL_ETYPE : seen;
  if (usable != HAL_OK) {
    (void)jh_cli_error(
        ctx, usable, 3,
        JH_PARTS(jh_span("cannot open hook text file "), jh_span(path)));
    return 0;
  }
  const jh_esp_options_t options = {.base = ctx->base};
  jh_esp_t e = {.options = &options, .failure = &ctx->failure};
  jb_string_t subject = {0};
  if (!message)
    rewrite_file(&e, path, NULL);
  else if (esp_list_init(&e, &e.strings) &&
           esp_storage(&e, jb_string_init(&subject, jb_heap_allocator()))) {
    rewrite_file(&e, path, &subject);
    if (esp_ok(&e))
      (void)valid_subject(&e, &subject);
  }
  jb_string_destroy(&subject);
  jh_list_destroy(&e.strings);
  return 0;
}
