#include "jh_build_support.h"
#include "jh_config_expression.h"
#include "jh_ide_vscode.h"
#include "jh_json_check.h"
#include <string.h>

static bool equals(jb_json_tree_view_t item, const char *key,
                   const char *expected) {
  jb_json_span_t text = {0};
  return jh_json_string(jh_json_field(item, key), &text) &&
         jh_span_equal(text, jh_span(expected));
}

bool jh_ide_applicable_board(jb_json_tree_view_t board, const char *target) {
  const jb_json_tree_view_t ids = jh_json_field(board, "compatibleTargets");
  for (size_t i = 0; i < jh_json_count(ids); ++i) {
    jb_json_span_t id = {0};
    if (jh_json_string(jh_json_item(ids, i), &id) &&
        jh_span_equal(id, jh_span(target)))
      return true;
  }
  return false;
}

static void board_options(jh_vscode_t *ide, esp_json_t *json,
                          const char **selected, bool library) {
  jh_esp_t *e = &ide->env;
  const jh_board_registry_t *registry = &ide->registry->boards;
  for (int pass = 0; pass < (library ? 1 : 2); ++pass) {
    for (size_t i = 0; i < jb_vector_size(&registry->targets); ++i) {
      const jh_board_descriptor_t *target =
          jb_vector_const_at(&registry->targets, i);
      const char *id = jb_string_data(&target->id);
      const bool skeleton = equals(target->root, "status", "skeleton");
      const jb_json_span_t provider =
          jh_build_descriptor_text(target->root, "build", "provider");
      const bool host = jh_span_equal(provider, jh_span("host"));
      if (library ? !host && !jh_build_library_provider(provider)
                  : skeleton != (pass == 1) || host)
        continue;
      for (size_t k = 0; k < jb_vector_size(&registry->boards); ++k) {
        const jh_board_descriptor_t *board =
            jb_vector_const_at(&registry->boards, k);
        if (!jh_ide_applicable_board(board->root, id))
          continue;
        const char *name = jb_string_data(&board->id);
        const char *display = jh_ide_field(e, board->root, "displayName");
        const char *suffix =
            library    ? (equals(board->root, "status", "experimental")
                              ? " (experimental)"
                              : "")
            : skeleton ? " (skeleton)"
                       : "";
        const char *option = ESP_TEXT(
            e, jh_span(id), jh_span(":"), jh_span(name), jh_span(" - "),
            jh_span(*display == '\0' ? name : display), jh_span(suffix));
        esp_json_string(json, NULL, jh_span(option));
        if (strcmp(ide->target, id) == 0 && strcmp(ide->board, name) == 0)
          *selected = option;
      }
    }
  }
}

void jh_ide_picker(jh_vscode_t *ide, esp_json_t *json, bool library) {
  jh_esp_t *e = &ide->env;
  const bool tree = ide->assemblies.tree != NULL;
  const char *selected = NULL;
  esp_json_object(json, NULL);
  esp_json_string(
      json, "id",
      jh_span(library ? "libraryBoardSelection" : "boardSelection"));
  esp_json_string(json, "description",
                  jh_span(library ? "JaszczurHAL library target/board"
                          : tree  ? "Select an assembly of device_tree.json"
                                  : "Select a target architecture and board"));
  esp_json_string(json, "type", jh_span("pickString"));
  esp_json_array(json, "options");
  if (tree) {
    for (size_t i = 0; i < jh_json_count(ide->assemblies); ++i) {
      const jb_json_tree_view_t item = jh_json_item(ide->assemblies, i);
      const char *name = jh_ide_field(e, item, "name");
      const char *option =
          ESP_TEXT(e, jh_span(name), jh_span(" - "),
                   jh_span(jh_ide_field(e, item, "target")), jh_span("/"),
                   jh_span(jh_ide_field(e, item, "board")));
      esp_json_string(json, NULL, jh_span(option));
      if (strcmp(name, ide->assembly) == 0)
        selected = option;
    }
  } else {
    board_options(ide, json, &selected, library);
  }
  esp_json_array_end(json);
  if (selected == NULL)
    (void)ESP_FAIL(e, jh_span("selected project board or assembly is missing"));
  else
    esp_json_string(json, "default", jh_span(selected));
  esp_json_object_end(json);
}

