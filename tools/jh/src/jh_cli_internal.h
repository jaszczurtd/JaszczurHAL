#ifndef JH_CLI_INTERNAL_H
#define JH_CLI_INTERNAL_H

/* Command implementation shared by the C11 entry point and command groups.
 * An invocation owns its arguments, temporary strings and buffered result.
 * Helpers retain the first failure; commands stop before further side effects.
 */
#include "jh_board_registry.h"
#include "jh_generated_output.h"
#include "jh_json_check.h"
#include "jh_json_file.h"
#include "jh_python_repr.h"
#include <jb/json_writer.h>
#include <jb/process.h>
#include <stdio.h>

typedef enum {
  opt_file,
  opt_schema,
  opt_pointer,
  opt_output,
  opt_root,
  opt_bindings,
  opt_output_root,
  opt_config_root,
  opt_write_mode,
  opt_check,
  opt_report_file,
  opt_max_bytes,
  opt_git,
  opt_timeout_ms,
  opt_header,
  opt_define,
  opt_preinclude,
  opt_context_label,
  opt_target,
  opt_request,
  opt_source,
  opt_required_feature,
  opt_input_root,
  opt_report_only,
  opt_include_hardware,
  opt_label,
  opt_boards_root,
  opt_clocks_dir,
  opt_esp_sdkconfig,
  opt_board_option,
  opt_feature_option,
  opt_output_dir,
  opt_project_directory,
  opt_variant_option,
  opt_hardware_header,
  opt_selector_option,
  opt_project,
  opt_assembly,
  opt_build_dir,
  opt_serial,
  opt_port,
  opt_tool,
  opt_probe_interface,
  opt_probe_target,
  opt_address,
  opt_size,
  opt_reset,
  opt_baud,
  opt_flash_size,
  opt_reserved_tail_size,
  opt_reboot,
  opt_no_reboot,
  opt_hardware,
  opt_compiler,
  opt_compiler_flag,
  opt_include_board,
  opt_effective,
  opt_resolution_output,
  opt_project_config,
  opt_all_features,
  opt_freertos,
  opt_library_only,
  opt_clean,
  opt_jobs,
  opt_sdk_dir,
  opt_toolchain,
  opt_picotool_dir,
  opt_picotool_build_dir,
  opt_example,
  opt_freertos_kernel,
  opt_prefix,
  opt_name,
  opt_include_dir,
  opt_link_library,
  opt_idf_dir,
  opt_credentials,
  opt_cmake,
  opt_ninja,
  opt_toolchain_bin,
  opt_host_environment,
  opt_settings,
  opt_template,
  opt_test,
  opt_dry_run,
  opt_configure_only,
  opt_compile_db,
  opt_neutral_identity,
  opt_uf2_copy,
  opt_ota_copy,
  opt_debug,
  opt_python,
  opt_bootsel_volume,
  opt_host,
  opt_listen_port,
  opt_password_env,
  opt_allow_empty_password,
  opt_allow_unverified_port,
  opt_slot_size,
  opt_sha256,
  opt_mode,
  opt_lock_policy,
  opt_follow_identity,
  opt_identity_token,
  opt_identity_json,
  opt_verified,
  opt_require_available,
  opt_verbose,
  opt_compiler_cache,
  opt_profile,
  opt_nm,
  opt_objdump,
  opt_atomic_helpers,
  opt_watch,
  opt_boot,
  opt_application,
  opt_start,
  opt_end,
  opt_program_offset,
  opt_generation,
  opt_image_version,
  opt_absolute,
  opt_manifest_only,
  opt_inventory,
  opt_esp_tools,
  opt_language,
  opt_minimum_tokens,
  opt_component_dir,
  opt_url,
  opt_stamp,
  opt_exclude,
  opt_ca_file,
  opt_riscv_gcc,
  opt_submodules,
  opt_init_submodules,
  opt_entry,
  opt_stage,
  opt_template_only,
  opt_usb_product,
  opt_usb_manufacturer,
  opt_by_id_hint,
  opt_module,
  opt_force,
  opt_line_width,
  opt_code,
  opt_install,
  opt_yes,
  opt_network,
  opt_tools_root,
  opt_prefer_managed,
  opt_firmware_only,
  opt_sources_only,
  opt_tag,
  opt_release_ref,
  opt_selection,
  opt_action,
  opt_interactive,
  opt_runtime,
  opt_records,
  opt_report,
  opt_require_bus,
  opt_pause_ms,
  opt_dtr_stuck_ms,
  opt_identity,
  opt_skip_reset,
  opt_initiator_port,
  opt_responder_port,
  opt_initiator_log,
  opt_responder_log,
  opt_duration_ms,
  opt_minimum,
  opt_resume_stability,
  opt_ota_port,
  opt_artifact_dir,
  opt_status_only,
  opt_coexistence,
  opt_expected_gspi_hz,
  opt_expected_gspi_program,
  opt_image_a,
  opt_image_b,
  opt_soak_seconds,
  opt_reconnects,
  opt_burst,
  opt_stream_seconds,
  opt_stream_rate,
  opt_saturation_frames,
  opt_saturation_hold_ms,
  opt_valid_days,
  opt_machine,
  opt_json_version,
  opt_help,
  opt_version,
  opt_count
} jh_option_id_t;

