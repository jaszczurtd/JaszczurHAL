/* Run PMD's CPD command and expose its XML report as structured data. */
#include "jh_cpd_report.h"
#include "jh_process_support.h"
#include <jb/filesystem.h>
#include <limits.h>
#include <string.h>

static const char *scanner(jh_esp_t *e, const char *pmd, jb_vector_t *args,
                           jb_vector_t *env) {
  const char *heap = esp_environment_get(env, "PMD_JAVA_OPTS");
  if (heap == NULL) {
    heap = "-Xmx512m";
    (void)esp_environment_set(e, env, "PMD_JAVA_OPTS", heap);
  }
#ifdef _WIN32
  const size_t size = strlen(pmd);
  const char *ext = size >= 4 ? pmd + size - 4 : "";
  if (_stricmp(ext, ".bat") == 0) {
    /* A pinned PMD distribution exposes the same CLI in its jars. Calling
     * Java directly avoids reinterpretation of path arguments by cmd.exe. */
    const char *installation = esp_parent(e, esp_parent(e, pmd));
    const char *configuration = esp_join(e, installation, "conf");
    const char *libraries = esp_join(e, installation, "lib/*");
    const char *previous = esp_environment_get(env, "CLASSPATH");
    const char *classpath =
        ESP_TEXT(e, jh_span(previous != NULL ? previous : ""),
                 jh_span(previous != NULL ? ";" : ""), jh_span(configuration),
                 jh_span(";"), jh_span(libraries));
    const char *java_options = esp_environment_get(env, "JDK_JAVA_OPTIONS");
    const char *combined =
        ESP_TEXT(e, jh_span(java_options != NULL ? java_options : ""),
                 jh_span(java_options != NULL ? " " : ""), jh_span(heap));
    (void)esp_environment_set(e, env, "JDK_JAVA_OPTIONS", combined);
    (void)esp_push(e, args, jh_span("-cp"));
    (void)esp_push(e, args, jh_span(classpath));
    (void)esp_push(e, args, jh_span("net.sourceforge.pmd.cli.PmdCli"));
    return esp_find_program(e, env, "java");
  }
#else
  (void)args;
#endif
  return pmd;
}

bool jh_cpd_scan_report(jh_esp_t *e, const char *pmd, const char *source_list,
                        const char *report, const char *language,
                        size_t minimum) {
  jb_vector_t args = {0}, env = {0};
  jb_string_t errors = {0}, output = {0};
  if (esp_list_init(e, &args) && esp_environment_capture(e, &env) &&
      esp_storage(e, jb_string_init(&output, jb_heap_allocator())) &&
      esp_storage(e, jb_string_init(&errors, jb_heap_allocator()))) {
    const char *program = scanner(e, pmd, &args, &env);
    const char *const arguments[] = {"cpd",
                                     "--minimum-tokens",
                                     esp_decimal(e, minimum),
                                     "--language",
                                     language,
                                     "--file-list",
                                     source_list,
                                     "--format",
                                     "xml",
                                     "--report-file",
                                     report,
                                     "--relativize-paths-with",
                                     e->repo_root,
                                     "--no-fail-on-violation"};
    for (size_t i = 0; i < COUNTOF(arguments) && esp_ok(e); ++i)
      (void)esp_push(e, &args, jh_span(arguments[i]));
    const esp_process_t process = {.program = program,
                                   .arguments = &args,
                                   .directory = e->repo_root,
                                   .environment = &env,
                                   .mode = ESP_RUN_CAPTURE,
                                   .out = &output,
                                   .err = &errors};
    int code = -1;
    if (esp_ok(e) && program == NULL)
      (void)ESP_FAIL(e, jh_span("cannot find the Java executable for PMD"));
    if (esp_ok(e) && (esp_process(e, &process, &code) != HAL_OK || code != 0)) {
      const jb_json_span_t detail = jb_string_size(&errors) != 0
                                        ? jh_string_span(&errors)
                                        : jh_string_span(&output);
      (void)ESP_FAIL(e, jh_span("PMD CPD failed: "), esp_strip(detail));
    }
  }
  jb_string_destroy(&errors);
  jb_string_destroy(&output);
  jh_list_destroy(&env);
  jh_list_destroy(&args);
  if (esp_ok(e) && !esp_is_file(report))
    (void)ESP_FAIL(e, jh_span("PMD did not produce its XML report: "),
                   jh_span(report));
  return esp_ok(e);
}

