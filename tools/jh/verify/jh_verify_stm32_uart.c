/* tests/hardware/stm32_uart: hal_uart on a NUCLEO-G474RE over the ST-LINK
 * virtual COM port. After a boot window at 115200 the fixture answers line
 * commands at 3 Mbaud 8N1. Each check adds a line to the report, as the
 * Python verifier printed it: PASS, FAIL, or INFO for a check that does not
 * fail the run. */
#include "jh_failure.h"
#include "jh_python_repr.h"
#include "jh_verify.h"
#include <jb/array.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define APP_BAUD 3000000u
#define CONSOLE_BAUD 115200u
/* HAL_UART_RX_BUFFER_SIZE of the fixture. */
#define RX_RING 512u
#define SETTLE_MS 20u
#define SYNC_MS 6000u
#define WRITE_CHUNK 4096u
#define RECORD_FIELDS 12u

/* The run: its port, the host side of the line and the checks so far. A
 * failed port or allocation stops every later step. */
typedef struct {
  jh_verify_session_t *session;
  const jh_verify_options_t *options;
  hal_status_t status;
  uint32_t baud; /* Of the host side. */
  jb_string_t line, detail;
  jb_vector_t checks, failures; /* jb_string_t */
  uint64_t random;
} fx_t;

static bool running(const fx_t *fx) { return fx->status == HAL_OK; }

/* --- Frame formats --- */

typedef struct {
  const char *name;
  uint8_t bits;
  jb_serial_parity_t parity;
  uint8_t stop;
} format_t;

static const format_t formats[] = {
    {"8N1", 8, JB_SERIAL_PARITY_NONE, 1}, {"8N2", 8, JB_SERIAL_PARITY_NONE, 2},
    {"8E1", 8, JB_SERIAL_PARITY_EVEN, 1}, {"8O1", 8, JB_SERIAL_PARITY_ODD, 1},
    {"8E2", 8, JB_SERIAL_PARITY_EVEN, 2}, {"7E1", 7, JB_SERIAL_PARITY_EVEN, 1},
    {"7O1", 7, JB_SERIAL_PARITY_ODD, 1},  {"7N1", 7, JB_SERIAL_PARITY_NONE, 1},
    {"6E1", 6, JB_SERIAL_PARITY_EVEN, 1}, {"6O1", 6, JB_SERIAL_PARITY_ODD, 1}};
#define F8N1 (&formats[0])

static const format_t *find_format(const char *name) {
  for (size_t i = 0; i < COUNTOF(formats); ++i)
    if (strcmp(formats[i].name, name) == 0)
      return &formats[i];
  return F8N1;
}

/* Set the host side of the line, as a pyserial setting does: HAL_OK, or the
 * status the host refused the format with. */
static hal_status_t line_format(fx_t *fx, uint32_t baud, const format_t *format,
                                jb_serial_parity_t parity) {
  if (!running(fx))
    return fx->status;
  const jb_serial_format_t next = {baud, format->bits, parity, format->stop};
  const hal_status_t status = jh_verify_set_format(fx->session, &next);
  if (status == HAL_OK) {
    fx->baud = baud;
    jh_verify_sleep(fx->session, SETTLE_MS);
  }
  return status;
}

/* settings() of the Python verifier: the format, then the input dropped. */
static hal_status_t settings(fx_t *fx, uint32_t baud, const format_t *format) {
  const hal_status_t status = line_format(fx, baud, format, format->parity);
  if (status == HAL_OK)
    fx->status = jh_verify_discard_input(fx->session);
  return status;
}

/* settings() at baud in 8N1, which every host carries. */
static void settings_8n1(fx_t *fx, uint32_t baud) {
  const hal_status_t status = settings(fx, baud, F8N1);
  if (running(fx))
    fx->status = status;
}

/* --- Lines and bytes --- */

static void write_bytes(fx_t *fx, const void *data, size_t size) {
  if (running(fx))
    fx->status = jh_verify_write(fx->session, data, size);
}

static void send_line(fx_t *fx, const char *text) {
  char line[48];
  const int length = snprintf(line, sizeof line, "%s\n", text);
  if (length < 0 || (size_t)length >= sizeof line)
    fx->status = running(fx) ? HAL_EINVAL : fx->status;
  else
    write_bytes(fx, line, (size_t)length);
}

/* The last line without its line feed and the carriage returns before it. */
static jb_json_span_t line_text(const fx_t *fx) {
  jb_json_span_t text = jh_string_span(&fx->line);
  while (text.length != 0 && (text.data[text.length - 1] == '\n' ||
                              text.data[text.length - 1] == '\r'))
    --text.length;
  return text;
}

static bool starts_with(jb_json_span_t text, const char *prefix) {
  const size_t length = strlen(prefix);
  return text.length >= length && memcmp(text.data, prefix, length) == 0;
}

/* The next line until timeout_ms passed since started_ms; false at the
 * deadline. A line past the length limit is no reply and is skipped. */
static bool read_line(fx_t *fx, uint32_t started_ms, uint32_t timeout_ms) {
  while (running(fx)) {
    const hal_status_t status = jh_verify_read_line(
        fx->session, started_ms, timeout_ms, JH_VERIFY_LINE_LIMIT, &fx->line);
    if (status == HAL_OK)
      return true;
    if (status == HAL_ETIMEOUT)
      return false;
    if (status != HAL_EOVERFLOW)
      fx->status = status;
  }
  return false;
}

/* The first line that starts with prefix in timeout_ms. */
static bool expect(fx_t *fx, const char *prefix, uint32_t timeout_ms) {
  const uint32_t started = jh_verify_now(fx->session);
  while (read_line(fx, started, timeout_ms))
    if (starts_with(line_text(fx), prefix))
      return true;
  return false;
}

/* Write payload (NULL: nothing) and receive expected in timeout_ms; how many
 * bytes came back and the first that differs, as in jh_verify_echo_t. */
static void exchange(fx_t *fx, jh_verify_echo_t *echo) {
  if (!running(fx))
    return;
  const hal_status_t status = jh_verify_echo(fx->session, echo);
  if (status != HAL_ETIMEOUT)
    fx->status = status;
}

static bool exchanged(const jh_verify_echo_t *echo) {
  return echo->received == echo->size && echo->mismatch == echo->size;
}

/* One read of a capture: BLOCK_BYTES, or what came in BLOCK_MS, as a read
 * with the port timeout of the Python verifier. taken counts the bytes the
 * block already has. */
