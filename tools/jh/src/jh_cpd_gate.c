#include "jh_cpd_report.h"
#include "jh_process_support.h"
#include <inttypes.h>
#include <jb/filesystem.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#ifdef JH_WITH_INSTALLER
#include "jb_tool_recipes.h"
#endif

typedef struct {
  const char *name, *label, *language;
  jb_json_tree_view_t directories, extensions;
  jb_json_tree_view_t excluded_parts, excluded_prefixes, excluded_files;
  jb_json_tree_view_t production_excluded_prefixes;
  size_t minimum;
  bool production;
  jb_vector_t files;
  cpd_report_t report;
} cpd_scope_t;

typedef struct {
  size_t file, begin, end;
} token_range_t;

static bool prefix(const char *text, const char *start) {
  return strncmp(text, start, strlen(start)) == 0;
}

static bool part(const char *path, const char *name) {
  const size_t length = strlen(name);
  for (const char *candidate = path; candidate != NULL;) {
    if (prefix(candidate, name) &&
        (candidate[length] == '/' || candidate[length] == '\0'))
      return true;
    candidate = strchr(candidate, '/');
    if (candidate != NULL)
      ++candidate;
  }
  return false;
}

static const char *policy_text(jb_json_tree_view_t value) {
  jb_json_span_t text = {0};
  return jh_json_string(value, &text) && text.length != 0 &&
                 memchr(text.data, '\0', text.length) == NULL
             ? text.data
             : NULL;
}

static bool source_extension(const char *name, jb_json_tree_view_t extensions) {
  const char *extension = strrchr(name, '.');
  if (extension == NULL)
    return false;
  for (size_t i = 0; i < jh_json_count(extensions); ++i) {
    const char *wanted = policy_text(jh_json_item(extensions, i));
    const char *at = extension;
    while (*at != '\0' && *wanted != '\0' &&
           jh_ascii_to_upper(*at) == jh_ascii_to_upper(*wanted)) {
      ++at;
      ++wanted;
    }
    if (*at == '\0' && *wanted == '\0')
      return true;
  }
  return false;
}

typedef struct {
  jh_esp_t *env;
  cpd_scope_t *scope;
} cpd_collection_t;

static bool matching_path(const cpd_scope_t *scope, const char *display) {
  for (size_t i = 0; i < jh_json_count(scope->excluded_parts); ++i)
    if (part(display, policy_text(jh_json_item(scope->excluded_parts, i))))
      return false;
  for (size_t i = 0; i < jh_json_count(scope->excluded_prefixes); ++i)
    if (prefix(display, policy_text(jh_json_item(scope->excluded_prefixes, i))))
      return false;
  if (scope->production) {
    for (size_t i = 0; i < jh_json_count(scope->excluded_files); ++i)
      if (strcmp(display,
                 policy_text(jh_json_item(scope->excluded_files, i))) == 0)
        return false;
    for (size_t i = 0; i < jh_json_count(scope->production_excluded_prefixes);
         ++i)
      if (prefix(display, policy_text(jh_json_item(
                              scope->production_excluded_prefixes, i))))
        return false;
  }
  return true;
}

static hal_status_t collect_file(void *user, const char *path,
                                 jb_json_span_t relative, const char *name) {
  cpd_collection_t *collection = user;
  jh_esp_t *e = collection->env;
  cpd_scope_t *scope = collection->scope;
  if (!source_extension(name, scope->extensions) ||
      !matching_path(scope, esp_posix(e, ESP_TEXT(e, relative))))
    return e->failure->status;
  const char *resolved = esp_resolve(e, path, e->repo_root);
  const char *canonical = esp_relative(e, resolved, e->repo_root);
  if (canonical == NULL || !matching_path(scope, canonical))
    return e->failure->status;
  return esp_push_unique(e, &scope->files, jh_span(resolved))
             ? HAL_OK
             : e->failure->status;
}

static bool collect_scope(jh_esp_t *e, cpd_scope_t *scope) {
  if (!esp_list_init(e, &scope->files))
    return false;
  cpd_collection_t collection = {e, scope};
  for (size_t i = 0; i < jh_json_count(scope->directories) && esp_ok(e); ++i) {
    const char *name = policy_text(jh_json_item(scope->directories, i));
    const char *directory = esp_join(e, e->repo_root, name);
    if (!esp_is_dir(directory)) {
      (void)ESP_FAIL(e, jh_span("CPD source root is missing: "),
                     jh_span(directory));
      break;
    }
    (void)jh_walk_files(directory, jh_span(name), collect_file, &collection,
                        e->failure);
  }
  jh_list_sort(&scope->files);
  return esp_ok(e);
}

