#include "jh_verify_session.h"
#include "hal/system/hal_system.h"
#include "jh_python_repr.h"
#include <stdio.h>
#include <string.h>

/* The bytes a timeout diagnostic shows from the end of the partial line. */
#define READ_ERROR_TAIL 80u

/* The I/O of jh_verify_open: context is the session. */
static jb_serial_t *port_of(void *context) {
  return ((jh_verify_session_t *)context)->port;
}

static hal_status_t serial_read(void *context, void *data, size_t size,
                                uint32_t timeout_ms, size_t *count) {
  return jb_serial_read(port_of(context), data, size, timeout_ms, count);
}

static hal_status_t serial_write(void *context, const void *data, size_t size,
                                 uint32_t timeout_ms, size_t *count) {
  return jb_serial_write(port_of(context), data, size, timeout_ms, count);
}

static hal_status_t serial_lines(void *context, bool dtr, bool rts) {
  return jb_serial_set_lines(port_of(context), dtr, rts);
}

static hal_status_t serial_format(void *context,
                                  const jb_serial_format_t *format) {
  return jb_serial_set_format(port_of(context), format);
}

static hal_status_t serial_hangup(void *context, bool hangup) {
  return jb_serial_set_hangup(port_of(context), hangup);
}

static void serial_close(void *context) {
  jh_verify_session_t *session = context;
  jb_serial_close(session->port);
  session->port = NULL;
}

/* Open the device of the session and set DTR and RTS together; a port
 * without modem lines stays open without them. */
static hal_status_t serial_open(void *context) {
  jh_verify_session_t *session = context;
  hal_status_t status = jb_serial_open(jb_string_data(&session->device),
                                       session->baud, &session->port);
  if (status != HAL_OK)
    return status;
  status = jh_verify_set_lines(session, session->raise, session->raise);
  if (status == HAL_EUNSUPPORTED)
    return HAL_OK;
  if (status != HAL_OK)
    serial_close(session);
  return status;
}

static uint32_t host_clock(void *context) {
  (void)context;
  return hal_millis();
}

static void host_sleep(void *context, uint32_t ms) {
  (void)context;
  hal_delay_ms(ms);
}

/* Open the port, trying again every JH_VERIFY_RECONNECT_STEP_MS until
 * timeout_ms passed since started_ms, the last time at the deadline. The
 * status of the last attempt; HAL_OK and HAL_ENOMEM end the tries at once. */
static hal_status_t open_until(jh_verify_session_t *session,
                               uint32_t started_ms, uint32_t timeout_ms) {
  for (;;) {
    const hal_status_t status = session->io.open(session->io.context);
    if (status == HAL_OK || status == HAL_ENOMEM)
      return status;
    const uint32_t elapsed = jh_verify_now(session) - started_ms;
    if (elapsed >= timeout_ms)
      return status;
    const uint32_t left = timeout_ms - elapsed;
    jh_verify_sleep(session, left < JH_VERIFY_RECONNECT_STEP_MS
                                 ? left
                                 : JH_VERIFY_RECONNECT_STEP_MS);
  }
}