#define BLOCK_BYTES 256u
#define BLOCK_MS 200u
static void read_block(fx_t *fx, jb_string_t *out, size_t taken) {
  jh_verify_session_t *session = fx->session;
  const uint32_t started = jh_verify_now(session);
  while (running(fx) && taken < BLOCK_BYTES) {
    const uint32_t elapsed = jh_verify_now(session) - started;
    if (elapsed >= BLOCK_MS)
      return;
    size_t count = 0;
    const hal_status_t status =
        session->io.read(session->io.context, session->buffer,
                         BLOCK_BYTES - taken, BLOCK_MS - elapsed, &count);
    if (status == HAL_OK) {
      jh_put_span(out, &fx->status,
                  (jb_json_span_t){(const char *)session->buffer, count});
      taken += count;
    } else if (status != HAL_ETIMEOUT && status != HAL_EAGAIN)
      fx->status = status;
  }
}

/* Raw bytes in blocks for window_ms, or until a block brings stop when stop
 * is not NULL; the last block can end after the window. */
static void capture(fx_t *fx, jb_string_t *out, uint32_t window_ms,
                    const char *stop) {
  jh_verify_session_t *session = fx->session;
  const uint32_t started = jh_verify_now(session);
  size_t taken = session->end - session->start;
  jh_put_span(
      out, &fx->status,
      (jb_json_span_t){(const char *)session->buffer + session->start, taken});
  session->start = session->end = 0;
  while (running(fx) && jh_verify_now(session) - started < window_ms) {
    read_block(fx, out, taken < BLOCK_BYTES ? taken : BLOCK_BYTES);
    taken = 0;
    if (stop != NULL && jh_verify_search(jh_string_span(out), stop, NULL))
      return;
  }
}

/* xorshift64*: the random payloads, os.urandom() in the Python verifier. */
static void random_bytes(fx_t *fx, unsigned char *data, size_t size,
                         unsigned mask) {
  for (size_t i = 0; i < size; ++i) {
    fx->random ^= fx->random >> 12;
    fx->random ^= fx->random << 25;
    fx->random ^= fx->random >> 27;
    data[i] = (unsigned char)((fx->random * 2685821657736338717u) >> 56) &
              (unsigned char)mask;
  }
}

/* pattern() of the fixture's send paths. */
static void pattern(unsigned char *data, size_t size) {
  for (size_t i = 0; i < size; ++i)
    data[i] = (unsigned char)((i * 31u + (i >> 8)) & 0xffu);
}

/* stream_sum() of the fixture's duplex reader. */
static uint32_t stream_sum(const unsigned char *data, size_t size) {
  uint32_t total = 0;
  for (size_t i = 0; i < size; ++i)
    total = total * 31u + data[i];
  return total;
}

/* size bytes in the vector bytes, which this initializes; NULL after a
 * failed allocation. */
static unsigned char *buffer(fx_t *fx, jb_vector_t *bytes, size_t size) {
  if (running(fx))
    fx->status = jb_vector_init(bytes, 1, jb_heap_allocator());
  if (running(fx))
    fx->status = jb_vector_resize(bytes, size != 0 ? size : 1);
  return running(fx) ? jb_vector_at(bytes, 0) : NULL;
}

/* --- Reports --- */

typedef struct {
  const char *pattern; /* Of the line without its line feed. */
  const char *const *names;
  size_t count;
  unsigned texts; /* Bit i: field i is text. */
} kind_t;

typedef struct {
  char line[512]; /* The line the spans point into, cut at its size. */
  jb_json_span_t text[RECORD_FIELDS]; /* Into line. */
  int64_t value[RECORD_FIELDS];
  bool valid;
} record_t;

enum {
  ST_BAUD,
  ST_FMT,
  ST_SERIAL,
  ST_LEN,
  ST_UID,
  ST_ORE,
  ST_FE,
  ST_PE,
  ST_OVF,
  ST_TXFREE,
  ST_RTOS,
  ST_CLOCK
};
static const char *const stat_names[] = {"baud", "fmt",    "serial", "len",
                                         "uid",  "ore",    "fe",     "pe",
                                         "ovf",  "txfree", "rtos",   "clock"};
static const kind_t stat_kind = {
    "STAT baud=(\\d+) fmt=(\\w+) serial=([0-9A-F]+) len=(\\d+) "
    "uid=([0-9A-F]+) ore=(\\d+) fe=(\\d+) pe=(\\d+) ovf=(\\d+) "
    "txfree=(\\d+) rtos=(\\d) clock=(\\d+).*",
    stat_names, 12, (1u << ST_FMT) | (1u << ST_SERIAL) | (1u << ST_UID)};

enum { BOOT_RESET, BOOT_SERIAL, BOOT_LEN, BOOT_UID };
static const char *const boot_names[] = {"reset", "serial", "len", "uid"};
static const kind_t boot_kind = {
    ".*?JHUARTBOOT reset=(\\w+) serial=([0-9A-F]+) len=(\\d+) "
    "uid=([0-9A-F]+).*",
    boot_names, 4, (1u << BOOT_RESET) | (1u << BOOT_SERIAL) | (1u << BOOT_UID)};

enum {
  LOOP_SENT = 2,
  LOOP_GOT,
  LOOP_BAD,
  LOOP_OVF,
  LOOP_ORE,
  LOOP_FE,
  LOOP_PE
};
static const char *const loop_names[] = {"baud", "fmt", "sent", "got", "bad",
                                         "ovf",  "ore", "fe",   "pe",  "ms"};
static const kind_t loop_kind = {
    "OK loop1 baud=(\\d+) fmt=(\\w+) sent=(\\d+) got=(\\d+) bad=(\\d+) "
    "ovf=(\\d+) ore=(\\d+) fe=(\\d+) pe=(\\d+) ms=(\\d+).*",
    loop_names, 10, 1u << 1};

enum { DX_SENT, DX_GOT, DX_SUM, DX_PROBES, DX_REFUSED, DX_PROBE_US, DX_OVF };
static const char *const duplex_names[] = {
    "sent", "got", "sum", "probes", "refused", "probe_max_us", "ovf"};
static const kind_t duplex_kind = {
    "OK duplex sent=(\\d+) got=(\\d+) sum=([0-9a-f]{8}) probes=(\\d+) "
    "refused=(\\d+) probe_max_us=(\\d+) ovf=(\\d+).*",
    duplex_names, 7, 1u << DX_SUM};

static bool is_text(const kind_t *kind, size_t index) {
  return (kind->texts & (1u << index)) != 0;
}

