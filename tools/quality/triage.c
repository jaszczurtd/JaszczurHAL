/* Translate the repository's SBOM and dated vulnerability decisions into
 * the scanner inputs. Only publish a complete, validated document. */
#include <jb/array.h>
#include <jb/file.h>
#include <jb/json_tree.h>
#include <jb/json_writer.h>
#include <jb/string.h>
#include <jb/unicode.h>
#include <jb/utf8.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <tomlc17.h>

typedef jb_json_tree_view_t view_t;
typedef jb_json_span_t span_t;
typedef jb_json_writer_t writer_t;
enum { max_bytes = 16 * 1024 * 1024 };

static span_t span(const char *text) { return (span_t){text, strlen(text)}; }

static view_t field(view_t object, const char *name) {
  view_t item = {0};
  (void)jb_json_tree_find(object, span(name), &item);
  return item;
}

static span_t text(view_t object, const char *name) {
  span_t result = {0};
  view_t item = field(object, name);
  jb_json_type_t type;
  if (jb_json_tree_type(item, &type) == HAL_OK && type == JB_JSON_STRING)
    (void)jb_json_tree_text(item, &result);
  return result;
}

static bool equals(span_t a, const char *b) {
  return a.length == strlen(b) && a.data && !memcmp(a.data, b, a.length);
}

static bool optional_container(view_t object, const char *name,
                               jb_json_type_t expected, view_t *item) {
  const hal_status_t result = jb_json_tree_find(object, span(name), item);
  jb_json_type_t type;
  return result == HAL_ENOENT ||
         (result == HAL_OK && jb_json_tree_type(*item, &type) == HAL_OK &&
          type == expected);
}

static bool component_list(view_t root, view_t *components) {
  if (!optional_container(root, "components", JB_JSON_ARRAY, components))
    return false;
  view_t item, property;
  for (size_t i = 0; jb_json_tree_at(*components, i, &item) == HAL_OK; ++i) {
    view_t properties = {0};
    if (!optional_container(item, "properties", JB_JSON_ARRAY, &properties))
      return false;
    for (size_t j = 0; jb_json_tree_at(properties, j, &property) == HAL_OK;
         ++j) {
      jb_json_type_t type;
      if (jb_json_tree_type(property, &type) != HAL_OK ||
          type != JB_JSON_OBJECT)
        return false;
    }
  }
  return true;
}

static bool key(writer_t *w, const char *name) {
  return jb_json_writer_key(w, span(name)) == HAL_OK;
}

static bool pair(writer_t *w, const char *name, const char *value) {
  return key(w, name) && jb_json_writer_string(w, span(value)) == HAL_OK;
}

static bool sha1(const char *s, size_t n) {
  if (n != 40)
    return false;
  for (size_t i = 0; i < n; ++i)
    if (!s[i] || !strchr("0123456789abcdef", s[i]))
      return false;
  return true;
}

static bool release(writer_t *w, span_t purl) {
  static const char prefix[] = "pkg:github/";
  const size_t start = sizeof prefix - 1;
  if (purl.length < start + 3 + 41 || memcmp(purl.data, prefix, start) ||
      memchr(purl.data, 0, purl.length))
    return false;
  const char *repo = purl.data + start;
  size_t n = purl.length - start - 41;
  const char *slash = memchr(repo, '/', n);
  if (!slash || slash == repo || slash == repo + n - 1 ||
      memchr(slash + 1, '/', (size_t)(repo + n - slash - 1)) ||
      memchr(repo, '@', n) || repo[n] != '@' || !sha1(repo + n + 1, 40))
    return false;
  static const char base[] = "https://github.com/";
  char *url = malloc(sizeof base + n);
  if (!url)
    return false;
  memcpy(url, base, sizeof base - 1);
  memcpy(url + sizeof base - 1, repo, n);
  url[sizeof base - 1 + n] = 0;
  bool ok = jb_json_writer_object_begin(w) == HAL_OK && key(w, "package") &&
            jb_json_writer_object_begin(w) == HAL_OK && pair(w, "name", url) &&
            key(w, "commit") &&
            jb_json_writer_string(w, (span_t){repo + n + 1, 40}) == HAL_OK &&
            jb_json_writer_object_end(w) == HAL_OK &&
            jb_json_writer_object_end(w) == HAL_OK;
  free(url);
  return ok;
}

