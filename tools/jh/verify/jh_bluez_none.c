/* A jh without libdbus: the Stream fixtures cannot reach BlueZ. */
#include "jh_bluez.h"
#include "jh_failure.h"

hal_status_t jh_bluez_open(const char *bus, const char *address,
                           const char *name, jh_bluez_t **out,
                           jb_string_t *message) {
  (void)bus;
  (void)address;
  (void)name;
  *out = NULL;
#ifdef __linux__
  const char *reason = "this jh was built without libdbus; install the "
                       "libdbus-1 development files and build jh again";
#else
  const char *reason = "the BLE fixtures run on Linux with BlueZ";
#endif
  const hal_status_t status = jh_append(message, reason);
  return status == HAL_OK ? HAL_EUNSUPPORTED : status;
}

const jh_ble_link_t *jh_bluez_link(jh_bluez_t *bluez) {
  (void)bluez;
  return NULL;
}

void jh_bluez_close(jh_bluez_t *bluez) { (void)bluez; }
