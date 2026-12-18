/* A stable first command per owned source for run-clang-tidy. */
#include "jh_esp_internal.h"
#include "jh_host_tools.h"
#include <jb/filesystem.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  const char *path;
  size_t index;
} source_t;

typedef struct {
  const char *key;
  jb_vector_t includes;
} probe_t;

/* The owned sources of one compile database: the portable HAL and utilities
 * of the host build, its mock backend, the STM32 backend of either STM32
 * build, or the host tools. */
typedef enum {
  PROFILE_HOST,
  PROFILE_MOCK,
  PROFILE_STM32,
  PROFILE_TOOLS
} profile_t;

static const char *const profile_names[] = {"host", "mock", "stm32", "tools"};

static bool starts(const char *text, const char *prefix) {
  return strncmp(text, prefix, strlen(prefix)) == 0;
}

static bool selected(const char *path, profile_t profile) {
  static const char *const vendor[] = {
      "src/hal/codecs/cjson/cJSON.c",
      "src/hal/codecs/cjson/cJSON_Utils.c",
      "src/hal/storage/filesystem/ff16/ff.c",
      "src/hal/storage/filesystem/ff16/ffsystem.c",
      "src/hal/storage/filesystem/ff16/ffunicode.c",
      "src/hal/codecs/jpeg/tjpgd.c",
      "src/hal/codecs/lodepng/lodepng.cpp"};
  if (!path)
    return false;
  const char *suffix = strrchr(path, '.');
  if (!suffix || suffix == esp_name(path) ||
      (strcmp(suffix, ".c") && strcmp(suffix, ".cpp")))
    return false;
  switch (profile) {
  case PROFILE_STM32:
    return starts(path, "src/hal/impl/stm32g474/");
  case PROFILE_MOCK:
    return starts(path, "src/hal/impl/.mock/");
  case PROFILE_TOOLS:
    return (starts(path, "tools/jh/") && !starts(path, "tools/jh/tests/")) ||
           starts(path, "tools/quality/");
  case PROFILE_HOST:
    break;
  }
  if (starts(path, "src/utils/"))
    return !strchr(path + strlen("src/utils/"), '/') &&
           strcmp(path, "src/utils/unity.c");
  for (size_t i = 0; i < COUNTOF(vendor); ++i)
    if (!strcmp(path, vendor[i]))
      return false;
  return starts(path, "src/hal/") && !starts(path, "src/hal/impl/");
}

static int order(const void *a, const void *b) {
  const source_t *x = a, *y = b;
  const int cmp = strcmp(x->path, y->path);
  return cmp ? cmp : (x->index > y->index) - (x->index < y->index);
}

static const char *string_value(jh_esp_t *e, jb_json_tree_view_t value) {
  jb_json_span_t s = {0};
  if (!jh_json_string(value, &s) || memchr(s.data, 0, s.length)) {
    (void)ESP_FAIL(e, jh_span("expected a compile database string"));
    return "";
  }
  return ESP_TEXT(e, s);
}

static void system_paths(jh_esp_t *e, const char *log, jb_vector_t *paths) {
  /* C++ standard headers first. The target's stdint.h must precede GCC's
   * private headers, which depend on built-ins clang does not provide. */
  for (unsigned group = 0; group < 3 && esp_ok(e); ++group) {
    bool active = false;
    for (const char *p = log; *p && esp_ok(e);) {
      const size_t n = strcspn(p, "\n");
      const jb_json_span_t line = esp_strip((jb_json_span_t){p, n});
      p += n;
      if (*p)
        ++p;
      if (jh_span_equal(line, jh_span("End of search list.")))
        break;
      if (!active) {
        active =
            jh_span_equal(line, jh_span("#include <...> search starts here:"));
        continue;
      }
      if (!line.length || *line.data == '(')
        continue;
      const char *path =
          esp_posix(e, esp_resolve(e, ESP_TEXT(e, line), e->options->base));
      const unsigned category = strstr(path, "/include/c++/") ? 0u
                                : (strstr(path, "/lib/gcc/") ||
                                   !strcmp(esp_name(path), "include-fixed"))
                                    ? 2u
                                    : 1u;
      if (group == category)
        (void)esp_push(e, paths, jh_span(path));
    }
  }
  if (esp_ok(e) && !jb_vector_size(paths))
    (void)ESP_FAIL(e, jh_span("compiler reported no system include paths"));
}