static bool releases(writer_t *w, view_t components, const char *path,
                     size_t *count) {
  if (!(jb_json_writer_object_begin(w) == HAL_OK && key(w, "results") &&
        jb_json_writer_array_begin(w) == HAL_OK &&
        jb_json_writer_object_begin(w) == HAL_OK && key(w, "source") &&
        jb_json_writer_object_begin(w) == HAL_OK && pair(w, "path", path) &&
        pair(w, "type", "lockfile") && jb_json_writer_object_end(w) == HAL_OK &&
        key(w, "packages") && jb_json_writer_array_begin(w) == HAL_OK))
    return false;
  view_t component, ancestor;
  for (size_t i = 0; jb_json_tree_at(components, i, &component) == HAL_OK;
       ++i) {
    view_t pedigree = {0}, ancestors = {0};
    if (!optional_container(component, "pedigree", JB_JSON_OBJECT, &pedigree) ||
        (pedigree.tree &&
         !optional_container(pedigree, "ancestors", JB_JSON_ARRAY, &ancestors)))
      return false;
    for (size_t j = 0; jb_json_tree_at(ancestors, j, &ancestor) == HAL_OK;
         ++j) {
      if (!release(w, text(ancestor, "purl"))) {
        span_t name = text(component, "name");
        fprintf(stderr, "[ERROR] %.*s: release without a GitHub commit purl\n",
                (int)name.length, name.data ? name.data : "");
        return false;
      }
      ++*count;
    }
  }
  return jb_json_writer_array_end(w) == HAL_OK &&
         jb_json_writer_object_end(w) == HAL_OK &&
         jb_json_writer_array_end(w) == HAL_OK &&
         jb_json_writer_object_end(w) == HAL_OK;
}

typedef struct {
  toml_datum_t ids;
  const char *component, *commit, *product, *status, *reason, *justification;
  char until[11];
} decision_t;

static const char *string_value(toml_datum_t d) {
  return d.type == TOML_STRING && (size_t)d.u.str.len == strlen(d.u.s) ? d.u.s
                                                                       : "";
}

static bool one_of(const char *s, const char *const *list, size_t count) {
  for (size_t i = 0; i < count; ++i)
    if (!strcmp(list[i], s))
      return true;
  return false;
}

static bool valid_date(const char *s) {
  if (strlen(s) != 10 || strspn(s, "0123456789") != 4 || s[4] != '-' ||
      strspn(s + 5, "0123456789") != 2 || s[7] != '-' ||
      strspn(s + 8, "0123456789") != 2)
    return false;
  int year = atoi(s), month = atoi(s + 5), day = atoi(s + 8);
  const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  int leap =
      month == 2 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
  return year > 0 && month > 0 && month <= 12 && day > 0 &&
         day <= days[month - 1] + leap;
}

static bool product_name(const char *p) {
  const char allowed[] =
      "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._~-";
  size_t n = strspn(p, allowed);
  return n && p[n] == '/' && p[n + 1] &&
         p[n + 1 + strspn(p + n + 1, allowed)] == 0;
}

static bool valid_cve(const char *s) {
  return !strncmp(s, "CVE-", 4) && strspn(s + 4, "0123456789") == 4 &&
         s[8] == '-' && strlen(s + 9) >= 4 &&
         strspn(s + 9, "0123456789") == strlen(s + 9);
}

