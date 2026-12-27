#ifndef JH_VERIFY_NETWORK_H
#define JH_VERIFY_NETWORK_H
/** @file jh_verify_network.h
 * What the verifier of tests/hardware/esp32s3_network takes besides the port.
 * C11. */
#include <jb/json.h>
#include <jb/status.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Room for the DNS name of a host, with its NUL. */
#define JH_VERIFY_NETWORK_NAME_SIZE 26u

struct jh_net_device; /* jh_net_probes.h */

struct jh_verify_network_options {
  uint32_t soak_s; /**< --soak-seconds; 0 ends the run with the suite. */
  /** The DER files of jh fixture prepare, or empty when it did not run: the
   * certificate and key of the TLS servers, and that of their CA. */
  jb_json_span_t server, key, ca;
  /** NULL, or called with context for the IPv6 address of the device with mac,
   * which jh_net_link_local cannot give for one that is not on the network of
   * the host. */
  void (*locate)(void *context, const uint8_t mac[6],
                 struct jh_net_device *device);
  /** NULL, or called with context while the host waits, for a device that runs
   * in the same thread. */
  void (*poll)(void *context);
  void *context;
};

/** The bytes of the IPv4 address text; false for another text. */
bool jh_verify_network_host(jb_json_span_t text, uint8_t host[4]);

/** The public DNS name that resolves to the IPv4 address host, which the TLS
 * servers go by: "192-0-2-1.sslip.io". */
void jh_verify_network_name(const uint8_t host[4],
                            char out[JH_VERIFY_NETWORK_NAME_SIZE]);

#ifdef __cplusplus
}
#endif

#endif
