/* The legacy archive manifest hashes files and link payloads, sorted by
 * relative path. It omits its own name and the separate URL/digest pin.
 * This check is read-only and needs neither libarchive nor a downloader.
 * --name gives the executable: a path relative to the component directory
 * names that entry only; a plain file name, as _find_executable of the Python
 * manager, must be unique below the directory. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#include <unistd.h>
#endif
#include "jh_cli_internal.h"
#include "jh_esp_internal.h"
#include "jh_json_digest.h"
#include <jb/filesystem.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  const char *relative;
  char digest[65];
  bool link;
} archive_entry_t;

typedef struct {
  jh_esp_t *env;
  const char *pin, *manifest, *name, *binary;
  jb_vector_t entries;
} archive_index_t;

typedef struct {
  archive_index_t *index;
  const char *directory, *relative;
  unsigned depth;
} archive_walk_t;

static hal_status_t hash_entry(const char *path, archive_entry_t *entry) {
  if (entry->link) {
#ifdef _WIN32
    /* The managed Windows packages are zip files containing regular files. */
    return HAL_ECONFIG;
#else
    char target[4096];
    const ssize_t size = readlink(path, target, sizeof target);
    if (size < 0 || (size_t)size >= sizeof target)
      return HAL_ECONFIG;
    jh_sha256_data_hex(target, (size_t)size, entry->digest);
    return HAL_OK;
#endif
  }
  jb_file_data_t file = {0};
  const hal_status_t status = jb_file_read(path, (size_t)1 << 30, &file);
  if (status == HAL_OK)
    jh_sha256_data_hex(file.data, file.length, entry->digest);
  jb_file_release(&file);
  return status;
}

/* relative starts with "./". The official CMake release also has
 * share/bash-completion/completions/cmake, so it passes bin/cmake. */
static bool executable_entry(const archive_index_t *index, const char *name,
                             const char *relative) {
  return strchr(index->name, '/') != NULL
             ? strcmp(relative + 2, index->name) == 0
             : strcmp(name, index->name) == 0;
}

static hal_status_t collect_entry(void *context, const char *name,
                                  const jb_fs_info_t *info) {
  const archive_walk_t *walk = context;
  archive_index_t *index = walk->index;
  jh_esp_t *e = index->env;
  if (jh_cli_canceled(NULL))
    return HAL_ECANCELED;
  if (walk->depth >= 64 || strpbrk(name, "\r\n") != NULL)
    return HAL_ECONFIG;
  const char *path = esp_join(e, walk->directory, name);
  const char *relative =
      ESP_TEXT(e, jh_span(walk->relative), jh_span("/"), jh_span(name));
  if (!esp_ok(e))
    return e->failure->status;
  if (info->kind == JB_FS_DIRECTORY) {
    archive_walk_t child = {index, path, relative, walk->depth + 1};
    return jb_fs_list(path, collect_entry, &child);
  }
  if (strcmp(name, index->pin) == 0 || strcmp(name, index->manifest) == 0)
    return info->kind == JB_FS_REGULAR ? HAL_OK : HAL_ECONFIG;
  if (info->kind != JB_FS_REGULAR && info->kind != JB_FS_LINK)
    return HAL_ECONFIG;
  if (executable_entry(index, name, relative) && esp_is_file(path)) {
    if (index->binary != NULL)
      return HAL_ECONFIG;
    index->binary = path;
  }
  archive_entry_t entry = {.relative = relative,
                           .link = info->kind == JB_FS_LINK};
  const hal_status_t status = hash_entry(path, &entry);
  return status == HAL_OK ? jb_vector_append(&index->entries, &entry, 1)
                          : status;
}

static int by_name(const void *left, const void *right) {
  const archive_entry_t *a = left, *b = right;
  return strcmp(a->relative, b->relative);
}

static bool consume(jb_json_span_t *remaining, const char *prefix) {
  const size_t count = strlen(prefix);
  if (remaining->length < count || memcmp(remaining->data, prefix, count) != 0)
    return false;
  remaining->length -= count;
  remaining->data += count;
  return true;
}

