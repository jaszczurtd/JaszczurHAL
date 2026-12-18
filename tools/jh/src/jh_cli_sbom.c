/* Deterministic CycloneDX output from the reviewed component and SDK pins. */
#include "jh_cli_internal.h"
#include "jh_esp_internal.h"
#include "jh_json_digest.h"
#include "jh_process_support.h"
#include <jb/filesystem.h>
#include <string.h>

typedef struct {
  const char *name, *version, *type, *scope, *supplier, *purl;
  const char *commit, *notes, *pin, *upstream, *release, *release_commit;
  const char *tool_license;
  jb_json_tree_view_t licenses, paths, flags;
} component_t;

static const char *member(jh_esp_t *e, jb_json_tree_view_t object,
                          const char *key, const char *fallback) {
  bool present = false;
  const jb_json_span_t value = esp_field_text(object, key, &present);
  if (!present)
    return fallback;
  if (value.length != 0 && memchr(value.data, '\0', value.length) != NULL) {
    (void)ESP_FAIL(e, jh_span("NUL in SBOM field "), jh_span(key));
    return fallback;
  }
  return ESP_TEXT(e, value);
}

static void string(esp_json_t *json, const char *key, const char *value) {
  esp_json_string(json, key, jh_span(value));
}

static bool known(jh_esp_t *e, const char *value) {
  return value[0] != '\0' &&
         !esp_search(e, "unknown", jh_span(value), true, NULL, NULL);
}

static bool exact_commit(const char *text) {
  return strlen(text) == 40 && strspn(text, "0123456789abcdef") == 40;
}

static const char *safe_ref(jh_esp_t *e, const char *text, bool name) {
  jb_string_t normalized = {0};
  hal_status_t status = jb_string_init(&normalized, jb_heap_allocator());
  bool separator = false;
  for (const char *at = text; *at != '\0' && status == HAL_OK; ++at) {
    const char letter =
        name && jh_ascii_is_upper(*at) ? (char)(*at + ('a' - 'A')) : *at;
    const bool accept =
        jh_ascii_is_lower(letter) || jh_ascii_is_upper(letter) ||
        jh_ascii_is_digit(letter) || letter == '_' || letter == '.' ||
        letter == '-' || (!name && (letter == ':' || letter == '+'));
    if (!accept) {
      separator = jb_string_size(&normalized) != 0;
      continue;
    }
    if (letter == '-' && jb_string_size(&normalized) == 0)
      continue;
    if (separator)
      status = jh_append(&normalized, "-");
    if (status == HAL_OK)
      status = jb_string_append(&normalized, &letter, 1);
    separator = false;
  }
  size_t end = jb_string_size(&normalized);
  while (end != 0 && jb_string_data(&normalized)[end - 1] == '-')
    --end;
  if (status == HAL_OK)
    status = jb_string_resize(&normalized, end, '\0');
  const char *result =
      esp_storage(e, status) ? ESP_TEXT(e, jh_string_span(&normalized)) : "";
  jb_string_destroy(&normalized);
  return result;
}

static void license(jh_esp_t *e, esp_json_t *json, const char *identifier) {
  esp_json_object(json, NULL);
  if (esp_search(e, "\\s(AND|OR|WITH)\\s", jh_span(identifier), false, NULL,
                 NULL)) {
    string(json, "expression", identifier);
  } else {
    esp_json_object(json, "license");
    const bool custom =
        esp_search(e, "^unknown$|style", jh_span(identifier), true, NULL, NULL);
    string(json, custom ? "name" : "id", identifier);
    esp_json_object_end(json);
  }
  esp_json_object_end(json);
}

static void reference(esp_json_t *json, const char *type, const char *url,
                      const char *comment) {
  esp_json_object(json, NULL);
  string(json, "type", type);
  string(json, "url", url);
  if (comment != NULL)
    string(json, "comment", comment);
  esp_json_object_end(json);
}

static void property(esp_json_t *json, const char *key, const char *value) {
  if (value[0] != '\0') {
    esp_json_object(json, NULL);
    string(json, "name", key);
    string(json, "value", value);
    esp_json_object_end(json);
  }
}

