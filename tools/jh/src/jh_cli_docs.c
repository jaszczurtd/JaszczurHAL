/* Repository documentation checks. Walk only maintained documentation roots.
 * Git filters the link scan, while layout and translation checks deliberately
 * include local drafts in those directories. */
#include "jh_build_support.h"
#include "jh_cli_internal.h"
#include "jh_python_repr.h"
#include <jb/filesystem.h>
#include <jb/unicode.h>
#include <jb/utf8.h>
#include <string.h>
#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

typedef struct {
  jh_cli_t *ctx;
  const char *root;
  bool parity, hardware;
  size_t failures, files;
  pcre2_match_data *data;
  struct {
    const char *pattern;
    pcre2_code *code;
  } expressions[48];
  size_t count;
} docs_t;

#define TEXT(d, ...) jh_cli_text((d)->ctx, JH_PARTS(__VA_ARGS__))
#define S jh_span

static bool healthy(docs_t *d) { return d->ctx->failure.status == HAL_OK; }

static bool search(docs_t *d, const char *pattern, jb_json_span_t s,
                   size_t *pos, jb_json_span_t *full, jb_json_span_t *group) {
  if (!healthy(d))
    return false;
  size_t i = 0;
  while (i < d->count && strcmp(pattern, d->expressions[i].pattern))
    ++i;
  if (i == d->count) {
    int error = 0;
    PCRE2_SIZE offset = 0;
    pcre2_code *code =
        i < COUNTOF(d->expressions)
            ? pcre2_compile((PCRE2_SPTR)pattern, PCRE2_ZERO_TERMINATED,
                            PCRE2_UTF | PCRE2_UCP, &error, &offset, NULL)
            : NULL;
    if (!jh_cli_require(d->ctx, code ? HAL_OK : HAL_ECONFIG, 3,
                        "cannot compile documentation rule"))
      return false;
    d->expressions[i].code = code;
    d->expressions[i].pattern = pattern;
    d->count++;
  }
  int n = pcre2_match(d->expressions[i].code, (PCRE2_SPTR)s.data, s.length,
                      pos ? *pos : 0, 0, d->data, NULL);
  if (n == PCRE2_ERROR_NOMATCH)
    return false;
  if (!jh_cli_require(d->ctx, n > 0 ? HAL_OK : HAL_EPROTO, 3,
                      "cannot scan documentation text"))
    return false;
  const PCRE2_SIZE *v = pcre2_get_ovector_pointer(d->data);
  if (pos)
    *pos = v[1];
  if (full)
    *full = (jb_json_span_t){s.data + v[0], v[1] - v[0]};
  if (group)
    *group = n > 1 ? (jb_json_span_t){s.data + v[2], v[3] - v[2]} : S("");
  return true;
}

static bool matches(docs_t *d, const char *pattern, const char *s) {
  return search(d, pattern, S(s), NULL, NULL, NULL);
}

/* Substitute a literal or the first capture. Every rule consumes input. */
static const char *replace(docs_t *d, const char *text, const char *pattern,
                           const char *literal) {
  jb_string_t out = {0};
  size_t pos = 0, from = 0;
  jb_json_span_t input = S(text), full = {0}, group = {0};
  hal_status_t status = jb_string_init(&out, jb_heap_allocator());
  while (status == HAL_OK && search(d, pattern, input, &pos, &full, &group)) {
    jh_put_span(
        &out, &status,
        (jb_json_span_t){text + from, (size_t)(full.data - text) - from});
    jh_put_span(&out, &status, literal ? S(literal) : group);
    from = pos;
  }
  jh_put_span(&out, &status, S(text + from));
  const char *result =
      jh_cli_ok(d->ctx, status) ? TEXT(d, jh_string_span(&out)) : "";
  jb_string_destroy(&out);
  return result;
}

static const char *path_at(docs_t *d, const char *relative) {
  return jh_cli_path(d->ctx, relative, d->root, false);
}
static bool kind(const char *path, jb_fs_kind_t wanted) {
  jb_fs_info_t info = {0};
  return jb_fs_status(path, true, &info) == HAL_OK && info.kind == wanted;
}

static void problem(docs_t *d, const char *file, const char *issue,
                    const char *detail) {
  ++d->failures;
  fprintf(stderr, "%s: %s%s\n", file, issue, detail);
}

