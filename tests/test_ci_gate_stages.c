/* Compare the workflow's parsed jobs with the independent lists checked by
 * test_ci_gate_stages.cmake. Never execute a command taken from ci.yml. */
#include <jb/array.h>
#include <yaml.h>

#include <ctype.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static yaml_document_t document;

#ifdef _MSC_VER
__declspec(noreturn)
#else
_Noreturn
#endif
static void
fail(const char *format, ...) {
  va_list args;
  va_start(args, format);
  vfprintf(stderr, format, args);
  va_end(args);
  fputc('\n', stderr);
  exit(EXIT_FAILURE);
}

static bool equal(const char *a, const char *b) {
  return a && b && strcmp(a, b) == 0;
}

static bool starts(const char *text, const char *prefix) {
  return strncmp(text, prefix, strlen(prefix)) == 0;
}

static char *slice(const char *begin, const char *end) {
  const size_t size = (size_t)(end - begin);
  char *result = malloc(size + 1);
  if (!result)
    fail("Out of memory");
  memcpy(result, begin, size);
  result[size] = '\0';
  return result;
}

static void cleanup(void) { yaml_document_delete(&document); }

static void load_workflow(const char *file) {
  FILE *input = fopen(file, "rb");
  if (!input)
    fail("Cannot open %s", file);
  yaml_parser_t parser;
  if (!yaml_parser_initialize(&parser))
    fail("Cannot initialize libyaml");
  yaml_parser_set_input_file(&parser, input);
  yaml_document_t extra;
  if (!yaml_parser_load(&parser, &document) ||
      !yaml_parser_load(&parser, &extra))
    fail("%s:%zu: %s", file, parser.problem_mark.line + 1,
         parser.problem ? parser.problem : "invalid YAML");
  yaml_parser_delete(&parser);
  fclose(input);
  if (atexit(cleanup) != 0)
    fail("Cannot register YAML cleanup");
  if (!yaml_document_get_root_node(&document) ||
      yaml_document_get_root_node(&extra))
    fail("%s must contain exactly one workflow document", file);
  yaml_document_delete(&extra);

  /* The loader composes mappings, aliases and folded blocks without running
   * constructors. Reject nonstandard tags, even outside the inspected jobs. */
  for (yaml_node_t *n = document.nodes.start; n < document.nodes.top; ++n) {
    const char *tag = (const char *)n->tag;
    if (n->type == YAML_SCALAR_NODE &&
        strlen((const char *)n->data.scalar.value) != n->data.scalar.length)
      fail("Embedded NUL on YAML line %zu", n->start_mark.line + 1);
    if (!equal(tag, YAML_MAP_TAG) && !equal(tag, YAML_SEQ_TAG) &&
        !equal(tag, YAML_STR_TAG) && !equal(tag, YAML_NULL_TAG) &&
        !equal(tag, YAML_BOOL_TAG) && !equal(tag, YAML_INT_TAG) &&
        !equal(tag, YAML_FLOAT_TAG) && !equal(tag, YAML_TIMESTAMP_TAG) &&
        !equal(tag, "tag:yaml.org,2002:merge"))
      fail("Unsupported YAML tag %s at line %zu", tag, n->start_mark.line + 1);
  }
}

static yaml_node_t *node(int id) {
  return yaml_document_get_node(&document, id);
}

static const char *text(yaml_node_t *item) {
  if (!item || item->type != YAML_SCALAR_NODE)
    fail("Expected a YAML scalar");
  return (const char *)item->data.scalar.value;
}

static yaml_node_t *sequence(yaml_node_t *item, const char *name) {
  if (!item || item->type != YAML_SEQUENCE_NODE)
    fail("%s must be a list", name);
  return item;
}

/* Explicit values win over merged defaults. For a merge sequence, earlier
 * maps have priority. Bound recursion in case an alias refers to its owner. */
static yaml_node_t *lookup(yaml_node_t *map, const char *key, unsigned depth) {
  if (!map || map->type != YAML_MAPPING_NODE || depth > 64)
    fail("Expected a mapping for '%s' without cyclic merges", key);
  yaml_node_t *merged = NULL;
  for (yaml_node_pair_t *p = map->data.mapping.pairs.top;
       p != map->data.mapping.pairs.start;) {
    --p;
    yaml_node_t *name = node(p->key);
    if (equal(text(name), key))
      return node(p->value);
    if (equal(text(name), "<<") &&
        name->data.scalar.style == YAML_PLAIN_SCALAR_STYLE)
      merged = node(p->value);
  }
  if (!merged)
    return NULL;
  if (merged->type != YAML_SEQUENCE_NODE)
    return lookup(merged, key, depth + 1);
  for (yaml_node_item_t *i = merged->data.sequence.items.start;
       i < merged->data.sequence.items.top; ++i) {
    yaml_node_t *value = lookup(node(*i), key, depth + 1);
    if (value)
      return value;
  }
  return NULL;
}

