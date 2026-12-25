/* The serial session of jh fixture verify and the verifiers of its fixtures,
 * over a scripted port with a fake clock: line reads bounded by their
 * deadline and length (the cases of the former Python serial adapter tests)
 * and the verdicts on synthetic probe reports. */
#include "jh_failure.h"
#include "jh_test_support.h"
#include "jh_verify.h"
#include <inttypes.h>
#include <jb/array.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* While refuse_at is set, the allocation of that number fails. */
static size_t allocations, refuse_at;

static void *test_allocate(void *context, size_t bytes) {
  (void)context;
  return refuse_at != 0 && ++allocations == refuse_at ? NULL : malloc(bytes);
}

static void test_release(void *context, void *data) {
  (void)context;
  free(data);
}

/* Replace the host allocator of jhbase in this executable. */
const jb_allocator_t *jb_heap_allocator(void) {
  static const jb_allocator_t allocator = {NULL, test_allocate, test_release};
  return &allocator;
}

/* A port holding stale bytes, read first, and data that arrives only after
 * the first write. Every read call counts, and every read of data costs
 * step_ms of fake time and returns at most one byte. A flooding port always
 * has stale bytes. With replies, each one-byte command makes the next reply
 * the data; longer writes are the junk of a load probe, and the write after
 * drop_after of them times out, as to a device that stopped reading. The
 * first refused opens fail, as while a reset device is away. A port floods
 * from the start, or once the reply to command flood_after was read. A
 * passive port sends data without a command from data_at on, and a silent
 * read waits its whole timeout; its first read at offset fail_at fails, as
 * when the device restarts, and it keeps its first write in sent and counts
 * the writes. */
typedef struct {
  const char *stale;
  const char *data;
  const char *const *replies;
  size_t offset, replied, junk, drop_after, refused, opens, closes, flood_after;
  hal_status_t refusal; /* Of the refused opens; HAL_ENOENT when HAL_NONE. */
  bool repeat, written, flood, passive;
  uint32_t step_ms, now, slept, data_at;
  size_t reads, writes, fail_at;
  char sent[8];
} script_t;

static hal_status_t passive_read(script_t *script, char *data,
                                 uint32_t timeout_ms, size_t *count) {
  if (script->now < script->data_at) {
    const uint32_t left = script->data_at - script->now;
    script->now += timeout_ms < left ? timeout_ms : left;
    return HAL_ETIMEOUT;
  }
  if (script->fail_at != 0 && script->offset == script->fail_at) {
    script->fail_at = 0;
    return HAL_EIO;
  }
  if (script->data[script->offset] == '\0') {
    if (!script->repeat) {
      script->now += timeout_ms;
      return HAL_ETIMEOUT;
    }
    script->offset = 0;
  }
  script->now += script->step_ms;
  *data = script->data[script->offset++];
  *count = 1;
  return HAL_OK;
}

static hal_status_t script_read(void *context, void *data, size_t size,
                                uint32_t timeout_ms, size_t *count) {
  script_t *script = context;
  *count = 0;
  if (++script->reads > 10000)
    return HAL_EIO; /* The reader kept reading past its deadline. */
  const bool answered = script->flood_after != 0 &&
                        strlen(script->sent) >= script->flood_after &&
                        script->data[script->offset] == '\0';
  if (script->flood || answered) {
    memset(data, 'z', size);
    *count = size;
    return HAL_OK;
  }
  if (script->stale != NULL && *script->stale != '\0') {
    const size_t length = strlen(script->stale);
    *count = length < size ? length : size;
    memcpy(data, script->stale, *count);
    script->stale += *count;
    return HAL_OK;
  }
  if (timeout_ms == 0)
    return HAL_EAGAIN;
  if (script->passive)
    return passive_read(script, data, timeout_ms, count);
  script->now += script->step_ms;
  if (!script->written || script->data[script->offset] == '\0') {
    if (!script->written || !script->repeat)
      return HAL_ETIMEOUT;
    script->offset = 0;
  }
  *(char *)data = script->data[script->offset++];
  *count = 1;
  return HAL_OK;
}

static hal_status_t script_write(void *context, const void *data, size_t size,
                                 uint32_t timeout_ms, size_t *count) {
  script_t *script = context;
  (void)timeout_ms;
  *count = size;
  if (script->passive && script->writes++ != 0)
    return HAL_OK;
  if (size > 1 && script->replies != NULL) {
    if (script->drop_after != 0 && script->junk == script->drop_after)
      return HAL_ETIMEOUT;
    ++script->junk;
    return HAL_OK;
  }
  const size_t used = strlen(script->sent);
  if (used + size >= sizeof script->sent)
    return HAL_EIO;
  memcpy(script->sent + used, data, size);
  script->written = true;
  if (script->replies != NULL) {
    const char *next = script->replies[script->replied];
    script->replied += next != NULL;
    script->data = next != NULL ? next : "";
    script->offset = 0;
  }
  return HAL_OK;
}

static hal_status_t script_lines(void *context, bool dtr, bool rts) {
  (void)context;
  (void)dtr;
  (void)rts;
  return HAL_OK;
}

static hal_status_t script_open(void *context) {
  script_t *script = context;
  if (script->opens++ >= script->refused)
    return HAL_OK;
  return script->refusal != HAL_NONE ? script->refusal : HAL_ENOENT;
}

static void script_close(void *context) { ++((script_t *)context)->closes; }

static uint32_t script_clock(void *context) {
  return ((script_t *)context)->now;
}

static void script_sleep(void *context, uint32_t ms) {
  script_t *script = context;
  script->now += ms;
  script->slept += ms;
}

static void attach(jh_verify_session_t *session, script_t *script) {
  const jh_verify_io_t io = {.read = script_read,
                             .write = script_write,
                             .set_lines = script_lines,
                             .open = script_open,
                             .close = script_close,
                             .clock_ms = script_clock,
                             .sleep_ms = script_sleep,
                             .context = script};
  jh_verify_attach(session, &io);
}

/* read_line over data that is available from the start. */
static hal_status_t read_case(script_t *script, uint32_t timeout_ms,
                              size_t limit, jb_string_t *line,
                              jb_string_t *error) {
  jh_verify_session_t session;
  script->written = true;
  attach(&session, script);
  const hal_status_t status =
      jh_verify_read_line(&session, script->now, timeout_ms, limit, line);
  if (status != HAL_OK &&
      jh_verify_read_error(status, line, limit, error) != HAL_OK)
    return HAL_ENOMEM;
  return status;
}

static void read_line_cases(void) {
  jb_string_t line = {0}, error = {0};
  if (!expect(jb_string_init(&line, jb_heap_allocator()) == HAL_OK &&
                  jb_string_init(&error, jb_heap_allocator()) == HAL_OK,
              "read_line buffers"))
    return;
  script_t complete = {.data = "JHKV3 ok\n", .step_ms = 10};
  expect(read_case(&complete, 1000, JH_VERIFY_LINE_LIMIT, &line, &error) ==
             HAL_OK,
         "a complete line is read");
  expect_text(jb_string_data(&line), "JHKV3 ok\n", "complete line");

  /* A device streaming without a newline must not extend the wait. */
  script_t streaming = {.data = "x", .repeat = true, .step_ms = 50};
  expect(read_case(&streaming, 200, JH_VERIFY_LINE_LIMIT, &line, &error) ==
             HAL_ETIMEOUT,
         "a streaming device times out");
  expect(streaming.now < 300, "the deadline holds while bytes keep arriving");
  expect_text(jb_string_data(&error), "incomplete line: b'xxxx'",
              "the partial line of a timeout");

  script_t silent = {.data = "", .step_ms = 100};
  expect(read_case(&silent, 500, JH_VERIFY_LINE_LIMIT, &line, &error) ==
             HAL_ETIMEOUT,
         "a silent port times out");
  expect(silent.now < 700, "the deadline holds when the port is silent");
  expect_text(jb_string_data(&error), "incomplete line: b''",
              "the empty partial line of a silent port");

  script_t endless = {.data = "y", .repeat = true};
  expect(read_case(&endless, 1000, 64, &line, &error) == HAL_EOVERFLOW,
         "a line without a newline is bounded");
  expect(endless.reads == 64, "the limit stops reading");
  expect_text(jb_string_data(&error), "line exceeds 64 bytes without a newline",
              "limit diagnostic");
  jb_string_destroy(&error);
  jb_string_destroy(&line);
}

static const char *message(const jh_verify_result_t *result) {
  return jb_string_data(&result->message);
}

/* A device that keeps sending cannot hold the session in discard_input,
 * and its bytes are not taken for the answer to the next command. */
static void discard_case(void) {
  script_t flood = {.flood = true};
  jh_verify_session_t session;
  attach(&session, &flood);
  expect(jh_verify_discard_input(&session) == HAL_EOVERFLOW,
         "a flood fails the discard");
  expect(flood.reads == JH_VERIFY_DISCARD_LIMIT / sizeof session.buffer + 1,
         "discarding stops past its limit");
  jh_verify_result_t result;
  if (!expect(jh_verify_result_init(&result) == HAL_OK, "discard result"))
    return;
  expect(jh_verify_send(&session, "T", &result) == HAL_EOVERFLOW &&
             flood.sent[0] == '\0',
         "no command follows a flood");
  expect_text(message(&result),
              "the device kept sending after 1048576 stale bytes were dropped",
              "the reason of a flood");
  jh_verify_result_destroy(&result);
}

/* Every allocation PCRE2 makes for a match can fail, as HAL_ENOMEM. */
static void match_memory_case(void) {
  static const char pattern[] = "JHKV4 target=(\\S+) (\\d+)\n";
  const jb_json_span_t line = {"JHKV4 target=rp2040 12\n", 23};
  jb_json_span_t groups[2];
  size_t refused = 0;
  for (refuse_at = 1; refuse_at < 64; ++refuse_at) {
    allocations = 0;
    bool matched = false;
    const hal_status_t status =
        jh_verify_fullmatch(pattern, line, groups, COUNTOF(groups), &matched);
    if (allocations < refuse_at) {
      expect(status == HAL_OK && matched && groups[1].length == 2,
             "a match without a refused allocation");
      break;
    }
    ++refused;
    expect(status == HAL_ENOMEM && !matched, "a refused PCRE2 allocation");
  }
  refuse_at = 0;
  expect(refused >= 3, "compile, match data and match frames allocate");
}

/* A probe report with the expected recovery values. */
static void report(char *out, size_t size, const char *target, int timed,
                   unsigned append_us, unsigned compact_us) {
  (void)snprintf(out, size,
                 "JHKV4 target=%s invalidate=-4/100 body=-4/100 "
                 "verify=-4/100 publish=-4/200 torn=-4/100 "
                 "programmed=-4/200 deferred=1/11/22 "
                 "readthrough=1/-2/0/-2/0/1/1/20/1/4/1/1/1/20/1/4/1 "
                 "timing=%d/%u/15000/%u\n",
                 target, timed, append_us, compact_us);
}

/* Run the verifier of fixture name over script. */
static hal_status_t run_fixture(const char *name, script_t *script,
                                const jh_verify_options_t *options,
                                jh_verify_result_t *result) {
  jh_verify_session_t session;
  attach(&session, script);
  if (!expect(jh_verify_result_init(result) == HAL_OK, name))
    return HAL_ENOMEM;
  return jh_verify_find(name)->run(&session, options, result);
}

/* Check a failed run and destroy its result. */
static void expect_failure(hal_status_t status, jh_verify_result_t *result,
                           hal_status_t wanted_status, const char *wanted,
                           const char *description) {
  expect(status == wanted_status, description);
  expect(status != HAL_OK || result->outcome == JH_VERIFY_FAIL, description);
  expect_text(message(result), wanted, description);
  jh_verify_result_destroy(result);
}

