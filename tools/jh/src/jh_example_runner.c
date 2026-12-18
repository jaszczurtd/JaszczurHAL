/* Build each assembly in one worker so that its variants run in sequence. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "jh_example_runner.h"
#include "jh_esp_internal.h"
#include "jh_process_support.h"
#include <jb/filesystem.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <process.h>
#include <windows.h>
typedef CRITICAL_SECTION example_mutex_t;
#else
#include <pthread.h>
#include <time.h>
typedef pthread_mutex_t example_mutex_t;
#endif

typedef struct {
  size_t start, end;
  const char *project, *log, *where;
  const char *failed_variant;
} example_group_t;

typedef struct {
  const char *root, *tool, *python;
  const jb_vector_t *builds;
  const char *const *environment;
  jb_vector_t groups;
  example_mutex_t mutex;
  FILE *summary;
  size_t next, first_failed;
  bool verbose;
} example_runner_t;

static uint64_t now_ms(void) {
#ifdef _WIN32
  return GetTickCount64();
#else
  struct timespec value = {0};
  (void)clock_gettime(CLOCK_MONOTONIC, &value);
  return (uint64_t)value.tv_sec * 1000 + (uint64_t)value.tv_nsec / 1000000;
#endif
}

static FILE *open_log(const char *path, bool write) {
#ifdef _WIN32
  wchar_t *wide = NULL;
  if (jh_win_wide_path(path, &wide) != HAL_OK)
    return NULL;
  FILE *log = _wfopen(wide, write ? L"wb" : L"rb");
  free(wide);
  return log;
#else
  return fopen(path, write ? "wb" : "rb");
#endif
}

static void show_log_tail(const char *path) {
  FILE *log = open_log(path, false);
  if (log == NULL)
    return;
  unsigned char buffer[65536];
  if (fseek(log, -(long)sizeof buffer, SEEK_END) != 0)
    rewind(log);
  const size_t size = fread(buffer, 1, sizeof buffer, log);
  size_t start = size, lines = 0;
  while (start != 0) {
    --start;
    if (buffer[start] == '\n' && start + 1 < size && ++lines == 80) {
      ++start;
      break;
    }
  }
  (void)fwrite(buffer + start, 1, size - start, stderr);
  (void)fclose(log);
}

static hal_status_t log_output(void *context, jb_process_stream_t stream,
                               const unsigned char *data, size_t size) {
  (void)stream;
  return fwrite(data, 1, size, context) == size ? HAL_OK : HAL_EIO;
}

static bool compile(const example_runner_t *runner, example_group_t *group,
                    FILE *log, const example_build_t *build) {
  const char *arguments[19] = {"compile",     "--root",         runner->root,
                               "--project",   group->project,   "--target",
                               build->target, "--manifest-only"};
  size_t count = 8;
  if (build->assembly[0] != '\0') {
    arguments[count++] = "--assembly";
    arguments[count++] = build->assembly;
  }
  if (build->variant[0] != '\0') {
    arguments[count++] = "--variant";
    arguments[count++] = build->variant;
  }
  if (runner->python[0] != '\0') {
    arguments[count++] = "--python";
    arguments[count++] = runner->python;
  }
  if (runner->verbose) {
    arguments[count++] = "--verbose";
    fprintf(log, "+ %s", runner->tool);
    for (size_t i = 0; i < count; ++i)
      fprintf(log, " %s", arguments[i]);
    fputc('\n', log);
  }
  const jb_process_options_t options = {.executable = runner->tool,
                                        .arguments = arguments,
                                        .working_directory = runner->root,
                                        .environment = runner->environment,
                                        .output = log_output,
                                        .canceled = jh_cli_canceled,
                                        .context = log};
  jb_process_result_t result = {0};
  const hal_status_t status = jb_process_run(&options, &result);
  if (status != HAL_OK)
    fprintf(log, "Cannot run jh compile: %s\n", hal_status_to_string(status));
  return status == HAL_OK && result.exited && result.term_signal == 0 &&
         result.exit_code == 0;
}

static bool build_group(const example_runner_t *runner,
                        example_group_t *group) {
  FILE *log = open_log(group->log, true);
  if (log == NULL) {
    fprintf(stderr, "Cannot open example log %s\n", group->log);
    return false;
  }
  bool success = true;
  for (size_t i = group->start; i < group->end && success; ++i) {
    const example_build_t *build = jb_vector_const_at(runner->builds, i);
    success = compile(runner, group, log, build);
    if (!success)
      group->failed_variant = build->variant;
  }
  return fclose(log) == 0 && success;
}

static void lock_queue(example_runner_t *runner) {
#ifdef _WIN32
  EnterCriticalSection(&runner->mutex);
#else
  (void)pthread_mutex_lock(&runner->mutex);
#endif
}

static void unlock_queue(example_runner_t *runner) {
#ifdef _WIN32
  LeaveCriticalSection(&runner->mutex);
#else
  (void)pthread_mutex_unlock(&runner->mutex);
#endif
}

static void work(example_runner_t *runner) {
  const size_t count = jb_vector_size(&runner->groups);
  while (!jh_cli_canceled(NULL)) {
    lock_queue(runner);
    const size_t index = runner->next++;
    unlock_queue(runner);
    if (index >= count)
      break;
    example_group_t *group = jb_vector_at(&runner->groups, index);
    const example_build_t *build =
        jb_vector_const_at(runner->builds, group->start);
    const uint64_t started = now_ms();
    const bool success = build_group(runner, group);
    const double seconds = (double)(now_ms() - started) / 1000.0;
    lock_queue(runner);
    if (success) {
      fprintf(runner->summary, "pass %s@%s (%.1fs)\n", build->example,
              group->where, seconds);
    } else {
      const char *variant = group->failed_variant;
      fprintf(runner->summary, "fail %s%s%s@%s (%.1fs, log: %s)\n",
              build->example, variant[0] ? ":" : "", variant, group->where,
              seconds, group->log);
      if (runner->first_failed == SIZE_MAX)
        runner->first_failed = index;
    }
    fflush(runner->summary);
    unlock_queue(runner);
  }
}

#ifdef _WIN32
static unsigned __stdcall worker_entry(void *context) {
  work(context);
  return 0;
}
#else
static void *worker_entry(void *context) {
  work(context);
  return NULL;
}
#endif

static bool run_workers(example_runner_t *runner, size_t workers) {
  bool started = true;
#ifdef _WIN32
  if (!InitializeCriticalSectionAndSpinCount(&runner->mutex, 0))
    return false;
  if (workers == 2) {
    HANDLE worker =
        (HANDLE)_beginthreadex(NULL, 0, worker_entry, runner, 0, NULL);
    started = worker != NULL;
    if (started) {
      work(runner);
      (void)WaitForSingleObject(worker, INFINITE);
      (void)CloseHandle(worker);
    }
  } else {
    work(runner);
  }
  DeleteCriticalSection(&runner->mutex);
#else
  if (pthread_mutex_init(&runner->mutex, NULL) != 0)
    return false;
  if (workers == 2) {
    pthread_t worker;
    started = pthread_create(&worker, NULL, worker_entry, runner) == 0;
    if (started) {
      work(runner);
      (void)pthread_join(worker, NULL);
    }
  } else {
    work(runner);
  }
  (void)pthread_mutex_destroy(&runner->mutex);
#endif
  return started;
}

static void collect_groups(jh_cli_t *ctx, example_runner_t *runner,
                           const char *target, const char *examples,
                           const char *logs, size_t *projects,
                           size_t *configurations) {
  const char *previous = NULL;
  for (size_t i = 0;
       i < jb_vector_size(runner->builds) && ctx->failure.status == HAL_OK;
       ++i) {
    const example_build_t *build = jb_vector_const_at(runner->builds, i);
    if (strcmp(build->target, target) != 0)
      continue;
    ++*configurations;
    const size_t count = jb_vector_size(&runner->groups);
    if (count != 0) {
      example_group_t *last = jb_vector_at(&runner->groups, count - 1);
      const example_build_t *first =
          jb_vector_const_at(runner->builds, last->start);
      if (last->end == i && strcmp(first->example, build->example) == 0 &&
          strcmp(first->assembly, build->assembly) == 0) {
        ++last->end;
        continue;
      }
    }
    if (previous == NULL || strcmp(previous, build->example) != 0) {
      ++*projects;
      previous = build->example;
    }
    const bool assembly = build->assembly[0] != '\0';
    const char *name = jh_cli_text(
        ctx, JH_PARTS(jh_span("jh_examples_dispatcher_"), jh_span(target),
                      jh_span(assembly ? "-" : ""), jh_span(build->assembly),
                      jh_span("_"), jh_span(build->example), jh_span(".log")));
    const example_group_t group = {
        .start = i,
        .end = i + 1,
        .project = jh_cli_path(ctx, build->example, examples, false),
        .where = jh_cli_text(ctx, JH_PARTS(jh_span(target),
                                           jh_span(assembly ? "/" : ""),
                                           jh_span(build->assembly))),
        .log = jh_cli_path(ctx, name, logs, false),
        .failed_variant = ""};
    (void)jh_cli_ok(ctx, jb_vector_append(&runner->groups, &group, 1));
  }
}

static bool build_environment(jh_cli_t *ctx, jb_vector_t *values,
                              jb_vector_t *entries, size_t jobs,
                              const char *root) {
  const jh_esp_options_t options = {0};
  jh_esp_t environment = {.options = &options, .failure = &ctx->failure};
  const char *count = jh_cli_size(ctx, jobs);
  if (esp_list_init(&environment, &environment.strings) &&
      esp_environment_capture(&environment, values) &&
      (!ctx->args.present[opt_compiler_cache] ||
       jh_cache_environment(ctx, root, ctx->args.values[opt_target], values)) &&
      esp_environment_set(&environment, values, "CMAKE_BUILD_PARALLEL_LEVEL",
                          count) &&
      esp_environment_set(&environment, values, "JH_VSCODE_MEMORY_OVERVIEW",
                          "0") &&
      jh_cli_ok(ctx, jb_vector_init(entries, sizeof(const char *),
                                    jb_heap_allocator()))) {
    for (size_t i = 0;
         i < jb_vector_size(values) && ctx->failure.status == HAL_OK; ++i) {
      const char *entry = jb_string_data(jh_list_at(values, i));
      (void)jh_cli_ok(ctx, jb_vector_append(entries, &entry, 1));
    }
    const char *end = NULL;
    (void)jh_cli_ok(ctx, jb_vector_append(entries, &end, 1));
  }
  jh_list_destroy(&environment.strings);
  return ctx->failure.status == HAL_OK;
}

void jh_example_build(jh_cli_t *ctx, const char *root, const char *examples,
                      const jb_vector_t *builds) {
  const char *target = ctx->args.values[opt_target];
  const size_t budget = jh_cli_count(ctx, opt_jobs, 1, INT_MAX,
                                     "--jobs needs a positive integer");
  if (!jh_cli_require(ctx, budget != 0 ? HAL_OK : HAL_EINVAL, 2,
                      "--jobs needs a positive integer"))
    return;
  const char *logs = jh_cli_path(ctx, ".build/examples/logs", root, false);
  example_runner_t runner = {.root = root,
                             .builds = builds,
                             .tool = jh_cli_executable(ctx, root),
                             .python = ctx->args.values[opt_python],
                             .summary = ctx->json ? stderr : stdout,
                             .first_failed = SIZE_MAX,
                             .verbose = ctx->args.present[opt_verbose]};
  size_t projects = 0, configurations = 0;
  if (jh_cli_ok(ctx, jb_vector_init(&runner.groups, sizeof(example_group_t),
                                    jb_heap_allocator())))
    collect_groups(ctx, &runner, target, examples, logs, &projects,
                   &configurations);
  const size_t groups = jb_vector_size(&runner.groups);
  jb_vector_t values = {0}, entries = {0};
  if (ctx->failure.status == HAL_OK && groups == 0) {
    fprintf(runner.summary, "no examples to build for target %s\n", target);
  } else if (ctx->failure.status == HAL_OK &&
             jh_cli_ok(ctx, jb_fs_mkdir(logs, true))) {
    const size_t workers = budget > 1 && groups > 1 ? 2 : 1;
    const size_t jobs = budget / workers;
    if (build_environment(ctx, &values, &entries, jobs, root)) {
      runner.environment = jb_vector_const_data(&entries);
      fprintf(runner.summary,
              "scheduler: %zu project worker(s), %zu compiler job(s) each\n",
              workers, jobs);
      fflush(runner.summary);
      if (!run_workers(&runner, workers)) {
        (void)jh_cli_require(ctx, HAL_EIO, 1, "cannot start example workers");
      } else if (jh_cli_canceled(NULL)) {
        (void)jh_cli_require(ctx, HAL_ECANCELED, 130, "canceled");
      } else if (runner.first_failed != SIZE_MAX) {
        const example_group_t *failed =
            jb_vector_const_at(&runner.groups, runner.first_failed);
        show_log_tail(failed->log);
        (void)jh_cli_error(
            ctx, HAL_EIO, 1,
            JH_PARTS(jh_span("example failed: "), jh_span(failed->project),
                     jh_span(" (log: "), jh_span(failed->log), jh_span(")")));
      } else {
        fprintf(
            runner.summary,
            "built %zu configuration(s) from %zu example project(s) for %s\n",
            configurations, projects, target);
      }
      if (ctx->args.present[opt_compiler_cache] && !jh_cli_canceled(NULL)) {
        const char *args[] = {"--show-log-stats", NULL};
        const jb_process_options_t options = {
            .executable =
                esp_environment_get(&values, "CMAKE_C_COMPILER_LAUNCHER"),
            .arguments = args,
            .working_directory = root,
            .environment = runner.environment,
            .output = log_output,
            .canceled = jh_cli_canceled,
            .context = runner.summary};
        jb_process_result_t result = {0};
        const hal_status_t status = jb_process_run(&options, &result);
        (void)jh_cli_require(ctx,
                             status != HAL_OK ? status
                             : result.exited && !result.exit_code &&
                                     !result.term_signal
                                 ? HAL_OK
                                 : HAL_EIO,
                             1, "cannot read compiler cache statistics");
      }
    }
  }
  if (ctx->json && ctx->failure.status == HAL_OK) {
    jh_result_begin(ctx, 256, 8);
    jh_result_text(ctx, "command", "example.build");
    jh_result_text(ctx, "status", "HAL_OK");
    jh_result_text(ctx, "target", target);
    jh_result_number(ctx, "configurations", configurations);
    jh_result_number(ctx, "projects", projects);
    (void)jh_result_finish(ctx);
  }
  jb_vector_destroy(&entries);
  jh_list_destroy(&values);
  jb_vector_destroy(&runner.groups);
}