static const char *validate(toml_datum_t table, decision_t *decision) {
  static const char *const fields[] = {
      "ids",    "component",     "commit",      "product",
      "status", "justification", "reviewUntil", "reason"};
  static const char *const reasons[] = {
      "component_not_present", "vulnerable_code_not_present",
      "vulnerable_code_not_in_execute_path",
      "vulnerable_code_cannot_be_controlled_by_adversary",
      "inline_mitigations_already_exist"};
  if (table.type != TOML_TABLE)
    return "expected a Triage table";
  for (int i = 0; i < table.u.tab.size; ++i) {
    const char *name = table.u.tab.key[i];
    if (strlen(name) != (size_t)table.u.tab.len[i] ||
        !one_of(name, fields, COUNTOF(fields)))
      return "unknown field";
  }
  decision->ids = toml_get(table, "ids");
  decision->commit = string_value(toml_get(table, "commit"));
  decision->component = string_value(toml_get(table, "component"));
  decision->product = string_value(toml_get(table, "product"));
  decision->status = string_value(toml_get(table, "status"));
  decision->reason = string_value(toml_get(table, "reason"));
  toml_datum_t why = toml_get(table, "justification"),
               until = toml_get(table, "reviewUntil");
  if (!*decision->component)
    return "missing component";
  if (!sha1(decision->commit, strlen(decision->commit)))
    return "commit must be a full lowercase SHA-1";
  if (!product_name(decision->product))
    return "product must be vendor/product";
  const char *reason = decision->reason;
  uint32_t first = 0;
  size_t width = 0;
  jb_unicode_properties_t properties;
  if (strlen(reason) < 13 || strspn(reason, "0123456789") != 4 ||
      reason[4] != '-' || strspn(reason + 5, "0123456789") != 2 ||
      reason[7] != '-' || strspn(reason + 8, "0123456789") != 2 ||
      reason[10] != ':' || reason[11] != ' ' ||
      jb_utf8_decode(reason + 12, strlen(reason + 12), &first, &width) !=
          HAL_OK ||
      jb_unicode_properties(first, &properties) != HAL_OK ||
      properties.whitespace)
    return "reason must start with its log date";
  if (!strcmp(decision->status, "fixed")) {
    if (why.type != TOML_UNKNOWN)
      return "fixed takes no justification";
  } else if (!strcmp(decision->status, "not_affected")) {
    decision->justification = string_value(why);
    if (!one_of(decision->justification, reasons, COUNTOF(reasons)))
      return "not_affected needs an OpenVEX justification";
  } else
    return "status must be not_affected or fixed";
  if (until.type != TOML_UNKNOWN) {
    if (until.type != TOML_DATE ||
        snprintf(decision->until, sizeof decision->until, "%04d-%02d-%02d",
                 until.u.ts.year, until.u.ts.month, until.u.ts.day) != 10 ||
        !valid_date(decision->until))
      return "reviewUntil must be a date";
  }
  if (decision->ids.type != TOML_ARRAY || !decision->ids.u.arr.size)
    return "ids must be a nonempty list of CVE IDs";
  for (int i = 0; i < decision->ids.u.arr.size; ++i)
    if (!valid_cve(string_value(decision->ids.u.arr.elem[i])))
      return "ids must be a nonempty list of CVE IDs";
  return NULL;
}

static hal_status_t package(view_t components, const char *name, span_t *commit,
                            span_t *version) {
  view_t item, property;
  for (size_t i = 0; jb_json_tree_at(components, i, &item) == HAL_OK; ++i) {
    if (!equals(text(item, "name"), name))
      continue;
    if (commit->length)
      return HAL_ECONFIG;
    span_t purl = text(item, "purl");
    for (size_t j = purl.length; j > 0; --j)
      if (purl.data[j - 1] == '@') {
        *version = (span_t){purl.data + j, purl.length - j};
        break;
      }
    view_t properties = field(item, "properties");
    for (size_t j = 0; jb_json_tree_at(properties, j, &property) == HAL_OK;
         ++j) {
      if (equals(text(property, "name"), "jaszczurhal:commit")) {
        if (commit->length)
          return HAL_ECONFIG;
        *commit = text(property, "value");
      }
    }
    if (!version->length || memchr(version->data, 0, version->length) ||
        !commit->length)
      return HAL_ENOENT;
  }
  return commit->length ? HAL_OK : HAL_ENOENT;
}

static bool statement(writer_t *w, const decision_t *d, const char *id,
                      const char *product, const char *timestamp) {
  return jb_json_writer_object_begin(w) == HAL_OK && key(w, "vulnerability") &&
         jb_json_writer_object_begin(w) == HAL_OK && pair(w, "name", id) &&
         jb_json_writer_object_end(w) == HAL_OK && key(w, "products") &&
         jb_json_writer_array_begin(w) == HAL_OK &&
         jb_json_writer_object_begin(w) == HAL_OK && pair(w, "@id", product) &&
         jb_json_writer_object_end(w) == HAL_OK &&
         jb_json_writer_array_end(w) == HAL_OK &&
         pair(w, "status", d->status) && pair(w, "status_notes", d->reason) &&
         pair(w, "timestamp", timestamp) &&
         (!d->justification || pair(w, "justification", d->justification)) &&
         jb_json_writer_object_end(w) == HAL_OK;
}