static const char *joined(jh_esp_t *e, jb_json_tree_view_t list) {
  jb_string_t text = {0};
  hal_status_t status = jb_string_init(&text, jb_heap_allocator());
  for (size_t i = 0; i < jh_json_count(list) && status == HAL_OK; ++i) {
    jb_json_span_t item = {0};
    if (!jh_json_string(jh_json_item(list, i), &item)) {
      (void)ESP_FAIL(e,
                     jh_span("SBOM paths and feature flags must be strings"));
      break;
    }
    if (i != 0)
      status = jh_append(&text, ",");
    if (status == HAL_OK)
      status = jb_string_append(&text, item.data, item.length);
  }
  const char *result =
      esp_storage(e, status) ? ESP_TEXT(e, jh_string_span(&text)) : "";
  jb_string_destroy(&text);
  return result;
}

static bool validate_component(jh_esp_t *e, const component_t *item) {
  const bool active = strcmp(item->scope, "required") == 0 ||
                      strcmp(item->scope, "optional") == 0;
  const bool github = strncmp(item->purl, "pkg:github/", 11) == 0;
  if (item->name[0] == '\0')
    return ESP_FAIL(e, jh_span("SBOM component has no name"));
  if (active && !known(e, item->version))
    return ESP_FAIL(e, jh_span(item->name),
                    jh_span(" has no verified version"));
  if (active && jh_json_count(item->licenses) == 0)
    return ESP_FAIL(e, jh_span(item->name),
                    jh_span(" has no verified license"));
  const char *revision = strrchr(item->purl, '@');
  if (github && !exact_commit(item->commit))
    return ESP_FAIL(e, jh_span(item->name),
                    jh_span(" GitHub component has no exact commit"));
  if (github && (revision == NULL || strcmp(revision + 1, item->commit) != 0))
    return ESP_FAIL(e, jh_span(item->name),
                    jh_span(" purl does not use its exact commit"));
  if (item->release != NULL) {
    if (item->release[0] == '\0')
      return ESP_FAIL(e, jh_span(item->name),
                      jh_span(" release needs a version and a commit"));
    if (!exact_commit(item->release_commit))
      return ESP_FAIL(e, jh_span(item->name),
                      jh_span(" release has no exact commit"));
    if (strcmp(item->release_commit, item->commit) == 0)
      return ESP_FAIL(e, jh_span(item->name),
                      jh_span(" is pinned to its release; drop release"));
    if (!github)
      return ESP_FAIL(e, jh_span(item->name),
                      jh_span(" release needs a GitHub purl"));
  }
  for (size_t i = 0; i < jh_json_count(item->licenses) && esp_ok(e); ++i) {
    jb_json_span_t identifier = {0};
    if (!jh_json_string(jh_json_item(item->licenses, i), &identifier) ||
        (active && !known(e, ESP_TEXT(e, identifier))))
      return ESP_FAIL(e, jh_span(item->name),
                      jh_span(" has no verified license"));
  }
  return esp_ok(e);
}

