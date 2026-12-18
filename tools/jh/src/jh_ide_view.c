#include "jh_compile_internal.h"
#include "jh_ide_vscode.h"
#include <string.h>

static const char *workspace_hal(jh_vscode_t *ide) {
  jh_esp_t *e = &ide->env;
  if (esp_absolute(ide->hal_relative))
    return ide->hal_relative;
  return strcmp(ide->hal_relative, ".") == 0
             ? JH_VSCODE_FOLDER
             : ESP_TEXT(e, jh_span(JH_VSCODE_FOLDER "/"),
                        jh_span(ide->hal_relative));
}

static const char *workspace_path(jh_vscode_t *ide, const char *value,
                                  const char *build) {
  struct {
    const char *key, *replacement;
  } const variables[] = {{"${project}", JH_VSCODE_FOLDER},
                         {"${projectDir}", JH_VSCODE_FOLDER},
                         {"${jhRoot}", workspace_hal(ide)},
                         {"${buildDir}", build}};
  jh_esp_t *e = &ide->env;
  jb_string_t text = {0};
  hal_status_t status = jb_string_init(&text, jb_heap_allocator());
  const char *cursor = value;
  while (status == HAL_OK && *cursor != '\0') {
    const size_t size = strcspn(cursor, "${\\");
    if (size != 0) {
      status = jb_string_append(&text, cursor, size);
      cursor += size;
      continue;
    }
    bool replaced = false;
    for (size_t i = 0; i < COUNTOF(variables); ++i) {
      const size_t key = strlen(variables[i].key);
      if (variables[i].replacement != NULL &&
          strncmp(cursor, variables[i].key, key) == 0) {
        status = jh_append(&text, variables[i].replacement);
        cursor += key;
        replaced = true;
        break;
      }
    }
    if (!replaced) {
      const char byte = *cursor == '\\' ? '/' : *cursor;
      status = jb_string_append(&text, &byte, 1);
      ++cursor;
    }
  }
  const char *result =
      esp_storage(e, status) ? ESP_TEXT(e, jh_string_span(&text)) : "";
  jb_string_destroy(&text);
  return result;
}

static const char *build_dir(jh_vscode_t *ide, const char *target,
                             const char *assembly, const char *variant) {
  jh_esp_t *e = &ide->env;
  const jb_json_tree_view_t profiles =
      jh_json_field(ide->manifest, "targetProfiles");
  const jb_json_tree_view_t profile = jh_json_field(profiles, target);
  const char *value = ide->picker_only && !*assembly
                          ? ""
                          : jh_ide_field(e, profile, "buildDir");
  if (ide->picker_only && *assembly &&
      jh_json_field(profile, "buildDir").tree &&
      jh_json_type(jh_json_field(profile, "buildDir")) != JB_JSON_NULL &&
      jh_json_type(jh_json_field(profile, "buildDir")) != JB_JSON_STRING)
    (void)ESP_FAIL(e, jh_span("manifest buildDir must be a string"));
  if (*value == '\0')
    value = jh_ide_field(e, ide->manifest, "buildDir");
  const char *base =
      workspace_path(ide, *value == '\0' ? "${project}/.build" : value, NULL);
  if (*assembly != '\0')
    base = ESP_TEXT(e, jh_span(base), jh_span("/"), jh_span(target),
                    jh_span("/"), jh_span(assembly));
  return *variant == '\0' ? base
                          : ESP_TEXT(e, jh_span(base), jh_span("/variants/"),
                                     jh_span(variant));
}

static const char *artifact(jh_vscode_t *ide, const char *name,
                            const char *fallback, const char *target,
                            const char *assembly, const char *variant) {
  const jb_json_tree_view_t profiles =
      jh_json_field(ide->manifest, "targetProfiles");
  const jb_json_tree_view_t profile = jh_json_field(profiles, target);
  jb_json_tree_view_t value =
      jh_json_field(jh_json_field(profile, "artifacts"), name);
  if (ide->picker_only || value.tree == NULL)
    value = jh_json_field(jh_json_field(ide->manifest, "artifacts"), name);
  jb_json_span_t path = {0};
  const char *resolved = jh_json_string(value, &path) && path.length != 0
                             ? ESP_TEXT(&ide->env, path)
                             : fallback;
  return workspace_path(ide, resolved,
                        build_dir(ide, target, assembly, variant));
}