/* Check the numeric fields of a passing run. */
static void expect_numbers(const jh_verify_result_t *result,
                           const char *const *names, const int64_t *numbers,
                           size_t count, const char *description) {
  expect(jb_vector_size(&result->fields) == count, description);
  for (size_t i = 0; i < jb_vector_size(&result->fields) && i < count; ++i) {
    const jh_verify_field_t *field = jb_vector_const_at(&result->fields, i);
    expect_text(field->name, names[i], description);
    expect(!field->is_text && field->number == numbers[i], description);
  }
}

/* Check the fields of a passing run, written as "name=value" with "group."
 * before the name of a value in an object, separated by spaces. */
static void expect_fields(const jh_verify_result_t *result, const char *wanted,
                          const char *description) {
  char text[2048] = "";
  size_t used = 0;
  for (size_t i = 0; i < jb_vector_size(&result->fields) && used < sizeof text;
       ++i) {
    const jh_verify_field_t *field = jb_vector_const_at(&result->fields, i);
    const char *group = field->group != NULL ? field->group : "";
    used += (size_t)snprintf(text + used, sizeof text - used,
                             "%s%s%s%s=", i != 0 ? " " : "", group,
                             *group ? "." : "", field->name);
    if (used < sizeof text)
      used += field->is_text
                  ? (size_t)snprintf(text + used, sizeof text - used, "%s",
                                     jb_string_data(&field->text))
                  : (size_t)snprintf(text + used, sizeof text - used,
                                     "%" PRId64, field->number);
  }
  expect_text(text, wanted, description);
}

/* Run the rp_kv_power_loss verifier against reply; stale bytes wait in the
 * port before the probe command. */
static hal_status_t kv_case(const char *reply, script_t *script,
                            jh_verify_result_t *result) {
  script->stale = "JHKV4 stale report\n";
  script->data = reply;
  script->step_ms = 1;
  const jh_verify_options_t options = {
      .port = "COM7", .target = "rp2040", .timeout_ms = 1000};
  return run_fixture("rp_kv_power_loss", script, &options, result);
}

static void kv_pass_case(void) {
  char line[512];
  report(line, sizeof line, "rp2040", 1, 812, 9000);
  script_t script = {0};
  jh_verify_result_t result;
  expect(kv_case(line, &script, &result) == HAL_OK, "KV report read");
  expect(result.outcome == JH_VERIFY_PASS, "KV report passes");
  expect_text(script.sent, "T", "the probe command");
  expect(script.slept == 300, "the port settles before the command");
  static const char *const names[] = {"target", "append_max_us", "prepare_us",
                                      "compact_us"};
  const int64_t numbers[] = {0, 812, 15000, 9000};
  expect(jb_vector_size(&result.fields) == COUNTOF(names), "KV fields");
  for (size_t i = 0; i < jb_vector_size(&result.fields); ++i) {
    const jh_verify_field_t *field = jb_vector_const_at(&result.fields, i);
    expect_text(field->name, names[i], "KV field name");
    expect(i == 0 ? field->is_text &&
                        strcmp(jb_string_data(&field->text), "rp2040") == 0
                  : !field->is_text && field->number == numbers[i],
           "KV field value");
  }
  jh_verify_result_destroy(&result);
}

static void kv_failure_case(const char *reply, hal_status_t wanted_status,
                            const char *wanted, const char *description) {
  script_t script = {0};
  jh_verify_result_t result;
  const hal_status_t status = kv_case(reply, &script, &result);
  expect_failure(status, &result, wanted_status, wanted, description);
}

static void kv_failure_cases(void) {
  char line[512];
  report(line, sizeof line, "rp2350-arm", 1, 812, 9000);
  kv_failure_case(
      line, HAL_OK,
      "KV recovery mismatch: target='rp2350-arm', values=(-4, 100, -4, 100, "
      "-4, 100, -4, 200, -4, 100, -4, 200, 1, 11, 22, 1, -2, 0, -2, 0, 1, 1, "
      "20, 1, 4, 1, 1, 1, 20, 1, 4, 1), expected target='rp2040', "
      "values=(-4, 100, -4, 100, -4, 100, -4, 200, -4, 100, -4, 200, 1, 11, "
      "22, 1, -2, 0, -2, 0, 1, 1, 20, 1, 4, 1, 1, 1, 20, 1, 4, 1)",
      "another target");
  report(line, sizeof line, "rp2040", 1, 10001, 9000);
  kv_failure_case(line, HAL_OK,
                  "KV timing out of bounds: status=1, append=10001 us (must be "
                  "below 10000), compaction=9000 us (must be below 20000), "
                  "prepare=15000 us",
                  "a slow append");
  report(line, sizeof line, "rp2040", 1, 812, 20001);
  kv_failure_case(line, HAL_OK,
                  "KV timing out of bounds: status=1, append=812 us (must be "
                  "below 10000), compaction=20001 us (must be below 20000), "
                  "prepare=15000 us",
                  "a slow compaction");
  report(line, sizeof line, "rp2040", -5, 812, 9000);
  kv_failure_case(line, HAL_OK,
                  "KV timing out of bounds: status=-5, append=812 us (must be "
                  "below 10000), compaction=9000 us (must be below 20000), "
                  "prepare=15000 us",
                  "a failed timing probe");
  report(line, sizeof line, "rp2040", 1, 10000, 9000);
  kv_failure_case(line, HAL_OK,
                  "KV timing out of bounds: status=1, append=10000 us (must be "
                  "below 10000), compaction=9000 us (must be below 20000), "
                  "prepare=15000 us",
                  "an append at its limit");
  report(line, sizeof line, "rp2040", 1, 812, 20000);
  kv_failure_case(line, HAL_OK,
                  "KV timing out of bounds: status=1, append=812 us (must be "
                  "below 10000), compaction=20000 us (must be below 20000), "
                  "prepare=15000 us",
                  "a compaction at its limit");
  kv_failure_case("JHKV4 target=rp2040 \xff\n", HAL_OK,
                  "invalid KV probe response: b'JHKV4 target=rp2040 \\xff\\n'",
                  "an invalid report");
  kv_failure_case("", HAL_ETIMEOUT, "incomplete line: b''", "no report");
}

/* A status line of rp_flash_transaction: task1 runs one tick ahead. */
static void flash_status(char *out, size_t size, unsigned ticks, int core0,
                         int fault) {
  (void)snprintf(out, size,
                 "JHFLASH1 task0=%u task1=%u core0=%d core1=1 reset=2 "
                 "fault=%d pc=%s lr=%s\n",
                 ticks, ticks + 1u, core0, fault,
                 fault ? "10001234" : "00000000",
                 fault ? "1000abcd" : "00000000");
}

static const char transaction_line[] =
    "JHFLASH-RESULT usb=1 raw=1 noop=1 core1=1 dma_ram=1 dma_xip=-2 xip=-1 "
    "recursive=-20 flash=1 interrupt=-14 recovery=1 count=1\n";

/* lines progress lines, the one at skip numbered one ahead, then the result
 * unless lines is short of 16. */
static void load_reply(char *out, size_t size, int lines, int skip,
                       unsigned blocks) {
  size_t used = 0;
  for (int i = 0; i < lines; ++i)
    used += (size_t)snprintf(out + used, size - used,
                             "JHLOAD i=%d core=%d status=1\n",
                             i == skip ? i + 1 : i, i & 1);
  if (lines == 16)
    (void)snprintf(out + used, size - used,
                   "JHLOAD-RESULT init=1 dma=1 scan=1 kv0=1 kv1=1 fail=0 "
                   "rb=1 writes=16 blocks=%u guard=1\n",
                   blocks);
}

typedef struct {
  char before[160], between[160], after[160], load[1024];
  const char *replies[6];
} flash_device_t;

/* A device that passes, changed afterwards by each failure case. */
static void flash_device(flash_device_t *device) {
  flash_status(device->before, sizeof device->before, 5, 0, 0);
  flash_status(device->between, sizeof device->between, 9, 0, 0);
  flash_status(device->after, sizeof device->after, 14, 0, 0);
  load_reply(device->load, sizeof device->load, 16, -1, 40);
  const char *const replies[] = {device->before,  transaction_line,
                                 device->between, device->load,
                                 device->after,   NULL};
  for (size_t i = 0; i < COUNTOF(replies); ++i)
    device->replies[i] = replies[i];
}

static hal_status_t flash_case(flash_device_t *device, script_t *script,
                               jh_verify_result_t *result) {
  script->replies = device->replies;
  script->step_ms = 1;
  const jh_verify_options_t options = {.port = "COM7", .timeout_ms = 20000};
  return run_fixture("rp_flash_transaction", script, &options, result);
}

static void flash_pass_case(void) {
  flash_device_t device;
  flash_device(&device);
  script_t script = {0};
  jh_verify_result_t result;
  expect(flash_case(&device, &script, &result) == HAL_OK, "flash reports read");
  expect(result.outcome == JH_VERIFY_PASS, "flash reports pass");
  expect_text(script.sent, "STSLS", "the flash probe commands");
  expect(script.junk > 0 && script.slept == 200 + 20 * script.junk,
         "the port settles, then junk keeps CDC busy during the load");
  expect_fields(
      &result,
      "statusBefore.task0=5 statusBefore.task1=6 statusBefore.core0=0 "
      "statusBefore.core1=1 statusBefore.reset=2 statusBefore.fault=0 "
      "statusBefore.pc=00000000 statusBefore.lr=00000000 "
      "transactions.usb=1 transactions.raw=1 transactions.noop=1 "
      "transactions.core1=1 transactions.dma_ram=1 transactions.dma_xip=-2 "
      "transactions.xip=-1 transactions.recursive=-20 transactions.flash=1 "
      "transactions.interrupt=-14 transactions.recovery=1 "
      "transactions.count=1 load.init=1 load.dma=1 load.scan=1 load.kv0=1 "
      "load.kv1=1 load.fail=0 load.rb=1 load.writes=16 load.lines=16 "
      "load.guard=1 load.blocks=40 statusAfter.task0=14 statusAfter.task1=15 "
      "statusAfter.core0=0 statusAfter.core1=1 statusAfter.reset=2 "
      "statusAfter.fault=0 statusAfter.pc=00000000 statusAfter.lr=00000000",
      "flash fields");
  jh_verify_result_destroy(&result);

  /* The 32-bit task counters wrap between the status queries, core 0's
   * exactly to zero. */
  flash_status(device.before, sizeof device.before, UINT32_MAX - 5u, 0, 0);
  flash_status(device.between, sizeof device.between, UINT32_MAX - 1u, 0, 0);
  flash_status(device.after, sizeof device.after, 0, 0, 0);
  script_t wrapped = {0};
  const hal_status_t status = flash_case(&device, &wrapped, &result);
  expect(status == HAL_OK && result.outcome == JH_VERIFY_PASS,
         "task counters that wrap keep running");
  jh_verify_result_destroy(&result);
}

typedef enum {
  FLASH_FAULT,
  FLASH_AFFINITY,
  FLASH_INVALID_STATUS,
  FLASH_TRANSACTION,
  FLASH_ORDER,
  FLASH_CORE,
  FLASH_WRITE,
  FLASH_UNEXPECTED,
  FLASH_NO_BLOCKS,
  FLASH_LOAD_TIMEOUT,
  FLASH_FLOOD,
  FLASH_DROPPED,
  FLASH_STALLED,
  FLASH_RESTARTED,
  FLASH_NOT_RUNNING,
  FLASH_RESET,
  FLASH_COUNTER_RANGE
} flash_fault_t;

