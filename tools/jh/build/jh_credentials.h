#ifndef JH_CREDENTIALS_H
#define JH_CREDENTIALS_H

#include "jh_library_build.h"

/** One Credentials build. NULL or an empty string marks an option the caller
 * did not give: build_dir then selects <project>/build/<target>, the others
 * the managed or PATH tools. A given cmake, ninja or host_environment must
 * name a file and toolchain_bin a directory, which for a Pico SDK or STM32
 * target holds its compiler (also in bin/). */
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

/** Plan, and unless dry_run build, the Credentials archive of options->target
 * with link_libraries/credentials. Tools, the SDK of the target (the Pico SDK
 * and RISC-V toolchain as jh_library_build resolves and checks them) and the
 * compiler are found before the output directory is created. */
hal_status_t jh_credentials_build(const jh_credentials_build_options_t *options,
                                  const jh_board_registry_t *registry,
                                  jh_credentials_plan_t *plan,
                                  jh_failure_t *failure);

/** Create the missing local files in project/config from the examples, or
 * with test from the test data, refusing any existing local file.
 * Publication never replaces a file that appears meanwhile. With source,
 * install a new copy of that public template at project instead; a failed
 * installation leaves no directory behind. */
hal_status_t jh_credentials_configure(const char *project, const char *source,
                                      const char *base, bool test,
                                      jh_failure_t *failure);

#endif