static hal_status_t find_scanner(void *user, const char *path,
                                 jb_json_span_t relative, const char *name) {
  (void)relative;
  cpd_collection_t *collection = user;
  const char *filename =
#ifdef _WIN32
      "pmd.bat";
#else
      "pmd";
#endif
  if (strcmp(name, filename) != 0)
    return HAL_OK;
  return jh_list_push(&collection->scope->files, jh_span(path));
}

static const char *pmd_path(jh_cli_t *ctx, jh_esp_t *e) {
  if (ctx->args.present[opt_tool])
    return jh_cli_path(ctx, ctx->args.values[opt_tool], ctx->base, true);
  cpd_scope_t found = {0};
  cpd_collection_t collection = {e, &found};
  const char *path = "";
  const char *directory = esp_join(e, e->repo_root, "third_party/pmd");
#ifdef JH_WITH_INSTALLER
  jb_vector_t environment = {0};
  if (esp_environment_capture(e, &environment)) {
    const char *dependencies =
        esp_environment_get(&environment, "JH_DEPENDENCY_ROOT");
    const char *root = dependencies != NULL && *dependencies != '\0'
                           ? esp_resolve(e, dependencies, e->options->base)
                           : e->repo_root;
    const char *tools = esp_environment_get(&environment, "JHBASE_TOOLS_ROOT");
    const char *location = tools != NULL && *tools != '\0'
                               ? esp_resolve(e, tools, e->options->base)
                               : esp_join(e, root, ".build/component-tools");
    const char *managed = esp_join(e, location, "pmd");
    if (esp_is_dir(managed)) {
      directory = managed;
      (void)jh_cli_require(
          ctx, jb_tool_archive_contents(directory, true, jh_cli_canceled), 3,
          "native PMD installation differs from its manifest");
    }
  }
  jh_list_destroy(&environment);
#endif
  if (esp_list_init(e, &found.files) &&
      jh_cli_ok(ctx, jh_walk_files(directory, jh_span(""), find_scanner,
                                   &collection, &ctx->failure))) {
    if (jb_vector_size(&found.files) == 1)
      path = ESP_TEXT(e, jh_string_span(jh_list_at(&found.files, 0)));
    else
      (void)ESP_FAIL(e, jh_span("expected one managed PMD executable below "),
                     jh_span(directory));
  }
  jh_list_destroy(&found.files);
  return path;
}

static bool write_sources(jh_esp_t *e, const char *path,
                          const jb_vector_t *files) {
  jb_string_t text = {0};
  if (jb_vector_size(files) == 0)
    return ESP_FAIL(e, jh_span("CPD source list would be empty: "),
                    jh_span(path));
  if (!esp_storage(e, jb_string_init(&text, jb_heap_allocator())))
    return false;
  for (size_t i = 0; i < jb_vector_size(files) && esp_ok(e); ++i) {
    const jb_json_span_t file = jh_string_span(jh_list_at(files, i));
    if (memchr(file.data, '\r', file.length) != NULL ||
        memchr(file.data, '\n', file.length) != NULL) {
      (void)ESP_FAIL(e, jh_span("newline in CPD source path"));
      break;
    }
    if (esp_storage(e, jb_string_append(&text, file.data, file.length)))
      (void)esp_storage(e, jh_append(&text, "\n"));
  }
  if (esp_ok(e))
    (void)esp_write_text(e, path, jh_string_span(&text));
  jb_string_destroy(&text);
  return esp_ok(e);
}

static bool scan_scope(jh_esp_t *e, cpd_scope_t *scope, const char *pmd,
                       const char *output) {
  const char *files = esp_join(
      e, output, ESP_TEXT(e, jh_span(scope->label), jh_span("_sources.txt")));
  const char *report = esp_join(
      e, output, ESP_TEXT(e, jh_span(scope->label), jh_span("_cpd.xml")));
  jb_temp_dir_t *scratch = NULL;
  if (write_sources(e, files, &scope->files) &&
      esp_storage(e, jh_process_scratch(&scratch, e->failure))) {
    const char *staging = esp_join(e, jb_temp_dir_path(scratch), "cpd.xml");
    if (jh_cpd_scan_report(e, pmd, files, staging, scope->language,
                           scope->minimum) &&
        jh_cpd_read_report(e, staging, &scope->report)) {
      jb_file_data_t raw = {0};
      if (esp_read(e, staging, &raw))
        (void)esp_write_text(
            e, report, (jb_json_span_t){(const char *)raw.data, raw.length});
      jb_file_release(&raw);
    }
  }
  if (scratch != NULL)
    (void)esp_storage(e, jb_temp_dir_remove(&scratch));
  return esp_ok(e);
}

