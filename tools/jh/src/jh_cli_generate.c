#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "jh_cli_internal.h"
#include "jh_process_support.h"
#include <jb/filesystem.h>
#include <jb/sha256.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <winioctl.h>
#else
#include <sys/stat.h>
#endif

typedef struct {
  const char *path;
  unsigned mode;
  uint8_t digest[JB_SHA256_DIGEST_BYTES];
} fingerprint_t;

typedef struct {
  jb_string_t paths;
  jb_vector_t files;
} snapshot_t;

/* Order by path components, so "a/file" precedes "a.json". */
static int compare_paths(const void *left, const void *right) {
  const char *a = ((const fingerprint_t *)left)->path;
  const char *b = ((const fingerprint_t *)right)->path;
  while (*a && *a == *b) {
    ++a;
    ++b;
  }
  if (*a && *b && (*a == '/' || *b == '/'))
    return *a == '/' ? -1 : 1;
  return (unsigned char)*a - (unsigned char)*b;
}

#ifdef _WIN32
/* Hash the reparse data itself, even when the link is dangling. */
static hal_status_t metadata(const char *path, bool link, unsigned *mode,
                             jb_string_t *target) {
  wchar_t *wide = NULL;
  hal_status_t status = jh_win_wide_path(path, &wide);
  if (status != HAL_OK)
    return status;
  const DWORD attributes = GetFileAttributesW(wide);
  if (attributes == INVALID_FILE_ATTRIBUTES)
    status = HAL_EIO;
  *mode = (attributes & FILE_ATTRIBUTE_READONLY) ? 0444 : 0666;
  if (link && status == HAL_OK) {
    HANDLE handle = CreateFileW(
        wide, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
        OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (handle == INVALID_HANDLE_VALUE)
      status = HAL_EIO;
    else {
      DWORD count = 0;
      status = jb_string_resize(target, MAXIMUM_REPARSE_DATA_BUFFER_SIZE, 0);
      if (status == HAL_OK &&
          !DeviceIoControl(handle, FSCTL_GET_REPARSE_POINT, NULL, 0,
                           jb_string_mutable_data(target),
                           MAXIMUM_REPARSE_DATA_BUFFER_SIZE, &count, NULL))
        status = HAL_EIO;
      if (status == HAL_OK)
        status = jb_string_resize(target, count, 0);
      CloseHandle(handle);
    }
  }
  free(wide);
  return status;
}
#else
static hal_status_t metadata(const char *path, bool link, unsigned *mode,
                             jb_string_t *target) {
  struct stat info;
  if (lstat(path, &info) != 0)
    return HAL_EIO;
  *mode = info.st_mode & 07777u;
  return link ? jh_read_link(path, target) : HAL_OK;
}
#endif

static hal_status_t fingerprint(snapshot_t *state, const char *path,
                                const char *relative) {
  jb_fs_info_t info = {0};
  hal_status_t status = jb_fs_status(path, false, &info);
  if (status != HAL_OK)
    return status == HAL_ENOENT ? HAL_OK : status;
  const bool link = info.kind == JB_FS_LINK;
  if (!link && info.kind != JB_FS_REGULAR)
    return HAL_OK;
  fingerprint_t item = {.path = relative};
  jb_file_data_t contents = {0};
  jb_string_t target = {0};
  status = jb_string_init(&target, jb_heap_allocator());
  if (status == HAL_OK)
    status = metadata(path, link, &item.mode, &target);
  if (status == HAL_OK && !link)
    status = jb_file_read(path, SIZE_MAX, &contents);
  if (status == HAL_OK) {
    jb_sha256_context_t hash;
    jb_sha256_init(&hash);
    if (link)
      jb_sha256_update(&hash, (const uint8_t *)jb_string_data(&target),
                       jb_string_size(&target));
    else if (contents.length)
      jb_sha256_update(&hash, contents.data, contents.length);
    jb_sha256_final(&hash, item.digest);
    status = jb_vector_append(&state->files, &item, 1);
  }
  jb_file_release(&contents);
  jb_string_destroy(&target);
  return status;
}

static bool snapshot(jh_cli_t *ctx, const char *root, snapshot_t *state) {
  jb_string_t path = {0};
  if (!jh_repository_paths(ctx, root, &state->paths) ||
      !jh_cli_ok(ctx, jb_vector_init(&state->files, sizeof(fingerprint_t),
                                     jb_heap_allocator())) ||
      !jh_cli_ok(ctx, jb_string_init(&path, jb_heap_allocator())))
    return false;
  const char *relative = jb_string_data(&state->paths);
  const char *end = relative + jb_string_size(&state->paths);
  for (; relative < end; relative += strlen(relative) + 1) {
    /* The default gate never reads device-test fixtures. */
    if (!strncmp(relative, "tests/hardware/", 15) ||
        !strcmp(relative, "tests/hardware") || !*relative)
      continue;
    if (!jh_cli_require(ctx, jh_cli_canceled(NULL) ? HAL_ECANCELED : HAL_OK,
                        130, "generation canceled") ||
        !jh_cli_ok(ctx, jh_path_join(root, relative, &path)))
      break;
    const hal_status_t status =
        fingerprint(state, jb_string_data(&path), relative);
    if (status != HAL_OK) {
      (void)jh_cli_error(
          ctx, status, 2,
          JH_PARTS(jh_span("cannot snapshot "), jh_span(relative)));
      break;
    }
  }
  jb_string_destroy(&path);
  if (jb_vector_size(&state->files) > 1)
    qsort(jb_vector_data(&state->files), jb_vector_size(&state->files),
          sizeof(fingerprint_t), compare_paths);
  return ctx->failure.status == HAL_OK;
}

static void release_snapshot(snapshot_t *state) {
  jb_vector_destroy(&state->files);
  jb_string_destroy(&state->paths);
}

static bool report(jh_cli_t *ctx, const char *root, const snapshot_t *before,
                   const snapshot_t *after, bool check) {
  jb_string_t lines = {0};
  hal_status_t status = jb_string_init(&lines, jb_heap_allocator());
  size_t changed = 0, a = 0, b = 0;
  const size_t n = jb_vector_size(&before->files);
  const size_t m = jb_vector_size(&after->files);
  while (status == HAL_OK && (a < n || b < m)) {
    const fingerprint_t *left =
        a < n ? jb_vector_const_at(&before->files, a) : NULL;
    const fingerprint_t *right =
        b < m ? jb_vector_const_at(&after->files, b) : NULL;
    const int order = !left ? 1 : !right ? -1 : compare_paths(left, right);
    if (order <= 0)
      ++a;
    if (order >= 0)
      ++b;
    if (order == 0 && left->mode == right->mode &&
        !memcmp(left->digest, right->digest, sizeof(left->digest)))
      continue;
    ++changed;
    jh_put(&lines, &status, "  - ");
    jh_put(&lines, &status, order > 0 ? right->path : left->path);
    jh_put(&lines, &status, "\n");
  }
  if (!changed)
    jh_put(&lines, &status, "  (none)\n");
  (void)jh_cli_ok(ctx, status);
  const jb_json_span_t text = jh_cli_join(
      ctx, JH_PARTS(jh_span(check ? "Mode: check\n" : "Mode: write\n"),
                    jh_span("Generated artifacts changed: "),
                    jh_span(jh_cli_size(ctx, changed)), jh_span("\n"),
                    jh_string_span(&lines)));
  jb_string_destroy(&lines);
  if (!jh_cli_stdout(ctx, jh_span("\n")) || !jh_cli_stdout(ctx, text))
    return false;
  if (ctx->args.present[opt_report_file]) {
    const char *path =
        jh_cli_path(ctx, ctx->args.values[opt_report_file], root, false);
    bool different = false;
    if (ctx->failure.status != HAL_OK ||
        !jh_cli_require(ctx,
                        jb_file_write_atomic(path, text.data, text.length,
                                             false, &different),
                        2, "cannot write generated artifact report"))
      return false;
  }
  return jh_cli_require(ctx, check && changed ? HAL_ECONFIG : HAL_OK, 2,
                        "check mode changed repository files");
}

int jh_cli_generate_all(jh_cli_t *ctx) {
  const char *root = jh_cli_generator(ctx, "generate all");
  if (!jh_cli_require(ctx, ctx->json ? HAL_EINVAL : HAL_OK, 2,
                      "generate all does not support --json") ||
      (ctx->args.present[opt_report_file] &&
       !jh_cli_value(ctx, opt_report_file, "--report-file needs a path")))
    return 0;
  const bool check = ctx->args.present[opt_check];
  const struct {
    const char *title, *group;
  } steps[] = {{"HAL feature registry", "features"},
               {"static board registry", "boards"},
               {"device type defaults", "device-defaults"},
               {"example VS Code files", "examples"},
               {"root VS Code files", "workspace"},
               {"repository SBOM", NULL}};
  snapshot_t before = {0}, after = {0};
  int code = 0;
  if (!snapshot(ctx, root, &before))
    goto done;
  for (size_t i = 0; i < COUNTOF(steps); ++i) {
    const char *group = steps[i].group;
    const char *const generate[] = {
        "jh", "generate", group, "--root", root, check ? "--check" : "--write"};
    const char *const sbom[] = {"jh", "sbom", "--root", root, "--check"};
    const char *const *argv = group ? generate : sbom;
    const size_t argc = group ? COUNTOF(generate) : COUNTOF(sbom) - !check;
    printf("\n== %s ==\n$ scripts/jh", steps[i].title);
    for (size_t j = 1; j < argc; ++j)
      printf(" %s", argv[j]);
    puts("");
    fflush(stdout);
    code = jh_cli_run(argc, argv);
    if (code) {
      fprintf(stderr, "error: generator failed with exit code %d:", code);
      for (size_t j = 1; j < argc; ++j)
        fprintf(stderr, " %s", argv[j]);
      fputc('\n', stderr);
      break;
    }
  }
  if (snapshot(ctx, root, &after))
    (void)report(ctx, root, &before, &after, check);
done:
  release_snapshot(&after);
  release_snapshot(&before);
  return code;
}