jb_json_tree_view_t jh_ide_debug_profile(jh_vscode_t *ide, const char *target) {
  const struct {
    const char *target, *device;
  } probes[] = {{"rp2040", "RP2040"},
                {"rp2350-arm", "RP2350"},
                {"stm32g474", "STM32G474RE"}};
  for (size_t i = 0; i < COUNTOF(probes); ++i) {
    if (strcmp(target, probes[i].target) != 0)
      continue;
    for (size_t j = 0; j < jh_json_count(ide->launch_template); ++j) {
      const jb_json_tree_view_t profile = jh_json_item(ide->launch_template, j);
      if (strcmp(jh_ide_field(&ide->env, profile, "device"),
                 probes[i].device) == 0)
        return profile;
    }
    break;
  }
  return (jb_json_tree_view_t){0};
}

static void debug_profile(jh_vscode_t *ide, esp_json_t *json,
                          jb_json_tree_view_t profile,
                          const example_build_t *build) {
  jh_esp_t *e = &ide->env;
  const char *name = NULL;
  const char *task = JH_VSCODE_DEBUG_TASK;
  const char *target = ide->target, *assembly = "", *variant = "";
  if (build != NULL) {
    target = build->target;
    assembly = build->assembly;
    variant = build->variant;
    const char *suffix = strchr(jh_ide_field(e, profile, "name"), '(');
    if (suffix == NULL)
      suffix =
          ESP_TEXT(e, jh_span("("), jh_span(jh_ide_field(e, profile, "device")),
                   jh_span(")"));
    name = ESP_TEXT(e, jh_span(JH_VSCODE_DEBUG_PROFILE), jh_span(assembly),
                    jh_span(*variant == '\0' ? "" : " variant: "),
                    jh_span(variant), jh_span(" "), jh_span(suffix));
    task = jh_ide_debug_task(e, build);
  }
  const char *executable = artifact(ide, "elf", "${buildDir}/firmware.elf",
                                    target, assembly, variant);
  esp_json_object(json, NULL);
  for (size_t i = 0; i < jh_json_count(profile); ++i) {
    const jb_json_tree_view_t item = jh_json_item(profile, i);
    jb_json_span_t key = {0};
    (void)jb_json_tree_key(item, &key);
    if (name != NULL && jh_span_equal(key, jh_span("name")))
      esp_json_string(json, "name", jh_span(name));
    else if (jh_span_equal(key, jh_span("executable")))
      esp_json_string(json, "executable", jh_span(executable));
    else if (jh_span_equal(key, jh_span("preLaunchTask")))
      esp_json_string(json, "preLaunchTask", jh_span(task));
    else
      jh_ide_member(json, item);
  }
  esp_json_object_end(json);
}

static bool managed_profile(jh_vscode_t *ide, jb_json_tree_view_t profile) {
  const char *name = jh_ide_field(&ide->env, profile, "name");
  static const char *const legacy[] = {"Debug: RP2040 (Pico/Pico W/Zero/Plus)",
                                       "Debug: RP2350 (Pico 2/Pico 2W)",
                                       "Debug: Attach RP2040 (no upload)",
                                       "Debug: Attach RP2350 (no upload)",
                                       "Debug: Attach RP2040 (bez uploadu)",
                                       "Debug: Attach RP2350 (bez uploadu)"};
  if (strncmp(name, JH_VSCODE_DEBUG_PROFILE, strlen(JH_VSCODE_DEBUG_PROFILE)) ==
      0)
    return true;
  for (size_t i = 0; i < COUNTOF(legacy); ++i)
    if (strcmp(name, legacy[i]) == 0)
      return true;
  return false;
}