static void emit_component(jh_esp_t *e, esp_json_t *json,
                           const component_t *item) {
  if (!validate_component(e, item))
    return;
  esp_json_object(json, NULL);
  string(json, "type", item->type);
  const char *name = safe_ref(e, item->name, true);
  const char *version = safe_ref(e, item->version, false);
  esp_json_string(json, "bom-ref",
                  jh_span(ESP_TEXT(e, jh_span("pkg:"), jh_span(name),
                                   jh_span("@"), jh_span(version))));
  string(json, "name", item->name);
  string(json, "version", item->version);
  string(json, "scope", item->scope);
  esp_json_array(json, "licenses");
  if (item->tool_license != NULL)
    license(e, json, item->tool_license);
  for (size_t i = 0; i < jh_json_count(item->licenses) && esp_ok(e); ++i) {
    jb_json_span_t identifier = {0};
    if (jh_json_string(jh_json_item(item->licenses, i), &identifier))
      license(e, json, ESP_TEXT(e, identifier));
  }
  esp_json_array_end(json);
  if (item->supplier[0] != '\0') {
    esp_json_object(json, "supplier");
    string(json, "name", item->supplier);
    esp_json_object_end(json);
  }
  if (item->purl[0] != '\0')
    string(json, "purl", item->purl);
  if (item->release != NULL) {
    const char *at = strrchr(item->purl, '@');
    const jb_json_span_t pkg = {item->purl, (size_t)(at - item->purl)};
    esp_json_object(json, "pedigree");
    esp_json_array(json, "ancestors");
    esp_json_object(json, NULL);
    string(json, "type", item->type);
    string(json, "name", item->name);
    string(json, "version", item->release);
    string(json, "purl",
           ESP_TEXT(e, pkg, jh_span("@"), jh_span(item->release_commit)));
    esp_json_object_end(json);
    esp_json_array_end(json);
    esp_json_object_end(json);
  }
  if (item->upstream[0] != '\0' || jh_json_count(item->paths) != 0) {
    esp_json_array(json, "externalReferences");
    if (item->upstream[0] != '\0')
      reference(json, "website", item->upstream, NULL);
    for (size_t i = 0; i < jh_json_count(item->paths) && esp_ok(e); ++i) {
      jb_json_span_t path = {0};
      if (jh_json_string(jh_json_item(item->paths, i), &path))
        reference(json, "other", ESP_TEXT(e, path), "repository path");
    }
    esp_json_array_end(json);
  }
  if (item->commit[0] != '\0' || item->notes[0] != '\0' ||
      item->pin[0] != '\0' || jh_json_count(item->paths) != 0 ||
      jh_json_count(item->flags) != 0) {
    esp_json_array(json, "properties");
    property(json, "jaszczurhal:commit", item->commit);
    property(json, "jaszczurhal:notes", item->notes);
    property(json, "jaszczurhal:pin", item->pin);
    property(json, "jaszczurhal:feature_flags", joined(e, item->flags));
    property(json, "jaszczurhal:paths", joined(e, item->paths));
    esp_json_array_end(json);
  }
  esp_json_object_end(json);
}

static const char *environment(jh_esp_t *e, const char *key) {
  jb_string_t text = {0};
  const char *value = "";
  bool found = false;
  if (esp_storage(e, jb_string_init(&text, jb_heap_allocator())) &&
      esp_storage(e, jh_process_environment(key, &text, &found)) && found)
    value = ESP_TEXT(e, jh_string_span(&text));
  jb_string_destroy(&text);
  return value;
}

static const char *pin_source(jh_esp_t *e, jb_json_tree_view_t catalog,
                              jb_json_tree_view_t pin, const char **physical) {
  const char *file = member(e, pin, "file", "");
  if (file[0] != '\0') {
    *physical = esp_join(e, e->repo_root, file);
    return file;
  }
  const char *id = member(e, pin, "component", "");
  const jb_json_tree_view_t shared =
      jh_json_field(jh_json_field(catalog, "jhbasePins"), id);
  const char *config = member(e, shared, "config", "");
  if (config[0] != '\0') {
    jb_vector_t keys = {0}, values = {0};
    const char *relative = "";
    if (esp_read_pins(
            e, esp_join(e, e->repo_root, "third_party/jhbase_version.conf"),
            &keys, &values)) {
      const char *configured = esp_pin_value(&keys, &values, "JHBASE_DIR");
      const char *dependency = environment(e, "JH_DEPENDENCY_ROOT");
      const char *override = environment(e, "JH_JHBASE_DIR");
      const char *base = dependency[0] ? dependency : e->repo_root;
      if (configured[0] == '\0')
        (void)ESP_FAIL(e, jh_span("jhbase pin has no JHBASE_DIR"));
      const char *path = ESP_TEXT(e, jh_span("third_party/"), jh_span(config));
      relative = ESP_TEXT(e, jh_span(configured), jh_span("/"), jh_span(path));
      *physical = override[0]
                      ? esp_join(e,
                                 esp_resolve(e, esp_expand_user(e, override),
                                             e->repo_root),
                                 path)
                      : esp_join(e,
                                 esp_resolve(e, esp_expand_user(e, base),
                                             e->options->base),
                                 relative);
    }
    jh_list_destroy(&values);
    jh_list_destroy(&keys);
    return relative;
  }
  const jb_json_tree_view_t components =
      jh_json_field(catalog, "gitComponents");
  for (size_t i = 0; i < jh_json_count(components) && esp_ok(e); ++i) {
    const jb_json_tree_view_t component = jh_json_item(components, i);
    if (strcmp(member(e, component, "id", ""), id) == 0) {
      const char *relative =
          ESP_TEXT(e, jh_span("third_party/"),
                   jh_span(member(e, component, "config", "")));
      *physical = esp_join(e, e->repo_root, relative);
      return relative;
    }
  }
  (void)ESP_FAIL(e, jh_span("pin names an unknown managed component: "),
                 jh_span(id));
  return "";
}