static const char *read_text(docs_t *d, const char *path) {
  jb_file_data_t file = {0};
  size_t bad = 0;
  const char *text = "";
  if (healthy(d) &&
      jh_cli_require(d->ctx, jb_file_read(path, 64u * 1024u * 1024u, &file), 3,
                     "cannot read documentation")) {
    const char *raw = file.length ? (const char *)file.data : "";
    if (memchr(raw, '\0', file.length))
      problem(d, path, "NUL in documentation", "");
    else if (jh_cli_require(d->ctx, jb_utf8_validate(raw, file.length, &bad), 3,
                            "invalid documentation encoding"))
      text = TEXT(d, ((jb_json_span_t){raw, file.length}));
  }
  jb_file_release(&file);
  return text;
}

static const char *lower(docs_t *d, const char *text) {
  jb_string_t out = {0};
  hal_status_t status = jb_string_init(&out, jb_heap_allocator());
  for (size_t i = 0, n = strlen(text); status == HAL_OK && i < n;) {
    size_t bytes = 0, count = 0;
    uint32_t scalar = 0, folded[JB_UNICODE_CASE_MAX];
    status = jb_utf8_decode(text + i, n - i, &scalar, &bytes);
    if (status == HAL_OK)
      status = jb_unicode_lower(scalar, folded, &count);
    i += bytes;
    for (size_t k = 0; k < count && status == HAL_OK; k++) {
      char encoded[4];
      status = jb_utf8_encode(folded[k], encoded, sizeof encoded, &bytes);
      if (status == HAL_OK)
        status = jb_string_append(&out, encoded, bytes);
    }
  }
  const char *result =
      jh_cli_ok(d->ctx, status) ? TEXT(d, jh_string_span(&out)) : "";
  jb_string_destroy(&out);
  return result;
}

static const char *slug(docs_t *d, jb_json_span_t heading) {
  const char *s = replace(d, TEXT(d, heading), "<[^>]+>", "");
  s = replace(d, s, "!\\[[^]]*\\]\\([^)]*\\)", "");
  s = replace(d, s, "\\[([^]]+)\\]\\([^)]*\\)", NULL);
  s = lower(d, replace(d, s, "[\x60*_~]", ""));
  s = replace(d, s, "[^\\p{L}\\p{N}\\s-]+", "");
  return replace(d, replace(d, s, "[\\s-]+", "-"), "^-|-$", "");
}

static bool anchor_found(docs_t *d, const char *path, const char *name) {
  const char *text = read_text(d, path);
  bool fence = false, found = false;
  jb_vector_t seen = {0};
  (void)jh_cli_ok(d->ctx, jh_list_init(&seen));
  for (const char *l = text; healthy(d) && *l && !found;) {
    const size_t n = strcspn(l, "\r\n");
    const jb_json_span_t line = {l, n};
    l += n;
    l += strspn(l, "\r\n");
    if (search(d, "^\\s*(?:\x60\x60\x60|~~~)", line, NULL, NULL, NULL)) {
      fence = !fence;
      continue;
    }
    if (fence)
      continue;
    jb_json_span_t id = {0};
    size_t pos = 0;
    while (search(
        d, "(?i)<(?:a|span)\\s+(?:[^>]*?\\s)?(?:id|name)=[\"']([^\"']+)[\"']",
        line, &pos, NULL, &id))
      if (jh_span_equal(id, S(name))) {
        found = true;
        break;
      }
    if (found || !search(d, "^\\s{0,3}#{1,6}\\s+(.+?)\\s*#*\\s*$", line, NULL,
                         NULL, &id))
      continue;
    const char *base = slug(d, id);
    if (!*base)
      continue;
    size_t count = 0;
    for (size_t i = 0; i < jb_vector_size(&seen); ++i)
      if (!strcmp(base, jb_string_data(jh_list_at(&seen, i))))
        ++count;
    (void)jh_cli_ok(d->ctx, jh_list_push(&seen, S(base)));
    const char *actual =
        count ? TEXT(d, S(base), S("-"), S(jh_cli_size(d->ctx, count))) : base;
    found = !strcmp(actual, name);
  }
  jh_list_destroy(&seen);
  return found;
}

/* urllib.parse.unquote(): escaped bytes decode as UTF-8 with
 * errors="replace". NULL for a NUL byte, which no path can hold. */
