#include "jh_component_git.h"
#include "jh_build_support.h"
#include "jh_esp_internal.h"
#include "jh_git_url.h"
#include "jh_json_digest.h"
#include "jh_process_support.h"
#include <jb/filesystem.h>
#include <jb/sha256.h>
#include <stdlib.h>
#include <string.h>

#define GIT_ARGS(...)                                                          \
  (const char *const[]) { __VA_ARGS__, NULL }
#ifdef _WIN32
#define PATH_SEPARATOR "\\"
#else
#define PATH_SEPARATOR "/"
#endif
#define ORIGIN                                                                 \
  GIT_ARGS("config", "--local", "--null", "--get-all", "remote.origin.url")

typedef struct {
  jh_esp_t env;
  const char *git;
  jb_vector_t child_env;
  jb_temp_dir_t *scratch;
  jb_string_t error; /* stderr of the last Git command with captured output */
} git_component_t;

typedef struct {
  const char *path, *hash;
  bool link;
} git_blob_t;

static hal_status_t git_run(git_component_t *g, const char *directory,
                            const char *const args[], jb_string_t *output,
                            int *code) {
  jb_vector_t list = {0};
  jh_esp_t *e = &g->env;
  if (!esp_list_init(e, &list))
    return e->failure->status;
  (void)esp_push(e, &list, jh_span("--no-optional-locks"));
  (void)esp_push(e, &list, jh_span("-c"));
  (void)esp_push(e, &list, jh_span("core.fsmonitor=false"));
  (void)esp_push(e, &list, jh_span("-c"));
  (void)esp_push(e, &list, jh_span("core.untrackedCache=false"));
  for (size_t i = 0; args[i] != NULL && esp_ok(e); ++i)
    (void)esp_push(e, &list, jh_span(args[i]));
  (void)esp_storage(e, jb_string_assign(&g->error, "", 0));
  if (output != NULL)
    (void)esp_storage(e, jb_string_assign(output, "", 0));
  const esp_process_t process = {.program = g->git,
                                 .arguments = &list,
                                 .directory = directory,
                                 .environment = &g->child_env,
                                 .mode = output == NULL ? ESP_RUN_FORWARD
                                                        : ESP_RUN_CAPTURE,
                                 .out = output,
                                 .err = &g->error};
  const hal_status_t status = esp_process(e, &process, code);
  jh_list_destroy(&list);
  return status;
}

/* what, followed by the first line Git wrote to stderr for the last command
 * with captured output. */
static const char *git_reason(git_component_t *g, const char *what) {
  const jb_json_span_t first =
      esp_first_line(esp_strip(jh_string_span(&g->error)));
  return ESP_TEXT(&g->env, jh_span(what), jh_span(first.length ? ": " : ""),
                  first);
}

static bool git_ok(git_component_t *g, const char *directory,
                   const char *const args[], jb_string_t *output) {
  int code = -1;
  const hal_status_t status = git_run(g, directory, args, output, &code);
  return status == HAL_OK && code == 0;
}

static bool git_value(git_component_t *g, const char *directory,
                      const char *const args[], const char *expected) {
  jb_string_t output = {0};
  jh_esp_t *e = &g->env;
  const bool matching =
      esp_storage(e, jb_string_init(&output, jb_heap_allocator())) &&
      git_ok(g, directory, args, &output) &&
      jh_span_equal(esp_strip(jh_string_span(&output)), jh_span(expected));
  jb_string_destroy(&output);
  return matching;
}

static bool matching_origin(git_component_t *g, const char *directory,
                            const char *expected) {
  jb_string_t output = {0};
  const bool matching =
      esp_storage(&g->env, jb_string_init(&output, jb_heap_allocator())) &&
      git_ok(g, directory,
             GIT_ARGS("config", "--includes", "--null", "--get-all",
                      "remote.origin.url"),
             &output) &&
      strcmp(jb_string_data(&output), expected) == 0;
  jb_string_destroy(&output);
  return matching;
}

static const char *revision_problem(git_component_t *g, const char *directory,
                                    const char *reference) {
  jb_fs_info_t info = {0};
  const hal_status_t seen = jb_fs_status(directory, false, &info);
  if (seen == HAL_ENOENT)
    return "missing checkout";
  if (seen != HAL_OK || info.kind != JB_FS_DIRECTORY)
    return "cannot access checkout directory";
  const char *git = esp_join(&g->env, directory, ".git");
  if (jb_fs_status(git, false, &info) != HAL_OK ||
      (info.kind != JB_FS_DIRECTORY && info.kind != JB_FS_REGULAR))
    return "non-git directory";
  return git_value(g, directory, GIT_ARGS("rev-parse", "HEAD"), reference)
             ? NULL
             : "HEAD differs from the pin";
}

static bool valid_ref(const char *ref) {
  const size_t length = strspn(ref, "0123456789abcdef");
  return (length == 40 || length == 64) && ref[length] == '\0';
}

static bool relative_path(const char *path) {
  if (*path == '\0' || *path == '/' || strchr(path, '\\') || strchr(path, ':'))
    return false;
  while (*path != '\0') {
    const size_t size = strcspn(path, "/");
    if (size == 0 ||
        jh_span_equal((jb_json_span_t){path, size}, jh_span("..")) ||
        jh_span_equal((jb_json_span_t){path, size}, jh_span(".")))
      return false;
    path += size;
    if (*path == '/')
      ++path;
  }
  return true;
}

/* The paths are taken from the pinned tree. A directory replacing a tracked
 * parent could otherwise cause a read (and a match) outside the checkout. */
static bool confined(git_component_t *g, const char *directory,
                     const char *name, const char **path) {
  jh_esp_t *e = &g->env;
  if (!relative_path(name))
    return false;
  *path = esp_join(e, directory, name);
  const char *parent = esp_parent(e, *path);
  const char *canonical = esp_resolve(e, parent, directory);
  return esp_ok(e) && strcmp(parent, canonical) == 0;
}

static const char *next_field(const char **cursor, const char *end) {
  if (*cursor == NULL || *cursor == end)
    return NULL;
  const char *start = *cursor;
  const char *nul = memchr(start, '\0', (size_t)(end - start));
  *cursor = nul == NULL ? NULL : nul + 1;
  return nul == NULL ? NULL : start;
}

enum { GIT_BLOB_BATCH = 128 };

typedef struct {
  bool loaded, autocrlf, input, checkout_crlf;
} git_eol_t;

static bool crlf_allowed(const git_eol_t *options, const char *text,
                         const char *eol) {
  if (strcmp(text, "unset") == 0 || strcmp(eol, "lf") == 0)
    return false;
  if (strcmp(eol, "crlf") == 0 || options->autocrlf)
    return true;
  return (strcmp(text, "set") == 0 || strcmp(text, "auto") == 0) &&
         !options->input && options->checkout_crlf;
}

static bool bytes_hash(git_component_t *g, const char *directory,
                       const void *data, size_t size, const char *expected) {
  jh_esp_t *e = &g->env;
  if (g->scratch == NULL &&
      !esp_storage(e, jh_process_scratch(&g->scratch, e->failure)))
    return false;
  const char *file = esp_join(e, jb_temp_dir_path(g->scratch), "blob");
  bool changed = false;
  return esp_storage(e,
                     jb_file_write_atomic(file, data, size, false, &changed)) &&
         git_value(g, directory,
                   GIT_ARGS("hash-object", "--no-filters", "--", file),
                   expected);
}

static bool normalized_copy(git_component_t *g, const char *directory,
                            const git_blob_t *blob, const char *output) {
  jh_esp_t *e = &g->env;
  jb_file_data_t contents = {0};
  if (!esp_read(e, esp_join(e, directory, blob->path), &contents))
    return false;
  size_t size = 0;
  bool changed = false;
  bool prepared = false;
  if (contents.length != 0 &&
      memchr(contents.data, '\0', contents.length) == NULL) {
    for (size_t i = 0; i < contents.length; ++i)
      if (!(contents.data[i] == '\r' && i + 1 < contents.length &&
            contents.data[i + 1] == '\n'))
        contents.data[size++] = contents.data[i];
    prepared = size != contents.length &&
               esp_storage(e, jb_file_write_atomic(output, contents.data, size,
                                                   false, &changed));
  }
  jb_file_release(&contents);
  return prepared;
}

static bool eol_attribute(const char **cursor, const char *end,
                          const char *path, const char *name,
                          const char **value) {
  const char *file = next_field(cursor, end);
  const char *key = next_field(cursor, end);
  *value = next_field(cursor, end);
  return file != NULL && key != NULL && *value != NULL &&
         strcmp(file, path) == 0 && strcmp(key, name) == 0;
}