static yaml_node_t *field(yaml_node_t *map, const char *key) {
  return lookup(map, key, 0);
}

static const char *value(yaml_node_t *map, const char *key) {
  yaml_node_t *item = field(map, key);
  if (!item)
    fail("Missing '%s' in YAML mapping on line %zu", key,
         map->start_mark.line + 1);
  return text(item);
}

static bool null_value(yaml_node_t *item) {
  if (!item || equal((const char *)item->tag, YAML_NULL_TAG))
    return true;
  const char *s = text(item);
  return item->data.scalar.style == YAML_PLAIN_SCALAR_STYLE &&
         (!*s || equal(s, "~") || equal(s, "null") || equal(s, "Null") ||
          equal(s, "NULL"));
}

static yaml_node_t *matrix(yaml_node_t *job, const char *key) {
  yaml_node_t *strategy = field(job, "strategy");
  yaml_node_t *rows = field(strategy, "matrix");
  return sequence(field(rows, key), key);
}

typedef struct {
  char **names;
  size_t count;
  bool *seen;
} stages_t;

/* Each expanded matrix row is a separate job. Security must follow ESP-IDF
 * in that row, so a preceding row cannot satisfy the ordering requirement. */
static void record(stages_t *stages, const char *row) {
  bool esp = false;
  for (;;) {
    const size_t size = strcspn(row, ",");
    size_t index = 0;
    while (index < stages->count &&
           (strlen(stages->names[index]) != size ||
            memcmp(row, stages->names[index], size) != 0))
      ++index;
    if (index == stages->count)
      fail("Unknown or local-only stage at '%s'", row);
    const char *stage = stages->names[index];
    if (stages->seen[index])
      fail("Repeated CI stage %s", stage);
    stages->seen[index] = true;
    if (equal(stage, "esp-idf"))
      esp = true;
    if (equal(stage, "security") && !esp)
      fail("security must run after esp-idf in the same CI job");
    if (!row[size])
      return;
    row += size + 1;
  }
}

static void expand(stages_t *stages, yaml_node_t *job, const char *argument) {
  const char *open = "${{ matrix.";
  const char *start = strstr(argument, open);
  if (!start) {
    record(stages, argument);
    return;
  }
  const char *name = start + strlen(open);
  const char *end =
      name +
      strspn(name,
             "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_");
  if (name == end || !starts(end, " }}"))
    fail("Malformed matrix expression '%s'", argument);
  char *key = slice(name, end);
  yaml_node_t *entries = matrix(job, key);
  free(key);
  const char *tail = end + 3;
  const size_t prefix = (size_t)(start - argument);
  for (yaml_node_item_t *i = entries->data.sequence.items.start;
       i < entries->data.sequence.items.top; ++i) {
    const char *entry = text(node(*i));
    size_t size = prefix + strlen(entry) + strlen(tail) + 1;
    char *expanded = malloc(size);
    if (!expanded)
      fail("Out of memory");
    memcpy(expanded, argument, prefix);
    snprintf(expanded + prefix, size - prefix, "%s%s", entry, tail);
    record(stages, expanded);
    free(expanded);
  }
}

/* Only the single output assignment is exempt from the gate command rule.
 * Do not accept an extra shell command before or after it. */
static bool output_only(const char *line) {
  if (!starts(line, "echo \""))
    return false;
  const char *name = line + 6;
  size_t size = strspn(name, "abcdefghijklmnopqrstuvwxyz_");
  if (!size || name[size] != '=')
    return false;
  return equal(strchr(name + size + 1, '"'), "\" >> \"$GITHUB_OUTPUT\"");
}