static const jb_vector_t *probe(jh_esp_t *e, jh_cli_t *ctx, jb_vector_t *cache,
                                const jb_vector_t *words,
                                const char *language) {
  jb_vector_t args = {0}, pointers = {0};
  jh_process_capture_t capture = {0};
  probe_t *result = NULL;
  if (!esp_list_init(e, &args))
    goto done;
  for (size_t i = 0; i < jb_vector_size(words); ++i) {
    const char *arg = esp_at(words, i);
    if (!i || !strcmp(arg, "-mthumb") || starts(arg, "-mcpu=") ||
        starts(arg, "-mfpu=") || starts(arg, "-mfloat-abi="))
      (void)esp_push(e, &args, jh_span(arg));
  }
  const char *const tail[] = {"-E", "-v", "-x", language, "/dev/null"};
  for (size_t i = 0; i < COUNTOF(tail); ++i)
    (void)esp_push(e, &args, jh_span(tail[i]));
  if (!esp_ok(e))
    goto done;
  const char *key = ESP_TEXT(e, esp_repr_list(e, &args));
  for (size_t i = 0; i < jb_vector_size(cache); ++i) {
    probe_t *item = jb_vector_at(cache, i);
    if (!strcmp(item->key, key)) {
      result = item;
      goto done;
    }
  }
  const char *program = jh_host_program(ctx, esp_at(&args, 0));
  if (!jh_cli_require(ctx, program ? HAL_OK : HAL_ENOENT, 1,
                      "cannot locate cross compiler") ||
      !esp_storage(e, jb_vector_init(&pointers, sizeof(const char *),
                                     jb_heap_allocator())) ||
      !esp_storage(e, jb_vector_resize(&pointers, jb_vector_size(&args))))
    goto done;
  const char **argv = jb_vector_data(&pointers);
  size_t n = jb_vector_size(&args);
  for (size_t i = 1; i < n; ++i)
    argv[i - 1] = esp_at(&args, i);
  argv[n - 1] = NULL;
  uint32_t code = 1;
  if (!jh_cli_ok(ctx, jh_host_capture(program, ctx->base, argv, 30000, &capture,
                                      &code)) ||
      !jh_cli_require(ctx, code ? HAL_EIO : HAL_OK, 1,
                      "compiler include probe failed"))
    goto done;
  const probe_t value = {.key = key};
  if (!esp_storage(e, jb_vector_append(cache, &value, 1)))
    goto done;
  result = jb_vector_at(cache, jb_vector_size(cache) - 1);
  if (esp_list_init(e, &result->includes))
    system_paths(e, jb_string_data(&capture.error), &result->includes);
done:
  jh_host_capture_destroy(&capture);
  jb_vector_destroy(&pointers);
  jh_list_destroy(&args);
  return result ? &result->includes : NULL;
}

