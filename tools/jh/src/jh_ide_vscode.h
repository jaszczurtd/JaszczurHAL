#ifndef JH_IDE_VSCODE_H
#define JH_IDE_VSCODE_H

#include "jh_esp_internal.h"
#include "jh_example_runner.h"
#include "jh_project_config.h"

#define JH_VSCODE_FOLDER "${workspaceFolder}"
#define JH_VSCODE_COMMAND "${config:jaszczurhal.vscodeEntry}"
#define JH_VSCODE_COMMAND_WIN "${config:jaszczurhal.vscodeEntryWindows}"
#define JH_VSCODE_DEBUG_TASK "Project: Build (Debug)"
#define JH_VSCODE_DEBUG_PROFILE "Project: Debug "

typedef struct {
  jh_esp_t env;
  jh_hardware_registry_t registry;
  jh_project_config_t declarations;
  jb_vector_t builds;
  jb_json_tree_view_t manifest, assemblies, task_template, task_aliases,
      tree_check, launch_template;
  const char *project, *hal_relative, *module, *usb_product;
  const char *assembly, *target, *board;
  bool example, picker_only;
} jh_vscode_t;

const char *jh_ide_field(jh_esp_t *e, jb_json_tree_view_t object,
                         const char *key);
void jh_ide_member(esp_json_t *json, jb_json_tree_view_t item);
bool jh_ide_applicable_board(jb_json_tree_view_t board, const char *target);
bool jh_ide_validate_task_aliases(jh_vscode_t *ide);
void jh_ide_copy_task_references(jh_vscode_t *ide, esp_json_t *json,
                                 jb_json_tree_view_t object, bool launch);
const char *jh_ide_debug_task(jh_esp_t *e, const example_build_t *build);
jb_json_tree_view_t jh_ide_debug_profile(jh_vscode_t *ide, const char *target);
void jh_ide_tasks(jh_vscode_t *ide, esp_json_t *json,
                  jb_json_tree_view_t current);
void jh_ide_settings(jh_vscode_t *ide, esp_json_t *json,
                     jb_json_tree_view_t current);
bool jh_ide_edit_settings(jh_esp_t *env, const jb_file_data_t *input,
                          jb_json_tree_view_t before, jb_json_tree_view_t after,
                          jb_string_t *output);
void jh_ide_launch(jh_vscode_t *ide, esp_json_t *json,
                   jb_json_tree_view_t current);

#endif