static const char *task_detail(jh_vscode_t *ide, jb_json_tree_view_t item) {
  jh_esp_t *e = &ide->env;
  const char *label = jh_ide_field(e, item, "label");
  const char *detail = jh_ide_field(e, item, "detail");
  if (strcmp(label, "Project: Clear USB Identity") == 0 &&
      *ide->usb_product != '\0')
    return ESP_TEXT(e,
                    jh_span("Replace the installed application with neutral "
                            "firmware after verifying the "),
                    jh_span(ide->usb_product),
                    jh_span(" USB device identity."));
  if (ide->assemblies.tree != NULL &&
      strncmp(label, "Project: Select board", 21) == 0) {
    const bool gui = strcmp(label, "Project: Select board (GUI)") == 0;
    return ESP_TEXT(e,
                    jh_span("Choose an assembly of device_tree.json (it fixes "
                            "target and board) "),
                    jh_span(gui ? "from the VS Code menu."
                                : "in the interactive selector."));
  }
  const char *point = strstr(detail, " firmware");
  if (*ide->module != '\0' && point != NULL &&
      (strncmp(detail, "Build", 5) == 0 || strncmp(detail, "Upload", 6) == 0 ||
       strncmp(detail, "RP2040 only: build", 18) == 0))
    return ESP_TEXT(e, ((jb_json_span_t){detail, (size_t)(point - detail)}),
                    jh_span(" the "), jh_span(ide->module), jh_span(point));
  return detail;
}

/* Reconstruct only a reference to an existing masked prompt. Copying the
 * old task's environment could expose literal passwords in files or JSON. */
static void ota_options(jh_vscode_t *ide, esp_json_t *json,
                        jb_json_tree_view_t current, const char *label) {
  const jb_json_tree_view_t ota = jh_json_field(ide->manifest, "ota");
  const char *name = jh_ide_field(&ide->env, ota, "passwordEnv");
  if (!jh_config_identifier(jh_span(name)))
    return;
  const jb_json_tree_view_t tasks = jh_json_field(current, "tasks");
  jb_json_tree_view_t env = {0};
  for (size_t i = 0; i < jh_json_count(tasks); ++i) {
    const jb_json_tree_view_t task = jh_json_item(tasks, i);
    if (equals(task, "label", label)) {
      env = jh_json_field(jh_json_field(task, "options"), "env");
      break;
    }
  }
  const jb_json_tree_view_t inputs = jh_json_field(current, "inputs");
  for (size_t i = 0; env.tree && i < jh_json_count(inputs); ++i) {
    const jb_json_tree_view_t input = jh_json_item(inputs, i);
    bool masked = false;
    if (!equals(input, "type", "promptString") ||
        jb_json_tree_get_bool(jh_json_field(input, "password"), &masked) !=
            HAL_OK ||
        !masked)
      continue;
    const char *id = jh_ide_field(&ide->env, input, "id");
    if (!*id || strpbrk(id, "${}"))
      continue;
    const char *reference =
        ESP_TEXT(&ide->env, jh_span("${input:"), jh_span(id), jh_span("}"));
    if (!equals(env, name, reference))
      continue;
    esp_json_object(json, "options");
    esp_json_object(json, "env");
    esp_json_string(json, name, jh_span(reference));
    esp_json_object_end(json);
    esp_json_object_end(json);
    break;
  }
}

static void template_task(jh_vscode_t *ide, esp_json_t *json,
                          jb_json_tree_view_t task,
                          jb_json_tree_view_t current) {
  const char *detail = task_detail(ide, task);
  esp_json_object(json, NULL);
  for (size_t i = 0; i < jh_json_count(task); ++i) {
    const jb_json_tree_view_t item = jh_json_item(task, i);
    jb_json_span_t name = {0};
    if (jb_json_tree_key(item, &name) == HAL_OK &&
        jh_span_equal(name, jh_span("detail")))
      esp_json_string(json, "detail", jh_span(detail));
    else
      jh_ide_member(json, item);
  }
  const char *label = "Project: Upload (OTA)";
  if (equals(task, "label", label))
    ota_options(ide, json, current, label);
  esp_json_object_end(json);
}

