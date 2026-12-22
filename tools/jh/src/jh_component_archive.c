/* Private and pre-installer tool layouts use a URL pin and a manifest of
 * every extracted file. jb_install_tree would add its own stamp after the
 * manifest was sealed, invalidating that format. */
#include "jh_component_archive.h"
#include "jh_build_support.h"
#include "jh_process_support.h"
#include <jb/archive.h>
#include <jb/filesystem.h>
#include <jb/installer_source.h>
#include <string.h>

typedef struct {
  jh_cli_t *ctx;
  const jh_component_archive_t *spec;
  const char *tree;
  jb_archive_format_t format;
} extraction_t;

static hal_status_t extract(const char *archive, void *opaque) {
  extraction_t *job = opaque;
  const jb_archive_options_t options = {.max_entries = 200000,
                                        .max_file_bytes = UINT64_C(1) << 30,
                                        .max_total_bytes = UINT64_C(8) << 30,
                                        .format = job->format,
                                        .exclusions = job->spec->exclusions,
                                        .canceled = jh_cli_canceled};
  jb_archive_result_t result = {0};
  const hal_status_t status =
      jb_archive_extract(archive, job->tree, &options, &result);
  if (status != HAL_OK)
    (void)jh_cli_error(job->ctx, status, status == HAL_ECANCELED ? 130 : 3,
                       JH_PARTS(jh_span("cannot extract pinned archive: "),
                                jh_span(result.message), jh_span(" "),
                                jh_span(result.entry)));
  return status;
}

static hal_status_t fetch_https(extraction_t *job, const char *cache) {
  const jh_component_archive_t *spec = job->spec;
  const jb_download_options_t options = {.max_bytes = UINT64_C(2) << 30,
                                         .ca_file = spec->ca_file,
                                         .connect_timeout_ms = 60000,
                                         .retry_delay_ms = 5000,
                                         .max_attempts = 4,
                                         .max_redirects = 10,
                                         .canceled = jh_cli_canceled};
  const jb_download_policy_t policy = {.idle_timeout_ms = 60000,
                                       .use_proxy_environment = true};
  jb_download_result_t result = {0};
  hal_status_t status = jb_download_global_init();
  if (status != HAL_OK)
    return status;
  status =
      jb_install_fetch_with_policy(spec->url, spec->sha256, cache, &options,
                                   &policy, UINT32_MAX, extract, job, &result);
  jb_download_global_cleanup();
  if (status != HAL_OK && result.message[0]) {
    char detail[112];
    (void)snprintf(
        detail, sizeof detail,
        "cannot fetch pinned archive (attempts %u, HTTP %u, curl %d): ",
        (unsigned)result.attempts, (unsigned)result.http_status,
        (int)result.transfer_error);
    (void)jh_cli_error(job->ctx, status, status == HAL_ECANCELED ? 130 : 3,
                       JH_PARTS(jh_span(detail), jh_span(result.message)));
  }
  return status;
}

/* Local archives use file:///absolute/path or file:///C:/path. Never treat
 * an authority or a decoded network path as a local cache. */
static hal_status_t local_path(const char *encoded, jb_string_t *path) {
  const size_t length = strcspn(encoded, "?#");
#ifdef _WIN32
  const size_t start = 1;
#else
  const size_t start = 0;
#endif
  for (size_t i = start; i < length; ++i) {
    char c = encoded[i];
    if (c == '%') {
      if (length - i < 3)
        return HAL_EINVAL;
      const int high = jh_hex_digit(encoded[i + 1]);
      const int low = jh_hex_digit(encoded[i + 2]);
      if (high < 0 || low < 0 || (high == 0 && low == 0))
        return HAL_EINVAL;
      c = (char)(high * 16 + low);
      i += 2;
    }
    const hal_status_t status = jb_string_append(path, &c, 1);
    if (status != HAL_OK)
      return status;
  }
  const char *file = jb_string_data(path);
#ifdef _WIN32
  if (jh_build_separator(file[0]))
    return HAL_EPERM;
#else
  if (file[0] == '/' && file[1] == '/')
    return HAL_EPERM;
#endif
  bool absolute = false;
  const hal_status_t status = jb_fs_path_is_absolute(file, &absolute);
  return status != HAL_OK ? status : absolute ? HAL_OK : HAL_EINVAL;
}

