#ifndef JH_IDE_VSCODE_H
#define JH_IDE_VSCODE_H

#include "jh_esp_internal.h"
#include "jh_example_runner.h"
#include "jh_project_config.h"

#define JH_VSCODE_FOLDER "${workspaceFolder}"
#define JH_STANDALONE_NAME "jaszczurhal-vscode-example"
#define JH_VSCODE_COMMAND "${config:jaszczurhal.vscodeEntry}"
#define JH_VSCODE_COMMAND_WIN "${config:jaszczurhal.vscodeEntryWindows}"
#define JH_VSCODE_DEBUG_TASK "Project: Build (Debug)"
#define JH_VSCODE_DEBUG_PROFILE "Project: Debug "

typedef struct {
  jh_esp_t env;
  /** Borrowed: one loaded registry serves a whole batch of projects. */
  const jh_hardware_registry_t *registry;
  jh_project_config_t declarations;
  jb_vector_t builds;
  jb_json_tree_view_t manifest, assemblies, task_template, task_aliases,
      tree_check, launch_template, project_files, keybindings;
  const char *project, *hal_relative, *module, *usb_product;
  const char *assembly, *target, *board;
  const char *generated_build;
  bool example, picker_only;
} jh_vscode_t;

const char *jh_ide_field(jh_esp_t *e, jb_json_tree_view_t object,
                         const char *key);
void jh_ide_member(esp_json_t *json, jb_json_tree_view_t item);
bool jh_ide_applicable_board(jb_json_tree_view_t board, const char *target);
void jh_ide_picker(jh_vscode_t *ide, esp_json_t *json, bool library);
bool jh_ide_recommendations(jh_esp_t *env, jb_string_t *extensions,
                            jb_string_t *keys);
bool jh_ide_format(jh_esp_t *e, jb_json_tree_view_t value, uint32_t indent,
                   jb_string_t *text);
bool jh_ide_format_json(jh_esp_t *e, jb_json_tree_view_t value, uint32_t indent,
                        bool ascii, jb_string_t *text);
/** Render the documents of one example with the registry of the batch. */
void jh_ide_example(jh_cli_t *ctx, const jh_hardware_registry_t *registry,
                    const char *project, const char *build,
                    jb_string_t documents[3]);
void jh_ide_create(jh_cli_t *ctx, jh_vscode_t *ide);
void jh_ide_documents(jh_vscode_t *ide, jb_string_t documents[3]);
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