static bool apply_decision(writer_t *w, view_t components, const decision_t *d,
                           const char *timestamp, size_t *count) {
  span_t commit = {0}, version = {0};
  hal_status_t found = package(components, d->component, &commit, &version);
  if (found == HAL_ECONFIG) {
    fprintf(stderr, "[ERROR] %s: ambiguous SBOM component or commit\n",
            d->component);
    return false;
  }
  if (found != HAL_OK) {
    fprintf(stderr, "[ERROR] %s: no such SBOM component with a commit\n",
            d->component);
    return false;
  }
  if (!equals(commit, d->commit) ||
      (*d->until && strncmp(d->until, timestamp, 10) <= 0)) {
    fputs("[WARN] cve-bin-tool triage: ", stderr);
    for (int i = 0; i < d->ids.u.arr.size; ++i)
      fprintf(stderr, "%s%s", i ? ", " : "", d->ids.u.arr.elem[i].u.s);
    if (!equals(commit, d->commit))
      fprintf(stderr,
              ": decided for %s %.12s, pinned %.*s; not applied, review it\n",
              d->component, d->commit,
              (int)(commit.length > 12 ? 12 : commit.length), commit.data);
    else
      fprintf(stderr, ": review was due on %s; not applied\n", d->until);
    return true;
  }
  size_t capacity =
      sizeof "pkg:generic/@" + strlen(d->product) + version.length;
  char *product = malloc(capacity);
  if (!product)
    return false;
  int n = snprintf(product, capacity, "pkg:generic/%s@%.*s", d->product,
                   (int)version.length, version.data);
  bool ok = n > 0 && (size_t)n < capacity;
  for (int i = 0; ok && i < d->ids.u.arr.size; ++i) {
    ok = statement(w, d, d->ids.u.arr.elem[i].u.s, product, timestamp);
    ++*count;
  }
  free(product);
  return ok;
}

typedef struct {
  const char *product, *id;
} finding_t;

static int compare_finding(const void *a, const void *b) {
  const finding_t *left = a, *right = b;
  int cmp = strcmp(left->product, right->product);
  return cmp ? cmp : strcmp(left->id, right->id);
}

static bool unique_findings(const decision_t *entries, size_t n) {
  size_t total = 0;
  for (size_t i = 0; i < n; ++i)
    total += (size_t)entries[i].ids.u.arr.size;
  if (total < 2)
    return true;
  finding_t *list = calloc(total, sizeof *list);
  if (!list)
    return false;
  size_t next = 0;
  for (size_t i = 0; i < n; ++i)
    for (int j = 0; j < entries[i].ids.u.arr.size; ++j)
      list[next++] =
          (finding_t){entries[i].product, entries[i].ids.u.arr.elem[j].u.s};
  qsort(list, total, sizeof *list, compare_finding);
  bool ok = true;
  for (size_t i = 1; i < total; ++i)
    if (!compare_finding(&list[i - 1], &list[i])) {
      fprintf(stderr, "[ERROR] %s for %s is listed twice\n", list[i].id,
              list[i].product);
      ok = false;
      break;
    }
  free(list);
  return ok;
}

static bool vex(writer_t *w, view_t components, toml_datum_t entries,
                const char *today, size_t *count) {
  if (entries.type != TOML_UNKNOWN && entries.type != TOML_ARRAY)
    return false;
  size_t n = entries.type == TOML_ARRAY ? (size_t)entries.u.arr.size : 0;
  decision_t *items = calloc(n ? n : 1, sizeof *items);
  if (!items)
    return false;
  for (size_t i = 0; i < n; ++i) {
    const char *error = validate(entries.u.arr.elem[i], &items[i]);
    if (error) {
      fprintf(stderr, "[ERROR] cve-bin-tool triage: entry %zu: %s\n", i + 1,
              error);
      free(items);
      return false;
    }
  }
  char stamp[21];
  bool ok =
      unique_findings(items, n) &&
      snprintf(stamp, sizeof stamp, "%sT00:00:00Z", today) == 20 &&
      jb_json_writer_object_begin(w) == HAL_OK &&
      pair(w, "@context", "https://openvex.dev/ns/v0.2.0") &&
      pair(w, "@id",
           "https://github.com/jaszczurtd/JaszczurHAL/security/"
           "cve-bin-tool-triage") &&
      pair(w, "author", "JaszczurHAL security/cve-bin-tool-triage.toml") &&
      pair(w, "role", "Document creator") && pair(w, "timestamp", stamp) &&
      key(w, "version") && jb_json_writer_u64(w, 1) == HAL_OK &&
      key(w, "statements") && jb_json_writer_array_begin(w) == HAL_OK;
  for (size_t i = 0; ok && i < n; ++i)
    ok = apply_decision(w, components, &items[i], stamp, count);
  free(items);
  return ok && jb_json_writer_array_end(w) == HAL_OK &&
         jb_json_writer_object_end(w) == HAL_OK;
}