static hal_status_t fetch_local(extraction_t *job, const char *copy) {
  jb_string_t file = {0};
  hal_status_t status = jb_string_init(&file, jb_heap_allocator());
  if (status == HAL_OK)
    status = local_path(job->spec->url + strlen("file://"), &file);
  char digest[65];
  if (status == HAL_OK)
    status = jh_component_digest(jb_string_data(&file), copy, UINT64_C(2) << 30,
                                 digest);
  jb_string_destroy(&file);
  if (status != HAL_OK)
    return status;
  for (size_t i = 0; i < 64; ++i) {
    if (jh_ascii_to_upper(digest[i]) !=
        jh_ascii_to_upper(job->spec->sha256[i])) {
      (void)jh_cli_error(
          job->ctx, HAL_EPROTO, 3,
          JH_PARTS(jh_span("archive checksum mismatch: expected SHA-256 "),
                   jh_span(job->spec->sha256), jh_span(", got "),
                   jh_span(digest)));
      return HAL_EPROTO;
    }
  }
  return extract(copy, job);
}

static hal_status_t unpack(extraction_t *job, const char *scratch) {
  const char *url = job->spec->url;
  const bool local = strncmp(url, "file:///", 8) == 0;
  /* jhbase classifies HTTPS path components. Use the same extension rules
   * for file: paths without allowing network requests in that branch. */
  const char *classification =
      local ? jh_cli_text(job->ctx, JH_PARTS(jh_span("https://localhost"),
                                             jh_span(url + 7)))
            : url;
  jb_install_archive_kind_t kind = 0;
  hal_status_t status = jb_install_archive_kind(classification, &kind);
  if (status != HAL_OK)
    return status;
  if (kind == JB_INSTALL_TAR_XZ)
    return HAL_EUNSUPPORTED;
  job->format = kind == JB_INSTALL_ZIP ? JB_ARCHIVE_ZIP : JB_ARCHIVE_TAR_GZIP;
  const char *cache = jh_cli_path(job->ctx, "source", scratch, false);
  if (job->ctx->failure.status != HAL_OK)
    return job->ctx->failure.status;
  status = jb_fs_mkdir(job->tree, false);
  if (status != HAL_OK)
    return status;
  return local ? fetch_local(job, cache) : fetch_https(job, cache);
}

/* Indexing and virus scanners on Windows can hold a recently used file
 * for a short time. Never abandon the attempt to restore the previous tree
 * because of a cancellation. */
static hal_status_t move_tree(const char *from, const char *to) {
  hal_status_t status;
  uint32_t delay = 100;
  for (unsigned attempt = 0;; ++attempt) {
    status = to ? jb_fs_rename(from, to) : jb_fs_remove(from, true);
    if (status == HAL_OK || attempt == 7)
      return status;
    (void)jh_process_wait(delay, NULL, NULL);
    delay = delay < 800 ? delay * 2 : 1000;
  }
}

static hal_status_t publish(extraction_t *job, const char *scratch,
                            bool replacing, bool *changed) {
  const char *directory = job->spec->directory;
  /* Use the unique staging name, but keep the backup outside staging.
   * A failed rollback must survive removal of the temporary directory.
   * Never claim a leftover backup (or an unrelated sibling) on a retry. */
  const char *backup = jh_cli_text(
      job->ctx, JH_PARTS(jh_span(scratch), jh_span(".jh-archive-backup")));
  if (job->ctx->failure.status != HAL_OK)
    return job->ctx->failure.status;
  jb_fs_info_t info = {0};
  if (jb_fs_status(backup, false, &info) != HAL_ENOENT) {
    (void)jh_cli_error(
        job->ctx, HAL_EEXIST, 3,
        JH_PARTS(jh_span("archive backup needs attention: "), jh_span(backup)));
    return HAL_EEXIST;
  }
  if (jh_cli_canceled(NULL))
    return HAL_ECANCELED;
  if (replacing) {
    const hal_status_t saved = move_tree(directory, backup);
    if (saved != HAL_OK)
      return saved;
  }
  const hal_status_t status = move_tree(job->tree, directory);
  if (status != HAL_OK) {
    if (replacing && move_tree(backup, directory) != HAL_OK)
      (void)jh_cli_error(
          job->ctx, status, 3,
          JH_PARTS(jh_span("restore previous archive from "), jh_span(backup)));
    return status;
  }
  *changed = true;
  if (replacing && move_tree(backup, NULL) != HAL_OK)
    fprintf(stderr, "jh: warning: cannot remove previous archive at %s\n",
            backup);
  return HAL_OK;
}

