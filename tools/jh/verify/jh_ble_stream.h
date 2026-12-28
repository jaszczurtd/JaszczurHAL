#ifndef JH_BLE_STREAM_H
#define JH_BLE_STREAM_H
/** @file jh_ble_stream.h
 * The client side of JH BLE Stream v1 for the fixture verifiers: frames, the
 * mutual handshake with HMAC-SHA256 and DATA sealed with ChaCha20-Poly1305,
 * over a jh_ble_link_t. C11. */
#include "jh_ble_link.h"
#include "jh_verify.h"
#include <bearssl.h>

#ifdef __cplusplus
extern "C" {
#endif

#define JH_BLE_STREAM_VERSION 1u
/** Smallest ATT MTU that carries the handshake frames. */
#define JH_BLE_STREAM_MTU_MIN 81u
#define JH_BLE_STREAM_SESSION_SIZE 8u
#define JH_BLE_STREAM_NONCE_SIZE 32u
#define JH_BLE_STREAM_KEY_SIZE 32u
/** Largest payload of one DATA frame. */
#define JH_BLE_STREAM_PAYLOAD_MAX 128u
/** Largest frame: the header, the counter, a payload and its tag. */
#define JH_BLE_STREAM_FRAME_MAX 156u
/** How long a peripheral that must not answer is listened to. */
#define JH_BLE_STREAM_SILENCE_MS 600u

typedef enum {
  JH_BLE_FRAME_HELLO = 1,
  JH_BLE_FRAME_HELLO_ACK = 2,
  JH_BLE_FRAME_AUTH = 3,
  JH_BLE_FRAME_AUTH_ACK = 4,
  JH_BLE_FRAME_DATA = 5
} jh_ble_frame_t;

/** One payload, as a DATA frame carries it. */
typedef struct {
  uint8_t data[JH_BLE_STREAM_PAYLOAD_MAX];
  size_t size;
} jh_ble_payload_t;

/** A verifier run over one link. Its operations do nothing once the run
 * stopped: after a check that failed, which marks result, or a status other
 * than HAL_OK, which status keeps. */
typedef struct {
  const jh_ble_link_t *link;
  jh_verify_result_t *result;
  hal_status_t status;
  uint32_t timeout_ms; /**< --timeout-ms. */
  /** The session identifier and device nonce of every handshake so far. */
  jb_vector_t sessions, nonces;
  jb_string_t reason;    /**< Of a link operation that failed. */
  uint32_t mtu;          /**< Of the last connection; 0 when BlueZ keeps it. */
  uint16_t capabilities; /**< From the HELLO_ACK of the session. */
  uint8_t session[JH_BLE_STREAM_SESSION_SIZE];
  uint8_t client_nonce[JH_BLE_STREAM_NONCE_SIZE];
  uint8_t device_nonce[JH_BLE_STREAM_NONCE_SIZE];
  uint8_t key_d2c[JH_BLE_STREAM_KEY_SIZE], key_c2d[JH_BLE_STREAM_KEY_SIZE];
  uint64_t tx_counter, rx_counter;
  uint32_t auth_started_ms;    /**< When the last AUTH frame was written. */
  br_hmac_drbg_context random; /**< Of the client nonces. */
} jh_ble_stream_t;

hal_status_t jh_ble_stream_init(jh_ble_stream_t *stream,
                                const jh_ble_link_t *link, uint32_t timeout_ms,
                                jh_verify_result_t *result);
void jh_ble_stream_destroy(jh_ble_stream_t *stream);

/** Whether the run goes on. */
bool jh_ble_stream_ok(const jh_ble_stream_t *stream);
/** Fail the report with text; the run stops. */
void jh_ble_stream_fail(jh_ble_stream_t *stream, const char *text);
/** Fail the report with text followed by bytes as a Python bytes literal. */
void jh_ble_stream_fail_bytes(jh_ble_stream_t *stream, const char *text,
                              const uint8_t *bytes, size_t size);
/** Stop the run without a verdict. */
void jh_ble_stream_stop(jh_ble_stream_t *stream, hal_status_t status,
                        const char *text);
/** The status of a call of the status-returning helpers of jh_verify.h. */
void jh_ble_stream_keep(jh_ble_stream_t *stream, hal_status_t status);

uint32_t jh_ble_stream_now(const jh_ble_stream_t *stream);
/** Sleep until at_ms on the clock of the link, if that is still ahead. */
void jh_ble_stream_sleep_until(const jh_ble_stream_t *stream, uint32_t at_ms);

/** Connect, check the version and capabilities characteristics and the MTU,
 * then authenticate. A link that came up is closed again when a later step
 * stops the run. */
void jh_ble_stream_connect(jh_ble_stream_t *stream);
/** HELLO and AUTH on the open link, as a new session. With corrupt the AUTH
 * proof is wrong and the device must stay silent. */
void jh_ble_stream_authenticate(jh_ble_stream_t *stream, bool corrupt);
/** Write a HELLO with a fresh nonce without waiting for its answer. */
void jh_ble_stream_hello_only(jh_ble_stream_t *stream);

/** The DATA frame of payload with counter; with forge its tag is wrong.
 * frame has JH_BLE_STREAM_FRAME_MAX bytes. */
size_t jh_ble_stream_data_frame(const jh_ble_stream_t *stream,
                                const uint8_t *payload, size_t size,
                                uint64_t counter, bool forge, uint8_t *frame);
/** Write frame to RX as it is. */
void jh_ble_stream_write(jh_ble_stream_t *stream, const uint8_t *frame,
                         size_t size, bool command);
/** Send payload as the next DATA frame. */
void jh_ble_stream_send_only(jh_ble_stream_t *stream, const uint8_t *payload,
                             size_t size, bool command);
/** Take the next DATA frame of the device, at most timeout_ms from now. */
void jh_ble_stream_receive(jh_ble_stream_t *stream, uint32_t timeout_ms,
                           jh_ble_payload_t *payload);
/** Send payload and take the answer. */
void jh_ble_stream_send(jh_ble_stream_t *stream, const uint8_t *payload,
                        size_t size, jh_ble_payload_t *answer);
/** Send payload and require it back; failure names what did not. */
void jh_ble_stream_echo(jh_ble_stream_t *stream, const uint8_t *payload,
                        size_t size, bool command, const char *failure);
/** Send a command of text and require the answer text. */
void jh_ble_stream_expect(jh_ble_stream_t *stream, const uint8_t *command,
                          size_t size, const char *answer, const char *failure);

/** Require that no notification comes for ms and the link stays up. */
void jh_ble_stream_silence(jh_ble_stream_t *stream, uint32_t ms);
/** Require the link to be up during operation. */
void jh_ble_stream_connected(jh_ble_stream_t *stream, const char *operation);
/** Wait until the device dropped the link, then release it. */
void jh_ble_stream_await_disconnect(jh_ble_stream_t *stream);
/** Disconnect a link that must be up and require that it went down. */
void jh_ble_stream_disconnect(jh_ble_stream_t *stream);
/** Release the link at the end of a run, also one that stopped. */
void jh_ble_stream_close(jh_ble_stream_t *stream);
/** The address of the peripheral. */
void jh_ble_stream_address(jh_ble_stream_t *stream,
                           char out[JH_BLE_ADDRESS_SIZE]);

/** The session identifier as the little-endian integer the device prints. */
uint64_t jh_ble_stream_session_number(const jh_ble_stream_t *stream);
/** Handshakes so far. */
size_t jh_ble_stream_handshakes(const jh_ble_stream_t *stream);

#ifdef __cplusplus
}
#endif

#endif