static const char *unquote(docs_t *d, jb_json_span_t raw) {
  jb_json_span_t value = {0};
  (void)jh_python_strip(raw, &value);
  const char *end = value.length && *value.data == '<'
                        ? memchr(value.data, '>', value.length)
                        : NULL;
  if (end) {
    ++value.data;
    value.length = (size_t)(end - value.data);
  } else
    (void)search(d, "^\\S+", value, NULL, &value, NULL);
  jb_string_t bytes = {0}, out = {0};
  hal_status_t status = jb_string_init(&bytes, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&out, jb_heap_allocator());
  const char *digits = "0123456789abcdefABCDEF";
  for (size_t i = 0; i < value.length && status == HAL_OK; i++) {
    char c = value.data[i];
    if (c == '%' && i + 2 < value.length) {
      const char *a = strchr(digits, value.data[i + 1]),
                 *b = strchr(digits, value.data[i + 2]);
      if (a && b) {
        size_t hi = (size_t)(a - digits), lo = (size_t)(b - digits);
        c = (char)((hi >= 16 ? hi - 6 : hi) * 16 + (lo >= 16 ? lo - 6 : lo));
        i += 2;
      }
    }
    status = jb_string_append(&bytes, &c, 1);
  }
  if (status == HAL_OK)
    status = jh_python_decode(jh_string_span(&bytes), false, &out);
  const char *s = NULL;
  if (jh_cli_ok(d->ctx, status) &&
      !memchr(jb_string_data(&out), '\0', jb_string_size(&out)))
    s = TEXT(d, jh_string_span(&out));
  jb_string_destroy(&out);
  jb_string_destroy(&bytes);
  return s;
}

static void check_links(docs_t *d, const char *relative) {
  const char *path = path_at(d, relative);
  if (!kind(path, JB_FS_REGULAR))
    return;
  ++d->files;
  const jb_json_span_t text = S(read_text(d, path));
  if (!matches(d, "[.]md$", relative))
    return;
  const char *parent = jh_cli_path(d->ctx, "..", path, false);
  const char *hardware = path_at(d, "tests/hardware");
  size_t pos = 0;
  jb_json_span_t raw = {0};
  while (search(d, "!?\\[[^]]*\\]\\(([^)\\n]+)\\)", text, &pos, NULL, &raw)) {
    const char *link = unquote(d, raw);
    if (!link) {
      if (healthy(d))
        problem(d, relative,
                "NUL in local link: ", TEXT(d, S("'"), raw, S("'")));
      continue;
    }
    if (matches(d, "(?i)^(?:[a-z][a-z0-9+.-]*:|//)", link))
      continue;
    const char *hash = strchr(link, '#');
    const char *file =
        hash ? TEXT(d, ((jb_json_span_t){link, (size_t)(hash - link)})) : link;
    const char *target = *file ? jh_cli_path(d->ctx, file, parent, true) : path;
    jb_fs_info_t info = {0};
    const char *issue = NULL;
    if (!jh_build_inside(target, d->root))
      issue = "local link escapes the repository: ";
    else if (!d->hardware && jh_build_inside(target, hardware))
      continue;
    else if (jb_fs_status(target, true, &info) != HAL_OK)
      issue = "missing local link target: ";
    else if (hash && hash[1] && matches(d, "(?i)[.]md$", target) &&
             !anchor_found(d, target, hash + 1)) {
      /* Name the target below the root, as Python's relative_to did. */
      const char *below = target + jh_build_prefix_length(target, d->root);
      below += strspn(below, "/\\");
      problem(d, relative, "missing anchor #",
              TEXT(d, S(hash + 1), S(" in "), S(below)));
    }
    if (issue)
      problem(d, relative, issue, TEXT(d, S("'"), raw, S("'")));
  }
}

static const char *prose(docs_t *d, const char *s) {
  const char *plain = replace(d, s, "(?ms)^\x60\x60\x60.*?^\x60\x60\x60", " ");
  return replace(d, plain, "\x60[^\x60]*\x60", " ");
}

static size_t characters(const char *text) {
  jb_json_span_t s = {0};
  size_t count = 0;
  if (jh_python_strip(S(text), &s))
    for (size_t i = 0; i < s.length; ++i)
      if (((unsigned char)s.data[i] & 0xc0u) != 0x80u)
        ++count;
  return count;
}