static void expand_fields(jh_esp_t *e, component_t *item,
                          jb_json_tree_view_t raw,
                          jb_json_tree_view_t catalog) {
  const jb_json_tree_view_t pin = jh_json_field(raw, "pin");
  const bool pinned = pin.tree != NULL;
  const char *path = NULL;
  jb_vector_t keys = {0}, values = {0};
  if (pinned) {
    const bool file = jh_json_field(pin, "file").tree != NULL;
    const bool component = jh_json_field(pin, "component").tree != NULL;
    if (jh_json_type(pin) != JB_JSON_OBJECT || jh_json_count(pin) != 1 ||
        file == component) {
      (void)ESP_FAIL(
          e, jh_span("pin must be {\"file\": path} or {\"component\": id}"));
    } else {
      item->pin = pin_source(e, catalog, pin, &path);
      if (esp_ok(e))
        (void)esp_read_pins(e, path, &keys, &values);
    }
  }
  const char *const fields[] = {"version", "commit", "purl"};
  const char **const output[] = {&item->version, &item->commit, &item->purl};
  for (size_t i = 0; i < COUNTOF(fields) && esp_ok(e); ++i) {
    const char *value = *output[i];
    if (jh_json_field(raw, fields[i]).tree == NULL)
      continue;
    jb_json_span_t key = {0};
    const bool marked = esp_search(e, "\\{([A-Z][A-Z0-9_]*)\\}", jh_span(value),
                                   false, &key, NULL);
    if (marked != pinned) {
      (void)ESP_FAIL(e, jh_span(item->name), jh_span(" "), jh_span(fields[i]),
                     jh_span(marked ? " uses a {KEY} placeholder without a pin"
                                    : " must be derived from its pin"));
      break;
    }
    if (!pinned)
      continue;
    jb_string_t expanded = {0};
    if (!esp_storage(e, jb_string_init(&expanded, jb_heap_allocator())))
      break;
    while (esp_ok(e) && esp_search(e, "\\{([A-Z][A-Z0-9_]*)\\}", jh_span(value),
                                   false, &key, NULL)) {
      const char *replacement = esp_pin_value(&keys, &values, ESP_TEXT(e, key));
      if (replacement[0] == '\0') {
        (void)ESP_FAIL(e, jh_span(item->name),
                       jh_span(" names undefined pin field "), key);
        break;
      }
      if (esp_storage(e, jb_string_append(&expanded, value,
                                          (size_t)(key.data - value) - 1)))
        (void)esp_storage(e, jh_append(&expanded, replacement));
      value = key.data + key.length + 1;
    }
    if (esp_ok(e) && esp_storage(e, jh_append(&expanded, value)))
      *output[i] = ESP_TEXT(e, jh_string_span(&expanded));
    jb_string_destroy(&expanded);
  }
  jh_list_destroy(&values);
  jh_list_destroy(&keys);
}

