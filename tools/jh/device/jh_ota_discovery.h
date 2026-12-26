#ifndef JH_OTA_DISCOVERY_H
#define JH_OTA_DISCOVERY_H

#include <jb/vector.h>
#include <stdbool.h>
#include <stdint.h>

#define JH_OTA_DISCOVERY_PAYLOAD_MAX 512u
#define JH_OTA_DISCOVERY_PORT 8266u

typedef struct {
  char address[16];
  char names[JH_OTA_DISCOVERY_PAYLOAD_MAX + 1u];
  size_t target_offset;
  uint32_t slot_size;
  uint32_t generation;
  uint16_t port;
  uint8_t boot_mode;
} jh_ota_discovered_device_t;

typedef struct {
  const char *host; /* NULL enumerates the host's IPv4 broadcasts. */
  uint32_t timeout_ms;
  uint16_t port;
  uint16_t listen_port; /* Zero requests an ephemeral port. */
  bool first;           /* Return as soon as one device answers. */
  bool (*canceled)(void *);
  void *user;
} jh_ota_discovery_options_t;

bool jh_ota_discovery_parse(const char *payload, size_t length,
                            jh_ota_discovered_device_t *device);
/* devices is an empty vector of jh_ota_discovered_device_t owned by the caller.
 * On success it contains the sorted devices. operation names the failing step.
 */
hal_status_t jh_ota_discover(const jh_ota_discovery_options_t *options,
                             jb_vector_t *devices, const char **operation);

#endif
