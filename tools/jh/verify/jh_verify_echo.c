/* Echo exchanges of the USB CDC and UART fixtures: one thread writes the
 * payload and reads its echo in turn, so neither side of a device that
 * echoes as it reads waits for the other. */
#include "jh_json_digest.h"
#include "jh_verify.h"
#include <stdio.h>
#include <string.h>

/* Most bytes one write hands to the port, so reads come between them. */
#define WRITE_CHUNK 4096u
/* Most bytes one read takes: a step of a few milliseconds must drain what
 * a 3 Mbaud line or a full-speed USB device sends in it. */
#define READ_CHUNK 16384u
/* A write that makes no progress gives the reads their turn after this. */
#define WRITE_STEP_MS 1u

void jh_verify_pattern(unsigned char *data, size_t size, unsigned salt) {
  for (size_t i = 0; i < size; ++i)
    data[i] = (unsigned char)((i * 73u + salt * 29u) & 0xffu);
}

hal_status_t jh_verify_payload(jb_vector_t *payload, jh_verify_echo_t *echo,
                               unsigned salt) {
  hal_status_t status = jb_vector_init(payload, 1, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_vector_resize(payload, echo->size);
  if (status != HAL_OK)
    return status;
  jh_verify_pattern(jb_vector_at(payload, 0), echo->size, salt);
  echo->payload = jb_vector_at(payload, 0);
  return HAL_OK;
}

/* Compare count echoed bytes at echo->received with the expected ones. */
static void take(jh_verify_echo_t *echo, const unsigned char *data,
                 size_t count) {
  const unsigned char *expected =
      echo->expected != NULL ? echo->expected : echo->payload;
  for (size_t i = 0; i < count && echo->mismatch == echo->size; ++i)
    if (data[i] != expected[echo->received + i])
      echo->mismatch = echo->received + i;
  echo->received += count;
}

/* The echo the session already read ahead, as after a line that announced
 * the exchange. */
static void take_buffered(jh_verify_session_t *session,
                          jh_verify_echo_t *echo) {
  size_t count = session->end - session->start;
  if (count > echo->size)
    count = echo->size;
  take(echo, session->buffer + session->start, count);
  session->start += count;
}

static hal_status_t write_next(jh_verify_session_t *session,
                               jh_verify_echo_t *echo, size_t *written) {
  size_t size = echo->size - *written;
  if (size == 0)
    return HAL_OK;
  size = size < WRITE_CHUNK ? size : WRITE_CHUNK;
  size_t count = 0;
  const hal_status_t status =
      session->io.write(session->io.context, echo->payload + *written, size,
                        WRITE_STEP_MS, &count);
  if (status == HAL_ETIMEOUT || status == HAL_EAGAIN)
    return HAL_OK;
  if (status == HAL_OK && count > size)
    return HAL_EIO;
  *written += count;
  return status;
}

/* Read what came back; wait a step only when nothing is left to write. */
static hal_status_t read_next(jh_verify_session_t *session,
                              jh_verify_echo_t *echo, bool writing) {
  unsigned char data[READ_CHUNK];
  size_t size = echo->size - echo->received;
  size = size < sizeof data ? size : sizeof data;
  size_t count = 0;
  const hal_status_t status =
      session->io.read(session->io.context, data, size,
                       writing ? 0u : JH_VERIFY_READ_STEP_MS, &count);
  if (status == HAL_ETIMEOUT || status == HAL_EAGAIN)
    return HAL_OK;
  if (status == HAL_OK)
    take(echo, data, count < size ? count : size);
  return status;
}

/* Whether the host still writes elapsed_ms after the start. */
static bool writing(const jh_verify_echo_t *echo, size_t written,
                    uint32_t elapsed_ms) {
  return written < echo->size &&
         (echo->write_ms == 0 || elapsed_ms < echo->write_ms);
}

hal_status_t jh_verify_echo(jh_verify_session_t *session,
                            jh_verify_echo_t *echo) {
  echo->received = 0;
  echo->mismatch = echo->size;
  const uint32_t started = jh_verify_now(session);
  take_buffered(session, echo);
  /* Without a payload the device sends on its own. */
  size_t written = echo->payload != NULL ? 0 : echo->size;
  hal_status_t status = HAL_OK;
  uint32_t elapsed = 0;
  while (status == HAL_OK &&
         (echo->received < echo->size || writing(echo, written, elapsed))) {
    elapsed = jh_verify_now(session) - started;
    const bool write = writing(echo, written, elapsed);
    if (elapsed >= echo->pause_ms &&
        elapsed - echo->pause_ms >= echo->timeout_ms)
      status = HAL_ETIMEOUT;
    else if (write)
      status = write_next(session, echo, &written);
    else if (elapsed < echo->pause_ms)
      jh_verify_sleep(session, echo->pause_ms - elapsed);
    if (status == HAL_OK && elapsed >= echo->pause_ms &&
        echo->received < echo->size)
      status = read_next(session, echo, write);
  }
  echo->elapsed_ms = jh_verify_now(session) - started;
  return status;
}

/* The timeout or the first changed byte of an echo exchange. */
hal_status_t jh_verify_echo_failure(hal_status_t status,
                                    const jh_verify_echo_t *echo,
                                    jh_verify_result_t *result) {
  char text[96];
  if (status == HAL_ETIMEOUT) {
    (void)snprintf(text, sizeof text, "received %zu of %zu expected bytes",
                   echo->received, echo->size);
    return jh_verify_stop(result, status, text);
  }
  if (status != HAL_OK || echo->mismatch == echo->size)
    return status;
  (void)snprintf(text, sizeof text, "echo mismatch at byte %zu",
                 echo->mismatch);
  return jh_verify_fail(result, text);
}

/* The throughput of an exchange and the digest of its payload. */
hal_status_t jh_verify_add_echo(jh_verify_result_t *result,
                                const jh_verify_echo_t *echo) {
  const int64_t elapsed = echo->elapsed_ms != 0 ? echo->elapsed_ms : 1;
  char digest[65];
  jh_sha256_data_hex(echo->payload, echo->size, digest);
  hal_status_t status =
      jh_verify_add_number(result, "bytes", (int64_t)echo->size);
  if (status == HAL_OK)
    status = jh_verify_add_number(result, "elapsed_ms", echo->elapsed_ms);
  if (status == HAL_OK)
    status = jh_verify_add_number(result, "bytes_per_second",
                                  ((int64_t)echo->size * 1000 + elapsed / 2) /
                                      elapsed);
  return status != HAL_OK ? status
                          : jh_verify_add_text(result, "sha256",
                                               (jb_json_span_t){digest, 64});
}

hal_status_t jh_verify_exchange(jh_verify_session_t *session,
                                jh_verify_echo_t *echo,
                                jh_verify_result_t *result) {
  hal_status_t status = jh_verify_discard_input(session);
  if (status == HAL_OK)
    status = jh_verify_echo(session, echo);
  return jh_verify_echo_failure(status, echo, result);
}