static bool crlf_batch(git_component_t *g, const char *directory,
                       const git_blob_t *const blobs[], size_t count,
                       git_eol_t *options, const git_blob_t **mismatch) {
  jh_esp_t *e = &g->env;
  const char *attr[GIT_BLOB_BATCH + 6] = {"check-attr", "-z", "text", "eol",
                                          "--"};
  const char *copies[GIT_BLOB_BATCH];
  for (size_t i = 0; i < count; ++i)
    attr[i + 5] = blobs[i]->path;
  if (!options->loaded) {
    options->autocrlf = git_value(
        g, directory, GIT_ARGS("config", "--bool", "--get", "core.autocrlf"),
        "true");
    options->input = git_value(
        g, directory, GIT_ARGS("config", "--get", "core.autocrlf"), "input");
#ifdef _WIN32
    options->checkout_crlf =
        !git_value(g, directory, GIT_ARGS("config", "--get", "core.eol"), "lf");
#else
    options->checkout_crlf = git_value(
        g, directory, GIT_ARGS("config", "--get", "core.eol"), "crlf");
#endif
    options->loaded = true;
  }
  jb_string_t output = {0};
  bool clean = esp_storage(e, jb_string_init(&output, jb_heap_allocator())) &&
               git_ok(g, directory, attr, &output);
  const char *cursor = jb_string_data(&output);
  const char *end = cursor + jb_string_size(&output);
  if (clean && g->scratch == NULL)
    clean = esp_storage(e, jh_process_scratch(&g->scratch, e->failure));
  for (size_t i = 0; clean && i < count; ++i) {
    const char *text = NULL, *eol = NULL;
    const git_blob_t *blob = blobs[i];
    const char *copy =
        esp_join(e, jb_temp_dir_path(g->scratch),
                 ESP_TEXT(e, jh_span("crlf-"), jh_span(esp_decimal(e, i))));
    copies[i] = copy;
    clean = eol_attribute(&cursor, end, blob->path, "text", &text) &&
            eol_attribute(&cursor, end, blob->path, "eol", &eol) &&
            crlf_allowed(options, text, eol) &&
            normalized_copy(g, directory, blob, copy);
    if (!clean)
      *mismatch = blob;
  }
  clean = clean && cursor == end;
  for (size_t from = 0; clean && from < count;) {
    const char *hash[GIT_BLOB_BATCH + 4] = {"hash-object", "--no-filters",
                                            "--"};
    size_t index = 3, bytes = 0;
    const size_t first = from;
    while (from < count && bytes < 12000) {
      hash[index++] = copies[from++];
      bytes += strlen(hash[index - 1]) + 3;
    }
    clean = git_ok(g, directory, hash, &output);
    cursor = jb_string_data(&output);
    for (size_t i = first; clean && i < from; ++i) {
      const char *lf = strchr(cursor, '\n');
      clean = lf != NULL && jh_span_equal(esp_strip((jb_json_span_t){
                                              cursor, (size_t)(lf - cursor)}),
                                          jh_span(blobs[i]->hash));
      if (clean)
        cursor = lf + 1;
      else
        *mismatch = blobs[i];
    }
    clean = clean && *cursor == '\0';
  }
  jb_string_destroy(&output);
  return clean;
}

static bool check_blobs(git_component_t *g, const char *directory,
                        const jb_vector_t *blobs, const char **problem) {
  jb_string_t output = {0};
  git_eol_t options = {0};
  const size_t count = jb_vector_size(blobs);
  bool clean =
      esp_storage(&g->env, jb_string_init(&output, jb_heap_allocator()));
  for (size_t at = 0; clean && at < count;) {
    const char *args[GIT_BLOB_BATCH + 4] = {"hash-object", "--no-filters",
                                            "--"};
    const git_blob_t *different[GIT_BLOB_BATCH];
    size_t index = 3, bytes = 0, pending = 0;
    const size_t first = at;
    while (at < count && index < COUNTOF(args) - 1 && bytes < 12000) {
      const git_blob_t *file = jb_vector_const_at(blobs, at++);
      args[index++] = file->path;
      bytes += strlen(file->path) + 3;
    }
    clean = git_ok(g, directory, args, &output);
    const char *line = jb_string_data(&output);
    const git_blob_t *mismatch = NULL;
    for (size_t i = first; clean && i < at; ++i) {
      const git_blob_t *file = jb_vector_const_at(blobs, i);
      const char *lf = strchr(line, '\n');
      const bool match =
          lf != NULL &&
          jh_span_equal(esp_strip((jb_json_span_t){line, (size_t)(lf - line)}),
                        jh_span(file->hash));
      if (lf == NULL || (file->link && !match)) {
        clean = false;
        mismatch = file;
        break;
      }
      if (!match)
        different[pending++] = file;
      line = lf + 1;
    }
    clean = clean && *line == '\0';
    if (clean && pending != 0)
      clean = crlf_batch(g, directory, different, pending, &options, &mismatch);
    if (mismatch != NULL)
      *problem = esp_join(&g->env, directory, mismatch->path);
  }
  jb_string_destroy(&output);
  return clean;
}

static hal_status_t found_entry(void *context, const char *name,
                                const jb_fs_info_t *info) {
  (void)name;
  (void)info;
  *(bool *)context = true;
  return HAL_OK;
}

static bool clean_checkout(git_component_t *g, const char *directory,
                           const char *repo, const char *reference,
                           unsigned depth, const char **problem);

static const char *submodule_url(git_component_t *g, const char *directory,
                                 const char *repo, const char *reference,
                                 const char *name) {
  jh_esp_t *e = &g->env;
  const char *blob = ESP_TEXT(e, jh_span(reference), jh_span(":.gitmodules"));
  jb_string_t output = {0}, url = {0};
  const char *result = NULL;
  if (esp_storage(e, jb_string_init(&output, jb_heap_allocator())) &&
      esp_storage(e, jb_string_init(&url, jb_heap_allocator())) &&
      git_ok(g, directory,
             GIT_ARGS("config", "--null", "--blob", blob, "--get-regexp",
                      "^submodule\\..*\\.path$"),
             &output)) {
    const char *cursor = jb_string_data(&output);
    const char *end = cursor + jb_string_size(&output);
    const char *entry;
    while ((entry = next_field(&cursor, end)) != NULL) {
      const char *separator = strchr(entry, '\n');
      if (separator == NULL || (size_t)(separator - entry) <= 5 ||
          strcmp(separator + 1, name) != 0)
        continue;
      const char *key = ESP_TEXT(
          e, ((jb_json_span_t){entry, (size_t)(separator - entry) - 5}),
          jh_span(".url"));
      if (git_ok(g, directory, GIT_ARGS("config", "--blob", blob, "--get", key),
                 &url)) {
        const char *relative = ESP_TEXT(e, esp_strip(jh_string_span(&url)));
        if (esp_storage(e, jh_git_relative_url(repo, relative, &url)))
          result = ESP_TEXT(e, jh_string_span(&url));
      }
      break;
    }
  }
  jb_string_destroy(&url);
  jb_string_destroy(&output);
  return result;
}

static bool check_submodule(git_component_t *g, const char *directory,
                            const char *repo, const char *reference,
                            const char *name, const char *path,
                            const char *hash, unsigned depth,
                            const char **problem) {
  jh_esp_t *e = &g->env;
  jb_fs_info_t info = {0};
  const hal_status_t seen =
      jb_fs_status(esp_join(e, path, ".git"), false, &info);
  if (seen == HAL_ENOENT) {
    bool occupied = false;
    return jb_fs_list(path, found_entry, &occupied) == HAL_OK && !occupied;
  }
  if (seen != HAL_OK)
    return false;
  const char *url = submodule_url(g, directory, repo, reference, name);
  return url != NULL && clean_checkout(g, path, url, hash, depth + 1, problem);
}

static bool check_link(git_component_t *g, const char *directory,
                       const char *path, const char *hash) {
#ifndef _WIN32
  jb_string_t target = {0};
  const bool matches =
      esp_storage(&g->env, jb_string_init(&target, jb_heap_allocator())) &&
      jh_read_link(path, &target) == HAL_OK &&
      bytes_hash(g, directory, jb_string_data(&target), jb_string_size(&target),
                 hash);
  jb_string_destroy(&target);
  return matches;
#else
  /* Normal Git for Windows checkouts store links as regular files. Delegate
   * reparse-point decoding to CMake for installations with symlinks enabled. */
  jh_esp_t *e = &g->env;
  if (g->scratch == NULL &&
      !esp_storage(e, jh_process_scratch(&g->scratch, e->failure)))
    return false;
  const char *script =
      esp_join(e, jb_temp_dir_path(g->scratch), "read-link.cmake");
  const char *result = esp_join(e, jb_temp_dir_path(g->scratch), "target.txt");
  const char *body = "file(READ_SYMLINK \"${INPUT}\" target)\n"
                     "string(REPLACE \"\\\\\" \"/\" target \"${target}\")\n"
                     "file(WRITE \"${OUTPUT}\" \"${target}\")\n";
  const char *cmake = esp_find_program(e, &g->child_env, "cmake");
  if (cmake == NULL || !esp_write_text(e, script, jh_span(body)))
    return false;
  jb_vector_t args = {0};
  int code = -1;
  jb_file_data_t contents = {0};
  bool matches = false;
  if (esp_list_init(e, &args) &&
      esp_push(e, &args,
               jh_span(ESP_TEXT(e, jh_span("-DINPUT="), jh_span(path)))) &&
      esp_push(e, &args,
               jh_span(ESP_TEXT(e, jh_span("-DOUTPUT="), jh_span(result)))) &&
      esp_push(e, &args, jh_span("-P")) &&
      esp_push(e, &args, jh_span(script))) {
    const esp_process_t process = {.program = cmake,
                                   .arguments = &args,
                                   .directory = directory,
                                   .environment = &g->child_env};
    if (esp_process(e, &process, &code) == HAL_OK && code == 0 &&
        esp_read(e, result, &contents))
      matches = bytes_hash(g, directory, contents.data, contents.length, hash);
  }
  jb_file_release(&contents);
  jh_list_destroy(&args);
  return matches;
#endif
}

