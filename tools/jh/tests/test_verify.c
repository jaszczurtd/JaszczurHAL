/* The serial session of jh fixture verify and the verifiers of its fixtures,
 * over a scripted port with a fake clock: line reads bounded by their
 * deadline and length (the cases of the former Python serial adapter tests)
 * and the verdicts on synthetic probe reports. */
#include "gamepad_snapshot.h"
#include "jh_failure.h"
#include "jh_test_support.h"
#include "jh_verify_ota.h"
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
 * the writes. After its data a passive port sends late from late_at on, a byte
 * every step_ms whether it is read or not; a read that does not wait returns
 * the bytes sent so far. The first stalled writes time out, as to a device that
 * takes nothing for a while. Two ports share the clock of the one clock points
 * at. */
typedef struct script {
  const char *stale;
  const char *data;
  const char *const *replies;
  size_t offset, replied, junk, drop_after, refused, opens, closes, flood_after;
  hal_status_t refusal; /* Of the refused opens; HAL_ENOENT when HAL_NONE. */
  bool repeat, written, flood, passive;
  uint32_t step_ms, now, slept, data_at, late_at;
  size_t reads, writes, fail_at, stalled;
  char sent[8];
  const char *late;
  struct script *clock;
} script_t;

static uint32_t *script_now(script_t *script) {
  return script->clock != NULL ? &script->clock->now : &script->now;
}