static int range_order(const void *left, const void *right) {
  const token_range_t *a = left, *b = right;
  if (a->file != b->file)
    return a->file < b->file ? -1 : 1;
  if (a->begin != b->begin)
    return a->begin < b->begin ? -1 : 1;
  return 0;
}

static size_t coverage_scope(jb_json_tree_view_t coverage, const char *path) {
  const size_t count = jh_json_count(coverage);
  size_t fallback = count;
  for (size_t i = 0; i < count; ++i) {
    const jb_json_tree_view_t group = jh_json_item(coverage, i);
    const char *include = policy_text(jh_json_field(group, "prefix"));
    const char *exclude = policy_text(jh_json_field(group, "excludePrefix"));
    if (include == NULL)
      fallback = i;
    else if (prefix(path, include) &&
             (exclude == NULL || !prefix(path, exclude)))
      return i;
  }
  return fallback;
}

typedef struct {
  uint64_t all, duplicated;
} cpd_coverage_t;

static void print_coverage(jh_esp_t *e, const cpd_scope_t *scope,
                           jb_json_tree_view_t coverage) {
  jb_vector_t ranges = {0};
  const cpd_report_t *report = &scope->report;
  const size_t count = jh_json_count(coverage);
  cpd_coverage_t *totals = calloc(count + 1, sizeof(*totals));
  if (!esp_storage(e, totals == NULL ? HAL_ENOMEM : HAL_OK))
    return;
  if (!esp_storage(e, jb_vector_init(&ranges, sizeof(token_range_t),
                                     jb_heap_allocator()))) {
    free(totals);
    return;
  }
  for (size_t i = 0; i < jb_vector_size(&report->locations) && esp_ok(e); ++i) {
    const cpd_location_t *at = jb_vector_const_at(&report->locations, i);
    const token_range_t range = {at->file, at->begin, at->end};
    (void)esp_storage(e, jb_vector_append(&ranges, &range, 1));
  }
  if (jb_vector_size(&ranges) > 1)
    qsort(jb_vector_data(&ranges), jb_vector_size(&ranges),
          sizeof(token_range_t), range_order);
  for (size_t i = 0; i < jb_vector_size(&report->files); ++i) {
    const cpd_file_t *file = jb_vector_const_at(&report->files, i);
    totals[coverage_scope(coverage, file->path)].all += file->tokens;
  }
  const size_t size = jb_vector_size(&ranges);
  for (size_t i = 0; i < size;) {
    token_range_t union_range =
        *(const token_range_t *)jb_vector_const_at(&ranges, i++);
    while (i < size) {
      const token_range_t *next = jb_vector_const_at(&ranges, i);
      if (next->file != union_range.file ||
          (next->begin > union_range.end && next->begin - union_range.end > 1))
        break;
      if (next->end > union_range.end)
        union_range.end = next->end;
      ++i;
    }
    const cpd_file_t *file =
        jb_vector_const_at(&report->files, union_range.file);
    totals[coverage_scope(coverage, file->path)].duplicated +=
        (uint64_t)(union_range.end - union_range.begin) + 1;
  }
  printf("CPD %s duplicate-token coverage:\n", scope->name);
  for (size_t i = 0; i <= count; ++i) {
    const bool global = i == count;
    const cpd_coverage_t total = totals[i];
    if (!global) {
      totals[count].all += total.all;
      totals[count].duplicated += total.duplicated;
      if (total.all == 0)
        continue;
    }
    const double percent =
        total.all == 0 ? 0.0
                       : 100.0 * (double)total.duplicated / (double)total.all;
    const char *name =
        global ? "global"
               : policy_text(jh_json_field(jh_json_item(coverage, i), "name"));
    printf("  %-15s %7.3f%% (%" PRIu64 "/%" PRIu64 " tokens)\n", name, percent,
           total.duplicated, total.all);
  }
  jb_vector_destroy(&ranges);
  free(totals);
}

