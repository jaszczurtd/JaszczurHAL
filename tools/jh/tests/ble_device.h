#ifndef BLE_DEVICE_H
#define BLE_DEVICE_H
/* A peripheral with JH BLE Stream v1 for the tests of its verifiers: the
 * fixture firmware of tests/hardware/bluetooth_stream or the command router
 * of example 26, as it should behave or with one fault. */
#include "jh_ble_stream.h"

#define QUEUE_SLOTS 32u
#define RX_DEPTH 8u
#define ATTEMPTS 5u
#define BACKOFF_MS 30000u
#define WIRE_MAX 560u

typedef enum {
  FAULT_NONE,
  FAULT_VERSION, /* The version characteristic names another one. */
  FAULT_LOW_MTU,
  FAULT_BAD_PROOF,      /* The HELLO_ACK proof is wrong. */
  FAULT_REUSED_SESSION, /* Every handshake has the same identifier. */
  FAULT_WRONG_RUNTIME,
  FAULT_KEEPS_LINK, /* A restart leaves the link up. */
  FAULT_NO_RESTART_COUNT,
  FAULT_SAME_BOOT,        /* The watchdog reset keeps the boot identifier. */
  FAULT_STALE_GENERATION, /* Stream misses a new BLE generation. */
  FAULT_CORRUPT_ECHO,     /* One echo of the stream differs. */
  FAULT_SLOW,             /* Every echo takes too long for the rate. */
  FAULT_KEEPS_NEWEST,     /* A full RX queue drops its oldest frames. */
  FAULT_ANSWERS_REPLAY,
  FAULT_ANSWERS_FORGED,
  FAULT_NO_BACKOFF,       /* A HELLO is answered during the backoff. */
  FAULT_BAD_TAG,          /* One DATA frame of the device has a wrong tag. */
  FAULT_COUNTER_GAP,      /* The device skips a DATA counter. */
  FAULT_READY_BOARD,      /* The ready event names another board. */
  FAULT_ALLOWS_FORBIDDEN, /* The source policy is not applied. */
  FAULT_WRONG_COUNTER     /* The metadata names another DATA counter. */
} fault_t;

typedef struct {
  uint32_t ready_ms;
  size_t size;
  uint8_t data[JH_BLE_STREAM_FRAME_MAX];
} notification_t;

typedef struct {
  fault_t fault;
  bool commands; /* The command router of example 26, not the fixture. */
  uint32_t now;
  bool connected, leaving;
  notification_t queue[QUEUE_SLOTS];
  size_t head, count;
  bool authenticated;
  uint8_t session[8], client_nonce[32], device_nonce[32];
  uint8_t key_d2c[32], key_c2d[32];
  uint64_t rx, tx;
  uint32_t handshakes, failures, backoff_until;
  bool backing_off;
  uint32_t stats[11];
  uint64_t boot_id;
  uint8_t reset_reason;
  bool holding, overflowed;
  uint32_t hold_until;
  jh_ble_payload_t held[RX_DEPTH];
  size_t held_count;
  uint32_t soak_echoes, command_writes;
  /* The command router. */
  uint8_t wire[WIRE_MAX];
  size_t wire_size;
  uint64_t first_counter;
  uint32_t calls;
} device_t;

enum {
  RX_QUEUE,
  TX_QUEUE,
  RECEIVED,
  ECHOED,
  OVERFLOWS,
  DROPPED_RX,
  DROPPED_TX,
  RESTARTS,
  LIFECYCLE_FAILURES,
  BLE_GENERATION,
  STREAM_GENERATION
};

/* Start device with fault, as the command router with commands. */
void ble_device_reset(device_t *device, fault_t fault, bool commands);
/* The link of a host that reaches device directly; its clock is that of the
 * device and moves only with the calls. */
jh_ble_link_t ble_device_link(device_t *device);
/* What a host stack between a verifier and the device calls. */
void ble_device_connect(device_t *device);
void ble_device_write(device_t *device, const uint8_t *data, size_t size,
                      bool command);
/* Take the oldest notification that is due into data of
 * JH_BLE_STREAM_FRAME_MAX bytes; false when none is. */
bool ble_device_take(device_t *device, uint8_t *data, size_t *size);
/* Let what the clock of the device ends happen. */
void ble_device_tick(device_t *device);
#endif