static bool check_entry(git_component_t *g, const char *directory,
                        const char *repo, const char *reference,
                        const char *entry, jb_vector_t *blobs, unsigned depth,
                        const char **problem) {
  jh_esp_t *e = &g->env;
  const char *name = strchr(entry, '\t');
  const char *hash = strrchr(entry, ' ');
  if (name == NULL || hash == NULL || hash >= name) {
    /* Locate the hash within the header when the filename contains spaces. */
    const char *first = strchr(entry, ' ');
    hash = first == NULL ? NULL : strchr(first + 1, ' ');
  }
  if (name == NULL || hash == NULL || hash >= name)
    return false;
  hash = ESP_TEXT(e, ((jb_json_span_t){hash + 1, (size_t)(name - hash) - 1}));
  ++name;
  const char *path = NULL;
  jb_fs_info_t info = {0};
  bool clean = valid_ref(hash) && confined(g, directory, name, &path) &&
               jb_fs_status(path, false, &info) == HAL_OK;
  if (clean && strncmp(entry, "160000 commit ", 14) == 0)
    clean = info.kind == JB_FS_DIRECTORY &&
            check_submodule(g, directory, repo, reference, name, path, hash,
                            depth, problem);
  else if (clean) {
    const bool link = strncmp(entry, "120000 blob ", 12) == 0;
    if (link && info.kind == JB_FS_LINK)
      clean = check_link(g, directory, path, hash);
    else if (info.kind != JB_FS_REGULAR ||
             (link &&
              !git_value(g, directory,
                         GIT_ARGS("config", "--bool", "--get", "core.symlinks"),
                         "false")))
      clean = false;
    else if (link || strncmp(entry, "100644 blob ", 12) == 0 ||
             strncmp(entry, "100755 blob ", 12) == 0) {
      const git_blob_t blob = {name, hash, link};
      clean = esp_storage(e, jb_vector_append(blobs, &blob, 1));
    } else
      clean = false;
  }
  if (!clean && *problem == NULL)
    *problem = ESP_TEXT(e, jh_span(directory), jh_span("/"), jh_span(name));
  return clean;
}

static bool clean_checkout(git_component_t *g, const char *directory,
                           const char *repo, const char *reference,
                           unsigned depth, const char **problem) {
  if (depth > 32 || revision_problem(g, directory, reference) != NULL ||
      !matching_origin(g, directory, repo)) {
    if (*problem == NULL)
      *problem = ESP_TEXT(&g->env, jh_span("unexpected revision or origin in "),
                          jh_span(directory));
    return false;
  }
  if (!git_value(g, directory,
                 GIT_ARGS("diff-index", "--cached", "--no-ext-diff",
                          "--no-textconv", "--name-status", reference, "--"),
                 "")) {
    *problem = ESP_TEXT(&g->env, jh_span("index differs from HEAD in "),
                        jh_span(directory));
    return false;
  }
  if (!git_value(g, directory, GIT_ARGS("ls-files", "--others", "-z"), "")) {
    *problem =
        ESP_TEXT(&g->env, jh_span("untracked files in "), jh_span(directory));
    return false;
  }
  jh_esp_t *e = &g->env;
  directory = esp_resolve(e, directory, e->repo_root);
  jb_string_t tree = {0};
  jb_vector_t blobs = {0};
  bool clean =
      esp_storage(e, jb_string_init(&tree, jb_heap_allocator())) &&
      esp_storage(
          e, jb_vector_init(&blobs, sizeof(git_blob_t), jb_heap_allocator())) &&
      git_ok(g, directory, GIT_ARGS("ls-tree", "-rz", reference), &tree);
  const char *cursor = jb_string_data(&tree);
  const char *end = cursor + jb_string_size(&tree);
  while (clean && cursor != end) {
    const char *entry = next_field(&cursor, end);
    clean = entry != NULL && check_entry(g, directory, repo, reference, entry,
                                         &blobs, depth, problem);
  }
  if (clean)
    clean = check_blobs(g, directory, &blobs, problem);
  jb_vector_destroy(&blobs);
  jb_string_destroy(&tree);
  return clean;
}

typedef struct {
  const char *repo, *ref, *version, *mode, *path;
  jb_json_tree_view_t required;
  jb_vector_t submodules;
  bool recursive, clean, external, preserve_changes, esp_idf;
} git_pin_t;

static const char *field(jh_esp_t *e, jb_json_tree_view_t object,
                         const char *key) {
  jb_json_span_t value = {0};
  return jh_json_string(jh_json_field(object, key), &value) ? ESP_TEXT(e, value)
                                                            : "";
}

static bool folded_equal(jb_json_span_t a, jb_json_span_t b) {
  if (a.length != b.length)
    return false;
  for (size_t i = 0; i < a.length; ++i)
    if (jh_ascii_to_upper(a.data[i]) != jh_ascii_to_upper(b.data[i]))
      return false;
  return true;
}

static bool flag(jb_json_tree_view_t object, const char *key) {
  bool value = false;
  return jb_json_tree_get_bool(jh_json_field(object, key), &value) == HAL_OK &&
         value;
}

static const char *pin_value(jh_esp_t *e, const jb_vector_t *keys,
                             const jb_vector_t *values, const char *prefix,
                             const char *suffix) {
  const char *key = ESP_TEXT(e, jh_span(prefix), jh_span(suffix));
  const char *value = esp_pin_value(keys, values, key);
  return value == NULL ? "" : ESP_TEXT(e, jh_span(value));
}

static bool parse_pin(jh_cli_t *ctx, git_component_t *g,
                      const char *dependencies, jb_json_tree_view_t catalog,
                      jb_json_tree_view_t spec, const char *checkout,
                      git_pin_t *pin) {
  jh_esp_t *e = &g->env;
  const char *config = field(e, spec, "config");
  const char *prefix = field(e, spec, "prefix");
  const char *name = field(e, spec, "id");
  const char *config_root = esp_join(e, e->repo_root, "third_party");
  const char *supplied_dir = NULL;
  if (*config == '\0') {
    const jb_json_tree_view_t supplied =
        jh_json_field(jh_json_field(catalog, "jhbasePins"), name);
    config = field(e, supplied, "config");
    supplied_dir = field(e, supplied, "directory");
    const char *override = esp_environment_get(&g->child_env, "JH_JHBASE_DIR");
    const char *base = override != NULL && *override != '\0'
                           ? esp_resolve(e, override, e->repo_root)
                           : NULL;
    if (base == NULL && *config != '\0') {
      jb_vector_t base_keys = {0}, base_values = {0};
      const char *pin_file = esp_join(e, config_root, "jhbase_version.conf");
      if (esp_read_pins(e, pin_file, &base_keys, &base_values)) {
        const char *dir =
            pin_value(e, &base_keys, &base_values, "JHBASE", "_DIR");
        if (relative_path(dir))
          base = esp_join(e, dependencies, dir);
      }
      jh_list_destroy(&base_keys);
      jh_list_destroy(&base_values);
    }
    if (base != NULL)
      config_root = esp_join(e, base, "third_party");
  }
  if (!relative_path(config) || *prefix == '\0')
    return ESP_FAIL(e, jh_span("missing native component pin for "),
                    jh_span(name));
  jb_vector_t keys = {0}, values = {0};
  const char *file = esp_join(e, config_root, config);
  if (esp_read_pins(e, file, &keys, &values)) {
    pin->repo = pin_value(e, &keys, &values, prefix, "_REPO");
    pin->ref = pin_value(e, &keys, &values, prefix, "_REF");
    pin->version = pin_value(e, &keys, &values, prefix, "_VERSION");
    const char *dir = supplied_dir != NULL
                          ? supplied_dir
                          : pin_value(e, &keys, &values, prefix, "_DIR");
    const char *sdk_var = strcmp(name, "pico-sdk") == 0  ? "JH_PICO_SDK_DIR"
                          : strcmp(name, "esp-idf") == 0 ? "JH_ESP_IDF_DIR"
                          : strcmp(name, "freertos") == 0
                              ? "JH_FREERTOS_KERNEL_DIR"
                          : strcmp(name, "jhbase") == 0 ? "JH_JHBASE_DIR"
                                                        : NULL;
    const bool selected =
        checkout == NULL && ctx->args.present[opt_component_dir];
    const char *override = checkout != NULL ? checkout
                           : selected ? ctx->args.values[opt_component_dir]
                           : sdk_var == NULL
                               ? NULL
                               : esp_environment_get(&g->child_env, sdk_var);
    const bool overridden = override != NULL && *override != '\0';
    /* Like --dir of the Python manager: a selected SDK or jhbase checkout
     * belongs to the caller, any other component is prepared there. That
     * directory can hold the caller's files, so a checkout there is replaced
     * only when clean and kept unless jh installed it unchanged. */
    pin->external = overridden && (checkout != NULL || sdk_var != NULL);
    const bool prepared_there = selected && !pin->external;
    pin->preserve_changes = pin->preserve_changes || prepared_there;
    /* Resolved like Path.resolve(), so that "dir/" and "." name the
     * directory itself; Windows keeps a trailing separator there. */
    if (*pin->repo != '\0' && pin->repo[0] != '-' && valid_ref(pin->ref) &&
        *pin->version != '\0' && relative_path(dir))
      pin->path = jh_cli_path(ctx, overridden ? override : dir,
                              selected     ? ctx->base
                              : overridden ? e->repo_root
                                           : dependencies,
                              prepared_there);
    /* The CLI owns the path: it outlives this component run. */
    if (prepared_there && pin->path != NULL)
      pin->path = jh_cli_text(
          ctx, JH_PARTS(((jb_json_span_t){
                   pin->path, jh_build_trimmed_length(pin->path)})));
    pin->mode = field(e, spec, "versionValidator");
    pin->required = jh_json_field(spec, "requiredPaths");
    pin->clean = flag(spec, "clean");
    pin->recursive = flag(spec, "recursiveSubmodules");
    const char *selection = field(e, spec, "submodulesKey");
    if (pin->path == NULL || !esp_list_init(e, &pin->submodules))
      (void)ESP_FAIL(e, jh_span("invalid component pin: "), jh_span(file));
    if (ctx->args.present[opt_submodules] && pin->recursive)
      (void)ESP_FAIL(e,
                     jh_span("recursive component requires all submodules: "),
                     jh_span(name));
    const char *list =
        ctx->args.present[opt_submodules] ? ctx->args.values[opt_submodules]
        : *selection == '\0'              ? NULL
                             : esp_pin_value(&keys, &values, selection);
    while (list != NULL && *list != '\0' && esp_ok(e)) {
      list += strspn(list, " \t");
      if (*list == '\0')
        break;
      const size_t size = strcspn(list, " \t");
      const char *sub = ESP_TEXT(e, ((jb_json_span_t){list, size}));
      if (!relative_path(sub))
        (void)ESP_FAIL(e, jh_span("invalid submodule path: "), jh_span(sub));
      else
        (void)esp_push(e, &pin->submodules, jh_span(sub));
      list += size;
    }
  }
  jh_list_destroy(&keys);
  jh_list_destroy(&values);
  return esp_ok(e);
}

