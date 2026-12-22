/* The legacy archive manifest hashes files and link payloads, sorted by
 * relative path. It omits its own name and the separate URL/digest pin.
 * The check needs neither libarchive nor a downloader.
 * --name gives the executable: a path relative to the component directory
 * names that entry only; a plain file name, as _find_executable of the Python
 * manager, must be unique below the directory. */
#include "jh_component_archive.h"
#include "jh_esp_internal.h"
#include "jh_json_digest.h"
#include "jh_process_support.h"
#include <jb/filesystem.h>
#include <jb/sha256.h>
#include <stdlib.h>
#include <string.h>

static const size_t metadata_limit = (size_t)JH_ESP_MAX_BYTES;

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

static hal_status_t open_archive_file(const char *path, uint64_t limit,
                                      FILE **input) {
  jb_fs_info_t info = {0};
  hal_status_t status = jb_fs_status(path, false, &info);
  if (status != HAL_OK)
    return status;
  if (info.kind != JB_FS_REGULAR)
    return HAL_ETYPE;
  if (info.size > limit)
    return HAL_EOVERFLOW;
#ifdef _WIN32
  wchar_t *wide = NULL;
  status = jh_win_wide_path(path, &wide);
  if (status != HAL_OK)
    return status;
  (void)_wfopen_s(input, wide, L"rb");
  free(wide);
#else
  *input = fopen(path, "rb");
#endif
  return *input ? HAL_OK : HAL_EIO;
}

static hal_status_t read_blocks(FILE *input, jb_file_writer_t *writer,
                                uint64_t remaining, char hex[65]) {
  enum { BLOCK = 65536 };
  uint8_t *buffer = malloc(BLOCK);
  if (!buffer)
    return HAL_ENOMEM;
  jb_sha256_context_t hash;
  jb_sha256_init(&hash);
  hal_status_t status = HAL_OK;
  while (status == HAL_OK) {
    if (jh_cli_canceled(NULL)) {
      status = HAL_ECANCELED;
      break;
    }
    const size_t size = fread(buffer, 1, BLOCK, input);
    if (!size) {
      if (ferror(input))
        status = HAL_EIO;
      break;
    }
    if (size > remaining) {
      status = HAL_EOVERFLOW;
      break;
    }
    remaining -= size;
    jb_sha256_update(&hash, buffer, size);
    if (writer)
      status = jb_file_writer_write(writer, buffer, size);
  }
  free(buffer);
  uint8_t digest[JB_SHA256_DIGEST_BYTES];
  jb_sha256_final(&hash, digest);
  if (status == HAL_OK)
    jh_sha256_hex(digest, hex);
  return status;
}

hal_status_t jh_component_digest(const char *file, const char *copy,
                                 uint64_t limit, char hex[65]) {
  FILE *input = NULL;
  hal_status_t status = open_archive_file(file, limit, &input);
  if (status != HAL_OK)
    return status;
  jb_file_writer_t *writer = NULL;
  if (copy)
    status = jb_file_writer_begin(copy, limit, &writer);
  if (status == HAL_OK)
    status = read_blocks(input, writer, limit, hex);
  if (fclose(input) != 0 && status == HAL_OK)
    status = HAL_EIO;
  if (status == HAL_OK && writer) {
    bool changed = false;
    return jb_file_writer_commit(&writer, &changed);
  }
  (void)jb_file_writer_abort(&writer);
  return status;
}

