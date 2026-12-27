#ifndef JH_VERIFY_SESSION_H
#define JH_VERIFY_SESSION_H
/** @file jh_verify_session.h
 * The serial session of a hardware fixture verifier: an exclusively opened
 * port, line reads bounded by a deadline and a length limit, and the host
 * clock. Tests replace the port and the clock through jh_verify_io_t. C11. */
#include <jb/serial.h>
#include <jb/string.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Longest line a verifier accepts by default, newline included. */
#define JH_VERIFY_LINE_LIMIT 4096u
/** Each read waits at most this long, unless a verifier sets less, so the
 * deadline is checked often. */
#define JH_VERIFY_READ_STEP_MS 100u
/** A write that makes no progress for this long fails. */
#define JH_VERIFY_WRITE_TIMEOUT_MS 5000u
/** Most bytes jh_verify_discard_input drops, as jh monitor does on open. */
#define JH_VERIFY_DISCARD_LIMIT (1024u * 1024u)
/** Longest timeout of a session: elapsed time is the uint32_t difference of
 * two readings of the millisecond clock, which stays correct up to half its
 * range, and jb_serial_read takes at most INT32_MAX. */
#define JH_VERIFY_TIMEOUT_MAX 2147483647u
/** jh_verify_reconnect waits this long after closing the port, then tries to
 * open it every JH_VERIFY_RECONNECT_STEP_MS. */
#define JH_VERIFY_RECONNECT_PAUSE_MS 500u
#define JH_VERIFY_RECONNECT_STEP_MS 100u

/** Port and clock operations of a session. read, write, set_lines, set_format
 * and set_hangup behave as jb_serial_read, jb_serial_write,
 * jb_serial_set_lines, jb_serial_set_format and jb_serial_set_hangup. */
typedef struct {
  hal_status_t (*read)(void *context, void *data, size_t size,
                       uint32_t timeout_ms, size_t *count);
  hal_status_t (*write)(void *context, const void *data, size_t size,
                        uint32_t timeout_ms, size_t *count);
  hal_status_t (*set_lines)(void *context, bool dtr, bool rts);
  /** NULL, as set_hangup, when the port keeps its frame and hangup setting. */
  hal_status_t (*set_format)(void *context, const jb_serial_format_t *format);
  hal_status_t (*set_hangup)(void *context, bool hangup);
  /** Open the closed port again, with DTR and RTS raised; NULL, with close,
   * when the port cannot be reopened. */
  hal_status_t (*open)(void *context);
  void (*close)(void *context);
  uint32_t (*clock_ms)(void *context); /**< Monotonic, wrapping. */
  void (*sleep_ms)(void *context, uint32_t ms);
  void *context;
} jh_verify_io_t;

/** One open port and the bytes read ahead of the current line. The I/O of
 * jh_verify_open points at the session, which must not move while open. */
typedef struct {
  jh_verify_io_t io;
  jb_serial_t *port;  /**< Owned by the session; NULL with test I/O. */
  jb_string_t device; /**< The name jh_verify_open opened. */
  uint32_t baud;
  bool raise; /**< Every open raises DTR and RTS; otherwise both stay low. */
  uint32_t waited_ms; /**< How long jh_verify_open waited for the port. */
  /** Longest wait of one read: JH_VERIFY_READ_STEP_MS, or less for a verifier
   * whose idle callback has other work that must not wait. */
  uint32_t read_step_ms;
  unsigned char buffer[256];
  size_t start, end;
} jh_verify_session_t;

/** Open device at baud for exclusive use. With raise, DTR and RTS go up, as
 * pyserial does on open; without it both end low. Linux raises both lines on
 * every open and they drop together in one request, so the port never passes
 * through DTR low with RTS high, which resets an ESP32-S3 on its USB
 * Serial/JTAG port. A port without modem lines, such as a pseudo terminal,
 * stays open without them. A device that is still enumerating is tried again
 * every JH_VERIFY_RECONNECT_STEP_MS until wait_ms passed; 0 tries once. On
 * failure the session holds no port and the status of the last attempt is
 * returned. */
hal_status_t jh_verify_open(jh_verify_session_t *session, const char *device,
                            uint32_t baud, bool raise, uint32_t wait_ms);

/** Use io instead of a serial port. Members other than open, close,
 * set_format and set_hangup must be non-NULL. */
void jh_verify_attach(jh_verify_session_t *session, const jh_verify_io_t *io);

/** Close the port of jh_verify_open. A closed or attached session is
 * accepted. */
void jh_verify_close(jh_verify_session_t *session);

/** Close the port, as before a device restarts, wait
 * JH_VERIFY_RECONNECT_PAUSE_MS, then try to open it again until timeout_ms
 * passed, at most JH_VERIFY_TIMEOUT_MAX, the last time at the deadline: a
 * restarting device enumerates again under the same name. HAL_ETIMEOUT when
 * it did not, HAL_ENOMEM at once when an open runs out of memory,
 * HAL_EUNSUPPORTED for I/O without open. */
hal_status_t jh_verify_reconnect(jh_verify_session_t *session,
                                 uint32_t timeout_ms);

/** jh_verify_reconnect that waits pause_ms after closing the port, as while
 * a closed port must keep its lines. */