static component_t inventory_component(jh_esp_t *e, jb_json_tree_view_t raw,
                                       jb_json_tree_view_t catalog) {
  if (jh_json_type(raw) != JB_JSON_OBJECT)
    (void)ESP_FAIL(e, jh_span("component inventory entry must be an object"));
  const jb_json_tree_view_t release = jh_json_field(raw, "release");
  const bool has_release =
      release.tree != NULL && jh_json_type(release) != JB_JSON_NULL;
  component_t item = {.name = member(e, raw, "name", ""),
                      .version = member(e, raw, "version", "unknown"),
                      .type = member(e, raw, "type", "library"),
                      .scope = member(e, raw, "scope", "optional"),
                      .supplier = member(e, raw, "supplier", ""),
                      .purl = member(e, raw, "purl", ""),
                      .commit = member(e, raw, "commit", ""),
                      .notes = member(e, raw, "notes", ""),
                      .upstream = member(e, raw, "upstream", ""),
                      .pin = "",
                      .release = has_release ? member(e, release, "version", "")
                                             : NULL,
                      .release_commit = member(e, release, "commit", ""),
                      .licenses = jh_json_field(raw, "licenses"),
                      .paths = jh_json_field(raw, "paths"),
                      .flags = jh_json_field(raw, "feature_flags")};
  expand_fields(e, &item, raw, catalog);
  return item;
}

static bool metadata_path_list(jh_esp_t *e, jb_json_tree_view_t paths) {
  jb_vector_t names = {0};
  bool valid =
      jh_json_type(paths) == JB_JSON_ARRAY && jh_json_count(paths) != 0;
  if (!esp_list_init(e, &names))
    return false;
  for (size_t i = 0; i < jh_json_count(paths) && valid; ++i) {
    jb_json_span_t path = {0};
    valid = jh_json_string(jh_json_item(paths, i), &path) && path.length != 0 &&
            !jh_list_contains(&names, path) && esp_push(e, &names, path);
  }
  jh_list_destroy(&names);
  return valid ||
         ESP_FAIL(e, jh_span("ESP-IDF tool snapshot has invalid SBOM paths"));
}

static void snapshot_tools(jh_esp_t *e, jb_json_tree_view_t snapshot,
                           jb_vector_t *items, jb_vector_t *names) {
  const jb_json_tree_view_t schema = jh_json_field(snapshot, "schemaVersion");
  jb_json_span_t version_token = {0};
  if (jh_json_type(schema) != JB_JSON_NUMBER ||
      jb_json_tree_text(schema, &version_token) != HAL_OK ||
      !jh_span_equal(version_token, jh_span("2"))) {
    (void)ESP_FAIL(e,
                   jh_span("ESP-IDF tool snapshot has an unsupported schema"));
    return;
  }
  const jb_json_tree_view_t sbom = jh_json_field(snapshot, "sbom");
  const jb_json_tree_view_t paths = jh_json_field(sbom, "paths");
  const char *scope = member(e, sbom, "scope", "");
  if (strcmp(scope, "development") != 0) {
    (void)ESP_FAIL(
        e, jh_span("ESP-IDF tool snapshot SBOM scope must be development"));
    return;
  }
  if (!metadata_path_list(e, paths))
    return;
  jb_vector_t ids = {0};
  (void)esp_list_init(e, &ids);
  static const char *const groups[] = {"binaryTools", "pythonTools"};
  for (size_t n = 0; n < COUNTOF(groups) && esp_ok(e); ++n) {
    const jb_json_tree_view_t defaults = jh_json_field(sbom, groups[n]);
    const jb_json_tree_view_t tools = jh_json_field(snapshot, groups[n]);
    const char *type = member(e, defaults, "type", "");
    const char *purl_type = member(e, defaults, "purlType", "");
    const char *supplier = member(e, defaults, "supplier", "");
    if (type[0] == '\0' ||
        (strcmp(purl_type, "pypi") != 0 && strcmp(purl_type, "generic") != 0) ||
        jh_json_type(tools) != JB_JSON_ARRAY || jh_json_count(tools) == 0) {
      (void)ESP_FAIL(e, jh_span("ESP-IDF tool snapshot has invalid "),
                     jh_span(groups[n]), jh_span(" metadata"));
      break;
    }
    for (size_t i = 0; i < jh_json_count(tools) && esp_ok(e); ++i) {
      const jb_json_tree_view_t tool = jh_json_item(tools, i);
      const char *id = member(e, tool, "name", "");
      const char *version = member(e, tool, "version", "");
      const component_t item = {
          .name = member(e, tool, "displayName", ""),
          .version = version,
          .type = member(e, tool, "type", type),
          .scope = scope,
          .supplier = member(e, tool, "supplier", supplier),
          .purl = ESP_TEXT(e, jh_span("pkg:"), jh_span(purl_type), jh_span("/"),
                           jh_span(id), jh_span("@"), jh_span(version)),
          .commit = "",
          .pin = "",
          .notes = member(e, tool, "notes", ""),
          .upstream = member(e, tool, "upstream", ""),
          .tool_license = member(e, tool, "license", ""),
          .paths = paths};
      if (id[0] == '\0' || version[0] == '\0' || item.name[0] == '\0' ||
          item.type[0] == '\0' || item.supplier[0] == '\0' ||
          item.notes[0] == '\0' || item.upstream[0] == '\0' ||
          item.tool_license[0] == '\0') {
        (void)ESP_FAIL(
            e, jh_span("ESP-IDF tool snapshot has incomplete SBOM metadata"));
      } else if (jh_list_contains(&ids, jh_span(id)) ||
                 jh_list_contains(names, jh_span(item.name))) {
        (void)ESP_FAIL(
            e, jh_span("ESP-IDF tool snapshot repeats tool or component "),
            jh_span(item.name));
      } else {
        (void)esp_push(e, &ids, jh_span(id));
        (void)esp_push(e, names, jh_span(item.name));
        (void)esp_storage(e, jb_vector_append(items, &item, 1));
      }
    }
  }
  jh_list_destroy(&ids);
}