static void break_device(flash_device_t *device, flash_fault_t fault,
                         script_t *script) {
  static char transaction[sizeof transaction_line + 4];
  switch (fault) {
  case FLASH_FAULT:
    flash_status(device->before, sizeof device->before, 5, 0, 1);
    break;
  case FLASH_AFFINITY:
    flash_status(device->before, sizeof device->before, 5, 1, 0);
    break;
  case FLASH_INVALID_STATUS:
    device->replies[0] = "JHFLASH1 bogus\n";
    break;
  case FLASH_TRANSACTION:
    (void)snprintf(transaction, sizeof transaction,
                   "%.*s1 recovery=1 count=1\n",
                   (int)(strstr(transaction_line, "-14") - transaction_line),
                   transaction_line);
    device->replies[1] = transaction;
    break;
  case FLASH_ORDER:
    load_reply(device->load, sizeof device->load, 16, 3, 40);
    break;
  case FLASH_CORE:
    strstr(device->load, "i=3 core=1")[9] = '0';
    break;
  case FLASH_WRITE:
    strstr(device->load, "i=6 core=0 status=1")[18] = '0';
    break;
  case FLASH_UNEXPECTED:
    device->replies[3] = "JHLOAD bogus\n";
    break;
  case FLASH_NO_BLOCKS:
    load_reply(device->load, sizeof device->load, 16, -1, 0);
    break;
  case FLASH_LOAD_TIMEOUT:
    load_reply(device->load, sizeof device->load, 3, -1, 0);
    break;
  case FLASH_FLOOD:
    script->flood_after = 3;
    break;
  case FLASH_DROPPED:
    script->drop_after = 1;
    break;
  case FLASH_STALLED:
    flash_status(device->after, sizeof device->after, 9, 0, 0);
    break;
  case FLASH_RESTARTED:
    flash_status(device->after, sizeof device->after, 2, 0, 0);
    break;
  case FLASH_NOT_RUNNING:
    flash_status(device->before, sizeof device->before, 0, 0, 0);
    break;
  case FLASH_RESET:
    /* Counters that start again after a restart look like a wrap. */
    flash_status(device->before, sizeof device->before, 3000000000u, 0, 0);
    flash_status(device->between, sizeof device->between, 3000000123u, 0, 0);
    strstr(device->after, "reset=2")[6] = '4';
    break;
  case FLASH_COUNTER_RANGE:
    device->replies[2] = "JHFLASH1 task0=4294967305 task1=4294967306 core0=0 "
                         "core1=1 reset=2 fault=0 pc=00000000 lr=00000000\n";
    break;
  }
}

/* Returns the fake time at which the verifier stopped. */
static uint32_t flash_failure_case(flash_fault_t fault,
                                   hal_status_t wanted_status,
                                   const char *wanted,
                                   const char *description) {
  flash_device_t device;
  flash_device(&device);
  script_t script = {0};
  break_device(&device, fault, &script);
  jh_verify_result_t result;
  const hal_status_t status = flash_case(&device, &script, &result);
  expect_failure(status, &result, wanted_status, wanted, description);
  return script.now;
}

#define LOAD_DICT                                                              \
  "{'init': 1, 'dma': 1, 'scan': 1, 'kv0': 1, 'kv1': 1, 'fail': 0, 'rb': 1, "  \
  "'writes': 16, 'lines': 16, 'guard': 1}"

static void flash_failure_cases(void) {
  flash_failure_case(FLASH_FAULT, HAL_OK,
                     "previous boot ended in a fault: pc=0x10001234 "
                     "lr=0x1000abcd reset=2",
                     "a fault record");
  flash_failure_case(FLASH_AFFINITY, HAL_OK,
                     "invalid core affinity: {'task0': 5, 'task1': 6, "
                     "'core0': 1, 'core1': 1, 'reset': 2, 'fault': 0, "
                     "'pc': '00000000', 'lr': '00000000'}",
                     "a task on the wrong core");
  flash_failure_case(FLASH_INVALID_STATUS, HAL_OK,
                     "invalid status response: b'JHFLASH1 bogus\\n'",
                     "an invalid status line");
  flash_failure_case(
      FLASH_TRANSACTION, HAL_OK,
      "transaction result mismatch: expected {'usb': 1, 'raw': 1, 'noop': 1, "
      "'core1': 1, 'dma_ram': 1, 'dma_xip': -2, 'xip': -1, 'recursive': -20, "
      "'flash': 1, 'interrupt': -14, 'recovery': 1, 'count': 1}, got "
      "{'usb': 1, 'raw': 1, 'noop': 1, 'core1': 1, 'dma_ram': 1, "
      "'dma_xip': -2, 'xip': -1, 'recursive': -20, 'flash': 1, "
      "'interrupt': 1, 'recovery': 1, 'count': 1}",
      "an interrupt callback accepted");
  flash_failure_case(FLASH_ORDER, HAL_OK,
                     "load line out of order: b'JHLOAD i=4 core=1 status=1\\n'",
                     "a skipped load line");
  flash_failure_case(
      FLASH_CORE, HAL_OK,
      "load write on the wrong core: b'JHLOAD i=3 core=0 status=1\\n'",
      "a core-1 write made on core 0");
  flash_failure_case(FLASH_WRITE, HAL_OK,
                     "load write failed: b'JHLOAD i=6 core=0 status=0\\n'",
                     "a write without HAL_OK");
  flash_failure_case(FLASH_UNEXPECTED, HAL_OK,
                     "unexpected line during load: b'JHLOAD bogus\\n'",
                     "an unknown load line");
  flash_failure_case(FLASH_NO_BLOCKS, HAL_OK,
                     "load result mismatch: expected " LOAD_DICT
                     ", got " LOAD_DICT " blocks=0",
                     "a stalled ADC scan");
  const uint32_t stopped = flash_failure_case(
      FLASH_LOAD_TIMEOUT, HAL_ETIMEOUT,
      "load probe timed out after 3 of 16 writes", "an unfinished load probe");
  /* The load gets three times the 20 s command timeout, from its command. */
  expect(stopped > 60000 && stopped < 61000, "the load probe deadline");
  flash_failure_case(
      FLASH_FLOOD, HAL_EOVERFLOW,
      "the device kept sending after 1048576 stale bytes were dropped",
      "a device that floods the port before the load");
  flash_failure_case(FLASH_DROPPED, HAL_ETIMEOUT,
                     "device dropped off USB during the KV load probe; "
                     "reconnect and query S: a fault record names the crash "
                     "site",
                     "a device that stops reading during the load");
  flash_failure_case(FLASH_STALLED, HAL_OK,
                     "core-0 task did not resume after flash operations",
                     "a task stopped by the load");
  flash_failure_case(FLASH_RESTARTED, HAL_OK,
                     "core-0 task did not resume after flash operations",
                     "task counters that start again after a restart");
  flash_failure_case(FLASH_NOT_RUNNING, HAL_OK,
                     "application tasks are not running: {'task0': 0, "
                     "'task1': 1, 'core0': 0, 'core1': 1, 'reset': 2, "
                     "'fault': 0, 'pc': '00000000', 'lr': '00000000'}",
                     "a task that has not run before the probes");
  flash_failure_case(FLASH_RESET, HAL_OK,
                     "the device restarted during the flash operations: "
                     "reset cause 2 before, 2 between and 4 after the probes",
                     "a restart with counters that pass for a wrap");
  flash_failure_case(FLASH_COUNTER_RANGE, HAL_OK,
                     "invalid status response: b'JHFLASH1 task0=4294967305 "
                     "task1=4294967306 core0=0 core1=1 reset=2 fault=0 "
                     "pc=00000000 lr=00000000\\n'",
                     "a task counter past 32 bits");
}

typedef struct {
  int eeprom, littlefs, size;
  unsigned count, startup_format, total, used;
} storage_status_t;

/* An rp_storage device: its status before the reset, the mount result of the
 * explicit format, its status after the reset, or an invalid first reply. */
typedef struct {
  storage_status_t before, after;
  int mount, format_size;
  unsigned format_total, format_used;
  const char *invalid;
  char lines[3][160];
  const char *replies[5];
} storage_device_t;

static void storage_line(char *out, size_t size,
                         const storage_status_t *status) {
  (void)snprintf(out, size,
                 "JHSTORAGE1 eeprom=%d commit=1 count=%u littlefs=%d "
                 "startup_format=%u size=%d total=%u used=%u\n",
                 status->eeprom, status->count, status->littlefs,
                 status->startup_format, status->size, status->total,
                 status->used);
}

/* A device that passes, changed by each failure case before its replies. */
static storage_device_t storage_device(void) {
  const storage_status_t status = {.eeprom = 1,
                                   .littlefs = 1,
                                   .size = 1,
                                   .count = 7,
                                   .total = 65536,
                                   .used = 8192};
  storage_device_t device = {.before = status,
                             .after = status,
                             .mount = 1,
                             .format_size = 1,
                             .format_total = 65536,
                             .format_used = 8192};
  device.after.count = 8;
  return device;
}

/* The replies to S, F, R (none) and S after the reset. */
static void storage_replies(storage_device_t *device) {
  storage_line(device->lines[0], sizeof device->lines[0], &device->before);
  (void)snprintf(device->lines[1], sizeof device->lines[1],
                 "JHSTORAGE-FORMAT format=1 mount=%d size=%d total=%u "
                 "used=%u\n",
                 device->mount, device->format_size, device->format_total,
                 device->format_used);
  storage_line(device->lines[2], sizeof device->lines[2], &device->after);
  const char *const replies[] = {device->invalid != NULL ? device->invalid
                                                         : device->lines[0],
                                 device->lines[1], "", device->lines[2], NULL};
  for (size_t i = 0; i < COUNTOF(replies); ++i)
    device->replies[i] = replies[i];
}

static hal_status_t storage_case(storage_device_t *device, script_t *script,
                                 jh_verify_result_t *result) {
  storage_replies(device);
  script->replies = device->replies;
  script->step_ms = 1;
  const jh_verify_options_t options = {.port = "COM7", .timeout_ms = 20000};
  return run_fixture("rp_storage", script, &options, result);
}

static void storage_pass_case(void) {
  storage_device_t device = storage_device();
  script_t script = {.refused = 2};
  jh_verify_result_t result;
  expect(storage_case(&device, &script, &result) == HAL_OK,
         "storage reports read");
  expect(result.outcome == JH_VERIFY_PASS, "storage reports pass");
  expect_text(script.sent, "SFRS", "the storage probe commands");
  expect(script.closes == 1 && script.opens == 3,
         "the port reopens once the reset device is back");
  expect(script.slept == 100 + JH_VERIFY_RECONNECT_PAUSE_MS +
                             2 * JH_VERIFY_RECONNECT_STEP_MS + 100,
         "the port settles after each open");
  expect_fields(
      &result,
      "before.eeprom=1 before.commit=1 before.count=7 before.littlefs=1 "
      "before.startupFormat=0 before.size=1 before.total=65536 "
      "before.used=8192 format.format=1 format.mount=1 format.size=1 "
      "format.total=65536 format.used=8192 afterReset.eeprom=1 "
      "afterReset.commit=1 afterReset.count=8 afterReset.littlefs=1 "
      "afterReset.startupFormat=0 afterReset.size=1 afterReset.total=65536 "
      "afterReset.used=8192",
      "storage fields");
  jh_verify_result_destroy(&result);
}

typedef enum {
  STORAGE_EEPROM,
  STORAGE_LITTLEFS,
  STORAGE_SIZE,
  STORAGE_USAGE,
  STORAGE_FORMAT,
  STORAGE_FORMAT_SIZE,
  STORAGE_FORMAT_FULL,
  STORAGE_FORMAT_QUERY,
  STORAGE_AFTER,
  STORAGE_NOT_PERSISTED,
  STORAGE_REFORMATTED,
  STORAGE_INVALID,
  STORAGE_ABSENT
} storage_fault_t;