static bool matches(archive_index_t *index, jb_json_span_t remaining) {
  const size_t count = jb_vector_size(&index->entries);
  if (count > 1)
    qsort(jb_vector_data(&index->entries), count, sizeof(archive_entry_t),
          by_name);
  for (size_t i = 0; i < count; ++i) {
    const archive_entry_t *item = jb_vector_at(&index->entries, i);
    if ((item->link && !consume(&remaining, "link:")) ||
        !consume(&remaining, item->digest) || !consume(&remaining, "  ") ||
        !consume(&remaining, item->relative) ||
        !(consume(&remaining, "\n") || consume(&remaining, "\r\n")))
      return false;
  }
  return count != 0 && remaining.length == 0 && index->binary != NULL;
}

static const char *metadata_file(jh_esp_t *e, jb_json_tree_view_t metadata,
                                 const char *field) {
  jb_json_span_t text = {0};
  if (jh_json_string(jh_json_field(metadata, field), &text) &&
      text.length > 1 && text.data[0] == '.' && text.data[1] != '.' &&
      !memchr(text.data, '/', text.length) &&
      !memchr(text.data, '\\', text.length))
    return ESP_TEXT(e, text);
  (void)ESP_FAIL(e, jh_span("invalid archive metadata: "), jh_span(field));
  return "";
}

int jh_cli_component_manifest(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_root, "check-manifest requires --root") ||
      !jh_cli_value(ctx, opt_component_dir,
                    "check-manifest requires --component-dir") ||
      !jh_cli_value(ctx, opt_name, "check-manifest requires --name") ||
      !jh_cli_install_cancellation(ctx))
    return 0;
  const char *root = jh_cli_checkout(ctx);
  const char *dir =
      jh_cli_path(ctx, ctx->args.values[opt_component_dir], ctx->base, true);
  const jh_esp_options_t options = {.base = ctx->base,
                                    .canceled = jh_cli_canceled};
  jh_esp_t e = {
      .options = &options, .repo_root = root, .failure = &ctx->failure};
  archive_index_t index = {.env = &e, .name = ctx->args.values[opt_name]};
  jb_json_tree_view_t contents = {0};
  jb_json_tree_t *tree = NULL;
  jb_file_data_t manifest = {0};
  if (esp_list_init(&e, &e.strings) &&
      esp_storage(&e, jb_vector_init(&index.entries, sizeof(archive_entry_t),
                                     jb_heap_allocator())))
    tree =
        esp_load_json(&e, esp_join(&e, root, "config/tooling/artifacts.json"),
                      true, &contents);
  if (tree != NULL) {
    const jb_json_tree_view_t metadata =
        jh_json_field(contents, "archiveMetadata");
    index.pin = metadata_file(&e, metadata, "pinFile");
    index.manifest = metadata_file(&e, metadata, "manifestFile");
    archive_walk_t walk = {&index, dir, ".", 0};
    if (esp_ok(&e) &&
        esp_read(&e, esp_join(&e, dir, index.manifest), &manifest) &&
        esp_storage(&e, jb_fs_list(dir, collect_entry, &walk)) &&
        jh_cli_require(
            ctx,
            matches(&index, (jb_json_span_t){(const char *)manifest.data,
                                             manifest.length})
                ? HAL_OK
                : HAL_ECONFIG,
            3,
            "archive contents or executable differ from the expected "
            "manifest")) {
      if (ctx->json) {
        jh_result_begin(ctx, strlen(index.binary) * 6 + 256, 4);
        jh_result_text(ctx, "command", ctx->command->name);
        jh_result_text(ctx, "status", "HAL_OK");
        jh_result_text(ctx, "path", index.binary);
        (void)jh_result_finish(ctx);
      } else {
        (void)jh_cli_stdout(
            ctx,
            jh_cli_join(ctx, JH_PARTS(jh_span(index.binary), jh_span("\n"))));
      }
    }
  }
  jb_file_release(&manifest);
  jb_vector_destroy(&index.entries);
  jb_json_tree_destroy(tree);
  jh_list_destroy(&e.strings);
  return 0;
}