typedef enum {
  cmd_inspect,
  cmd_validate,
  cmd_defaults,
  cmd_features,
  cmd_generate_all,
  cmd_generate_examples,
  cmd_generate_workspace,
  cmd_repository,
  cmd_config,
  cmd_directives,
  cmd_feature_list,
  cmd_feature_resolve,
  cmd_feature_lint,
  cmd_manifest,
  cmd_board_list,
  cmd_board_validate,
  cmd_board_default,
  cmd_clock_check,
  cmd_clock_list,
  cmd_boards,
  cmd_board_config,
  cmd_project_build,
  cmd_project_cmake,
  cmd_firmware,
  cmd_firmware_upload,
  cmd_firmware_write,
  cmd_hardware_list,
  cmd_hardware_select,
  cmd_hardware_resolve,
  cmd_hardware_finalize,
  cmd_hardware_identity,
  cmd_target_list,
  cmd_target_facts,
  cmd_library_key,
  cmd_library_build,
  cmd_library_install,
  cmd_library_inspect,
  cmd_credentials_configure,
  cmd_esp_build,
  cmd_esp_artifacts,
  cmd_esp_flash,
  cmd_compile,
  cmd_ota_discover,
  cmd_ota_upload,
  cmd_serial_list,
  cmd_serial_check,
  cmd_bootsel_list,
  cmd_bootsel_validate,
  cmd_bootsel_upload,
  cmd_monitor,
  cmd_artifact_package_ota,
  cmd_artifact_merge_uf2,
  cmd_artifact_check_uf2_range,
  cmd_components_source,
  cmd_components_manifest,
#ifdef JH_WITH_INSTALLER
  cmd_components_ensure,
  cmd_components_archive,
#endif
  cmd_examples_list,
  cmd_compiler_cache,
  cmd_tidy,
  cmd_ram,
  cmd_examples_build,
  cmd_repository_hooks,
  cmd_repository_normalize,
  cmd_repository_check_message,
  cmd_project_matrix,
  cmd_sbom,
  cmd_release_check,
  cmd_docs_links,
  cmd_docs_parity,
  cmd_cpd_scan,
  cmd_cpd_inspect,
  cmd_cpd_gate,
  cmd_gate_run,
  cmd_ide_vscode,
  cmd_ide_create_example,
  cmd_ide_sync_board_picker,
  cmd_ide_extensions,
  cmd_ide_library,
  cmd_ide_intellisense,
  cmd_ide_build,
  cmd_ide_build_debug,
  cmd_ide_debug,
  cmd_ide_clean,
  cmd_ide_config_dump,
  cmd_ide_debug_tools,
  cmd_ide_configure_debug,
  cmd_ide_check_hardware,
  cmd_ide_ota_discover,
  cmd_ide_resolve_selection,
  cmd_ide_select_board,
  cmd_ide_monitor,
  cmd_ide_monitor_probe,
  cmd_ide_monitor_any,
  cmd_ide_list_ports,
  cmd_ide_change_port,
  cmd_ide_upload,
  cmd_ide_clear_identity,
  cmd_ide_upload_uf2,
  cmd_ide_upload_ota,
  cmd_project_clean,
  cmd_image_base64,
  cmd_ota_firewall,
  cmd_windows_inventory,
#ifdef JH_WITH_INSTALLER
  cmd_windows_tools,
#endif
  cmd_esp_setup,
  cmd_fixture_verify,
  cmd_fixture_prepare,
} jh_command_id_t;

typedef struct {
  const char *first, *second, *name;
  jh_option_id_t accepted[opt_count]; /* opt_count terminates the list. */
} jh_command_spec_t;

typedef struct {
  bool present[opt_count];
  const char
      *values[opt_count]; /* Borrow argv, which outlives the invocation. */
  jb_vector_t lists[opt_count]; /* Owned string lists for repeated options. */
  jb_vector_t command;
} jh_arguments_t;

typedef struct {
  jh_arguments_t args;
  jh_failure_t failure;
  jh_json_location_t location;
  bool json, process_attempted, configuration_rejected;
  bool firmware_published;
  const char *device_state;
  const jh_command_spec_t *command;
  const char *base;
  jb_process_result_t process;
  jb_vector_t strings;
  jb_json_writer_t writer;
  jb_vector_t workspace;
  jb_string_t result;
} jh_cli_t;

