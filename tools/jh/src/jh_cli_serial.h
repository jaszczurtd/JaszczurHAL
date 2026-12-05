#ifndef JH_CLI_SERIAL_H
#define JH_CLI_SERIAL_H

#include "jh_cli_internal.h"
#include "jh_serial.h"

/** Initialize the expected identity from --identity-json, or an empty
 * expectation when absent. The caller destroys expected on every path. */
bool jh_cli_serial_expectation(jh_cli_t *ctx,
                               jh_serial_expectation_t *expected);

#endif