static void report_result(jh_cli_t *ctx, const cpd_report_t *report,
                          bool scanning) {
  const size_t groups = jb_vector_size(&report->groups);
  if (!ctx->json) {
    printf("CPD report: %zu source files, %zu duplicate group(s)\n",
           jb_vector_size(&report->files), groups);
    return;
  }
  size_t bytes = 1024 + groups * 200;
  for (size_t i = 0; i < jb_vector_size(&report->files); ++i) {
    const cpd_file_t *file = jb_vector_const_at(&report->files, i);
    bytes += 6 * strlen(file->path) + 60;
  }
  for (size_t i = 0; i < jb_vector_size(&report->locations); ++i) {
    const cpd_location_t *location = jb_vector_const_at(&report->locations, i);
    const cpd_file_t *file = jb_vector_const_at(&report->files, location->file);
    bytes += 6 * strlen(file->path) + 150;
  }
  jh_result_begin(ctx, bytes, 24);
  jh_result_text(ctx, "command", scanning ? "cpd.scan" : "cpd.inspect");
  jh_result_text(ctx, "status", "HAL_OK");
  jh_result_array(ctx, "files");
  for (size_t i = 0; i < jb_vector_size(&report->files); ++i) {
    const cpd_file_t *file = jb_vector_const_at(&report->files, i);
    jh_result_object(ctx, NULL);
    jh_result_text(ctx, "path", file->path);
    jh_result_number(ctx, "tokens", file->tokens);
    jh_result_object_end(ctx);
  }
  jh_result_array_end(ctx);
  jh_result_array(ctx, "groups");
  for (size_t i = 0; i < groups; ++i) {
    const cpd_group_t *group = jb_vector_const_at(&report->groups, i);
    jh_result_object(ctx, NULL);
    jh_result_number(ctx, "tokens", group->tokens);
    jh_result_array(ctx, "occurrences");
    for (size_t j = 0; j < group->count; ++j) {
      const cpd_location_t *location =
          jb_vector_const_at(&report->locations, group->first + j);
      const cpd_file_t *file =
          jb_vector_const_at(&report->files, location->file);
      jh_result_object(ctx, NULL);
      jh_result_text(ctx, "path", file->path);
      jh_result_number(ctx, "line", location->line);
      jh_result_number(ctx, "beginToken", location->begin);
      jh_result_number(ctx, "endToken", location->end);
      jh_result_object_end(ctx);
    }
    jh_result_array_end(ctx);
    jh_result_object_end(ctx);
  }
  jh_result_array_end(ctx);
  (void)jh_result_finish(ctx);
}

int jh_cli_cpd(jh_cli_t *ctx) {
  const bool scanning = strcmp(ctx->command->name, "cpd.scan") == 0;
  if (!jh_cli_value(ctx, opt_root, "cpd requires --root") ||
      !jh_cli_value(ctx, opt_file, "cpd requires --file") ||
      (scanning &&
       (!jh_cli_value(ctx, opt_tool, "cpd scan requires a PMD executable") ||
        !jh_cli_value(ctx, opt_output, "cpd scan requires --output") ||
        !jh_cli_value(ctx, opt_language, "cpd scan requires --language") ||
        !jh_cli_install_cancellation(ctx))))
    return 0;
  /* Resolved as in cpd gate: PMD and the report name real source paths. */
  const char *root =
      jh_cli_path(ctx, ctx->args.values[opt_root], ctx->base, true);
  const char *input =
      jh_cli_path(ctx, ctx->args.values[opt_file], ctx->base, false);
  const jh_esp_options_t options = {.base = ctx->base,
                                    .canceled = jh_cli_canceled};
  jh_esp_t e = {.options = &options,
                .repo_root = root,
                .failure = &ctx->failure,
                .log = stderr};
  const char *report_path = input;
  const char *destination = NULL;
  jb_temp_dir_t *scratch = NULL;
  if (!esp_list_init(&e, &e.strings))
    return 0;
  if (scanning && esp_ok(&e)) {
    const char *language = ctx->args.values[opt_language];
    if (!jh_cli_require(ctx,
                        strcmp(language, "cpp") == 0 ||
                                strcmp(language, "python") == 0
                            ? HAL_OK
                            : HAL_EINVAL,
                        2, "unsupported CPD language"))
      goto done;
    const size_t minimum =
        jh_cli_count(ctx, opt_minimum_tokens, 100, INT_MAX,
                     "CPD threshold must be a positive integer");
    if (!jh_cli_require(ctx, minimum != 0 ? HAL_OK : HAL_EINVAL, 2,
                        "CPD threshold must be a positive integer"))
      goto done;
    destination =
        jh_cli_path(ctx, ctx->args.values[opt_output], ctx->base, false);
    const char *pmd =
        jh_cli_path(ctx, ctx->args.values[opt_tool], ctx->base, true);
    if (!jh_cli_ok(ctx, jh_process_scratch(&scratch, &ctx->failure)))
      goto done;
    report_path = esp_join(&e, jb_temp_dir_path(scratch), "cpd.xml");
    if (!jh_cpd_scan_report(&e, pmd, input, report_path, language, minimum))
      goto done;
  }
  cpd_report_t report = {0};
  if (esp_ok(&e) && jh_cpd_read_report(&e, report_path, &report)) {
    if (destination != NULL) {
      jb_file_data_t raw = {0};
      bool changed = false;
      if (esp_read(&e, report_path, &raw) &&
          jh_cli_ok(ctx, jb_fs_mkdir(esp_parent(&e, destination), true)))
        (void)jh_cli_ok(
            ctx, jh_write_generated(
                     destination,
                     (jb_json_span_t){(const char *)raw.data, raw.length},
                     &changed, &ctx->failure));
      jb_file_release(&raw);
    }
    if (esp_ok(&e))
      report_result(ctx, &report, scanning);
  }
  jb_vector_destroy(&report.locations);
  jb_vector_destroy(&report.groups);
  jb_vector_destroy(&report.files);
done:
  if (scratch != NULL)
    (void)jh_cli_ok(ctx, jb_temp_dir_remove(&scratch));
  if (ctx->failure.status == HAL_ECONFIG && ctx->failure.exit_code == 1)
    ctx->failure.exit_code = 2;
  jh_list_destroy(&e.strings);
  return 0;
}
