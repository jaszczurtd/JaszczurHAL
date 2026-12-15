#ifndef JH_COMPONENT_GIT_H
#define JH_COMPONENT_GIT_H

#include "jh_cli_internal.h"

/* Match a Git source component in the HAL catalog, or leave it to the shared
 * host-tool recipes. Native installation never replaces an external checkout.
 */
bool jh_git_component(jh_cli_t *ctx, const char *root, const char *dependencies,
                      const char *name, const char *checkout, const char **path,
                      bool *changed);

#endif