static void print_scope(jh_esp_t *e, const cpd_scope_t *scope,
                        jb_json_tree_view_t coverage) {
  const cpd_report_t *report = &scope->report;
  printf("CPD %s: %zu blocking duplicate group(s) at >= %zu tokens.\n",
         scope->name, jb_vector_size(&report->groups), scope->minimum);
  for (size_t i = 0; i < jb_vector_size(&report->groups); ++i) {
    const cpd_group_t *group = jb_vector_const_at(&report->groups, i);
    printf("  %4zu tokens: ", group->tokens);
    for (size_t k = 0; k < group->count; ++k) {
      const cpd_location_t *location =
          jb_vector_const_at(&report->locations, group->first + k);
      const cpd_file_t *file =
          jb_vector_const_at(&report->files, location->file);
      printf("%s%s:%zu", k == 0 ? "" : " <-> ", file->path, location->line);
    }
    putchar('\n');
  }
  print_coverage(e, scope, coverage);
}

static bool policy_list(jb_json_tree_view_t list) {
  if (jh_json_type(list) != JB_JSON_ARRAY)
    return false;
  for (size_t i = 0; i < jh_json_count(list); ++i)
    if (policy_text(jh_json_item(list, i)) == NULL)
      return false;
  return true;
}

static bool load_policy(jb_json_tree_view_t policy, cpd_scope_t *scopes,
                        size_t count, size_t override) {
  const jb_json_tree_view_t roots = jh_json_field(policy, "roots");
  const jb_json_tree_view_t extensions = jh_json_field(policy, "extensions");
  const jb_json_tree_view_t minimum = jh_json_field(policy, "minimumTokens");
  const jb_json_tree_view_t parts = jh_json_field(policy, "excludedPathParts");
  const jb_json_tree_view_t prefixes =
      jh_json_field(policy, "excludedPrefixes");
  const jb_json_tree_view_t excluded =
      jh_json_field(policy, "productionExcludedFiles");
  const jb_json_tree_view_t production =
      jh_json_field(policy, "productionExcludedPrefixes");
  if (!policy_list(parts) || !policy_list(prefixes) || !policy_list(excluded) ||
      !policy_list(production))
    return false;
  for (size_t i = 0; i < count; ++i) {
    cpd_scope_t *scope = &scopes[i];
    scope->directories = jh_json_field(roots, scope->label);
    scope->extensions = jh_json_field(extensions, scope->language);
    scope->excluded_parts = parts;
    scope->excluded_prefixes = prefixes;
    scope->excluded_files = excluded;
    scope->production_excluded_prefixes = production;
    int64_t threshold = 0;
    if (!policy_list(scope->directories) ||
        !jh_json_count(scope->directories) || !policy_list(scope->extensions) ||
        !jh_json_count(scope->extensions) ||
        !jh_json_int64(jh_json_field(minimum, scope->language), &threshold) ||
        threshold < 1 || threshold > INT_MAX)
      return false;
    scope->minimum = override != 0 && strcmp(scope->language, "cpp") == 0
                         ? override
                         : (size_t)threshold;
    for (size_t j = 0; j < jh_json_count(scope->directories); ++j) {
      const char *dir = policy_text(jh_json_item(scope->directories, j));
      if (*dir == '/' || strpbrk(dir, "\\:\r\n") != NULL || part(dir, ".") ||
          part(dir, ".."))
        return false;
    }
  }
  const jb_json_tree_view_t coverage = jh_json_field(policy, "coverage");
  size_t fallbacks = 0;
  if (jh_json_type(coverage) != JB_JSON_ARRAY)
    return false;
  for (size_t i = 0; i < jh_json_count(coverage); ++i) {
    const jb_json_tree_view_t group = jh_json_item(coverage, i);
    const char *name = policy_text(jh_json_field(group, "name"));
    const jb_json_tree_view_t include = jh_json_field(group, "prefix");
    const jb_json_tree_view_t exclude = jh_json_field(group, "excludePrefix");
    if (name == NULL ||
        (include.tree != NULL && policy_text(include) == NULL) ||
        (exclude.tree != NULL && policy_text(exclude) == NULL))
      return false;
    for (size_t j = 0; j < i; ++j)
      if (strcmp(name, policy_text(jh_json_field(jh_json_item(coverage, j),
                                                 "name"))) == 0)
        return false;
    fallbacks += include.tree == NULL ? 1u : 0u;
  }
  return fallbacks == 1;
}