hal_status_t jh_verify_open(jh_verify_session_t *session, const char *device,
                            uint32_t baud, bool raise, uint32_t wait_ms) {
  const jh_verify_io_t io = {.read = serial_read,
                             .write = serial_write,
                             .set_lines = serial_lines,
                             .set_format = serial_format,
                             .set_hangup = serial_hangup,
                             .open = serial_open,
                             .close = serial_close,
                             .clock_ms = host_clock,
                             .sleep_ms = host_sleep,
                             .context = session};
  jh_verify_attach(session, &io);
  session->baud = baud;
  session->raise = raise;
  hal_status_t status = jb_string_init(&session->device, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_assign(&session->device, device, strlen(device));
  const uint32_t started = jh_verify_now(session);
  if (status == HAL_OK)
    status = open_until(session, started, wait_ms);
  session->waited_ms = jh_verify_now(session) - started;
  if (status != HAL_OK)
    jh_verify_close(session);
  return status;
}

void jh_verify_attach(jh_verify_session_t *session, const jh_verify_io_t *io) {
  memset(session, 0, sizeof *session);
  session->io = *io;
  session->read_step_ms = JH_VERIFY_READ_STEP_MS;
}

void jh_verify_close(jh_verify_session_t *session) {
  jb_serial_close(session->port);
  session->port = NULL;
  jb_string_destroy(&session->device);
  session->start = session->end = 0;
}

hal_status_t jh_verify_reconnect(jh_verify_session_t *session,
                                 uint32_t timeout_ms) {
  return jh_verify_reconnect_after(session, JH_VERIFY_RECONNECT_PAUSE_MS,
                                   timeout_ms);
}

hal_status_t jh_verify_reconnect_after(jh_verify_session_t *session,
                                       uint32_t pause_ms, uint32_t timeout_ms) {
  if (session->io.open == NULL || session->io.close == NULL)
    return HAL_EUNSUPPORTED;
  session->io.close(session->io.context);
  session->start = session->end = 0;
  jh_verify_sleep(session, pause_ms);
  const hal_status_t status =
      open_until(session, jh_verify_now(session), timeout_ms);
  return status == HAL_OK || status == HAL_ENOMEM ? status : HAL_ETIMEOUT;
}

hal_status_t jh_verify_reopen(jh_verify_session_t *session, uint32_t started_ms,
                              uint32_t timeout_ms) {
  if (session->io.open == NULL || session->io.close == NULL)
    return HAL_EUNSUPPORTED;
  session->io.close(session->io.context);
  session->start = session->end = 0;
  const uint32_t elapsed = jh_verify_now(session) - started_ms;
  if (elapsed >= timeout_ms)
    return HAL_ETIMEOUT;
  /* A device that fails at once is not opened again in a busy loop. */
  const uint32_t left = timeout_ms - elapsed;
  jh_verify_sleep(session, left < JH_VERIFY_RECONNECT_STEP_MS
                               ? left
                               : JH_VERIFY_RECONNECT_STEP_MS);
  const hal_status_t status = open_until(session, started_ms, timeout_ms);
  return status == HAL_OK || status == HAL_ENOMEM ? status : HAL_ETIMEOUT;
}

hal_status_t jh_verify_wait_quiet(jh_verify_session_t *session,
                                  uint32_t started_ms, uint32_t timeout_ms,
                                  uint32_t quiet_ms) {
  session->start = session->end = 0;
  uint32_t quiet_since = jh_verify_now(session);
  for (;;) {
    const uint32_t now = jh_verify_now(session);
    if (now - quiet_since >= quiet_ms)
      return HAL_OK;
    if (now - started_ms >= timeout_ms)
      return HAL_ETIMEOUT;
    uint32_t wait = quiet_ms - (now - quiet_since);
    const uint32_t left = timeout_ms - (now - started_ms);
    wait = wait < left ? wait : left;
    size_t count = 0;
    const hal_status_t status = session->io.read(
        session->io.context, session->buffer, sizeof session->buffer,
        wait < JH_VERIFY_READ_STEP_MS ? wait : JH_VERIFY_READ_STEP_MS, &count);
    if (status == HAL_OK && count != 0)
      quiet_since = jh_verify_now(session);
    else if (status != HAL_OK && status != HAL_ETIMEOUT && status != HAL_EAGAIN)
      return status;
  }
}

uint32_t jh_verify_now(const jh_verify_session_t *session) {
  return session->io.clock_ms(session->io.context);
}

void jh_verify_sleep(const jh_verify_session_t *session, uint32_t ms) {
  session->io.sleep_ms(session->io.context, ms);
}

hal_status_t jh_verify_set_lines(jh_verify_session_t *session, bool dtr,
                                 bool rts) {
  return session->io.set_lines(session->io.context, dtr, rts);
}

hal_status_t jh_verify_set_format(jh_verify_session_t *session,
                                  const jb_serial_format_t *format) {
  return session->io.set_format != NULL
             ? session->io.set_format(session->io.context, format)
             : HAL_EUNSUPPORTED;
}

hal_status_t jh_verify_set_hangup(jh_verify_session_t *session, bool hangup) {
  return session->io.set_hangup != NULL
             ? session->io.set_hangup(session->io.context, hangup)
             : HAL_EUNSUPPORTED;
}

hal_status_t jh_verify_discard_input(jh_verify_session_t *session) {
  session->start = session->end = 0;
  for (size_t dropped = 0;;) {
    size_t count = 0;
    const hal_status_t status =
        session->io.read(session->io.context, session->buffer,
                         sizeof session->buffer, 0, &count);
    if (status == HAL_EAGAIN || status == HAL_ETIMEOUT ||
        (status == HAL_OK && count == 0))
      return HAL_OK;
    if (status != HAL_OK)
      return status;
    if (count > JH_VERIFY_DISCARD_LIMIT - dropped)
      return HAL_EOVERFLOW;
    dropped += count;
  }
}

hal_status_t jh_verify_write(jh_verify_session_t *session, const void *data,
                             size_t size) {
  const char *next = data;
  while (size != 0) {
    size_t count = 0;
    const hal_status_t status = session->io.write(
        session->io.context, next, size, JH_VERIFY_WRITE_TIMEOUT_MS, &count);
    if (status != HAL_OK)
      return status;
    if (count == 0 || count > size)
      return HAL_EIO;
    next += count;
    size -= count;
  }
  return HAL_OK;
}

hal_status_t jh_verify_write_repeated(jh_verify_session_t *session,
                                      const char *command) {
  const hal_status_t status =
      jh_verify_write(session, command, strlen(command));
  return status == HAL_ETIMEOUT ? HAL_OK : status;
}

/* Move buffered bytes into line through a line feed or up to limit. */
static hal_status_t take_buffered(jh_verify_session_t *session, size_t limit,
                                  jb_string_t *line, bool *complete) {
  const unsigned char *begin = session->buffer + session->start;
  size_t available = session->end - session->start;
  const size_t room = limit - jb_string_size(line);
  if (available > room)
    available = room;
  const unsigned char *feed = memchr(begin, '\n', available);
  const size_t take = feed != NULL ? (size_t)(feed - begin) + 1u : available;
  const hal_status_t status = jb_string_append(line, (const char *)begin, take);
  if (status != HAL_OK)
    return status;
  session->start += take;
  *complete = feed != NULL;
  return HAL_OK;
}

typedef struct {
  uint32_t started_ms, timeout_ms;
  jh_verify_idle_t idle; /* NULL, or called before each read. */
  void *context;
} wait_t;

/* HAL_OK with the next bytes read ahead, HAL_EAGAIN when none arrived within
 * wait_ms. */
static hal_status_t read_ahead(jh_verify_session_t *session, uint32_t wait_ms) {
  size_t count = 0;
  const hal_status_t status =
      session->io.read(session->io.context, session->buffer,
                       sizeof session->buffer, wait_ms, &count);
  if (status == HAL_ETIMEOUT || (status == HAL_OK && count == 0))
    return HAL_EAGAIN;
  if (status != HAL_OK)
    return status;
  session->start = 0;
  session->end =
      count < sizeof session->buffer ? count : sizeof session->buffer;
  return HAL_OK;
}

/* Before the deadline of wait, call idle and read ahead; HAL_ETIMEOUT past
 * it. Without wait, HAL_ETIMEOUT when no byte is there yet. */
static hal_status_t fill(jh_verify_session_t *session, const wait_t *wait) {
  if (wait == NULL) {
    const hal_status_t status = read_ahead(session, 0);
    return status == HAL_EAGAIN ? HAL_ETIMEOUT : status;
  }
  uint32_t elapsed = jh_verify_now(session) - wait->started_ms;
  const hal_status_t status = elapsed < wait->timeout_ms && wait->idle != NULL
                                  ? wait->idle(session, wait->context)
                                  : HAL_OK;
  if (status != HAL_OK)
    return status;
  elapsed = jh_verify_now(session) - wait->started_ms;
  if (elapsed >= wait->timeout_ms)
    return HAL_ETIMEOUT;
  const uint32_t left = wait->timeout_ms - elapsed;
  return read_ahead(
      session, left < session->read_step_ms ? left : session->read_step_ms);
}

/* Append to line, shorter than limit, through the next line feed. */
static hal_status_t complete_line(jh_verify_session_t *session,
                                  const wait_t *wait, size_t limit,
                                  jb_string_t *line) {
  for (;;) {
    hal_status_t status =
        session->start < session->end ? HAL_OK : fill(session, wait);
    if (status == HAL_EAGAIN)
      continue;
    bool complete = false;
    if (status == HAL_OK)
      status = take_buffered(session, limit, line, &complete);
    if (status != HAL_OK || complete)
      return status;
    if (jb_string_size(line) >= limit)
      return HAL_EOVERFLOW;
  }
}

hal_status_t jh_verify_read_line_busy(jh_verify_session_t *session,
                                      uint32_t started_ms, uint32_t timeout_ms,
                                      size_t limit, jh_verify_idle_t idle,
                                      void *context, jb_string_t *line) {
  if (limit == 0)
    return HAL_EINVAL;
  jb_string_clear(line);
  const wait_t wait = {started_ms, timeout_ms, idle, context};
  return complete_line(session, &wait, limit, line);
}

hal_status_t jh_verify_resume_line(jh_verify_session_t *session,
                                   uint32_t started_ms, uint32_t timeout_ms,
                                   size_t limit, jb_string_t *line) {
  const wait_t wait = {started_ms, timeout_ms, NULL, NULL};
  return jb_string_size(line) < limit
             ? complete_line(session, &wait, limit, line)
             : HAL_EINVAL;
}

hal_status_t jh_verify_waiting_line(jh_verify_session_t *session, size_t limit,
                                    jb_string_t *line) {
  return jb_string_size(line) < limit
             ? complete_line(session, NULL, limit, line)
             : HAL_EINVAL;
}

hal_status_t jh_verify_read_line(jh_verify_session_t *session,
                                 uint32_t started_ms, uint32_t timeout_ms,
                                 size_t limit, jb_string_t *line) {
  return jh_verify_read_line_busy(session, started_ms, timeout_ms, limit, NULL,
                                  NULL, line);
}

hal_status_t jh_verify_read_error(hal_status_t status, const jb_string_t *line,
                                  size_t limit, jb_string_t *out) {
  jb_string_clear(out);
  if (status == HAL_EOVERFLOW) {
    char text[64];
    (void)snprintf(text, sizeof text,
                   "line exceeds %zu bytes without a newline", limit);
    return jb_string_append(out, text, strlen(text));
  }
  if (status != HAL_ETIMEOUT)
    return jb_string_append(out, hal_status_to_string(status),
                            strlen(hal_status_to_string(status)));
  const size_t size = jb_string_size(line);
  const size_t tail = size > READ_ERROR_TAIL ? READ_ERROR_TAIL : size;
  const hal_status_t result = jb_string_append(out, "incomplete line: ", 17);
  const jb_json_span_t last = {jb_string_data(line) + (size - tail), tail};
  return result != HAL_OK ? result : jh_python_bytes_repr_append(out, last);
}