static void emit_entry(jh_cli_t *ctx, jh_esp_t *e, jb_json_tree_view_t entry,
                       const char *path, bool cross, jb_vector_t *cache,
                       jb_string_t *db) {
  jb_vector_t words = {0};
  esp_json_t json = {0};
  bool arm = false;
  if (cross && esp_list_init(e, &words)) {
    const jb_json_tree_view_t args = jh_json_field(entry, "arguments");
    if (jh_json_type(args) == JB_JSON_ARRAY) {
      for (size_t i = 0; i < jh_json_count(args) && esp_ok(e); ++i)
        (void)esp_push(e, &words,
                       jh_span(string_value(e, jh_json_item(args, i))));
    } else if (jh_json_type(args) == JB_JSON_NULL) {
      (void)esp_shell_words(e, string_value(e, jh_json_field(entry, "command")),
                            false, &words);
    } else
      (void)ESP_FAIL(e, jh_span("expected an array of compiler arguments"));
    if (esp_ok(e) && !jb_vector_size(&words))
      (void)ESP_FAIL(e, jh_span("missing compiler command"));
    if (esp_ok(e))
      arm = starts(esp_name(esp_at(&words, 0)), "arm-none-eabi-");
  }
  if (esp_ok(e) && esp_json_begin(e, &json)) {
    for (size_t i = 0; i < jh_json_count(entry) && esp_ok(e); ++i) {
      const jb_json_tree_view_t field = jh_json_item(entry, i);
      const jb_json_span_t key = jh_json_key(field);
      if (key.length && memchr(key.data, 0, key.length)) {
        (void)ESP_FAIL(e, jh_span("NUL in compile database key"));
        break;
      }
      const char *name = ESP_TEXT(e, key);
      if (!strcmp(name, "file"))
        esp_json_string(&json, name, jh_span(path));
      else if (!arm || (strcmp(name, "command") && strcmp(name, "arguments")))
        esp_json_tree(&json, name, field);
    }
    if (arm && esp_ok(e)) {
      const char *language = !strcmp(strrchr(path, '.'), ".cpp") ? "c++" : "c";
      const jb_vector_t *paths = probe(e, ctx, cache, &words, language);
      esp_json_array(&json, "arguments");
      esp_json_string(&json, NULL, jh_span(esp_at(&words, 0)));
      esp_json_string(&json, NULL, jh_span("--target=arm-none-eabi"));
      for (size_t i = 0; paths && i < jb_vector_size(paths); ++i) {
        esp_json_string(&json, NULL, jh_span("-isystem"));
        esp_json_string(&json, NULL, jh_span(esp_at(paths, i)));
      }
      for (size_t i = 1; i < jb_vector_size(&words); ++i)
        esp_json_string(&json, NULL, jh_span(esp_at(&words, i)));
      esp_json_array_end(&json);
    }
    esp_json_end(&json);
    if (esp_storage(e, json.status))
      (void)esp_storage(e, jh_append_span(db, jh_string_span(&json.text)));
  }
  jb_string_destroy(&json.text);
  jb_vector_destroy(&json.workspace);
  jh_list_destroy(&words);
}

