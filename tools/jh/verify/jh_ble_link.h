#ifndef JH_BLE_LINK_H
#define JH_BLE_LINK_H
/** @file jh_ble_link.h
 * The host as the BLE central of one peripheral with the JH BLE Stream
 * service: what a Stream verifier needs from the Bluetooth stack of the host.
 * BlueZ provides it on Linux (jh_bluez.h); tests replace it. C11. */
#include <jb/status.h>
#include <jb/string.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Room for one notification: an ATT value has at most 512 bytes. */
#define JH_BLE_VALUE_MAX 512u
/** Room for "AA:BB:CC:DD:EE:FF" with its NUL. */
#define JH_BLE_ADDRESS_SIZE 18u

/** The value characteristics of the Stream service. */
typedef enum { JH_BLE_VERSION, JH_BLE_CAPABILITIES } jh_ble_value_t;

/** Operations of the link. One that fails returns its status with the reason
 * in message. */
typedef struct {
  /** Find the peripheral, connect to it, check the layout of its Stream
   * service and start the notifications of TX, within timeout_ms.
   * HAL_EPROTO for a service that differs from the profile; HAL_ETIMEOUT or
   * the status of the stack when there is no connection. */
  hal_status_t (*connect)(void *context, uint32_t timeout_ms,
                          jb_string_t *message);
  /** Read a value characteristic: *count bytes, at most size. */
  hal_status_t (*read)(void *context, jh_ble_value_t value, uint8_t *data,
                       size_t size, size_t *count, jb_string_t *message);
  /** Write data to RX as a request, or with command as a write without
   * response. */
  hal_status_t (*write)(void *context, const uint8_t *data, size_t size,
                        bool command, jb_string_t *message);
  /** Take the oldest notification of TX, waiting for one at most wait_ms:
   * *count bytes, at most size. HAL_ETIMEOUT when none came. */
  hal_status_t (*take)(void *context, uint32_t wait_ms, uint8_t *data,
                       size_t size, size_t *count, jb_string_t *message);
  /** Read the link state within the remaining time of the operation. */
  hal_status_t (*connected)(void *context, uint32_t timeout_ms, bool *connected,
                            jb_string_t *message);
  /** The ATT MTU of the link, or 0 when the stack does not tell it. */
  hal_status_t (*mtu)(void *context, uint32_t *mtu, jb_string_t *message);
  /** The address of the peripheral in upper case. */
  hal_status_t (*address)(void *context, char out[JH_BLE_ADDRESS_SIZE],
                          jb_string_t *message);
  /** Stop notifications and discard any pending ones. With request, also
   * disconnect the device. HAL_ETIMEOUT means the operation could not be
   * confirmed within timeout_ms. A zero timeout requests cleanup without
   * waiting. On success with request and a positive timeout, *was_connected
   * tells whether the link was up before the call. */
  hal_status_t (*disconnect)(void *context, bool request, uint32_t timeout_ms,
                             bool *was_connected, jb_string_t *message);
  uint32_t (*clock_ms)(void *context); /**< Monotonic, wrapping. */
  void (*sleep_ms)(void *context, uint32_t ms);
  void *context;
} jh_ble_link_t;

/** What the Stream verifiers take besides --assembly and --runtime. */
struct jh_verify_ble_options {
  const char *address; /**< --address, or NULL to find the device by name. */
  const char *name;    /**< --name. */
  uint32_t reconnects; /**< --reconnects. */
  uint32_t burst;      /**< --burst: echoes before the restart. */
  uint32_t stream_ms;  /**< --stream-seconds, in milliseconds. */
  uint32_t stream_millihz;    /**< --stream-rate, in echoes per 1000 seconds. */
  uint32_t saturation_frames; /**< --saturation-frames. */
  uint32_t saturation_hold_ms; /**< --saturation-hold-ms. */
};

#ifdef __cplusplus
}
#endif

#endif