static bool read_version(git_component_t *g, const git_pin_t *pin,
                         const char *directory) {
  struct {
    const char *mode, *file, *pattern, *prefix;
  } const formats[] = {{"littlefs", "lfs.h",
                        "(?m)^#define\\s+LFS_VERSION\\s+(0x[0-9a-fA-F]+)",
                        NULL},
                       {"lwip", "src/include/lwip/init.h",
                        "(?m)^#define\\s+LWIP_VERSION_", "REVISION"},
                       {"freertos", "include/task.h",
                        "tskKERNEL_VERSION_NUMBER\\s+\"([^\"]+)\"", NULL},
                       {"pico", "pico_sdk_version.cmake",
                        "(?m)^[ \\t]*set\\(PICO_SDK_VERSION_", "REVISION"},
                       {"esp-idf", "tools/cmake/version.cmake",
                        "(?m)^[ \\t]*set\\(IDF_VERSION_", "PATCH"}};
  jh_esp_t *e = &g->env;
  for (size_t i = 0; i < COUNTOF(formats); ++i) {
    if (strcmp(pin->mode, formats[i].mode) != 0)
      continue;
    jb_file_data_t contents = {0};
    const char *file = esp_join(e, directory, formats[i].file);
    if (!esp_read(e, file, &contents))
      return false;
    const jb_json_span_t input = {(const char *)contents.data, contents.length};
    jb_json_span_t values[3] = {0};
    const char *expected = pin->version;
    bool matches = false;
    if (formats[i].prefix != NULL) {
      const char *const parts[] = {"MAJOR", "MINOR", formats[i].prefix};
      for (size_t part = 0; part < COUNTOF(parts); ++part) {
        const char *pattern =
            ESP_TEXT(e, jh_span(formats[i].pattern), jh_span(parts[part]),
                     jh_span("\\s+(\\d+)"));
        (void)esp_search(e, pattern, input, false, &values[part], NULL);
      }
      if (values[0].length && values[1].length && values[2].length)
        matches =
            strcmp(expected, ESP_TEXT(e, values[0], jh_span("."), values[1],
                                      jh_span("."), values[2])) == 0;
    } else if (esp_search(e, formats[i].pattern, input, false, &values[0],
                          NULL)) {
      if (strcmp(pin->mode, "littlefs") == 0) {
        char *separator = NULL;
        const unsigned long major = strtoul(expected, &separator, 10);
        char binary_version[11];
        if (separator != expected && *separator == '.') {
          const char *start = separator + 1;
          char *end = NULL;
          const unsigned long minor = strtoul(start, &end, 10);
          if (end != start && (*end == '\0' || *end == '.') && major <= 65535 &&
              minor <= 65535) {
            (void)snprintf(binary_version, sizeof(binary_version),
                           "0x%04lx%04lx", major, minor);
            matches = folded_equal(values[0], jh_span(binary_version));
          }
        }
      } else {
        matches = jh_span_equal(values[0], jh_span(expected));
      }
    }
    jb_file_release(&contents);
    return matches;
  }
  return *pin->mode == '\0';
}

typedef enum {
  SUBMODULE_CHECK,
  SUBMODULE_INITIALIZE,
  SUBMODULE_UPDATE
} submodule_action_t;

static bool submodule_status(git_component_t *g, const char *directory,
                             const char *name, submodule_action_t action,
                             bool recursive) {
  const char *const status_recursive[] = {"submodule", "status", "--recursive",
                                          NULL};
  const char *const status_one[] = {"submodule", "status", "--", name, NULL};
  jb_string_t output = {0};
  const bool listed =
      esp_storage(&g->env, jb_string_init(&output, jb_heap_allocator())) &&
      git_ok(g, directory, recursive ? status_recursive : status_one, &output);
  const char *line = jb_string_data(&output);
  bool ready = listed && *line != '\0';
  bool missing_only = ready;
  while (listed && *line != '\0') {
    ready = ready && *line == ' ';
    missing_only = missing_only && (*line == ' ' || *line == '-');
    const char *newline = strchr(line, '\n');
    if (newline == NULL)
      break;
    line = newline + 1;
  }
  jb_string_destroy(&output);
  if (ready || action == SUBMODULE_CHECK ||
      (action == SUBMODULE_INITIALIZE && !missing_only))
    return ready;
  const char *const update_recursive[] = {"-c",          "core.autocrlf=false",
                                          "-c",          "core.eol=lf",
                                          "submodule",   "update",
                                          "--init",      "--checkout",
                                          "--recursive", "--depth",
                                          "1",           NULL};
  const char *const update_one[] = {"-c",        "core.autocrlf=false",
                                    "-c",        "core.eol=lf",
                                    "submodule", "update",
                                    "--init",    "--checkout",
                                    "--depth",   "1",
                                    "--",        name,
                                    NULL};
  return git_ok(g, directory, recursive ? update_recursive : update_one,
                NULL) &&
         submodule_status(g, directory, name, SUBMODULE_CHECK, recursive);
}

static bool check_pin(git_component_t *g, const git_pin_t *pin,
                      const char *directory, submodule_action_t action,
                      bool exact, const char **problem) {
  *problem = revision_problem(g, directory, pin->ref);
  if (*problem != NULL)
    return false;
  if (!matching_origin(g, directory, pin->repo)) {
    *problem = "configured origin differs from the pin";
    return false;
  }
  if (pin->recursive && !submodule_status(g, directory, NULL, action, true)) {
    *problem = "recursive submodules are missing or differ from the pin";
    return false;
  }
  for (size_t i = 0; i < jb_vector_size(&pin->submodules); ++i)
    if (!submodule_status(g, directory, esp_at(&pin->submodules, i), action,
                          false)) {
      *problem = esp_at(&pin->submodules, i);
      return false;
    }
  jh_esp_t *e = &g->env;
  for (size_t i = 0; i < jh_json_count(pin->required); ++i) {
    jb_json_span_t part = {0};
    if (!jh_json_string(jh_json_item(pin->required, i), &part))
      return false;
    const char *name = ESP_TEXT(e, part);
    if (!relative_path(name) || !esp_exists(esp_join(e, directory, name))) {
      *problem = name;
      return false;
    }
  }
  return (!exact ||
          clean_checkout(g, directory, pin->repo, pin->ref, 0, problem)) &&
         read_version(g, pin, directory);
}

static bool ensure_external(git_component_t *g, const git_pin_t *pin,
                            bool initialize, bool exact, bool *changed,
                            const char **problem) {
  if (check_pin(g, pin, pin->path, SUBMODULE_CHECK, exact, problem))
    return true;
  if (!initialize || !esp_ok(&g->env))
    return false;
  /* Verify .gitmodules and all present sources before asking Git to
   * initialize missing modules. An empty gitlink is valid here. */
  *problem = NULL;
  if (!clean_checkout(g, pin->path, pin->repo, pin->ref, 0, problem) ||
      !check_pin(g, pin, pin->path, SUBMODULE_INITIALIZE, true, problem))
    return false;
  *changed = true;
  return true;
}

#define FETCH_ATTEMPTS 3u
#define FETCH_RETRY_MS 2000u

/* Fetch the pin from origin. A stalled connection or a failed name lookup
 * passes, so Git that ran and failed is run FETCH_ATTEMPTS times in all;
 * Git that could not start or was canceled is not run again. */
static bool fetch_origin(git_component_t *g, const git_pin_t *pin,
                         const char *staging) {
  jh_esp_t *e = &g->env;
  const char *const *fetch =
      GIT_ARGS("fetch", "--no-tags", "--depth", "1", "--", "origin", pin->ref);
  for (unsigned attempt = 1u;; ++attempt) {
    int code = -1;
    const hal_status_t status = git_run(g, staging, fetch, NULL, &code);
    if (status == HAL_OK && code == 0)
      return true;
    if (status != HAL_OK || attempt == FETCH_ATTEMPTS)
      return false;
    fprintf(e->log,
            "Fetching %s failed; retrying in %u s (attempt %u of %u).\n",
            pin->repo, FETCH_RETRY_MS / 1000u, attempt + 1u, FETCH_ATTEMPTS);
    fflush(e->log);
    const hal_status_t waited = jh_process_wait(
        FETCH_RETRY_MS, e->options->canceled, e->options->cancel_context);
    if (waited != HAL_OK) {
      (void)jh_fail_text(e->failure, waited, 130, "canceled");
      return false;
    }
  }
}