static const char *structure(docs_t *d, const char *text, bool english_root) {
  size_t pos = 0;
  jb_json_span_t title = {0}, line = {0}, input = S(text);
  jb_string_t headings = {0};
  hal_status_t status = jb_string_init(&headings, jb_heap_allocator());
  while (status == HAL_OK &&
         search(d, "(?m)^#{1,6}\\s+(.+?)\\s*$", input, &pos, &line, &title)) {
    if (english_root &&
        jh_span_equal(title, S("How do you even pronounce this library name?")))
      continue;
    const char level = (char)('0' + strspn(line.data, "#"));
    status = jb_string_append(&headings, &level, 1);
  }
  const char *result =
      jh_cli_ok(d->ctx, status) ? TEXT(d, jh_string_span(&headings)) : "";
  jb_string_destroy(&headings);
  return result;
}

static void symbols(docs_t *d, const char *text, jb_vector_t *set) {
  size_t pos = 0;
  jb_json_span_t token = {0}, input = S(text);
  (void)jh_cli_ok(d->ctx, jh_list_init(set));
  while (search(d, "\\b(?:(?:HAL|JH)_[A-Z0-9_]+|(?:hal|jh)_[a-z0-9_]+)\\b",
                input, &pos, &token, NULL))
    if (!jh_list_contains(set, token))
      (void)jh_cli_ok(d->ctx, jh_list_push(set, token));
}

static size_t fences(docs_t *d, const char *text) {
  size_t pos = 0, count = 0;
  const jb_json_span_t input = S(text);
  while (search(d, "(?m)^\x60\x60\x60", input, &pos, NULL, NULL))
    ++count;
  return count;
}

static void compare_structure(docs_t *d, const char *english,
                              const char *polish, const char *en,
                              const char *pl) {
  if (fences(d, en) != fences(d, pl))
    problem(d, polish, "fenced-code structure differs from ", english);
  jb_vector_t sets[2] = {{0}, {0}};
  symbols(d, en, &sets[0]);
  symbols(d, pl, &sets[1]);
  for (size_t i = 0; i < 2; ++i) {
    size_t shown = 0;
    for (size_t k = 0; k < jb_vector_size(&sets[i]) && shown < 8; k++) {
      const jb_string_t *symbol = jh_list_at(&sets[i], k);
      if (!jh_list_contains(&sets[1 - i], jh_string_span(symbol))) {
        problem(d, polish,
                i ? "extra HAL/JH symbol: " : "missing HAL/JH symbol: ",
                jb_string_data(symbol));
        ++shown;
      }
    }
  }
  jh_list_destroy(&sets[0]);
  jh_list_destroy(&sets[1]);
}

static void check_pair(docs_t *d, const char *english, const char *polish,
                       bool exact) {
  const char *e = path_at(d, english), *p = path_at(d, polish);
  const bool en_exists = kind(e, JB_FS_REGULAR),
             pl_exists = kind(p, JB_FS_REGULAR);
  if (!en_exists || !pl_exists) {
    if (en_exists)
      problem(d, polish,
              exact ? "missing Polish translation"
                    : "missing Polish README translation",
              "");
    if (pl_exists)
      problem(d, polish, "Polish file has no English source ", english);
    return;
  }
  d->files += 2;
  const char *en = read_text(d, e), *pl = read_text(d, p);
  if (matches(d, "(?i)\\b(?:TODO|TBD)\\b.*\\b(?:translat|tłumacz)", pl))
    problem(d, polish, "contains an unfinished translation marker", "");
  const char *body[2] = {prose(d, en), prose(d, pl)};
  jb_json_span_t match = {0};
  for (size_t k = 0; k < 2; k++)
    if (search(d,
               "(?i)\\b(?:canonical|glue|contracts?|kanonicz\\w*|klej\\w*|"
               "kontrakt\\w*)\\b",
               S(body[k]), NULL, &match, NULL))
      problem(d, k ? polish : english, "banned prose term: ", TEXT(d, match));
  static const struct {
    const char *pattern, *preferred;
  } rules[] = {
      {"(?i)\\bprzesuw\\w*\\s+(?:\\S+\\s+){0,3}epok\\w*",
       "bezpośredni opis aktualizacji czasu"},
      {"(?i)\\bmigawk\\w*\\s+architektur\\w*", "informacje o architekturze"},
      {"(?i)\\bzatwierdzon\\w*\\s+(?:tick|takt\\w*)",
       "tick dostarczany przez FreeRTOS"},
      {"(?i)\\bopóźnieni\\w*\\s+zapasow\\w*", "mechanizm rezerwowy opóźnień"},
      {"(?i)\\bprzypięt\\w*\\s+(?:wersj|rewizj|kop|zależnoś|komponent|rejestr|"
       "framework|toolchain|narzędz)\\w*",
       "dokładnie określoną wersję lub rewizję"},
      {"(?i)\\bwspółlokowan\\w*",
       "informację, że elementy znajdują się razem"}};
  for (size_t i = 0; i < COUNTOF(rules); ++i)
    if (search(d, rules[i].pattern, S(body[1]), NULL, &match, NULL))
      problem(d, polish, "unnatural Polish phrase ",
              TEXT(d, match, S(", prefer "), S(rules[i].preferred)));
  const size_t a = characters(en), b = characters(pl);
  if (a && (2 * b < a || 5 * b > 9 * a))
    problem(d, polish, "suspicious translation size compared with ", english);
  if (strcmp(structure(d, en, !strcmp(english, "README.md")),
             structure(d, pl, false)))
    problem(d, polish, "heading structure differs from ", english);
  if (exact)
    compare_structure(d, english, polish, en, pl);
}

