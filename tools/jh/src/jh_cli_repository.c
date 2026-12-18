#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "jh_cli_internal.h"
#include "jh_process_support.h"
#include <jb/filesystem.h>
#include <jb/utf8.h>
#include <string.h>
#ifdef _WIN32
#define NOMINMAX
#include <io.h>
#include <windows.h>
static volatile LONG interrupted = 0;
static BOOL WINAPI cancel_console(DWORD event) {
  if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT &&
      event != CTRL_CLOSE_EVENT)
    return FALSE;
  InterlockedExchange(&interrupted, 1);
  /* Returning from a close handler terminates the process. Give the main
   * thread a bounded opportunity to cancel the child and clean up first. */
  if (event == CTRL_CLOSE_EVENT)
    Sleep(3000);
  return TRUE;
}
bool jh_cli_canceled(void *user) {
  (void)user;
  return InterlockedCompareExchange(&interrupted, 0, 0) != 0;
}
#else
#include <errno.h>
#include <signal.h>
#include <stdatomic.h>
#include <sys/stat.h>
JB_STATIC_ASSERT(ATOMIC_INT_LOCK_FREE == 2, "signal flag must be lock-free");
static atomic_int interrupted;
static void cancel_signal(int signal_number) {
  (void)signal_number;
  atomic_store_explicit(&interrupted, 1, memory_order_relaxed);
}
bool jh_cli_canceled(void *user) {
  (void)user;
  return atomic_load_explicit(&interrupted, memory_order_relaxed) != 0;
}
#endif

int jh_cli_repository_hooks(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_root,
                    "repository install-hooks requires --root") ||
      !jh_cli_install_cancellation(ctx))
    return 0;
  /* Git honors GIT_COMMON_DIR even with an explicit --git-dir, so it could
   * write the hook setting to a different repository. */
  jb_string_t common = {0};
  bool common_set = false;
  const bool safe =
      jh_cli_ok(ctx, jb_string_init(&common, jb_heap_allocator())) &&
      jh_cli_ok(ctx, jh_process_environment("GIT_COMMON_DIR", &common,
                                            &common_set)) &&
      jh_cli_require(ctx, common_set ? HAL_ECONFIG : HAL_OK, 2,
                     "unset GIT_COMMON_DIR before installing hooks");
  jb_string_destroy(&common);
  if (!safe)
    return 0;
  const char *root = jh_cli_checkout(ctx);
  const char *git_dir = jh_cli_path(ctx, ".git", root, false);
  const char *hooks = jh_cli_path(ctx, ".githooks", root, false);
  jb_fs_info_t info = {0};
  if (ctx->failure.status != HAL_OK ||
      !jh_cli_require(ctx, jb_fs_status(git_dir, true, &info), 3,
                      "repository install-hooks needs a checkout root") ||
      !jh_cli_require(ctx, jb_fs_status(hooks, false, &info), 3,
                      "repository is missing .githooks") ||
      !jh_cli_require(ctx, info.kind == JB_FS_DIRECTORY ? HAL_OK : HAL_ETYPE, 3,
                      ".githooks must be a directory"))
    return 0;

  const char *const entries[] = {"pre-commit", "commit-msg"};
  const char *paths[COUNTOF(entries)] = {0};
  for (size_t i = 0; i < COUNTOF(entries); ++i) {
    paths[i] = jh_cli_path(ctx, entries[i], hooks, false);
    if (ctx->failure.status != HAL_OK ||
        !jh_cli_require(ctx, jb_fs_status(paths[i], false, &info), 3,
                        "repository hook is missing") ||
        !jh_cli_require(ctx, info.kind == JB_FS_REGULAR ? HAL_OK : HAL_ETYPE, 3,
                        "repository hook must be a regular file"))
      return 0;
  }
#ifndef _WIN32
  for (size_t i = 0; i < COUNTOF(entries); ++i) {
    struct stat mode;
    if (stat(paths[i], &mode) != 0 ||
        chmod(paths[i], mode.st_mode | S_IXUSR | S_IXGRP | S_IXOTH) != 0) {
      (void)jh_cli_error(ctx, HAL_EIO, 3,
                         JH_PARTS(jh_span("cannot make hook executable: "),
                                  jh_span(paths[i])));
      return 0;
    }
  }