static void break_storage(storage_device_t *device, storage_fault_t fault,
                          script_t *script) {
  switch (fault) {
  case STORAGE_EEPROM:
    device->before.eeprom = -3;
    break;
  case STORAGE_LITTLEFS:
    device->before.total = 32768;
    break;
  case STORAGE_SIZE:
    device->before.size = -5;
    device->before.used = 0;
    break;
  case STORAGE_USAGE:
    device->before.used = 65537;
    break;
  case STORAGE_FORMAT:
    device->mount = -2;
    break;
  case STORAGE_FORMAT_SIZE:
    device->format_total = 32768;
    break;
  case STORAGE_FORMAT_FULL:
    device->format_used = 65536;
    break;
  case STORAGE_FORMAT_QUERY:
    device->format_size = -5;
    device->format_used = 0;
    break;
  case STORAGE_AFTER:
    device->after.littlefs = -5;
    break;
  case STORAGE_NOT_PERSISTED:
    device->after.count = 7;
    break;
  case STORAGE_REFORMATTED:
    device->after.startup_format = 1;
    break;
  case STORAGE_INVALID:
    device->invalid = "JHSTORAGE1 bogus\n";
    break;
  case STORAGE_ABSENT:
    script->refused = SIZE_MAX;
    break;
  }
}

/* Returns the fake time at which the verifier stopped. */
static uint32_t storage_failure_case(storage_fault_t fault,
                                     hal_status_t wanted_status,
                                     const char *wanted,
                                     const char *description) {
  storage_device_t device = storage_device();
  script_t script = {0};
  break_storage(&device, fault, &script);
  jh_verify_result_t result;
  const hal_status_t status = storage_case(&device, &script, &result);
  expect_failure(status, &result, wanted_status, wanted, description);
  return script.now;
}

#define STORAGE_DICT_SIZE(eeprom, count, littlefs, format, size, total, used)  \
  "{'eeprom': " #eeprom ", 'commit': 1, 'count': " #count                      \
  ", 'littlefs': " #littlefs ", 'startupFormat': " #format ", 'size': " #size  \
  ", 'total': " #total ", 'used': " #used "}"
#define STORAGE_DICT(eeprom, count, littlefs, format, total, used)             \
  STORAGE_DICT_SIZE(eeprom, count, littlefs, format, 1, total, used)

static void storage_failure_cases(void) {
  storage_failure_case(
      STORAGE_EEPROM, HAL_OK,
      "EEPROM operation failed: " STORAGE_DICT(-3, 7, 1, 0, 65536, 8192),
      "a failed EEPROM commit");
  storage_failure_case(
      STORAGE_LITTLEFS, HAL_OK,
      "LittleFS operation failed: " STORAGE_DICT(1, 7, 1, 0, 32768, 8192),
      "a LittleFS of another size");
  storage_failure_case(
      STORAGE_SIZE, HAL_OK,
      "LittleFS operation failed: " STORAGE_DICT_SIZE(1, 7, 1, 0, -5, 65536, 0),
      "a failed size query");
  storage_failure_case(
      STORAGE_USAGE, HAL_OK,
      "invalid LittleFS usage: " STORAGE_DICT(1, 7, 1, 0, 65536, 65537),
      "more used than total");
  storage_failure_case(STORAGE_FORMAT, HAL_OK,
                       "explicit LittleFS format failed: {'format': 1, "
                       "'mount': -2, 'size': 1, 'total': 65536, 'used': 8192}",
                       "a format that does not mount");
  storage_failure_case(STORAGE_FORMAT_SIZE, HAL_OK,
                       "explicit LittleFS format failed: {'format': 1, "
                       "'mount': 1, 'size': 1, 'total': 32768, 'used': 8192}",
                       "a format of another size");
  storage_failure_case(STORAGE_FORMAT_FULL, HAL_OK,
                       "explicit LittleFS format failed: {'format': 1, "
                       "'mount': 1, 'size': 1, 'total': 65536, 'used': 65536}",
                       "a fresh LittleFS without room");
  storage_failure_case(STORAGE_FORMAT_QUERY, HAL_OK,
                       "explicit LittleFS format failed: {'format': 1, "
                       "'mount': 1, 'size': -5, 'total': 65536, 'used': 0}",
                       "a failed size query after the format");
  storage_failure_case(
      STORAGE_AFTER, HAL_OK,
      "LittleFS operation failed: " STORAGE_DICT(1, 8, -5, 0, 65536, 8192),
      "a status after the reset");
  storage_failure_case(
      STORAGE_NOT_PERSISTED, HAL_OK,
      "EEPROM did not persist across reset: before=" STORAGE_DICT(
          1, 7, 1, 0, 65536, 8192) ", after=" STORAGE_DICT(1, 7, 1, 0, 65536,
                                                           8192),
      "a boot count that did not grow");
  storage_failure_case(STORAGE_REFORMATTED, HAL_OK,
                       "LittleFS did not mount after reset: " STORAGE_DICT(
                           1, 8, 1, 1, 65536, 8192),
                       "a format at startup after the reset");
  storage_failure_case(STORAGE_INVALID, HAL_OK,
                       "invalid response: b'JHSTORAGE1 bogus\\n'",
                       "an invalid status line");
  const uint32_t stopped = storage_failure_case(
      STORAGE_ABSENT, HAL_ETIMEOUT, "device did not reconnect at COM7",
      "a device that does not come back");
  /* The wait starts after the pause and lasts the 20 s command timeout. */
  expect(stopped >= 20000 + JH_VERIFY_RECONNECT_PAUSE_MS &&
             stopped < 21000 + JH_VERIFY_RECONNECT_PAUSE_MS,
         "the reconnect deadline");

  /* The last wait before the deadline is shorter than the step, and one
   * more open is tried at the deadline. */
  jh_verify_session_t session;
  script_t away = {.refused = SIZE_MAX};
  attach(&session, &away);
  expect(jh_verify_reconnect(&session, 250) == HAL_ETIMEOUT &&
             away.now == JH_VERIFY_RECONNECT_PAUSE_MS + 250 && away.opens == 4,
         "the reconnect stops at its deadline");

  /* Running out of memory is not a device that is still away. */
  storage_device_t device = storage_device();
  script_t script = {.refused = SIZE_MAX, .refusal = HAL_ENOMEM};
  jh_verify_result_t result;
  expect(storage_case(&device, &script, &result) == HAL_ENOMEM &&
             script.opens == 1,
         "an open out of memory stops the reconnect");
  jh_verify_result_destroy(&result);
}

/* An rp_usb_multicore device of four records per producer; skipped leaves
 * out sequences of producer 1, one bit each, and extra follows the first
 * record. */
typedef struct {
  const char *target, *extra;
  unsigned requested, core1, observed1, skipped;
  int status1;
  bool silent;
  char stream[1024];
  const char *replies[2];
} usb_device_t;

static usb_device_t usb_device(void) {
  return (usb_device_t){.target = "rp2040",
                        .requested = 4,
                        .core1 = 4,
                        .observed1 = 1,
                        .status1 = 1};
}

/* The token of the firmware's record_token(). */
static uint32_t usb_token(unsigned producer, unsigned sequence) {
  return (sequence * 2654435761u) ^ (producer * 0x9e3779b9u) ^ 0x4a485532u;
}

/* The records of both producers, interleaved, then the result. */
static void usb_replies(usb_device_t *device) {
  char *out = device->stream;
  size_t used = 0;
  const size_t size = sizeof device->stream;
  for (unsigned sequence = 0; sequence < 4; ++sequence)
    for (unsigned producer = 0; producer < 2; ++producer)
      if (producer == 0 || (device->skipped >> sequence & 1u) == 0)
        used += (size_t)snprintf(
            out + used, size - used,
            "JHUSB2 core=%u seq=%06u token=%08" PRIx32 "\n%s", producer,
            sequence, usb_token(producer, sequence),
            used == 0 && device->extra != NULL ? device->extra : "");
  if (!device->silent)
    (void)snprintf(out + used, size - used,
                   "JHUSB2-RESULT target=%s board=pico runtime=baremetal "
                   "requested=%u core0=4 core1=%u status0=1 status1=%d "
                   "observed0=0 observed1=%u\n",
                   device->target, device->requested, device->core1,
                   device->status1, device->observed1);
  device->replies[0] = device->stream;
  device->replies[1] = NULL;
}

/* Every byte costs 20 ms, so a silent port reaches the 60 s deadline in a
 * few thousand reads. */
static hal_status_t usb_case(usb_device_t *device, script_t *script,
                             jh_verify_result_t *result) {
  usb_replies(device);
  script->replies = device->replies;
  script->step_ms = 20;
  const jh_verify_options_t options = {.port = "COM7",
                                       .target = "rp2040",
                                       .board = "pico",
                                       .runtime = "baremetal",
                                       .timeout_ms = 60000,
                                       .records = 4};
  return run_fixture("rp_usb_multicore", script, &options, result);
}

static void usb_pass_case(void) {
  usb_device_t device = usb_device();
  script_t script = {0};
  jh_verify_result_t result;
  expect(usb_case(&device, &script, &result) == HAL_OK, "USB records read");
  expect(result.outcome == JH_VERIFY_PASS, "USB records pass");
  expect_text(script.sent, "G", "the USB probe command");
  expect(script.slept == 100, "the port settles before the command");
  static const char *const names[] = {"target",
                                      "board",
                                      "runtime",
                                      "requested",
                                      "core0",
                                      "core1",
                                      "status0",
                                      "status1",
                                      "observed0",
                                      "observed1",
                                      "records_per_core",
                                      "total_records",
                                      "elapsed_ms",
                                      "records_per_second"};
  static const char *const texts[] = {"rp2040", "pico", "baremetal"};
  const int64_t elapsed = script.now - 100;
  const int64_t numbers[] = {
      0, 0, 0, 4, 4, 4,       1,
      1, 0, 1, 4, 8, elapsed, (8000 + elapsed / 2) / elapsed};
  expect(jb_vector_size(&result.fields) == COUNTOF(names), "USB fields");
  for (size_t i = 0; i < jb_vector_size(&result.fields); ++i) {
    const jh_verify_field_t *field = jb_vector_const_at(&result.fields, i);
    expect_text(field->name, names[i], "USB field name");
    expect(i < COUNTOF(texts)
               ? field->is_text &&
                     strcmp(jb_string_data(&field->text), texts[i]) == 0
               : !field->is_text && field->number == numbers[i],
           names[i]);
  }
  jh_verify_result_destroy(&result);
}

typedef enum {
  USB_PRODUCER,
  USB_RANGE,
  USB_DUPLICATE,
  USB_TOKEN,
  USB_MALFORMED,
  USB_IDENTITY,
  USB_REQUESTED,
  USB_STATUS,
  USB_COUNTERS,
  USB_AFFINITY,
  USB_MISSING,
  USB_SILENT
} usb_fault_t;

static void break_usb(usb_device_t *device, usb_fault_t fault) {
  static const char *const extra[] = {
      [USB_PRODUCER] = "JHUSB2 core=2 seq=000000 token=00000000\n",
      [USB_RANGE] = "JHUSB2 core=0 seq=000004 token=00000000\n",
      [USB_DUPLICATE] = "JHUSB2 core=0 seq=000000 token=00000000\n",
      [USB_TOKEN] = "JHUSB2 core=1 seq=000001 token=00000000\n",
      [USB_MALFORMED] =
          "JHUSB2 core=0 seq=00JHUSB2 core=1 seq=000000 token=d47f2c8b\n"};
  if ((size_t)fault < COUNTOF(extra))
    device->extra = extra[fault];
  switch (fault) {
  case USB_IDENTITY:
    device->target = "rp2350-arm";
    break;
  case USB_REQUESTED:
    device->requested = 8;
    break;
  case USB_STATUS:
    device->status1 = -3;
    break;
  case USB_COUNTERS:
    device->core1 = 3;
    break;
  case USB_AFFINITY:
    device->observed1 = 0;
    break;
  case USB_MISSING:
    device->skipped = 0xau;
    break;
  case USB_SILENT:
    device->silent = true;
    break;
  default:
    break;
  }
}

