#ifndef JH_ESP_BUILD_H
#define JH_ESP_BUILD_H

/** @file jh_esp_build.h
 * Native ESP-IDF build, artifact validation and serial flash. The backend
 * shares one project model, toolchain provenance and manifest for all actions.
 */
#include "jh_failure.h"
#include "jh_serial.h"
#include <jb/cancel.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/** The actions of the backend. */
typedef enum {
  JH_ESP_ACTION_BUILD,
  JH_ESP_ACTION_ARTIFACTS,
  JH_ESP_ACTION_FLASH
} jh_esp_action_t;

/** One invocation, as the options of build_esp_idf.py. Paths are UTF-8; an
 * empty string marks an option the caller did not give. Relative project,
 * output, source, include directory and link library paths resolve against
 * the project directory as the runner did; a relative project or project
 * configuration directory resolves against base. */
typedef struct {
  const char *root; /**< HAL checkout (--repo-root), absolute. */
  const char *base; /**< Absolute working directory of the command. */
  jh_esp_action_t action;
  const char *project;           /**< Required. */
  const char *target;            /**< Empty selects esp32s3. */
  const char *board, *assembly;  /**< Empty when not given. */
  const char *name, *output;     /**< Empty when not given. */
  const char *variant, *idf_dir; /**< Empty when not given. */
  const char *port;     /**< Serial port for flash, empty for other actions. */
  bool build_lock_held; /**< Caller owns the artifact directory build lock
                           throughout this invocation. */
  bool require_available; /**< Recheck the port immediately before serial flash.
                           */
  const jh_serial_expectation_t
      *identity;               /**< Optional required match on that port. */
  const char *manifest_sha256; /**< Optional expected digest of the published
                                  manifest for flash. */
  const char *project_config;  /**< Empty selects the project. */
  const jb_vector_t *sources;  /**< --source, jb_string_t; required. */
  const jb_vector_t *include_dirs;   /**< --include-dir, jb_string_t. */
  const jb_vector_t *link_libraries; /**< --link-library, jb_string_t. */
  const jb_vector_t *defines;        /**< --define, jb_string_t. */
  bool clean, all_features;
  bool log_to_stderr; /**< Progress and child stdout go to stderr. */
  bool verbose;       /**< Echo each command on the progress stream. */
  FILE *log;          /**< Optional override for the progress stream. */
  const char *component_python;   /**< Optional JH_COMPONENT_PYTHON override. */
  const char *managed_build_root; /**< Overrides JH_MANAGED_BUILD_ROOT. */
  jb_cancel_fn canceled;          /**< Polled while child processes run. */
  void *cancel_context;
} jh_esp_options_t;

/** What a successful invocation verified. Release with
 * jh_esp_result_destroy. */
typedef struct {
  jb_string_t build_dir, target, board, assembly; /**< assembly may be empty. */
  bool device_tree;
  size_t flash_images;
  char manifest_sha256[65]; /**< SHA-256 of the verified manifest file bytes. */
} jh_esp_result_t;

void jh_esp_result_init(jh_esp_result_t *result);
void jh_esp_result_destroy(jh_esp_result_t *result);

/** Run one action, writing progress and the child processes' output to
 * stdout and stderr, and report the verified or flashed build. A failure
 * is recorded as "stage=<stage> failed: <message>" with exit code 1 (4 for
 * memory or port refusal, 130 when canceled) and, once the build directory is
 * known, also written to its jh_esp_idf_failure.txt, as the runner did. */
hal_status_t jh_esp_run(const jh_esp_options_t *options,
                        jh_esp_result_t *result, jh_failure_t *failure);

/** Prepare or verify the pinned SDK tools in options->idf_dir. The caller
 * supplies the checked-out sources and a host interpreter. */
hal_status_t jh_esp_setup_tools(const jh_esp_options_t *options, bool check,
                                jh_failure_t *failure);

#ifdef __cplusplus
}
#endif
#endif
