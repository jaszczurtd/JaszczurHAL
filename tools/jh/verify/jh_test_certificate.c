/* A DER writer for the few X.509 structures of the test certificates. It
 * fills its buffer from the end, so the length of a value is known when its
 * header is written; every structure therefore puts its last member first. */
#include "jh_test_certificate.h"
#include "hal/core/jh_endian.h"
#include "hal/time/jh_calendar.h"
#include <jb/allocator.h>
#include <jb/array.h>
#include <stdio.h>
#include <string.h>

enum {
  DER_BOOLEAN = 0x01,
  DER_INTEGER = 0x02,
  DER_BITS = 0x03,
  DER_OCTETS = 0x04,
  DER_UTF8 = 0x0C,
  DER_UTC_TIME = 0x17,
  DER_GENERAL_TIME = 0x18,
  DER_SEQUENCE = 0x30,
  DER_SET = 0x31,
  DER_NAME_DNS = 0x82,
  DER_NAME_IP = 0x87,
  DER_VERSION = 0xA0,
  DER_EXTENSIONS = 0xA3
};

#define SERIAL_BYTES 16u
#define PUBLIC_EXPONENT 65537u

/* rsaEncryption and sha256WithRSAEncryption, with their NULL parameters. */
static const unsigned char rsa_key[] = {0x30, 0x0D, 0x06, 0x09, 0x2A,
                                        0x86, 0x48, 0x86, 0xF7, 0x0D,
                                        0x01, 0x01, 0x01, 0x05, 0x00};
static const unsigned char rsa_sha256[] = {0x30, 0x0D, 0x06, 0x09, 0x2A,
                                           0x86, 0x48, 0x86, 0xF7, 0x0D,
                                           0x01, 0x01, 0x0B, 0x05, 0x00};
static const unsigned char common_name[] = {0x06, 0x03, 0x55, 0x04, 0x03};
static const unsigned char key_usage[] = {0x06, 0x03, 0x55, 0x1D, 0x0F};
static const unsigned char alternative_name[] = {0x06, 0x03, 0x55, 0x1D, 0x11};
static const unsigned char constraints[] = {0x06, 0x03, 0x55, 0x1D, 0x13};
static const unsigned char enabled[] = {DER_BOOLEAN, 1, 0xFF};

typedef struct {
  unsigned char data[2048];
  size_t at; /* The first byte written; sizeof data when empty. */
  bool full;
} der_t;

static void put(der_t *der, const void *bytes, size_t length) {
  if (length > der->at) {
    der->full = true;
    return;
  }
  der->at -= length;
  memcpy(der->data + der->at, bytes, length);
}

static void put_byte(der_t *der, unsigned char byte) { put(der, &byte, 1); }

/* Write the header of the value that was written since end. */
static void wrap(der_t *der, size_t end, unsigned char tag) {
  const size_t length = end - der->at;
  if (length >= 0x100u) {
    unsigned char bytes[2];
    jh_store_be16(bytes, (uint16_t)length);
    put(der, bytes, sizeof bytes);
    put_byte(der, 0x82);
  } else {
    put_byte(der, (unsigned char)length);
    if (length >= 0x80u)
      put_byte(der, 0x81);
  }
  put_byte(der, tag);
}

/* A positive INTEGER from its big-endian bytes. */
static void put_integer(der_t *der, const unsigned char *bytes, size_t length) {
  const size_t end = der->at;
  for (; length > 1 && *bytes == 0; --length)
    ++bytes;
  put(der, bytes, length);
  if ((*bytes & 0x80u) != 0)
    put_byte(der, 0);
  wrap(der, end, DER_INTEGER);
}

static void put_name(der_t *der, const char *name) {
  const size_t end = der->at;
  put(der, name, strlen(name));
  wrap(der, end, DER_UTF8);
  put(der, common_name, sizeof common_name);
  wrap(der, end, DER_SEQUENCE);
  wrap(der, end, DER_SET);
  wrap(der, end, DER_SEQUENCE);
}

/* UTCTime through 2049, then GeneralizedTime, as RFC 5280 requires. */
static hal_status_t put_time(der_t *der, uint64_t seconds) {
  jh_calendar_datetime_t time;
  const hal_status_t status =
      jh_calendar_epoch_to_datetime(seconds, 9999u, &time);
  if (status != HAL_OK)
    return status;
  char text[24];
  (void)snprintf(text, sizeof text, "%04u%02u%02u%02u%02u%02uZ", time.year,
                 time.month, time.day, time.hour, time.minute, time.second);
  const bool utc = time.year < 2050u;
  const char *shown = utc ? text + 2 : text;
  const size_t end = der->at;
  put(der, shown, strlen(shown));
  wrap(der, end, utc ? DER_UTC_TIME : DER_GENERAL_TIME);
  return HAL_OK;
}

static void put_public_key(der_t *der, const br_rsa_public_key *key) {
  const size_t end = der->at;
  put_integer(der, key->e, key->elen);
  put_integer(der, key->n, key->nlen);
  wrap(der, end, DER_SEQUENCE);
  put_byte(der, 0); /* No unused bits. */
  wrap(der, end, DER_BITS);
  put(der, rsa_key, sizeof rsa_key);
  wrap(der, end, DER_SEQUENCE);
}