void jh_ide_launch(jh_vscode_t *ide, esp_json_t *json,
                   jb_json_tree_view_t current) {
  if (ide->picker_only) {
    const jb_json_tree_view_t artifacts =
        jh_json_field(ide->manifest, "artifacts");
    const jb_json_tree_view_t build = jh_json_field(ide->manifest, "buildDir");
    const jb_json_tree_view_t elf = jh_json_field(artifacts, "elf");
    if ((jh_json_type(artifacts) != JB_JSON_NULL &&
         jh_json_type(artifacts) != JB_JSON_OBJECT) ||
        (jh_json_type(build) != JB_JSON_NULL &&
         jh_json_type(build) != JB_JSON_STRING) ||
        (jh_json_type(elf) != JB_JSON_NULL &&
         jh_json_type(elf) != JB_JSON_STRING)) {
      (void)ESP_FAIL(&ide->env,
                     jh_span("invalid manifest buildDir or artifacts.elf"));
      return;
    }
  }
  esp_json_string(json, "version", jh_span("0.2.0"));
  esp_json_array(json, "configurations");
  if (ide->assemblies.tree == NULL) {
    for (size_t i = 0; i < jh_json_count(ide->launch_template); ++i)
      debug_profile(ide, json, jh_json_item(ide->launch_template, i), NULL);
  } else {
    for (int pass = 0; pass < 2; ++pass) {
      for (size_t i = 0; i < jb_vector_size(&ide->builds); ++i) {
        const example_build_t *build = jb_vector_const_at(&ide->builds, i);
        const jb_json_tree_view_t profile =
            jh_ide_debug_profile(ide, build->target);
        if (profile.tree != NULL &&
            (strcmp(build->assembly, ide->assembly) == 0) == (pass == 0))
          debug_profile(ide, json, profile, build);
      }
    }
  }
  const jb_json_tree_view_t configurations =
      jh_json_field(current, "configurations");
  for (size_t i = 0; i < jh_json_count(configurations); ++i)
    if (!managed_profile(ide, jh_json_item(configurations, i)))
      jh_ide_copy_task_references(ide, json, jh_json_item(configurations, i),
                                  true);
  esp_json_array_end(json);
  if (ide->picker_only)
    return;
  for (size_t i = 0; i < jh_json_count(current); ++i) {
    const jb_json_tree_view_t item = jh_json_item(current, i);
    jb_json_span_t key = {0};
    if (jb_json_tree_key(item, &key) != HAL_OK ||
        jh_span_equal(key, jh_span("version")) ||
        jh_span_equal(key, jh_span("configurations")))
      continue;
    if (jh_span_equal(key, jh_span("compounds")) &&
        jh_json_type(item) == JB_JSON_ARRAY &&
        jh_json_count(ide->task_aliases)) {
      esp_json_array(json, "compounds");
      for (size_t j = 0; j < jh_json_count(item); ++j)
        jh_ide_copy_task_references(ide, json, jh_json_item(item, j), true);
      esp_json_array_end(json);
    } else {
      jh_ide_member(json, item);
    }
  }
}

static void exclusions(esp_json_t *json, jb_json_tree_view_t current,
                       const char *key, bool hide_build) {
  const jb_json_tree_view_t object = jh_json_field(current, key);
  if (!hide_build && jh_json_type(object) != JB_JSON_OBJECT) {
    if (object.tree != NULL)
      esp_json_tree(json, key, object);
    return;
  }
  esp_json_object(json, key);
  for (size_t i = 0; i < jh_json_count(object); ++i) {
    const jb_json_tree_view_t item = jh_json_item(object, i);
    jb_json_span_t name = {0};
    if (jb_json_tree_key(item, &name) == HAL_OK &&
        !jh_span_equal(name, jh_span("**/.build")))
      jh_ide_member(json, item);
  }
  if (hide_build) {
    esp_json_key(json, "**/.build");
    if (json->status == HAL_OK)
      json->status = jb_json_writer_bool(&json->writer, true);
  }
  esp_json_object_end(json);
}

static void generated_build(jh_vscode_t *ide, esp_json_t *json) {
  esp_json_string(json, "jaszczurhal.buildDir", jh_span(ide->generated_build));
  esp_json_key(json, "jaszczurhal.verbose");
  if (json->status == HAL_OK)
    json->status = jb_json_writer_bool(&json->writer, false);
}

