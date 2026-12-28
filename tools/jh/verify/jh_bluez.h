#ifndef JH_BLUEZ_H
#define JH_BLUEZ_H
/** @file jh_bluez.h
 * BlueZ as the BLE central of a Stream fixture, reached over D-Bus with
 * libdbus. Linux only; a jh built without libdbus reports that. C11. */
#include "jh_ble_link.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct jh_bluez jh_bluez_t;

/** Connect to the bus BlueZ is on: the system bus, or the peer at bus, a
 * D-Bus address, which tests give. The peripheral is the device with address,
 * or without one the device with the alias name; its first connection then
 * fixes the address of the later ones. HAL_EUNSUPPORTED, with the
 * reason in message, for a jh without libdbus; another status with the reason
 * when the bus cannot be reached. */
hal_status_t jh_bluez_open(const char *bus, const char *address,
                           const char *name, jh_bluez_t **out,
                           jb_string_t *message);
/** The link of an open bluez, valid until jh_bluez_close. */
const jh_ble_link_t *jh_bluez_link(jh_bluez_t *bluez);
/** Disconnect and release bluez; NULL is accepted. */
void jh_bluez_close(jh_bluez_t *bluez);

#ifdef __cplusplus
}
#endif

#endif