static bool triage(writer_t *w, view_t components, const char *path,
                   const char *today, size_t *count) {
  jb_file_data_t file = {0};
  if (jb_file_read(path, max_bytes, &file) != HAL_OK)
    return false;
  toml_result_t parsed =
      toml_parse(file.length ? (const char *)file.data : "", (int)file.length);
  if (!parsed.ok)
    fprintf(stderr, "[ERROR] %s: %s\n", path, parsed.errmsg);
  bool ok = parsed.ok &&
            vex(w, components, toml_get(parsed.toptab, "Triage"), today, count);
  toml_free(parsed);
  jb_file_release(&file);
  return ok;
}

static hal_status_t sink(void *document, const char *data, size_t length) {
  return jb_string_append(document, data, length);
}

static bool convert(const char *sbom, const char *decisions, const char *output,
                    const char *today, size_t *count) {
  const jb_json_limits_t parser = {
      max_bytes, 1000000, 64, max_bytes, 1024, 100000, 128 * 1024 * 1024};
  const jb_json_tree_limits_t limits = {1000000, 64, max_bytes,
                                        128 * 1024 * 1024};
  const jb_json_writer_limits_t bounds = {max_bytes, 16, 128, 4096,
                                          128 * 1024 * 1024};
  jb_file_data_t file = {0};
  jb_json_tree_t *tree = NULL;
  view_t root = {0}, components = {0};
  jb_string_t document = {0};
  writer_t writer = {0};
  size_t size = 0, written = 0;
  bool changed = false;
  bool ok = jb_file_read(sbom, max_bytes, &file) == HAL_OK &&
            jb_json_tree_parse((span_t){(const char *)file.data, file.length},
                               &parser, &limits, 0, &tree, NULL) == HAL_OK &&
            jb_json_tree_root(tree, &root) == HAL_OK &&
            jb_json_writer_workspace_size(&bounds, &size) == HAL_OK;
  jb_json_workspace_t work = {ok ? malloc(size) : NULL, size};
  ok = ok && work.data && component_list(root, &components) &&
       jb_string_init(&document, jb_heap_allocator()) == HAL_OK &&
       jb_json_writer_init(&writer, &bounds, work, sink, &document) == HAL_OK &&
       (decisions ? triage(&writer, components, decisions, today, count)
                  : releases(&writer, components, sbom, count)) &&
       jb_json_writer_finish(&writer, &written) == HAL_OK &&
       jb_string_append(&document, "\n", 1) == HAL_OK &&
       jb_file_write_atomic(output, jb_string_data(&document),
                            jb_string_size(&document), false,
                            &changed) == HAL_OK;
  jb_string_destroy(&document);
  free(work.data);
  jb_json_tree_destroy(tree);
  jb_file_release(&file);
  return ok;
}

static bool utc_today(char date[11]) {
  time_t now = time(NULL);
  struct tm utc;
#ifdef _WIN32
  if (gmtime_s(&utc, &now))
    return false;
#else
  struct tm *value = gmtime(&now);
  if (!value)
    return false;
  utc = *value;
#endif
  return strftime(date, 11, "%Y-%m-%d", &utc) == 10;
}

int main(int argc, char **argv) {
  const char *sbom = NULL, *decisions = NULL, *output = NULL, *today = NULL;
  bool ancestors = false;
  for (int i = 1; i < argc; ++i) {
    if (!strcmp(argv[i], "--releases") && !ancestors) {
      ancestors = true;
      continue;
    }
    const char **slot = !strcmp(argv[i], "--triage")   ? &decisions
                        : !strcmp(argv[i], "--sbom")   ? &sbom
                        : !strcmp(argv[i], "--output") ? &output
                        : !strcmp(argv[i], "--today")  ? &today
                                                       : NULL;
    if (!slot || *slot || ++i == argc)
      goto usage;
    *slot = argv[i];
  }
  char now[11];
  if (!sbom || !output || (!!decisions == ancestors) ||
      (today && (ancestors || !valid_date(today))))
    goto usage;
  if (!today && decisions) {
    if (!utc_today(now))
      return 1;
    today = now;
  }
  size_t count = 0;
  if (!convert(sbom, decisions, output, today, &count)) {
    fprintf(stderr, "[ERROR] Cannot generate scanner input %s from %s\n",
            output, sbom);
    return 1;
  }
  if (ancestors)
    printf("%zu\n", count);
  else
    printf("[INFO] cve-bin-tool triage: %zu recorded decisions\n", count);
  return 0;
usage:
  fputs("Usage: jh_triage (--releases | --triage <path> [--today YYYY-MM-DD]) "
        "--sbom <path> --output <path>\n",
        stderr);
  return 2;
}