/* The extension with the 5-byte identifier id whose value was written since
 * end. */
static void wrap_extension(der_t *der, size_t end, const unsigned char *id,
                           bool critical) {
  wrap(der, end, DER_OCTETS);
  if (critical)
    put(der, enabled, sizeof enabled);
  put(der, id, sizeof key_usage);
  wrap(der, end, DER_SEQUENCE);
}

static void put_authority(der_t *der) {
  /* keyCertSign and cRLSign. */
  static const unsigned char usage[] = {DER_BITS, 2, 1, 0x06};
  static const unsigned char path_length[] = {DER_INTEGER, 1, 0};
  size_t end = der->at;
  put(der, usage, sizeof usage);
  wrap_extension(der, end, key_usage, true);
  end = der->at;
  put(der, path_length, sizeof path_length);
  put(der, enabled, sizeof enabled);
  wrap(der, end, DER_SEQUENCE);
  wrap_extension(der, end, constraints, true);
}

static void put_server(der_t *der, const jh_test_certificate_t *certificate) {
  size_t end = der->at;
  wrap(der, end, DER_SEQUENCE); /* No CA. */
  wrap_extension(der, end, constraints, true);
  end = der->at;
  put(der, certificate->ipv4, 4);
  wrap(der, end, DER_NAME_IP);
  const size_t name_end = der->at;
  put(der, certificate->dns, strlen(certificate->dns));
  wrap(der, name_end, DER_NAME_DNS);
  wrap(der, end, DER_SEQUENCE);
  wrap_extension(der, end, alternative_name, false);
}

static bool random_init(br_hmac_drbg_context *random) {
  const br_prng_seeder seed = br_prng_seeder_system(NULL);
  br_hmac_drbg_init(random, &br_sha256_vtable, NULL, 0);
  return seed != NULL && seed(&random->vtable) != 0;
}

/* The part of the certificate that the issuer signs. */
static hal_status_t put_signed_part(der_t *der,
                                    const jh_test_certificate_t *certificate,
                                    const jh_test_key_t *key,
                                    const unsigned char *serial) {
  static const unsigned char version_3[] = {DER_INTEGER, 1, 2};
  const size_t end = der->at;
  if (certificate->dns != NULL)
    put_server(der, certificate);
  else
    put_authority(der);
  wrap(der, end, DER_SEQUENCE);
  wrap(der, end, DER_EXTENSIONS);
  put_public_key(der, &key->open);
  put_name(der, certificate->subject);
  const size_t validity_end = der->at;
  hal_status_t status = put_time(der, certificate->not_after);
  if (status == HAL_OK)
    status = put_time(der, certificate->not_before);
  if (status != HAL_OK)
    return status;
  wrap(der, validity_end, DER_SEQUENCE);
  put_name(der, certificate->issuer);
  put(der, rsa_sha256, sizeof rsa_sha256);
  put_integer(der, serial, SERIAL_BYTES);
  const size_t version_end = der->at;
  put(der, version_3, sizeof version_3);
  wrap(der, version_end, DER_VERSION);
  wrap(der, end, DER_SEQUENCE);
  return der->full ? HAL_EOVERFLOW : HAL_OK;
}

static bool sign(const der_t *part, const jh_test_key_t *key,
                 unsigned char signature[JH_TEST_KEY_BITS / 8u]) {
  unsigned char digest[br_sha256_SIZE];
  br_sha256_context hash;
  br_sha256_init(&hash);
  br_sha256_update(&hash, part->data + part->at, sizeof part->data - part->at);
  br_sha256_out(&hash, digest);
  return br_rsa_pkcs1_sign_get_default()(BR_HASH_OID_SHA256, digest,
                                         sizeof digest, &key->secret,
                                         signature) != 0;
}

/* Wrap the written members in the outer SEQUENCE and copy the result out. */
static hal_status_t finish(der_t *whole, jb_vector_t *out) {
  wrap(whole, sizeof whole->data, DER_SEQUENCE);
  if (whole->full)
    return HAL_EOVERFLOW;
  const size_t size = sizeof whole->data - whole->at;
  const hal_status_t status = jb_vector_resize(out, size);
  if (status == HAL_OK)
    memcpy(jb_vector_data(out), whole->data + whole->at, size);
  return status;
}

hal_status_t jh_test_certificate_sign(const jh_test_certificate_t *certificate,
                                      const jh_test_key_t *subject_key,
                                      const jh_test_key_t *issuer_key,
                                      jb_vector_t *der) {
  der_t part = {.at = sizeof part.data}, whole = {.at = sizeof whole.data};
  unsigned char serial[SERIAL_BYTES], signature[JH_TEST_KEY_BITS / 8u];
  br_hmac_drbg_context random;
  if (!random_init(&random))
    return HAL_EIO;
  br_hmac_drbg_generate(&random, serial, sizeof serial);
  const hal_status_t status =
      put_signed_part(&part, certificate, subject_key, serial);
  if (status != HAL_OK)
    return status;
  if (!sign(&part, issuer_key, signature))
    return HAL_EINTERNAL;
  put(&whole, signature, sizeof signature);
  put_byte(&whole, 0); /* No unused bits. */
  wrap(&whole, sizeof whole.data, DER_BITS);
  put(&whole, rsa_sha256, sizeof rsa_sha256);
  put(&whole, part.data + part.at, sizeof part.data - part.at);
  return finish(&whole, der);
}

