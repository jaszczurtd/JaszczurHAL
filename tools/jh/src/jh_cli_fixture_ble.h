#ifndef JH_CLI_FIXTURE_BLE_H
#define JH_CLI_FIXTURE_BLE_H
/* What jh fixture verify reads and opens for a fixture the host reaches as a
 * BLE central. */
#include "jh_cli_fixture.h"

/* Fill ble from the options of a fixture with run_link and let options point
 * to it; nothing for another fixture. */
bool jh_cli_fixture_ble_read(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                             jh_verify_options_t *options,
                             struct jh_verify_ble_options *ble);
/* Reach BlueZ and run the fixture over its link: the status of the run, or 0
 * with the failure in ctx when BlueZ cannot be reached. */
bool jh_cli_fixture_ble_run(jh_cli_t *ctx, const jh_verify_fixture_t *fixture,
                            const jh_verify_options_t *options,
                            jh_verify_result_t *result, hal_status_t *status);
#endif