#endif
  const char *git =
      ctx->args.present[opt_git] ? ctx->args.values[opt_git] : "git";
  const char *value = ctx->args.present[opt_absolute] ? hooks : ".githooks";
  const char *const args[] = {"--git-dir", git_dir,   "--work-tree",    root,
                              "config",    "--local", "core.hooksPath", value,
                              NULL};
  jb_string_t executable = {0};
  (void)jh_cli_ok(ctx, jb_string_init(&executable, jb_heap_allocator()));
  if (ctx->failure.status == HAL_OK &&
      jh_cli_ok(ctx, jh_process_executable(git, ctx->base, false, &executable,
                                           &ctx->failure))) {
    const jb_process_options_t options = {.executable =
                                              jb_string_data(&executable),
                                          .arguments = args,
                                          .working_directory = root,
                                          .canceled = jh_cli_canceled};
    ctx->process_attempted = true;
    const hal_status_t status = jb_process_run(&options, &ctx->process);
    if (jh_cli_require(ctx, status, status == HAL_ECANCELED ? 130 : 3,
                       "cannot configure Git hooks"))
      (void)jh_cli_require(ctx,
                           ctx->process.exited && ctx->process.exit_code == 0 &&
                                   ctx->process.term_signal == 0
                               ? HAL_OK
                               : HAL_EIO,
                           3, "Git could not save core.hooksPath");
  }
  jb_string_destroy(&executable);
  if (ctx->failure.status == HAL_OK) {
    if (ctx->json) {
      jh_result_begin(ctx, strlen(value) * 2 + 256, 8);
      jh_result_text(ctx, "command", "repository.install-hooks");
      jh_result_text(ctx, "status", "HAL_OK");
      jh_result_text(ctx, "hooksPath", value);
      jh_result_process(ctx);
      (void)jh_result_finish(ctx);
    } else
      (void)jh_cli_stdout(
          ctx, jh_cli_join(ctx, JH_PARTS(jh_span("Git hooks configured: "),
                                         jh_span(value), jh_span("\n"))));
  }
  return 0;
}

bool jh_cli_install_cancellation(jh_cli_t *ctx) {
#ifdef _WIN32
  return jh_cli_require(
      ctx,
      SetConsoleCtrlHandler(cancel_console, TRUE) != FALSE ? HAL_OK : HAL_EIO,
      3, "cannot install console cancellation");
#else
  /* Child processes run in their own process group, so a terminal Ctrl+C or
   * the SIGHUP of a closed VS Code task reaches only jh; it stops them by
   * cancellation. A SIGHUP or SIGTERM the caller ignores stays ignored, as
   * under nohup. */
  static const int signals[] = {SIGINT, SIGTERM, SIGHUP};
  struct sigaction action = {0};
  action.sa_handler = cancel_signal;
  (void)sigemptyset(&action.sa_mask);
  hal_status_t status = HAL_OK;
  for (size_t i = 0; i < COUNTOF(signals) && status == HAL_OK; ++i) {
    struct sigaction previous;
    if (signals[i] != SIGINT && sigaction(signals[i], NULL, &previous) == 0 &&
        previous.sa_handler == SIG_IGN)
      continue;
    if (sigaction(signals[i], &action, NULL) != 0)
      status = HAL_EIO;
  }
  return jh_cli_require(ctx, status, 3, "cannot install signal cancellation");
#endif
}