/* Returns the fake time at which the verifier stopped. */
static uint32_t usb_failure_case(usb_fault_t fault, hal_status_t wanted_status,
                                 const char *wanted, const char *description) {
  usb_device_t device = usb_device();
  break_usb(&device, fault);
  script_t script = {0};
  jh_verify_result_t result;
  const hal_status_t status = usb_case(&device, &script, &result);
  expect_failure(status, &result, wanted_status, wanted, description);
  return script.now;
}

#define USB_RESULT(target, requested, core1, status1, observed1)               \
  "{'target': '" target "', 'board': 'pico', 'runtime': 'baremetal', "         \
  "'requested': " #requested ", 'core0': 4, 'core1': " #core1                  \
  ", 'status0': 1, 'status1': " #status1                                       \
  ", 'observed0': 0, 'observed1': " #observed1 "}"

static void usb_record_cases(void) {
  usb_failure_case(USB_PRODUCER, HAL_OK,
                   "invalid producer in record: b'JHUSB2 core=2 seq=000000 "
                   "token=00000000\\n'",
                   "a third producer");
  usb_failure_case(USB_RANGE, HAL_OK,
                   "out-of-range sequence: b'JHUSB2 core=0 seq=000004 "
                   "token=00000000\\n'",
                   "a record past the requested count");
  usb_failure_case(USB_DUPLICATE, HAL_OK,
                   "duplicate record: b'JHUSB2 core=0 seq=000000 "
                   "token=00000000\\n'",
                   "a record sent twice");
  usb_failure_case(USB_TOKEN, HAL_OK,
                   "record token mismatch: expected=4a48553a, line=b'JHUSB2 "
                   "core=1 seq=000001 token=00000000\\n'",
                   "a corrupted record");
  usb_failure_case(USB_MALFORMED, HAL_OK,
                   "malformed or interleaved multicore USB record: b'JHUSB2 "
                   "core=0 seq=00JHUSB2 core=1 seq=000000 token=d47f2c8b\\n'",
                   "records of both producers mixed in one line");
}

static void usb_result_cases(void) {
  usb_failure_case(USB_IDENTITY, HAL_OK,
                   "firmware identity mismatch: expected={'target': "
                   "'rp2040', 'board': 'pico', 'runtime': 'baremetal'}, "
                   "actual={'target': 'rp2350-arm', 'board': 'pico', "
                   "'runtime': 'baremetal'}",
                   "firmware of another target");
  usb_failure_case(
      USB_REQUESTED, HAL_OK,
      "firmware record count mismatch: " USB_RESULT("rp2040", 8, 4, 1, 1),
      "firmware built for another count");
  usb_failure_case(USB_STATUS, HAL_OK,
                   "producer failed: " USB_RESULT("rp2040", 4, 4, -3, 1),
                   "a failed producer");
  usb_failure_case(
      USB_COUNTERS, HAL_OK,
      "incomplete firmware counters: " USB_RESULT("rp2040", 4, 3, 1, 1),
      "a producer that stopped early");
  usb_failure_case(
      USB_AFFINITY, HAL_OK,
      "invalid producer affinity: " USB_RESULT("rp2040", 4, 4, 1, 0),
      "both producers on core 0");
  usb_failure_case(USB_MISSING, HAL_OK, "producer 1 missing records: [1, 3]",
                   "records lost on the way");
  const uint32_t stopped =
      usb_failure_case(USB_SILENT, HAL_ETIMEOUT, "incomplete line: b''",
                       "no result after the records");
  /* The 60 s deadline counts from the command once the port settled, not
   * from the last record. */
  expect(stopped >= 60100 && stopped < 60200, "the USB run deadline");
}

enum {
  GPIO_CHECKS,
  GPIO_FAILED,
  GPIO_ATTACH,
  GPIO_A_HITS = 6,
  GPIO_A_PIN,
  GPIO_B_HITS,
  GPIO_B_PIN,
  GPIO_SWAP_HITS,
  GPIO_PLAIN_HITS = 12,
  GPIO_VALUES
};
static const char *const gpio_names[] = {
    "checks",    "failed",   "attach",    "owner",  "owner_core",
    "detached",  "a_hits",   "a_pin",     "b_hits", "b_pin",
    "swap_hits", "swap_pin", "plain_hits"};
/* The handlers saw the ctxA and ctxB pins the options take from the
 * assembly; the statuses are diagnostics the verifier does not judge. */
static const int64_t gpio_passing[GPIO_VALUES] = {20, 0, 0, 0, 0, -2, 3,
                                                  6,  3, 7, 2, 9, 4};

/* The passing report with count values changed: {index, value} pairs. */
static void gpio_line(char *out, size_t size, const int64_t (*changes)[2],
                      size_t count) {
  int64_t v[GPIO_VALUES];
  memcpy(v, gpio_passing, sizeof v);
  for (size_t i = 0; i < count; ++i)
    v[changes[i][0]] = changes[i][1];
  (void)snprintf(out, size,
                 "JHGPIOIRQ1 checks=%" PRId64 " failed=0x%08" PRIx64
                 " attach=%" PRId64 " owner=%" PRId64 " owner_core=%" PRId64
                 " detached=%" PRId64 " a=%" PRId64 "/%" PRId64 " b=%" PRId64
                 "/%" PRId64 " swap=%" PRId64 "/%" PRId64 " plain=%" PRId64
                 "\n",
                 v[0], (uint64_t)v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8],
                 v[9], v[10], v[11], v[12]);
}

/* Run the rp_gpio_irq_context verifier against reply, with ctxA on pin 6
 * and ctxB on pin 7; a stale line waits in the port before the probe. */
static hal_status_t gpio_case(const char *reply, script_t *script,
                              jh_verify_result_t *result) {
  script->stale = "JHGPIOIRQ1 stale\n";
  script->data = reply;
  script->step_ms = 1;
  const jh_verify_options_t options = {
      .port = "COM7", .timeout_ms = 1000, .pins = {6, 7}};
  return run_fixture("rp_gpio_irq_context", script, &options, result);
}

static void gpio_pass_case(void) {
  char line[256];
  gpio_line(line, sizeof line, NULL, 0);
  script_t script = {0};
  jh_verify_result_t result;
  expect(gpio_case(line, &script, &result) == HAL_OK, "GPIO report read");
  expect(result.outcome == JH_VERIFY_PASS, "GPIO report passes");
  expect_text(script.sent, "T", "the GPIO probe command");
  expect(script.slept == 100, "the port settles before the GPIO probe");
  expect_numbers(&result, gpio_names, gpio_passing, GPIO_VALUES, "GPIO fields");
  jh_verify_result_destroy(&result);
}

static void gpio_failure_case(const char *reply, hal_status_t wanted_status,
                              const char *wanted, const char *description) {
  script_t script = {0};
  jh_verify_result_t result;
  const hal_status_t status = gpio_case(reply, &script, &result);
  expect_failure(status, &result, wanted_status, wanted, description);
}

static void gpio_changed_case(const int64_t (*changes)[2], size_t count,
                              const char *wanted, const char *description) {
  char line[256];
  gpio_line(line, sizeof line, changes, count);
  gpio_failure_case(line, HAL_OK, wanted, description);
}

#define GPIO_ZERO(name) name " stayed at zero: no edge reached the handler"

static void gpio_failure_cases(void) {
  gpio_changed_case((const int64_t[][2]){{GPIO_CHECKS, 18}}, 1,
                    "ran 18 checks, expected 20",
                    "firmware with the checks of an older build");
  gpio_changed_case((const int64_t[][2]){{GPIO_FAILED, 0x5}}, 1,
                    "failed checks bitmask 0x00000005", "failed checks");
  gpio_changed_case((const int64_t[][2]){{GPIO_A_PIN, 7}, {GPIO_B_PIN, 6}}, 2,
                    "handler saw pins 7/6, expected 6/7", "swapped contexts");
  gpio_changed_case((const int64_t[][2]){{GPIO_A_PIN, 2}}, 1,
                    "handler saw pins 2/7, expected 6/7", "another ctxA pin");
  gpio_changed_case((const int64_t[][2]){{GPIO_B_PIN, 3}}, 1,
                    "handler saw pins 6/3, expected 6/7", "another ctxB pin");
  gpio_changed_case(
      (const int64_t[][2]){{GPIO_B_HITS, 0}, {GPIO_PLAIN_HITS, 0}}, 2,
      GPIO_ZERO("b_hits") "; " GPIO_ZERO("plain_hits"), "pins without edges");
  gpio_changed_case((const int64_t[][2]){{GPIO_FAILED, INT64_MAX}}, 1,
                    "failed checks bitmask 0x7fffffffffffffff",
                    "the largest bitmask");
  /* The firmware stops after a failed attach: every problem is reported. */
  char line[256];
  gpio_line(line, sizeof line,
            (const int64_t[][2]){{GPIO_FAILED, 1},
                                 {GPIO_ATTACH, -3},
                                 {GPIO_A_HITS, 0},
                                 {GPIO_A_PIN, 0},
                                 {GPIO_B_HITS, 0},
                                 {GPIO_B_PIN, 0},
                                 {GPIO_SWAP_HITS, 0},
                                 {GPIO_PLAIN_HITS, 0}},
            8);
  script_t script = {0};
  jh_verify_result_t result;
  const hal_status_t status = gpio_case(line, &script, &result);
  expect(jb_vector_size(&result.fields) == GPIO_VALUES,
         "a failed report keeps its values");
  expect_failure(
      status, &result, HAL_OK,
      "failed checks bitmask 0x00000001; handler saw pins 0/0, "
      "expected 6/7; " GPIO_ZERO("a_hits") "; " GPIO_ZERO(
          "b_hits") "; " GPIO_ZERO("swap_hits") "; " GPIO_ZERO("plain_hits"),
      "a failed attach");
  static const char *const invalid[] = {
      "JHGPIOIRQ1 checks=18 failed=0x0 attach=0\n",
      "JHGPIOIRQ1 checks=18 failed=0x8000000000000000 attach=0 owner=0 "
      "owner_core=0 detached=-2 a=3/6 b=3/7 swap=2/9 plain=4\n",
      "JHGPIOIRQ1 checks=9223372036854775808 failed=0x0 attach=0 owner=0 "
      "owner_core=0 detached=-2 a=3/6 b=3/7 swap=2/9 plain=4\n"};
  static const char *const wanted[] = {
      "invalid response: b'JHGPIOIRQ1 checks=18 failed=0x0 attach=0\\n'",
      "invalid response: b'JHGPIOIRQ1 checks=18 failed=0x8000000000000000 ",
      "invalid response: b'JHGPIOIRQ1 checks=9223372036854775808 "};
  for (size_t i = 0; i < COUNTOF(invalid); ++i) {
    script_t bad = {0};
    jh_verify_result_t parsed;
    const hal_status_t read = gpio_case(invalid[i], &bad, &parsed);
    expect(read == HAL_OK && parsed.outcome == JH_VERIFY_FAIL &&
               strncmp(message(&parsed), wanted[i], strlen(wanted[i])) == 0,
           message(&parsed));
    jh_verify_result_destroy(&parsed);
  }
  gpio_failure_case("", HAL_ETIMEOUT, "incomplete line: b''", "no report");
}

/* payload, "key=value" tokens separated by spaces, as a Python dict: values
 * of digits become ints and the others str. */
static void python_dict(char *out, size_t size, const char *payload) {
  size_t used = (size_t)snprintf(out, size, "{");
  for (const char *at = payload; *at != '\0' && used < size;) {
    const char *end = strchr(at, ' ');
    const size_t length = end != NULL ? (size_t)(end - at) : strlen(at);
    const char *value = (const char *)memchr(at, '=', length) + 1;
    const int key = (int)(value - at - 1), rest = (int)length - key - 1;
    const char *quote = strspn(value, "0123456789") >= (size_t)rest ? "" : "'";
    used += (size_t)snprintf(out + used, size - used, "%s'%.*s': %s%.*s%s",
                             at != payload ? ", " : "", key, at, quote, rest,
                             value, quote);
    at += length + (end != NULL);
  }
  if (used < size)
    (void)snprintf(out + used, size - used, "}");
}

