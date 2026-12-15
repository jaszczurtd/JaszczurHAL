#ifndef JH_EXAMPLE_RUNNER_H
#define JH_EXAMPLE_RUNNER_H

#include "jh_cli_internal.h"
#include "jh_hardware.h"

typedef struct {
  const char *example, *target, *assembly, *variant;
} example_build_t;

void jh_project_matrix(jh_cli_t *ctx, const jh_hardware_registry_t *registry,
                       const char *name, const char *project,
                       bool require_manifest, jb_vector_t *builds);

void jh_example_build(jh_cli_t *ctx, const char *root, const char *examples,
                      const jb_vector_t *builds);

#endif
