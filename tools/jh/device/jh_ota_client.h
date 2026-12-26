#ifndef JH_OTA_CLIENT_H
#define JH_OTA_CLIENT_H

/** @file jh_ota_client.h
 * The steps of one OTA exchange with a device. jh_ota_upload takes them in
 * order; the hardware verifier of the OTA fixtures departs from them on
 * purpose. Every step names what it does in *operation. C11. */
#include "jh_ota_upload.h"

#include "hal/network/hal_tcp.h"
#include "hal/network/hal_udp.h"
#include "hal/network/ota/jh_ota_protocol.h"

#define JH_OTA_CONTROL_MAX 256u
/** The AUTH2 answer "201 <nonce> <tag>\n" with its NUL. */
#define JH_OTA_PROOF_BUFFER_SIZE                                               \
  (4u + JH_OTA_MD5_HEX_CHARS + 1u + JH_OTA_AUTH_TAG_HEX_CHARS + 2u)

typedef struct {
  /** Its host, ports, password, timeout and callbacks. */
  const jh_ota_upload_options_t *options;
  const char **operation;
  hal_net_endpoint_t device;
  hal_udp_socket_t control;
  hal_tcp_listener_t listener;
  hal_tcp_socket_t connection;
  jh_ota_invitation_t invitation; /**< What jh_ota_client_invite announces. */
  char key[JH_OTA_MD5_HEX_BUFFER_SIZE];
  char nonce[JH_OTA_MD5_HEX_BUFFER_SIZE]; /**< Of the device; "" for none. */
  char proof[JH_OTA_PROOF_BUFFER_SIZE];   /**< The line that answers nonce. */
  unsigned char reply[JH_OTA_CONTROL_MAX + 1u]; /**< The last control line. */
  unsigned char stream[64]; /**< Bytes read ahead from the device. */
  size_t next, end;
  size_t acknowledged; /**< Image bytes the device acknowledged. */
  bool closed;         /**< The device ended the TCP stream. */
} jh_ota_client_t;

/** Start a client of options, which must outlive it, without opening a
 * socket. Call jh_ota_client_close also after a failure. */
hal_status_t jh_ota_client_init(jh_ota_client_t *client,
                                const jh_ota_upload_options_t *options,
                                const char **operation);
/** Release the sockets and wipe the key. */
void jh_ota_client_close(jh_ota_client_t *client);

/** Name operation and return status. */
hal_status_t jh_ota_client_failed(jh_ota_client_t *client,
                                  const char *operation, hal_status_t status);
/** HAL_ECANCELED once the canceled callback asks for it. */
hal_status_t jh_ota_client_check(jh_ota_client_t *client);

/** Put the size and the MD5 of image into the invitation. */
hal_status_t jh_ota_client_announce(jh_ota_client_t *client,
                                    const unsigned char *image, size_t length);
/** Resolve the host, listen for the device and open the control socket. */
hal_status_t jh_ota_client_open(jh_ota_client_t *client);
/** Open the control socket on another port: to the device, what the client
 * sends next comes from a stranger. */
hal_status_t jh_ota_client_open_control(jh_ota_client_t *client);

/** Send the invitation and take the answer: a challenge into nonce, or the
 * permission to transfer without one when the password is empty. */
hal_status_t jh_ota_client_invite(jh_ota_client_t *client);
/** Form the proof of the password for nonce. */
hal_status_t jh_ota_client_form_proof(jh_ota_client_t *client);
/** Send proof and take the result. HAL_EAUTH when the device rejects it,
 * HAL_ESTATE when it does not start the update. */
hal_status_t jh_ota_client_send_proof(jh_ota_client_t *client);
/** Wait for the TCP connection of the device. */
hal_status_t jh_ota_client_accept(jh_ota_client_t *client);
/** Send the first length bytes of image, each chunk acknowledged. */
hal_status_t jh_ota_client_transfer(jh_ota_client_t *client,
                                    const unsigned char *image, size_t length);
/** Take the final confirmation of a whole image. */
hal_status_t jh_ota_client_confirm(jh_ota_client_t *client);

#endif