static void index_entry(docs_t *d, const char *file, const char *link) {
  const char *path = path_at(d, file);
  if (kind(path, JB_FS_REGULAR) &&
      !strstr(read_text(d, path), TEXT(d, S("("), S(link), S(")"))))
    problem(d, file, "missing entry for ", link);
}

static bool under(const char *relative, const char *directory) {
  const size_t n = strlen(directory);
  return !strncmp(relative, directory, n) &&
         (!relative[n] || relative[n] == '/');
}

static bool scoped(docs_t *d, const char *relative) {
  return d->hardware || !under(relative, "tests/hardware");
}

static void check_path(docs_t *d, const char *relative) {
  if (!scoped(d, relative))
    return;
  if (!d->parity) {
    if (matches(d,
                "^(?:[^/"
                "]+[.]md|(?:boards|config|examples|link_libraries|security|src|"
                "tests/(?:fixtures|hardware)|tools|vscode)/.*[.]md|doc/"
                ".*[.](?:md|txt)|third_party/README[^/]*[.]md)$",
                relative))
      check_links(d, relative);
    return;
  }
  if (matches(d, "^doc/(?:api/)?(?:en|pl)/[^/]+[.]md$", relative)) {
    const char *name = strrchr(relative, '/') + 1;
    const bool api = under(relative, "doc/api"),
               pl = under(relative, api ? "doc/api/pl" : "doc/pl");
    const char *prefix = api ? "doc/api/" : "doc/";
    const char *en = TEXT(d, S(prefix), S("en/"), S(name)),
               *polish = TEXT(d, S(prefix), S("pl/"), S(name));
    if (!pl || !kind(path_at(d, en), JB_FS_REGULAR))
      check_pair(d, en, polish, true);
    index_entry(d,
                pl ? "doc/table_of_contents.pl.md" : "doc/table_of_contents.md",
                relative + 4);
  } else if (matches(d,
                     "^(?:boards|config|examples|link_libraries|src|tests|"
                     "tools|vscode)/(?:.*/)?README(?:[.]pl)?[.]md$",
                     relative)) {
    const char *name = strrchr(relative, '/') + 1;
    const jb_json_span_t dir = {relative, (size_t)(name - relative)};
    const char *en = TEXT(d, dir, S("README.md"));
    if (!strcmp(name, "README.md") || !kind(path_at(d, en), JB_FS_REGULAR))
      check_pair(d, en, TEXT(d, dir, S("README.pl.md")), false);
  }
}

typedef struct {
  docs_t *docs;
  const char *relative;
  unsigned depth;
} folder_t;
static hal_status_t walk(void *user, const char *name,
                         const jb_fs_info_t *info) {
  folder_t *parent = user;
  docs_t *d = parent->docs;
  const char *rel = parent->depth
                        ? TEXT(d, S(parent->relative), S("/"), S(name))
                        : TEXT(d, S(name));
  if (!healthy(d))
    return d->ctx->failure.status;
  if (!scoped(d, rel))
    return HAL_OK;
  if (d->parity && !strcmp(parent->relative, "doc")) {
    const bool dir = info->kind == JB_FS_DIRECTORY;
    const char *allowed =
        dir ? "^(?:en|pl|api)$"
            : "^(?:HAL_FLAGS[.]txt|table_of_contents(?:[.]pl)?[.]md)$";
    if (!matches(d, allowed, name))
      problem(d, rel,
              dir ? "unexpected documentation directory"
                  : "documentation must be placed in doc/en or doc/pl",
              "");
  }
  if (info->kind == JB_FS_DIRECTORY) {
    if (!parent->depth &&
        !matches(d,
                 "^(?:boards|config|doc|examples|link_libraries|security|src|"
                 "tests|third_party|tools|vscode)$",
                 name))
      return HAL_OK;
    if (parent->depth && under(rel, "third_party"))
      return HAL_OK;
    if (!d->parity && !strcmp(parent->relative, "tests") &&
        strcmp(name, "fixtures") && strcmp(name, "hardware"))
      return HAL_OK;
    if (parent->depth >= 128)
      return HAL_EOVERFLOW;
    folder_t child = {d, rel, parent->depth + 1};
    return jb_fs_list_utf8(path_at(d, rel), walk, &child);
  }
  if (info->kind == JB_FS_REGULAR || info->kind == JB_FS_LINK)
    check_path(d, rel);
  return d->ctx->failure.status;
}