static bool prepare(git_component_t *g, const git_pin_t *pin,
                    const char *staging, const char **problem) {
  const bool local = revision_problem(g, pin->path, pin->ref) == NULL;
  const char *format = strlen(pin->ref) == 40 ? "--object-format=sha1"
                                              : "--object-format=sha256";
  if (!git_ok(g, staging, GIT_ARGS("init", "-q", "--template=", format),
              NULL) ||
      !git_ok(g, staging, GIT_ARGS("config", "core.autocrlf", "false"), NULL) ||
      !git_ok(g, staging, GIT_ARGS("config", "core.eol", "lf"), NULL) ||
      !git_ok(g, staging, GIT_ARGS("remote", "add", "--", "origin", pin->repo),
              NULL) ||
      !matching_origin(g, staging, pin->repo))
    return false;
  /* The objects of a checkout at the pin are reused, unless they are damaged.
   */
  jb_string_t quiet = {0};
  const bool reused =
      local &&
      esp_storage(&g->env, jb_string_init(&quiet, jb_heap_allocator())) &&
      git_ok(g, staging,
             GIT_ARGS("fetch", "--no-tags", "--depth", "1", "--", pin->path,
                      pin->ref),
             &quiet);
  jb_string_destroy(&quiet);
  if (!reused && !fetch_origin(g, pin, staging))
    return ESP_FAIL(&g->env, jh_span("cannot fetch the pinned commit "),
                    jh_span(pin->ref), jh_span(" from "), jh_span(pin->repo));
  return git_ok(g, staging, GIT_ARGS("checkout", "--detach", "FETCH_HEAD"),
                NULL) &&
         check_pin(g, pin, staging, SUBMODULE_UPDATE, true, problem);
}

static bool repair_existing_checkout(git_component_t *g, const git_pin_t *pin,
                                     bool *changed, const char **problem) {
  jh_esp_t *e = &g->env;
  jb_string_t origin = {0};
  if (!esp_storage(e, jb_string_init(&origin, jb_heap_allocator())))
    return false;
  const bool has_origin = git_ok(g, pin->path, ORIGIN, &origin);
  const char *previous = jb_string_data(&origin);
  const bool same_origin = has_origin && strcmp(previous, pin->repo) == 0;
  if (has_origin && !same_origin &&
      jb_string_size(&origin) != strlen(previous) + 1) {
    *problem = "origin has multiple fetch URLs; set the pinned URL first";
    jb_string_destroy(&origin);
    return false;
  }
  if (!same_origin && !git_ok(g, pin->path,
                              GIT_ARGS("config", "--local",
                                       has_origin ? "--replace-all" : "--add",
                                       "remote.origin.url", pin->repo),
                              NULL)) {
    jb_string_destroy(&origin);
    return false;
  }
  const bool ready =
      check_pin(g, pin, pin->path, SUBMODULE_INITIALIZE, false, problem);
  if (!ready && !same_origin && esp_ok(e)) {
    const char *const *restore =
        has_origin
            ? GIT_ARGS("config", "--local", "--replace-all",
                       "remote.origin.url", previous)
            : GIT_ARGS("config", "--local", "--unset-all", "remote.origin.url");
    if (!git_ok(g, pin->path, restore, NULL))
      *problem = "repair failed and the previous origin could not be restored";
  }
  jb_string_destroy(&origin);
  if (!ready)
    return false;
  *changed = true;
  return true;
}

/* The target of the .git file entry, or NULL unless it is a relative path:
 * an absolute one leads to Git data outside the checkout. */
static const char *gitfile_target(git_component_t *g, const char *entry) {
  jh_esp_t *e = &g->env;
  jb_file_data_t contents = {0};
  const jb_json_span_t prefix = jh_span("gitdir: ");
  const bool read = esp_read(e, entry, &contents);
  const jb_json_span_t value = {(const char *)contents.data, contents.length};
  const char *target =
      read && value.length > prefix.length &&
              memcmp(value.data, prefix.data, prefix.length) == 0
          ? ESP_TEXT(e,
                     esp_strip((jb_json_span_t){value.data + prefix.length,
                                                value.length - prefix.length}))
          : "";
  jb_file_release(&contents);
  return *target == '\0' || esp_absolute(target) || strchr(target, ':') != NULL
             ? NULL
             : target;
}

/* The real path of the common Git directory of the checkout in directory, or
 * NULL when Git does not read the checkout's own metadata there: with a broken
 * .git, Git reports a repository above the checkout instead. *unsafe is set
 * for a .git file that leads out of the checkout. */
static const char *checkout_common_dir(git_component_t *g,
                                       const char *directory, bool *unsafe) {
  jh_esp_t *e = &g->env;
  const char *own = esp_join(e, directory, ".git");
  jb_fs_info_t info = {0};
  (void)esp_storage(e, jb_string_assign(&g->error, "", 0));
  if (jb_fs_status(own, false, &info) != HAL_OK)
    return NULL;
  if (info.kind == JB_FS_REGULAR) {
    const char *target = gitfile_target(g, own);
    if (target == NULL) {
      *unsafe = true;
      return NULL;
    }
    own = esp_join(e, directory, target);
  }
  jb_string_t output = {0};
  const char *common = NULL;
  if (esp_storage(e, jb_string_init(&output, jb_heap_allocator())) &&
      git_ok(g, directory,
             GIT_ARGS("rev-parse", "--path-format=absolute", "--git-dir",
                      "--git-common-dir"),
             &output)) {
    const char *text = jb_string_data(&output);
    const char *lf = strchr(text, '\n');
    const char *found =
        lf == NULL
            ? ""
            : ESP_TEXT(e,
                       esp_strip((jb_json_span_t){text, (size_t)(lf - text)}));
    const char *real = *found == '\0' ? "" : esp_resolve(e, found, directory);
    const char *mine = esp_resolve(e, own, directory);
    /* The same path, compared like the paths of the platform. */
    if (*real != '\0' && esp_inside(real, mine) && esp_inside(mine, real))
      common =
          esp_resolve(e, ESP_TEXT(e, esp_strip(jh_span(lf + 1))), directory);
  }
  jb_string_destroy(&output);
  return common != NULL && esp_ok(e) ? common : NULL;
}

static bool clean_existing_checkout(git_component_t *g, const char *directory,
                                    const char **problem) {
  jb_string_t output = {0};
  jh_esp_t *e = &g->env;
  bool unsafe = false;
  if (checkout_common_dir(g, directory, &unsafe) == NULL) {
    *problem =
        unsafe ? "its .git file leads out of the checkout"
               : git_reason(g, "Git cannot read the metadata of the checkout");
    return false;
  }
  bool clean = esp_storage(e, jb_string_init(&output, jb_heap_allocator()));
  const char *revision =
      clean && git_ok(g, directory, GIT_ARGS("rev-parse", "HEAD"), &output)
          ? ESP_TEXT(e, esp_strip(jh_string_span(&output)))
          : "";
  if (clean && !valid_ref(revision)) {
    *problem = git_reason(g, "Git cannot read HEAD");
    clean = false;
  } else if (clean && !git_ok(g, directory, ORIGIN, &output)) {
    *problem = "no origin URL is configured";
    clean = false;
  }
  clean = clean && esp_ok(e) &&
          clean_checkout(g, directory, jb_string_data(&output), revision, 0,
                         problem);
  jb_string_destroy(&output);
  return clean;
}

typedef bool (*git_checkout_visit_t)(git_component_t *, const char *, void *);

static bool walk_checkouts(git_component_t *g, const char *directory,
                           unsigned depth, git_checkout_visit_t visit,
                           void *context) {
  if (depth > 32 || !visit(g, directory, context))
    return false;
  jb_string_t tree = {0};
  bool ok = esp_storage(&g->env, jb_string_init(&tree, jb_heap_allocator())) &&
            git_ok(g, directory, GIT_ARGS("ls-tree", "-rz", "HEAD"), &tree);
  const char *cursor = jb_string_data(&tree);
  const char *end = cursor + jb_string_size(&tree);
  while (ok && cursor != end) {
    const char *entry = next_field(&cursor, end);
    if (entry == NULL) {
      ok = false;
    } else if (strncmp(entry, "160000 ", 7) == 0) {
      const char *name = strchr(entry, '\t');
      const char *path = NULL;
      jb_fs_info_t info = {0};
      ok = name != NULL && confined(g, directory, name + 1, &path);
      if (ok) {
        const hal_status_t worktree = jb_fs_status(path, false, &info);
        if (worktree == HAL_ENOENT)
          continue;
        if (worktree != HAL_OK || info.kind != JB_FS_DIRECTORY) {
          ok = false;
          continue;
        }
        const char *git = esp_join(&g->env, path, ".git");
        const hal_status_t seen = jb_fs_status(git, false, &info);
        ok = seen == HAL_ENOENT ||
             (seen == HAL_OK &&
              (info.kind == JB_FS_DIRECTORY || info.kind == JB_FS_REGULAR) &&
              walk_checkouts(g, path, depth + 1, visit, context));
      }
    }
  }
  jb_string_destroy(&tree);
  return ok;
}

typedef struct {
  const char *root;
  size_t attached, stored;
  /* Found Git data that other worktrees use, as opposed to metadata that Git
   * could not read. */
  bool unsafe;
} checkout_layout_t;

static bool linked_worktrees(const char *worktrees) {
  bool linked = false;
  const hal_status_t status = jb_fs_list(worktrees, found_entry, &linked);
  return status != HAL_ENOENT && (status != HAL_OK || linked);
}