static const char *project_version(jh_esp_t *e, const char *filename) {
  const char *unknown = "unknown";
  const char *path = esp_join(e, e->repo_root, filename);
  jb_file_data_t data = {0};
  if (!esp_is_file(path) || !esp_read(e, path, &data))
    return unknown;
  const char *result = unknown;
  const char *line = (const char *)data.data;
  const char *end = line + data.length;
  while (line < end) {
    const char *next = memchr(line, '\n', (size_t)(end - line));
    if (next == NULL)
      next = end;
    const jb_json_span_t text =
        esp_strip((jb_json_span_t){line, (size_t)(next - line)});
    const char *equal = memchr(text.data, '=', text.length);
    if (equal != NULL &&
        jh_span_equal(
            esp_strip((jb_json_span_t){text.data, (size_t)(equal - text.data)}),
            jh_span("version"))) {
      const jb_json_span_t version = esp_strip((jb_json_span_t){
          equal + 1, (size_t)(text.data + text.length - (equal + 1))});
      if (version.length != 0 &&
          !esp_search(e, "\\s", version, false, NULL, NULL)) {
        result = ESP_TEXT(e, version);
        break;
      }
    }
    line = next == end ? end : next + 1;
  }
  jb_file_release(&data);
  return result;
}

static void metadata(jh_esp_t *e, esp_json_t *json,
                     jb_json_tree_view_t project) {
  const char *name = member(e, project, "name", "");
  const char *version_file = member(e, project, "version_file", "");
  const char *repository = member(e, project, "repository", "");
  const char *identifier = member(e, project, "license", "");
  const char *license_file = member(e, project, "license_file", "");
  if (jh_json_type(project) != JB_JSON_OBJECT || !known(e, identifier)) {
    (void)ESP_FAIL(e, jh_span("project license must be explicitly identified"));
    return;
  }
  const bool has_name = esp_strip(jh_span(name)).length != 0;
  const bool has_version = esp_strip(jh_span(version_file)).length != 0;
  if (!has_name || !has_version || !esp_strip(jh_span(repository)).length) {
    (void)ESP_FAIL(e, jh_span("SBOM project requires a nonempty "),
                   jh_span(!has_name      ? "name"
                           : !has_version ? "version_file"
                                          : "repository"));
    return;
  }
  if (strncmp(identifier, "LicenseRef-", 11) == 0 &&
      (license_file[0] == '\0' ||
       !esp_is_file(esp_join(e, e->repo_root, license_file)))) {
    (void)ESP_FAIL(e, jh_span("project license file is missing: "),
                   jh_span(license_file));
    return;
  }
  esp_json_object(json, "metadata");
  esp_json_array(json, "tools");
  esp_json_object(json, NULL);
  string(json, "vendor", "JaszczurHAL");
  string(json, "name", "jh sbom");
  string(json, "version", "1");
  esp_json_object_end(json);
  esp_json_array_end(json);
  esp_json_object(json, "component");
  string(json, "type", "library");
  string(json, "bom-ref", "pkg:jaszczurhal");
  string(json, "name", name);
  string(json, "version", project_version(e, version_file));
  esp_json_array(json, "licenses");
  license(e, json, identifier);
  esp_json_array_end(json);
  esp_json_array(json, "externalReferences");
  reference(json, "vcs", repository, NULL);
  if (license_file[0] != '\0')
    reference(json, "license", license_file, "repository license text");
  esp_json_array_end(json);
  esp_json_object_end(json);
  esp_json_object_end(json);
}

