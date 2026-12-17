#ifndef JH_CLI_SERIAL_H
#define JH_CLI_SERIAL_H

#include "jh_bootsel.h"
#include "jh_cli_internal.h"
#include "jh_serial.h"

/** Initialize the expected identity from --identity-json, or an empty
 * expectation when absent. The caller destroys expected on every path. */
bool jh_cli_serial_expectation(jh_cli_t *ctx,
                               jh_serial_expectation_t *expected);

bool jh_cli_config_boolean(jb_json_tree_view_t value);
bool jh_cli_project_identity(jh_cli_t *ctx, jb_json_tree_view_t config,
                             jh_serial_expectation_t *expected);
jb_json_span_t jh_cli_config_port(jb_json_tree_view_t config);
bool jh_cli_verified_port(jh_cli_t *ctx,
                          const jh_serial_expectation_t *expected,
                          jb_string_t *port);
size_t jh_cli_bootsel_bytes(const jb_vector_t *records,
                            const jh_bootsel_selection_t *selection);
void jh_cli_bootsel_fields(jh_cli_t *ctx, const jb_vector_t *records,
                           const jh_bootsel_selection_t *selection);

#endif