static bool checkout_can_move(git_component_t *g, const char *directory,
                              void *context) {
  checkout_layout_t *layout = context;
  jh_esp_t *e = &g->env;
  const char *common = checkout_common_dir(g, directory, &layout->unsafe);
  if (common == NULL)
    return false;
  if (!esp_inside(common, esp_join(e, layout->root, ".git")) ||
      linked_worktrees(esp_join(e, common, "worktrees"))) {
    layout->unsafe = true;
    return false;
  }
  jb_string_t output = {0};
  int code = -1;
  bool safe = esp_storage(e, jb_string_init(&output, jb_heap_allocator())) &&
              git_run(g, directory,
                      GIT_ARGS("config", "--local", "--get", "core.worktree"),
                      &output, &code) == HAL_OK &&
              (code == 0 || code == 1);
  if (safe && code == 0 &&
      (esp_absolute(jb_string_data(&output)) ||
       strchr(jb_string_data(&output), ':') != NULL)) {
    layout->unsafe = true;
    safe = false;
  }
  jb_string_destroy(&output);
  if (safe)
    ++layout->attached;
  return safe;
}

typedef struct {
  git_component_t *git;
  const char *directory;
  checkout_layout_t *layout;
  unsigned depth;
  bool repository;
} module_dirs_t;

static bool inspect_module_dirs(module_dirs_t walk);

static hal_status_t inspect_module_entry(void *context, const char *name,
                                         const jb_fs_info_t *info) {
  module_dirs_t child = *(module_dirs_t *)context;
  if (info->kind == JB_FS_LINK)
    return HAL_ECONFIG;
  if (info->kind != JB_FS_DIRECTORY)
    return HAL_OK;
  if (child.repository) {
    const char *const git_dirs[] = {"objects",   "refs",    "logs",
                                    "hooks",     "info",    "branches",
                                    "worktrees", "rr-cache"};
    for (size_t i = 0; i < COUNTOF(git_dirs); ++i)
      if (strcmp(name, git_dirs[i]) == 0)
        return HAL_OK;
  }
  child.directory = esp_join(&child.git->env, child.directory, name);
  ++child.depth;
  return inspect_module_dirs(child) ? HAL_OK : HAL_ECONFIG;
}

static bool inspect_module_dirs(module_dirs_t walk) {
  jh_esp_t *e = &walk.git->env;
  jb_fs_info_t info = {0};
  if (walk.depth > 64 || jb_fs_status(walk.directory, false, &info) != HAL_OK ||
      info.kind != JB_FS_DIRECTORY)
    return false;
  walk.repository =
      jb_fs_status(esp_join(e, walk.directory, "HEAD"), false, &info) == HAL_OK;
  if (walk.repository) {
    ++walk.layout->stored;
    if (info.kind != JB_FS_REGULAR ||
        linked_worktrees(esp_join(e, walk.directory, "worktrees")))
      return false;
  } else {
    jb_fs_info_t objects, config, refs;
    if (jb_fs_status(esp_join(e, walk.directory, "objects"), false, &objects) ==
            HAL_OK &&
        (jb_fs_status(esp_join(e, walk.directory, "config"), false, &config) ==
             HAL_OK ||
         jb_fs_status(esp_join(e, walk.directory, "refs"), false, &refs) ==
             HAL_OK))
      ++walk.layout->stored;
  }
  return jb_fs_list(walk.directory, inspect_module_entry, &walk) == HAL_OK;
}

/* Whether the Git directory git, and the module repositories below it, have
 * no linked worktrees elsewhere. */
static bool git_dir_movable(git_component_t *g, const char *git,
                            checkout_layout_t *layout) {
  const char *modules = esp_join(&g->env, git, "modules");
  jb_fs_info_t info = {0};
  const hal_status_t seen = jb_fs_status(modules, false, &info);
  return !linked_worktrees(esp_join(&g->env, git, "worktrees")) &&
         (seen == HAL_ENOENT ||
          (seen == HAL_OK &&
           inspect_module_dirs((module_dirs_t){
               .git = g, .directory = modules, .layout = layout})));
}

/* directory must be a real path: Git reports real paths. */
static bool inspect_checkout_layout(git_component_t *g, const char *directory,
                                    checkout_layout_t *layout) {
  *layout = (checkout_layout_t){.root = directory, .stored = 1};
  if (!walk_checkouts(g, directory, 0, checkout_can_move, layout))
    return false;
  layout->unsafe =
      !git_dir_movable(g, esp_join(&g->env, directory, ".git"), layout);
  return !layout->unsafe;
}

typedef struct tree_walk tree_walk_t;
/* Visits one entry below the root, its path in walk->path; clearing *descend
 * skips the contents of a directory. */
typedef bool (*tree_visit_t)(tree_walk_t *walk, const char *name,
                             const jb_fs_info_t *info, bool *descend);
struct tree_walk {
  git_component_t *git;
  tree_visit_t visit;
  void *context;
  jb_string_t path;
  unsigned depth;
};

static hal_status_t walk_tree_entry(void *context, const char *name,
                                    const jb_fs_info_t *info) {
  tree_walk_t *walk = context;
  const size_t length = jb_string_size(&walk->path);
  bool descend = info->kind == JB_FS_DIRECTORY;
  hal_status_t status = jb_string_append(&walk->path, PATH_SEPARATOR, 1);
  if (status == HAL_OK)
    status = jb_string_append(&walk->path, name, strlen(name));
  if (status == HAL_OK && !walk->visit(walk, name, info, &descend))
    status = HAL_ECONFIG;
  if (status == HAL_OK && descend) {
    status = ++walk->depth > 256 ? HAL_EOVERFLOW
                                 : jb_fs_list(jb_string_data(&walk->path),
                                              walk_tree_entry, walk);
    --walk->depth;
  }
  (void)jb_string_resize(&walk->path, length, '\0');
  return status;
}

/* Visits every entry below root without following links. */
static bool walk_tree(git_component_t *g, const char *root, tree_visit_t visit,
                      void *context) {
  tree_walk_t walk = {.git = g, .visit = visit, .context = context};
  const bool ok =
      esp_storage(&g->env, jb_string_init(&walk.path, jb_heap_allocator())) &&
      esp_storage(&g->env, jb_string_assign(&walk.path, root, strlen(root))) &&
      jb_fs_list(root, walk_tree_entry, &walk) == HAL_OK;
  jb_string_destroy(&walk.path);
  return ok;
}

static bool add_file_size(tree_walk_t *walk, const char *name,
                          const jb_fs_info_t *info, bool *descend) {
  (void)name;
  (void)descend;
  if (info->kind == JB_FS_REGULAR)
    *(uint64_t *)walk->context += info->size;
  return true;
}

/* An entry of a checkout whose Git metadata cannot be read: a .git directory
 * must have no linked worktrees, a .git file must lead into the checkout's own
 * Git directory (walk->context). */
static bool tree_entry_movable(tree_walk_t *walk, const char *name,
                               const jb_fs_info_t *info, bool *descend) {
  if (strcmp(name, ".git") != 0)
    return true;
  *descend = false;
  git_component_t *g = walk->git;
  jh_esp_t *e = &g->env;
  const char *path = ESP_TEXT(e, jh_string_span(&walk->path));
  checkout_layout_t layout = {.root = path};
  if (info->kind == JB_FS_DIRECTORY)
    return git_dir_movable(g, path, &layout);
  const char *target =
      info->kind == JB_FS_REGULAR ? gitfile_target(g, path) : NULL;
  return target != NULL &&
         esp_inside(esp_resolve(e, esp_join(e, esp_parent(e, path), target),
                                e->repo_root),
                    walk->context) &&
         esp_ok(e);
}

static hal_status_t stop_at_entry(void *context, const char *name,
                                  const jb_fs_info_t *info) {
  (void)context;
  (void)name;
  (void)info;
  return HAL_EEXIST;
}

/* An existing directory with no entries holds nothing to keep. */
static bool empty_directory(const char *directory) {
  return jb_fs_list(directory, stop_at_entry, NULL) == HAL_OK;
}

/* Whether replacing the checkout in directory (a real path) keeps the Git data
 * that other worktrees use. A disposable checkout with unreadable metadata
 * can still move when its files show no such data. */
static bool checkout_movable(git_component_t *g, const char *directory,
                             bool disposable) {
  checkout_layout_t layout;
  if (inspect_checkout_layout(g, directory, &layout))
    return true;
  const char *git = esp_join(&g->env, directory, ".git");
  return disposable && !layout.unsafe && esp_ok(&g->env) &&
         walk_tree(g, directory, tree_entry_movable, (void *)git);
}

/* A detached checkout can hold local objects even with no refs or reflog.
 * Only a snapshot made during installation can identify the original set. */
static bool checkout_snapshot(git_component_t *g, const char *directory,
                              void *context) {
  jb_sha256_context_t *digest = context;
  jb_string_t output = {0};
  bool ok = esp_storage(&g->env, jb_string_init(&output, jb_heap_allocator()));
#ifndef _WIN32
  /* File contents count, not stat data: a file only touched since the
   * installation is no local change. */
  (void)git_ok(g, directory,
               GIT_ARGS("-c", "core.filemode=true", "update-index", "-q",
                        "--ignore-submodules", "--refresh"),
               &output);
  ok = ok && git_ok(g, directory,
                    GIT_ARGS("-c", "core.filemode=true", "diff-files",
                             "--quiet", "--ignore-submodules=all", "--"),
                    NULL);
#endif
  const char *const *const commands[] = {
      GIT_ARGS("rev-parse", "HEAD"),
      GIT_ARGS("for-each-ref", "--format=%(objectname) %(refname)"),
      GIT_ARGS("cat-file", "--batch-all-objects",
               "--batch-check=%(objectname)"),
      GIT_ARGS("ls-files", "-v", "-z"),
      GIT_ARGS("config", "--local", "--null", "--list"),
  };
  for (size_t i = 0; ok && i < COUNTOF(commands); ++i) {
    ok = git_ok(g, directory, commands[i], &output);
    const size_t size = jb_string_size(&output);
    jb_sha256_update(digest, (const uint8_t *)&size, sizeof size);
    jb_sha256_update(digest, (const uint8_t *)jb_string_data(&output), size);
  }
  jb_string_destroy(&output);
  return ok;
}

