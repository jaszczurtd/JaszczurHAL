#ifndef JH_CREDENTIALS_H
#define JH_CREDENTIALS_H

#include "jh_library_build.h"

typedef struct {
  const char *root, *base, *project, *target;
  const char *build_dir, *cmake, *ninja, *toolchain_bin, *host_environment;
  bool dry_run, log_to_stderr;
  jb_cancel_fn canceled;
} jh_credentials_build_options_t;

/* The lists hold argv including argv[0]. Destroy a zero-initialized result
 * with jh_credentials_plan_destroy after any invocation. */
typedef struct {
  jb_vector_t configure, build;
  jb_string_t archive;
} jh_credentials_plan_t;

void jh_credentials_plan_destroy(jh_credentials_plan_t *plan);

hal_status_t jh_credentials_build(const jh_credentials_build_options_t *options,
                                  const jh_board_registry_t *registry,
                                  jh_credentials_plan_t *plan,
                                  jh_failure_t *failure);

hal_status_t jh_credentials_configure(const char *project, const char *source,
                                      const char *base, bool test,
                                      jh_failure_t *failure);

#endif