bool jh_cli_ok(jh_cli_t *ctx, hal_status_t status);
bool jh_cli_require(jh_cli_t *ctx, hal_status_t status, int exit_code,
                    const char *message);
bool jh_cli_error(jh_cli_t *ctx, hal_status_t status, int exit_code,
                  const jb_json_span_t *parts, size_t count);
bool jh_cli_value(jh_cli_t *ctx, jh_option_id_t option, const char *message);
jb_json_span_t jh_cli_join(jh_cli_t *ctx, const jb_json_span_t *parts,
                           size_t count);
const char *jh_cli_text(jh_cli_t *ctx, const jb_json_span_t *parts,
                        size_t count);
const char *jh_cli_size(jh_cli_t *ctx, size_t value);
const char *jh_cli_path(jh_cli_t *ctx, const char *path, const char *base,
                        bool resolve);
const char *jh_cli_checkout(jh_cli_t *ctx);
const char *jh_cli_executable(jh_cli_t *ctx, const char *root);
const char *jh_cli_generator(jh_cli_t *ctx, const char *command);
const char *jh_cli_feature_config(jh_cli_t *ctx, const char *command);
jb_json_span_t jh_cli_repr(jh_cli_t *ctx, jb_json_span_t text);
bool jh_cli_stdout(jh_cli_t *ctx, jb_json_span_t text);
bool jh_cli_source(jh_cli_t *ctx, const char *text);
size_t jh_cli_count(jh_cli_t *ctx, jh_option_id_t option, size_t fallback,
                    size_t maximum, const char *message);
size_t jh_cli_limit(jh_cli_t *ctx);
size_t jh_cli_list_bytes(const jb_vector_t *list);
size_t jh_cli_tree_bytes(jh_cli_t *ctx, jb_json_tree_view_t tree);
jb_json_span_t jh_cli_lines(jh_cli_t *ctx, const jb_vector_t *list,
                            const char *prefix);

void jh_result_begin(jh_cli_t *ctx, size_t bytes, size_t keys);
void jh_result_writer(jh_cli_t *ctx, size_t bytes, size_t keys);
bool jh_result_emit(jh_cli_t *ctx);
void jh_result_key(jh_cli_t *ctx, const char *name);
void jh_result_string(jh_cli_t *ctx, const char *name, jb_json_span_t value);
void jh_result_text(jh_cli_t *ctx, const char *name, const char *value);
void jh_result_number(jh_cli_t *ctx, const char *name, size_t value);
void jh_result_integer(jh_cli_t *ctx, const char *name, int64_t value);
void jh_result_boolean(jh_cli_t *ctx, const char *name, bool value);
void jh_result_null(jh_cli_t *ctx, const char *name);
void jh_result_array(jh_cli_t *ctx, const char *name);
void jh_result_array_end(jh_cli_t *ctx);
void jh_result_object(jh_cli_t *ctx, const char *name);
void jh_result_object_end(jh_cli_t *ctx);
void jh_result_item(jh_cli_t *ctx, jb_json_span_t value);
void jh_result_list(jh_cli_t *ctx, const char *name, const jb_vector_t *list);
void jh_result_tree(jh_cli_t *ctx, const char *name, jb_json_tree_view_t value);
jb_json_tree_view_t jh_cli_parse_result(jh_cli_t *ctx, const jb_string_t *text,
                                        jb_json_tree_t **tree);
void jh_result_process(jh_cli_t *ctx);
bool jh_result_finish(jh_cli_t *ctx);

/* Return the ordinary command exit code; failure.exit_code takes precedence
 * whenever failure.status is not HAL_OK. */
int jh_cli_inspect(jh_cli_t *ctx);
int jh_cli_validate(jh_cli_t *ctx);
int jh_cli_defaults(jh_cli_t *ctx);
int jh_cli_features(jh_cli_t *ctx);
int jh_cli_run(size_t argc, const char *const *argv);
int jh_cli_generate_all(jh_cli_t *ctx);
int jh_cli_generate_vscode(jh_cli_t *ctx);
bool jh_repository_paths(jh_cli_t *ctx, const char *directory,
                         jb_string_t *paths);
bool jh_example_directories(jh_cli_t *ctx, const char *directory,
                            jb_vector_t *names);