static void generated_cmake(jh_vscode_t *ide, esp_json_t *json,
                            const char *output) {
  jh_esp_t *e = &ide->env;
  const jh_board_descriptor_t *target = jh_board_registry_find(
      &ide->registry->boards.targets, jh_span(ide->target));
  if (!target) {
    (void)ESP_FAIL(e, jh_span("unknown target "), jh_span(ide->target));
    return;
  }
  const char *root = workspace_hal(ide);
  const char *selection = *ide->assembly ? ide->assembly : ide->board;
  esp_json_string(json, "cmake.sourceDirectory",
                  jh_span(ESP_TEXT(e, jh_span(root),
                                   jh_span("/cmake/jh_firmware_project"))));
  esp_json_string(
      json, "cmake.buildDirectory",
      jh_span(ESP_TEXT(e, jh_span(ide->generated_build),
                       jh_span("/cmake-tools/"), jh_span(ide->target),
                       jh_span("-"), jh_span(selection))));
  esp_json_string(json, "cmake.generator", jh_span("Ninja"));
  jb_json_tree_t *cache =
      jh_compile_workspace_cache(e, target, ide->manifest, ide->board,
                                 ide->assembly, root, JH_VSCODE_FOLDER, output);
  if (cache)
    esp_json_tree(json, "cmake.configureSettings", cc_root(cache));
  jb_json_tree_destroy(cache);
}

void jh_ide_settings(jh_vscode_t *ide, esp_json_t *json,
                     jb_json_tree_view_t current) {
  jh_esp_t *e = &ide->env;
  const char *output = ide->generated_build;
  if (output && *ide->assembly)
    output = ESP_TEXT(e, jh_span(output), jh_span("/"), jh_span(ide->target),
                      jh_span("/"), jh_span(ide->assembly));
  const char *entry = ESP_TEXT(e, jh_span(ide->hal_relative),
                               jh_span("/vscode/entry/jh-vscode"));
  const struct {
    const char *key, *value;
  } settings[] = {
      {"jaszczurhal.root", ide->hal_relative},
      {"jaszczurhal.vscodeEntry", entry},
      {"jaszczurhal.vscodeEntryWindows",
       ESP_TEXT(e, jh_span(entry), jh_span(".cmd"))},
      {"cortex-debug.gdbPath.linux", "gdb-multiarch"},
      {"C_Cpp.default.configurationProvider", ""},
      {"C_Cpp.default.compileCommands",
       output ? ESP_TEXT(e, jh_span(output), jh_span("/compile_commands.json"))
              : artifact(ide, "compileCommands",
                         "${buildDir}/compile_commands.json", ide->target,
                         ide->assembly, "")},
      {"C_Cpp.errorSquiggles", "enabled"},
      {"C_Cpp.files.exclude", NULL},
      {"search.exclude", NULL},
      {"files.exclude", NULL}};
  bool written[COUNTOF(settings)] = {0};
  if (output && ide->example)
    generated_build(ide, json);
  for (size_t i = 0; i < jh_json_count(current); ++i) {
    const jb_json_tree_view_t item = jh_json_item(current, i);
    jb_json_span_t key = {0};
    if (jb_json_tree_key(item, &key) != HAL_OK)
      continue;
    if (ide->project_files.tree &&
        jh_span_equal(key, jh_span("jaszczurhal.uploadPort")))
      continue;
    size_t index = 0;
    while (index < COUNTOF(settings) &&
           !jh_span_equal(key, jh_span(settings[index].key)))
      ++index;
    if (index == COUNTOF(settings)) {
      jh_ide_member(json, item);
      continue;
    }
    written[index] = true;
    if (settings[index].value != NULL)
      esp_json_string(json, settings[index].key,
                      jh_span(settings[index].value));
    else
      exclusions(json, current, settings[index].key,
                 !jh_span_equal(key, jh_span("files.exclude")));
  }
  for (size_t i = 0; i < COUNTOF(settings) - 1; ++i) {
    if (output && !ide->example && i == 4)
      generated_build(ide, json);
    if (written[i])
      continue;
    if (settings[i].value != NULL)
      esp_json_string(json, settings[i].key, jh_span(settings[i].value));
    else
      exclusions(json, current, settings[i].key, true);
  }
  if (output)
    generated_cmake(ide, json, output);
}
