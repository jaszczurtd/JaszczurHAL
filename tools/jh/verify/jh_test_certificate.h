#ifndef JH_TEST_CERTIFICATE_H
#define JH_TEST_CERTIFICATE_H
/** @file jh_test_certificate.h
 * X.509 certificates of a test CA for the TLS peers of a hardware fixture:
 * RSA keys of 2048 bits, signed with SHA-256, written in DER. C11. */
#include "jh_test_certificate_files.h"
#include <bearssl.h>
#include <jb/json.h>
#include <jb/vector.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define JH_TEST_KEY_BITS 2048u

/** An RSA key pair. secret and open point into the other members, so a key
 * must not move. */
typedef struct {
  br_rsa_private_key secret;
  br_rsa_public_key open;
  unsigned char secret_data[BR_RSA_KBUF_PRIV_SIZE(JH_TEST_KEY_BITS)];
  unsigned char open_data[BR_RSA_KBUF_PUB_SIZE(JH_TEST_KEY_BITS)];
} jh_test_key_t;

/** Generate key from the random source of the host. HAL_EIO without one. */
hal_status_t jh_test_key_generate(jh_test_key_t *key);

/** Replace der, a vector of bytes, with key in the PKCS#1 encoding of an RSA
 * private key. */
hal_status_t jh_test_key_encode(const jh_test_key_t *key, jb_vector_t *der);

/** What a certificate says besides its key. */
typedef struct {
  const char *subject, *issuer; /**< Common names, in UTF-8. */
  uint64_t not_before, not_after;
  /** The DNS name and IPv4 address of a server; both NULL for a CA, which
   * signs certificates of servers only. */
  const char *dns;
  const uint8_t *ipv4;
} jh_test_certificate_t;

/** Replace der, a vector of bytes, with certificate for the public key of
 * subject_key, signed by issuer_key. HAL_EOVERFLOW for names that leave no
 * room. */
hal_status_t jh_test_certificate_sign(const jh_test_certificate_t *certificate,
                                      const jh_test_key_t *subject_key,
                                      const jh_test_key_t *issuer_key,
                                      jb_vector_t *der);

/** What a TLS server presents: its certificate, that of its CA, and its key.
 * key points into decoder, so an identity must not move. */
typedef struct {
  br_x509_certificate chain[2];
  const br_rsa_private_key *key;
  br_skey_decoder_context decoder;
} jh_test_identity_t;

/** Fill identity from DER; the bytes of both certificates stay borrowed.
 * HAL_EPROTO when key is no RSA private key. */
hal_status_t jh_test_identity_load(jh_test_identity_t *identity,
                                   jb_json_span_t server, jb_json_span_t ca,
                                   jb_json_span_t key);

#ifdef __cplusplus
}
#endif

#endif