static void add_task(esp_json_t *json, const char *label, const char *detail,
                     const char *action, const char *assembly,
                     const char *variant, bool grouped, bool compiler) {
  esp_json_object(json, NULL);
  esp_json_string(json, "label", jh_span(label));
  esp_json_string(json, "detail", jh_span(detail));
  esp_json_string(json, "type", jh_span("shell"));
  esp_json_string(json, "command", jh_span(JH_VSCODE_COMMAND));
  esp_json_object(json, "windows");
  esp_json_string(json, "command", jh_span(JH_VSCODE_COMMAND_WIN));
  esp_json_object_end(json);
  esp_json_array(json, "args");
  esp_json_string(json, NULL, jh_span(action));
  esp_json_string(json, NULL, jh_span("--project"));
  esp_json_string(json, NULL, jh_span(JH_VSCODE_FOLDER));
  if (*assembly != '\0') {
    esp_json_string(json, NULL, jh_span("--assembly"));
    esp_json_string(json, NULL, jh_span(assembly));
  }
  if (*variant != '\0') {
    esp_json_string(json, NULL, jh_span("--variant"));
    esp_json_string(json, NULL, jh_span(variant));
  }
  esp_json_array_end(json);
  if (grouped)
    esp_json_string(json, "group", jh_span("build"));
  if (*assembly != '\0') {
    esp_json_key(json, "hide");
    if (json->status == HAL_OK)
      json->status = jb_json_writer_bool(&json->writer, true);
  }
  if (compiler)
    esp_json_string(json, "problemMatcher", jh_span("$gcc"));
  else {
    esp_json_array(json, "problemMatcher");
    esp_json_array_end(json);
  }
  esp_json_object_end(json);
}

/* The tasks each declared variant gets; their labels start with label. */
static const struct {
  const char *action, *label, *detail;
} variant_choices[] = {
    {"build", "Project: Build variant: ", "Build "},
    {"upload", "Project: Upload variant: ", "Build and upload "},
    {"refresh-intellisense", "Project: Refresh IntelliSense variant: ",
     "Update IntelliSense data for "}};

static void variant_tasks(jh_vscode_t *ide, esp_json_t *json) {
  jh_esp_t *e = &ide->env;
  for (size_t i = 0; i < jb_vector_size(&ide->declarations.variants); ++i) {
    const jh_config_variant_t *variant =
        jb_vector_const_at(&ide->declarations.variants, i);
    for (size_t k = 0; k < COUNTOF(variant_choices); ++k) {
      const char *label = ESP_TEXT(e, jh_span(variant_choices[k].label),
                                   jh_string_span(&variant->id));
      const char *detail =
          ESP_TEXT(e, jh_span(variant_choices[k].detail), jh_span("the "),
                   jh_string_span(&variant->id), jh_span(" variant: "),
                   jh_string_span(&variant->description), jh_span("."));
      add_task(json, label, detail, variant_choices[k].action, "",
               jb_string_data(&variant->id), k == 0, k < 2);
    }
  }
}

const char *jh_ide_debug_task(jh_esp_t *e, const example_build_t *build) {
  return ESP_TEXT(e, jh_span(JH_VSCODE_DEBUG_TASK " "),
                  jh_span(build->assembly),
                  jh_span(*build->variant == '\0' ? "" : " variant: "),
                  jh_span(build->variant));
}

static void debug_tasks(jh_vscode_t *ide, esp_json_t *json) {
  jh_esp_t *e = &ide->env;
  esp_json_tree(json, NULL, ide->tree_check);
  for (size_t i = 0; i < jb_vector_size(&ide->builds); ++i) {
    const example_build_t *build = jb_vector_const_at(&ide->builds, i);
    if (jh_ide_debug_profile(ide, build->target).tree == NULL)
      continue;
    const bool variant = *build->variant != '\0';
    const char *detail =
        ESP_TEXT(e, jh_span("Build the "), jh_span(build->assembly),
                 jh_span(variant ? " assembly, variant " : " assembly"),
                 jh_span(build->variant), jh_span(variant ? "," : ""),
                 jh_span(" with debug settings for its debug profile."));
    add_task(json, jh_ide_debug_task(e, build), detail, "build-debug",
             build->assembly, build->variant, false, true);
  }
}

static size_t task_template_index(jh_vscode_t *ide, const char *label) {
  const size_t count = jh_json_count(ide->task_template);
  for (size_t i = 0; i < count; ++i) {
    const jb_json_tree_view_t item = jh_json_item(ide->task_template, i);
    if (equals(item, "label", label))
      return i;
  }
  return count;
}