#define CHECKOUT_RECEIPT ".git/jh-checkout-sha256"

static bool checkout_digest(git_component_t *g, const char *directory,
                            char out[65]) {
  jb_sha256_context_t digest;
  uint8_t bytes[JB_SHA256_DIGEST_BYTES];
  jb_sha256_init(&digest);
  if (!walk_checkouts(g, directory, 0, checkout_snapshot, &digest))
    return false;
  jb_sha256_final(&digest, bytes);
  jh_sha256_hex(bytes, out);
  return true;
}

static bool record_checkout(git_component_t *g, const char *directory) {
  char digest[65];
  bool changed = false;
  jh_esp_t *e = &g->env;
  return checkout_digest(g, directory, digest) &&
         esp_storage(e, jb_file_write_atomic(
                            esp_join(e, directory, CHECKOUT_RECEIPT), digest,
                            sizeof digest - 1, false, &changed));
}

/* Whether the checkout still holds the Git state its installation receipt
 * records. Before retiring it, its layout and files must match too, so that
 * removing it loses no local change. Read failures count as differences. */
static bool installed_checkout_unchanged(git_component_t *g,
                                         const char *directory, bool retiring) {
  char digest[65];
  jb_file_data_t receipt = {0};
  jh_esp_t *e = &g->env;
  jh_failure_t scratch;
  jh_failure_init(&scratch);
  jh_failure_t *failure = e->failure;
  e->failure = &scratch;
  const char *problem = NULL;
  const char *file = esp_join(e, directory, CHECKOUT_RECEIPT);
  jb_fs_info_t info = {0};
  checkout_layout_t layout;
  const bool same =
      esp_ok(e) && jb_fs_status(file, false, &info) == HAL_OK &&
      info.kind == JB_FS_REGULAR && esp_read(e, file, &receipt) &&
      receipt.length == sizeof digest - 1 &&
      (!retiring || (inspect_checkout_layout(g, directory, &layout) &&
                     layout.attached == layout.stored)) &&
      checkout_digest(g, directory, digest) &&
      memcmp(receipt.data, digest, receipt.length) == 0 &&
      (!retiring || clean_existing_checkout(g, directory, &problem));
  e->failure = failure;
  jh_failure_destroy(&scratch);
  jb_file_release(&receipt);
  return same;
}

static const char *bytecode_source(jh_esp_t *e, const char *name) {
  const char *cache = strrchr(name, '/');
  if (cache == NULL)
    return NULL;
  const char *basename = cache + 1;
  const char *mark = strstr(basename, ".cpython-");
  while (mark != NULL) {
    const char *next = strstr(mark + 1, ".cpython-");
    if (next == NULL)
      break;
    mark = next;
  }
  if (mark == NULL || mark == basename)
    return NULL;
  const char *tag = mark + sizeof ".cpython-" - 1;
  size_t digits = strspn(tag, "0123456789");
  if (digits == 0)
    return NULL;
  tag += digits;
  if (strncmp(tag, ".opt-", 5) == 0) {
    tag += 5;
    digits = strspn(tag, "0123456789");
    if (digits == 0)
      return NULL;
    tag += digits;
  }
  const size_t label = sizeof "__pycache__" - 1;
  if (strcmp(tag, ".pyc") != 0 || (size_t)(cache - name) < label ||
      memcmp(cache - label, "__pycache__", label) != 0)
    return NULL;
  const char *prefix = cache - label;
  if (prefix != name && prefix[-1] != '/')
    return NULL;
  return ESP_TEXT(e, ((jb_json_span_t){name, (size_t)(prefix - name)}),
                  ((jb_json_span_t){basename, (size_t)(mark - basename)}),
                  jh_span(".py"));
}

typedef struct {
  const char *root;
  bool *changed;
  bool owned;
} bytecode_cleanup_t;

static bool remove_esp_bytecode(git_component_t *g, const char *directory,
                                void *context) {
  bytecode_cleanup_t *cleanup = context;
  jh_esp_t *e = &g->env;
  jb_string_t output = {0}, tracked = {0};
  bool ok =
      esp_storage(e, jb_string_init(&output, jb_heap_allocator())) &&
      esp_storage(e, jb_string_init(&tracked, jb_heap_allocator())) &&
      git_ok(g, directory, GIT_ARGS("ls-files", "--others", "-z"), &output);
  const char *cursor = jb_string_data(&output);
  const char *end = cursor + jb_string_size(&output);
  const char *entry;
  while (ok && (entry = next_field(&cursor, end)) != NULL) {
    const char *source = bytecode_source(e, entry);
    const char *source_file = NULL, *bytecode = NULL;
    jb_fs_info_t info = {0};
    if (source == NULL || !confined(g, directory, entry, &bytecode) ||
        !confined(g, directory, source, &source_file) ||
        jb_fs_status(bytecode, false, &info) != HAL_OK ||
        info.kind != JB_FS_REGULAR ||
        jb_fs_status(source_file, false, &info) != HAL_OK ||
        info.kind != JB_FS_REGULAR)
      continue;
    const char *literal = ESP_TEXT(e, jh_span(":(literal)"), jh_span(source));
    if (git_ok(g, directory,
               GIT_ARGS("ls-files", "--cached", "-z", "--", literal),
               &tracked) &&
        jb_string_size(&tracked) == strlen(source) + 1 &&
        strcmp(jb_string_data(&tracked), source) == 0) {
      if (!cleanup->owned) {
        checkout_layout_t layout;
        cleanup->owned = inspect_checkout_layout(g, cleanup->root, &layout);
        if (!cleanup->owned) {
          ok = false;
          break;
        }
      }
      ok = esp_storage(e, jb_fs_remove(bytecode, false));
      *cleanup->changed |= ok;
    }
  }
  jb_string_destroy(&tracked);
  jb_string_destroy(&output);
  return ok && esp_ok(e);
}

static void checkout_failure(jh_esp_t *e, const char *message,
                             const char *directory, const char *problem) {
  (void)ESP_FAIL(e, jh_span(message), jh_span(directory),
                 jh_span(problem == NULL ? "" : " ("),
                 jh_span(problem == NULL ? "" : problem),
                 jh_span(problem == NULL ? "" : ")"));
}

static bool retire_previous_checkout(git_component_t *g, const git_pin_t *pin,
                                     const char *backup) {
  jh_esp_t *e = &g->env;
  if ((pin->clean && !pin->preserve_changes) ||
      installed_checkout_unchanged(g, backup, true))
    return esp_storage(e, jb_fs_remove(backup, true));

  jb_fs_info_t receipt = {0};
  const bool recorded = jb_fs_status(esp_join(e, backup, CHECKOUT_RECEIPT),
                                     false, &receipt) == HAL_OK;
  for (size_t number = 1; esp_ok(e); ++number) {
    const char *saved = ESP_TEXT(e, jh_span(backup), jh_span(".saved-"),
                                 jh_span(esp_decimal(e, number)));
    jb_fs_info_t info = {0};
    const hal_status_t status = jb_fs_status(saved, false, &info);
    if (status == HAL_ENOENT) {
      if (!esp_storage(e, jb_fs_rename(backup, saved)))
        return false;
      uint64_t bytes = 0;
      (void)walk_tree(g, saved, add_file_size, &bytes);
      fprintf(
          e->log,
          "Previous component checkout saved in %s (%.1f MiB).\n%s"
          "Remove it once nothing in it is needed: cmake -E rm -rf \"%s\"\n",
          saved, (double)bytes / (1024.0 * 1024.0),
          recorded ? ""
                   : "It predates the installation record of jh, so its "
                     "local changes could not be ruled out.\n",
          saved);
      return true;
    }
    if (!esp_storage(e, status))
      return false;
  }
  return false;
}