/* text followed by python_dict of payload. */
static void failure_text(char *out, size_t size, const char *text,
                         const char *payload) {
  const size_t used = (size_t)snprintf(out, size, "%s", text);
  if (used < size)
    python_dict(out + used, size - used, payload);
}

/* A report of a key=value verifier with from replaced by to fails with text
 * followed by its dict. */
typedef struct {
  const char *from, *to, *text;
} change_t;

static void changed_cases(const char *fixture, const char *prefix,
                          const char *payload, const change_t *changes,
                          size_t count, const jh_verify_options_t *options) {
  for (size_t i = 0; i < count; ++i) {
    const char *at = strstr(payload, changes[i].from);
    if (!expect(at != NULL, changes[i].from))
      continue;
    char changed[1024], data[1100], wanted[2048];
    (void)snprintf(changed, sizeof changed, "%.*s%s%s", (int)(at - payload),
                   payload, changes[i].to, at + strlen(changes[i].from));
    (void)snprintf(data, sizeof data, "%s%s\n", prefix, changed);
    failure_text(wanted, sizeof wanted, changes[i].text, changed);
    script_t script = {.passive = true, .data = data};
    jh_verify_result_t result;
    const hal_status_t status = run_fixture(fixture, &script, options, &result);
    expect_failure(status, &result, HAL_OK, wanted, changes[i].to);
  }
}

/* parse_report of the ESP32-S3 Python verifiers: the first position and the
 * last value of a repeated key, int() forms and whitespace beyond ASCII. */
static void keyed_parse_cases(void) {
  static const char *const names[] = {"n", "s"};
  static const jh_verify_keys_t keys = {"JHK ", names, 2, 1u};
  jh_verify_keyed_t report;
  if (!expect(jh_verify_keyed_init(&report) == HAL_OK, "keyed report"))
    return;
  bool matched = false;
  jb_string_t text = {0};
  hal_status_t status = jb_string_init(&text, jb_heap_allocator());
  expect(jh_verify_keyed_parse(&keys,
                               jh_span("I (5) x: JHK n=+0_7 s=a=b "
                                       "n=8\r\n"),
                               &report, &matched) == HAL_OK &&
             matched && jh_verify_keyed_complete(&keys, &report) &&
             jh_verify_keyed_value(&report, 0, NULL) == 8,
         "a repeated key keeps its first position and its last value");
  jh_verify_keyed_put(&text, &status, &keys, &report);
  expect_text(jb_string_data(&text), "{'n': 8, 's': 'a=b'}",
              "the dict of a report");
  expect(jh_verify_keyed_parse(&keys,
                               jh_span("JHK n=-99999999999999999999"
                                       "\xe3\x80\x80s=\xff"),
                               &report, &matched) == HAL_OK &&
             matched && jh_verify_keyed_value(&report, 0, NULL) == INT64_MIN,
         "an ideographic space separates tokens and an integer saturates");
  jb_string_clear(&text);
  jh_verify_keyed_put(&text, &status, &keys, &report);
  expect_text(jb_string_data(&text),
              "{'n': -9223372036854775808, "
              "'s': '\xef\xbf\xbd'}",
              "a value that is not UTF-8");
  static const char *const rejected[] = {"JHK n=1 =2", "JHK s=",    "JHK n=1.5",
                                         "JHK n",      "x JHK\r\n", "JH n=1"};
  for (size_t i = 0; i < COUNTOF(rejected); ++i)
    expect(jh_verify_keyed_parse(&keys, jh_span(rejected[i]), &report,
                                 &matched) == HAL_OK &&
               !matched,
           rejected[i]);
  expect(jh_verify_keyed_parse(&keys, jh_span("JHK z=1 s=x"), &report,
                               &matched) == HAL_OK &&
             matched && !jh_verify_keyed_complete(&keys, &report),
         "a report with another key is not complete");
  jb_string_clear(&text);
  jh_verify_keyed_put_keys(&text, &status, &report);
  expect(status == HAL_OK, "keyed texts");
  expect_text(jb_string_data(&text), "['s', 'z']", "the sorted keys");
  jb_string_destroy(&text);
  jh_verify_keyed_destroy(&report);
}

#define SCAN_PASS                                                              \
  "JHSTM32REPORT boot=2 verdict=0x03040a3f persist=1 wdg=1 keys=4 cap=32 "     \
  "gen=1 scan=1 blocks=12 period_ns=24000"
#define SCAN_ODD                                                               \
  "JHSTM32REPORT boot=1 verdict=0x00000000 persist=0 wdg=0 keys=0 cap=32 "     \
  "gen=0 scan=0 blocks=0 period_ns=0"

/* Run the stm32_storage_scan verifier: a stale report of the image before
 * the upload comes in one burst, the fixture reports from data_at on. */
static hal_status_t scan_case(script_t *script, uint32_t timeout_ms,
                              jh_verify_result_t *result) {
  script->passive = true;
  script->stale = "JHSTM32REPORT boot=4 verdict=0x0000003f persist=0 wdg=0 "
                  "keys=0 cap=0 gen=0 scan=0 blocks=0 period_ns=0\n";
  if (script->data_at == 0)
    script->data_at = 1000;
  const jh_verify_options_t options = {.port = "COM7",
                                       .timeout_ms = timeout_ms};
  return run_fixture("stm32_storage_scan", script, &options, result);
}

static void scan_pass_case(void) {
  /* The odd boot reports while its checks run; the log keeps 40 lines. */
  char data[2048], log[1024];
  size_t used = (size_t)snprintf(data, sizeof data, "boot banner\r\n");
  size_t logged = 0;
  for (int i = 0; i < 40; ++i) {
    char line[32];
    (void)snprintf(line, sizeof line, "JHSTM32 check %d\r\n", i);
    used += (size_t)snprintf(data + used, sizeof data - used, "%s", line);
    if (i >= 2)
      logged += (size_t)snprintf(log + logged, sizeof log - logged,
                                 "JHSTM32 check %d\n", i);
  }
  (void)snprintf(data + used, sizeof data - used,
                 SCAN_ODD "\r\n" SCAN_PASS "\r\n");
  (void)snprintf(log + logged, sizeof log - logged, SCAN_ODD "\n" SCAN_PASS);
  script_t script = {.data = data};
  jh_verify_result_t result;
  expect(scan_case(&script, 120000, &result) == HAL_OK &&
             result.outcome == JH_VERIFY_PASS,
         "the report of an even boot passes");
  char wanted[2048];
  (void)snprintf(wanted, sizeof wanted,
                 "boot=2 verdict=0x03040a3f maskMatches=10 kvWrites=4 "
                 "commitMaxMs=3 persist=1 watchdogReset=1 keys=4 "
                 "keyCapacity=32 generation=1 scan=1 blocks=12 "
                 "framePeriodNs=24000 log=%s",
                 log);
  expect_fields(&result, wanted, "storage scan fields");
  jh_verify_result_destroy(&result);
}

static void scan_failure_case(const char *data, uint32_t timeout_ms,
                              hal_status_t wanted_status, const char *wanted,
                              const char *description) {
  script_t script = {.data = data};
  jh_verify_result_t result;
  const hal_status_t status = scan_case(&script, timeout_ms, &result);
  expect(script.now <= timeout_ms + 100, description);
  expect_failure(status, &result, wanted_status, wanted, description);
}

static void scan_failure_cases(void) {
  scan_failure_case("JHSTM32REPORT boot=6 verdict=0x0000003e persist=1 wdg=1 "
                    "keys=4 cap=32 gen=1 scan=1 blocks=12 period_ns=24000\n",
                    120000, HAL_OK,
                    "verdict bits; masked interrupt runs; kv writes during "
                    "scan",
                    "the checks of the verdict word");
  scan_failure_case("JHSTM32REPORT boot=2 verdict=0x03040a3f persist=1 wdg=0 "
                    "keys=3 cap=32 gen=1 scan=0 blocks=12 period_ns=24000\n",
                    120000, HAL_OK,
                    "persistence across the watchdog reset; kv stats; scan "
                    "after reset",
                    "the checks of the even boot");
  scan_failure_case(
      SCAN_ODD "\r\nrestart\r\n" SCAN_ODD "\r\n", 3000, HAL_ETIMEOUT,
      "no report of an even boot; seen: ['" SCAN_ODD "', '" SCAN_ODD "']",
      "a fixture that never reaches the even boot");
  /* A port that never falls quiet keeps the stale burst going. */
  script_t busy = {
      .data = SCAN_PASS "\n", .repeat = true, .step_ms = 1, .data_at = 1};
  jh_verify_result_t result;
  const hal_status_t status = scan_case(&busy, 2000, &result);
  expect(busy.now <= 2001, "the deadline of a port that is never quiet");
  expect_failure(status, &result, HAL_ETIMEOUT,
                 "no report of an even boot; seen: []",
                 "a port that is never quiet");
}

/* Run the stm32_fdcan_canhat verifier from the middle of a report. */
static hal_status_t canhat_case(const char *data, bool require_bus,
                                jh_verify_result_t *result) {
  script_t script = {.passive = true, .data = data, .data_at = 1000};
  const jh_verify_options_t options = {
      .port = "COM7", .timeout_ms = 30000, .require_bus = require_bus};
  return run_fixture("stm32_fdcan_canhat", &script, &options, result);
}

#define CANHAT_REPORT                                                          \
  "JHCANHAT loopback FAIL joined late\r\nJHCANHAT end\r\nnoise\r\n"            \
  "JHCANHAT begin count=4 pass=3 fail=0 skip=1\r\n"                            \
  "JHCANHAT init PASS\r\nJHCANHAT loopback PASS frames=16\r\n"                 \
  "JHCANHAT fd_brs PASS  bitrate=2000000  \r\n"                                \
  "JHCANHAT shared_bus SKIP CN5-CN7 not wired\r\nJHCANHAT end\r\n"

static void canhat_cases(void) {
  jh_verify_result_t result;
  expect(canhat_case(CANHAT_REPORT, false, &result) == HAL_OK &&
             result.outcome == JH_VERIFY_PASS,
         "a report with a skipped bus passes");
  expect_fields(&result,
                "pass=3 fail=0 skip=1 checks=init PASS\nloopback PASS "
                "frames=16\nfd_brs PASS bitrate=2000000\nshared_bus SKIP "
                "CN5-CN7 not wired",
                "CAN HAT fields");
  jh_verify_result_destroy(&result);
  hal_status_t status = canhat_case(CANHAT_REPORT, true, &result);
  expect_failure(status, &result, HAL_OK,
                 "shared_bus did not pass and --require-bus is set",
                 "--require-bus fails a skipped bus");
  status = canhat_case("JHCANHAT begin count=3 pass=0 fail=1 skip=0\n"
                       "JHCANHAT loopback FAIL no ack\nJHCANHAT end\n",
                       false, &result);
  expect_failure(status, &result, HAL_OK,
                 "report has 1 checks, begin line says 3; loopback: no ack",
                 "a failed check of a short report");
  status = canhat_case("JHCANHAT begin count=1 pass=0 fail=1 skip=0\n"
                       "JHCANHAT init FAIL restarted\nJHCANHAT begin count=1 "
                       "pass=1 fail=0 skip=0\nJHCANHAT init PASS\n"
                       "JHCANHAT end\n",
                       false, &result);
  expect(status == HAL_OK && result.outcome == JH_VERIFY_PASS,
         "a begin line starts the report over");
  jh_verify_result_destroy(&result);
  status = canhat_case("JHCANHAT begin count=1 pass=1 fail=0 skip=0\n"
                       "JHCANHAT init PASS\nJHCANHAT begin count=1 pass=0 "
                       "fail=1 skip=0\nJHCANHAT init FAIL timeout\n",
                       false, &result);
  expect_failure(status, &result, HAL_ETIMEOUT,
                 "no complete report; seen: ['JHCANHAT begin count=1 pass=1 "
                 "fail=0 skip=0', 'JHCANHAT init PASS', 'JHCANHAT begin "
                 "count=1 pass=0 fail=1 skip=0', 'JHCANHAT init FAIL "
                 "timeout']",
                 "a report without its end line");
}