bool jh_ide_validate_task_aliases(jh_vscode_t *ide) {
  const jb_json_tree_view_t aliases = ide->task_aliases;
  jh_esp_t *e = &ide->env;
  if (aliases.tree == NULL)
    return true;
  if (jh_json_type(aliases) != JB_JSON_OBJECT)
    return ESP_FAIL(e, jh_span("vscode_task_aliases.json must be an object"));
  const size_t count = jh_json_count(ide->task_template);
  for (size_t i = 0; i < jh_json_count(aliases); ++i) {
    const jb_json_tree_view_t item = jh_json_item(aliases, i);
    jb_json_span_t old = {0}, current = {0};
    if (jb_json_tree_key(item, &old) != HAL_OK || !old.length ||
        !jh_json_string(item, &current) || !current.length ||
        task_template_index(ide, ESP_TEXT(e, old)) != count ||
        task_template_index(ide, ESP_TEXT(e, current)) == count)
      return ESP_FAIL(e, jh_span("invalid VS Code task alias for "), old);
  }
  return esp_ok(e);
}

static bool alias_of(jh_vscode_t *ide, jb_json_tree_view_t reference,
                     jb_json_span_t *replacement) {
  jb_json_span_t label = {0};
  jb_json_tree_view_t alias = {0};
  return jh_json_string(reference, &label) &&
         jb_json_tree_find(ide->task_aliases, label, &alias) == HAL_OK &&
         jh_json_string(alias, replacement);
}

/* A task reference: a label, or an identifier object with a "task" label. */
static void copy_reference(jh_vscode_t *ide, esp_json_t *json, const char *key,
                           jb_json_tree_view_t reference) {
  jb_json_span_t replacement = {0};
  if (alias_of(ide, reference, &replacement)) {
    esp_json_string(json, key, replacement);
    return;
  }
  if (jh_json_type(reference) != JB_JSON_OBJECT) {
    esp_json_tree(json, key, reference);
    return;
  }
  esp_json_object(json, key);
  for (size_t i = 0; i < jh_json_count(reference); ++i) {
    const jb_json_tree_view_t item = jh_json_item(reference, i);
    jb_json_span_t name = {0};
    (void)jb_json_tree_key(item, &name);
    if (jh_span_equal(name, jh_span("task")) &&
        alias_of(ide, item, &replacement))
      esp_json_string(json, "task", replacement);
    else
      jh_ide_member(json, item);
  }
  esp_json_object_end(json);
}

static const char *reference_key(jb_json_span_t name, bool launch) {
  static const char *const task_keys[] = {"dependsOn"};
  static const char *const launch_keys[] = {"preLaunchTask", "postDebugTask"};
  const char *const *keys = launch ? launch_keys : task_keys;
  const size_t count = launch ? COUNTOF(launch_keys) : COUNTOF(task_keys);
  for (size_t i = 0; i < count; ++i)
    if (jh_span_equal(name, jh_span(keys[i])))
      return keys[i];
  return NULL;
}

static const char *platform_key(jb_json_span_t name) {
  static const char *const platforms[] = {"windows", "linux", "osx"};
  for (size_t i = 0; i < COUNTOF(platforms); ++i)
    if (jh_span_equal(name, jh_span(platforms[i])))
      return platforms[i];
  return NULL;
}

/* object with its task references, also those of its platform overrides,
 * following the aliases. */
static void copy_references(jh_vscode_t *ide, esp_json_t *json, const char *key,
                            jb_json_tree_view_t object, bool launch) {
  esp_json_object(json, key);
  for (size_t i = 0; i < jh_json_count(object); ++i) {
    const jb_json_tree_view_t item = jh_json_item(object, i);
    jb_json_span_t name = {0};
    (void)jb_json_tree_key(item, &name);
    const char *reference = reference_key(name, launch);
    const char *platform = platform_key(name);
    if (reference != NULL && jh_json_type(item) == JB_JSON_ARRAY) {
      esp_json_array(json, reference);
      for (size_t j = 0; j < jh_json_count(item); ++j)
        copy_reference(ide, json, NULL, jh_json_item(item, j));
      esp_json_array_end(json);
    } else if (reference != NULL) {
      copy_reference(ide, json, reference, item);
    } else if (platform != NULL && jh_json_type(item) == JB_JSON_OBJECT) {
      copy_references(ide, json, platform, item, launch);
    } else {
      jh_ide_member(json, item);
    }
  }
  esp_json_object_end(json);
}