int jh_cli_cpd_gate(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_root, "cpd gate requires --root") ||
      !jh_cli_require(ctx, ctx->json ? HAL_EINVAL : HAL_OK, 2,
                      "cpd gate reports text; use cpd scan for JSON") ||
      !jh_cli_install_cancellation(ctx))
    return 0;
  const size_t minimum =
      jh_cli_count(ctx, opt_minimum_tokens, 0, INT_MAX,
                   "CPD threshold must be a positive integer");
  if (!jh_cli_require(ctx,
                      !ctx->args.present[opt_minimum_tokens] || minimum != 0
                          ? HAL_OK
                          : HAL_EINVAL,
                      2, "CPD threshold must be a positive integer"))
    return 0;
  const char *root =
      jh_cli_path(ctx, ctx->args.values[opt_root], ctx->base, true);
  const char *output =
      ctx->args.present[opt_output]
          ? jh_cli_path(ctx, ctx->args.values[opt_output], ctx->base, false)
          : jh_cli_path(ctx, ".build/gate/cpd", root, false);
  const jh_esp_options_t options = {.base = ctx->base,
                                    .canceled = jh_cli_canceled};
  jh_esp_t e = {.options = &options,
                .repo_root = root,
                .failure = &ctx->failure,
                .log = stderr};
  cpd_scope_t scopes[] = {
      {.name = "production",
       .label = "production",
       .language = "cpp",
       .production = true},
      {.name = "tests/examples", .label = "tests_examples", .language = "cpp"},
      {.name = "scripts/python",
       .label = "scripts_python",
       .language = "python"}};
  jb_json_tree_view_t policy = {0};
  jb_json_tree_t *policy_tree = NULL;
  if (esp_list_init(&e, &e.strings))
    policy_tree = esp_load_json(
        &e, esp_join(&e, root, "config/tooling/cpd.json"), true, &policy);
  if (policy_tree != NULL &&
      !load_policy(policy, scopes, COUNTOF(scopes), minimum))
    (void)ESP_FAIL(&e, jh_span("invalid CPD policy: config/tooling/cpd.json"));
  const jb_json_tree_view_t coverage = jh_json_field(policy, "coverage");
  if (esp_ok(&e) && esp_storage(&e, jb_fs_mkdir(output, true))) {
    const char *pmd = pmd_path(ctx, &e);
    for (size_t i = 0; i < COUNTOF(scopes) && esp_ok(&e); ++i)
      (void)collect_scope(&e, &scopes[i]);
    if (esp_ok(&e)) {
      printf("CPD scope: %zu production and %zu test/example implementation "
             "files, plus %zu Python script files.\n",
             jb_vector_size(&scopes[0].files), jb_vector_size(&scopes[1].files),
             jb_vector_size(&scopes[2].files));
      fflush(stdout);
    }
    for (size_t i = 0; i < COUNTOF(scopes) && esp_ok(&e); ++i)
      (void)scan_scope(&e, &scopes[i], pmd, output);
  }
  size_t duplicates = 0;
  for (size_t i = 0; i < COUNTOF(scopes); ++i) {
    cpd_scope_t *scope = &scopes[i];
    if (esp_ok(&e))
      print_scope(&e, scope, coverage);
    duplicates += jb_vector_size(&scope->report.groups);
    jh_list_destroy(&scope->files);
    jb_vector_destroy(&scope->report.files);
    jb_vector_destroy(&scope->report.groups);
    jb_vector_destroy(&scope->report.locations);
  }
  if (esp_ok(&e) && duplicates != 0) {
    fflush(stdout);
    (void)jh_cli_error(
        ctx, HAL_ECONFIG, 1,
        JH_PARTS(jh_span("CPD gate failed with "),
                 jh_span(jh_cli_size(ctx, duplicates)),
                 jh_span(" duplicate group(s); inspect XML reports in "),
                 jh_span(output)));
  } else if (esp_ok(&e)) {
    printf("CPD gate passed with zero duplicate groups at the configured C/C++ "
           "and Python thresholds; XML reports: %s\n",
           output);
  } else if (ctx->failure.status == HAL_ECONFIG &&
             ctx->failure.exit_code == 1) {
    ctx->failure.exit_code = 2;
  }
  jb_json_tree_destroy(policy_tree);
  jh_list_destroy(&e.strings);
  return 0;
}