#define ADC_IDENTITY                                                           \
  "target=esp32s3 board=waveshare-esp32-s3-zero start=1 period_ns=24000 "
#define ADC_LEVELS                                                             \
  "blocks_ok=1 fresh=1 lo=12 hi=4095 lo_read=30 hi_read=4000 unscanned=0 "     \
  "unscanned_ok=1 flash=1 flash_writes=4 flash_max_us=900 flash_lost=0 "       \
  "flash_fail=0 restart=1 restart_step=3 oneshot=1 "
#define ADC_PASS                                                               \
  "sequence=5 " ADC_IDENTITY "blocks=40 " ADC_LEVELS "status=PASS"
#define ADC_FEW "sequence=6 " ADC_IDENTITY "blocks=3 " ADC_LEVELS "status=FAIL"

static const jh_verify_options_t adc_options = {.port = "COM7",
                                                .timeout_ms = 5000};

/* Run the esp32s3_adc_scan verifier. */
static hal_status_t adc_case(script_t *script, jh_verify_result_t *result) {
  script->passive = true;
  return run_fixture("esp32s3_adc_scan", script, &adc_options, result);
}

static void adc_cases(void) {
  /* Boot noise without a line feed past the line limit, then the device
   * restarts in the middle of a report and starts over. */
  static const char reports[] = "\nI (812) stdout: JH_ESP32_ADC_SCAN " ADC_FEW
                                "\r\nJH_ESP32_ADC_SCAN sequ"
                                "\r\nJH_ESP32_ADC_SCAN " ADC_PASS "\r\n";
  char data[JH_VERIFY_LINE_LIMIT + 512 + sizeof reports];
  memset(data, 'x', JH_VERIFY_LINE_LIMIT + 512);
  memcpy(data + JH_VERIFY_LINE_LIMIT + 512, reports, sizeof reports);
  script_t script = {.data = data,
                     .fail_at = (size_t)(strstr(data, "sequ\r") - data) + 4};
  jh_verify_result_t result;
  expect(adc_case(&script, &result) == HAL_OK &&
             result.outcome == JH_VERIFY_PASS && script.closes == 1 &&
             script.opens == 1,
         "the first passing report, after the port came back");
  expect_fields(&result, ADC_PASS, "ADC scan fields");
  jh_verify_result_destroy(&result);
  char wanted[2048];
  failure_text(wanted, sizeof wanted,
               "too few blocks in the window: ", ADC_FEW);
  script_t failing = {.data = "JH_ESP32_ADC_SCAN sequence=1 status=FAIL\n"
                              "JH_ESP32_ADC_SCAN " ADC_FEW "\n"};
  hal_status_t status = adc_case(&failing, &result);
  expect_failure(status, &result, HAL_OK, wanted,
                 "the first problem of the last report");
  script_t partial = {.data = "JH_ESP32_ADC_SCAN sequence=1 zeta=x "
                              "status=FAIL\n"};
  status = adc_case(&partial, &result);
  expect_failure(status, &result, HAL_OK,
                 "report fields differ: ['sequence', 'status', 'zeta']",
                 "a report with other fields");
  script_t silent = {.data = "I (5) boot\r\n"};
  status = adc_case(&silent, &result);
  expect_failure(status, &result, HAL_ETIMEOUT, "no JH_ESP32_ADC_SCAN report",
                 "no report");
  static const change_t changes[] = {
      {"target=esp32s3", "target=esp32", "target/board mismatch: "},
      {"fresh=1", "fresh=0", "a scan check failed: "},
      {"period_ns=24000", "period_ns=48000",
       "frame period differs from 12 us x 2 pins: "},
      {"hi=4095", "hi=3400", "pull-down/pull-up levels not distinguishable: "},
      {"lo_read=30", "lo_read=600", "hal_adc_read() did not follow the scan: "},
      {"unscanned=0", "unscanned=7", "a pin outside the scan did not read 0: "},
      {"flash_writes=4", "flash_writes=3",
       "flash writes during the scan failed: "},
      {"status=PASS", "status=FAIL", "firmware did not report PASS: "}};
  changed_cases("esp32s3_adc_scan", "JH_ESP32_ADC_SCAN ", ADC_PASS, changes,
                COUNTOF(changes), &adc_options);
}

/* The report of the former Python test of the Phase 2 verifier. */
#define PHASE2_HEAD                                                            \
  "sequence=7 target=esp32s3 board=waveshare-esp32-s3-zero core0=0 "
#define PHASE2_TAIL                                                            \
  "task1=12 system=1 sync=1 gpio=1 irq=2 irq_isr=1 gpio_ctx=1 "                \
  "ctx_a_hits=2 ctx_a_pin=13 ctx_b_hits=1 ctx_b_pin=14 ctx_plain=1 adc=1 "     \
  "adc_low=120 adc_high=3900 uart=1 i2c=1 i2c_found=0 spi=1 timer=1 "          \
  "timer_count=3 timer_isr=1 serial_rx=1 stack_guard=1 heap=185000 "           \
  "temp_centi=3175 status=PASS"
#define PHASE2_PASS PHASE2_HEAD "core1=1 " PHASE2_TAIL

/* The assembly with ctxA on pin 13 and ctxB on pin 14 of a dual-core
 * target. */
static const jh_verify_options_t phase2_options = {
    .port = "COM7",
    .timeout_ms = 5000,
    .pins = {13, 14},
    .assembly_target = {"esp32s3", 7},
    .assembly_board = {"waveshare-esp32-s3-zero", 23},
    .facts = {2}};

/* Run the esp32s3_phase2 verifier. */
static hal_status_t phase2_case(script_t *script,
                                const jh_verify_options_t *options,
                                jh_verify_result_t *result) {
  script->passive = true;
  return run_fixture("esp32s3_phase2", script, options, result);
}

static void phase2_cases(void) {
  /* PING every 500 ms until the device boots at 1.2 s. */
  script_t script = {.data =
                         "JH_ESP32_PHASE2 sequence=6 status=FAIL\n"
                         "I (123) stdout: JH_ESP32_PHASE2 " PHASE2_PASS "\r\n",
                     .data_at = 1200};
  jh_verify_result_t result;
  expect(phase2_case(&script, &phase2_options, &result) == HAL_OK &&
             result.outcome == JH_VERIFY_PASS,
         "the Phase 2 report passes");
  expect(script.writes == 3, "PING every 500 ms");
  expect_text(script.sent, "PING\r", "the PING of the RX check");
  expect_fields(&result, PHASE2_PASS, "Phase 2 fields");
  jh_verify_result_destroy(&result);
  char wanted[2048];
  failure_text(wanted, sizeof wanted,
               "context handler saw the wrong pin: ", PHASE2_PASS);
  jh_verify_options_t options = phase2_options;
  options.pins[0] = 14;
  options.pins[1] = 13;
  script_t swapped = {.data = "JH_ESP32_PHASE2 " PHASE2_PASS "\n"};
  hal_status_t status = phase2_case(&swapped, &options, &result);
  expect_failure(status, &result, HAL_OK, wanted, "swapped context pins");
  /* Both tasks run on core 0 of a single-core target. */
  options = phase2_options;
  options.facts[0] = 1;
  script_t single = {.data = "JH_ESP32_PHASE2 " PHASE2_HEAD
                             "core1=0 " PHASE2_TAIL "\n"};
  expect(phase2_case(&single, &options, &result) == HAL_OK &&
             result.outcome == JH_VERIFY_PASS,
         "a single-core target");
  jh_verify_result_destroy(&result);
  script_t partial = {.data = "JH_ESP32_PHASE2 sequence=1 status=PASS\n"};
  status = phase2_case(&partial, &phase2_options, &result);
  expect_failure(
      status, &result, HAL_OK,
      "Phase 2 report fields differ: expected=['adc', 'adc_high', 'adc_low', "
      "'board', 'core0', 'core1', 'ctx_a_hits', 'ctx_a_pin', 'ctx_b_hits', "
      "'ctx_b_pin', 'ctx_plain', 'gpio', 'gpio_ctx', 'heap', 'i2c', "
      "'i2c_found', 'irq', 'irq_isr', 'sequence', 'serial_rx', 'spi', "
      "'stack_guard', 'status', 'sync', 'system', 'target', 'task1', "
      "'temp_centi', 'timer', 'timer_count', 'timer_isr', 'uart'], "
      "actual=['sequence', 'status']",
      "a PASS report without every field");
  script_t failing = {.data = "JH_ESP32_PHASE2 sequence=6 status=FAIL\n"};
  status = phase2_case(&failing, &phase2_options, &result);
  expect_failure(status, &result, HAL_OK,
                 "no report with status=PASS; last report: {'sequence': 6, "
                 "'status': 'FAIL'}",
                 "no PASS report");
  static const change_t changes[] = {
      {"board=waveshare-esp32-s3-zero", "board=other",
       "target/board mismatch: "},
      {"core1=1", "core1=0", "FreeRTOS task affinity mismatch: "},
      {"spi=1", "spi=0", "one or more HAL subsystem checks failed: "},
      {"task1=12", "task1=0", "both application tasks must execute: "},
      {"irq=2", "irq=1", "IRQ/timer callbacks did not repeat: "},
      {"ctx_b_pin=14", "ctx_b_pin=15", "context handler saw the wrong pin: "},
      {"ctx_plain=1", "ctx_plain=0",
       "context/plain GPIO handlers did not run: "},
      {"adc_high=3900", "adc_high=4096", "ADC values outside 12-bit range: "},
      {"adc_high=3900", "adc_high=376",
       "ADC pull-up/pull-down levels not distinguishable: "},
      {"heap=185000", "heap=0", "invalid I2C count or heap value: "},
      {"temp_centi=3175", "temp_centi=12500",
       "chip temperature outside plausible range: "}};
  changed_cases("esp32s3_phase2", "JH_ESP32_PHASE2 ", PHASE2_PASS, changes,
                COUNTOF(changes), &phase2_options);
}

#define PHASE1_IDENTITY                                                        \
  "target=esp32s3 board=waveshare-esp32-s3-zero model_match=1 cores=2 "        \
  "expected_cores=2 flash=4194304 expected_flash=4194304 "                     \
  "psram_initialized=1 "
#define PHASE1_TAIL "psram=2097152 expected_psram=2097152 status=PASS"
#define PHASE1_EXPECTED                                                        \
  "heartbeat=1 expected.target=esp32s3 "                                       \
  "expected.board=waveshare-esp32-s3-zero expected.cores=2 "                   \
  "expected.flash=4194304 expected.psram=2097152 "

static const jh_verify_options_t phase1_options = {
    .timeout_ms = 3000,
    .assembly_target = {"esp32s3", 7},
    .assembly_board = {"waveshare-esp32-s3-zero", 23},
    .facts = {2, 4194304, 2097152}};

/* --report of the esp32s3_phase1 verifier over capture. */
static hal_status_t phase1_replay(const char *capture,
                                  jh_verify_result_t *result) {
  if (!expect(jh_verify_result_init(result) == HAL_OK, "Phase 1 result"))
    return HAL_ENOMEM;
  return jh_verify_find("esp32s3_phase1")
      ->replay(jh_span(capture), &phase1_options, result);
}