hal_status_t jh_verify_reconnect_after(jh_verify_session_t *session,
                                       uint32_t pause_ms, uint32_t timeout_ms);

/** Close the port after a failed read and open it again, as for a device
 * that restarted on its own: tries every JH_VERIFY_RECONNECT_STEP_MS until
 * timeout_ms passed since started_ms. HAL_ETIMEOUT when the device did not
 * return, HAL_ENOMEM and HAL_EUNSUPPORTED as for jh_verify_reconnect. */
hal_status_t jh_verify_reopen(jh_verify_session_t *session, uint32_t started_ms,
                              uint32_t timeout_ms);

/** Drop what the device sends until quiet_ms passed without a byte, as the
 * burst of old reports a debug probe hands over after an upload. HAL_ETIMEOUT
 * when the device is not quiet before timeout_ms passed since started_ms;
 * another status comes from the port. */
hal_status_t jh_verify_wait_quiet(jh_verify_session_t *session,
                                  uint32_t started_ms, uint32_t timeout_ms,
                                  uint32_t quiet_ms);

uint32_t jh_verify_now(const jh_verify_session_t *session);
void jh_verify_sleep(const jh_verify_session_t *session, uint32_t ms);

/** Set DTR and RTS. */
hal_status_t jh_verify_set_lines(jh_verify_session_t *session, bool dtr,
                                 bool rts);

/** Change the speed and frame of the open port. HAL_EUNSUPPORTED for I/O
 * without set_format. */
hal_status_t jh_verify_set_format(jh_verify_session_t *session,
                                  const jb_serial_format_t *format);

/** Choose whether closing the port lowers DTR and RTS, as
 * jb_serial_set_hangup. HAL_EUNSUPPORTED for I/O without set_hangup and on
 * a host that has no such setting. */
hal_status_t jh_verify_set_hangup(jh_verify_session_t *session, bool hangup);

/** Drop the bytes read ahead and those the port already holds, as
 * reset_input_buffer() in pyserial. A device that keeps sending cannot hold
 * the session: HAL_EOVERFLOW when the port still has data after
 * JH_VERIFY_DISCARD_LIMIT dropped bytes. */
hal_status_t jh_verify_discard_input(jh_verify_session_t *session);

/** Write all size bytes. HAL_ETIMEOUT when the port accepts nothing for
 * JH_VERIFY_WRITE_TIMEOUT_MS. */
hal_status_t jh_verify_write(jh_verify_session_t *session, const void *data,
                             size_t size);

/** jh_verify_write of a command that the caller sends again until the device
 * answers. HAL_OK also when the port did not accept it in time, so the
 * deadline of the caller ends the wait and not one lost command. */
hal_status_t jh_verify_write_repeated(jh_verify_session_t *session,
                                      const char *command);

/** Read one line through its line feed into line, replacing its contents,
 * until timeout_ms passed since started_ms; timeout_ms is at most
 * JH_VERIFY_TIMEOUT_MAX. The deadline is checked before
 * every read, so a device that keeps sending bytes without a line feed still
 * times out. HAL_ETIMEOUT keeps the partial line in line. HAL_EOVERFLOW
 * reports limit bytes without a line feed; limit must be positive. Another
 * status comes from the port or from line. */
hal_status_t jh_verify_read_line(jh_verify_session_t *session,
                                 uint32_t started_ms, uint32_t timeout_ms,
                                 size_t limit, jb_string_t *line);

/** jh_verify_read_line that keeps what line holds, the start of a line whose
 * last read ended with HAL_ETIMEOUT, so a verifier can read two ports in
 * turn. The caller clears line after HAL_OK and HAL_EOVERFLOW. HAL_EINVAL
 * when line already holds limit bytes. */
hal_status_t jh_verify_resume_line(jh_verify_session_t *session,
                                   uint32_t started_ms, uint32_t timeout_ms,
                                   size_t limit, jb_string_t *line);

/** jh_verify_resume_line that takes only what the port already holds,
 * whatever the clock says: HAL_ETIMEOUT when that ends before the line. */
hal_status_t jh_verify_waiting_line(jh_verify_session_t *session, size_t limit,
                                    jb_string_t *line);

/** Called by jh_verify_read_line_busy before the deadline and before each
 * port read when no byte is read ahead, so a verifier can keep the device
 * busy while it waits. HAL_EAGAIN calls it again; another status other than
 * HAL_OK ends the read with that status. */
typedef hal_status_t (*jh_verify_idle_t)(jh_verify_session_t *session,
                                         void *context);

/** jh_verify_read_line that calls idle(session, context) before each port
 * read of an empty buffer; the deadline is checked again after idle returns,
 * so the read itself never starts past it. */
hal_status_t jh_verify_read_line_busy(jh_verify_session_t *session,
                                      uint32_t started_ms, uint32_t timeout_ms,
                                      size_t limit, jh_verify_idle_t idle,
                                      void *context, jb_string_t *line);

/** The diagnostic of a failed jh_verify_read_line, replacing out:
 * "incomplete line: <repr>" with the last 80 bytes for HAL_ETIMEOUT and
 * "line exceeds <limit> bytes without a newline" for HAL_EOVERFLOW. */
hal_status_t jh_verify_read_error(hal_status_t status, const jb_string_t *line,
                                  size_t limit, jb_string_t *out);

#ifdef __cplusplus
}
#endif

#endif
