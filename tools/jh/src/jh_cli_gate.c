#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "jh_cli_internal.h"
#include "jh_process_support.h"
#include <inttypes.h>
#include <jb/filesystem.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

static uint64_t gate_seconds(void) {
#ifdef _WIN32
  return GetTickCount64() / 1000;
#else
  struct timespec now = {0};
  (void)clock_gettime(CLOCK_MONOTONIC, &now);
  return (uint64_t)now.tv_sec;
#endif
}

static hal_status_t forward_output(void *context, jb_process_stream_t stream,
                                   const unsigned char *data, size_t length) {
  (void)context;
  FILE *destination = stream == JB_PROCESS_STDERR ? stderr : stdout;
  return fwrite(data, 1, length, destination) == length &&
                 fflush(destination) == 0
             ? HAL_OK
             : HAL_EIO;
}

static bool stage_run(jh_cli_t *ctx, const char *runner, const char *entry,
                      const char *root, const char *stage, const char *jobs) {
  const char *const arguments[] = {entry,    "--run-stage", stage,
                                   "--jobs", jobs,          NULL};
  const jb_process_options_t options = {
      .executable = runner,
      .arguments = runner == entry ? arguments + 1 : arguments,
      .working_directory = root,
      .output = forward_output,
      .canceled = jh_cli_canceled};
  ctx->process_attempted = true;
  const hal_status_t status = jb_process_run(&options, &ctx->process);
  if (!jh_cli_require(ctx, status, status == HAL_ECANCELED ? 130 : 3,
                      "cannot run quality gate stage"))
    return false;
  return ctx->process.exited && ctx->process.exit_code == 0 &&
                 ctx->process.term_signal == 0
             ? true
             : jh_cli_error(ctx, HAL_EIO, 1,
                            JH_PARTS(jh_span("quality gate stage failed: "),
                                     jh_span(stage)));
}

static bool timing(jh_cli_t *ctx, jb_string_t *text, const char *report,
                   const char *stage, uint64_t seconds) {
  if (stage != NULL) {
    char row[32];
    (void)snprintf(row, sizeof(row), "\t%" PRIu64 "\n", seconds);
    hal_status_t status = jh_append(text, stage);
    jh_put(text, &status, row);
    if (!jh_cli_ok(ctx, status))
      return false;
  }
  bool changed = false;
  return jh_cli_ok(ctx, jh_write_generated(report, jh_string_span(text),
                                           &changed, &ctx->failure));
}

static void show_details(const char *path) {
  jb_file_data_t contents = {0};
  if (path != NULL && jb_file_read(path, 1024 * 1024, &contents) == HAL_OK) {
    printf("\n  Generated artifacts:\n");
    const unsigned char *line = contents.data;
    const unsigned char *end = line + contents.length;
    while (line < end) {
      const unsigned char *newline = memchr(line, '\n', (size_t)(end - line));
      if (newline == NULL)
        newline = end;
      printf("    %.*s\n", (int)(newline - line), line);
      line = newline == end ? end : newline + 1;
    }
  }
  jb_file_release(&contents);
}

int jh_cli_gate(jh_cli_t *ctx) {
  const jb_vector_t *stages = &ctx->args.lists[opt_stage];
  const size_t count = jb_vector_size(stages);
  if (!jh_cli_value(ctx, opt_root, "gate run requires --root") ||
      !jh_cli_value(ctx, opt_entry, "gate run requires --entry") ||
      !jh_cli_value(ctx, opt_output, "gate run requires --output") ||
      !jh_cli_require(
          ctx, count != 0 && !ctx->json ? HAL_OK : HAL_EINVAL, 2,
          "gate run requires at least one --stage and prints text") ||
      !jh_cli_install_cancellation(ctx))
    return 0;
  for (size_t i = 0; i < count; ++i) {
    const char *stage = jb_string_data(jh_list_at(stages, i));
    if (!jh_cli_require(
            ctx,
            *stage != '\0' &&
                    strspn(stage, "abcdefghijklmnopqrstuvwxyz0123456789-_") ==
                        strlen(stage)
                ? HAL_OK
                : HAL_EINVAL,
            2, "invalid quality gate stage name"))
      return 0;
  }
  const char *root = jh_cli_checkout(ctx);
  const char *entry =
      jh_cli_path(ctx, ctx->args.values[opt_entry], ctx->base, true);
  const char *report =
      jh_cli_path(ctx, ctx->args.values[opt_output], ctx->base, false);
  const char *details =
      ctx->args.present[opt_file]
          ? jh_cli_path(ctx, ctx->args.values[opt_file], ctx->base, false)
          : NULL;
  const size_t jobs =
      jh_cli_count(ctx, opt_jobs, 4, INT32_MAX, "jobs must be positive");
  if (!jh_cli_require(ctx, jobs > 0 ? HAL_OK : HAL_EINVAL, 2,
                      "jobs must be positive"))
    return 0;
  const char *job_text = jh_cli_size(ctx, jobs);
  jb_string_t executable = {0}, table = {0};
  jb_vector_t durations = {0};
  const char *runner = entry;
  if (ctx->args.present[opt_tool] &&
      jh_cli_ok(ctx, jb_string_init(&executable, jb_heap_allocator())) &&
      jh_cli_ok(ctx,
                jh_process_executable(ctx->args.values[opt_tool], ctx->base,
                                      false, &executable, &ctx->failure)))
    runner = jb_string_data(&executable);
  const uint64_t started = gate_seconds();
  if (ctx->failure.status == HAL_OK &&
      jh_cli_ok(ctx, jb_vector_init(&durations, sizeof(uint64_t),
                                    jb_heap_allocator())) &&
      jh_cli_ok(ctx, jb_vector_reserve(&durations, count)) &&
      jh_cli_ok(ctx, jb_string_init(&table, jb_heap_allocator())) &&
      jh_cli_ok(ctx, jh_append(&table, "stage\tseconds\n")) &&
      timing(ctx, &table, report, NULL, 0)) {
    for (size_t i = 0; i < count; ++i) {
      const char *stage = jb_string_data(jh_list_at(stages, i));
      printf("\nStage %zu/%zu: %s\n", i + 1, count, stage);
      fflush(stdout);
      const uint64_t began = gate_seconds();
      if (!stage_run(ctx, runner, entry, root, stage, job_text))
        break;
      const uint64_t elapsed = gate_seconds() - began;
      if (!timing(ctx, &table, report, stage, elapsed) ||
          !jh_cli_ok(ctx, jb_vector_append(&durations, &elapsed, 1)))
        break;
      printf("[PASS] Stage %s passed in %" PRIu64 "s.\n", stage, elapsed);
    }
  }
  if (ctx->failure.status == HAL_OK) {
    printf("\n  ALL STAGES PASSED\n\n");
    for (size_t i = 0; i < count; ++i) {
      const uint64_t *seconds = jb_vector_const_at(&durations, i);
      printf("  %-22s PASS  %5" PRIu64 "s\n",
             jb_string_data(jh_list_at(stages, i)), *seconds);
    }
    show_details(details);
    printf("\n  Total time: %" PRIu64 "s\n\n", gate_seconds() - started);
  }
  jb_vector_destroy(&durations);
  jb_string_destroy(&table);
  jb_string_destroy(&executable);
  return 0;
}
