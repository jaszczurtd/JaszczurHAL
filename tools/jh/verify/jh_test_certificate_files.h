#ifndef JH_TEST_CERTIFICATE_FILES_H
#define JH_TEST_CERTIFICATE_FILES_H
/** @file jh_test_certificate_files.h
 * The certificate files of the TLS peers of a hardware fixture, without the
 * types of BearSSL. C11. */
#include <jb/vector.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** The files of a TLS test in DER: a server certificate with its key, the CA
 * that signed it, and another CA that did not. Vectors of bytes. */
typedef struct {
  jb_vector_t server, key, ca, other_ca;
} jh_test_certificates_t;

/** Create the certificates of the server with dns and ipv4, all valid from
 * not_before through not_after. Destroy out also after a failure. */
hal_status_t jh_test_certificates_create(const char *dns, const uint8_t *ipv4,
                                         uint64_t not_before,
                                         uint64_t not_after,
                                         jh_test_certificates_t *out);
void jh_test_certificates_destroy(jh_test_certificates_t *certificates);

#ifdef __cplusplus
}
#endif

#endif