static bool linux_command(stages_t *stages, yaml_node_t *job, const char *name,
                          const char *command) {
  while (isspace((unsigned char)*command))
    ++command;
  const char *end = command + strlen(command);
  while (end > command && isspace((unsigned char)end[-1]))
    --end;
  char *line = slice(command, end);
  if (equal(line, "./scripts/install_host_tools.sh") || output_only(line)) {
    free(line);
    return false;
  }
  const char *prefix = "./runalltests.sh --stage ";
  if (!starts(line, prefix))
    fail("%s: unexpected Linux command '%s'", name, line);
  char *argument = line + strlen(prefix);
  if (*argument == '"') {
    char *quote = strchr(++argument, '"');
    if (!quote || quote[1] != '\0')
      fail("%s: malformed stage command '%s'", name, line);
    *quote = '\0';
  } else if (strpbrk(argument, " \t\r\n\v\f")) {
    fail("%s: extra argument in '%s'", name, line);
  }
  if (!*argument)
    fail("%s: missing stage", name);
  expand(stages, job, argument);
  free(line);
  return true;
}

static bool regular_file(const char *path) {
#ifdef _MSC_VER
  struct _stat status;
  return _stat(path, &status) == 0 && (status.st_mode & _S_IFMT) == _S_IFREG;
#else
  struct stat status;
  return stat(path, &status) == 0 && S_ISREG(status.st_mode);
#endif
}

/* Every test script a Windows step names exists, whether quoted
 * ('tests/x.py') or a bare argument (-P tests/x.cmake). */
static void windows_paths(const char *job, const char *run) {
  for (const char *start = strstr(run, "tests/"); start;
       start = strstr(start + 1, "tests/")) {
    const char before = start == run ? ' ' : start[-1];
    const char *end;
    if (before == '\'' || before == '"') {
      end = strchr(start, before);
      if (!end)
        return;
    } else if (isspace((unsigned char)before)) {
      end = start + strcspn(start, " \t\r\n\v\f'\"");
    } else {
      continue;
    }
    if ((end - start > 9 && memcmp(end - 3, ".py", 3) == 0) ||
        (end - start > 12 && memcmp(end - 6, ".cmake", 6) == 0)) {
      char *path = slice(start, end);
      if (!regular_file(path))
        fail("%s: missing test script %s", job, path);
      free(path);
    }
  }
}

static void check_job(stages_t *stages, const char *name, yaml_node_t *job) {
  static const char *const obsolete[] = {
      "stm32-build",         "native-pico-build", "native-flag-matrix",
      "stm32-cyw43-library", "sanitizer-fuzz",    "memcheck",
      "static-analysis",     "security-scan",     "linux-static-library"};
  for (size_t i = 0; i < COUNTOF(obsolete); ++i)
    if (equal(name, obsolete[i]))
      fail("Obsolete CI job %s", name);
  const char *runner = value(job, "runs-on");
  const bool windows = starts(runner, "windows-");
  if (!windows && !equal(runner, "ubuntu-24.04"))
    fail("%s: unexpected runner %s", name, runner);
  if (!windows && !equal(name, "test") && !equal(value(job, "needs"), "test"))
    fail("%s must wait for test", name);
  yaml_node_t *steps = sequence(field(job, "steps"), "steps");
  size_t commands = 0;
  bool workspace = false;
  for (yaml_node_item_t *i = steps->data.sequence.items.start;
       i < steps->data.sequence.items.top; ++i) {
    yaml_node_t *step = node(*i);
    yaml_node_t *uses = field(step, "uses");
    yaml_node_t *run = field(step, "run");
    if (uses) {
      const char *action = text(uses);
      if (equal(action, "actions/checkout@v5") ||
          equal(action, "actions/cache@v4"))
        fail("%s: obsolete action %s", name, action);
      if (!windows && !equal(action, "actions/checkout@v6") &&
          !equal(action, "actions/cache@v5") &&
          !equal(action, "actions/upload-artifact@v6"))
        fail("%s: unexpected action %s", name, action);
    }
    if (windows) {
      if (run) {
        windows_paths(name, text(run));
        if (strstr(text(run), "tests/test_vscode_library_workspace.cmake"))
          workspace = true;
      }
    } else if (uses && run) {
      fail("%s: a step cannot both use an action and run a command", name);
    } else if (!uses && linux_command(stages, job, name, value(step, "run"))) {
      ++commands;
    }
  }
  if (!windows && commands != 1)
    fail("%s: expected one runalltests.sh step, got %zu", name, commands);
  if (equal(name, "windows-tooling") && !workspace)
    fail("Windows tooling must validate the root VS Code workspace");
}