static hal_status_t prepare(jh_cli_t *ctx, const jh_component_archive_t *spec,
                            const char *parent, bool replacing, bool *changed,
                            const char **path) {
  jb_temp_dir_t *scratch = NULL;
  hal_status_t status = jb_temp_dir_create(parent, &scratch);
  if (status != HAL_OK)
    return status;
  const char *base = jb_temp_dir_path(scratch);
  extraction_t job = {
      .ctx = ctx, .spec = spec, .tree = jh_cli_path(ctx, "tree", base, false)};
  status = unpack(&job, base);
  if (status == HAL_OK)
    status = jh_component_manifest(ctx, spec, job.tree, true, path);
  if (status == HAL_OK)
    status = publish(&job, base, replacing, changed);
  const hal_status_t cleanup = jb_temp_dir_remove(&scratch);
  return status == HAL_OK ? cleanup : status;
}

static hal_status_t synchronize(jh_cli_t *ctx,
                                const jh_component_archive_t *spec,
                                const char *parent, bool *changed,
                                const char **path) {
  jb_fs_info_t info = {0};
  hal_status_t status = jb_fs_status(spec->directory, false, &info);
  const bool installed = status == HAL_OK;
  if (installed) {
    if (info.kind != JB_FS_DIRECTORY)
      return HAL_ETYPE;
    status = jh_component_manifest(ctx, spec, spec->directory, false, path);
  }
  if (spec->check || ctx->failure.status != HAL_OK)
    return status;
  if (status != HAL_ENOENT && status != HAL_ECONFIG && status != HAL_ETYPE)
    return status;
  return prepare(ctx, spec, parent, installed, changed, path);
}

static bool valid_spec(const jh_component_archive_t *spec) {
  if (strlen(spec->sha256) != 64 || strpbrk(spec->url, "\r\n") ||
      (spec->stamp && strpbrk(spec->stamp, "\r\n")))
    return false;
  for (size_t i = 0; i < 64; ++i)
    if (jh_hex_digit(spec->sha256[i]) < 0)
      return false;
  if (spec->exclusions)
    for (const char *const *p = spec->exclusions; *p; ++p)
      if (!**p || strpbrk(*p, "\r\n"))
        return false;
  return true;
}

static hal_status_t lock_parent(jh_cli_t *ctx,
                                const jh_component_archive_t *spec,
                                const char *parent,
                                jh_process_directory_lock_t **lock) {
  const char *target = jh_cli_path(ctx, spec->directory, ctx->base, true);
  const char *cwd = jh_cli_path(ctx, ".", ctx->base, true);
  const char *root = jh_cli_path(ctx, spec->root, ctx->base, true);
  if (ctx->failure.status != HAL_OK)
    return ctx->failure.status;
  if (jh_build_inside(cwd, target) || jh_build_inside(root, target) ||
      jh_build_inside(parent, target))
    return HAL_EPERM;
  hal_status_t status = jb_fs_mkdir(parent, true);
  if (status == HAL_OK)
    status = jh_process_lock_directory_mode(parent, false, jh_cli_canceled,
                                            NULL, NULL, NULL, lock);
  return status;
}

const char *jh_component_archive(jh_cli_t *ctx,
                                 const jh_component_archive_t *input,
                                 bool *changed) {
  *changed = false;
  jh_component_archive_t normalized = *input;
  jb_json_span_t directory = jh_span(input->directory);
  directory.length = jh_build_trimmed_length(input->directory);
  normalized.directory = jh_cli_text(ctx, JH_PARTS(directory));
  const jh_component_archive_t *spec = &normalized;
  if (ctx->failure.status != HAL_OK)
    return NULL;
  if (!jh_cli_require(ctx, valid_spec(spec) ? HAL_OK : HAL_EINVAL, 2,
                      "invalid archive SHA-256, URL, stamp or exclusions"))
    return NULL;
  const char *parent = jh_cli_path(ctx, "..", spec->directory, false);
  const char *path = NULL;
  jh_process_directory_lock_t *lock = NULL;
  hal_status_t status = ctx->failure.status;
  if (status == HAL_OK && !spec->check)
    status = lock_parent(ctx, spec, parent, &lock);
  if (status == HAL_OK)
    status = synchronize(ctx, spec, parent, changed, &path);
  const hal_status_t released = jh_process_unlock_directory(&lock);
  if (status == HAL_OK)
    status = released;
  if (status != HAL_OK) {
    const char *message =
        spec->check
            ? "pinned archive installation missing or modified (verify-only): "
            : "cannot install pinned archive: ";
    (void)jh_cli_error(
        ctx, status, status == HAL_ECANCELED ? 130 : 3,
        JH_PARTS(jh_span(message), jh_span(spec->directory), jh_span(" ("),
                 jh_span(hal_status_to_string(status)), jh_span(")")));
    return NULL;
  }
  return path;
}