static void emit_tools(jh_esp_t *e, esp_json_t *json,
                       const jb_vector_t *tools) {
  for (size_t i = 0; i < jb_vector_size(tools) && esp_ok(e); ++i)
    emit_component(e, json, jb_vector_const_at(tools, i));
}

static void components(jh_esp_t *e, esp_json_t *json,
                       jb_json_tree_view_t entries, jb_json_tree_view_t catalog,
                       jb_json_tree_view_t snapshot) {
  if (jh_json_type(entries) != JB_JSON_ARRAY) {
    (void)ESP_FAIL(e, jh_span("components inventory entry must be an array"));
    return;
  }
  jb_vector_t tools = {0}, names = {0};
  if (esp_storage(e, jb_vector_init(&tools, sizeof(component_t),
                                    jb_heap_allocator())) &&
      esp_list_init(e, &names))
    snapshot_tools(e, snapshot, &tools, &names);
  esp_json_array(json, "components");
  bool emitted = false;
  for (size_t i = 0; i < jh_json_count(entries) && esp_ok(e); ++i) {
    const component_t item =
        inventory_component(e, jh_json_item(entries, i), catalog);
    if (jh_list_contains(&names, jh_span(item.name))) {
      (void)ESP_FAIL(e, jh_span("third_party.json repeats ESP-IDF tool "),
                     jh_span(item.name));
      break;
    }
    if (esp_ok(e))
      emit_component(e, json, &item);
    if (!emitted && strcmp(item.name, "ESP-IDF") == 0) {
      emit_tools(e, json, &tools);
      emitted = true;
    }
  }
  if (!emitted)
    emit_tools(e, json, &tools);
  esp_json_array_end(json);
  jh_list_destroy(&names);
  jb_vector_destroy(&tools);
}

static bool format_sbom(jh_esp_t *e, jb_json_span_t compact, jb_string_t *out) {
  jb_json_tree_view_t root = {0}, serial = {0};
  jb_json_tree_t *tree = esp_parse_text(e, compact, &root);
  jb_json_tree_t *id = NULL;
  char digest[65] = {0};
  if (esp_ok(e) && esp_storage(e, jh_json_digest(root, true, digest))) {
    char text[64];
    snprintf(text, sizeof text, "\"urn:uuid:%.8s-%.4s-%.4s-%.4s-%.12s\"",
             digest, digest + 8, digest + 12, digest + 16, digest + 20);
    id = esp_parse_text(e, jh_span(text), &serial);
    if (esp_ok(e) &&
        esp_storage(e,
                    jb_json_tree_set(tree, jh_span("serialNumber"), serial)) &&
        esp_storage(e, jb_json_tree_root(tree, &root))) {
      const jb_json_tree_format_t format = {16 * 1024 * 1024, 2, false, false};
      size_t written = 0;
      if (esp_storage(e, jb_json_tree_format(root, &format, jh_string_sink, out,
                                             &written)))
        (void)esp_storage(e, jh_append(out, "\n"));
    }
  }
  jb_json_tree_destroy(id);
  jb_json_tree_destroy(tree);
  return esp_ok(e);
}

