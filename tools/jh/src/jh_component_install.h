#ifndef JH_COMPONENT_INSTALL_H
#define JH_COMPONENT_INSTALL_H

#include "jb_tool_recipes.h"
#include "jh_cli_internal.h"

typedef struct {
  const char *key;
  const char *value;
} jh_component_field_t;

bool jh_component_read_pin(jh_cli_t *ctx, const char *path,
                           jh_component_field_t *fields, size_t count);
bool jh_component_roots(jh_cli_t *ctx, const char *root, const char **jhbase,
                        const char **tools);
jb_tool_host_t jh_component_host(void);
const char *jh_component_shared_tool(jh_cli_t *ctx, const char *jhbase,
                                     const char *tools, const char *cmake,
                                     jb_tool_host_t host, jb_tool_id_t id,
                                     bool check, bool *changed);
#endif