static hal_status_t hash_entry(const char *path, archive_entry_t *entry) {
  if (!entry->link)
    return jh_component_digest(path, NULL, UINT64_C(1) << 30, entry->digest);
#ifdef _WIN32
  /* The managed Windows packages are zip files containing regular files. */
  return HAL_ECONFIG;
#else
  jb_string_t target = {0};
  hal_status_t status = jb_string_init(&target, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_read_link(path, &target);
  if (status == HAL_OK)
    jh_sha256_data_hex(jb_string_data(&target), jb_string_size(&target),
                       entry->digest);
  jb_string_destroy(&target);
  return status;
#endif
}

/* relative starts with "./". The official CMake release also has
 * share/bash-completion/completions/cmake, so it passes bin/cmake. */
static bool executable_entry(const archive_index_t *index, const char *name,
                             const char *relative) {
  if (!index->name)
    return false;
  const char *candidate = strchr(index->name, '/') ? relative + 2 : name;
#ifdef _WIN32
  return _stricmp(candidate, index->name) == 0;
#else
  return strcmp(candidate, index->name) == 0;
#endif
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
    index->binary = relative + 2;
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

/* Metadata in new installations always uses LF, including on Windows.
 * Existing files can have been converted to CRLF by a checkout or editor. */
static bool metadata_matches(jb_file_data_t *input, jb_json_span_t expected,
                             bool strip) {
  size_t used = 0;
  for (size_t i = 0; i < input->length; ++i) {
    if (input->data[i] == '\r' && i + 1 < input->length &&
        input->data[i + 1] == '\n')
      continue;
    input->data[used++] = input->data[i];
  }
  const jb_json_span_t actual = {used ? (const char *)input->data : "", used};
  return strip ? jh_span_equal(esp_strip(actual), esp_strip(expected))
               : jh_span_equal(actual, expected);
}

/* Never follow links when reading metadata, or overwrite members of the
 * archive itself with installer metadata. Empty text means "must not exist". */
static hal_status_t metadata_record(jh_esp_t *e, const char *path,
                                    jb_json_span_t text, bool write,
                                    bool strip) {
  if (!esp_ok(e))
    return e->failure->status;
  if (text.length > metadata_limit)
    return HAL_EOVERFLOW;
  jb_fs_info_t info = {0};
  hal_status_t status = jb_fs_status(path, false, &info);
  if (!text.length)
    return status == HAL_ENOENT ? HAL_OK : HAL_ECONFIG;
  if (write) {
    if (status != HAL_ENOENT)
      return status == HAL_OK ? HAL_EEXIST : status;
    bool changed = false;
    return jb_file_write_atomic(path, text.data, text.length, false, &changed);
  }
  if (status != HAL_OK)
    return status;
  if (info.kind != JB_FS_REGULAR)
    return HAL_ETYPE;
  jb_file_data_t data = {0};
  status = jb_file_read(path, metadata_limit, &data);
  if (status == HAL_OK && !metadata_matches(&data, text, strip))
    status = HAL_ECONFIG;
  jb_file_release(&data);
  return status;
}

static hal_status_t manifest_record(archive_index_t *index, const char *tree,
                                    bool write) {
  archive_walk_t walk = {index, tree, ".", 0};
  hal_status_t status = jb_fs_list(tree, collect_entry, &walk);
  if (status != HAL_OK)
    return status;
  const size_t count = jb_vector_size(&index->entries);
  if (!count || (index->name && !index->binary))
    return HAL_ECONFIG;
  if (count > 1)
    qsort(jb_vector_data(&index->entries), count, sizeof(archive_entry_t),
          by_name);
  jb_string_t text = {0};
  status = jb_string_init(&text, jb_heap_allocator());
  for (size_t i = 0; i < count && status == HAL_OK; ++i) {
    const archive_entry_t *item = jb_vector_at(&index->entries, i);
    if (item->link)
      jh_put(&text, &status, "link:");
    jh_put(&text, &status, item->digest);
    jh_put(&text, &status, "  ");
    jh_put(&text, &status, item->relative);
    jh_put(&text, &status, "\n");
    if (jb_string_size(&text) > metadata_limit)
      status = HAL_EOVERFLOW;
  }
  jh_esp_t *e = index->env;
  if (status == HAL_OK)
    status = metadata_record(e, esp_join(e, tree, index->manifest),
                             jh_string_span(&text), write, false);
  jb_string_destroy(&text);
  return status;
}

static const char *metadata_file(jh_esp_t *e, jb_json_tree_view_t metadata,
                                 const char *field) {
  jb_json_span_t text = {0};
  if (jh_json_string(jh_json_field(metadata, field), &text) &&
      text.length > 1 && text.data[0] == '.' && text.data[1] != '.' &&
      !memchr(text.data, '\0', text.length) &&
      !memchr(text.data, ':', text.length) &&
      !memchr(text.data, '/', text.length) &&
      !memchr(text.data, '\\', text.length))
    return ESP_TEXT(e, text);
  (void)ESP_FAIL(e, jh_span("invalid archive metadata: "), jh_span(field));
  return "";
}

static hal_status_t occupied(void *context, const char *name,
                             const jb_fs_info_t *info) {
  (void)context;
  (void)name;
  (void)info;
  return HAL_EEXIST;
}

/* A mistyped --component-dir must not turn a missing pin into permission
 * to replace an unrelated directory. Keep the ability to repair either of
 * the two old metadata files when the other one is still present. Windows
 * tools can also switch from the shared installer to the private layout. */
static hal_status_t check_owner(archive_index_t *index, const char *tree) {
  const char *markers[] = {index->pin, index->manifest, ".jhbase-component"};
  jh_esp_t *e = index->env;
  for (size_t i = 0; i < COUNTOF(markers); ++i) {
    jb_fs_info_t info = {0};
    const char *path = esp_join(e, tree, markers[i]);
    if (!esp_ok(e))
      return e->failure->status;
    const hal_status_t status = jb_fs_status(path, false, &info);
    if (status == HAL_OK && info.kind == JB_FS_REGULAR)
      return HAL_OK;
    if (status != HAL_OK && status != HAL_ENOENT)
      return status;
  }
  const hal_status_t status = jb_fs_list(tree, occupied, NULL);
  if (status == HAL_EEXIST)
    return jh_fail(
        e->failure, HAL_EPERM, 3,
        JH_PARTS(jh_span("refusing to replace unmanaged directory: "),
                 jh_span(tree)));
  return status;
}

static hal_status_t archive_records(archive_index_t *index,
                                    jb_json_tree_view_t metadata,
                                    const jh_component_archive_t *spec,
                                    const char *tree, bool write) {
  jh_esp_t *e = index->env;
  const char *stamp = metadata_file(e, metadata, "versionStamp");
  const char *excluded = metadata_file(e, metadata, "exclusionsFile");
  const char *pin =
      ESP_TEXT(e, jh_span("url="), jh_span(spec->url), jh_span("\nsha256="),
               jh_span(spec->sha256), jh_span("\n"));
  hal_status_t status =
      !write && !spec->check ? check_owner(index, tree) : HAL_OK;
  if (status == HAL_OK)
    status = metadata_record(e, esp_join(e, tree, index->pin), jh_span(pin),
                             write, false);
  if (status == HAL_OK && spec->stamp && *spec->stamp) {
    const char *version = ESP_TEXT(e, jh_span(spec->stamp), jh_span("\n"));
    status = metadata_record(e, esp_join(e, tree, stamp), jh_span(version),
                             write, true);
  }
  if (status != HAL_OK)
    return status;
  jb_string_t text = {0};
  status = jb_string_init(&text, jb_heap_allocator());
  if (spec->exclusions) {
    for (const char *const *item = spec->exclusions; *item; ++item) {
      jh_put(&text, &status, *item);
      jh_put(&text, &status, "\n");
    }
  }
  if (status == HAL_OK)
    status = metadata_record(e, esp_join(e, tree, excluded),
                             jh_string_span(&text), write, false);
  jb_string_destroy(&text);
  return status;
}

static hal_status_t verify_program(jh_cli_t *ctx,
                                   const jh_component_archive_t *spec,
                                   const char *tree, const char *binary,
                                   const char **path) {
  const char *relative = binary ? binary : ".";
  *path = jh_cli_path(ctx, relative, spec->directory, false);
  if (spec->verify) {
    const char *candidate = jh_cli_path(ctx, relative, tree, false);
    if (ctx->failure.status == HAL_OK &&
        !spec->verify(spec->context, candidate))
      return HAL_ECONFIG;
  }
  return ctx->failure.status;
}

hal_status_t jh_component_manifest(jh_cli_t *ctx,
                                   const jh_component_archive_t *spec,
                                   const char *tree, bool write,
                                   const char **path) {
  const jh_esp_options_t options = {.base = ctx->base,
                                    .canceled = jh_cli_canceled};
  jh_esp_t e = {
      .options = &options, .repo_root = spec->root, .failure = &ctx->failure};
  archive_index_t index = {.env = &e, .name = spec->name};
  jb_json_tree_view_t contents = {0};
  jb_json_tree_t *document = NULL;
  if (esp_list_init(&e, &e.strings) &&
      esp_storage(&e, jb_vector_init(&index.entries, sizeof(archive_entry_t),
                                     jb_heap_allocator())))
    document = esp_load_json(
        &e, esp_join(&e, spec->root, "config/tooling/artifacts.json"), true,
        &contents);
  hal_status_t status = ctx->failure.status;
  if (document) {
    const jb_json_tree_view_t metadata =
        jh_json_field(contents, "archiveMetadata");
    index.pin = metadata_file(&e, metadata, "pinFile");
    index.manifest = metadata_file(&e, metadata, "manifestFile");
    if (spec->url)
      status = archive_records(&index, metadata, spec, tree, write);
    if (status == HAL_OK && esp_ok(&e))
      status = manifest_record(&index, tree, write);
    if (status == HAL_OK && esp_ok(&e))
      status = verify_program(ctx, spec, tree, index.binary, path);
  }
  jb_vector_destroy(&index.entries);
  jb_json_tree_destroy(document);
  jh_list_destroy(&e.strings);
  return status == HAL_OK ? ctx->failure.status : status;
}

int jh_cli_component_manifest(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_root, "check-manifest requires --root") ||
      !jh_cli_value(ctx, opt_component_dir,
                    "check-manifest requires --component-dir") ||
      !jh_cli_value(ctx, opt_name, "check-manifest requires --name") ||
      !jh_cli_install_cancellation(ctx))
    return 0;
  jh_component_archive_t spec = {
      .root = jh_cli_checkout(ctx),
      .directory = jh_cli_path(ctx, ctx->args.values[opt_component_dir],
                               ctx->base, true),
      .name = ctx->args.values[opt_name],
      .check = true};
  if (ctx->args.present[opt_url] || ctx->args.present[opt_sha256] ||
      ctx->args.present[opt_stamp]) {
    if (!jh_cli_value(ctx, opt_url, "missing archive --url") ||
        !jh_cli_value(ctx, opt_sha256, "missing archive --sha256") ||
        !jh_cli_value(ctx, opt_stamp, "missing archive --stamp"))
      return 0;
    spec.url = ctx->args.values[opt_url];
    spec.sha256 = ctx->args.values[opt_sha256];
    spec.stamp = ctx->args.values[opt_stamp];
  }
  const char *binary = NULL;
  const hal_status_t status =
      jh_component_manifest(ctx, &spec, spec.directory, false, &binary);
  if (status != HAL_OK || !binary) {
    (void)jh_cli_require(
        ctx, status == HAL_OK ? HAL_ECONFIG : status, 3,
        "archive contents or executable differ from the expected manifest");
    return 0;
  }
  if (ctx->json) {
    jh_result_begin(ctx, strlen(binary) * 6 + 256, 4);
    jh_result_text(ctx, "command", ctx->command->name);
    jh_result_text(ctx, "status", "HAL_OK");
    jh_result_text(ctx, "path", binary);
    (void)jh_result_finish(ctx);
  } else {
    (void)jh_cli_stdout(
        ctx, jh_cli_join(ctx, JH_PARTS(jh_span(binary), jh_span("\n"))));
  }
  return 0;
}
