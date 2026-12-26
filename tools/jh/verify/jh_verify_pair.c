/* The lines of a fixture with two devices, an initiator and a responder: both
 * ports read in turn by one thread, or two captured logs. */
#include "jh_failure.h"
#include "jh_python_repr.h"
#include "jh_verify.h"

/* The longest wait on one port before the other one is read again. */
#define TURN_MS 20u
/* How long the lines that have begun may go on after the end of the run. */
#define FINISH_MS 100u

typedef struct {
  const jh_verify_pair_t *pair;
  jh_verify_pair_take_t take;
  void *context;
  jh_verify_result_t *result;
  jb_string_t decoded;
  jb_string_t lines[JH_VERIFY_ROLES]; /* Partial lines of the ports. */
} watch_t;

const char *jh_verify_role_name(jh_verify_role_t role) {
  return role == JH_VERIFY_INITIATOR ? "initiator" : "responder";
}

void jh_verify_out_of_range(jb_vector_t *problems, hal_status_t *status,
                            jh_verify_role_t role, const char *what,
                            const char *name, jb_json_span_t digits) {
  jb_string_t text = {0};
  if (*status == HAL_OK)
    *status = jb_string_init(&text, jb_heap_allocator());
  jh_put(&text, status, jh_verify_role_name(role));
  jh_put(&text, status, " ");
  jh_put(&text, status, what);
  jh_put(&text, status, " out of range: ");
  jh_put(&text, status, name);
  jh_put_span(&text, status, digits);
  if (*status == HAL_OK)
    *status = jh_list_push_once(problems, jh_string_span(&text));
  jb_string_destroy(&text);
}

int jh_verify_compare_int64(const void *left, const void *right,
                            void *context) {
  (void)context;
  const int64_t a = *(const int64_t *)left, b = *(const int64_t *)right;
  return (a > b) - (a < b);
}

/* The status that ends the run, with a reason unless there is one. */
static hal_status_t stopped(const watch_t *watch, jh_verify_role_t role,
                            hal_status_t status) {
  jb_string_t *message = &watch->result->message;
  if (status == HAL_ENOMEM || jb_string_size(message) != 0)
    return status;
  const bool overlong = status == HAL_EOVERFLOW;
  hal_status_t reason = HAL_OK;
  jh_put(message, &reason, overlong ? "the " : "serial I/O failed on the ");
  jh_put(message, &reason, jh_verify_role_name(role));
  jh_put(message, &reason, overlong ? " sent " : " port");
  if (overlong) {
    jh_put_int64(message, &reason, JH_VERIFY_LINE_LIMIT);
    jh_put(message, &reason, " bytes without a line end");
  }
  return reason != HAL_OK ? reason : status;
}

static hal_status_t take_line(watch_t *watch, jh_verify_role_t role,
                              jb_json_span_t bytes) {
  if (bytes.length >= JH_VERIFY_LINE_LIMIT)
    return stopped(watch, role, HAL_EOVERFLOW);
  jb_json_span_t line = {0};
  const hal_status_t status = jh_python_decode(bytes, false, &watch->decoded);
  if (status != HAL_OK ||
      !jh_python_strip(jh_string_span(&watch->decoded), &line) ||
      line.length == 0)
    return status;
  if (watch->pair->echo != NULL)
    watch->pair->echo(jh_verify_role_name(role), line);
  return watch->take(watch->context, role, line);
}

/* The bytes of text before its first LF or CR; CRLF leaves an empty line
 * behind, which take_line skips. */
static size_t line_length(jb_json_span_t text) {
  size_t length = 0;
  while (length < text.length && text.data[length] != '\n' &&
         text.data[length] != '\r')
    ++length;
  return length;
}

/* Take the lines of text that have an end; rest receives what follows them. */
static hal_status_t take_lines(watch_t *watch, jh_verify_role_t role,
                               jb_json_span_t text, jb_json_span_t *rest) {
  hal_status_t status = HAL_OK;
  for (size_t length;
       status == HAL_OK && (length = line_length(text)) < text.length;) {
    status = take_line(watch, role, (jb_json_span_t){text.data, length});
    text.data += length + 1u;
    text.length -= length + 1u;
  }
  *rest = text;
  return status;
}

static hal_status_t take_port_lines(watch_t *watch, jh_verify_role_t role) {
  jb_string_t *line = &watch->lines[role];
  jb_json_span_t rest;
  hal_status_t status = take_lines(watch, role, jh_string_span(line), &rest);
  if (status == HAL_OK)
    status = jb_string_erase(line, 0, jb_string_size(line) - rest.length);
  return status == HAL_OK && rest.length >= JH_VERIFY_LINE_LIMIT
             ? stopped(watch, role, HAL_EOVERFLOW)
             : status;
}

static bool port_failed(hal_status_t read) {
  return read != HAL_OK && read != HAL_ETIMEOUT && read != HAL_EOVERFLOW;
}

/* The lines a port sends within turn_ms. The start of an unfinished line stays
 * in watch->lines. */
static hal_status_t listen(watch_t *watch, jh_verify_role_t role,
                           uint32_t turn_ms) {
  jh_verify_session_t *session = &watch->pair->sessions[role];
  const uint32_t started = jh_verify_now(session);
  hal_status_t status = HAL_OK, read = HAL_OK;
  while (status == HAL_OK && read != HAL_ETIMEOUT) {
    read = jh_verify_resume_line(session, started, turn_ms,
                                 JH_VERIFY_LINE_LIMIT, &watch->lines[role]);
    status = port_failed(read) ? stopped(watch, role, read)
                               : take_port_lines(watch, role);
  }
  return status;
}