/* The last line as a record of kind. */
static void parse(fx_t *fx, const kind_t *kind, record_t *record) {
  record->valid = false;
  if (!running(fx))
    return;
  bool matched = false;
  const jb_json_span_t text = line_text(fx);
  const size_t length =
      text.length < sizeof record->line ? text.length : sizeof record->line;
  memcpy(record->line, text.data, length);
  fx->status =
      jh_verify_fullmatch(kind->pattern, (jb_json_span_t){record->line, length},
                          record->text, kind->count, &matched);
  for (size_t i = 0; running(fx) && matched && i < kind->count; ++i) {
    record->value[i] = 0;
    if (!is_text(kind, i))
      matched =
          jh_verify_integers(&record->text[i], 1, &record->value[i]) == HAL_OK;
  }
  record->valid = running(fx) && matched;
}

static bool text_is(const record_t *record, size_t index, const char *text) {
  return record->valid && record->text[index].length == strlen(text) &&
         memcmp(record->text[index].data, text, strlen(text)) == 0;
}

/* The record as the Python verifier printed its dict, or None. */
static void put_record(fx_t *fx, const kind_t *kind, const record_t *record) {
  jb_string_t *out = &fx->detail;
  if (!record->valid) {
    jh_put(out, &fx->status, "None");
    return;
  }
  jh_put(out, &fx->status, "{");
  for (size_t i = 0; i < kind->count; ++i) {
    if (i != 0)
      jh_put(out, &fx->status, ", ");
    if (is_text(kind, i))
      jh_verify_put_text_items(out, &fx->status, &kind->names[i],
                               &record->text[i], 1);
    else
      jh_verify_put_items(out, &fx->status, &kind->names[i], &record->value[i],
                          1);
  }
  jh_put(out, &fx->status, "}");
}

/* --- Checks --- */

static void put(fx_t *fx, const char *text) {
  jh_put(&fx->detail, &fx->status, text);
}

static void put_int(fx_t *fx, int64_t value) {
  jh_put_int64(&fx->detail, &fx->status, value);
}

/* text, then the last line with its first prefix replaced, as
 * line.decode().replace(prefix, with) in the Python verifier. */
static void put_reply(fx_t *fx, const char *text, const char *prefix,
                      const char *with) {
  const jb_json_span_t line = line_text(fx);
  size_t at = 0;
  put(fx, text);
  if (!jh_verify_search(line, prefix, &at)) {
    jh_put_span(&fx->detail, &fx->status, line);
    return;
  }
  jh_put_span(&fx->detail, &fx->status, (jb_json_span_t){line.data, at});
  put(fx, with);
  const size_t after = at + strlen(prefix);
  jh_put_span(&fx->detail, &fx->status,
              (jb_json_span_t){line.data + after, line.length - after});
}

static const char *python_bool(bool value) { return value ? "True" : "False"; }