void jh_ide_copy_task_references(jh_vscode_t *ide, esp_json_t *json,
                                 jb_json_tree_view_t object, bool launch) {
  if (jh_json_count(ide->task_aliases) == 0 ||
      jh_json_type(object) != JB_JSON_OBJECT)
    esp_json_tree(json, NULL, object);
  else
    copy_references(ide, json, NULL, object, launch);
}

/* A task of a generated kind, whatever its command: sync replaces it, or
 * drops it when this run no longer generates it, instead of keeping a copy
 * next to the new one. sync-board-picker applies the same label rule to its
 * device tree tasks. */
static bool assembly_task(jh_vscode_t *ide, const char *label) {
  const char *check = jh_ide_field(&ide->env, ide->tree_check, "label");
  return (*check != '\0' && strcmp(label, check) == 0) ||
         strncmp(label, JH_VSCODE_DEBUG_TASK " ",
                 strlen(JH_VSCODE_DEBUG_TASK " ")) == 0;
}

static bool managed_generated_task(jh_vscode_t *ide, const char *label) {
  if (assembly_task(ide, label))
    return true;
  for (size_t i = 0; i < COUNTOF(variant_choices); ++i)
    if (strncmp(label, variant_choices[i].label,
                strlen(variant_choices[i].label)) == 0)
      return true;
  return false;
}

/* Folder open owns individual fields of the picker and its task. Replace
 * those fields as whole values, leaving extension keys in their positions. */
static void update_item(esp_json_t *json, jb_json_tree_view_t old,
                        jb_json_tree_view_t desired) {
  esp_json_object(json, NULL);
  for (size_t i = 0; i < jh_json_count(old); ++i) {
    const jb_json_tree_view_t item = jh_json_item(old, i);
    jb_json_tree_view_t value = {0};
    jh_ide_member(json, jb_json_tree_find(desired, jh_json_key(item), &value) ==
                                HAL_OK
                            ? value
                            : item);
  }
  for (size_t i = 0; i < jh_json_count(desired); ++i) {
    const jb_json_tree_view_t item = jh_json_item(desired, i);
    jb_json_tree_view_t value = {0};
    if (jb_json_tree_find(old, jh_json_key(item), &value) != HAL_OK)
      jh_ide_member(json, item);
  }
  esp_json_object_end(json);
}

static bool current_assembly_tasks(jh_vscode_t *ide, jb_json_tree_view_t tasks,
                                   jb_json_tree_view_t desired) {
  size_t next = 0;
  for (size_t i = 0; i < jh_json_count(tasks); ++i) {
    const jb_json_tree_view_t item = jh_json_item(tasks, i);
    if (assembly_task(ide, jh_ide_field(&ide->env, item, "label")) &&
        (next == jh_json_count(desired) ||
         !esp_tree_equal(&ide->env, item, jh_json_item(desired, next++))))
      return false;
  }
  return next == jh_json_count(desired);
}

static void update_list(jh_vscode_t *ide, esp_json_t *json,
                        jb_json_tree_view_t current, const char *field,
                        const char *key, jb_json_tree_view_t desired,
                        jb_json_tree_view_t generated) {
  jh_esp_t *e = &ide->env;
  const jb_json_tree_view_t list = jh_json_field(current, field);
  const char *id = jh_ide_field(e, desired, key);
  const bool replace =
      generated.tree && !current_assembly_tasks(ide, list, generated);
  bool found = false;
  esp_json_array(json, field);
  for (size_t i = 0; i < jh_json_count(list); ++i) {
    const jb_json_tree_view_t item = jh_json_item(list, i);
    if (equals(item, key, id)) {
      if (found) {
        (void)ESP_FAIL(e, jh_span("tasks.json contains duplicate '"),
                       jh_span(id), jh_span("' "), jh_span(field));
        break;
      }
      update_item(json, item, desired);
      found = true;
    } else if (!replace || !assembly_task(ide, jh_ide_field(e, item, "label")))
      esp_json_tree(json, NULL, item);
  }
  if (!found)
    esp_json_tree(json, NULL, desired);
  if (replace)
    for (size_t i = 0; i < jh_json_count(generated); ++i)
      esp_json_tree(json, NULL, jh_json_item(generated, i));
  esp_json_array_end(json);
}