int jh_cli_repository(jh_cli_t *ctx);
int jh_cli_repository_hooks(jh_cli_t *ctx);
int jh_cli_firmware(jh_cli_t *ctx);
int jh_cli_firmware_upload(jh_cli_t *ctx);
int jh_cli_firmware_write(jh_cli_t *ctx);
int jh_cli_hardware(jh_cli_t *ctx, jh_command_id_t command);
bool jh_cli_install_cancellation(jh_cli_t *ctx);
bool jh_cli_canceled(void *user);
int jh_cli_config(jh_cli_t *ctx);
int jh_cli_directives(jh_cli_t *ctx);
int jh_cli_feature_list(jh_cli_t *ctx);
int jh_cli_feature_resolve(jh_cli_t *ctx);
int jh_cli_feature_lint(jh_cli_t *ctx);
int jh_cli_manifest(jh_cli_t *ctx);
int jh_cli_board_list(jh_cli_t *ctx);
int jh_cli_board_validate(jh_cli_t *ctx);
int jh_cli_board_default(jh_cli_t *ctx);
int jh_cli_clock_check(jh_cli_t *ctx);
int jh_cli_clock_list(jh_cli_t *ctx);
int jh_cli_boards(jh_cli_t *ctx);
int jh_cli_board_config(jh_cli_t *ctx);
int jh_cli_project_build(jh_cli_t *ctx, bool cmake);
int jh_cli_target_list(jh_cli_t *ctx);
int jh_cli_target_facts(jh_cli_t *ctx);
int jh_cli_library_key(jh_cli_t *ctx);
int jh_cli_library_build(jh_cli_t *ctx);
int jh_cli_library_install(jh_cli_t *ctx);
int jh_cli_library_inspect(jh_cli_t *ctx);
int jh_cli_credentials_configure(jh_cli_t *ctx);
int jh_cli_esp(jh_cli_t *ctx, jh_command_id_t command);
int jh_cli_compile(jh_cli_t *ctx);
int jh_cli_examples(jh_cli_t *ctx);
int jh_cli_compiler_cache(jh_cli_t *ctx);
int jh_cli_tidy(jh_cli_t *ctx);
int jh_cli_ram(jh_cli_t *ctx);
int jh_cli_fixture_verify(jh_cli_t *ctx);
int jh_cli_fixture_prepare(jh_cli_t *ctx);
bool jh_cache_environment(jh_cli_t *ctx, const char *root, const char *name,
                          jb_vector_t *values);
int jh_cli_project_matrix(jh_cli_t *ctx);
int jh_cli_sbom(jh_cli_t *ctx);
int jh_cli_release(jh_cli_t *ctx);
int jh_cli_docs(jh_cli_t *ctx);
int jh_cli_cpd(jh_cli_t *ctx);
int jh_cli_cpd_gate(jh_cli_t *ctx);
int jh_cli_gate(jh_cli_t *ctx);
int jh_cli_hook_text(jh_cli_t *ctx);
int jh_cli_ide_vscode(jh_cli_t *ctx);
int jh_cli_ide_extensions(jh_cli_t *ctx);
int jh_cli_ide_library(jh_cli_t *ctx);
int jh_cli_image_base64(jh_cli_t *ctx);
int jh_cli_ota_firewall(jh_cli_t *ctx);
int jh_cli_windows_inventory(jh_cli_t *ctx);
int jh_cli_components(jh_cli_t *ctx);
int jh_cli_component_manifest(jh_cli_t *ctx);
int jh_cli_component_archive(jh_cli_t *ctx);
int jh_cli_esp_setup(jh_cli_t *ctx);
#ifdef JH_WITH_INSTALLER
const char *jh_component_ccache(jh_cli_t *ctx, const char *root);
int jh_cli_windows_tools(jh_cli_t *ctx);
#endif
int jh_cli_ota_discover(jh_cli_t *ctx);
void jh_cli_ide_ota_discover(jh_cli_t *ctx, jb_json_tree_view_t config);
void jh_cli_ide_debug_tools(jh_cli_t *ctx, const char *root,
                            jb_json_tree_view_t config);
bool jh_ide_has_all_debug_scripts(jh_cli_t *ctx, const char *program);
int jh_cli_ide_configure_debug(jh_cli_t *ctx);
int jh_cli_ide_check_hardware(jh_cli_t *ctx);
int jh_cli_ota_upload(jh_cli_t *ctx);
int jh_cli_serial_list(jh_cli_t *ctx);
int jh_cli_serial_check(jh_cli_t *ctx);
int jh_cli_bootsel_list(jh_cli_t *ctx);
int jh_cli_bootsel_validate(jh_cli_t *ctx);
int jh_cli_bootsel_upload(jh_cli_t *ctx);
int jh_cli_monitor(jh_cli_t *ctx);
void jh_cli_ide_monitor(jh_cli_t *ctx, jb_json_tree_view_t config);
void jh_cli_ide_list_ports(jh_cli_t *ctx, jb_json_tree_view_t config);
int jh_cli_ide_change_port(jh_cli_t *ctx);
int jh_cli_ide_select_board(jh_cli_t *ctx);
int jh_cli_artifact(jh_cli_t *ctx, jh_command_id_t command);

const char *jh_cli_load_boards(jh_cli_t *ctx, const char *command,
                               jh_board_registry_t *registry);

#endif