static yaml_node_t *named_step(yaml_node_t *job, const char *name) {
  yaml_node_t *steps = sequence(field(job, "steps"), "steps");
  for (yaml_node_item_t *i = steps->data.sequence.items.top;
       i != steps->data.sequence.items.start;) {
    yaml_node_t *step = node(*--i);
    yaml_node_t *label = field(step, "name");
    if (label && equal(text(label), name))
      return step;
  }
  fail("Missing Windows library step %s", name);
}

static void windows_library(yaml_node_t *job, const char *tree,
                            char **libraries, size_t count) {
  yaml_node_t *rows = matrix(job, "include");
  if ((size_t)(rows->data.sequence.items.top -
               rows->data.sequence.items.start) != count)
    fail("Unexpected number of Windows library builds");
  for (size_t i = 0; i < count; ++i) {
    yaml_node_t *row = node(rows->data.sequence.items.start[i]);
    const char *target = value(row, "target");
    const char *board = value(row, "board");
    const char *colon = strchr(libraries[i], ':');
    if (!colon || (size_t)(colon - libraries[i]) != strlen(target) ||
        !starts(libraries[i], target) || !equal(colon + 1, board))
      fail("Expected Windows library %s, got %s:%s", libraries[i], target,
           board);
    yaml_node_t *device = field(row, "deviceTree");
    if (equal(target, "stm32g474") ? !equal(text(device), tree)
                                   : !null_value(device))
      fail("%s: unexpected deviceTree in Windows library matrix", target);
  }

  yaml_node_t *prepare =
      named_step(job, "Prepare consumer project in a path with spaces");
  const char *copy = value(prepare, "run");
  if (field(prepare, "if") || !strstr(copy, "'stage5 consumer with spaces'") ||
      !strstr(copy, "Copy-Item"))
    fail("Every Windows library row must prepare a project in a path with "
         "spaces");
  const char *build =
      value(named_step(job, "Build linkable static library with Ninja"), "run");
  const char *assignment = "$project = Join-Path $env:GITHUB_WORKSPACE 'stage5 "
                           "consumer with spaces'";
  size_t assignments = 0;
  for (const char *line = build; *line;) {
    line += strspn(line, " \t");
    const size_t size = strcspn(line, "\n");
    if (starts(line, "$project = ")) {
      if (size != strlen(assignment) || !starts(line, assignment))
        fail("Windows library build must use the prepared project path");
      ++assignments;
    }
    line += size;
    if (*line)
      ++line;
  }
  if (assignments != 1)
    fail("Expected one Windows library project assignment");
  if (!strstr(build, "'library', 'build'") ||
      !strstr(build, "& $cli @arguments") ||
      !strstr(build, "'--all-features', '--library-only'"))
    fail("Windows must build the all-features library with jh");
}

int main(int argc, char **argv) {
  int split = 3;
  while (split < argc && !equal(argv[split], "--"))
    ++split;
  if (split == 3 || split >= argc - 1)
    fail("Pass a workflow, device tree, libraries, -- and CI stages");
  load_workflow(argv[1]);
  yaml_node_t *root = yaml_document_get_root_node(&document);
  yaml_node_t *permissions = field(root, "permissions");
  if (!permissions || permissions->type != YAML_MAPPING_NODE ||
      permissions->data.mapping.pairs.top -
              permissions->data.mapping.pairs.start !=
          1 ||
      !equal(value(permissions, "contents"), "read"))
    fail("The GitHub token must be limited to reading contents");
  yaml_node_t *jobs = field(root, "jobs");
  if (!jobs || jobs->type != YAML_MAPPING_NODE ||
      !field(jobs, "windows-tooling"))
    fail("Expected CI jobs including windows-tooling");
  stages_t stages = {argv + split + 1, (size_t)(argc - split - 1), NULL};
  stages.seen = calloc(stages.count, sizeof(*stages.seen));
  if (!stages.seen)
    fail("Out of memory");
  for (yaml_node_pair_t *p = jobs->data.mapping.pairs.start;
       p < jobs->data.mapping.pairs.top; ++p) {
    const char *name = text(node(p->key));
    if (field(jobs, name) == node(p->value))
      check_job(&stages, name, node(p->value));
  }
  for (size_t i = 0; i < stages.count; ++i)
    if (!stages.seen[i])
      fail("Linux CI is missing stage %s", stages.names[i]);
  free(stages.seen);
  windows_library(field(jobs, "windows-static-library"), argv[2], argv + 3,
                  (size_t)(split - 3));
  printf("Linux CI runs each of %zu non-local gate stages once\n",
         stages.count);
  return EXIT_SUCCESS;
}
