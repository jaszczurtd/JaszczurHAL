#ifndef JH_CLI_FIXTURE_NETWORK_H
#define JH_CLI_FIXTURE_NETWORK_H
/* What jh fixture verify reads for the network fixture before its port opens:
 * the length of the soak run and the files of jh fixture prepare. */
#include "jh_cli_fixture.h"
#include "jh_verify_network.h"

typedef struct {
  jh_verify_network_options_t options; /* Points into the other members. */
  jb_file_data_t server, key, ca;
} jh_cli_fixture_network_t;

/* Fill network, zeroed by the caller, for the network fixture, and let options
 * point to it. Release network also after a failure. */
bool jh_cli_fixture_network_read(jh_cli_t *ctx,
                                 const jh_verify_fixture_t *fixture,
                                 jh_verify_options_t *options,
                                 jh_cli_fixture_network_t *network);
void jh_cli_fixture_network_release(jh_cli_fixture_network_t *network);
#endif