static hal_status_t passive_read(script_t *script, char *data,
                                 uint32_t timeout_ms, size_t *count) {
  uint32_t *now = script_now(script);
  if (script->late != NULL && script->data[script->offset] == '\0') {
    script->data = script->late;
    script->data_at = script->late_at;
    script->offset = 0;
    script->late = NULL;
  }
  if (*now < script->data_at) {
    const uint32_t left = script->data_at - *now;
    *now += timeout_ms < left ? timeout_ms : left;
    return HAL_ETIMEOUT;
  }
  if (script->fail_at != 0 && script->offset == script->fail_at) {
    script->fail_at = 0;
    return HAL_EIO;
  }
  if (script->data[script->offset] == '\0') {
    if (!script->repeat) {
      *now += timeout_ms;
      return HAL_ETIMEOUT;
    }
    script->offset = 0;
  }
  if (script->late_at != 0 && script->late == NULL)
    script->data_at += script->step_ms;
  else
    *now += script->step_ms;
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
  if (timeout_ms == 0 &&
      (script->late_at == 0 || *script_now(script) < script->late_at))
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
  if (script->stalled != 0) {
    --script->stalled;
    *script_now(script) += timeout_ms;
    *count = 0;
    return HAL_ETIMEOUT;
  }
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

static uint32_t script_clock(void *context) { return *script_now(context); }

static void script_sleep(void *context, uint32_t ms) {
  script_t *script = context;
  *script_now(script) += ms;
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
  char text[4096] = "";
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
  static const jh_verify_keys_t keys = {
      .prefix = "JHK ", .names = names, .count = 2, .integers = 1u};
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
  /* A PING the device does not take is sent again. */
  jh_verify_options_t patient = phase2_options;
  patient.timeout_ms = 20000;
  script_t stalled = {.data = "JH_ESP32_PHASE2 " PHASE2_PASS "\n",
                      .data_at = 11000,
                      .stalled = 2};
  expect(phase2_case(&stalled, &patient, &result) == HAL_OK &&
             result.outcome == JH_VERIFY_PASS,
         "a device that takes no PING for a while");
  expect_text(stalled.sent, "PING\r", "the PING after the stalled ones");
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

static hal_status_t pair_case(const char *name, const char *initiator,
                              const char *responder,
                              jh_verify_result_t *result) {
  const jh_verify_fixture_t *fixture = jh_verify_find(name);
  const jh_verify_pair_t pair = {
      .captures = {jh_span(initiator), jh_span(responder)}};
  const jh_verify_options_t options = {.minimum = fixture->minimum};
  return expect(jh_verify_result_init(result) == HAL_OK, name)
             ? fixture->run_pair(&pair, &options, result)
             : HAL_ENOMEM;
}

static hal_status_t pair_live_case(const char *name, script_t *initiator,
                                   script_t *responder, uint32_t duration_ms,
                                   jh_verify_result_t *result) {
  const jh_verify_fixture_t *fixture = jh_verify_find(name);
  jh_verify_session_t sessions[JH_VERIFY_ROLES];
  responder->clock = initiator;
  attach(&sessions[JH_VERIFY_INITIATOR], initiator);
  attach(&sessions[JH_VERIFY_RESPONDER], responder);
  const jh_verify_pair_t pair = {.sessions = sessions};
  const jh_verify_options_t options = {.minimum = fixture->minimum,
                                       .duration_ms = duration_ms};
  return expect(jh_verify_result_init(result) == HAL_OK, name)
             ? fixture->run_pair(&pair, &options, result)
             : HAL_ENOMEM;
}

static const jh_verify_field_t *find_field(const jh_verify_result_t *result,
                                           const char *name) {
  for (size_t i = 0; i < jb_vector_size(&result->fields); ++i) {
    const jh_verify_field_t *field = jb_vector_const_at(&result->fields, i);
    if (strcmp(field->name, name) == 0)
      return field;
  }
  return NULL;
}

#define LORA_PING(id) "I (9) TX ping sequence=" id "\r\n"
#define LORA_PONG_RX(id, rssi)                                                 \
  "RX 'JHLORA1 PONG " id " tone' RSSI=" rssi " dBm SNR=9 dB\r\n"
#define LORA_PING_RX(id, snr)                                                  \
  "RX 'JHLORA1 PING " id " tone' RSSI=-70 dBm SNR=" snr " dB\r\n"
#define LORA_REPLY(id) "TX reply sequence=" id "\r\n"
#define LORA_LOOP "Async DIO1 event loop enabled\r\n"
#define LORA_PROBES                                                            \
  "Sleep/wake sequence=2 sleep=HAL_OK wake=HAL_OK\r\n"                         \
  "Reinitialize sequence=2 status=HAL_OK\r\n"                                  \
  "Async diagnostics sequence=2 irq=4 callbacks=3 cancelled=1\r\n"

static void lora_pair_cases(void) {
  static const char initiator[] =
      LORA_LOOP LORA_PING("1") LORA_PONG_RX("1", "-90") LORA_PING("2")
          LORA_PONG_RX("2", "-41") LORA_PING("3") LORA_PONG_RX("3", "-60")
              LORA_PING("4") LORA_PING("5") LORA_PONG_RX("5", "-60")
                  LORA_PING("10") LORA_PONG_RX("10", "-60");
  static const char responder[] =
      LORA_PING_RX("1", "-7") LORA_REPLY("1") LORA_PING_RX("2", "9")
          LORA_REPLY("2") LORA_PROBES LORA_PING_RX("3", "9") LORA_REPLY("3")
              LORA_PING_RX("4", "9") LORA_REPLY("4") LORA_PING_RX("5", "9")
                  LORA_REPLY("5") LORA_PING_RX("10", "9") LORA_REPLY("10");
  static const char fields[] =
      "completeExchanges=5 completeSequences=1\n2\n3\n5\n10 sleepWake=1 "
      "reinitialize=1 asyncDiagnostics=1 asyncReady.initiator=1 "
      "asyncReady.responder=1 rssiDbm.min=-90 rssiDbm.max=-41 snrDb.min=-7 "
      "snrDb.max=9";
  jh_verify_result_t result;
  hal_status_t status =
      pair_case("lora_sx1262_pair", initiator, responder, &result);
  expect(status == HAL_OK && result.outcome == JH_VERIFY_PASS,
         "five complete exchanges beside an unanswered ping");
  expect_fields(&result, fields, "raw LoRa values");
  jh_verify_result_destroy(&result);
  /* The ports are read in turns shorter than a line, and what they held
   * before the run does not count. */
  script_t ports[] = {{.passive = true,
                       .stale = LORA_PONG_RX("1", "-1"),
                       .data = initiator,
                       .step_ms = 15},
                      {.passive = true, .data = responder, .step_ms = 15}};
  status =
      pair_live_case("lora_sx1262_pair", &ports[0], &ports[1], 20000, &result);
  expect(status == HAL_OK && result.outcome == JH_VERIFY_PASS,
         "lines that arrive over several turns");
  expect_fields(&result, fields, "raw LoRa values of two ports");
  jh_verify_result_destroy(&result);
  /* The last line of a probe decides, and only the responder sends it. */
  status = pair_case("lora_sx1262_pair", LORA_PING("1") LORA_PROBES,
                     "Sleep/wake sequence=2 sleep=HAL_OK wake=HAL_OK\n"
                     "Sleep/wake sequence=12 sleep=HAL_OK wake=HAL_EIO\n"
                     "Async diagnostics sequence=12 irq=4 callbacks=0 "
                     "cancelled=1\n",
                     &result);
  expect_failure(status, &result, HAL_OK,
                 "only 0 complete exchanges; expected 5; no RSSI/SNR packet "
                 "metadata observed; HAL_OK sleep/wake probe was not observed; "
                 "HAL_OK radio reinitialization was not observed; asynchronous "
                 "DIO1 event loop was not enabled on both radios; "
                 "IRQ/callback/cancel diagnostics were not observed",
                 "failed probes of the raw LoRa fixture");
  /* Sequences past uint32_t are not one exchange. */
  status = pair_case("lora_sx1262_pair",
                     LORA_PING("4294967295") LORA_PONG_RX("4294967295", "-41")
                         LORA_PING("9223372036854775808")
                             LORA_PING("9223372036854775808"),
                     LORA_PING_RX("4294967295", "9") LORA_REPLY("4294967295")
                         LORA_PROBES LORA_REPLY("9223372036854775809"),
                     &result);
  expect_failure(
      status, &result, HAL_OK,
      "initiator TX ping out of range: sequence 9223372036854775808; "
      "responder TX reply out of range: sequence "
      "9223372036854775809; only 1 complete exchanges; expected 5",
      "sequences past uint32_t");
  /* One damaged line beside a run that passes. */
  static const struct {
    jh_verify_role_t role;
    const char *line, *problem;
  } damaged[] = {
      {JH_VERIFY_INITIATOR, LORA_PING("4294967296"),
       "initiator TX ping out of range: sequence 4294967296"},
      {JH_VERIFY_INITIATOR, LORA_PONG_RX("-1", "-60"),
       "initiator RX PONG out of range: sequence -1"},
      {JH_VERIFY_RESPONDER, LORA_PING_RX("6", "2147483648"),
       "responder RX PING out of range: SNR 2147483648"},
      {JH_VERIFY_INITIATOR, LORA_PONG_RX("6", "-2147483649"),
       "initiator RX PONG out of range: RSSI -2147483649"},
      {JH_VERIFY_RESPONDER,
       "Sleep/wake sequence=4294967296 sleep=HAL_OK wake=HAL_OK\n",
       "responder sleep/wake out of range: sequence 4294967296"},
      {JH_VERIFY_RESPONDER, "Reinitialize sequence=4294967296 status=HAL_OK\n",
       "responder reinitialize out of range: sequence 4294967296"},
      {JH_VERIFY_RESPONDER,
       "Async diagnostics sequence=4 irq=4 callbacks=-3 cancelled=1\n",
       "responder async diagnostics out of range: callbacks -3"},
  };
  for (size_t i = 0; i < COUNTOF(damaged); ++i) {
    char logs[JH_VERIFY_ROLES][2048];
    const char *const valid[] = {initiator, responder};
    for (int role = 0; role < JH_VERIFY_ROLES; ++role)
      (void)snprintf(logs[role], sizeof logs[role], "%s%s", valid[role],
                     damaged[i].role == (jh_verify_role_t)role ? damaged[i].line
                                                               : "");
    status = pair_case("lora_sx1262_pair", logs[0], logs[1], &result);
    expect_fields(&result, fields, damaged[i].problem);
    expect_failure(status, &result, HAL_OK, damaged[i].problem,
                   "a damaged line of the raw LoRa fixture");
  }
  /* A damaged probe is no probe. */
  status =
      pair_case("lora_sx1262_pair", initiator,
                "Reinitialize sequence=4294967296 status=HAL_OK\n", &result);
  const jh_verify_field_t *reinitialize = find_field(&result, "reinitialize");
  expect(status == HAL_OK && reinitialize != NULL && reinitialize->number == 0,
         "a damaged probe");
  jh_verify_result_destroy(&result);
  status = pair_case("lora_sx1262_pair", "boot\n", "", &result);
  expect_failure(status, &result, HAL_ENOENT,
                 "no packet or probe line from either device",
                 "captures of another firmware");
}

#define LORA_READY(role, local, peer, session)                                 \
  "JHCMD1 READY role=" role " local=" local " peer=" peer                      \
  " payload=500 sources=LORA_LINK|BLE_STREAM session=" session "\r\n"
#define LORA_REQUEST(id)                                                       \
  "I (7) JHCMD1 REQUEST id=" id " len=500 crc=00c0FFEE fragments=3\r\n"
#define LORA_HANDLE(id, call)                                                  \
  "JHCMD1 HANDLE id=" id " len=500 crc=00C0FFEE fragments=3 status=HAL_OK "    \
  "call=" call " source=LORA_LINK peer=0x1001 session=0xA1 "                   \
  "security=0x00000000 rssi=-60 snr=9\r\n"
#define LORA_RESPONSE(id)                                                      \
  "JHCMD1 RESPONSE id=" id " len=500 crc=00C0FFEE fragments=3 status=HAL_OK "  \
  "match=1 source=0x1002 session=0xB2 security=0x00000000 rssi=-164 "          \
  "snr=-32\r\n"
#define LORA_FAULT "JHCMD1 ERROR stage=send status=HAL_EIO\n"
#define LORA_INITIATOR LORA_READY("initiator", "0x1001", "0x1002", "0xA1")
#define LORA_RESPONDER LORA_READY("responder", "0x1002", "0x1001", "0xB2")
#define LORA_REQUESTS                                                          \
  LORA_REQUEST("1")                                                            \
  LORA_RESPONSE("1")                                                           \
  LORA_REQUEST("2") LORA_RESPONSE("2") LORA_REQUEST("3") LORA_RESPONSE("3")

/* The ids of each kind of record are those of the matched transactions. */
static void expect_lists(const jh_verify_result_t *result, const char *matched,
                         const char *valid, const char *calls,
                         const char *description) {
  const struct {
    const char *name, *wanted;
  } lists[] = {{"requestIds", matched},  {"handlerIds", matched},
               {"responseIds", matched}, {"matchedIds", matched},
               {"validIds", valid},      {"handlerCallSequence", calls}};
  for (size_t i = 0; i < COUNTOF(lists); ++i) {
    const jh_verify_field_t *field = find_field(result, lists[i].name);
    if (expect(field != NULL, lists[i].name))
      expect_text(jb_string_data(&field->text), lists[i].wanted, description);
  }
}

/* Three valid transactions and a fault from one device just before the run
 * ends, or a fault whose line ends after it. */
static void lora_late_fault_case(jh_verify_role_t role, const char *fault,
                                 uint32_t late_at, uint32_t duration_ms,
                                 uint32_t step_ms) {
  script_t ports[] = {{.passive = true, .data = LORA_INITIATOR LORA_REQUESTS},
                      {.passive = true,
                       .data = LORA_RESPONDER LORA_HANDLE("1", "4")
                           LORA_HANDLE("2", "5") LORA_HANDLE("3", "6")}};
  ports[role].late = fault;
  ports[role].late_at = late_at;
  ports[role].step_ms = step_ms;
  jh_verify_result_t result;
  const hal_status_t status = pair_live_case("lora_sx1262_commands", &ports[0],
                                             &ports[1], duration_ms, &result);
  expect_failure(status, &result, HAL_OK,
                 role == JH_VERIFY_INITIATOR
                     ? "firmware reported initiator: JHCMD1 ERROR stage=send "
                       "status=HAL_EIO"
                     : "firmware reported responder: JHCMD1 ERROR stage=send "
                       "status=HAL_EIO",
                 "a fault at the end of the run");
}

/* One port is in the middle of a line when the run ends. A fault that comes
 * after the end does not count, on the other port or after that line. When the
 * line gets its end, the run does not wait for the whole 100 ms. */
static void lora_after_end_case(jh_verify_role_t open, const char *line,
                                bool same_port) {
  script_t ports[] = {{.passive = true, .data = LORA_INITIATOR LORA_REQUESTS},
                      {.passive = true,
                       .data = LORA_RESPONDER LORA_HANDLE("1", "4")
                           LORA_HANDLE("2", "5") LORA_HANDLE("3", "6")}};
  ports[open].late = line;
  ports[open].late_at = 4997;
  ports[open].step_ms = 1;
  if (!same_port) {
    script_t *other = &ports[(open + 1) % JH_VERIFY_ROLES];
    other->late = LORA_FAULT;
    other->late_at = 5010;
  }
  jh_verify_result_t result;
  const hal_status_t status = pair_live_case("lora_sx1262_commands", &ports[0],
                                             &ports[1], 5000, &result);
  expect(status == HAL_OK && result.outcome == JH_VERIFY_PASS,
         "a fault after the end of the run");
  expect_text(message(&result), "", "a fault after the end of the run");
  expect(ports[0].now < (same_port ? 5030u : 5120u), "the end of the run");
  jh_verify_result_destroy(&result);
}

/* Both ports are in the middle of a line when the run ends. The line of the
 * responder, which completes the third transaction, counts when it ends
 * within 100 ms, however the line of the initiator goes on. */
static void lora_two_open_lines_case(const char *line, uint32_t late_at,
                                     bool in_time) {
  script_t ports[] = {
      {.passive = true,
       .data = LORA_INITIATOR LORA_REQUESTS,
       .late = line,
       .late_at = 4994,
       .step_ms = 2},
      {.passive = true,
       .data = LORA_RESPONDER LORA_HANDLE("1", "4") LORA_HANDLE("2", "5"),
       .late = LORA_HANDLE("3", "6"),
       .late_at = late_at,
       .step_ms = 1}};
  jh_verify_result_t result;
  const hal_status_t status = pair_live_case("lora_sx1262_commands", &ports[0],
                                             &ports[1], 5000, &result);
  expect(status == HAL_OK &&
             result.outcome == (in_time ? JH_VERIFY_PASS : JH_VERIFY_FAIL),
         "two lines cut off by the end of the run");
  expect_text(
      message(&result),
      in_time ? "" : "only 2 valid matched transactions; expected at least 3",
      "two lines cut off by the end of the run");
  jh_verify_result_destroy(&result);
}

static void lora_after_end_cases(void) {
  static const char *const lines[] = {"a line cut\n", "a line cut\r\n",
                                      "a line cut\r", "a line cut"};
  const uint32_t length = sizeof LORA_HANDLE("3", "6") - 1u;
  for (size_t i = 0; i < COUNTOF(lines); ++i) {
    lora_two_open_lines_case(lines[i], 5100 - length, true);
    lora_two_open_lines_case(lines[i], 5105 - length, false);
  }
  lora_after_end_case(JH_VERIFY_INITIATOR, "a line cut off", false);
  lora_after_end_case(JH_VERIFY_RESPONDER, "a line cut off", false);
  lora_after_end_case(JH_VERIFY_INITIATOR, "a line\n" LORA_FAULT, true);
  lora_after_end_case(JH_VERIFY_RESPONDER, "a line\r" LORA_FAULT, true);
}

/* Three transactions whose lines end with CR, and a READY record of another
 * session after the first one. */
static void lora_carriage_return_cases(void) {
  static char logs[JH_VERIFY_ROLES][2048];
  static const char *const texts[2][JH_VERIFY_ROLES] = {
      {LORA_INITIATOR LORA_REQUESTS,
       LORA_RESPONDER LORA_HANDLE("1", "4") LORA_HANDLE("2", "5")
           LORA_HANDLE("3", "6")},
      {LORA_INITIATOR LORA_READY("initiator", "0x1001", "0x1002", "0xA2")
           LORA_REQUESTS,
       LORA_RESPONDER LORA_HANDLE("1", "4") LORA_HANDLE("2", "5")
           LORA_HANDLE("3", "6")}};
  for (size_t i = 0; i < 4; ++i) {
    const bool changed = i >= 2, live = i % 2 != 0;
    for (int role = 0; role < JH_VERIFY_ROLES; ++role) {
      size_t length = 0;
      for (const char *at = texts[changed][role]; *at != '\0'; ++at)
        if (*at != '\n')
          logs[role][length++] = *at;
      logs[role][length] = '\0';
    }
    script_t ports[] = {{.passive = true, .data = logs[0]},
                        {.passive = true, .data = logs[1]}};
    jh_verify_result_t result;
    const hal_status_t status =
        live ? pair_live_case("lora_sx1262_commands", &ports[0], &ports[1],
                              1000, &result)
             : pair_case("lora_sx1262_commands", logs[0], logs[1], &result);
    expect(status == HAL_OK &&
               result.outcome == (changed ? JH_VERIFY_FAIL : JH_VERIFY_PASS),
           "lines that end with CR");
    expect_text(message(&result),
                changed ? "initiator READY session changed" : "",
                "lines that end with CR");
    jh_verify_result_destroy(&result);
  }
}

/* A line without an end is no verdict, from a port as from a log. */
static void lora_long_line_cases(char end) {
  static char data[JH_VERIFY_LINE_LIMIT + 64];
  static const char fault[] = "JHCMD1 TIMEOUT id=1";
  memset(data, ' ', sizeof data);
  memcpy(data, fault, sizeof fault - 1);
  for (int longer = 1; longer >= 0; --longer) {
    const size_t length = JH_VERIFY_LINE_LIMIT - (longer ? 0 : 1);
    data[length] = end;
    data[length + 1] = '\0';
    jh_verify_result_t result;
    for (int live = 0; live < 2; ++live) {
      script_t ports[] = {{.passive = true, .data = data},
                          {.passive = true, .data = ""}};
      const hal_status_t status =
          live ? pair_live_case("lora_sx1262_commands", &ports[0], &ports[1],
                                1000, &result)
               : pair_case("lora_sx1262_commands", data, "", &result);
      if (longer)
        expect_failure(status, &result, HAL_EOVERFLOW,
                       "the initiator sent 4096 bytes without a line end",
                       "a line past the limit");
      else
        expect_failure(status, &result, HAL_OK,
                       "firmware reported initiator: JHCMD1 TIMEOUT id=1; "
                       "valid READY records for both declared roles were not "
                       "observed; only 0 valid matched transactions; expected "
                       "at least 3",
                       "the longest line");
    }
  }
}

/* Records beside three valid transactions, each with one number that the
 * firmware cannot print, so the line is damaged and the run fails. */
static void lora_range_cases(void) {
  static const struct {
    jh_verify_role_t role;
    const char *line, *problem;
  } cases[] = {
      {JH_VERIFY_INITIATOR, LORA_REQUEST("-1"), "request out of range: id -1"},
      {JH_VERIFY_INITIATOR, LORA_RESPONSE("4294967296"),
       "response out of range: id 4294967296"},
      {JH_VERIFY_RESPONDER, LORA_HANDLE("4", "99999999999999999999"),
       "handler out of range: call 99999999999999999999"},
      {JH_VERIFY_INITIATOR,
       "JHCMD1 REQUEST id=4 len=-500 crc=00C0FFEE fragments=3\n",
       "request out of range: len -500"},
      {JH_VERIFY_INITIATOR,
       "JHCMD1 REQUEST id=4 len=500 crc=100C0FFEE fragments=3\n",
       "request out of range: crc 100C0FFEE"},
      {JH_VERIFY_INITIATOR,
       "JHCMD1 RESPONSE id=4 len=500 crc=00C0FFEE fragments=3 status=HAL_OK "
       "match=1 source=0x1002 session=0x1000000B2 security=0x00000000 "
       "rssi=-60 snr=9\n",
       "response out of range: session 0x1000000B2"},
      {JH_VERIFY_INITIATOR,
       "JHCMD1 RESPONSE id=4 len=500 crc=00C0FFEE fragments=3 status=HAL_OK "
       "match=1 source=0x1002 session=0xB2 security=0x00000000 "
       "rssi=-9223372036854775809 snr=9\n",
       "response out of range: rssi -9223372036854775809"},
      {JH_VERIFY_INITIATOR,
       LORA_READY("initiator", "0x1001", "0x1002", "0xA10000000"),
       "READY out of range: session 0xA10000000"},
      {JH_VERIFY_RESPONDER,
       LORA_READY("responder", "0x1002", "0x1001",
                  "0x100000000000000000000000B2"),
       "READY out of range: session 0x100000000000000000000000B2"},
  };
  for (size_t i = 0; i < 2 * COUNTOF(cases); ++i) {
    const size_t at = i / 2;
    char logs[JH_VERIFY_ROLES][2048], problem[128];
    static const char *const valid[] = {LORA_INITIATOR LORA_REQUESTS,
                                        LORA_RESPONDER LORA_HANDLE("1", "4")
                                            LORA_HANDLE("2", "5")
                                                LORA_HANDLE("3", "6")};
    for (int role = 0; role < JH_VERIFY_ROLES; ++role)
      (void)snprintf(logs[role], sizeof logs[role], "%s%s", valid[role],
                     cases[at].role == (jh_verify_role_t)role ? cases[at].line
                                                              : "");
    (void)snprintf(problem, sizeof problem, "%s %s",
                   jh_verify_role_name(cases[at].role), cases[at].problem);
    script_t ports[] = {{.passive = true, .data = logs[0]},
                        {.passive = true, .data = logs[1]}};
    jh_verify_result_t result;
    const hal_status_t status =
        i % 2 != 0
            ? pair_live_case("lora_sx1262_commands", &ports[0], &ports[1], 1000,
                             &result)
            : pair_case("lora_sx1262_commands", logs[0], logs[1], &result);
    expect_lists(&result, "1\n2\n3", "1\n2\n3", "4\n5\n6", problem);
    expect_failure(status, &result, HAL_OK, problem, problem);
  }
}

static void lora_command_cases(void) {
  static const char name[] = "lora_sx1262_commands";
  static const char initiator[] = LORA_INITIATOR LORA_REQUESTS;
  static const char responder[] = LORA_RESPONDER LORA_HANDLE("1", "4")
      LORA_HANDLE("2", "5") LORA_RESPONDER LORA_HANDLE("3", "6");
  jh_verify_result_t result;
  hal_status_t status = pair_case(name, initiator, responder, &result);
  expect(status == HAL_OK && result.outcome == JH_VERIFY_PASS,
         "three matched transactions");
  expect_lists(&result, "1\n2\n3", "1\n2\n3", "4\n5\n6",
               "ids and calls of three transactions");
  jh_verify_result_destroy(&result);
  status = pair_case(
      name,
      LORA_INITIATOR LORA_REQUESTS
      "JHCMD1 REQUEST id=0 len=499 crc=00000001 fragments=2\n"
      "JHCMD1 RESPONSE id=0 len=500 crc=00000002 fragments=3 "
      "status=HAL_ETIMEOUT match=0 source=0x1003 session=0x0 "
      "security=0x00000001 rssi=-165 snr=-33\n",
      LORA_RESPONDER LORA_HANDLE("1", "4") LORA_HANDLE("2", "5") LORA_HANDLE(
          "3", "6") "JHCMD1 HANDLE id=0 len=500 crc=00000001 fragments=3 "
                    "status=HAL_EIO call=7 source=BLE_STREAM peer=0x1002 "
                    "session=0xA2 security=0x0000000F rssi=0 snr=32\n",
      &result);
  expect_lists(&result, "0\n1\n2\n3", "1\n2\n3", "4\n5\n6\n7",
               "a matched transaction that is not valid");
  const jh_verify_field_t *invalid = find_field(&result, "invalidTransactions");
  if (expect(invalid != NULL, "the invalid transactions"))
    expect_text(
        jb_string_data(&invalid->text),
        "0: request id is zero; lengths (499, 500, 500) do not all equal 500; "
        "CRC values differ: ('00000001', '00000001', '00000002'); fragment "
        "counts (2, 3, 3) do not all equal 3; handler status is HAL_EIO; "
        "handler source is BLE_STREAM; handler peer is 0x1002; handler session "
        "differs from initiator READY; handler security flags are 0x0000000F; "
        "handler RSSI is outside the LoRa range: 0; handler SNR is outside the "
        "LoRa range: 32; response status is HAL_ETIMEOUT; firmware response "
        "integrity check failed; response source is 0x1003; response session "
        "is zero; response security flags are 0x00000001; response RSSI is "
        "outside the LoRa range: -165; response SNR is outside the LoRa range: "
        "-33",
        "every reason of an invalid transaction");
  expect_failure(status, &result, HAL_OK,
                 "1 matched transaction(s) failed validation",
                 "an invalid transaction beside three valid ones");
  /* Swapped devices, a second session, repeated records, a fault and a
   * request on the port of the responder, which does not count. */
  status = pair_case(
      name,
      LORA_INITIATOR LORA_READY("initiator", "0x1002", "0x1001", "0x0")
          LORA_RESPONDER LORA_REQUESTS LORA_REQUEST(
              "1") "JHCMD1 RESPONSE id=2 len=1 crc=00C0FFEE fragments=3 "
                   "status=HAL_OK match=1 source=0x1002 session=0xB2 "
                   "security=0x00000000 rssi=-60 snr=9\n",
      LORA_REQUEST("3") LORA_HANDLE("1", "4") LORA_FAULT LORA_HANDLE("2", "4")
          LORA_FAULT,
      &result);
  expect_failure(
      status, &result, HAL_OK,
      "initiator READY addresses are 0x1002->0x1001; initiator READY session "
      "is zero; initiator READY session changed; initiator stream declares "
      "READY role responder; duplicate request record for id 1; conflicting "
      "response record for id 2; firmware reported responder: JHCMD1 ERROR "
      "stage=send status=HAL_EIO; valid READY records for both declared roles "
      "were not observed; handler call identifiers are not strictly "
      "increasing; only 2 valid matched transactions; expected at least 3",
      "failures of the LoRa command records");
  lora_range_cases();
  /* Ids and calls past uint32_t do not match each other. */
  status = pair_case(name,
                     LORA_INITIATOR LORA_REQUEST("1") LORA_RESPONSE("1")
                         LORA_REQUEST("4294967295") LORA_RESPONSE("4294967295")
                             LORA_REQUEST("9223372036854775808")
                                 LORA_RESPONSE("9223372036854775808"),
                     LORA_RESPONDER LORA_HANDLE("1", "4")
                         LORA_HANDLE("4294967295", "5")
                             LORA_HANDLE("9223372036854775809", "6")
                                 LORA_HANDLE("3", "4294967296"),
                     &result);
  expect_lists(&result, "1\n4294967295", "1\n4294967295", "4\n5",
               "ids past uint32_t");
  expect_failure(
      status, &result, HAL_OK,
      "initiator request out of range: id 9223372036854775808; initiator "
      "response out of range: id 9223372036854775808; responder handler out of "
      "range: id 9223372036854775809; responder handler out of range: call "
      "4294967296; "
      "only 2 valid matched transactions; expected at least 3",
      "ids past uint32_t");
  /* One line is one record. */
  status = pair_case(
      name,
      LORA_INITIATOR LORA_REQUEST("1") LORA_RESPONSE("1") LORA_REQUEST("2")
          LORA_RESPONSE("2") "JHCMD1 REQUEST id=3 len=500 crc=00C0FFEE "
                             "fragments=3 " LORA_RESPONSE("3"),
      responder, &result);
  expect_failure(status, &result, HAL_OK,
                 "only 2 valid matched transactions; expected at least 3",
                 "two records in one line");
  lora_late_fault_case(JH_VERIFY_INITIATOR, LORA_FAULT, 990, 1000, 0);
  lora_late_fault_case(JH_VERIFY_RESPONDER, LORA_FAULT, 990, 1000, 0);
  lora_late_fault_case(JH_VERIFY_INITIATOR, LORA_FAULT, 970, 980, 0);
  lora_late_fault_case(JH_VERIFY_RESPONDER, LORA_FAULT, 10, 20, 0);
  /* A fault that ends after the run, and one that never gets its end. */
  lora_late_fault_case(JH_VERIFY_INITIATOR, LORA_FAULT, 4990, 5000, 2);
  lora_late_fault_case(JH_VERIFY_RESPONDER,
                       "JHCMD1 ERROR stage=send status=HAL_EIO", 990, 1000, 0);
  status = pair_case(name, initiator,
                     LORA_RESPONDER LORA_HANDLE("1", "4") LORA_HANDLE("2", "5")
                         LORA_HANDLE("3", "6") "JHCMD1 TIMEOUT id=3",
                     &result);
  expect_failure(status, &result, HAL_OK,
                 "firmware reported responder: JHCMD1 TIMEOUT id=3",
                 "a last line without an end");
  lora_after_end_cases();
  lora_carriage_return_cases();
  lora_long_line_cases('\n');
  lora_long_line_cases('\r');
  script_t silent = {.passive = true, .data = ""};
  script_t lost = {.passive = true, .data = responder, .fail_at = 5};
  status = pair_live_case(name, &silent, &lost, 1000, &result);
  expect_failure(status, &result, HAL_EIO,
                 "serial I/O failed on the responder port", "a lost port");
  script_t quiet = {.passive = true, .data = ""};
  status = pair_live_case(name, &silent, &quiet, 1000, &result);
  expect_failure(status, &result, HAL_ETIMEOUT,
                 "no JHCMD1 record from either device", "two silent ports");
}

/* Once the log of a fake device has after in it, or from the start without one,
 * the device sends to for from in every line. */
typedef struct {
  const char *after, *from, *to;
} line_fault_t;

/* The Bluetooth gamepad probe with a Zero 2 and the person at it. The probe
 * reports every period ms of fake time and answers each command; the person
 * does what a prompt asks for at once. log keeps the commands and prompts.
 * Nobody reacts to a prompt or
 * command that starts with ignored, and the probe stops sending after the one
 * that starts with silent. */
typedef struct {
  line_fault_t fault;
  const char *ignored, *silent;
  uint32_t now, reported, period;
  uint32_t back_ms; /* The pad is back so long after DISCONNECT. */
  uint32_t returns; /* When that is, or 0. */
  uint32_t rate;    /* The steps of connectedMs in the last phase. */
  gamepad_state_t state;
  unsigned progress; /* The lines about the last phase, and the latest. */
  char latest[64];
  char log[1536], out[4096];
  size_t at, length;
} pad_t;

/* The prompt callback has no context. */
static pad_t *prompted;

static bool pad_silent(const pad_t *pad) {
  return pad->silent != NULL && strstr(pad->log, pad->silent) != NULL;
}

/* Send line with the fault in it. */
static void pad_send(pad_t *pad, const char *line) {
  const line_fault_t *fault = &pad->fault;
  const bool faulty = fault->from != NULL &&
                      (fault->after == NULL || strstr(pad->log, fault->after));
  const char *found = faulty ? strstr(line, fault->from) : NULL;
  if (pad->at == pad->length)
    pad->at = pad->length = 0;
  char *out = pad->out + pad->length;
  const size_t room = sizeof pad->out - pad->length;
  const int length =
      found != NULL ? snprintf(out, room, "%.*s%s%s\r\n", (int)(found - line),
                               line, fault->to, found + strlen(fault->from))
                    : snprintf(out, room, "%s\r\n", line);
  if (expect(length > 0 && (size_t)length < room, "room for a gamepad line") &&
      !pad_silent(pad))
    pad->length += (size_t)length;
}

static void pad_report(pad_t *pad) {
  char line[2560];
  if (expect(gamepad_snapshot(line, sizeof line, &pad->state),
             "a gamepad snapshot")) {
    pad_send(pad, "[BT] inquiry JHBT5");
    pad_send(pad, "JHBT5-ACK {\"command\":\"OVERFLOW\","
                  "\"status\":\"HAL_EOVERFLOW\"}");
    pad_send(pad, line);
  }
}

static void pad_link(pad_t *pad) {
  pad->state.linked = true;
  pad->returns = pad->state.connected_ms = 0;
  ++pad->state.connections;
}

static void pad_unlink(pad_t *pad) {
  pad->state.releases += pad->state.active != 0;
  pad->state.active = 0;
  pad->state.linked = false;
  ++pad->state.disconnections;
}

static void pad_sleep(void *context, uint32_t ms) {
  pad_t *pad = context;
  const bool last = strstr(pad->log, " the 30-") != NULL;
  pad->now += ms;
  if (pad->state.linked)
    pad->state.connected_ms += ms * (last ? pad->rate : 1);
  if (pad->returns != 0 && pad->now >= pad->returns)
    pad_link(pad);
}

static uint32_t pad_clock(void *context) { return ((pad_t *)context)->now; }

static hal_status_t pad_read(void *context, void *data, size_t size,
                             uint32_t timeout_ms, size_t *count) {
  pad_t *pad = context;
  *count = 0;
  if (pad->now > 3 * 3600 * 1000)
    return HAL_EIO; /* The verifier runs past its deadlines. */
  if (pad->at == pad->length) {
    const uint32_t due = pad->reported + pad->period > pad->now
                             ? pad->reported + pad->period - pad->now
                             : 0;
    pad_sleep(pad, due < timeout_ms ? due : timeout_ms);
    if (due > timeout_ms || pad_silent(pad)) {
      pad_sleep(pad, due < timeout_ms ? timeout_ms - due : 0);
      return timeout_ms != 0 ? HAL_ETIMEOUT : HAL_EAGAIN;
    }
    pad->reported = pad->now;
    ++pad->state.reports;
    pad_report(pad);
  }
  *count = size < pad->length - pad->at ? size : pad->length - pad->at;
  memcpy(data, pad->out + pad->at, *count);
  pad->at += *count;
  return HAL_OK;
}

/* Note the start of what the probe or the person was told; false when it is
 * ignored. */
static bool pad_note(pad_t *pad, const char *text, size_t length) {
  const size_t used = strlen(pad->log);
  const char *ignored = pad->ignored;
  (void)snprintf(pad->log + used, sizeof pad->log - used, "%.*s\n",
                 (int)(length < 20 ? length : 20), text);
  return ignored == NULL || strncmp(text, ignored, strlen(ignored)) != 0;
}

static hal_status_t pad_write(void *context, const void *data, size_t size,
                              uint32_t timeout_ms, size_t *count) {
  pad_t *pad = context;
  const char *text = data;
  (void)timeout_ms;
  *count = size;
  if (!expect(size > 1 && text[size - 1] == '\n', "a whole gamepad command") ||
      !pad_note(pad, text, size - 1))
    return HAL_OK;
  if (text[0] == 'A') {
    pad->state.pairing = false;
    ++pad->state.authorized;
    pad_link(pad);
  } else if (strncmp(text, "DISCONNECT", 10) == 0) {
    pad_unlink(pad);
    pad->returns = pad->now + pad->back_ms;
    if (pad->back_ms == 0)
      pad_link(pad);
  }
  char line[64];
  (void)snprintf(line, sizeof line,
                 "JHBT5-ACK {\"command\":\"%.*s\",\"status\":\"HAL_OK\"}",
                 (int)size - 1, text);
  pad_send(pad, line);
  return HAL_OK;
}

static void pad_prompt(const char *text) {
  pad_t *pad = prompted;
  if (strncmp(text, "stability", 9) == 0) {
    ++pad->progress;
    (void)snprintf(pad->latest, sizeof pad->latest, "%s", text);
    return;
  }
  if (!pad_note(pad, text, strlen(text)))
    return;
  if (strncmp(text, "Put", 3) == 0)
    pad->state.pairing = true;
  else if (strncmp(text, "Press", 5) == 0)
    pad->state.seen = 0x0FFF;
  else if (strncmp(text, "Hold", 4) == 0)
    pad->state.active = 0x10;
  else if (strncmp(text, "Switch the Zero 2 off", 21) == 0)
    pad_unlink(pad);
  else if (strncmp(text, "Switch the Zero 2 on", 20) == 0)
    pad_link(pad);
}

static hal_status_t pad_case(pad_t *pad, bool resume,
                             jh_verify_result_t *result) {
  const jh_verify_io_t io = {.read = pad_read,
                             .write = pad_write,
                             .set_lines = script_lines,
                             .clock_ms = pad_clock,
                             .sleep_ms = pad_sleep,
                             .context = pad};
  const jh_verify_options_t options = {.facts = {136, 0xe51f7bbe},
                                       .resume_stability = resume,
                                       .prompt = pad_prompt};
  jh_verify_session_t session;
  prompted = pad;
  jh_verify_attach(&session, &io);
  return expect(jh_verify_result_init(result) == HAL_OK, "gamepad result")
             ? jh_verify_find("bluetooth_gamepad")
                   ->run(&session, &options, result)
             : HAL_ENOMEM;
}

/* A probe that went through the steps up to the stability interval, which
 * counts connectedMs 60 times as fast as the host. */
static pad_t pad_ready(bool resume) {
  pad_t pad = {.period = 1000, .back_ms = 2500, .rate = 60};
  if (resume) {
    pad.state.linked = true;
    pad.state.connected_ms = 5000;
    pad.state.seen = 0x0FFF;
    pad.state.connections = 7;
    pad.state.disconnections = 6;
    pad.state.releases = pad.state.authorized = 1;
  }
  return pad;
}

#define PAD_CYCLE(number) "DISCONNECT\nReconnect cycle " number "/5:\n"
#define PAD_LOG                                                                \
  "DISCOVER\nPut the Zero 2 into \nAUTHORIZE\nPress A, B, X, Y, L,\n"          \
  "Hold any gamepad con\n" PAD_CYCLE("1") "Release the held con\n" PAD_CYCLE(  \
      "2") PAD_CYCLE("3") PAD_CYCLE("4")                                       \
      PAD_CYCLE("5") "Switch the Zero 2 of\nSwitch the Zero 2 on\nStarting "   \
                     "the 30-minu\n"

#define PAD_POOL(name, used, capacity)                                         \
  "resources." name ".current=" used " resources." name ".highWater=" used     \
  " resources." name ".capacity=" capacity " resources." name                  \
  ".allocationFailures=0 "
/* The rest of a report after its scenario group. */
#define PAD_REPORT(connected_ms, reports)                                      \
  "firmware.btstack=1.6.2 firmware.gamepad=unavailable "                       \
  "firmware.picoSdk=2.2.0 hardware.board=pico2w hardware.target=rp2350-arm "   \
  "link.connectedMs=" connected_ms " link.descriptorLength=136 "               \
  "link.descriptorLengthHighWater=137 link.reportLengthHighWater=12 "          \
  "link.allControlsMask=0x0fff link.descriptorFNV1a32=0xe51f7bbe "             \
  "link.pairingMethod=ssp-just-works link.protocol=report " PAD_POOL(          \
      "hciConnections", "1", "1") PAD_POOL("l2capServices", "2",               \
                                           "2") PAD_POOL("l2capChannels", "2", \
                                                         "3")                  \
      PAD_POOL("linkKeys", "1", "1") PAD_POOL(                                 \
          "hidConnections", "1",                                               \
          "1") "parser.descriptorLimit=256 parser.reportLimit=32 "             \
               "parser.queueCapacity=16 "                                      \
               "parser.queueHighWater=16 parser.descriptorsAccepted=1 "        \
               "parser.descriptorsRejected=0 parser.droppedSnapshots=0 "       \
               "parser.reportsRejected=0 parser.truncatedReports=0 "           \
               "parser.unknownReportIds=0 parser.reportsReceived=" reports     \
               " parser.reportsAccepted=" reports                              \
               " parser.duplicateReports=4 "                                   \
               "parser.stateChanges=5 parser.ignoredUsages=6 "                 \
               "parser.reportBytes=77 "                                        \
               "parser.descriptorLengthHighWater=136 "                         \
               "parser.reportLengthHighWater=11 "                              \
               "parser.lastStatus=1 parser.lastRejectReason=0 "                \
               "counters.acceptedIncomingConnections=6 "                       \
               "counters.authenticationFailures=0 "                            \
               "counters.authenticationSuccesses=13 "                          \
               "counters.connectionFailures=15 "                               \
               "counters.connections=7 counters.disconnections=6 "             \
               "counters.hidEvents=101 "                                       \
               "counters.identityRejections=9 counters.inquiryCycles=3 "       \
               "counters.inquiryResults=7 counters.invalidReports=0 "          \
               "counters.linkKeysStored=14 counters.pairingAuthorizations=1 "  \
               "counters.pairingRequests=12 counters.peripheralCandidates=8 "  \
               "counters.pnpIdentityMatches=11 counters.reconnectAttempts=16 " \
               "counters.reconnectSuccesses=17 "                               \
               "counters.rejectedIncomingConnections=18 "                      \
               "counters.releaseAllEvents=1 counters.reportBytes=19 "          \
               "counters.reports=" reports                                     \
               " counters.sdpHidMatches=10 counters.drainBudgetHits=0 "        \
               "counters.rx=20 counters.rxAcl=22 counters.rxEvents=21 "        \
               "counters.tx=23 "                                               \
               "counters.txAcl=25 counters.txCommands=24"

#define PAD_FIELD(name, from, to) "\"" name "\":" from, "\"" name "\":" to

/* Values the firmware may also report in a run that passes. */
static void pad_value_cases(void) {
  static const struct {
    line_fault_t fault;
    const char *name, *value;
  } cases[] = {
      {{NULL, PAD_FIELD("lastStatus", "1", "0")}, "board", "pico2w"},
      {{NULL, PAD_FIELD("protocol", "1", "2")}, "protocol", "boot-fallback"},
      {{NULL, PAD_FIELD("pairingMethod", "1", "4")}, "pairingMethod", "none"},
  };
  for (size_t i = 0; i < COUNTOF(cases); ++i) {
    pad_t pad = pad_ready(true);
    pad.fault = cases[i].fault;
    jh_verify_result_t result;
    const hal_status_t status = pad_case(&pad, true, &result);
    const jh_verify_field_t *field = find_field(&result, cases[i].name);
    expect(status == HAL_OK && result.outcome == JH_VERIFY_PASS,
           cases[i].fault.to);
    if (expect(field != NULL && field->is_text, cases[i].name))
      expect_text(jb_string_data(&field->text), cases[i].value, cases[i].name);
    jh_verify_result_destroy(&result);
  }
}

static void pad_pass_cases(void) {
  jh_verify_result_t result;
  pad_t pad = pad_ready(false);
  hal_status_t status = pad_case(&pad, false, &result);
  expect(status == HAL_OK && result.outcome == JH_VERIFY_PASS, "a gamepad run");
  expect_text(message(&result), "", "no reason in a passing gamepad run");
  expect_text(pad.log, PAD_LOG, "the commands and prompts of a gamepad run");
  expect_fields(
      &result,
      "schemaVersion=1 capture=zero2_android_dinput.json "
      "scenario.hostVerifierResumed=0 scenario.powerCycleReconnect=1 "
      "scenario.releaseActiveInputOnDisconnect=1 "
      "scenario.reconnectCycles=5 "
      "scenario.stabilityRequiredMs=1800000 "
      "scenario.timings.controlCaptureMs=1000 "
      "scenario.timings.discoveryMs=2000 "
      "scenario.timings.powerCycleMs=2000 "
      "scenario.timings.reconnectCyclesMs=30000 "
      "scenario.timings.scenarioMs=67000 "
      "scenario.timings.stabilityMs=1800000 " PAD_REPORT("1801000", "67"),
      "the report of a gamepad run");
  jh_verify_result_destroy(&result);
  /* A pad that is back before the next snapshot needs nobody. What the port
   * held from before the run is dropped. */
  pad = pad_ready(false);
  pad.back_ms = 0;
  pad.rate = 10;
  pad_send(&pad, "JHBT5-ERROR snapshot-overflow");
  status = pad_case(&pad, false, &result);
  expect(status == HAL_OK && result.outcome == JH_VERIFY_PASS &&
             strstr(pad.log, "Reconnect") == NULL && pad.progress == 3,
         "a gamepad that reconnects at once");
  jh_verify_result_destroy(&result);
  pad = pad_ready(true);
  status = pad_case(&pad, true, &result);
  expect(status == HAL_OK && result.outcome == JH_VERIFY_PASS,
         "a resumed gamepad run");
  expect_text(pad.log, "Resuming at the 30-m\n", "a resumed run only waits");
  expect_text(pad.latest, "stability 01:00/30:00, reports=2",
              "the progress of the stability interval");
  expect_fields(
      &result,
      "schemaVersion=1 capture=zero2_android_dinput.json "
      "scenario.hostVerifierResumed=1 scenario.powerCycleReconnect=1 "
      "scenario.releaseActiveInputOnDisconnect=1 "
      "scenario.reconnectCycles=5 "
      "scenario.stabilityRequiredMs=1800000 "
      "scenario.timings.preStabilityConnectedMs=6000 "
      "scenario.timings.resumeScenarioMs=31000 "
      "scenario.timings.stabilityMs=1800000 " PAD_REPORT("1806000", "31"),
      "the report of a resumed run");
  jh_verify_result_destroy(&result);
  pad_value_cases();
}

/* No value of result, nor its message, holds the address the probe sent. */
static void expect_no_address(const jh_verify_result_t *result) {
  bool found = strstr(message(result), "E4") != NULL;
  for (size_t i = 0; i < jb_vector_size(&result->fields); ++i) {
    const jh_verify_field_t *field = jb_vector_const_at(&result->fields, i);
    found = found || (field->is_text &&
                      strchr(jb_string_data(&field->text), ':') != NULL);
  }
  expect(!found, message(result));
}

static void pad_failure_case(pad_t *pad, bool resume,
                             hal_status_t wanted_status, const char *wanted) {
  jh_verify_result_t result;
  const hal_status_t status = pad_case(pad, resume, &result);
  expect_no_address(&result);
  expect_failure(status, &result, wanted_status, wanted, wanted);
}

#define PAD_MALFORMED(name) "malformed JHBT5-SNAPSHOT line: no valid " name
#define PAD_LAST "Starting"

static void pad_failure_cases(void) {
  static const struct {
    line_fault_t fault;
    const char *message;
  } faults[] = {
      {{NULL, PAD_FIELD("lastStatus", "1", "-5")},
       "HAL service failed: HAL_EUNSUPPORTED"},
      {{NULL, PAD_FIELD("transportStatus", "1", "0")},
       "HCI transport is unhealthy: HAL_NONE"},
      {{NULL, "[2,2,3,0]", "[2,4,3,0]"},
       "BTstack pool l2capChannels is unhealthy: {'current': 2, 'highWater': "
       "4, 'capacity': 3, 'allocationFailures': 0}"},
      {{NULL, PAD_FIELD("hidConnections", "[1,1,1,0]", "[1,1,1,2]")},
       "BTstack pool hidConnections is unhealthy: {'current': 1, 'highWater': "
       "1, 'capacity': 1, 'allocationFailures': 2}"},
      {{NULL, PAD_FIELD("queueCapacity", "16", "32")},
       "gamepad parser queueCapacity changed to 32"},
      {{NULL, PAD_FIELD("droppedSnapshots", "0", "2")},
       "gamepad parser droppedSnapshots is nonzero: 2"},
      {{NULL, PAD_FIELD("unknownReportIds", "0", "1")},
       "gamepad parser unknownReportIds is nonzero: 1"},
      {{NULL, PAD_FIELD("queueHighWater", "16", "17")},
       "gamepad parser queueHighWater is past the queue: 17"},
      {{NULL, PAD_FIELD("board", "\"pico2w\"", "\"picow\"")},
       "wrong hardware image: rp2350-arm:picow"},
      {{NULL, PAD_FIELD("target", "\"rp2350-arm\"", "\"rp2350-riscv\"")},
       "wrong hardware image: rp2350-riscv:pico2w"},
      {{NULL, PAD_FIELD("board", "\"pico2w\"", "\"" GAMEPAD_ADDRESS "\"")},
       PAD_MALFORMED("board")},
      {{NULL, PAD_FIELD("target", "\"rp2350-arm\"", "\"\"")},
       PAD_MALFORMED("target")},
      {{NULL, PAD_FIELD("picoSdkVersion", "\"2.2.0\"",
                        "\"01234567890123456789012345678901\"")},
       PAD_MALFORMED("picoSdkVersion")},
      {{NULL, PAD_FIELD("phase", "6", "256")}, PAD_MALFORMED("phase")},
      {{NULL, PAD_FIELD("rx", "20", "\"20\"")}, PAD_MALFORMED("transport.rx")},
      {{NULL, PAD_FIELD("hidEvents", "101", "-1")}, PAD_MALFORMED("hidEvents")},
      {{NULL, PAD_FIELD("linkKeys", "[1,1,1,0]", "[1,1,1,-1]")},
       PAD_MALFORMED("pools.linkKeys")},
      {{NULL, PAD_FIELD("linkKeys", "[1,1,1,0]", "[1,1,1]")},
       PAD_MALFORMED("pools.linkKeys")},
      {{NULL, "{\"schemaVersion\"", "7\r\n"},
       "malformed JHBT5-SNAPSHOT line: no JSON object"},
      {{NULL, "{\"schemaVersion\"", "[\"schemaVersion\""},
       "malformed JHBT5-SNAPSHOT line: no JSON object"},
      {{NULL, "{\"schemaVersion\"", "JHBT5-ERROR snapshot-overflow\r\n"},
       "firmware error: b'JHBT5-ERROR snapshot-overflow'"},
      {{"DISCOVER", PAD_FIELD("status", "\"HAL_OK\"", "\"HAL_EBUSY\"")},
       "DISCOVER failed: 'HAL_EBUSY'"},
      {{"DISCOVER", PAD_FIELD("status", "\"HAL_OK\"", "1")},
       "malformed JHBT5-ACK line: no valid command or status"},
      {{"AUTHORIZE", PAD_FIELD("pairingAuthorizations", "1", "0")},
       "no explicit pairing authorization was recorded"},
      {{"AUTHORIZE", PAD_FIELD("pairingMethod", "1", "3")},
       "the gamepad requested unsupported passkey entry"},
      {{"AUTHORIZE", PAD_FIELD("descriptorLength", "136", "137")},
       "the HID descriptor differs from zero2_android_dinput.json"},
      {{"AUTHORIZE", PAD_FIELD("descriptorHash", "3844045758", "3844045759")},
       "the HID descriptor differs from zero2_android_dinput.json"},
      {{"DISCONNECT", PAD_FIELD("releaseAllEvents", "1", "0")},
       "disconnect did not synthesize release of active controls"},
      {{PAD_LAST, PAD_FIELD("connected", "1", "0")},
       "gamepad disconnected during the stability interval"},
      {{PAD_LAST, PAD_FIELD("protocol", "1", "0")},
       "gamepad disconnected during the stability interval"},
      {{PAD_LAST, PAD_FIELD("connectionFailures", "15", "16")},
       "connectionFailures changed during the stability interval to 16"},
      {{PAD_LAST, PAD_FIELD("drainBudgetHits", "0", "1")},
       "drainBudgetHits changed during the stability interval to 1"},
      {{NULL, PAD_FIELD("reports", "", "5,\"was\":")},
       "no input report arrived during the stability interval"},
  };
  for (size_t i = 0; i < COUNTOF(faults); ++i) {
    pad_t pad = pad_ready(false);
    pad.fault = faults[i].fault;
    pad_failure_case(&pad, false, HAL_OK, faults[i].message);
  }
}

/* A step that nobody finishes fails at its deadline; a probe that stops
 * reporting or answering ends the run without a verdict. */
static void pad_timeout_cases(void) {
#define PAD_WAITED "timed out waiting for "
  static const struct {
    line_fault_t fault;
    const char *ignored, *silent;
    uint32_t back_ms, ends_ms;
    hal_status_t status;
    const char *message;
  } steps[] = {
      {.fault = {NULL, PAD_FIELD("profileReady", "1", "0")},
       .ends_ms = 20000,
       .status = HAL_OK,
       .message = PAD_WAITED "controller and profile readiness"},
      {.ignored = "Put",
       .ends_ms = 122900,
       .status = HAL_OK,
       .message = PAD_WAITED "the characterized Zero 2 connection"},
      {.ignored = "Press",
       .ends_ms = 188700,
       .status = HAL_OK,
       .message = PAD_WAITED "all twelve characterized controls"},
      {.ignored = "Hold",
       .ends_ms = 131600,
       .status = HAL_OK,
       .message = PAD_WAITED "an active control before disconnect"},
      {.fault = {"DISCONNECT", PAD_FIELD("disconnections", "1", "0")},
       .ends_ms = 74500,
       .status = HAL_OK,
       .message = PAD_WAITED "disconnect in cycle 1"},
      {.back_ms = UINT32_MAX / 2,
       .ends_ms = 197400,
       .status = HAL_OK,
       .message = PAD_WAITED "known-pad reconnect in cycle 1"},
      {.fault = {"DISCONNECT", PAD_FIELD("connections", "2", "1")},
       .ends_ms = 197400,
       .status = HAL_OK,
       .message = PAD_WAITED "known-pad reconnect in cycle 1"},
      {.fault = {"DISCONNECT", PAD_FIELD("connectedMs", "", "0,\"was\":")},
       .ends_ms = 37400,
       .status = HAL_OK,
       .message = PAD_WAITED "settled reconnect in cycle 1"},
      {.ignored = "Switch the Zero 2 of",
       .ends_ms = 178000,
       .status = HAL_OK,
       .message = PAD_WAITED "gamepad power-off disconnect"},
      {.fault = {"2 of\n", PAD_FIELD("connected", "0", "1")},
       .ends_ms = 178000,
       .status = HAL_OK,
       .message = PAD_WAITED "gamepad power-off disconnect"},
      {.ignored = "Switch the Zero 2 on",
       .ends_ms = 180900,
       .status = HAL_OK,
       .message = PAD_WAITED "known-pad reconnect after power cycle"},
      {.ends_ms = 1925600,
       .status = HAL_OK,
       .message = "30-minute connected interval was not completed"},
      {.ignored = "DISCOVER",
       .ends_ms = 7900,
       .status = HAL_ETIMEOUT,
       .message = "no acknowledgement for DISCOVER"},
      {.silent = "Press",
       .ends_ms = 11700,
       .status = HAL_ETIMEOUT,
       .message = PAD_WAITED "firmware output"},
      {.silent = "Starting",
       .ends_ms = 66800,
       .status = HAL_ETIMEOUT,
       .message = PAD_WAITED "firmware output"},
  };
  for (size_t i = 0; i < COUNTOF(steps); ++i) {
    pad_t pad = pad_ready(false);
    pad.fault = steps[i].fault;
    pad.ignored = steps[i].ignored;
    pad.silent = steps[i].silent;
    pad.back_ms = steps[i].back_ms;
    pad.rate = 0;
    pad.period = 2900;
    pad_failure_case(&pad, false, steps[i].status, steps[i].message);
    expect(pad.now == steps[i].ends_ms, steps[i].message);
  }
#undef PAD_WAITED
}

/* A line without an end stops the run without a verdict. */
static void pad_long_line_case(void) {
  static char line[5000];
  memset(line, 'x', sizeof line - 1);
  script_t script = {.passive = true, .data = line};
  jh_verify_result_t result;
  const hal_status_t status = run_fixture("bluetooth_gamepad", &script,
                                          &(jh_verify_options_t){0}, &result);
  expect_failure(status, &result, HAL_EOVERFLOW,
                 "line exceeds 4096 bytes without a newline",
                 "an endless line of a gamepad probe");
}

/* --resume-stability takes only a probe that ran since the first step. */
static void pad_resume_cases(void) {
  static const struct {
    line_fault_t fault;
    const char *message;
  } faults[] = {
      {{NULL, PAD_FIELD("connected", "1", "0")},
       "timed out waiting for the uninterrupted characterized connection"},
      {{NULL, PAD_FIELD("board", "\"pico2w\"", "\"picow\"")},
       "wrong hardware image: rp2350-arm:picow"},
      {{NULL, PAD_FIELD("descriptorLength", "136", "137")},
       "the HID descriptor differs from zero2_android_dinput.json"},
      {{NULL, PAD_FIELD("connections", "7", "6")},
       "cannot resume: too few connections: 6"},
      {{NULL, PAD_FIELD("releaseAllEvents", "1", "0")},
       "cannot resume: too few releaseAllEvents: 0"},
      {{NULL, PAD_FIELD("seenControlsMask", "4095", "4094")},
       "cannot resume: not all twelve controls were captured"},
      {{NULL, PAD_FIELD("drainBudgetHits", "0", "3")},
       "cannot resume: nonzero drainBudgetHits: 3"},
  };
  for (size_t i = 0; i < COUNTOF(faults); ++i) {
    pad_t pad = pad_ready(true);
    pad.fault = faults[i].fault;
    pad_failure_case(&pad, true, HAL_OK, faults[i].message);
    expect_text(pad.log, "", "a refused resume asks nobody for anything");
    expect(pad.now == (i == 0 ? 20000U : 1000U), faults[i].message);
  }
}

/* A board of an OTA fixture: a serial port and a network that share its clock.
 * It starts updates, trials, confirmations and rollbacks as hal_ota does. log
 * keeps what the host asked for, except for the status. */
typedef struct {
  uint32_t generation;
  const char *version;
} ota_program_t;

/* What a board does otherwise. */
typedef struct {
  line_fault_t line; /* In every answer. */
  /* The answer to the request that is step in the log. HAL_OK for one the
   * board would refuse starts the update. */
  const char *step;
  hal_status_t answer;
  /* No answer on the serial port, or no port, once the log has this. */
  const char *mute, *gone;
  /* The next stalls commands are not taken in time once the log has this. */
  const char *stall;
  size_t stalls;
  size_t devices;      /* The others that answer a discovery. */
  bool hidden;         /* This one does not. */
  uint32_t busy_ms;    /* How long it stays with an exchange that ended. */
  uint32_t ignores_ms; /* It ignores invitations for so long at first. */
  bool sticky;         /* A trial never rolls back. */
  bool open;           /* It keeps the stream of an image it refuses. */
} ota_fault_t;

typedef struct {
  bool esp, coexistence;
  ota_fault_t fault;
  uint32_t now;
  uint32_t back_ms; /* When the port is there again after a restart. */
  uint32_t idle_ms; /* When the board takes an invitation again. */
  int state;
  unsigned mode, attempts, boots;
  ota_program_t program, staging, packaged[2];
  bool uploaded; /* An update came since the board got its firmware. */
  char proof[JH_VERIFY_OTA_PROOF_SIZE];
  char log[1024], out[1024];
  size_t at, length;
} ota_board_t;

#define OTA_SECRET "secret"
#define OTA_ADDRESS "192.168.1.5"
#define OTA_SLOT 4096u
/* What an exchange that is not answered costs. */
#define OTA_WAIT_MS 5000u

/* The network callbacks have no context. */
static ota_board_t *ota_board;

static bool ota_seen(const ota_board_t *board, const char *text) {
  return text != NULL && strstr(board->log, text) != NULL;
}

/* Note a request and answer it with normal, unless a fault does. */
static hal_status_t ota_note(ota_board_t *board, const char *request,
                             hal_status_t normal) {
  const size_t used = strlen(board->log);
  const int length =
      snprintf(board->log + used, sizeof board->log - used, "%s\n", request);
  expect(length > 0 && (size_t)length < sizeof board->log - used,
         "room for the log of an OTA board");
  const char *step = board->fault.step;
  return step != NULL && strcmp(step, request) == 0 ? board->fault.answer
                                                    : normal;
}

static void ota_restart(ota_board_t *board) {
  board->back_ms = board->now + 1500;
  board->at = board->length = 0;
  ++board->boots;
  if (board->mode != JH_VERIFY_OTA_TRIAL)
    return;
  if (++board->attempts <= (board->esp ? 1u : 3u) || board->fault.sticky)
    return;
  const ota_program_t trial = board->program;
  board->program = board->staging;
  board->staging = trial;
  board->mode = JH_VERIFY_OTA_STABLE;
  board->attempts = 0;
}

static void ota_install(ota_board_t *board, ota_program_t program) {
  board->staging = board->program;
  board->program = program;
  board->mode = JH_VERIFY_OTA_TRIAL;
  board->attempts = 0;
  board->state = HAL_OK;
  board->uploaded = true;
  ota_restart(board);
}

static void ota_send(ota_board_t *board, const char *line) {
  const line_fault_t *fault = &board->fault.line;
  const char *found = fault->from != NULL && (fault->after == NULL ||
                                              ota_seen(board, fault->after))
                          ? strstr(line, fault->from)
                          : NULL;
  const int length =
      found != NULL ? snprintf(board->out, sizeof board->out, "%.*s%s%s\n",
                               (int)(found - line), line, fault->to,
                               found + strlen(fault->from))
                    : snprintf(board->out, sizeof board->out, "%s\n", line);
  board->at = 0;
  board->length = ota_seen(board, board->fault.mute) ? 0 : (size_t)length;
}

static void ota_status(ota_board_t *board) {
  char line[900], coexistence[128] = "";
  const int wifi = board->now >= 3000;
  if (board->coexistence)
    (void)snprintf(coexistence, sizeof coexistence,
                   " coex=1 ota_transfer_observed=%d ota_transfer_complete=%d "
                   "ota_ble_checks=%d ota_ble_errors=0",
                   board->uploaded, board->uploaded, 40 * board->uploaded);
  if (board->esp)
    (void)snprintf(line, sizeof line,
                   "I (512) app: JH_ESP32_OTA image=%s ip=" OTA_ADDRESS
                   " wifi=%d ota=%d mode=%u",
                   board->program.version, wifi, wifi, board->mode);
  else
    (void)snprintf(
        line, sizeof line,
        "JHOTA-HW1 target=rp2040 board=picow runtime=freertos ipv4=" OTA_ADDRESS
        " config=1 wifi=%d ota=%d state=%d mode=%u attempts=%u max=3 "
        "program_generation=%u staging_generation=%u program_version=%s "
        "staging_version=%s gspi_status=1 clk_sys=125000000 "
        "gspi_target=31250000 gspi_actual=31250000 gspi_div_int=2 "
        "gspi_div_frac8=0 gspi_program=0 kv_status=1 kv_count=%u littlefs=1 "
        "littlefs_format=%d storage_total=65536%s",
        wifi, wifi, board->state, board->mode, board->attempts,
        (unsigned)board->program.generation,
        (unsigned)board->staging.generation, board->program.version,
        board->staging.version, board->boots, board->boots == 1, coexistence);
  ota_send(board, line);
}

static void ota_confirm(ota_board_t *board) {
  const hal_status_t status =
      ota_note(board, "confirm",
               board->mode == JH_VERIFY_OTA_TRIAL ? HAL_OK : HAL_ESTATE);
  char line[64];
  if (status == HAL_OK)
    board->mode = JH_VERIFY_OTA_STABLE;
  if (board->esp)
    (void)snprintf(line, sizeof line, "JH_ESP32_OTA confirm=%s",
                   hal_status_to_string(status));
  else
    (void)snprintf(line, sizeof line, "JHOTA-CONFIRM status=%d", (int)status);
  ota_send(board, line);
}

static bool ota_away(const ota_board_t *board) {
  return board->now < board->back_ms || ota_seen(board, board->fault.gone);
}

static hal_status_t ota_write(void *context, const void *data, size_t size,
                              uint32_t timeout_ms, size_t *count) {
  ota_board_t *board = context;
  if (ota_away(board))
    return HAL_EIO;
  if (board->fault.stalls != 0 && ota_seen(board, board->fault.stall)) {
    --board->fault.stalls;
    board->now += timeout_ms;
    *count = 0;
    return HAL_ETIMEOUT;
  }
  *count = size;
  if (!expect(size == 1, "OTA fixtures take one-byte commands"))
    return HAL_OK;
  const char command = *(const char *)data;
  if (command == 'S')
    ota_status(board);
  else if (command == 'C')
    ota_confirm(board);
  else if (expect(command == 'R', "a command of an OTA fixture")) {
    (void)ota_note(board, "restart", HAL_OK);
    if (board->esp)
      ota_send(board, "JH_ESP32_OTA restarting=1");
    else
      ota_restart(board);
  }
  return HAL_OK;
}

/* The ESP board restarts once its answer is out. */
static hal_status_t ota_read(void *context, void *data, size_t size,
                             uint32_t timeout_ms, size_t *count) {
  ota_board_t *board = context;
  *count = 0;
  if (ota_away(board) || board->now > 3600 * 1000)
    return HAL_EIO;
  if (board->at == board->length) {
    board->now += timeout_ms;
    return timeout_ms != 0 ? HAL_ETIMEOUT : HAL_EAGAIN;
  }
  *count = size < board->length - board->at ? size : board->length - board->at;
  memcpy(data, board->out + board->at, *count);
  board->at += *count;
  if (strstr(board->out, "restarting=1") != NULL) {
    board->out[0] = '\0';
    ota_restart(board);
  }
  return HAL_OK;
}

static hal_status_t ota_open(void *context) {
  return ota_away(context) ? HAL_ENOENT : HAL_OK;
}

static void ota_close(void *context) { (void)context; }

static uint32_t ota_clock(void *context) {
  return ((ota_board_t *)context)->now;
}

static void ota_sleep(void *context, uint32_t ms) {
  ((ota_board_t *)context)->now += ms;
}

static hal_status_t ota_discover(const jh_ota_discovery_options_t *options,
                                 jb_vector_t *devices, const char **operation) {
  ota_board_t *board = ota_board;
  const uint32_t end = board->now + options->timeout_ms;
  const uint32_t from =
      board->back_ms > board->idle_ms ? board->back_ms : board->idle_ms;
  *operation = "cannot send OTA discovery request";
  expect(options->port == JH_OTA_DISCOVERY_PORT &&
             options->listen_port == JH_OTA_DISCOVERY_PORT &&
             (options->host != NULL) == board->esp &&
             (!board->esp || strcmp(options->host, OTA_ADDRESS) == 0),
         "where an OTA board is looked for");
  const hal_status_t answer = ota_note(board, "discover", HAL_OK);
  const bool found = from < end && !board->fault.hidden;
  board->now =
      options->first && found ? (from > board->now ? from : board->now) : end;
  jh_ota_discovered_device_t device = {.address = OTA_ADDRESS,
                                       .slot_size = OTA_SLOT,
                                       .generation = board->program.generation,
                                       .port = JH_OTA_DISCOVERY_PORT,
                                       .boot_mode = (uint8_t)board->mode};
  const char *hostname = board->esp ? "jh-ota-esp32s3" : "jh-ota-rp2040";
  device.target_offset = strlen(hostname) + 1;
  (void)snprintf(device.names, sizeof device.names, "%s%c%s", hostname, '\0',
                 board->esp ? "esp32s3" : "rp2040");
  hal_status_t status = answer;
  if (status == HAL_OK && found)
    status = jb_vector_append(devices, &device, 1);
  for (size_t i = 0; i < board->fault.devices && status == HAL_OK; ++i)
    status = jb_vector_append(devices, &device, 1);
  /* A board of another fixture. */
  device.names[0] = 'x';
  return status == HAL_OK ? jb_vector_append(devices, &device, 1) : status;
}

static hal_status_t ota_package(const char *binary, const char *output,
                                const char *target, uint32_t program_offset,
                                uint32_t generation, const char *version,
                                jh_failure_t *failure) {
  ota_board_t *board = ota_board;
  const size_t index = strcmp(output, "A.ota") == 0 ? 0 : 1;
  expect(strcmp(binary, "firmware.bin") == 0 && strcmp(target, "rp2040") == 0 &&
             program_offset == 0x20000,
         "what an OTA image is packaged from");
  board->packaged[index] = (ota_program_t){generation, version};
  const hal_status_t status =
      ota_note(board, index == 0 ? "package A" : "package B", HAL_OK);
  if (status != HAL_OK)
    (void)jh_fail_text(failure, status, 3, "no space left");
  return status;
}

/* The answer to an invitation: false when the board ignores it. */
static bool ota_answers(ota_board_t *board) {
  if (board->now >= board->back_ms && board->now >= board->idle_ms &&
      board->now >= board->fault.ignores_ms)
    return true;
  board->now += OTA_WAIT_MS;
  return false;
}

static hal_status_t ota_upload(const jh_ota_upload_options_t *options,
                               jh_ota_upload_result_t *result,
                               const char **operation) {
  ota_board_t *board = ota_board;
  const bool second = options->file[0] == 'B';
  const bool trial = board->mode == JH_VERIFY_OTA_TRIAL;
  const bool wrong = strcmp(options->password, OTA_SECRET) != 0;
  expect(strcmp(options->host, OTA_ADDRESS) == 0 &&
             options->port == JH_OTA_DISCOVERY_PORT &&
             options->listen_port == JH_OTA_DISCOVERY_PORT &&
             options->slot_size == OTA_SLOT &&
             (options->sha256 != NULL) == board->esp &&
             (options->output != NULL) == (!board->esp && !trial && !wrong),
         "the options of an OTA upload");
  *operation = "cannot receive OTA invitation response";
  result->unanswered = true;
  if (!ota_answers(board))
    return HAL_ETIMEOUT;
  result->unanswered = false;
  *operation = wrong ? "device rejected OTA AUTH2"
                     : "device refused to start the OTA update";
  char request[32];
  (void)snprintf(request, sizeof request, "upload %c%s%s", options->file[0],
                 wrong ? " wrong" : "", trial ? " trial" : "");
  const hal_status_t status = ota_note(board, request,
                                       wrong   ? HAL_EAUTH
                                       : trial ? HAL_ESTATE
                                               : HAL_OK);
  board->now += 2000;
  if (status == HAL_OK)
    ota_install(board, board->esp ? (ota_program_t){0, second ? "B" : "A"}
                                  : board->packaged[second]);
  return status;
}

/* How the board takes an exchange that it does not ignore. */
typedef struct {
  const char *name;
  hal_status_t status;
  jh_verify_ota_step_t step;
  bool closed;
} ota_answer_t;

static ota_answer_t ota_answer_to(const ota_board_t *board,
                                  const jh_verify_ota_exchange_t *exchange) {
  const char *proof = exchange->proof;
  if (strcmp(exchange->options.password, OTA_SECRET) != 0)
    return (ota_answer_t){"wrong", HAL_EAUTH, JH_VERIFY_OTA_PROVE, false};
  if (exchange->foreign)
    return (ota_answer_t){"foreign", HAL_ETIMEOUT, JH_VERIFY_OTA_PROVE, false};
  if (proof != NULL && strcmp(proof, board->proof) == 0)
    return (ota_answer_t){"replayed", HAL_EAUTH, JH_VERIFY_OTA_PROVE, false};
  if (proof != NULL && strncmp(proof, "200 ", 4) == 0 && strlen(proof) == 70)
    return (ota_answer_t){"legacy", HAL_EAUTH, JH_VERIFY_OTA_PROVE, false};
  if (exchange->command != 0)
    return (ota_answer_t){exchange->command == 100 ? "files" : "?", HAL_ESTATE,
                          JH_VERIFY_OTA_PROVE, false};
  if (exchange->size > OTA_SLOT)
    return (ota_answer_t){"large", HAL_ESTATE, JH_VERIFY_OTA_PROVE, false};
  if (exchange->bytes < exchange->length)
    return (ota_answer_t){exchange->bytes == 0 ? "abort" : "half", HAL_OK,
                          JH_VERIFY_OTA_TRANSFER, false};
  if (exchange->md5 != NULL)
    return (ota_answer_t){"md5", HAL_EPROTO, JH_VERIFY_OTA_CONFIRM, true};
  if (exchange->image[0] != 0xE9)
    return (ota_answer_t){"junk", HAL_EPROTO, JH_VERIFY_OTA_TRANSFER, true};
  return (ota_answer_t){"?", HAL_OK, JH_VERIFY_OTA_CONFIRM, false};
}

static hal_status_t ota_exchange(const jh_verify_ota_exchange_t *exchange,
                                 jh_verify_ota_outcome_t *outcome) {
  ota_board_t *board = ota_board;
  const jh_ota_upload_options_t *options = &exchange->options;
  expect(strcmp(options->host, OTA_ADDRESS) == 0 &&
             options->port == JH_OTA_DISCOVERY_PORT &&
             options->listen_port == JH_OTA_DISCOVERY_PORT,
         "where an OTA exchange goes");
  *outcome = (jh_verify_ota_outcome_t){.step = JH_VERIFY_OTA_INVITE,
                                       .operation = "no invitation response"};
  if (!ota_answers(board))
    return HAL_ETIMEOUT;
  const ota_answer_t answer = ota_answer_to(board, exchange);
  const hal_status_t status = ota_note(board, answer.name, answer.status);
  outcome->step = answer.step;
  outcome->operation = "what the board did";
  outcome->closed = answer.closed && !board->fault.open;
  outcome->acknowledged =
      answer.step >= JH_VERIFY_OTA_TRANSFER ? exchange->bytes : 0;
  if (exchange->proof == NULL)
    (void)snprintf(board->proof, sizeof board->proof, "201 %u\n",
                   (unsigned)board->now);
  (void)snprintf(outcome->proof, sizeof outcome->proof, "%s", board->proof);
  board->now += 100;
  if (exchange->foreign) {
    board->idle_ms = board->now + 5000;
    board->now += 3000;
  } else if (exchange->bytes < exchange->length)
    board->idle_ms = board->now + board->fault.busy_ms + 40;
  if (status == HAL_OK && answer.status != HAL_OK) {
    outcome->step = JH_VERIFY_OTA_CONFIRM;
    ota_install(board, (ota_program_t){0, "B"});
  }
  return status;
}

static const jh_verify_ota_io_t ota_io = {.discover = ota_discover,
                                          .upload = ota_upload,
                                          .package = ota_package,
                                          .exchange = ota_exchange};

/* The options of both fixtures for the images of ota_board_t. */
static jh_verify_ota_options_t ota_options(bool esp) {
  static const unsigned char images[2][3000] = {{0xE9, 1}, {0xE9, 2}};
  jh_verify_ota_options_t options = {
      .io = &ota_io,
      .target = "rp2040",
      .password = OTA_SECRET,
      .port = JH_OTA_DISCOVERY_PORT,
      .step_ms = 60000,
      .gspi_hz = 31250000,
      .binary = "firmware.bin",
      .program_offset = 0x20000,
      .images = {{"A.ota", "A.signed", NULL, NULL, 0},
                 {"B.ota", "B.signed", NULL, NULL, 0}}};
  if (!esp)
    return options;
  options.target = "esp32s3";
  for (size_t i = 0; i < COUNTOF(images); ++i)
    options.images[i] =
        (jh_verify_ota_image_t){.path = i == 0 ? "A.bin" : "B.bin",
                                .sha256 = "digest",
                                .data = images[i],
                                .size = sizeof images[i]};
  return options;
}

static hal_status_t ota_run(ota_board_t *board,
                            const jh_verify_ota_options_t *ota,
                            jh_verify_result_t *result) {
  const jh_verify_io_t io = {.read = ota_read,
                             .write = ota_write,
                             .set_lines = script_lines,
                             .open = ota_open,
                             .close = ota_close,
                             .clock_ms = ota_clock,
                             .sleep_ms = ota_sleep,
                             .context = board};
  const jh_verify_options_t options = {.port = "COM7",
                                       .assembly = "picow",
                                       .runtime = "freertos",
                                       .timeout_ms = ota->step_ms,
                                       .ota = ota};
  jh_verify_session_t session;
  ota_board = board;
  jh_verify_attach(&session, &io);
  const hal_status_t status = jh_verify_result_init(result);
  return status == HAL_OK
             ? jh_verify_find(board->esp ? "esp32s3_ota" : "rp_ota")
                   ->run(&session, &options, result)
             : status;
}

static ota_board_t ota_ready(bool esp, const ota_fault_t *fault) {
  ota_board_t board = {.esp = esp,
                       .state = esp ? HAL_OK : HAL_ENOENT,
                       .boots = 1,
                       .program = {0, esp ? "A" : ""},
                       .staging = {0, ""}};
  if (fault != NULL)
    board.fault = *fault;
  return board;
}

#define RP_READY                                                               \
  "target=rp2040 board=picow runtime=freertos ipv4=192.168.1.5 "               \
  "gspiClock.clkSysHz=125000000 gspiClock.targetHz=31250000 "                  \
  "gspiClock.actualHz=31250000 gspiClock.dividerInt=2 "                        \
  "gspiClock.dividerFrac8=0 gspiClock.program=0 "
#define RP_FRESH                                                               \
  RP_READY                                                                     \
  "storage.kvBootCount=1 storage.littlefsBytes=65536 "                         \
  "storage.startupFormat=1 "                                                   \
  "wrongPassword.status=HAL_EAUTH wrongPassword.stateUnchanged=1 "             \
  "trialA.state=1 trialA.mode=2 trialA.attempts=1 trialA.max=3 "               \
  "trialA.program_generation=1001 trialA.staging_generation=0 "                \
  "trialA.kv_count=2 trialA.program_version=hw-A trialA.staging_version= "     \
  "stableA.state=1 stableA.mode=0 stableA.attempts=1 stableA.max=3 "           \
  "stableA.program_generation=1001 stableA.staging_generation=0 "              \
  "stableA.kv_count=2 stableA.program_version=hw-A stableA.staging_version= "  \
  "trialB.state=1 trialB.mode=2 trialB.attempts=1 trialB.max=3 "               \
  "trialB.program_generation=1002 trialB.staging_generation=1001 "             \
  "trialB.kv_count=3 trialB.program_version=hw-B "                             \
  "trialB.staging_version=hw-A "                                               \
  "trialUpload.status=HAL_ESTATE trialUpload.stateUnchanged=1 "                \
  "rolledBack.state=1 rolledBack.mode=0 rolledBack.attempts=0 "                \
  "rolledBack.max=3 rolledBack.program_generation=1001 "                       \
  "rolledBack.staging_generation=1002 rolledBack.kv_count=6 "                  \
  "rolledBack.program_version=hw-A rolledBack.staging_version=hw-B "           \
  "rolledBack.restarts=3 "                                                     \
  "device.port=8266 device.slotSize=4096 device.generation=1001 "              \
  "device.bootMode=0 device.address=192.168.1.5 "                              \
  "device.hostname=jh-ota-rp2040"
#define RP_LOG                                                                 \
  "package A\npackage B\ndiscover\nupload A wrong\ndiscover\nupload A\n"       \
  "confirm\ndiscover\nupload B\ndiscover\nupload A trial\nrestart\nrestart\n"  \
  "restart\ndiscover\n"

static void expect_ota_pass(ota_board_t *board,
                            const jh_verify_ota_options_t *options,
                            const char *fields, const char *log,
                            const char *description) {
  jh_verify_result_t result;
  const hal_status_t status = ota_run(board, options, &result);
  expect(status == HAL_OK && result.outcome == JH_VERIFY_PASS, description);
  expect_text(message(&result), "", description);
  if (fields != NULL)
    expect_fields(&result, fields, description);
  if (log != NULL)
    expect_text(board->log, log, description);
  jh_verify_result_destroy(&result);
}

static void rp_ota_pass_cases(void) {
  jh_verify_ota_options_t options = ota_options(false);
  ota_board_t board = ota_ready(false, NULL);
  expect_ota_pass(&board, &options, RP_FRESH, RP_LOG, "a new RP board");

  /* A run that ended in a trial: it is confirmed first, and the images are
   * newer than those of the board. */
  board = ota_ready(false, NULL);
  board.state = HAL_OK;
  board.mode = JH_VERIFY_OTA_TRIAL;
  board.program = (ota_program_t){2002, "hw-B"};
  board.staging = (ota_program_t){2001, "hw-A"};
  expect_ota_pass(&board, &options, NULL, "confirm\n" RP_LOG,
                  "an RP board left in a trial");
  expect(board.program.generation == 2003 && board.staging.generation == 2004,
         "newer images for a board that has some");

  /* What an earlier run leaves. */
  board = ota_ready(false, NULL);
  board.state = HAL_OK;
  board.program = (ota_program_t){2001, "hw-A"};
  board.staging = (ota_program_t){2002, "hw-B"};
  expect_ota_pass(&board, &options, NULL, RP_LOG, "an RP board used before");
  expect(board.program.generation == 2003 && board.staging.generation == 2004,
         "images newer than those of an earlier run");

  /* RP2350 cannot reach the target exactly. */
  board = ota_ready(false, &(ota_fault_t){.line = {NULL, "actual=31250000",
                                                   "actual=30937500"}});
  expect_ota_pass(&board, &options, NULL, RP_LOG, "a slightly slower gSPI");

  /* The coexistence firmware reports the transfer after an update only. */
  options.coexistence = true;
  board = ota_ready(false, NULL);
  board.coexistence = true;
  expect_ota_pass(&board, &options, RP_FRESH, RP_LOG, "coexistence firmware");
  options.coexistence = false;

  /* A board busy at first takes the invitation later. */
  board = ota_ready(false, &(ota_fault_t){.ignores_ms = 12000});
  expect_ota_pass(&board, &options, RP_FRESH, RP_LOG, "a busy RP board");

  /* A command the board does not take is sent again until the deadline. */
  board = ota_ready(false, &(ota_fault_t){.stall = "upload B", .stalls = 3});
  expect_ota_pass(&board, &options, RP_FRESH, RP_LOG,
                  "an RP board that takes no command for a while");

  options.status_only = true;
  options.password = NULL;
  board = ota_ready(false, NULL);
  board.boots = 7;
  expect_ota_pass(&board, &options,
                  RP_READY "storage.kvBootCount=7 storage.littlefsBytes=65536 "
                           "storage.startupFormat=0",
                  "", "the status of an RP board");
}

typedef struct {
  ota_fault_t fault;
  hal_status_t status;
  const char *message; /* How it starts. */
} ota_case_t;

static void ota_failure_cases(bool esp, const jh_verify_ota_options_t *options,
                              const ota_case_t *cases, size_t count) {
  for (size_t i = 0; i < count; ++i) {
    ota_board_t board = ota_ready(esp, &cases[i].fault);
    board.coexistence = options->coexistence;
    jh_verify_result_t result;
    const hal_status_t status = ota_run(&board, options, &result);
    const char *wanted = cases[i].message;
    expect(status == cases[i].status &&
               (status != HAL_OK || result.outcome == JH_VERIFY_FAIL),
           wanted);
    if (strncmp(message(&result), wanted, strlen(wanted)) != 0)
      expect_text(message(&result), wanted, "why an OTA run failed");
    jh_verify_result_destroy(&result);
  }
}

#define RP_STATUS(rest)                                                        \
  "{'target': 'rp2040', 'board': 'picow', 'runtime': 'freertos', 'ipv4': "     \
  "'" OTA_ADDRESS "', 'config': 1, " rest

static void rp_ota_failure_cases(void) {
  static const ota_case_t cases[] = {
      {{.mute = ""}, HAL_ETIMEOUT, "the device did not answer S"},
      {{.stall = "", .stalls = 1000},
       HAL_ETIMEOUT,
       "the device did not answer S"},
      {{.line = {NULL, "ota=1", "ota=0"}},
       HAL_OK,
       "the device did not reach WiFi and a running OTA service: " RP_STATUS(
           "'wifi': 1, 'ota': 0, ")},
      {{.line = {NULL, "board=picow", "board=pico2w"}},
       HAL_OK,
       "unexpected fixture identity: {"},
      {{.line = {NULL, "target=rp2040", "target=rp2350-arm"}},
       HAL_OK,
       "unexpected fixture identity: {"},
      {{.line = {NULL, "freertos", "baremetal"}},
       HAL_OK,
       "unexpected fixture identity: {"},
      {{.line = {NULL, "kv_status=1", "kv_status=-4"}},
       HAL_OK,
       "persistent storage failed: {"},
      {{.line = {NULL, "kv_count=1", "kv_count=0"}},
       HAL_OK,
       "persistent storage failed: {"},
      {{.line = {NULL, "littlefs=1", "littlefs=0"}},
       HAL_OK,
       "persistent storage failed: {"},
      {{.line = {NULL, "total=65536", "total=65535"}},
       HAL_OK,
       "persistent storage failed: {"},
      {{.line = {NULL, "format=1", "format=2"}},
       HAL_OK,
       "persistent storage failed: {"},
      {{.line = {"upload A\n", "format=0", "format=1"}},
       HAL_OK,
       "LittleFS was formatted after a restart: {"},
      {{.line = {NULL, "gspi_status=1", "gspi_status=-3"}},
       HAL_OK,
       "unexpected automatic gSPI clock: {"},
      {{.line = {NULL, "gspi_target=31250000", "gspi_target=31250001"}},
       HAL_OK,
       "unexpected automatic gSPI clock: {"},
      {{.line = {NULL, "gspi_actual=31250000", "gspi_actual=31250001"}},
       HAL_OK,
       "unexpected automatic gSPI clock: {"},
      {{.line = {NULL, "gspi_actual=31250000", "gspi_actual=30937499"}},
       HAL_OK,
       "unexpected automatic gSPI clock: {"},
      {{.line = {NULL, "gspi_program=0", "gspi_program=1"}},
       HAL_OK,
       "unexpected automatic gSPI clock: {"},
      {{.line = {NULL, "state=-6", "state=-15"}},
       HAL_OK,
       "the device starts with an invalid OTA state: {"},
      {{.line = {NULL, "staging_generation=0",
                 "staging_generation=4294967294"}},
       HAL_OK,
       "no newer image generation is left: {"},
      {{.step = "package B", .answer = HAL_EIO},
       HAL_OK,
       "cannot package an image: no space left"},
      {{.step = "package A", .answer = HAL_ENOMEM}, HAL_ENOMEM, ""},
      {{.step = "upload A", .answer = HAL_ENOMEM}, HAL_ENOMEM, ""},
      {{.step = "discover", .answer = HAL_EIO},
       HAL_EIO,
       "cannot send OTA discovery request"},
      {{.hidden = true},
       HAL_OK,
       "expected one rp2040/jh-ota-rp2040 OTA device, found 0"},
      {{.devices = 1},
       HAL_OK,
       "expected one rp2040/jh-ota-rp2040 OTA device, found 2"},
      {{.step = "upload A wrong", .answer = HAL_OK},
       HAL_OK,
       "the device did not refuse an upload with a wrong password: HAL_OK"},
      {{.step = "upload A wrong", .answer = HAL_ESTATE},
       HAL_OK,
       "the device did not refuse an upload with a wrong password: "
       "HAL_ESTATE: device rejected OTA AUTH2"},
      {{.ignores_ms = 40000},
       HAL_OK,
       "the device did not refuse an upload with a wrong password: "
       "HAL_ETIMEOUT: cannot receive OTA invitation response"},
      {{.line = {"wrong", "attempts=0", "attempts=1"}},
       HAL_OK,
       "an upload with a wrong password changed the OTA state: before="
       "{'state': -6, 'mode': 0, 'attempts': 0, 'max': 3, "
       "'program_generation': 0, 'staging_generation': 0, 'kv_count': 1, "
       "'program_version': '', 'staging_version': ''}, after={'state': -6, "
       "'mode': 0, 'attempts': 1, 'max': 3, 'program_generation': 0, "
       "'staging_generation': 0, 'kv_count': 1, 'program_version': '', "
       "'staging_version': ''}"},
      {{.line = {"wrong", "staging_version=", "staging_version=hw-A"}},
       HAL_OK,
       "an upload with a wrong password changed the OTA state: before="},
      {{.step = "upload A", .answer = HAL_ESTATE},
       HAL_OK,
       "the upload of hw-A failed: HAL_ESTATE: device refused to start the OTA "
       "update"},
      {{.line = {"upload A\n", "program_version=hw-A", "program_version=hw-B"}},
       HAL_OK,
       "the device did not reach the trial of hw-A: {"},
      {{.line = {"upload A\n", "program_generation=1001",
                 "program_generation=1000"}},
       HAL_OK,
       "the device did not reach the trial of hw-A: {"},
      {{.line = {"upload A\n", "mode=2", "mode=0"}},
       HAL_OK,
       "the device did not reach the trial of hw-A: {"},
      {{.gone = "upload A\n"}, HAL_ETIMEOUT, "the device did not answer S"},
      {{.step = "confirm", .answer = HAL_EIO},
       HAL_OK,
       "the device did not confirm the trial: {'status': -4}"},
      {{.line = {"confirm", "mode=0", "mode=2"}},
       HAL_OK,
       "the device did not reach a stable hw-A: {"},
      {{.step = "upload B", .answer = HAL_EPROTO},
       HAL_OK,
       "the upload of hw-B failed: HAL_EPROTO: "},
      {{.step = "upload A trial", .answer = HAL_OK},
       HAL_OK,
       "the device did not refuse an upload during the trial: HAL_OK"},
      {{.step = "upload A trial", .answer = HAL_EAUTH},
       HAL_OK,
       "the device did not refuse an upload during the trial: HAL_EAUTH: "},
      {{.line = {"trial", "staging_generation=1001", "staging_generation=1"}},
       HAL_OK,
       "an upload during the trial changed the OTA state: before="},
      {{.gone = "restart"},
       HAL_ETIMEOUT,
       "the port did not come back after a restart"},
      {{.sticky = true}, HAL_OK, "automatic rollback failed: {"},
      {{.line = {"restart\nrestart\nrestart", "staging_version=hw-B",
                 "staging_version=hw-A"}},
       HAL_OK,
       "automatic rollback failed: {"},
      {{.line = {"restart\nrestart\nrestart", "kv_count=6", "kv_count=1"}},
       HAL_OK,
       "automatic rollback failed: {"},
      {{.line = {"restart", "format=0", "format=1"}},
       HAL_OK,
       "LittleFS was formatted after a restart: {"},
  };
  static const ota_case_t coexistence[] = {
      {{.line = {NULL, "coex=1", "coex=0"}},
       HAL_OK,
       "the device did not reach WiFi and a running OTA service: {"},
      {{.line = {NULL, " coex=1", ""}},
       HAL_ETIMEOUT,
       "the device did not answer S"},
      {{.line = {"wrong", "coex=1", "coex=0"}},
       HAL_OK,
       "BLE, WiFi and MQTT stopped: {"},
      {{.line = {"upload A\n", "observed=1", "observed=0"}},
       HAL_OK,
       "the device did not reach the trial of hw-A: {"},
      {{.line = {"upload A\n", "complete=1", "complete=0"}},
       HAL_OK,
       "the device did not reach the trial of hw-A: {"},
      {{.line = {"upload A\n", "checks=40", "checks=0"}},
       HAL_OK,
       "the device did not reach the trial of hw-A: {"},
      {{.line = {"upload A\n", "errors=0", "errors=1"}},
       HAL_OK,
       "the device did not reach the trial of hw-A: {"},
      {{.line = {"upload A\n", " ota_ble_errors=0", ""}},
       HAL_OK,
       "the device did not reach the trial of hw-A: {"},
  };
  jh_verify_ota_options_t options = ota_options(false);
  ota_failure_cases(false, &options, cases, COUNTOF(cases));
  options.coexistence = true;
  ota_failure_cases(false, &options, coexistence, COUNTOF(coexistence));
}

/* The status of the ESP board with image A or B, in a trial or not. */
#define ESP_BOARD(image)                                                       \
  "{'image': '" image "', 'ip': '192.168.1.5', 'wifi': 1, 'ota': 1, 'mode': "
#define ESP_A ESP_BOARD("A") "0}"
#define ESP_A_TRIAL ESP_BOARD("A") "2}"
#define ESP_B ESP_BOARD("B") "0}"
#define ESP_B_TRIAL ESP_BOARD("B") "2}"

static void esp_ota_pass_cases(void) {
  static const char wanted[] =
      "start_image_a=" ESP_A " "
      "discovery=1 devices, address=192.168.1.5 slot=4096 bootMode=0 "
      "wrong_password=HAL_EAUTH: what the board did "
      "abort_closes_at_once=stopped after 0 bytes, idle after 40 ms "
      "replayed_auth=HAL_EAUTH: what the board did "
      "foreign_source_auth=HAL_ETIMEOUT: what the board did "
      "auth_downgrade=HAL_EAUTH: what the board did "
      "filesystem_command=HAL_ESTATE: what the board did "
      "oversized=HAL_ESTATE: what the board did "
      "md5_mismatch=HAL_EPROTO: what the board did "
      "not_an_application=HAL_EPROTO: what the board did "
      "interrupted=stopped after 1500 bytes, idle after 40 ms "
      "faults_keep_image_a=" ESP_A " "
      "upload_b=HAL_OK trial_b=" ESP_B_TRIAL " "
      "trial_refuses_upload=HAL_ESTATE: device refused to start the OTA update "
      "rollback_to_a=" ESP_A " "
      "upload_b_again=HAL_OK confirm_b=HAL_OK, then " ESP_B " "
      "confirmed_b_persists=" ESP_B " "
      "upload_a=HAL_OK return_to_a=HAL_OK, then " ESP_A;
  static const char log[] =
      "discover\nwrong\nabort\ndiscover\nreplayed\nforeign\nlegacy\nfiles\n"
      "large\nmd5\njunk\nhalf\ndiscover\nupload B\nupload A trial\nrestart\n"
      "upload B\nconfirm\nrestart\nupload A\nconfirm\n";
  const jh_verify_ota_options_t options = ota_options(true);
  ota_board_t board = ota_ready(true, NULL);
  expect_ota_pass(&board, &options, wanted, log, "an ESP board");

  board = ota_ready(true, &(ota_fault_t){.ignores_ms = 12000});
  expect_ota_pass(&board, &options, wanted, log, "a busy ESP board");

  board = ota_ready(true, &(ota_fault_t){.stall = "upload B", .stalls = 3});
  expect_ota_pass(&board, &options, wanted, log,
                  "an ESP board that takes no command for a while");

  /* The network may report the refused image as a lost connection. */
  board = ota_ready(true, &(ota_fault_t){.step = "junk", .answer = HAL_EIO});
  expect_ota_pass(&board, &options, NULL, log, "an ESP board that resets");
}

static void esp_ota_failure_cases(void) {
  static const ota_case_t cases[] = {
      {{.mute = ""}, HAL_ETIMEOUT, "the device did not answer S"},
      {{.line = {NULL, "image=A", "image=B"}},
       HAL_OK,
       "the device did not reach image A: " ESP_B},
      {{.line = {NULL, "mode=0", "mode=2"}},
       HAL_OK,
       "start_image_a: " ESP_A_TRIAL "; faults_keep_image_a: "},
      {{.devices = 1}, HAL_OK, "discovery: 2 devices, "},
      {{.step = "wrong", .answer = HAL_ETIMEOUT},
       HAL_OK,
       "wrong_password: HAL_ETIMEOUT: what the board did"},
      {{.step = "wrong", .answer = HAL_OK},
       HAL_OK,
       "wrong_password: accepted; "},
      {{.step = "replayed", .answer = HAL_ESTATE},
       HAL_OK,
       "replayed_auth: HAL_ESTATE: what the board did"},
      {{.step = "foreign", .answer = HAL_EAUTH},
       HAL_OK,
       "foreign_source_auth: HAL_EAUTH: what the board did"},
      {{.step = "legacy", .answer = HAL_EPROTO},
       HAL_OK,
       "auth_downgrade: HAL_EPROTO: what the board did"},
      {{.step = "files", .answer = HAL_EAUTH},
       HAL_OK,
       "filesystem_command: HAL_EAUTH: what the board did"},
      {{.step = "large", .answer = HAL_ETIMEOUT},
       HAL_OK,
       "oversized: HAL_ETIMEOUT: what the board did"},
      {{.step = "md5", .answer = HAL_ETIMEOUT},
       HAL_OK,
       "md5_mismatch: HAL_ETIMEOUT: what the board did"},
      {{.step = "junk", .answer = HAL_ETIMEOUT},
       HAL_OK,
       "not_an_application: HAL_ETIMEOUT: what the board did"},
      {{.step = "junk", .answer = HAL_ENOMEM}, HAL_ENOMEM, ""},
      /* A malformed acknowledgement does not refuse the image. */
      {{.open = true},
       HAL_OK,
       "not_an_application: HAL_EPROTO: what the board did"},
      {{.line = {"half", "mode=0", "mode=2"}},
       HAL_OK,
       "faults_keep_image_a: " ESP_A_TRIAL},
      {{.step = "half", .answer = HAL_EPROTO},
       HAL_OK,
       "interrupted: HAL_EPROTO: what the board did"},
      /* The board gives up only after its receive timeout. */
      {{.busy_ms = 5000},
       HAL_OK,
       "abort_closes_at_once: stopped after 0 bytes, idle after 5040 ms; "
       "interrupted: stopped after 1500 bytes, idle after 5040 ms"},
      {{.busy_ms = 60000},
       HAL_OK,
       "abort_closes_at_once: stopped after 0 bytes, never idle; "
       "replayed_auth: HAL_ETIMEOUT: no invitation response"},
      {{.step = "upload B", .answer = HAL_EIO},
       HAL_OK,
       "upload_b: HAL_EIO: device refused to start the OTA update"},
      {{.line = {"upload B", "mode=2", "mode=0"}}, HAL_OK, "trial_b: " ESP_B},
      {{.step = "upload A trial", .answer = HAL_EAUTH},
       HAL_OK,
       "trial_refuses_upload: HAL_EAUTH: device refused to start the OTA "
       "update"},
      {{.sticky = true},
       HAL_OK,
       "the device did not reach image A: " ESP_B_TRIAL},
      {{.step = "confirm", .answer = HAL_ESTATE},
       HAL_OK,
       "confirm_b: HAL_ESTATE, then " ESP_B_TRIAL},
      {{.line = {"confirm", "mode=0", "mode=2"}},
       HAL_OK,
       "confirm_b: HAL_OK, then " ESP_B_TRIAL},
      {{.gone = "restart"}, HAL_ETIMEOUT, "the device did not answer R"},
      /* A failed check stays the verdict when the board then goes away. */
      {{.step = "files", .answer = HAL_EAUTH, .mute = "large"},
       HAL_OK,
       "filesystem_command: HAL_EAUTH: what the board did; the device did not "
       "answer S"},
  };
  const jh_verify_ota_options_t options = ota_options(true);
  ota_failure_cases(true, &options, cases, COUNTOF(cases));

  /* Without the device the run ends: no exchange starts, and the checks that
   * are left have no outcome to describe. */
  ota_board_t board = ota_ready(true, &(ota_fault_t){.hidden = true});
  jh_verify_result_t result;
  expect_failure(ota_run(&board, &options, &result), &result, HAL_OK,
                 "discovery: 0 devices, address= slot=0 bootMode=0",
                 "an ESP board that no discovery finds");
  expect_text(board.log, "discover\n", "nothing after a failed discovery");
}

/* A run without memory ends without a verdict, whichever allocation fails. */
static void ota_memory_cases(bool esp, size_t step) {
  const jh_verify_ota_options_t options = ota_options(esp);
  size_t refused = 0;
  for (size_t at = 1;; at += step) {
    ota_board_t board = ota_ready(esp, NULL);
    jh_verify_result_t result;
    allocations = 0;
    refuse_at = at;
    const hal_status_t status = ota_run(&board, &options, &result);
    refuse_at = 0;
    const bool reached = allocations >= at;
    expect(status == (reached ? HAL_ENOMEM : HAL_OK),
           esp ? "an ESP run without memory" : "an RP run without memory");
    jh_verify_result_destroy(&result);
    if (!reached)
      break;
    ++refused;
  }
  expect(refused > 20, "an OTA run allocates");
}

static void ota_password_cases(void) {
  static const struct {
    const char *header, *password; /* NULL for a header without one. */
  } cases[] = {
      {"#pragma once\n#define JH_OTA_TEST_SSID \"net\"\n"
       "#define JH_OTA_TEST_PASSWORD \"ota secret\"\n#define X 1\n",
       "ota secret"},
      {"\t# define\tJH_OTA_TEST_PASSWORD \t\"a\\\"b\\\\c\"  \r\nint a;",
       "a\"b\\c"},
      {"#define JH_OTA_TEST_PASSWORD \"last\"", "last"},
      {"//#define JH_OTA_TEST_PASSWORD \"old\"\n"
       "#define JH_OTA_TEST_PASSWORD \"new\"\n",
       "new"},
      {"#define JH_OTA_TEST_PASSWORD \"\"\n", NULL},
      {"#define JH_OTA_TEST_PASSWORD \"a\\x41\"\n", NULL},
      {"#define JH_OTA_TEST_PASSWORD \"a\n\"\n", NULL},
      {"#define JH_OTA_TEST_PASSWORD \"a\" \"b\"\n", NULL},
      {"#define JH_OTA_TEST_WIFI_PASSWORD \"net\"\n", NULL},
      {"", NULL},
  };
  jb_string_t out = {0};
  if (!expect(jb_string_init(&out, jb_heap_allocator()) == HAL_OK,
              "room for a password"))
    return;
  for (size_t i = 0; i < COUNTOF(cases); ++i) {
    const char *wanted = cases[i].password;
    bool found = false;
    expect(jh_verify_ota_password(jh_span(cases[i].header), &out, &found) ==
                   HAL_OK &&
               found == (wanted != NULL),
           cases[i].header);
    expect_text(jb_string_data(&out), wanted != NULL ? wanted : "",
                "the password of a header");
  }
  jb_string_destroy(&out);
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
  lora_pair_cases();
  lora_command_cases();
  pad_pass_cases();
  pad_failure_cases();
  pad_timeout_cases();
  pad_long_line_case();
  pad_resume_cases();
  ota_password_cases();
  rp_ota_pass_cases();
  rp_ota_failure_cases();
  esp_ota_pass_cases();
  esp_ota_failure_cases();
  ota_memory_cases(false, 1);
  ota_memory_cases(true, 1);
  return expect_exit_status();
}