static hal_status_t stream_bytes(FILE *stream, const char *data,
                                 size_t length) {
  while (length != 0) {
    if (jh_cli_canceled(NULL))
      return HAL_ECANCELED;
#ifdef _WIN32
    const HANDLE handle = (HANDLE)_get_osfhandle(_fileno(stream));
    const DWORD requested = (DWORD)(length > MAXDWORD ? MAXDWORD : length);
    DWORD written = 0;
    if (WriteFile(handle, data, requested, &written, NULL) == FALSE ||
        written == 0)
      return jh_cli_canceled(NULL) ? HAL_ECANCELED : HAL_EIO;
    const size_t count = written;
#else
    const size_t count = fwrite(data, 1, length, stream);
    if (count == 0) {
      if (ferror(stream) != 0 && errno == EINTR) {
        clearerr(stream);
        continue;
      }
      return HAL_EIO;
    }
#endif
    data += count;
    length -= count;
  }
  return HAL_OK;
}

typedef struct {
  bool capture;
  size_t limit;
  jb_string_t bytes;
  /* Internal callers keep Git's diagnostics for their failure message, as the
   * Python helper did with capture_output; NULL streams them to stderr. */
  jb_string_t *errors;
} repository_output_t;

static hal_status_t repository_bytes(void *user, jb_process_stream_t stream,
                                     const unsigned char *data, size_t length) {
  repository_output_t *output = user;
  const char *bytes = (const char *)data;
  if (stream == JB_PROCESS_STDERR) {
    if (output->errors == NULL)
      return stream_bytes(stderr, bytes, length);
    const size_t kept = jb_string_size(output->errors);
    const size_t room = kept < 4096 ? 4096 - kept : 0;
    return room == 0 ? HAL_OK
                     : jh_string_sink(output->errors, bytes,
                                      length < room ? length : room);
  }
  if (!output->capture)
    return stream_bytes(stdout, bytes, length);
  if (length > output->limit - jb_string_size(&output->bytes))
    return HAL_EOVERFLOW;
  return jh_string_sink(&output->bytes, bytes, length);
}

static void result_paths(jh_cli_t *ctx, jb_json_span_t bytes) {
  jh_result_array(ctx, "paths");
  size_t begin = 0;
  while (begin < bytes.length && ctx->failure.status == HAL_OK) {
    const char *nul = memchr(bytes.data + begin, '\0', bytes.length - begin);
    const size_t end = nul == NULL ? bytes.length : (size_t)(nul - bytes.data);
    if (end != begin) {
      size_t bad = 0;
      const jb_json_span_t path = {bytes.data + begin, end - begin};
      if (!jh_cli_require(ctx, jb_utf8_validate(path.data, path.length, &bad),
                          2, "repository path is not UTF-8; use raw output"))
        break;
      if (ctx->failure.status == HAL_OK)
        (void)jh_cli_require(ctx, jb_json_writer_string(&ctx->writer, path), 4,
                             "cannot write path");
    }
    if (nul == NULL)
      break;
    begin = end + 1;
  }
  jh_result_array_end(ctx);
}

static void repository_files(jh_cli_t *ctx, const char *directory,
                             const char *executable, uint32_t timeout,
                             jb_string_t *paths);

bool jh_repository_paths(jh_cli_t *ctx, const char *directory,
                         jb_string_t *paths) {
  jb_string_t git = {0};
  if (jh_cli_ok(ctx, jb_string_init(&git, jb_heap_allocator())) &&
      jh_cli_ok(ctx, jh_process_executable("git", ctx->base, false, &git,
                                           &ctx->failure)))
    repository_files(ctx, directory, jb_string_data(&git), 0, paths);
  jb_string_destroy(&git);
  return ctx->failure.status == HAL_OK;
}

int jh_cli_repository(jh_cli_t *ctx) {
  const jh_arguments_t *args = &ctx->args;
  if (!jh_cli_value(ctx, opt_root, "repository files requires --root") ||
      !jh_cli_value(ctx, opt_git, "repository files requires --git"))
    return 0;
  bool absolute = false;
  if (!jh_cli_ok(ctx,
                 jb_fs_path_is_absolute(args->values[opt_git], &absolute)) ||
      !jh_cli_require(ctx, absolute ? HAL_OK : HAL_EINVAL, 2,
                      "--git requires an absolute executable path"))
    return 0;
  if (args->present[opt_max_bytes] && !ctx->json) {
    (void)jh_cli_require(ctx, HAL_EINVAL, 2,
                         "repository --max-bytes requires --json");
    return 0;
  }
  const char *directory =
      jh_cli_path(ctx, args->values[opt_root], ctx->base, false);
  const char *executable =
      jh_cli_path(ctx, args->values[opt_git], ctx->base, false);
  const uint32_t timeout = (uint32_t)jh_cli_count(
      ctx, opt_timeout_ms, 0, UINT32_MAX,
      "--timeout-ms requires an integer between 0 and 4294967295");
  repository_files(ctx, directory, executable, timeout, NULL);
  return 0;
}