static void sync_picker(jh_vscode_t *ide, esp_json_t *json,
                        jb_json_tree_view_t current) {
  jh_esp_t *e = &ide->env;
  const size_t index = task_template_index(ide, "Project: Sync board picker");
  if (index == jh_json_count(ide->task_template)) {
    (void)ESP_FAIL(e, jh_span("missing sync-board-picker task template"));
    return;
  }
  esp_json_t defaults = {0};
  if (esp_json_begin(e, &defaults)) {
    esp_json_array(&defaults, "inputs");
    jh_ide_picker(ide, &defaults, false);
    esp_json_array_end(&defaults);
    esp_json_array(&defaults, "tasks");
    if (ide->assemblies.tree)
      debug_tasks(ide, &defaults);
    esp_json_array_end(&defaults);
  }
  esp_json_end(&defaults);
  jb_json_tree_view_t view = {0};
  jb_json_tree_t *tree =
      esp_storage(e, defaults.status)
          ? esp_parse_text(e, jh_string_span(&defaults.text), &view)
          : NULL;
  if (tree) {
    update_list(ide, json, current, "inputs", "id",
                jh_json_item(jh_json_field(view, "inputs"), 0),
                (jb_json_tree_view_t){0});
    update_list(ide, json, current, "tasks", "label",
                jh_json_item(ide->task_template, index),
                jh_json_field(view, "tasks"));
  }
  jb_json_tree_destroy(tree);
  jb_string_destroy(&defaults.text);
}

static void user_tasks(jh_vscode_t *ide, esp_json_t *json,
                       jb_json_tree_view_t tasks, size_t position) {
  const jb_json_tree_view_t extra = jh_json_field(ide->project_files, "task");
  if (extra.tree && position < jh_json_count(ide->task_template) &&
      equals(jh_json_item(ide->task_template, position), "label",
             jh_ide_field(&ide->env, ide->project_files, "after")))
    esp_json_tree(json, NULL, extra);
  const size_t last = jh_json_count(ide->task_template);
  size_t anchor = last;
  for (size_t i = 0; i < jh_json_count(tasks); ++i) {
    const jb_json_tree_view_t task = jh_json_item(tasks, i);
    const char *label = jh_ide_field(&ide->env, task, "label");
    if (extra.tree && equals(extra, "label", label))
      continue;
    const char *renamed = jh_ide_field(&ide->env, ide->task_aliases, label);
    const size_t index = task_template_index(ide, *renamed ? renamed : label);
    if (index != last || managed_generated_task(ide, label))
      anchor = index;
    else if (anchor == position) {
      jh_ide_copy_task_references(ide, json, task, false);
    }
  }
}

void jh_ide_tasks(jh_vscode_t *ide, esp_json_t *json,
                  jb_json_tree_view_t current) {
  if (ide->picker_only) {
    sync_picker(ide, json, current);
    return;
  }
  esp_json_string(json, "version", jh_span("2.0.0"));
  esp_json_array(json, "inputs");
  jh_ide_picker(ide, json, false);
  const jb_json_tree_view_t inputs = jh_json_field(current, "inputs");
  for (size_t i = 0; i < jh_json_count(inputs); ++i)
    if (!equals(jh_json_item(inputs, i), "id", "boardSelection"))
      esp_json_tree(json, NULL, jh_json_item(inputs, i));
  esp_json_array_end(json);
  esp_json_array(json, "tasks");
  const jb_json_tree_view_t tasks = jh_json_field(current, "tasks");
  const size_t managed = jh_json_count(ide->task_template);
  for (size_t i = 0; i < managed; ++i) {
    template_task(ide, json, jh_json_item(ide->task_template, i), current);
    user_tasks(ide, json, tasks, i);
  }
  variant_tasks(ide, json);
  if (ide->assemblies.tree != NULL)
    debug_tasks(ide, json);
  user_tasks(ide, json, tasks, managed);
  esp_json_array_end(json);
  for (size_t i = 0; i < jh_json_count(current); ++i) {
    const jb_json_tree_view_t item = jh_json_item(current, i);
    jb_json_span_t key = {0};
    if (jb_json_tree_key(item, &key) == HAL_OK &&
        !jh_span_equal(key, jh_span("version")) &&
        !jh_span_equal(key, jh_span("inputs")) &&
        !jh_span_equal(key, jh_span("tasks")))
      jh_ide_member(json, item);
  }
}