/* Record the check name with the detail built so far, which it clears. */
static bool check(fx_t *fx, const char *name, bool ok, bool optional) {
  if (!running(fx))
    return false;
  jb_string_t detail = {0};
  hal_status_t status = jb_string_init(&detail, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_python_decode(jh_string_span(&fx->detail), false, &detail);
  const jb_json_span_t text = jh_string_span(&detail);
  const char *label = ok ? "PASS " : optional ? "INFO " : "FAIL ";
  if (status == HAL_OK)
    status = jh_list_push_parts(
        &fx->checks, JH_PARTS(jh_span(label), jh_span(name),
                              jh_span(text.length != 0 ? " " : ""), text));
  if (status == HAL_OK && !ok && !optional)
    status = jh_list_push_parts(&fx->failures,
                                JH_PARTS(jh_span(name), jh_span(": "), text));
  jb_string_destroy(&detail);
  jb_string_clear(&fx->detail);
  fx->status = status;
  return ok;
}

/* Send command and wait 1 s for the line that starts with reply; without it
 * check name fails with "no READY" or "no OK". */
static bool answered(fx_t *fx, const char *command, const char *reply,
                     const char *name, bool optional) {
  send_line(fx, command);
  if (expect(fx, reply, 1000u))
    return true;
  put(fx, starts_with(jh_span(reply), "READY") ? "no READY" : "no OK");
  return check(fx, name, false, optional);
}

/* status() of the Python verifier: the STAT reply to S, or invalid. */
static void query_status(fx_t *fx, uint32_t timeout_ms, record_t *record) {
  send_line(fx, "S");
  if (expect(fx, "STAT ", timeout_ms))
    parse(fx, &stat_kind, record);
  else
    record->valid = false;
}

/* Back in command mode at 3 Mbaud within window_ms. */
static void wait_status(fx_t *fx, uint32_t window_ms, uint32_t timeout_ms,
                        record_t *record) {
  const uint32_t started = jh_verify_now(fx->session);
  record->valid = false;
  while (running(fx) && !record->valid &&
         jh_verify_now(fx->session) - started < window_ms) {
    settings_8n1(fx, APP_BAUD);
    send_line(fx, "");
    query_status(fx, timeout_ms, record);
  }
}

/* The boot line at 115200 within timeout_ms. */
static void wait_boot(fx_t *fx, uint32_t timeout_ms, record_t *boot) {
  settings_8n1(fx, CONSOLE_BAUD);
  const uint32_t started = jh_verify_now(fx->session);
  boot->valid = false;
  while (!boot->valid && read_line(fx, started, timeout_ms))
    parse(fx, &boot_kind, boot);
}

/* Command mode at 3 Mbaud, catching the boot line if it comes. */
static void sync(fx_t *fx, record_t *boot, record_t *stat) {
  settings_8n1(fx, APP_BAUD);
  send_line(fx, "");
  query_status(fx, 500u, stat);
  boot->valid = false;
  if (stat->valid)
    return;
  wait_boot(fx, fx->options->timeout_ms, boot);
  wait_status(fx, SYNC_MS, 500u, stat);
}

/* echo(): count random bytes through the E command. */
static void echo(fx_t *fx, const char *name, size_t count, unsigned mask,
                 bool optional) {
  jb_vector_t bytes = {0};
  unsigned char *payload = buffer(fx, &bytes, count);
  if (payload != NULL)
    random_bytes(fx, payload, count, mask);
  char command[24];
  (void)snprintf(command, sizeof command, "E%zu", count);
  if (!answered(fx, command, "READY echo", name, optional)) {
    jb_vector_destroy(&bytes);
    return;
  }
  jh_verify_echo_t transfer = {.payload = payload,
                               .size = count,
                               .timeout_ms = 10000u + (uint32_t)(count / 20u)};
  exchange(fx, &transfer);
  const uint32_t elapsed = transfer.elapsed_ms != 0 ? transfer.elapsed_ms : 1;
  const bool done = expect(fx, "OK echo", 3000u);
  put(fx, "n=");
  put_int(fx, (int64_t)count);
  put(fx, " got=");
  put_int(fx, (int64_t)transfer.received);
  put(fx, " ");
  put_int(fx, (int64_t)((count + elapsed / 2u) / elapsed));
  put(fx, " kB/s");
  if (!exchanged(&transfer)) {
    put(fx, " first_mismatch=");
    if (transfer.mismatch != transfer.size)
      put_int(fx, (int64_t)transfer.mismatch);
    else
      put(fx, "None");
  }
  if (done)
    put_reply(fx, " ", "OK echo ", "dev:");
  (void)check(fx, name, exchanged(&transfer) && done, optional);
  jb_vector_destroy(&bytes);
}

/* send_path(): the fixture sends pattern() at line rate through op. */
static void send_path(fx_t *fx, const char *name, char op, size_t count,
                      uint32_t baud) {
  char command[24];
  (void)snprintf(command, sizeof command, "%c%zu", op, count);
  if (!answered(fx, command, "READY tx", name, false))
    return;
  jb_vector_t bytes = {0};
  unsigned char *expected = buffer(fx, &bytes, count);
  if (expected != NULL)
    pattern(expected, count);
  jh_verify_echo_t transfer = {.expected = expected,
                               .size = count,
                               .timeout_ms = 10000u + (uint32_t)(count / 20u)};
  exchange(fx, &transfer);
  const bool done = expect(fx, "OK tx", 3000u);
  record_t reply = {0};
  int64_t ms = -1;
  if (done && running(fx)) {
    static const char *const names[] = {"sent", "again", "ms"};
    static const kind_t tx_kind = {".*?sent=(\\d+) again=(\\d+) ms=(\\d+).*",
                                   names, 3, 0};
    parse(fx, &tx_kind, &reply);
    ms = reply.valid ? reply.value[2] : -1;
  }
  /* The device queues the last ring-full without waiting for it:
   * ms <= line time * 1.1 + 20, times 10 * baud, and for an integer ms the
   * quotient keeps the product from overflowing. */
  const int64_t line_x10 = (int64_t)count * 100000;
  const bool fast =
      ms >= 0 &&
      ms <= (line_x10 * 11 / 10 + 200 * (int64_t)baud) / (10 * (int64_t)baud);
  put(fx, "n=");
  put_int(fx, (int64_t)count);
  put(fx, " got=");
  put_int(fx, (int64_t)transfer.received);
  put(fx, " dev_ms=");
  if (ms >= 0)
    put_int(fx, ms);
  else
    put(fx, "None");
  put(fx, " line_ms=");
  put_int(fx, ((int64_t)count * 10000 + baud / 2) / baud);
  if (done)
    put_reply(fx, " ", "OK tx ", "dev:");
  (void)check(fx, name, exchanged(&transfer) && fast, false);
  jb_vector_destroy(&bytes);
}

/* The integer after the first "<key>=" of the last line, saturated at
 * INT64_MAX, or -1. */
static int64_t reply_number(const fx_t *fx, const char *key) {
  const jb_json_span_t line = line_text(fx);
  size_t at = 0;
  if (!jh_verify_search(line, key, &at))
    return -1;
  int64_t value = 0;
  size_t i = at + strlen(key);
  if (i >= line.length || line.data[i] < '0' || line.data[i] > '9')
    return -1;
  for (; i < line.length && line.data[i] >= '0' && line.data[i] <= '9'; ++i) {
    const int digit = line.data[i] - '0';
    value = value > (INT64_MAX - digit) / 10 ? INT64_MAX : value * 10 + digit;
  }
  return value;
}

/* What a hold or mask command kept: the count after "DATA ", then the
 * bytes, then the counters of the closing line. */
typedef struct {
  int64_t kept, ovf, ore;
  bool data;   /* The DATA line came. */
  bool suffix; /* The kept bytes are the newest ones sent. */
} held_t;

static held_t receive_held(fx_t *fx, const unsigned char *payload, size_t sent,
                           const char *done_prefix) {
  held_t held = {-1, -1, -1, false, false};
  held.data = expect(fx, "DATA ", 3000u);
  if (held.data)
    held.kept = reply_number(fx, "DATA ");
  const size_t kept = held.kept > 0 ? (size_t)held.kept : 0;
  jh_verify_echo_t transfer = {.expected =
                                   payload + (kept <= sent ? sent - kept : 0),
                               .size = kept <= sent ? kept : 0,
                               .timeout_ms = 2000u};
  exchange(fx, &transfer);
  held.suffix = kept <= sent && exchanged(&transfer);
  if (expect(fx, done_prefix, 2000u)) {
    held.ovf = reply_number(fx, "ovf=");
    held.ore = reply_number(fx, "ore=");
  }
  return held;
}

static void overrun(fx_t *fx) {
  static const char name[] = "overrun_keeps_newest_half";
  enum { SENT = 2000 };
  record_t before = {0}, after = {0};
  unsigned char payload[SENT];
  random_bytes(fx, payload, SENT, 0xffu);
  query_status(fx, 1000u, &before);
  if (!answered(fx, "O300", "READY hold", name, false))
    return;
  write_bytes(fx, payload, SENT);
  const held_t held = receive_held(fx, payload, SENT, "OK hold");
  if (!held.data) {
    put(fx, "no DATA");
    (void)check(fx, name, false, false);
    return;
  }
  query_status(fx, 1000u, &after);
  const int64_t lost = SENT - held.kept;
  const bool ok = held.kept == RX_RING / 2 && held.suffix && held.ovf == lost &&
                  before.valid && after.valid &&
                  after.value[ST_OVF] == before.value[ST_OVF] + lost;
  put(fx, "sent=2000 kept=");
  put_int(fx, held.kept);
  put(fx, " ovf=");
  put_int(fx, held.ovf);
  put(fx, " suffix_match=");
  put(fx, python_bool(held.suffix));
  (void)check(fx, name, ok, false);
}

/* "<name> <before> -> <after>" of an error counter, None for no status. */
static void put_counter(fx_t *fx, const char *name, const record_t *before,
                        const record_t *after, size_t field) {
  put(fx, name);
  put(fx, " ");
  if (before->valid)
    put_int(fx, before->value[field]);
  else
    put(fx, "None");
  put(fx, " -> ");
  if (after->valid)
    put_int(fx, after->value[field]);
  else
    put(fx, "None");
}

/* Bytes the fixture must count as errors: sent with the wrong parity or
 * speed, then the line set back and the counter compared. */
typedef struct {
  const char *name, *counter;
  size_t field;
  unsigned char fill;
  uint32_t baud;
  jb_serial_parity_t parity;
} line_error_t;

static void line_errors(fx_t *fx, const line_error_t *error,
                        const format_t *format) {
  record_t before = {0}, after = {0};
  unsigned char bytes[32];
  memset(bytes, error->fill, sizeof bytes);
  query_status(fx, 1000u, &before);
  const hal_status_t wrong =
      line_format(fx, error->baud, format, error->parity);
  if (running(fx))
    fx->status = wrong;
  write_bytes(fx, bytes, sizeof bytes);
  if (running(fx))
    jh_verify_sleep(fx->session, 50u);
  if (format == F8N1)
    settings_8n1(fx, APP_BAUD);
  else if (running(fx))
    fx->status = line_format(fx, APP_BAUD, format, format->parity);
  send_line(fx, "");
  if (format != F8N1 && running(fx))
    fx->status = jh_verify_discard_input(fx->session);
  query_status(fx, 1000u, &after);
  put_counter(fx, error->counter, &before, &after, error->field);
  (void)check(fx, error->name,
              before.valid && after.valid &&
                  after.value[error->field] > before.value[error->field],
              false);
}

static void framing_errors(fx_t *fx) {
  static const line_error_t error = {
      "framing_errors_counted", "fe", ST_FE, 0, 1000000u,
      JB_SERIAL_PARITY_NONE};
  line_errors(fx, &error, F8N1);
}

/* Odd parity into the 8E1 line of the fixture. */
static void parity_errors(fx_t *fx, const format_t *format) {
  static const line_error_t error = {
      "parity_errors_counted", "pe", ST_PE, 0x55, APP_BAUD,
      JB_SERIAL_PARITY_ODD};
  line_errors(fx, &error, format);
}

typedef enum { SWITCH_NONE, SWITCH_FALSE, SWITCH_TRUE, SWITCH_HOST } switch_t;

/* switch() of the Python verifier: F or B with value, then the host side to
 * baud and format. SWITCH_HOST when the host refused the format. */
static switch_t switch_line(fx_t *fx, char op, const char *value, uint32_t baud,
                            const format_t *format, hal_status_t *refusal) {
  /* Replies take longer at slow rates: two lines of up to 40 frames. */
  const uint32_t line_ms = 960000u / fx->baud;
  char command[24];
  (void)snprintf(command, sizeof command, "%c%s", op, value);
  send_line(fx, command);
  if (!expect(fx, "OK ", 1000u + line_ms))
    return SWITCH_NONE;
  if (expect(fx, "ERR ", 200u + line_ms))
    return SWITCH_FALSE;
  *refusal = settings(fx, baud, format);
  return *refusal == HAL_OK || !running(fx) ? SWITCH_TRUE : SWITCH_HOST;
}

static void put_switch(fx_t *fx, switch_t value, hal_status_t refusal) {
  static const char *const names[] = {"None", "False", "True"};
  put(fx, "switch=");
  if (value != SWITCH_HOST) {
    put(fx, names[value]);
    return;
  }
  put(fx, "host refused: ");
  put(fx, hal_status_to_string(refusal));
}

/* switch_line, then check name for the outcome wanted. */
static bool switch_check(fx_t *fx, const char *name, char op, const char *value,
                         uint32_t baud, const format_t *format,
                         switch_t wanted) {
  hal_status_t refusal = HAL_OK;
  const switch_t result = switch_line(fx, op, value, baud, format, &refusal);
  put_switch(fx, result, refusal);
  return check(fx, name, result == wanted, false);
}

/* A format the fixture and the ST-LINK carry: echo through it. */
static void carried_format(fx_t *fx, const format_t *format) {
  char name[32];
  hal_status_t refusal = HAL_OK;
  const switch_t switched =
      switch_line(fx, 'F', format->name, APP_BAUD, format, &refusal);
  if (switched != SWITCH_TRUE) {
    (void)snprintf(name, sizeof name, "format_%s", format->name);
    put_switch(fx, switched, refusal);
    (void)check(fx, name, false, false);
    settings_8n1(fx, APP_BAUD);
    return;
  }
  (void)snprintf(name, sizeof name, "format_%s_echo", format->name);
  echo(fx, name, 8192, format->bits == 7 ? 0x7fu : 0xffu, false);
  if (strcmp(format->name, "8E1") == 0)
    parity_errors(fx, format);
  (void)snprintf(name, sizeof name, "format_%s_back", format->name);
  (void)switch_check(fx, name, 'F', "8N1", APP_BAUD, F8N1, SWITCH_TRUE);
}

/* A format the fixture carries and the ST-LINK may not: reported only. */
static void vcp_format(fx_t *fx, const format_t *format) {
  char name[32];
  hal_status_t refusal = HAL_OK;
  const switch_t switched =
      switch_line(fx, 'F', format->name, APP_BAUD, format, &refusal);
  if (switched == SWITCH_TRUE) {
    (void)snprintf(name, sizeof name, "vcp_format_%s_echo", format->name);
    echo(fx, name, 4096, (1u << format->bits) - 1u, true);
  } else {
    (void)snprintf(name, sizeof name, "vcp_format_%s", format->name);
    put_switch(fx, switched, refusal);
    (void)check(fx, name, false, true);
  }
  bool back =
      switch_line(fx, 'F', "8N1", APP_BAUD, F8N1, &refusal) == SWITCH_TRUE;
  if (!back && running(fx)) {
    /* The fixture returns to 8N1 on its own after 5 s without a command it
     * could read. */
    record_t stat;
    jh_verify_sleep(fx->session, 6000u);
    settings_8n1(fx, APP_BAUD);
    send_line(fx, "");
    query_status(fx, 1000u, &stat);
    back = stat.valid;
  }
  (void)snprintf(name, sizeof name, "format_%s_back", format->name);
  put(fx, "switch=");
  put(fx, python_bool(back));
  (void)check(fx, name, back, false);
}

static void frame_formats(fx_t *fx) {
  static const char *const carried[] = {"8E1", "8O1", "8N2",
                                        "8E2", "7E1", "7O1"};
  static const char *const vcp[] = {"7N1", "6E1", "6O1"};
  static const char *const refused[] = {"5N1", "6N1"};
  for (size_t i = 0; i < COUNTOF(carried); ++i)
    carried_format(fx, find_format(carried[i]));
  /* Whether the ST-LINK bridge carries these is what the run finds out; the
   * USART1 self-test covers them inside the chip. */
  for (size_t i = 0; i < COUNTOF(vcp); ++i)
    vcp_format(fx, find_format(vcp[i]));
  for (size_t i = 0; i < COUNTOF(refused); ++i) {
    char name[32];
    hal_status_t refusal = HAL_OK;
    record_t stat;
    const switch_t result =
        switch_line(fx, 'F', refused[i], APP_BAUD, F8N1, &refusal);
    query_status(fx, 1000u, &stat);
    (void)snprintf(name, sizeof name, "format_%s_refused", refused[i]);
    put_switch(fx, result, refusal);
    (void)check(fx, name,
                result == SWITCH_FALSE && text_is(&stat, ST_FMT, "8N1"), false);
  }
}

static void rates(fx_t *fx) {
  static const struct {
    uint32_t baud;
    const char *value, *switched, *echoed;
    size_t bytes;
  } steps[] = {{1000000u, "1000000", "rate_1M_switch", "rate_1M_echo", 32768},
               {9600u, "9600", "rate_9600_switch", "rate_9600_echo", 256},
               /* Below SYSCLK/65535 the divider needs the USART prescaler. */
               {1200u, "1200", "rate_1200_switch", "rate_1200_echo", 64}};
  for (size_t i = 0; i < COUNTOF(steps); ++i)
    if (switch_check(fx, steps[i].switched, 'B', steps[i].value, steps[i].baud,
                     F8N1, SWITCH_TRUE)) {
      echo(fx, steps[i].echoed, steps[i].bytes, 0xffu, false);
      if (i == 0)
        send_path(fx, "rate_1M_try_write", 'T', 50000, 1000000u);
    }
  (void)switch_check(fx, "rate_20M_refused", 'B', "20000000", 9600u, F8N1,
                     SWITCH_FALSE);
  (void)switch_check(fx, "rate_3M_back", 'B', "3000000", APP_BAUD, F8N1,
                     SWITCH_TRUE);
}

/* "reply=" and the last line as a Python bytes literal, or None. */
static void put_unmatched(fx_t *fx, bool found) {
  put(fx, "reply=");
  if (!found)
    put(fx, "None");
  else if (running(fx))
    fx->status = jh_python_bytes_repr_append(&fx->detail, line_text(fx));
}

/* USART1 in single-wire mode through the Q command. */
static void loopback(fx_t *fx) {
  static const struct {
    uint32_t baud;
    const char *format;
    size_t count;
  } cases[] = {{3000000u, "8N1", 4096}, {1000000u, "8N1", 4096},
               {3000000u, "8E1", 4096}, {3000000u, "8O1", 4096},
               {3000000u, "8E2", 4096}, {3000000u, "7N1", 4096},
               {3000000u, "7E1", 4096}, {3000000u, "6E1", 4096},
               {3000000u, "6O1", 4096}, {1200u, "8N1", 48}};
  for (size_t i = 0; i < COUNTOF(cases); ++i) {
    char command[40], name[40];
    record_t reply;
    (void)snprintf(command, sizeof command, "Q%u,%s,%zu",
                   (unsigned)cases[i].baud, cases[i].format, cases[i].count);
    (void)snprintf(name, sizeof name, "usart1_loop_%u_%s",
                   (unsigned)cases[i].baud, cases[i].format);
    send_line(fx, command);
    const bool found =
        expect(fx, "OK loop1",
               10000u + (uint32_t)(cases[i].count * 20000u / cases[i].baud));
    reply.valid = false;
    if (found)
      parse(fx, &loop_kind, &reply);
    if (!reply.valid) {
      put_unmatched(fx, found);
      (void)check(fx, name, false, false);
      continue;
    }
    bool ok = reply.value[LOOP_SENT] == (int64_t)cases[i].count &&
              reply.value[LOOP_GOT] == (int64_t)cases[i].count;
    for (size_t k = LOOP_BAD; k <= LOOP_PE; ++k)
      ok = ok && reply.value[k] == 0;
    put_reply(fx, "", "OK loop1 ", "");
    (void)check(fx, name, ok, false);
  }
}

/* Send while the fixture masks interrupts for mask_ms. */
static held_t masked_send(fx_t *fx, unsigned char *payload, size_t sent,
                          unsigned mask_ms) {
  char command[16];
  random_bytes(fx, payload, sent, 0xffu);
  (void)snprintf(command, sizeof command, "M%u", mask_ms);
  send_line(fx, command);
  if (!expect(fx, "READY mask", 1000u))
    return (held_t){-1, -1, -1, false, false};
  write_bytes(fx, payload, sent);
  return receive_held(fx, payload, sent, "OK mask");
}

static void put_held(fx_t *fx, const char *outcome, const held_t *held) {
  if (outcome != NULL) {
    put(fx, outcome);
    put(fx, " ");
  }
  put(fx, "kept=");
  put_int(fx, held->kept);
  put(fx, " ovf=");
  put_int(fx, held->ovf);
  put(fx, " ore=");
  put_int(fx, held->ore);
}

/* intact: every byte; counted: the newest bytes and the rest counted as
 * lost; flagged: the newest bytes and an overrun event; silent: a gap. */
static const char *mask_outcome(const held_t *held, size_t sent, bool *suffix) {
  *suffix = held->kept > 0 && held->kept <= (int64_t)RX_RING && held->suffix;
  if (held->kept == (int64_t)sent && held->suffix && held->ovf == 0)
    return "intact";
  if (*suffix && held->ovf == (int64_t)sent - held->kept)
    return "counted";
  return *suffix && held->ore > 0 ? "flagged" : "silent";
}

/* The host sends while the fixture keeps interrupts masked for 40 ms, far
 * longer than one and a half rings take: never a silent gap. A mask shorter
 * than one and a half rings must raise no event. */
static void mask_sweep(fx_t *fx, jb_string_t *outcomes) {
  static const size_t sizes[] = {300,  480,  700,  900,  1100,
                                 1300, 1600, 2000, 2600, 4000};
  unsigned char payload[4000];
  held_t held = masked_send(fx, payload, 400, 2);
  put_held(fx, NULL, &held);
  (void)check(fx, "mask_short_no_event",
              held.kept == 400 && held.suffix && held.ovf == 0 && held.ore == 0,
              false);
  for (size_t i = 0; i < COUNTOF(sizes); ++i) {
    char name[24];
    bool suffix = false;
    held = masked_send(fx, payload, sizes[i], 40);
    const char *outcome = mask_outcome(&held, sizes[i], &suffix);
    if (i != 0)
      jh_put(outcomes, &fx->status, " ");
    jh_put_int64(outcomes, &fx->status, (int64_t)sizes[i]);
    jh_put(outcomes, &fx->status, ":");
    jh_put(outcomes, &fx->status, outcome);
    (void)snprintf(name, sizeof name, "mask_%zu_bytes", sizes[i]);
    put_held(fx, outcome, &held);
    put(fx, " suffix=");
    put(fx, python_bool(suffix));
    (void)check(fx, name, strcmp(outcome, "silent") != 0, false);
  }
}

/* The P command of a FreeRTOS build: the host stream goes to app_task1 while
 * the main task sends pattern() with blocking writes. False without the
 * closing line, after which the port stays at baud. */
static bool duplex_stream(fx_t *fx, const char *name, uint32_t baud,
                          size_t count, bool optional) {
  jb_vector_t sent = {0}, expected = {0};
  jh_verify_echo_t transfer = {
      .payload = buffer(fx, &sent, count),
      .expected = buffer(fx, &expected, count),
      .size = count,
      .timeout_ms = 10000u + (uint32_t)((uint64_t)count * 30000u / baud)};
  record_t reply;
  if (transfer.expected != NULL) {
    random_bytes(fx, (unsigned char *)transfer.payload, count, 0xffu);
    pattern((unsigned char *)transfer.expected, count);
  }
  exchange(fx, &transfer);
  const bool found = expect(fx, "OK duplex", 10000u);
  reply.valid = false;
  if (found)
    parse(fx, &duplex_kind, &reply);
  if (!reply.valid) {
    put_unmatched(fx, found);
    (void)check(fx, name, false, optional);
  } else {
    const bool matched = exchanged(&transfer);
    char sum[9];
    memcpy(sum, reply.text[DX_SUM].data, 8);
    sum[8] = '\0';
    const bool ok =
        matched && reply.value[DX_SENT] == (int64_t)count &&
        reply.value[DX_GOT] == (int64_t)count &&
        strtoul(sum, NULL, 16) == stream_sum(transfer.payload, count) &&
        reply.value[DX_REFUSED] > 0 && reply.value[DX_PROBE_US] < 5000 &&
        reply.value[DX_OVF] == 0;
    put_reply(fx, "", "OK duplex ", "");
    put(fx, " tx_match=");
    put(fx, python_bool(matched));
    (void)check(fx, name, ok, optional);
  }
  jb_vector_destroy(&expected);
  jb_vector_destroy(&sent);
  return reply.valid;
}

/* A blocking writer in one task, a reader and lock probe in the other. */
static void duplex(fx_t *fx, uint32_t baud, size_t count, bool optional) {
  char name[32], step[40], value[16], command[24];
  (void)snprintf(name, sizeof name, "duplex_%u", (unsigned)baud);
  (void)snprintf(value, sizeof value, "%u", (unsigned)baud);
  (void)snprintf(step, sizeof step, "%s_switch", name);
  if (!switch_check(fx, step, 'B', value, baud, F8N1, SWITCH_TRUE))
    return;
  (void)snprintf(command, sizeof command, "P%zu", count);
  if (!answered(fx, command, "READY duplex", name, optional))
    return;
  if (!duplex_stream(fx, name, baud, count, optional))
    return;
  (void)snprintf(step, sizeof step, "%s_back", name);
  (void)switch_check(fx, step, 'B', "3000000", APP_BAUD, F8N1, SWITCH_TRUE);
}

/* "captured=" and the first limit bytes of text as a bytes literal. */
static void put_captured(fx_t *fx, const jb_string_t *text, size_t limit) {
  jb_json_span_t bytes = jh_string_span(text);
  bytes.length = bytes.length < limit ? bytes.length : limit;
  put(fx, "captured=");
  if (running(fx))
    fx->status = jh_python_bytes_repr_append(&fx->detail, bytes);
}

/* Console output must not reach the line while the port is open. */
static void leak(fx_t *fx) {
  jb_string_t captured = {0};
  fx->status =
      running(fx) ? jb_string_init(&captured, jb_heap_allocator()) : fx->status;
  send_line(fx, "L");
  capture(fx, &captured, 1500u, "OK leak");
  const jb_json_span_t text = jh_string_span(&captured);
  const bool ok = jh_verify_search(text, "OK leak", NULL) &&
                  !jh_verify_search(text, "JHUARTLEAK", NULL);
  put_captured(fx, &captured, SIZE_MAX);
  (void)check(fx, "console_silent_while_owned", ok, false);
  jb_string_destroy(&captured);
}

/* "<label>=" and the record as a Python dict, or None. */
static void put_labeled(fx_t *fx, const char *label, const kind_t *kind,
                        const record_t *record) {
  put(fx, label);
  put_record(fx, kind, record);
}

/* The port back at 3 Mbaud after a hand-over or restart. */
static void port_back(fx_t *fx, const char *name, uint32_t window_ms,
                      bool need_baud, bool need_ovf) {
  record_t stat;
  wait_status(fx, window_ms, 400u, &stat);
  const bool ok = stat.valid &&
                  (!need_baud || stat.value[ST_BAUD] == APP_BAUD) &&
                  (!need_ovf || stat.value[ST_OVF] == 0);
  put_labeled(fx, "status=", &stat_kind, &stat);
  (void)check(fx, name, ok, false);
}

/* The console comes back at 115200 after hal_uart_destroy(). */
static void console(fx_t *fx) {
  if (!answered(fx, "C", "OK console", "console_returns", false))
    return;
  settings_8n1(fx, CONSOLE_BAUD);
  const uint32_t started = jh_verify_now(fx->session);
  int64_t lines = 0;
  while (read_line(fx, started, 1300u))
    lines += jh_verify_search(line_text(fx), "JHUARTCONSOLE", NULL);
  put(fx, "lines=");
  put_int(fx, lines);
  (void)check(fx, "console_returns", lines >= 3, false);
  /* The fixture takes the port back on its own. */
  port_back(fx, "port_taken_back", 4000u, true, false);
}

static void reset(fx_t *fx) {
  record_t boot;
  if (!answered(fx, "R", "OK reset", "software_reset", false))
    return;
  wait_boot(fx, 5000u, &boot);
  put_labeled(fx, "boot=", &boot_kind, &boot);
  (void)check(fx, "software_reset", text_is(&boot, BOOT_RESET, "SOFT"), false);
  port_back(fx, "port_after_reset", SYNC_MS, false, true);
}

/* The guard's reset path must stay off USART2 while the port is open; the
 * next boot reports the overflow. */
static void stack_overflow(fx_t *fx) {
  record_t boot;
  jb_string_t captured = {0};
  if (!answered(fx, "Z", "OK overflow", "stack_overflow_silent", false))
    return;
  fx->status =
      running(fx) ? jb_string_init(&captured, jb_heap_allocator()) : fx->status;
  capture(fx, &captured, 1000u, NULL);
  put_captured(fx, &captured, 80);
  (void)check(fx, "stack_overflow_silent",
              !jh_verify_search(jh_string_span(&captured), "STACK", NULL),
              false);
  jb_string_destroy(&captured);
  wait_boot(fx, 6000u, &boot);
  put_labeled(fx, "boot=", &boot_kind, &boot);
  (void)check(fx, "stack_overflow_reported",
              text_is(&boot, BOOT_RESET, "STACK_OVERFLOW"), false);
  port_back(fx, "port_after_stack_overflow", SYNC_MS, false, false);
}

/* The serial number: 12 bytes as 24 hex digits, the UID as 16, and a
 * nonempty --serial when given, in any letter case. */
static bool serial_ok(const fx_t *fx, const record_t *stat) {
  const char *wanted = fx->options->serial;
  const jb_json_span_t serial = stat->text[ST_SERIAL];
  if (serial.length != 24 || stat->value[ST_LEN] != 12 ||
      stat->text[ST_UID].length != 16)
    return false;
  if (wanted == NULL || wanted[0] == '\0')
    return true;
  if (strlen(wanted) != serial.length)
    return false;
  for (size_t i = 0; i < serial.length; ++i) {
    const char c = wanted[i];
    if ((c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c) != serial.data[i])
      return false;
  }
  return true;
}

static bool same_text(jb_json_span_t a, jb_json_span_t b) {
  return a.length == b.length && memcmp(a.data, b.data, a.length) == 0;
}

static void identity(fx_t *fx, const record_t *boot, const record_t *stat) {
  put(fx, "serial=");
  jh_put_span(&fx->detail, &fx->status, stat->text[ST_SERIAL]);
  put(fx, " len=");
  put_int(fx, stat->value[ST_LEN]);
  put(fx, " uid=");
  jh_put_span(&fx->detail, &fx->status, stat->text[ST_UID]);
  (void)check(fx, "serial_number", serial_ok(fx, stat), false);
  if (boot->valid) {
    put_labeled(fx, "boot=", &boot_kind, boot);
    (void)check(fx, "boot_line_matches",
                same_text(boot->text[BOOT_SERIAL], stat->text[ST_SERIAL]) &&
                    same_text(boot->text[BOOT_UID], stat->text[ST_UID]),
                false);
  }
  put(fx, "rtos=");
  put_int(fx, stat->value[ST_RTOS]);
  put(fx, " clock=");
  put_int(fx, stat->value[ST_CLOCK]);
  (void)check(fx, "build", true, false);
}

/* The checks after command mode, in the order of the Python verifier. */
static void checks(fx_t *fx, const record_t *stat, jb_string_t *outcomes) {
  const bool rtos = stat->value[ST_RTOS] != 0;
  echo(fx, "echo_3M", 65536, 0xffu, false);
  echo(fx, "echo_3M_1MB", 1000000, 0xffu, false);
  send_path(fx, "try_write_3M", 'T', 200000, APP_BAUD);
  send_path(fx, "blocking_write_3M", 'W', 50000, APP_BAUD);
  overrun(fx);
  framing_errors(fx);
  frame_formats(fx);
  rates(fx);
  loopback(fx);
  mask_sweep(fx, outcomes);
  if (rtos) {
    duplex(fx, 1000000u, 200000, false);
    duplex(fx, APP_BAUD, 300000, true);
  }
  leak(fx);
  console(fx);
  if (!fx->options->skip_reset) {
    reset(fx);
    if (!rtos)
      stack_overflow(fx);
  }
  record_t final;
  query_status(fx, 1000u, &final);
  put_labeled(fx, "status=", &stat_kind, &final);
  (void)check(fx, "final_status", final.valid && final.value[ST_ORE] == 0,
              false);
}

/* The build, the mask outcomes and every check line; the failures, joined,
 * as the message of a failed run. */
static hal_status_t report(fx_t *fx, const record_t *stat,
                           const jb_string_t *outcomes,
                           jh_verify_result_t *result) {
  hal_status_t status =
      jh_verify_add_number(result, "rtos", stat->value[ST_RTOS]);
  if (status == HAL_OK)
    status = jh_verify_add_number(result, "clock", stat->value[ST_CLOCK]);
  if (status == HAL_OK)
    status =
        jh_verify_add_text(result, "mask_outcomes", jh_string_span(outcomes));
  if (status == HAL_OK)
    status = jh_verify_add_lines(result, "checks", &fx->checks);
  if (status == HAL_OK)
    status = jh_verify_add_lines(result, "failures", &fx->failures);
  for (size_t i = 0; i < jb_vector_size(&fx->failures) && status == HAL_OK;
       ++i) {
    if (i != 0)
      jh_put(&result->message, &status, "; ");
    result->outcome = JH_VERIFY_FAIL;
    jh_put_span(&result->message, &status,
                jh_string_span(jh_list_at(&fx->failures, i)));
  }
  return status;
}

static hal_status_t verify(fx_t *fx, jh_verify_result_t *result) {
  record_t boot, stat;
  jb_string_t outcomes = {0};
  sync(fx, &boot, &stat);
  if (!running(fx))
    return fx->status;
  if (!stat.valid) {
    put_labeled(fx, "no answer in command mode, boot=", &boot_kind, &boot);
    return running(fx) ? jh_verify_stop(result, HAL_ETIMEOUT,
                                        jb_string_data(&fx->detail))
                       : fx->status;
  }
  put_labeled(fx, "boot=", &boot_kind, &boot);
  (void)check(fx, "command_mode", true, false);
  identity(fx, &boot, &stat);
  fx->status =
      running(fx) ? jb_string_init(&outcomes, jb_heap_allocator()) : fx->status;
  checks(fx, &stat, &outcomes);
  const hal_status_t status =
      running(fx) ? report(fx, &stat, &outcomes, result) : fx->status;
  jb_string_destroy(&outcomes);
  return status;
}

static hal_status_t run(jh_verify_session_t *session,
                        const jh_verify_options_t *options,
                        jh_verify_result_t *result) {
  fx_t fx = {.session = session, .options = options, .baud = APP_BAUD};
  fx.random = 0x9e3779b97f4a7c15u ^ jh_verify_now(session);
  fx.status = jb_string_init(&fx.line, jb_heap_allocator());
  if (running(&fx))
    fx.status = jb_string_init(&fx.detail, jb_heap_allocator());
  if (running(&fx))
    fx.status = jh_list_init(&fx.checks);
  if (running(&fx))
    fx.status = jh_list_init(&fx.failures);
  const hal_status_t status = running(&fx) ? verify(&fx, result) : fx.status;
  jh_list_destroy(&fx.failures);
  jh_list_destroy(&fx.checks);
  jb_string_destroy(&fx.detail);
  jb_string_destroy(&fx.line);
  return status;
}

const jh_verify_fixture_t jh_verify_stm32_uart = {
    .name = "stm32_uart",
    .accepted = JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_TIMEOUT |
                JH_VERIFY_OPT_SERIAL | JH_VERIFY_OPT_SKIP_RESET,
    .required = JH_VERIFY_OPT_PORT,
    .timeout_ms = 15000u,
    .baud = APP_BAUD,
    .run = run,
};