static void repository_files(jh_cli_t *ctx, const char *directory,
                             const char *executable, uint32_t timeout,
                             jb_string_t *paths) {
  jb_string_t errors = {0};
  repository_output_t output = {paths || ctx->json,
                                paths       ? SIZE_MAX
                                : ctx->json ? jh_cli_limit(ctx)
                                            : 0,
                                {0},
                                paths ? &errors : NULL};
  (void)jh_cli_ok(ctx, jb_string_init(&output.bytes, jb_heap_allocator()));
  (void)jh_cli_ok(ctx, jb_string_init(&errors, jb_heap_allocator()));
  const char *child_args[] = {"-C",       directory,  "ls-files",
                              "--cached", "--others", "--exclude-standard",
                              "-z",       NULL};
  jb_process_options_t options = {0};
  options.executable = executable;
  options.arguments = child_args;
  options.working_directory = ctx->base;
  options.timeout_ms = timeout;
  options.output = repository_bytes;
  options.canceled = jh_cli_canceled;
  options.context = &output;
  if (!jh_cli_source(ctx, directory) || !jh_cli_install_cancellation(ctx))
    goto done;
  if (!jh_cli_require(
          ctx, fflush(stdout) == 0 && fflush(stderr) == 0 ? HAL_OK : HAL_EIO, 3,
          "cannot flush output before process launch"))
    goto done;
  ctx->process_attempted = true;
  const hal_status_t status = jb_process_run(&options, &ctx->process);
  if (!jh_cli_require(ctx, status,
                      status == HAL_ECANCELED                           ? 130
                      : status == HAL_ETIMEOUT                          ? 124
                      : status == HAL_ENOMEM || status == HAL_EOVERFLOW ? 4
                                                                        : 3,
                      "cannot enumerate repository files"))
    goto done;
  if (ctx->process.term_signal != 0) {
    (void)jh_cli_require(ctx, HAL_EIO, 128 + (int)ctx->process.term_signal,
                         "Git terminated by a signal");
    goto done;
  }
  if (ctx->process.exit_code != 0) {
    jb_json_span_t detail = jh_string_span(&errors);
    while (detail.length != 0 &&
           strchr(" \t\r\n", detail.data[detail.length - 1]) != NULL)
      --detail.length;
    (void)jh_cli_error(
        ctx, HAL_EIO, (int)ctx->process.exit_code,
        JH_PARTS(jh_span("Git exited with code "),
                 jh_span(jh_cli_size(ctx, ctx->process.exit_code)),
                 jh_span(detail.length != 0 ? ": " : ""), detail));
    goto done;
  }
  if (paths) {
    *paths = output.bytes;
    jb_string_destroy(&errors);
    return;
  }
  if (ctx->json) {
    jh_result_begin(ctx, jb_string_size(&output.bytes) + strlen(directory), 32);
    jh_result_text(ctx, "command", "repository.files");
    jh_result_text(ctx, "status", "HAL_OK");
    jh_result_text(ctx, "root", directory);
    result_paths(ctx, jh_string_span(&output.bytes));
    jh_result_process(ctx);
    (void)jh_result_finish(ctx);
  } else
    (void)jh_cli_require(
        ctx, fflush(stdout) == 0 && fflush(stderr) == 0 ? HAL_OK : HAL_EIO, 3,
        "cannot flush repository output");
done:
  jb_string_destroy(&errors);
  jb_string_destroy(&output.bytes);
}