/* The cases of the former Phase 1 replay test. */
static void phase1_replay_cases(void) {
  jh_verify_result_t result;
  expect(phase1_replay(
             "I (100) boot\r\nI (123) stdout: JH_ESP32_PHASE1 "
             "phase=task0 sequence=7 " PHASE1_IDENTITY PHASE1_TAIL
             "\r\nJH_ESP32_PHASE1 phase=task0 sequence=8 " PHASE1_IDENTITY
             "psram=0 expected_psram=2097152 "
             "status=FAIL\r\n",
             &result) == HAL_OK &&
             result.outcome == JH_VERIFY_PASS,
         "a monitor capture passes");
  expect_fields(&result,
                PHASE1_EXPECTED
                "report.phase=task0 report.sequence=7 "
                "report.target=esp32s3 report.board=waveshare-esp32-s3-zero "
                "report.model_match=1 report.cores=2 report.expected_cores=2 "
                "report.flash=4194304 report.expected_flash=4194304 "
                "report.psram_initialized=1 report.psram=2097152 "
                "report.expected_psram=2097152 report.status=PASS",
                "the values of a replayed report");
  jh_verify_result_destroy(&result);
  hal_status_t status =
      phase1_replay("JH_ESP32_PHASE1 phase=task0 sequence=1 " PHASE1_IDENTITY
                    "psram=1048576 expected_psram=2097152 status=FAIL\n",
                    &result);
  expect_failure(
      status, &result, HAL_OK,
      "hardware contract mismatch: expected={'phase': 'task0', 'sequence': "
      "1, 'target': 'esp32s3', 'board': 'waveshare-esp32-s3-zero', "
      "'model_match': 1, 'cores': 2, 'expected_cores': 2, 'flash': 4194304, "
      "'expected_flash': 4194304, 'psram_initialized': 1, 'psram': 2097152, "
      "'expected_psram': 2097152, 'status': 'PASS'}, actual={'phase': "
      "'task0', 'sequence': 1, 'target': 'esp32s3', 'board': "
      "'waveshare-esp32-s3-zero', 'model_match': 1, 'cores': 2, "
      "'expected_cores': 2, 'flash': 4194304, 'expected_flash': 4194304, "
      "'psram_initialized': 1, 'psram': 1048576, 'expected_psram': 2097152, "
      "'status': 'FAIL'}",
      "a PSRAM mismatch");
  status = phase1_replay(
      "JH_ESP32_PHASE1 phase=start sequence=0 " PHASE1_IDENTITY PHASE1_TAIL
      "\n",
      &result);
  expect(jb_vector_size(&result.fields) != 0 &&
             ((const jh_verify_field_t *)jb_vector_const_at(&result.fields, 0))
                     ->number == 0,
         "the start report is no heartbeat");
  expect_failure(status, &result, HAL_OK,
                 "invalid task0 heartbeat sequence: {'phase': 'start', "
                 "'sequence': 0, 'target': 'esp32s3', 'board': "
                 "'waveshare-esp32-s3-zero', 'model_match': 1, 'cores': 2, "
                 "'expected_cores': 2, 'flash': 4194304, 'expected_flash': "
                 "4194304, 'psram_initialized': 1, 'psram': 2097152, "
                 "'expected_psram': 2097152, 'status': 'PASS'}",
                 "the start report");
  status = phase1_replay("I (123) firmware started\r\n", &result);
  expect(status == HAL_ENOENT, "a capture without a report");
  jh_verify_result_destroy(&result);
}

/* The live run waits for the first heartbeat of task0, across a restart of
 * the device. */
static void phase1_live_cases(void) {
  static const char data[] =
      "JH_ESP32_PHASE1 phase=task0 sequence=0 " PHASE1_IDENTITY PHASE1_TAIL
      "\r\n"
      "JH_ESP32_PHASE1 phase=task0 seq\r\n"
      "JH_ESP32_PHASE1 phase=task0 sequence=2 " PHASE1_IDENTITY PHASE1_TAIL
      "\r\n";
  script_t script = {.passive = true,
                     .data = data,
                     .fail_at = (size_t)(strstr(data, "seq\r") - data) + 3,
                     .refused = 2};
  jh_verify_session_t session;
  attach(&session, &script);
  jh_verify_result_t result;
  if (!expect(jh_verify_result_init(&result) == HAL_OK, "Phase 1 live"))
    return;
  hal_status_t status =
      jh_verify_esp32s3_phase1.run(&session, &phase1_options, &result);
  expect(status == HAL_OK && result.outcome == JH_VERIFY_PASS &&
             script.closes == 1 && script.opens == 3 && script.slept == 300,
         "the heartbeat after the device came back");
  expect(jb_vector_size(&result.fields) == 13 &&
             ((const jh_verify_field_t *)jb_vector_const_at(&result.fields, 1))
                     ->number == 2,
         "the values of the heartbeat");
  jh_verify_result_destroy(&result);
  /* A device that does not come back ends the run at its deadline. */
  script_t away = {
      .passive = true, .data = data, .fail_at = 5, .refused = 1000};
  attach(&session, &away);
  if (!expect(jh_verify_result_init(&result) == HAL_OK, "Phase 1 away"))
    return;
  status = jh_verify_esp32s3_phase1.run(&session, &phase1_options, &result);
  expect(away.now == phase1_options.timeout_ms, "the deadline of a reopen");
  expect_failure(status, &result, HAL_ETIMEOUT,
                 "no JH_ESP32_PHASE1 heartbeat of task0",
                 "a device that does not come back");
}

/* A device that echoes what it reads, as the USB CDC fixtures do, and stops
 * reading while capacity echoed bytes wait for the host. Every transfer
 * costs a millisecond of fake time, a stalled one its whole timeout. A
 * silent device takes capacity bytes a write and echoes none; one with a
 * stream also sends that many zero bytes on its own once the host wrote,
 * a full buffer a read. */
typedef struct {
  unsigned char held[16];
  size_t count, capacity, taken, corrupt_at, calls, stream;
  uint32_t now;
  bool silent;
} echo_device_t;

static hal_status_t echo_read(void *context, void *data, size_t size,
                              uint32_t timeout_ms, size_t *count) {
  echo_device_t *device = context;
  *count = 0;
  if (++device->calls > 100000)
    return HAL_EIO; /* The exchange kept going past its deadline. */
  if (device->count == 0 && device->stream != 0 && device->taken != 0) {
    device->count = device->stream < sizeof device->held ? device->stream
                                                         : sizeof device->held;
    memset(device->held, 0, device->count);
    device->stream -= device->count;
  }
  if (device->count == 0) {
    device->now += timeout_ms != 0 ? timeout_ms : 1;
    return timeout_ms != 0 ? HAL_ETIMEOUT : HAL_EAGAIN;
  }
  *count = size < device->count ? size : device->count;
  memcpy(data, device->held, *count);
  memmove(device->held, device->held + *count, device->count - *count);
  device->count -= *count;
  device->now += 1;
  return HAL_OK;
}

static hal_status_t echo_write(void *context, const void *data, size_t size,
                               uint32_t timeout_ms, size_t *count) {
  echo_device_t *device = context;
  const size_t room =
      device->silent ? device->capacity : device->capacity - device->count;
  *count = 0;
  if (room == 0) {
    device->now += timeout_ms;
    return HAL_ETIMEOUT;
  }
  *count = size < room ? size : room;
  for (size_t i = 0; i < *count; ++i, ++device->taken)
    if (!device->silent)
      device->held[device->count++] =
          (unsigned char)(((const unsigned char *)data)[i] ^
                          (device->taken == device->corrupt_at));
  device->now += 1;
  return HAL_OK;
}

static uint32_t echo_clock(void *context) {
  return ((echo_device_t *)context)->now;
}

static void echo_sleep(void *context, uint32_t ms) {
  ((echo_device_t *)context)->now += ms;
}

static hal_status_t echo_case(echo_device_t *device, jh_verify_echo_t *echo,
                              jb_vector_t *payload,
                              jh_verify_result_t *result) {
  const jh_verify_io_t io = {.read = echo_read,
                             .write = echo_write,
                             .set_lines = script_lines,
                             .clock_ms = echo_clock,
                             .sleep_ms = echo_sleep,
                             .context = device};
  jh_verify_session_t session;
  jh_verify_attach(&session, &io);
  hal_status_t status = jh_verify_payload(payload, echo, 1);
  if (status == HAL_OK)
    status = jh_verify_result_init(result);
  return status == HAL_OK ? jh_verify_exchange(&session, echo, result) : status;
}

/* The host keeps writing and reading in turn, so a device whose echo waits
 * for the host while the host still writes cannot stall the exchange. */
static void echo_cases(void) {
  echo_device_t device = {.capacity = 16, .corrupt_at = SIZE_MAX};
  jh_verify_echo_t echo = {.size = 1000, .pause_ms = 50, .timeout_ms = 2000};
  jb_vector_t payload = {0};
  jh_verify_result_t result;
  hal_status_t status = echo_case(&device, &echo, &payload, &result);
  expect(status == HAL_OK && result.outcome == JH_VERIFY_PASS &&
             echo.received == 1000 && echo.mismatch == 1000 &&
             echo.elapsed_ms >= 50 && echo.elapsed_ms < 2000,
         "an echo behind a full device buffer");
  jh_verify_result_destroy(&result);
  jb_vector_destroy(&payload);
  device = (echo_device_t){.capacity = 16, .corrupt_at = 500};
  status = echo_case(&device, &echo, &payload, &result);
  expect_failure(status, &result, HAL_OK, "echo mismatch at byte 500",
                 "a changed echo byte");
  jb_vector_destroy(&payload);
  device =
      (echo_device_t){.capacity = 16, .corrupt_at = SIZE_MAX, .silent = true};
  status = echo_case(&device, &echo, &payload, &result);
  expect(device.now >= 2050 && device.now < 2200, "the deadline of an echo");
  expect_failure(status, &result, HAL_ETIMEOUT,
                 "received 0 of 1000 expected bytes", "a device that stopped");
  jb_vector_destroy(&payload);
  /* Writing stops at write_ms; the reads wait for the rest until the
   * deadline. */
  device =
      (echo_device_t){.capacity = 16, .corrupt_at = SIZE_MAX, .silent = true};
  echo.write_ms = 20;
  status = echo_case(&device, &echo, &payload, &result);
  expect(device.taken == 20 * 16 && device.now >= 2050 && device.now < 2200,
         "the writes of an echo end at write_ms");
  expect_failure(status, &result, HAL_ETIMEOUT,
                 "received 0 of 1000 expected bytes", "a payload written late");
  jb_vector_destroy(&payload);
  /* A device that sends its own bytes faster than it takes the host's
   * still gets the whole payload. */
  static const unsigned char zeros[1000] = {0};
  device = (echo_device_t){.capacity = 4,
                           .corrupt_at = SIZE_MAX,
                           .silent = true,
                           .stream = sizeof zeros};
  echo = (jh_verify_echo_t){
      .expected = zeros, .size = sizeof zeros, .timeout_ms = 2000};
  status = echo_case(&device, &echo, &payload, &result);
  expect(status == HAL_OK && result.outcome == JH_VERIFY_PASS &&
             echo.received == sizeof zeros && device.taken == sizeof zeros,
         "the payload beside a faster device stream");
  jh_verify_result_destroy(&result);
  jb_vector_destroy(&payload);
}

int main(void) {
  read_line_cases();
  echo_cases();
  discard_case();
  match_memory_case();
  kv_pass_case();
  kv_failure_cases();
  flash_pass_case();
  flash_failure_cases();
  storage_pass_case();
  storage_failure_cases();
  usb_pass_case();
  usb_record_cases();
  usb_result_cases();
  gpio_pass_case();
  gpio_failure_cases();
  keyed_parse_cases();
  scan_pass_case();
  scan_failure_cases();
  canhat_cases();
  adc_cases();
  phase2_cases();
  phase1_replay_cases();
  phase1_live_cases();
  return expect_exit_status();
}