/* The lines both ports hold when the run ends, one from each in turn, so a
 * device that keeps sending does not let in late lines of the other one. It
 * is left after JH_VERIFY_DISCARD_LIMIT bytes, more than a port holds. */
static hal_status_t drain(watch_t *watch) {
  size_t bytes[JH_VERIFY_ROLES] = {0};
  bool open[JH_VERIFY_ROLES] = {true, true};
  hal_status_t status = HAL_OK;
  for (int role = 0; status == HAL_OK && (open[0] || open[1]);
       role = (role + 1) % JH_VERIFY_ROLES) {
    if (!open[role])
      continue;
    jb_string_t *line = &watch->lines[role];
    const hal_status_t read = jh_verify_waiting_line(
        &watch->pair->sessions[role], JH_VERIFY_LINE_LIMIT, line);
    bytes[role] += jb_string_size(line);
    open[role] = read != HAL_ETIMEOUT && bytes[role] < JH_VERIFY_DISCARD_LIMIT;
    status = port_failed(read) ? stopped(watch, (jh_verify_role_t)role, read)
                               : take_port_lines(watch, (jh_verify_role_t)role);
  }
  return status;
}

/* Wait for a turn, but not past left_ms, for the end of the line that a port
 * began before the run ended, and take nothing after it. A line still cut off
 * when no time is left counts like the last line of a log. */
static hal_status_t finish_line(watch_t *watch, jh_verify_role_t role,
                                uint32_t left_ms) {
  jh_verify_session_t *session = &watch->pair->sessions[role];
  jb_string_t *line = &watch->lines[role];
  if (jb_string_size(line) == 0)
    return HAL_OK;
  const hal_status_t read =
      left_ms != 0
          ? jh_verify_resume_line(session, jh_verify_now(session),
                                  left_ms < TURN_MS ? left_ms : TURN_MS,
                                  JH_VERIFY_LINE_LIMIT, line)
          : jh_verify_waiting_line(session, JH_VERIFY_LINE_LIMIT, line);
  if (port_failed(read))
    return stopped(watch, role, read);
  const jb_json_span_t text = jh_string_span(line);
  const size_t length = line_length(text);
  if (read == HAL_ETIMEOUT && length == text.length && left_ms != 0)
    return HAL_OK;
  const hal_status_t status =
      take_line(watch, role, (jb_json_span_t){text.data, length});
  jb_string_clear(line);
  return status;
}

static hal_status_t watch_ports(watch_t *watch, uint32_t duration_ms) {
  jh_verify_session_t *sessions = watch->pair->sessions;
  hal_status_t status = HAL_OK;
  for (int role = 0; role < JH_VERIFY_ROLES; ++role) {
    status = jh_verify_drop_stale(&sessions[role], watch->result);
    if (status != HAL_OK)
      return stopped(watch, (jh_verify_role_t)role, status);
  }
  const uint32_t started = jh_verify_now(sessions);
  uint32_t elapsed = 0;
  for (int role = 0; elapsed < duration_ms && status == HAL_OK;
       role = (role + 1) % JH_VERIFY_ROLES) {
    const uint32_t left = duration_ms - elapsed;
    status =
        listen(watch, (jh_verify_role_t)role, left < TURN_MS ? left : TURN_MS);
    elapsed = jh_verify_now(sessions) - started;
  }
  if (status == HAL_OK)
    status = drain(watch);
  const uint32_t end = duration_ms + FINISH_MS;
  for (int role = 0;
       status == HAL_OK && (jb_string_size(&watch->lines[0]) != 0 ||
                            jb_string_size(&watch->lines[1]) != 0);
       role = (role + 1) % JH_VERIFY_ROLES) {
    elapsed = jh_verify_now(sessions) - started;
    status = finish_line(watch, (jh_verify_role_t)role,
                         elapsed < end ? end - elapsed : 0);
  }
  return status;
}

static hal_status_t watch_capture(watch_t *watch, jh_verify_role_t role) {
  jb_json_span_t rest;
  const hal_status_t status =
      take_lines(watch, role, watch->pair->captures[role], &rest);
  return status == HAL_OK ? take_line(watch, role, rest) : status;
}

hal_status_t jh_verify_pair_watch(const jh_verify_pair_t *pair,
                                  uint32_t duration_ms,
                                  jh_verify_pair_take_t take, void *context,
                                  jh_verify_result_t *result) {
  watch_t watch = {
      .pair = pair, .take = take, .context = context, .result = result};
  hal_status_t status = jb_string_init(&watch.decoded, jb_heap_allocator());
  for (int role = 0; role < JH_VERIFY_ROLES && status == HAL_OK; ++role)
    status = jb_string_init(&watch.lines[role], jb_heap_allocator());
  if (status == HAL_OK && pair->sessions != NULL)
    status = watch_ports(&watch, duration_ms);
  for (int role = 0;
       role < JH_VERIFY_ROLES && status == HAL_OK && pair->sessions == NULL;
       ++role)
    status = watch_capture(&watch, (jh_verify_role_t)role);
  for (int role = 0; role < JH_VERIFY_ROLES; ++role)
    jb_string_destroy(&watch.lines[role]);
  jb_string_destroy(&watch.decoded);
  return status;
}

hal_status_t jh_verify_pair_silent(const jh_verify_pair_t *pair,
                                   const char *what,
                                   jh_verify_result_t *result) {
  hal_status_t status = HAL_OK;
  jh_put(&result->message, &status, "no ");
  jh_put(&result->message, &status, what);
  jh_put(&result->message, &status, " from either device");
  if (status != HAL_OK)
    return status;
  return pair->sessions != NULL ? HAL_ETIMEOUT : HAL_ENOENT;
}