int jh_cli_tidy(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_root, "tidy files requires --root") ||
      !jh_cli_value(ctx, opt_build_dir, "tidy files requires --build-dir") ||
      !jh_cli_value(ctx, opt_profile, "tidy files requires --profile"))
    return 0;
  profile_t profile = PROFILE_HOST;
  bool known = false;
  for (size_t i = 0; i < COUNTOF(profile_names) && !known; ++i)
    if (!strcmp(ctx->args.values[opt_profile], profile_names[i])) {
      profile = (profile_t)i;
      known = true;
    }
  if (!jh_cli_require(
          ctx, (!ctx->json && known) ? HAL_OK : HAL_EINVAL, 2,
          "use --profile host, mock, stm32 or tools without --json"))
    return 0;
  const bool stm32 = profile == PROFILE_STM32;
  const char *root =
      jh_cli_path(ctx, ctx->args.values[opt_root], ctx->base, true);
  const char *build =
      jh_cli_path(ctx, ctx->args.values[opt_build_dir], ctx->base, true);
  const jh_esp_options_t options = {.base = ctx->base};
  jh_esp_t e = {
      .options = &options, .failure = &ctx->failure, .repo_root = root};
  jb_vector_t files = {0}, cache = {0};
  jb_string_t db = {0}, patterns = {0};
  jb_json_tree_view_t entries = {0};
  jb_json_tree_t *tree = NULL;
  hal_status_t status = HAL_OK;
  if (!esp_list_init(&e, &e.strings) ||
      !esp_storage(
          &e, jb_vector_init(&files, sizeof(source_t), jb_heap_allocator())) ||
      !esp_storage(
          &e, jb_vector_init(&cache, sizeof(probe_t), jb_heap_allocator())) ||
      !esp_storage(&e, jb_string_init(&db, jb_heap_allocator())) ||
      !esp_storage(&e, jb_string_init(&patterns, jb_heap_allocator())))
    goto done;
  tree = esp_load_json(&e, esp_join(&e, build, "compile_commands.json"), false,
                       &entries);
  if (!esp_ok(&e) ||
      !jh_cli_require(
          ctx, jh_json_type(entries) == JB_JSON_ARRAY ? HAL_OK : HAL_ECONFIG, 1,
          "expected an array of compile commands"))
    goto done;
  for (size_t i = 0; i < jh_json_count(entries) && esp_ok(&e); ++i) {
    const jb_json_tree_view_t entry = jh_json_item(entries, i);
    const jb_json_tree_view_t directory = jh_json_field(entry, "directory");
    const char *base =
        directory.tree ? esp_resolve(&e, string_value(&e, directory), ctx->base)
                       : build;
    const char *path =
        esp_resolve(&e, string_value(&e, jh_json_field(entry, "file")), base);
    if (esp_ok(&e) && selected(esp_relative(&e, path, root), profile)) {
      const source_t file = {esp_posix(&e, path), i};
      (void)esp_storage(&e, jb_vector_append(&files, &file, 1));
    }
  }
  if (jb_vector_size(&files) > 1)
    qsort(jb_vector_data(&files), jb_vector_size(&files), sizeof(source_t),
          order);
  const char *last = NULL;
  jh_put(&db, &status, "[");
  for (size_t i = 0;
       i < jb_vector_size(&files) && esp_ok(&e) && status == HAL_OK; ++i) {
    const source_t *file = jb_vector_at(&files, i);
    if (last && !strcmp(file->path, last))
      continue;
    if (last)
      jh_put(&db, &status, ",\n");
    last = file->path;
    emit_entry(ctx, &e, jh_json_item(entries, file->index), last, stm32, &cache,
               &db);
    jh_put(&patterns, &status, "^");
    for (const char *c = last; *c && status == HAL_OK; ++c) {
      if (strchr("()[]{}?*+-|^$\\.&~# \t\n\r\v\f", *c))
        jh_put(&patterns, &status, "\\");
      if (status == HAL_OK)
        status = jb_string_append(&patterns, c, 1);
    }
    jh_put(&patterns, &status, "$\n");
  }
  jh_put(&db, &status, "]\n");
  if (esp_storage(&e, status) && ctx->args.present[opt_output]) {
    const char *out =
        jh_cli_path(ctx, ctx->args.values[opt_output], ctx->base, false);
    bool changed = false;
    if (esp_ok(&e) && jh_cli_ok(ctx, jb_fs_mkdir(esp_parent(&e, out), true)))
      (void)jh_cli_ok(ctx, jh_write_generated(out, jh_string_span(&db),
                                              &changed, &ctx->failure));
  }
  if (esp_ok(&e))
    (void)jh_cli_stdout(ctx, jh_string_span(&patterns));
done:
  for (size_t i = 0; i < jb_vector_size(&cache); ++i) {
    probe_t *item = jb_vector_at(&cache, i);
    jh_list_destroy(&item->includes);
  }
  jb_vector_destroy(&cache);
  jb_vector_destroy(&files);
  jb_string_destroy(&patterns);
  jb_string_destroy(&db);
  jb_json_tree_destroy(tree);
  jh_list_destroy(&e.strings);
  return 0;
}