static void layout(docs_t *d) {
  static const char *const required[] = {"doc/en",
                                         "doc/pl",
                                         "doc/api",
                                         "doc/api/en",
                                         "doc/api/pl",
                                         "doc/HAL_FLAGS.txt",
                                         "doc/table_of_contents.md",
                                         "doc/table_of_contents.pl.md"};
  for (size_t i = 0; i < COUNTOF(required); ++i)
    if (!kind(path_at(d, required[i]), i < 5 ? JB_FS_DIRECTORY : JB_FS_REGULAR))
      problem(d, required[i], "required documentation entry point is missing",
              "");
  check_pair(d, "README.md", "README.pl.md", true);
  check_pair(d, "doc/table_of_contents.md", "doc/table_of_contents.pl.md",
             true);
  check_pair(d, "third_party/README.md", "third_party/README.pl.md", false);
  index_entry(d, "README.md", "doc/table_of_contents.md");
  index_entry(d, "README.pl.md", "doc/table_of_contents.pl.md");
}

/* No Git program or no work tree means an exported source tree. */
static bool git_paths(docs_t *d) {
  jh_cli_t *ctx = d->ctx;
  jb_string_t paths = {0};
  if (!jh_repository_paths(ctx, d->root, &paths)) {
    jb_string_destroy(&paths);
    if (ctx->failure.status == HAL_ENOMEM ||
        ctx->failure.status == HAL_ECANCELED)
      return true;
    jh_failure_destroy(&ctx->failure);
    jh_failure_init(&ctx->failure);
    jb_string_clear(&ctx->location.source);
    ctx->process_attempted = false;
    return false;
  }
  const char *s = jb_string_data(&paths);
  for (size_t i = 0; i < jb_string_size(&paths) && healthy(d);
       i += strlen(s + i) + 1)
    check_path(d, s + i);
  jb_string_destroy(&paths);
  return true;
}

int jh_cli_docs(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_root, "docs requires --root"))
    return 2;
  docs_t d = {.ctx = ctx,
              .root =
                  jh_cli_path(ctx, ctx->args.values[opt_root], ctx->base, true),
              .parity = !strcmp(ctx->command->name, "docs.parity"),
              .hardware = ctx->args.present[opt_include_hardware]};
  d.data = pcre2_match_data_create(8, NULL);
  folder_t root = {&d, "", 0};
  if (jh_cli_require(ctx, d.data ? HAL_OK : HAL_ENOMEM, 4,
                     "cannot allocate documentation matcher")) {
    if (healthy(&d) && d.parity)
      layout(&d);
    if (healthy(&d) && (d.parity || !git_paths(&d)))
      (void)jh_cli_require(ctx, jb_fs_list_utf8(d.root, walk, &root), 3,
                           "cannot list documentation");
  }
  for (size_t i = 0; i < d.count; i++)
    pcre2_code_free(d.expressions[i].code);
  pcre2_match_data_free(d.data);
  if (d.failures)
    (void)jh_cli_require(ctx, HAL_ECONFIG, 1, "documentation check failed");
  if (ctx->json && healthy(&d)) {
    jh_result_begin(ctx, 256, 8);
    jh_result_text(ctx, "command", ctx->command->name);
    jh_result_text(ctx, "status", "HAL_OK");
    jh_result_number(ctx, "files", d.files);
    (void)jh_result_finish(ctx);
  } else if (healthy(&d))
    printf("Documentation %s check passed (%zu files).\n",
           d.parity ? "EN/PL parity" : "link", d.files);
  return 0;
}