static bool replace_checkout(git_component_t *g, const git_pin_t *pin,
                             bool *changed, const char **problem) {
  jh_esp_t *e = &g->env;
  /* As _validate_replacement_path of the Python manager: never replace a
   * file system root or the working directory. */
  const char *target = esp_resolve(e, pin->path, e->repo_root);
  const char *cwd = esp_resolve(e, e->options->base, e->options->base);
  /* A root is its own parent; paths compare like those of the platform. */
  if (esp_ok(e) && (esp_inside(esp_parent(e, target), target) ||
                    (esp_inside(target, cwd) && esp_inside(cwd, target))))
    return ESP_FAIL(e, jh_span("refusing unsafe component replacement path: "),
                    jh_span(pin->path));
  /* Git reports real paths: so do the state, backup and staging paths, also
   * for a --root reached through a symbolic link. */
  const char *parent = esp_resolve(e, esp_parent(e, pin->path), e->repo_root);
  const char *base = esp_name(pin->path);
  const char *state = esp_join(e, parent, ".jh-component-state");
  const char *lock =
      esp_join(e, state, ESP_TEXT(e, jh_span(base), jh_span(".lock")));
  const char *backup =
      esp_join(e, state, ESP_TEXT(e, jh_span(base), jh_span(".backup")));
  /* Git for Windows refuses a GIT_DIR above 220 characters, and a nested
   * submodule of ESP-IDF needs almost 100 of them below the checkout. */
  const char *staging =
      esp_join(e, parent, ESP_TEXT(e, jh_span(".jh-new-"), jh_span(base)));
  jb_file_lock_t *owner = NULL;
  jb_fs_info_t info = {0};
  if (!esp_storage(e, jb_fs_mkdir(state, true)) ||
      !esp_storage(e, jb_fs_status(state, false, &info)) ||
      !esp_storage(e, info.kind == JB_FS_DIRECTORY ? HAL_OK : HAL_ETYPE) ||
      !esp_storage(e, jb_file_lock_acquire(lock, UINT32_MAX, jh_cli_canceled,
                                           NULL, &owner)))
    return false;
  const hal_status_t abandoned = jb_fs_remove(staging, true);
  if (abandoned != HAL_ENOENT)
    (void)esp_storage(e, abandoned);
  hal_status_t seen = jb_fs_status(backup, false, &info);
  if (seen == HAL_OK) {
    if (info.kind != JB_FS_DIRECTORY) {
      (void)ESP_FAIL(e, jh_span("invalid component recovery directory: "),
                     jh_span(backup));
    } else if (jb_fs_status(pin->path, false, &info) == HAL_ENOENT) {
      *changed = esp_storage(e, jb_fs_rename(backup, pin->path));
    } else if (check_pin(g, pin, pin->path, SUBMODULE_CHECK, true, problem)) {
      (void)retire_previous_checkout(g, pin, backup);
    } else {
      (void)ESP_FAIL(e, jh_span("component recovery needs attention: "),
                     jh_span(backup));
    }
  } else if (seen != HAL_ENOENT) {
    (void)esp_storage(e, seen);
  }
  if (esp_ok(e) && pin->esp_idf) {
    const char *current = esp_resolve(e, pin->path, e->repo_root);
    const hal_status_t metadata =
        jb_fs_status(esp_join(e, current, ".git"), false, &info);
    bytecode_cleanup_t cleanup = {.root = current, .changed = changed};
    if (metadata != HAL_ENOENT &&
        (metadata != HAL_OK ||
         !walk_checkouts(g, current, 0, remove_esp_bytecode, &cleanup)))
      checkout_failure(
          e, "could not remove legacy ESP-IDF Python cache: ", current, NULL);
  }
  *problem = NULL;
  bool ready = esp_ok(e) && check_pin(g, pin, pin->path, SUBMODULE_CHECK,
                                      pin->clean, problem);
  if (!ready && esp_ok(e)) {
    *problem = NULL;
    seen = jb_fs_status(pin->path, false, &info);
    const bool exists = seen == HAL_OK;
    const bool replaceable =
        seen == HAL_ENOENT || (exists && info.kind == JB_FS_DIRECTORY);
    if (!replaceable) {
      (void)ESP_FAIL(e, jh_span("component destination must be a directory: "),
                     jh_span(pin->path));
    } else if (exists && !pin->clean && !pin->preserve_changes &&
               revision_problem(g, pin->path, pin->ref) == NULL) {
      const char *current = esp_resolve(e, pin->path, e->repo_root);
      checkout_layout_t layout;
      if (inspect_checkout_layout(g, current, &layout)) {
        /* What the installer repairs stays covered by the receipt. */
        const bool recorded = installed_checkout_unchanged(g, current, false);
        ready = repair_existing_checkout(g, pin, changed, problem);
        if (ready && recorded)
          (void)record_checkout(g, current);
      } else {
        *problem = layout.unsafe
                       ? "the checkout has linked or external Git worktrees"
                       : "Git cannot read the metadata of the checkout";
      }
      if (!ready && esp_ok(e))
        checkout_failure(e, "could not repair the existing checkout in place: ",
                         pin->path, *problem);
    } else if (exists && (pin->preserve_changes || !pin->clean) &&
               !empty_directory(pin->path) &&
               !clean_existing_checkout(g, pin->path, problem)) {
      checkout_failure(
          e, "existing checkout could not be verified clean for replacement: ",
          pin->path, *problem);
    } else {
      const char *current = esp_resolve(e, pin->path, e->repo_root);
      jb_fs_info_t git = {0};
      const hal_status_t metadata =
          exists ? jb_fs_status(esp_join(e, current, ".git"), false, &git)
                 : HAL_ENOENT;
      if (metadata != HAL_ENOENT &&
          (metadata != HAL_OK || git.kind != JB_FS_DIRECTORY ||
           !checkout_movable(g, current,
                             pin->clean && !pin->preserve_changes))) {
        checkout_failure(
            e, "cannot move checkout with linked or external Git worktrees: ",
            current, NULL);
      }
      *problem = NULL;
      if (esp_ok(e) && esp_storage(e, jb_fs_mkdir(staging, false)) &&
          prepare(g, pin, staging, problem) &&
          (!(pin->preserve_changes || !pin->clean) ||
           record_checkout(g, staging)) &&
          (!exists || esp_storage(e, jb_fs_rename(pin->path, backup)))) {
        const hal_status_t published = jb_fs_rename(staging, pin->path);
        if (published != HAL_OK && exists)
          (void)esp_storage(e, jb_fs_rename(backup, pin->path));
        if (esp_storage(e, published)) {
          *changed = true;
          ready = !exists || retire_previous_checkout(g, pin, backup);
        }
      }
    }
  }
  const hal_status_t removed = jb_fs_remove(staging, true);
  if (removed != HAL_ENOENT)
    (void)esp_storage(e, removed);
  (void)esp_storage(e, jb_file_lock_release(&owner));
  return ready && esp_ok(e);
}

static bool git_environment(git_component_t *g) {
  const char *const blocked[] = {"GIT_DIR",
                                 "GIT_WORK_TREE",
                                 "GIT_INDEX_FILE",
                                 "GIT_COMMON_DIR",
                                 "GIT_OBJECT_DIRECTORY",
                                 "GIT_ALTERNATE_OBJECT_DIRECTORIES",
                                 "GIT_PREFIX",
                                 "GIT_NAMESPACE",
                                 "GIT_QUARANTINE_PATH"};
  jh_esp_t *e = &g->env;
  jb_vector_t original = {0};
  if (esp_environment_capture(e, &original) &&
      esp_list_init(e, &g->child_env)) {
    for (size_t i = 0; i < jb_vector_size(&original) && esp_ok(e); ++i) {
      const char *entry = esp_at(&original, i);
      const jb_json_span_t key = {entry, strcspn(entry, "=")};
      bool keep = true;
      for (size_t j = 0; j < COUNTOF(blocked); ++j)
        if (folded_equal(key, jh_span(blocked[j]))) {
          keep = false;
          break;
        }
      if (keep)
        (void)esp_push(e, &g->child_env, jh_span(entry));
    }
  }
  jh_list_destroy(&original);
  return esp_ok(e);
}

bool jh_git_component(jh_cli_t *ctx, const char *root, const char *dependencies,
                      const char *name, const char *checkout, const char **path,
                      bool *changed) {
  const jh_esp_options_t options = {.base = ctx->base,
                                    .canceled = jh_cli_canceled};
  git_component_t g = {.env = {.options = &options,
                               .repo_root = root,
                               .failure = &ctx->failure,
                               .log = stderr}};
  jh_esp_t *e = &g.env;
  if (!esp_list_init(e, &e->strings) ||
      !esp_storage(e, jb_string_init(&g.error, jb_heap_allocator()))) {
    jh_list_destroy(&e->strings);
    return true;
  }
  jb_json_tree_view_t catalog = {0};
  const char *file =
      esp_join(e, root, "config/tooling/managed_components.json");
  jb_json_tree_t *tree = esp_load_json(e, file, true, &catalog);
  const jb_json_tree_view_t specs = jh_json_field(catalog, "gitComponents");
  const jb_json_tree_view_t tool_source =
      jh_json_field(jh_json_field(catalog, "toolSources"), name);
  const size_t count = jh_json_count(specs);
  bool found = ctx->failure.status != HAL_OK;
  for (size_t i = 0; i <= count && esp_ok(e); ++i) {
    const jb_json_tree_view_t spec =
        i == count ? tool_source : jh_json_item(specs, i);
    if (strcmp(name, field(e, spec, "id")) != 0)
      continue;
    found = true;
    git_pin_t pin = {.preserve_changes = i == count,
                     .esp_idf = strcmp(name, "esp-idf") == 0};
    if (git_environment(&g) &&
        parse_pin(ctx, &g, dependencies, catalog, spec, checkout, &pin)) {
      g.git = ctx->args.present[opt_git]
                  ? jh_cli_path(ctx, ctx->args.values[opt_git], ctx->base, true)
                  : esp_find_program(e, &g.child_env, "git");
      const bool check = ctx->args.present[opt_check];
      const char *problem = NULL;
      if (g.git == NULL)
        (void)ESP_FAIL(e, jh_span("Git executable is required"));
      else if (check || pin.external
                   ? ensure_external(
                         &g, &pin, ctx->args.present[opt_init_submodules],
                         checkout == NULL || pin.clean, changed, &problem)
                   : replace_checkout(&g, &pin, changed, &problem))
        *path = pin.path;
      else if (esp_ok(e))
        checkout_failure(
            e, "component differs from pinned checkout: ", pin.path, problem);
    }
    jh_list_destroy(&pin.submodules);
    break;
  }
  if (g.scratch != NULL)
    (void)esp_storage(e, jb_temp_dir_remove(&g.scratch));
  jh_list_destroy(&g.child_env);
  jb_string_destroy(&g.error);
  jb_json_tree_destroy(tree);
  jh_list_destroy(&e->strings);
  return found;
}