static const char *input_path(jh_cli_t *ctx, jh_option_id_t option,
                              const char *root, const char *fallback) {
  return ctx->args.present[option]
             ? jh_cli_path(ctx, ctx->args.values[option], ctx->base, false)
             : jh_cli_path(ctx, fallback, root, false);
}

int jh_cli_sbom(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_root, "sbom requires --root"))
    return 0;
  const char *root = jh_cli_checkout(ctx);
  const char *input =
      input_path(ctx, opt_inventory, root, "security/third_party.json");
  const char *snapshot_file =
      input_path(ctx, opt_esp_tools, root, "security/esp_idf_tools.json");
  const char *output =
      input_path(ctx, opt_output, root, "security/sbom.cdx.json");
  const jh_esp_options_t options = {.base = ctx->base};
  jh_esp_t e = {
      .options = &options, .failure = &ctx->failure, .repo_root = root};
  if (!esp_list_init(&e, &e.strings))
    return 0;
  jb_json_tree_view_t inventory = {0}, snapshot = {0}, catalog = {0};
  jb_json_tree_t *inventory_tree = esp_load_json(&e, input, true, &inventory);
  jb_json_tree_t *snapshot_tree =
      esp_load_json(&e, snapshot_file, true, &snapshot);
  const char *catalog_file =
      esp_join(&e, root, "config/tooling/managed_components.json");
  jb_json_tree_t *catalog_tree =
      esp_load_json(&e, catalog_file, true, &catalog);
  esp_json_t json = {0};
  jb_string_t result = {0};
  bool changed = false, current = true;
  if (esp_ok(&e) && esp_json_begin(&e, &json)) {
    string(&json, "bomFormat", "CycloneDX");
    string(&json, "specVersion", "1.5");
    esp_json_u64(&json, "version", 1);
    metadata(&e, &json, jh_json_field(inventory, "project"));
    if (esp_ok(&e))
      components(&e, &json, jh_json_field(inventory, "components"), catalog,
                 snapshot);
    esp_json_end(&json);
    if (esp_storage(&e, json.status) &&
        esp_storage(&e, jb_string_init(&result, jb_heap_allocator())) &&
        format_sbom(&e, jh_string_span(&json.text), &result)) {
      if (ctx->args.present[opt_check]) {
        (void)jh_cli_ok(ctx, jh_check_generated(output, jh_string_span(&result),
                                                120, jh_span("generated SBOM"),
                                                &current, &ctx->failure));
        (void)jh_cli_require(ctx, current ? HAL_OK : HAL_ECONFIG, 1,
                             "run jh sbom to refresh the generated inventory");
      } else if ((ctx->args.present[opt_output] ||
                  jh_cli_ok(ctx, jh_generated_destination(
                                     root, "security/sbom.cdx.json",
                                     &ctx->failure))) &&
                 jh_cli_ok(ctx, jb_fs_mkdir(esp_parent(&e, output), true))) {
        (void)jh_cli_ok(ctx, jh_write_generated(output, jh_string_span(&result),
                                                &changed, &ctx->failure));
      }
    }
  }
  if (esp_ok(&e) && ctx->json) {
    jh_result_begin(ctx, 128 + 6 * strlen(output), 8);
    jh_result_text(ctx, "command", "sbom");
    jh_result_text(ctx, "status", "HAL_OK");
    jh_result_text(ctx, "output", output);
    jh_result_boolean(ctx, "changed", changed);
    (void)jh_result_finish(ctx);
  } else if (esp_ok(&e)) {
    const char *action = ctx->args.present[opt_check] ? "Verified " : "Wrote ";
    (void)jh_cli_stdout(
        ctx, jh_cli_join(ctx, JH_PARTS(jh_span(action), jh_span(output),
                                       jh_span("\n"))));
  }
  jb_string_destroy(&result);
  jb_string_destroy(&json.text);
  jb_vector_destroy(&json.workspace);
  jb_json_tree_destroy(catalog_tree);
  jb_json_tree_destroy(snapshot_tree);
  jb_json_tree_destroy(inventory_tree);
  jh_list_destroy(&e.strings);
  return 0;
}