hal_status_t jh_test_key_generate(jh_test_key_t *key) {
  br_hmac_drbg_context random;
  if (!random_init(&random))
    return HAL_EIO;
  return br_rsa_keygen_get_default()(
             &random.vtable, &key->secret, key->secret_data, &key->open,
             key->open_data, JH_TEST_KEY_BITS, PUBLIC_EXPONENT) != 0
             ? HAL_OK
             : HAL_EINTERNAL;
}

hal_status_t jh_test_key_encode(const jh_test_key_t *key, jb_vector_t *der) {
  unsigned char exponent[JH_TEST_KEY_BITS / 8u];
  const size_t length = br_rsa_compute_privexp_get_default()(
      exponent, &key->secret, PUBLIC_EXPONENT);
  if (length == 0)
    return HAL_EINTERNAL;
  const hal_status_t status = jb_vector_resize(
      der,
      br_encode_rsa_raw_der(NULL, &key->secret, &key->open, exponent, length));
  if (status == HAL_OK)
    (void)br_encode_rsa_raw_der(jb_vector_data(der), &key->secret, &key->open,
                                exponent, length);
  return status;
}

#define CA_NAME "JaszczurHAL ESP32 network test CA"
#define OTHER_CA_NAME "JaszczurHAL unrelated test CA"

static hal_status_t create_files(const char *dns, const uint8_t *ipv4,
                                 uint64_t not_before, uint64_t not_after,
                                 jh_test_key_t keys[3],
                                 jh_test_certificates_t *out) {
  enum { SERVER, CA, OTHER };
  const jh_test_certificate_t server = {dns,       CA_NAME, not_before,
                                        not_after, dns,     ipv4};
  const jh_test_certificate_t ca = {CA_NAME,   CA_NAME, not_before,
                                    not_after, NULL,    NULL};
  const jh_test_certificate_t other = {OTHER_CA_NAME, OTHER_CA_NAME, not_before,
                                       not_after,     NULL,          NULL};
  hal_status_t status = HAL_OK;
  for (size_t i = 0; i < 3 && status == HAL_OK; ++i)
    status = jh_test_key_generate(&keys[i]);
  if (status == HAL_OK)
    status = jh_test_certificate_sign(&server, &keys[SERVER], &keys[CA],
                                      &out->server);
  if (status == HAL_OK)
    status = jh_test_certificate_sign(&ca, &keys[CA], &keys[CA], &out->ca);
  if (status == HAL_OK)
    status = jh_test_certificate_sign(&other, &keys[OTHER], &keys[OTHER],
                                      &out->other_ca);
  return status == HAL_OK ? jh_test_key_encode(&keys[SERVER], &out->key)
                          : status;
}

hal_status_t jh_test_certificates_create(const char *dns, const uint8_t *ipv4,
                                         uint64_t not_before,
                                         uint64_t not_after,
                                         jh_test_certificates_t *out) {
  jh_test_key_t keys[3];
  jb_vector_t *const files[] = {&out->server, &out->key, &out->ca,
                                &out->other_ca};
  hal_status_t status = HAL_OK;
  *out = (jh_test_certificates_t){0};
  for (size_t i = 0; i < COUNTOF(files) && status == HAL_OK; ++i)
    status = jb_vector_init(files[i], 1, jb_heap_allocator());
  return status == HAL_OK
             ? create_files(dns, ipv4, not_before, not_after, keys, out)
             : status;
}

void jh_test_certificates_destroy(jh_test_certificates_t *certificates) {
  jb_vector_destroy(&certificates->server);
  jb_vector_destroy(&certificates->key);
  jb_vector_destroy(&certificates->ca);
  jb_vector_destroy(&certificates->other_ca);
}

/* BearSSL takes certificates through pointers to non-const bytes that it only
 * reads. */
static br_x509_certificate certificate_of(jb_json_span_t der) {
  return (br_x509_certificate){(unsigned char *)(uintptr_t)der.data,
                               der.length};
}

hal_status_t jh_test_identity_load(jh_test_identity_t *identity,
                                   jb_json_span_t server, jb_json_span_t ca,
                                   jb_json_span_t key) {
  identity->chain[0] = certificate_of(server);
  identity->chain[1] = certificate_of(ca);
  br_skey_decoder_init(&identity->decoder);
  br_skey_decoder_push(&identity->decoder, key.data, key.length);
  identity->key = br_skey_decoder_get_rsa(&identity->decoder);
  return identity->key != NULL ? HAL_OK : HAL_EPROTO;
}
