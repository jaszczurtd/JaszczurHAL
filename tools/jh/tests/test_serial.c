/* Serial records and USB identity matching against the results the previous
 * Linux and Windows Python adapters produced for these fixture ports. */
#ifndef _WIN32
#define _XOPEN_SOURCE 700 /* symlink, posix_openpt */
#endif
#include "jh_failure.h"
#include "jh_json_file.h"
#include "jh_serial.h"
#include "jh_test_support.h"
#include <jb/file.h>
#include <jb/filesystem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#define LINE_MAX_BYTES 1024u

static hal_status_t failing_visit(jb_serial_port_fn visit, void *context) {
  (void)visit;
  (void)context;
  return HAL_EIO;
}

static bool list_ports(const jh_serial_source_t *source,
                       const jb_serial_port_info_t *ports, size_t count,
                       jb_vector_t *records) {
  fixture_ports(ports, count);
  return expect(jh_serial_list(source, records) == HAL_OK,
                "list the fixture ports");
}

static void append(char *out, size_t size, size_t *used, const char *text) {
  const int written = snprintf(out + *used, size - *used, "%s", text);
  if (written > 0)
    *used +=
        (size_t)written < size - *used ? (size_t)written : size - *used - 1;
}

/* device|serial|manufacturer|product|interface|location|hwid|description|
 * platform identity|vid|pid, as the comparison script printed records. */
static void record_line(const jh_serial_record_t *r, char *out, size_t size) {
  char vid[8] = "-", pid[8] = "-";
  if (r->has_vid)
    (void)snprintf(vid, sizeof vid, "%04x", (unsigned)r->vid);
  if (r->has_pid)
    (void)snprintf(pid, sizeof pid, "%04x", (unsigned)r->pid);
  const char *fields[] = {jb_string_data(&r->device),
                          jb_string_data(&r->serial_number),
                          jb_string_data(&r->manufacturer),
                          jb_string_data(&r->product),
                          jb_string_data(&r->interface),
                          jb_string_data(&r->location),
                          jb_string_data(&r->hwid),
                          jb_string_data(&r->description),
                          jb_string_data(&r->platform_identity),
                          vid,
                          pid};
  size_t used = 0;
  out[0] = '\0';
  for (size_t i = 0; i < COUNTOF(fields); ++i) {
    if (i != 0)
      append(out, size, &used, "|");
    append(out, size, &used, fields[i]);
  }
}

static void aliases_line(const jh_serial_record_t *r, char *out, size_t size) {
  size_t used = 0;
  out[0] = '\0';
  for (size_t i = 0; i < jb_vector_size(&r->aliases); ++i) {
    if (i != 0)
      append(out, size, &used, ",");
    append(out, size, &used, jb_string_data(jh_list_at(&r->aliases, i)));
  }
}

/* "status score matched|missing|mismatched reason". */
static void match_line(const jh_serial_record_t *record,
                       const jh_serial_expectation_t *expected, char *out,
                       size_t size) {
  jh_serial_match_t match = {0};
  jb_string_t reason = {0};
  out[0] = '\0';
  if (!expect(jb_string_init(&reason, jb_heap_allocator()) == HAL_OK &&
                  jh_serial_match(record, expected, &match) == HAL_OK &&
                  jh_serial_match_reason(&match, &reason) == HAL_OK,
              "match a record")) {
    jb_string_destroy(&reason);
    return;
  }
  size_t used = 0;
  char score[16];
  (void)snprintf(score, sizeof score, " %u ", match.score);
  append(out, size, &used, jh_identity_status_name(match.status));
  append(out, size, &used, score);
  const uint8_t *lists[] = {match.matched, match.missing, match.mismatched};
  const size_t counts[] = {match.matched_count, match.missing_count,
                           match.mismatched_count};
  for (size_t l = 0; l < COUNTOF(lists); ++l) {
    for (size_t i = 0; i < counts[l]; ++i) {
      if (i != 0)
        append(out, size, &used, ",");
      append(out, size, &used,
             jh_identity_field_name((jh_identity_field_t)lists[l][i]));
    }
    append(out, size, &used, l + 1 < COUNTOF(lists) ? "|" : " ");
  }
  append(out, size, &used, jb_string_data(&reason));
  jb_string_destroy(&reason);
}

/* A fresh expectation parsed from json; the status of the parse. */
static hal_status_t parse(const char *json, jh_serial_expectation_t *expected,
                          jb_string_t *error) {
  jh_serial_expectation_destroy(expected);
  jb_string_clear(error);
  if (jh_serial_expectation_init(expected) != HAL_OK)
    return HAL_ENOMEM;
  return jh_serial_expectation_parse(json, strlen(json), expected, error);
}

static void expect_match(const jh_serial_record_t *record, const char *json,
                         const char *wanted, const char *description) {
  jh_serial_expectation_t expected;
  jb_string_t error = {0};
  char line[LINE_MAX_BYTES];
  (void)jh_serial_expectation_init(&expected);
  (void)jb_string_init(&error, jb_heap_allocator());
  if (expect(parse(json, &expected, &error) == HAL_OK, description)) {
    match_line(record, &expected, line, sizeof line);
    (void)expect_text(line, wanted, description);
  }
  jh_serial_expectation_destroy(&expected);
  jb_string_destroy(&error);
}

static const jh_serial_record_t *find(const jh_serial_source_t *source,
                                      const jb_vector_t *records,
                                      const char *port) {
  size_t index = SIZE_MAX;
  if (jh_serial_find(source, records, port, &index) != HAL_OK ||
      index == SIZE_MAX)
    return NULL;
  return jb_vector_const_at(records, index);
}

static void test_parse(void) {
  static const struct {
    const char *json;
    hal_status_t status;
    int vid, pid; /* -1 when absent */
    const char *error;
  } ids[] = {
      {"{\"usbVid\":\"10\"}", HAL_OK, 10, -1, ""},
      {"{\"usbVid\":\"\\uff11\\uff12\\uff13\\uff14\",\"usbPid\":"
       "\"\\u0664\\u0662\"}",
       HAL_OK, 0x1234, 42, ""},
      {"{\"usbVid\":\"1a\"}", HAL_OK, 26, -1, ""},
      {"{\"usbVid\":\"12345\"}", HAL_OK, 12345, -1, ""},
      {"{\"usbVid\":\"65536\"}", HAL_EINVAL, -1, -1,
       "usbVid must be in range 0..65535"},
      {"{\"usbVid\":70000}", HAL_EINVAL, -1, -1,
       "usbVid must be in range 0..65535"},
      {"{\"usbVid\":-1}", HAL_EINVAL, -1, -1,
       "usbVid must be in range 0..65535"},
      {"{\"usbVid\":true}", HAL_OK, 1, -1, ""},
      {"{\"usbVid\":false}", HAL_OK, 0, -1, ""},
      {"{\"usbVid\":\"not-a-usb-id\"}", HAL_EINVAL, -1, -1,
       "usbVid must be an integer or a USB hexadecimal identifier"},
      {"{\"usbVid\":\"  \"}", HAL_OK, -1, -1, ""},
      {"{\"usbVid\":1.5}", HAL_OK, -1, -1, ""},
      {"{\"usbVid\":1e2}", HAL_OK, -1, -1, ""},
      {"{\"usbVid\":null}", HAL_OK, -1, -1, ""},
      {"{\"usbVid\":\"0x_1\"}", HAL_OK, 1, -1, ""},
      {"{\"usbVid\":\"1_0\"}", HAL_OK, 10, -1, ""},
      {"{\"usbVid\":\"0x\"}", HAL_EINVAL, -1, -1,
       "usbVid must be an integer or a USB hexadecimal identifier"},
      {"{\"usbVid\":\"-0\"}", HAL_OK, 0, -1, ""},
      {"{\"usbVid\":\"+0x1\"}", HAL_OK, 1, -1, ""},
      {"{\"usbVid\":\"-0x1\"}", HAL_EINVAL, -1, -1,
       "usbVid must be in range 0..65535"},
      {"{\"usbVid\":\"0X2E8A\"}", HAL_OK, 0x2E8A, -1, ""},
      {"{\"usbVid\":\"1__0\"}", HAL_EINVAL, -1, -1,
       "usbVid must be an integer or a USB hexadecimal identifier"},
      {"{\"usbVid\":\"10_\"}", HAL_EINVAL, -1, -1,
       "usbVid must be an integer or a USB hexadecimal identifier"},
      {"{\"usbVid\":[1]}", HAL_OK, -1, -1, ""},
      {"{\"usbVid\":\"\\u0661\\u0662\"}", HAL_OK, 12, -1, ""},
      {"{\"usbPid\":-0}", HAL_OK, -1, 0, ""},
      {"{\"usbPid\":\"ffff\"}", HAL_OK, -1, 0xFFFF, ""},
      {"{\"usbPid\":\"10000\"}", HAL_OK, -1, 10000, ""},
      {"{\"usbPid\":\"0x10000\"}", HAL_EINVAL, -1, -1,
       "usbPid must be in range 0..65535"},
      {"{\"usbVid\":99999999999999999999}", HAL_EINVAL, -1, -1,
       "usbVid must be in range 0..65535"},
      {"{\"usbVid\":\"zz\",\"usbVid\":1}", HAL_OK, 1, -1, ""},
      {"{\"usbVid\":\"0009\",\"usbPid\":\"0x000a\"}", HAL_OK, 9, 10, ""},
  };
  static const struct {
    const char *json, *product;
    bool configured;
  } texts[] = {
      {"{\"usbProduct\":\"  Fiesta ECU \\t\"}", "Fiesta ECU", true},
      {"{\"usbProduct\":12}", "12", true},
      {"{\"usbProduct\":true}", "True", true},
      {"{\"usbProduct\":null}", "", false},
      {"{\"usbProduct\":[1,\"a\",null]}", "[1, 'a', None]", true},
      {"{\"usbProduct\":1.0}", "1.0", true},
      {"{\"usbProduct\":{\"a\":\"\\u00e9\"}}", "{'a': '\xc3\xa9'}", true},
      {"{\"usbProduct\":\"\\u3000x\\u3000\"}", "x", true},
      {"{\"usbProduct\":1e400}", "inf", true},
      {"{}", "", false},
      {"{\"usbVid\":0}", "", true},
      {"{\"byIdHint\":\" \"}", "", false},
  };
  jh_serial_expectation_t expected;
  jb_string_t error = {0};
  if (!expect(jh_serial_expectation_init(&expected) == HAL_OK &&
                  jb_string_init(&error, jb_heap_allocator()) == HAL_OK,
              "start an expectation"))
    return;
  for (size_t i = 0; i < COUNTOF(ids); ++i) {
    const hal_status_t status = parse(ids[i].json, &expected, &error);
    const bool ok = status == ids[i].status &&
                    strcmp(jb_string_data(&error), ids[i].error) == 0 &&
                    (status != HAL_OK ||
                     (expected.has_vid == (ids[i].vid >= 0) &&
                      (!expected.has_vid || expected.vid == ids[i].vid) &&
                      expected.has_pid == (ids[i].pid >= 0) &&
                      (!expected.has_pid || expected.pid == ids[i].pid)));
    if (!ok)
      fprintf(stderr, "  %s: status %d error '%s'\n", ids[i].json, (int)status,
              jb_string_data(&error));
    (void)expect(ok, "parse a USB ID as _optional_usb_id()");
  }
  for (size_t i = 0; i < COUNTOF(texts); ++i) {
    const bool parsed = parse(texts[i].json, &expected, &error) == HAL_OK;
    (void)expect(parsed, "parse a text member");
    if (parsed)
      (void)expect_text(jb_string_data(&expected.product), texts[i].product,
                        "str(value).strip() of a member");
    (void)expect(jh_serial_expectation_configured(&expected) ==
                     texts[i].configured,
                 "configured() of an expectation");
  }
  (void)expect(parse("[]", &expected, &error) == HAL_ETYPE &&
                   strcmp(jb_string_data(&error),
                          "--identity-json must contain an object") == 0,
               "reject an identity that is not an object");
  (void)expect(parse("{", &expected, &error) != HAL_OK &&
                   strcmp(jb_string_data(&error), "invalid JSON") == 0,
               "reject invalid identity JSON");
  jh_serial_expectation_destroy(&expected);
  jb_string_destroy(&error);
}

static void test_normalize(void) {
  static const struct {
    const char *text, *normalized;
  } cases[] = {
      {"Router Reset - JaszczurHAL CDC", "routerresetjaszczurhalcdc"},
      {"\xc4\xb0stanbul", "i\xcc\x87stanbul"},
      {"Stra\xc3\x9f"
       "e",
       "stra\xc3\x9f"
       "e"},
      {"\xef\xbc\xa6iesta", "\xef\xbd\x86iesta"},
      {"a_b-c.d", "abcd"},
      {"\xe2\x85\xa7 \xc2\xbd", "\xe2\x85\xb7\xc2\xbd"},
      {"\xc7\x85", "\xc7\x86"},
      {"", ""},
  };
  jb_string_t out = {0};
  if (!expect(jb_string_init(&out, jb_heap_allocator()) == HAL_OK,
              "start a string"))
    return;
  for (size_t i = 0; i < COUNTOF(cases); ++i) {
    const bool ok = jh_identity_normalize(cases[i].text, strlen(cases[i].text),
                                          &out) == HAL_OK;
    (void)expect(ok, "normalize identity text");
    if (ok)
      (void)expect_text(jb_string_data(&out), cases[i].normalized,
                        "normalize_identity_text()");
  }
  (void)expect(jh_identity_normalize("a\xff", 2, &out) == HAL_EPROTO,
               "reject identity text that is not UTF-8");
  jb_string_destroy(&out);
}

/* Windows: comports() records of pyserial, also on other hosts. */
static const jb_serial_port_info_t windows_ports[] = {
    {.device = "com11",
     .serial_number = "FIESTA-B",
     .manufacturer = "Jaszczur",
     .product = "Fiesta ECU - JaszczurHAL CDC",
     .interface = "JaszczurHAL CDC",
     .location = "1-2.3",
     .hwid = "USB VID:PID=2E8A:000A SER=FIESTA-B LOCATION=1-2.3",
     .description = "Fiesta ECU - JaszczurHAL CDC",
     .vid = 0x2E8A,
     .pid = 0x000A,
     .has_vid = true,
     .has_pid = true},
    {.device = "COM3",
     .serial_number = "FIESTA-A",
     .manufacturer = "Jaszczur",
     .product = "Fiesta ECU - JaszczurHAL CDC",
     .interface = "JaszczurHAL CDC",
     .location = "1-2.3",
     .hwid = "USB VID:PID=2E8A:000A SER=FIESTA-A LOCATION=1-2.3",
     .description = "Fiesta ECU - JaszczurHAL CDC",
     .vid = 0x2E8A,
     .pid = 0x000A,
     .has_vid = true,
     .has_pid = true},
    {.device = "\\\\.\\COM20",
     .hwid = "USB VID:PID=2E8A:000A SER= LOCATION=",
     .description = "USB Serial Device",
     .vid = 0x2E8A,
     .pid = 0x000A,
     .has_vid = true,
     .has_pid = true},
    {.device = "//./COM4",
     .serial_number = "PICO-USB-SERIAL",
     .manufacturer = "Microsoft",
     .hwid = "USB VID:PID=2E8A:000A SER=PICO-USB-SERIAL",
     .description = "USB Serial Device (COM4)",
     .bus_description = "Fiesta Adjustometer",
     .vid = 0x2E8A,
     .pid = 0x000A,
     .has_vid = true,
     .has_pid = true},
    {.device = "COM0",
     .description = "bad",
     .vid = 0x2E8A,
     .pid = 0x000A,
     .has_vid = true,
     .has_pid = true},
    {.device = "COM3",
     .serial_number = "FIESTA-C",
     .manufacturer = "Jaszczur",
     .product = "Fiesta ECU - JaszczurHAL CDC",
     .description = "second COM3",
     .vid = 0x2E8A,
     .pid = 0x000A,
     .has_vid = true,
     .has_pid = true},
    {.device = " com5 ",
     .manufacturer = "MICROSOFT",
     .product = "Standard port",
     .description = "Communications Port (COM5)",
     .hwid = "ACPI\\PNP0501\\0"},
    {.device = "LPT1",
     .description = "printer",
     .vid = 0x2E8A,
     .pid = 0x000A,
     .has_vid = true,
     .has_pid = true},
    {.device = "COM007",
     .description = "leading zero",
     .vid = 0x2E8A,
     .pid = 0x000A,
     .has_vid = true,
     .has_pid = true},
    {.device = "COM6",
     .serial_number = "0001",
     .manufacturer = "Micro\xc5\xbf"
                     "oft", /* casefold: "microsoft" */
     .hwid = "USB VID:PID=10C4:EA60 SER=0001",
     .description = "Silicon Labs CP210x",
     .bus_description = "CP2102N USB to UART Bridge Controller",
     .vid = 0x10C4,
     .pid = 0xEA60,
     .has_vid = true,
     .has_pid = true},
};

static const char *const windows_records[] = {
    "COM3|FIESTA-A|Jaszczur|Fiesta ECU - JaszczurHAL CDC|JaszczurHAL CDC|1-2.3|"
    "USB VID:PID=2E8A:000A SER=FIESTA-A LOCATION=1-2.3|"
    "Fiesta ECU - JaszczurHAL CDC||2e8a|000a",
    "COM3|FIESTA-C|Jaszczur|Fiesta ECU - JaszczurHAL CDC||||second COM3||2e8a|"
    "000a",
    "COM4|PICO-USB-SERIAL||Fiesta Adjustometer|||"
    "USB VID:PID=2E8A:000A SER=PICO-USB-SERIAL|USB Serial Device (COM4)|"
    "Fiesta Adjustometer|2e8a|000a",
    "COM5||MICROSOFT|Standard port|||ACPI\\PNP0501\\0|"
    "Communications Port (COM5)||-|-",
    "COM6|0001||CP2102N USB to UART Bridge Controller|||"
    "USB VID:PID=10C4:EA60 SER=0001|Silicon Labs CP210x|"
    "CP2102N USB to UART Bridge Controller|10c4|ea60",
    "COM11|FIESTA-B|Jaszczur|Fiesta ECU - JaszczurHAL CDC|JaszczurHAL "
    "CDC|1-2.3|"
    "USB VID:PID=2E8A:000A SER=FIESTA-B LOCATION=1-2.3|"
    "Fiesta ECU - JaszczurHAL CDC||2e8a|000a",
    "COM20||||||USB VID:PID=2E8A:000A SER= LOCATION=|USB Serial Device||2e8a|"
    "000a",
};

#define E1_JSON                                                                \
  "\"usbManufacturer\":\"Jaszczur\",\"usbProduct\":\"Fiesta ECU\","            \
  "\"usbVid\":\"0x2e8a\",\"usbPid\":\"000a\""

/* match_serial_identity() of each Windows record, in list order. */
static const struct {
  const char *json;
  bool configured;
  const char *lines[COUNTOF(windows_records)];
  size_t verified;
} windows_matches[] = {
    {"{" E1_JSON ",\"byIdHint\":\"Jaszczur_Fiesta_ECU\"}",
     true,
     {"verified 145 manufacturer,product,vid,pid,byIdHint|| matched "
      "manufacturer, product, vid, pid, byIdHint",
      "verified 145 manufacturer,product,vid,pid,byIdHint|| matched "
      "manufacturer, product, vid, pid, byIdHint",
      "mismatch 60 vid,pid|manufacturer|product mismatched product",
      "mismatch 0 |vid,pid|manufacturer,product mismatched manufacturer, "
      "product",
      "mismatch 0 |manufacturer|product,vid,pid mismatched product, vid, pid",
      "verified 145 manufacturer,product,vid,pid,byIdHint|| matched "
      "manufacturer, product, vid, pid, byIdHint",
      "missing-metadata 60 vid,pid|manufacturer,product| missing "
      "manufacturer, product"},
     3},
    {"{" E1_JSON ",\"byIdHint\":\"Jaszczur_Fiesta_ECU\","
     "\"usbSerialNumber\":\"FIESTA-A\"}",
     true,
     {"verified 245 manufacturer,product,serialNumber,vid,pid,byIdHint|| "
      "matched manufacturer, product, serialNumber, vid, pid, byIdHint",
      "mismatch 145 manufacturer,product,vid,pid,byIdHint||serialNumber "
      "mismatched serialNumber",
      "mismatch 60 vid,pid|manufacturer|product,serialNumber mismatched "
      "product, serialNumber",
      "mismatch 0 |serialNumber,vid,pid|manufacturer,product mismatched "
      "manufacturer, product",
      "mismatch 0 |manufacturer|product,serialNumber,vid,pid mismatched "
      "product, serialNumber, vid, pid",
      "mismatch 145 manufacturer,product,vid,pid,byIdHint||serialNumber "
      "mismatched serialNumber",
      "missing-metadata 60 vid,pid|manufacturer,product,serialNumber| missing "
      "manufacturer, product, serialNumber"},
     1},
    {"{\"usbManufacturer\":\"Jaszczur\",\"usbProduct\":\"Fiesta "
     "Adjustometer\",\"usbVid\":\"0x2e8a\",\"usbPid\":\"0x000a\"}",
     true,
     {"mismatch 85 manufacturer,vid,pid||product mismatched product",
      "mismatch 85 manufacturer,vid,pid||product mismatched product",
      "verified 100 product,vid,pid|manufacturer| matched product, vid, pid",
      "mismatch 0 |vid,pid|manufacturer,product mismatched manufacturer, "
      "product",
      "mismatch 0 |manufacturer|product,vid,pid mismatched product, vid, pid",
      "mismatch 85 manufacturer,vid,pid||product mismatched product",
      "missing-metadata 60 vid,pid|manufacturer,product| missing "
      "manufacturer, product"},
     1},
    {"{\"usbManufacturer\":\"Jaszczur\",\"usbProduct\":\"Fiesta "
     "Adjustometer\"}",
     true,
     {"mismatch 25 manufacturer||product mismatched product",
      "mismatch 25 manufacturer||product mismatched product",
      "missing-metadata 40 product|manufacturer| missing manufacturer",
      "mismatch 0 ||manufacturer,product mismatched manufacturer, product",
      "mismatch 0 |manufacturer|product mismatched product",
      "mismatch 25 manufacturer||product mismatched product",
      "missing-metadata 0 |manufacturer,product| missing manufacturer, "
      "product"},
     0},
    {"{\"usbVid\":4292,\"usbPid\":\"ea60\"}",
     true,
     {"mismatch 0 ||vid,pid mismatched vid, pid",
      "mismatch 0 ||vid,pid mismatched vid, pid",
      "mismatch 0 ||vid,pid mismatched vid, pid",
      "missing-metadata 0 |vid,pid| missing vid, pid",
      "verified 60 vid,pid|| matched vid, pid",
      "mismatch 0 ||vid,pid mismatched vid, pid",
      "mismatch 0 ||vid,pid mismatched vid, pid"},
     1},
    {"{\"byIdHint\":\"CP2102N\"}",
     true,
     {"mismatch 0 ||byIdHint mismatched byIdHint",
      "mismatch 0 ||byIdHint mismatched byIdHint",
      "mismatch 0 ||byIdHint mismatched byIdHint",
      "mismatch 0 ||byIdHint mismatched byIdHint",
      "verified 20 byIdHint|| matched byIdHint",
      "mismatch 0 ||byIdHint mismatched byIdHint",
      "mismatch 0 ||byIdHint mismatched byIdHint"},
     1},
    {"{\"byIdHint\":\"nothing\"}",
     true,
     {"mismatch 0 ||byIdHint mismatched byIdHint",
      "mismatch 0 ||byIdHint mismatched byIdHint",
      "mismatch 0 ||byIdHint mismatched byIdHint",
      "mismatch 0 ||byIdHint mismatched byIdHint",
      "mismatch 0 ||byIdHint mismatched byIdHint",
      "mismatch 0 ||byIdHint mismatched byIdHint",
      "mismatch 0 ||byIdHint mismatched byIdHint"},
     0},
    {"{}",
     false,
     {"not-configured 0 || no USB identity configured",
      "not-configured 0 || no USB identity configured",
      "not-configured 0 || no USB identity configured",
      "not-configured 0 || no USB identity configured",
      "not-configured 0 || no USB identity configured",
      "not-configured 0 || no USB identity configured",
      "not-configured 0 || no USB identity configured"},
     0},
    {"{" E1_JSON ",\"usbSerialNumber\":\"NOT-CONNECTED\"}",
     true,
     {"mismatch 125 manufacturer,product,vid,pid||serialNumber mismatched "
      "serialNumber",
      "mismatch 125 manufacturer,product,vid,pid||serialNumber mismatched "
      "serialNumber",
      "mismatch 60 vid,pid|manufacturer|product,serialNumber mismatched "
      "product, serialNumber",
      "mismatch 0 |serialNumber,vid,pid|manufacturer,product mismatched "
      "manufacturer, product",
      "mismatch 0 |manufacturer|product,serialNumber,vid,pid mismatched "
      "product, serialNumber, vid, pid",
      "mismatch 125 manufacturer,product,vid,pid||serialNumber mismatched "
      "serialNumber",
      "missing-metadata 60 vid,pid|manufacturer,product,serialNumber| missing "
      "manufacturer, product, serialNumber"},
     0},
    {"{\"usbInterface\":\"jaszczurhal cdc\",\"usbLocation\":\"1-2.3\","
     "\"usbVid\":true}",
     true,
     {"mismatch 25 interface,location||vid mismatched vid",
      "mismatch 0 |interface,location|vid mismatched vid",
      "mismatch 0 |interface,location|vid mismatched vid",
      "missing-metadata 0 |interface,location,vid| missing interface, "
      "location, vid",
      "mismatch 0 |interface,location|vid mismatched vid",
      "mismatch 25 interface,location||vid mismatched vid",
      "mismatch 0 |interface,location|vid mismatched vid"},
     0},
    {"{\"byIdHint\":\"  -- \",\"usbProduct\":\" \"}",
     true,
     {"mismatch 0 ||byIdHint mismatched byIdHint",
      "mismatch 0 ||byIdHint mismatched byIdHint",
      "mismatch 0 ||byIdHint mismatched byIdHint",
      "mismatch 0 ||byIdHint mismatched byIdHint",
      "mismatch 0 ||byIdHint mismatched byIdHint",
      "mismatch 0 ||byIdHint mismatched byIdHint",
      "mismatch 0 ||byIdHint mismatched byIdHint"},
     0},
};

/* Records of the port selection scenarios of the former Python monitor tests
 * and the Windows exception. */
static const jb_serial_port_info_t extra_ports[] = {
    {.device = "COM1",
     .manufacturer = "Jaszczur",
     .product = "Router Reset - JaszczurHAL CDC",
     .interface = "JaszczurHAL CDC",
     .description = "Router Reset - JaszczurHAL CDC",
     .hwid = "USB VID:PID=2E8A:000A LOCATION=/dev/ttyACM0",
     .vid = 0x2E8A,
     .pid = 0x000A,
     .has_vid = true,
     .has_pid = true},
    {.device = "COM15",
     .manufacturer = "Jaszczur",
     .product = "Different Device",
     .interface = "JaszczurHAL CDC",
     .description = "Different Device",
     .hwid = "USB VID:PID=2E8A:000A LOCATION=/dev/ttyACM2",
     .vid = 0x2E8A,
     .pid = 0x000A,
     .has_vid = true,
     .has_pid = true},
    {.device = "COM9"},
    {.device = "COM10",
     .manufacturer = "Jaszczur",
     .product = "Fiesta ECU",
     .vid = 0x2E8A,
     .pid = 0x0009,
     .has_vid = true,
     .has_pid = true},
    {.device = "COM2",
     .manufacturer = "Jaszczur",
     .product = "Fiesta Adjustometer",
     .vid = 0x2E8A,
     .pid = 0x000A,
     .has_vid = true,
     .has_pid = true},
    {.device = "COM12",
     .vid = 0x10C4,
     .pid = 0xEA60,
     .has_vid = true,
     .has_pid = true},
    {.device = "COM13",
     .vid = 0x0483,
     .pid = 0x5740,
     .has_vid = true,
     .has_pid = true},
    {.device = "COM14",
     .vid = 0x303A,
     .pid = 0x1001,
     .has_vid = true,
     .has_pid = true},
};

static bool token_match(const jh_serial_record_t *record,
                        const char *const *tokens, size_t count,
                        const jh_serial_expectation_t *expected) {
  jb_vector_t list = {0};
  bool matches = false;
  bool ok = jh_list_init(&list) == HAL_OK;
  for (size_t i = 0; ok && i < count; ++i)
    ok = jh_list_push(&list, jh_span(tokens[i])) == HAL_OK;
  ok = ok &&
       jh_serial_matches_identity(record, &list, expected, &matches) == HAL_OK;
  (void)expect(ok, "match identity tokens");
  jh_list_destroy(&list);
  return matches;
}

static void test_windows(void) {
  const jh_serial_source_t source = {JH_SERIAL_WINDOWS, NULL, NULL,
                                     fixture_visit};
  jb_vector_t records = {0};
  char line[LINE_MAX_BYTES];
  if (!expect(jh_serial_records_init(&records) == HAL_OK, "start records") ||
      !list_ports(&source, windows_ports, COUNTOF(windows_ports), &records)) {
    jh_serial_records_destroy(&records);
    return;
  }
  if (expect(jb_vector_size(&records) == COUNTOF(windows_records),
             "list COMn ports only")) {
    for (size_t i = 0; i < COUNTOF(windows_records); ++i) {
      const jh_serial_record_t *record = jb_vector_const_at(&records, i);
      record_line(record, line, sizeof line);
      (void)expect_text(line, windows_records[i],
                        "a Windows record of WindowsPlatformAdapter");
      (void)expect(record->platform == JH_SERIAL_WINDOWS &&
                       jb_vector_size(&record->aliases) == 0,
                   "Windows records have no aliases");
    }
  }

  static const struct {
    const char *port;
    size_t index;
  } finds[] = {{"com3", 0},      {"\\\\.\\COM11", 5}, {"COM99", SIZE_MAX},
               {"COM4", 2},      {"", SIZE_MAX},      {"cOm20", 6},
               {" //./com6 ", 4}};
  for (size_t i = 0; i < COUNTOF(finds); ++i) {
    size_t index = 0;
    bool exists = true;
    (void)expect(jh_serial_find(&source, &records, finds[i].port, &index) ==
                         HAL_OK &&
                     index == finds[i].index,
                 "serial_port_record() of a Windows port");
    (void)expect(jh_serial_exists(&source, &records, finds[i].port, &exists) ==
                         HAL_OK &&
                     exists == (finds[i].index != SIZE_MAX),
                 "serial_port_exists() of a Windows port");
  }

  static const struct {
    const char *port, *normalized;
    bool candidate;
  } names[] = {
      {"com11", "COM11", true},
      {"\\\\.\\COM20", "COM20", true},
      {"//./COM31", "COM31", true},
      {" COM7\t", "COM7", true},
      {"COM0", "COM0", false},
      {"COM01", "COM01", false},
      {"LPT1", "LPT1", false},
      {"/dev/ttyACM0", "\\dev\\ttyACM0", false},
      {"\\\\?\\COM3", "\\\\?\\COM3", false},
      {"COM1a", "COM1a", false},
      {"Com 3", "Com 3", false},
      {"COM", "COM", false},
      {"\\\\.\\", "\\\\.\\", false},
      {"\xe3\x80\x80"
       "com42\xc2\xa0",
       "COM42", true},
  };
  jb_string_t text = {0};
  if (expect(jb_string_init(&text, jb_heap_allocator()) == HAL_OK,
             "start a string")) {
    for (size_t i = 0; i < COUNTOF(names); ++i) {
      if (expect(jh_serial_normalize_com(names[i].port, &text) == HAL_OK,
                 "normalize a COM name"))
        (void)expect_text(jb_string_data(&text), names[i].normalized,
                          "normalize_com_port()");
      if (expect(jh_serial_resolve(&source, names[i].port, &text) == HAL_OK,
                 "resolve a COM name"))
        (void)expect_text(jb_string_data(&text), names[i].normalized,
                          "resolve_serial_port() on Windows");
      (void)expect(jh_serial_is_candidate(&source, names[i].port) ==
                       names[i].candidate,
                   "is_serial_candidate() on Windows");
      if (expect(jh_serial_open_name(&source, names[i].port, &text) == HAL_OK,
                 "name a COM port to open"))
        (void)expect_text(jb_string_data(&text), names[i].normalized,
                          "open the COM name pyserial opens");
    }
  }
  jb_string_destroy(&text);

  jh_serial_expectation_t expected;
  jb_string_t error = {0};
  if (expect(jh_serial_expectation_init(&expected) == HAL_OK &&
                 jb_string_init(&error, jb_heap_allocator()) == HAL_OK,
             "start an expectation")) {
    for (size_t e = 0; e < COUNTOF(windows_matches); ++e) {
      if (!expect(parse(windows_matches[e].json, &expected, &error) == HAL_OK,
                  "parse a fixture identity"))
        continue;
      (void)expect(jh_serial_expectation_configured(&expected) ==
                       windows_matches[e].configured,
                   "configured() of a fixture identity");
      size_t verified = 0;
      for (size_t i = 0;
           i < jb_vector_size(&records) && i < COUNTOF(windows_records); ++i) {
        const jh_serial_record_t *record = jb_vector_const_at(&records, i);
        match_line(record, &expected, line, sizeof line);
        if (!expect_text(line, windows_matches[e].lines[i],
                         "match_serial_identity() of a Windows record"))
          fprintf(stderr, "  identity %s, record %zu\n",
                  windows_matches[e].json, i);
        bool matches = false;
        (void)expect(jh_serial_matches_identity(record, NULL, &expected,
                                                &matches) == HAL_OK,
                     "match a configured identity");
        verified += matches;
      }
      /* Zero, one and several verified ports: identity-not-found, a
       * selection and identity-ambiguous of find_port(). */
      (void)expect(!windows_matches[e].configured ||
                       verified == windows_matches[e].verified,
                   "count the verified ports of an identity");
    }
  }
  jh_serial_expectation_destroy(&expected);
  jb_string_destroy(&error);
  jh_serial_records_destroy(&records);

  /* A failing enumeration leaves no records. */
  const jh_serial_source_t failing = {JH_SERIAL_WINDOWS, NULL, NULL,
                                      failing_visit};
  if (expect(jh_serial_records_init(&records) == HAL_OK, "start records")) {
    (void)list_ports(&source, windows_ports, 2, &records);
    (void)expect(jh_serial_list(&failing, &records) == HAL_EIO &&
                     jb_vector_size(&records) == 0,
                 "report a failing enumeration without records");
  }
  jh_serial_records_destroy(&records);
}

static void test_upload_selection(void) {
  /* COM1 has only the bus product. The Windows exception permits it, but
   * its weaker match must follow COM10 and COM2. The tied names sort as
   * text; enumerating the ports instead gives numeric COM order. */
  static const jb_serial_port_info_t ports[] = {
      {.device = "COM2",
       .manufacturer = "Maker",
       .product = "Board",
       .vid = 2,
       .pid = 3,
       .has_vid = true,
       .has_pid = true},
      {.device = "COM1",
       .manufacturer = "Microsoft",
       .bus_description = "Board",
       .vid = 2,
       .pid = 3,
       .has_vid = true,
       .has_pid = true},
      {.device = "COM10",
       .manufacturer = "Maker",
       .product = "Board",
       .vid = 2,
       .pid = 3,
       .has_vid = true,
       .has_pid = true},
      {.device = "COM3", .product = "Other"},
      {.device = "COM4"}};
  const jh_serial_source_t source = {JH_SERIAL_WINDOWS, NULL, NULL,
                                     fixture_visit};
  const char identity[] = "{\"usbManufacturer\":\"Maker\",\"usbProduct\":"
                          "\"Board\",\"usbVid\":2,\"usbPid\":3}";
  jb_vector_t records = {0}, choices = {0};
  jb_string_t text = {0}, error = {0};
  jh_serial_expectation_t expected = {0};
  if (!expect(jh_serial_records_init(&records) == HAL_OK &&
                  jb_string_init(&text, jb_heap_allocator()) == HAL_OK &&
                  jb_string_init(&error, jb_heap_allocator()) == HAL_OK &&
                  jh_serial_expectation_init(&expected) == HAL_OK &&
                  parse(identity, &expected, &error) == HAL_OK &&
                  list_ports(&source, ports, COUNTOF(ports), &records),
              "start serial upload selection"))
    goto done;
  if (expect(jh_serial_choices(&records, &expected, true, &choices) == HAL_OK &&
                 jb_vector_size(&choices) == 3,
             "rank only verified ports")) {
    static const char *const order[] = {"COM10", "COM2", "COM1"};
    for (size_t i = 0; i < COUNTOF(order); ++i) {
      const jh_serial_choice_t *choice = jb_vector_const_at(&choices, i);
      (void)expect_text(jb_string_data(&choice->record->device), order[i],
                        "verified order by score and name");
    }
  }
  jh_serial_choices_destroy(&choices);
  /* Linux port names may carry any UTF-8 suffix. Two different spellings
   * of the same folded name retain their original listing order. */
  jh_serial_record_t *first = jb_vector_at(&records, 1);
  jh_serial_record_t *second = jb_vector_at(&records, 4);
  const char first_name[] = "/dev/ttyACMStra\xc3\x9f"
                            "e";
  const char second_name[] = "/dev/ttyACMSTRASSE";
  if (expect(first && second &&
                 jb_string_assign(&first->device, first_name,
                                  sizeof first_name - 1) == HAL_OK &&
                 jb_string_assign(&second->device, second_name,
                                  sizeof second_name - 1) == HAL_OK &&
                 jh_serial_choices(&records, &expected, true, &choices) ==
                     HAL_OK &&
                 jb_vector_size(&choices) == 3,
             "rank casefold-equivalent device names")) {
    const jh_serial_choice_t *a = jb_vector_const_at(&choices, 0);
    const jh_serial_choice_t *b = jb_vector_const_at(&choices, 1);
    (void)expect(a->record == first && b->record == second,
                 "preserve order at equal Unicode keys");
  }
  static const struct {
    const char *port;
    bool check_identity, require_available;
    jh_serial_decision_t decision;
    const char *resolved;
  } checks[] = {{"//./com2", true, true, JH_PORT_ACCEPTED, "COM2"},
                {"com3", true, true, JH_PORT_UNVERIFIED, "COM3"},
                {"com4", true, false, JH_PORT_UNVERIFIED, "COM4"},
                {"COM9", true, false, JH_PORT_UNKNOWN, "COM9"},
                {"COM3", false, true, JH_PORT_ACCEPTED, "COM3"},
                {"com9", false, true, JH_PORT_UNAVAILABLE, "COM9"},
                {"com9", false, false, JH_PORT_ACCEPTED, "COM9"}};
  for (size_t i = 0; i < COUNTOF(checks); ++i) {
    size_t index = SIZE_MAX;
    jh_serial_match_t match = {0};
    jh_serial_decision_t decision;
    if (expect(jh_serial_check(&source, checks[i].port,
                               checks[i].check_identity ? &expected : NULL,
                               checks[i].require_available, &text, &records,
                               &index, &match, &decision) == HAL_OK,
               "check selected upload port")) {
      (void)expect(decision == checks[i].decision,
                   "identity and availability decide upload");
      (void)expect_text(jb_string_data(&text), checks[i].resolved,
                        "use the checked port name for upload");
    }
  }
  fixture_ports(NULL, 0);
  size_t index = SIZE_MAX;
  jh_serial_match_t match = {0};
  jh_serial_decision_t decision = JH_PORT_UNKNOWN;
  (void)expect(
      jh_serial_check(&source, "COM3", NULL, true, &text, &records, &index,
                      &match, &decision) == HAL_OK &&
          decision == JH_PORT_UNAVAILABLE,
      "refresh Windows availability after disconnect without an identity");
done:
  jh_serial_expectation_destroy(&expected);
  jb_string_destroy(&error);
  jb_string_destroy(&text);
  jh_serial_choices_destroy(&choices);
  jh_serial_records_destroy(&records);
}

static void test_selection(void) {
  const jh_serial_source_t source = {JH_SERIAL_WINDOWS, NULL, NULL,
                                     fixture_visit};
  jb_vector_t records = {0};
  if (!expect(jh_serial_records_init(&records) == HAL_OK, "start records") ||
      !list_ports(&source, extra_ports, COUNTOF(extra_ports), &records)) {
    jh_serial_records_destroy(&records);
    return;
  }
  const jh_serial_record_t *replacement = find(&source, &records, "COM1");
  const jh_serial_record_t *unrelated = find(&source, &records, "COM15");
  jh_serial_record_t *empty =
      (jh_serial_record_t *)find(&source, &records, "COM9");
  const jh_serial_record_t *ecu = find(&source, &records, "COM10");
  const jh_serial_record_t *adjustometer = find(&source, &records, "COM2");
  if (!expect(replacement && unrelated && empty && ecu && adjustometer,
              "find the selection records")) {
    jh_serial_records_destroy(&records);
    return;
  }
  jh_serial_expectation_t none;
  (void)jh_serial_expectation_init(&none);
  static const char *const tokens[] = {"routerreset", "jaszczurrouterreset"};
  static const char *const location[] = {"", "acm2"};
  static const char *const interface[] = {"jaszczurhalcdc"};
  const struct {
    const jh_serial_record_t *record;
    bool tokens, none, location, interface;
  } token_cases[] = {{replacement, true, false, false, true},
                     {unrelated, false, false, true, true},
                     {empty, false, false, false, false}};
  for (size_t i = 0; i < COUNTOF(token_cases); ++i) {
    const jh_serial_record_t *record = token_cases[i].record;
    (void)expect(
        token_match(record, tokens, COUNTOF(tokens), &none) ==
                token_cases[i].tokens &&
            token_match(record, NULL, 0, NULL) == token_cases[i].none &&
            token_match(record, location, COUNTOF(location), &none) ==
                token_cases[i].location &&
            token_match(record, interface, COUNTOF(interface), &none) ==
                token_cases[i].interface,
        "port_matches_identity() with identity tokens");
  }
  jh_serial_expectation_destroy(&none);

  /* A saved port of another board: the ECU identity rejects the
   * Adjustometer, so following the identity leaves it. */
  static const char ecu_json[] =
      "{\"usbVid\":\"2e8a\",\"usbPid\":\"0009\",\"usbManufacturer\":"
      "\"Jaszczur\",\"usbProduct\":\"Fiesta ECU\"}";
  expect_match(ecu, ecu_json,
               "verified 125 manufacturer,product,vid,pid|| matched "
               "manufacturer, product, vid, pid",
               "the ECU matches its identity");
  expect_match(adjustometer, ecu_json,
               "mismatch 55 manufacturer,vid||product,pid mismatched product, "
               "pid",
               "a saved Adjustometer port fails the ECU identity");

  /* USB-UART bridges and native CDC devices of other vendors. */
  static const struct {
    const char *port, *json;
  } bridges[] = {
      {"COM12", "{\"usbVid\":4292,\"usbPid\":60000}"},
      {"COM13", "{\"usbVid\":\"0483\",\"usbPid\":\"5740\"}"},
      {"COM14", "{\"usbVid\":\"0x303a\",\"usbPid\":\"0x1001\"}"},
  };
  for (size_t i = 0; i < COUNTOF(bridges); ++i) {
    const jh_serial_record_t *bridge = find(&source, &records, bridges[i].port);
    if (!expect(bridge != NULL, "find a bridge record"))
      continue;
    expect_match(bridge, bridges[i].json,
                 "verified 60 vid,pid|| matched vid, pid",
                 "a bridge matches its VID and PID");
    expect_match(adjustometer, bridges[i].json,
                 "mismatch 0 ||vid,pid mismatched vid, pid",
                 "an RP board fails a bridge identity");
  }

  /* A target without USB metadata, also with only a by-id link name. */
  static const char e1[] = "{" E1_JSON ",\"byIdHint\":\"Jaszczur_Fiesta_ECU\"}";
  empty->platform = JH_SERIAL_LINUX;
  expect_match(empty, e1,
               "missing-metadata 0 |manufacturer,product,vid,pid| missing "
               "manufacturer, product, vid, pid",
               "a target without metadata misses the identity");
  expect_match(empty, "{\"byIdHint\":\"CP2102N\"}",
               "missing-metadata 0 |byIdHint| missing byIdHint",
               "a hint without any haystack is missing");
  if (expect(jh_list_push(&empty->aliases, jh_span("usb-outside")) == HAL_OK,
             "add an alias")) {
    expect_match(empty, "{\"byIdHint\":\"nothing\"}",
                 "mismatch 0 ||byIdHint mismatched byIdHint",
                 "a by-id name is a haystack of the hint");
    expect_match(empty, e1,
                 "missing-metadata 0 |manufacturer,product,vid,pid| missing "
                 "manufacturer, product, vid, pid",
                 "a by-id name does not replace required metadata");
  }
  jh_serial_records_destroy(&records);

  /* The Windows exception holds only for an exact product on Windows. */
  if (!expect(jh_serial_records_init(&records) == HAL_OK, "start records") ||
      !list_ports(&source, windows_ports, COUNTOF(windows_ports), &records)) {
    jh_serial_records_destroy(&records);
    return;
  }
  jh_serial_record_t *pnp =
      (jh_serial_record_t *)find(&source, &records, "COM4");
  static const char pnp_json[] =
      "{\"usbManufacturer\":\"Jaszczur\",\"usbProduct\":\"Fiesta "
      "Adjustometer\",\"usbVid\":\"0x2e8a\",\"usbPid\":\"0x000a\"}";
  if (expect(pnp != NULL, "find the Plug and Play record")) {
    pnp->platform = JH_SERIAL_LINUX;
    expect_match(pnp, pnp_json,
                 "missing-metadata 100 product,vid,pid|manufacturer| missing "
                 "manufacturer",
                 "the Windows exception does not apply to Linux");
    pnp->platform = JH_SERIAL_WINDOWS;
    static const char clone[] = "Fiesta Adjustometer Clone";
    if (expect(jb_string_assign(&pnp->product, clone, strlen(clone)) == HAL_OK,
               "rename a product"))
      expect_match(pnp, pnp_json,
                   "missing-metadata 100 product,vid,pid|manufacturer| "
                   "missing manufacturer",
                   "the Windows exception needs the exact product");
  }
  jh_serial_records_destroy(&records);
}

static void test_linux_names(void) {
  const jh_serial_source_t source = {JH_SERIAL_LINUX, "/fixture/dev",
                                     "/fixture/sys", fixture_visit};
  static const struct {
    const char *device;
    bool candidate;
  } cases[] = {{"/fixture/dev/ttyACM0", true},
               {"/fixture/dev/ttyUSB12", true},
               {"/fixture/dev/ttyACM", true},
               {"/fixture/dev/ttyS0", false},
               {"/fixture/devttyACM0", false},
               {"/fixture/dev/serial/by-id/usb-x", false},
               {"/fixture/dev/ttyacm0", false},
               {"COM3", false},
               {"", false}};
  for (size_t i = 0; i < COUNTOF(cases); ++i)
    (void)expect(jh_serial_is_candidate(&source, cases[i].device) ==
                     cases[i].candidate,
                 "is_serial_candidate() on Linux");
  /* pyserial opens a relative port against the working directory. */
  jb_string_t text = {0}, cwd = {0}, wanted = {0};
  jh_failure_t failure;
  jh_failure_init(&failure);
  if (expect(jb_string_init(&text, jb_heap_allocator()) == HAL_OK &&
                 jb_string_init(&cwd, jb_heap_allocator()) == HAL_OK &&
                 jb_string_init(&wanted, jb_heap_allocator()) == HAL_OK &&
                 jh_working_directory(&cwd, &failure) == HAL_OK,
             "start the open names")) {
    static const char *const kept[] = {"/fixture/dev/ttyACM0", "/x/../tty", ""};
    for (size_t i = 0; i < COUNTOF(kept); ++i)
      if (expect(jh_serial_open_name(&source, kept[i], &text) == HAL_OK,
                 "name an absolute port to open"))
        (void)expect_text(jb_string_data(&text), kept[i],
                          "open an absolute port as given");
    const char *data = jb_string_data(&cwd);
    const size_t length = jb_string_size(&cwd);
    if (expect(jb_string_assign(&wanted, data, length) == HAL_OK &&
                   (data[length - 1] == '/' ||
                    jh_append(&wanted, "/") == HAL_OK) &&
                   jh_append(&wanted, "./a/../fixture-tty") == HAL_OK &&
                   jh_serial_open_name(&source, "./a/../fixture-tty", &text) ==
                       HAL_OK,
               "name a relative port to open"))
      (void)expect_text(jb_string_data(&text), jb_string_data(&wanted),
                        "open a relative port below the working directory");
  }
  jh_failure_destroy(&failure);
  jb_string_destroy(&text);
  jb_string_destroy(&cwd);
  jb_string_destroy(&wanted);
  (void)expect(
      jh_serial_platform(&source) == JH_SERIAL_LINUX &&
          strcmp(jh_serial_platform_name(JH_SERIAL_LINUX), "linux") == 0 &&
          strcmp(jh_serial_platform_name(JH_SERIAL_WINDOWS), "windows") == 0,
      "name the platforms");
#ifdef _WIN32
  (void)expect(jh_serial_platform(NULL) == JH_SERIAL_WINDOWS,
               "select the host platform");
#else
  (void)expect(jh_serial_platform(NULL) == JH_SERIAL_LINUX,
               "select the host platform");
#endif
}

#ifndef _WIN32
static char root[2048];

static const char *at(const char *relative, char *out, size_t size) {
  const int written = snprintf(out, size, "%s/%s", root, relative);
  return written > 0 && (size_t)written < size ? out : "";
}

static bool make_dir(const char *relative) {
  char path[4096];
  return jb_fs_mkdir(at(relative, path, sizeof path), true) == HAL_OK;
}

static bool write_text(const char *relative, const char *text) {
  char path[4096];
  bool changed = false;
  return jb_file_write_atomic(at(relative, path, sizeof path), text,
                              strlen(text), false, &changed) == HAL_OK;
}

static bool make_link(const char *relative, const char *target) {
  char path[4096];
  return symlink(target, at(relative, path, sizeof path)) == 0;
}

/* /dev, /dev/serial/by-id and /sys of three USB devices, a deep sysfs device,
 * ports without metadata and links that list no port. Links are relative and
 * stay inside the fixture. */
static bool make_linux_tree(void) {
  static const char *const dirs[] = {
      "dev/serial/by-id",
      "dev/pts",
      "extra",
      "sys/class/tty/ttyACM0",
      "sys/class/tty/ttyACM1",
      "sys/class/tty/ttyUSB0",
      "sys/devices/pci0/usb1/1-2/1-2:1.0",
      "sys/devices/pci0/usb1/1-3/1-3:1.0/ttyUSB0",
      "sys/devices/pci0/usb1/1-3/1-3:1.0/manufacturer",
      "sys/devices/d1/d2/d3/d4/d5/d6/d7/d8/d9",
  };
  static const struct {
    const char *path, *text;
  } files[] = {
      {"dev/ttyACM0", ""},
      {"dev/ttyACM1", ""},
      {"dev/ttyUSB0", ""},
      {"dev/ttyUSB1", ""},
      {"dev/ttyS0", ""},
      {"dev/console", ""},
      {"dev/pts/tty5", ""},
      {"extra/ttyUSB7", ""},
      {"sys/devices/pci0/usb1/1-2/1-2:1.0/interface", "JaszczurHAL CDC\n"},
      {"sys/devices/pci0/usb1/1-2/manufacturer", "Jaszczur\n"},
      {"sys/devices/pci0/usb1/1-2/product", "Router Reset - JaszczurHAL CDC\n"},
      {"sys/devices/pci0/usb1/1-2/serial", "E66138935F\n"},
      {"sys/devices/pci0/usb1/1-2/idVendor", "2e8a\n"},
      {"sys/devices/pci0/usb1/1-2/idProduct", "000a\n"},
      {"sys/devices/pci0/usb1/manufacturer", "Linux xhci-hcd\n"},
      {"sys/devices/pci0/usb1/product", "xHCI Host Controller\n"},
      {"sys/devices/pci0/usb1/serial", "0000:00:14.0\n"},
      {"sys/devices/pci0/usb1/idVendor", "1d6b\n"},
      {"sys/devices/pci0/usb1/idProduct", "0002\n"},
      {"sys/devices/pci0/usb1/1-3/1-3:1.0/ttyUSB0/product", " \t\n"},
      {"sys/devices/pci0/usb1/1-3/1-3:1.0/interface", "FT232R \xff UART\r\n"},
      {"sys/devices/pci0/usb1/1-3/manufacturer", "FTDI\n"},
      {"sys/devices/pci0/usb1/1-3/product", "FT232R USB UART\n"},
      {"sys/devices/pci0/usb1/1-3/serial", "A10KXYZ\n"},
      {"sys/devices/pci0/usb1/1-3/idVendor", "zzzz\n"},
      {"sys/devices/pci0/usb1/1-3/idProduct", "+0x_6001\n"},
      {"sys/devices/d1/d2/product", "Deep\n"},
      {"sys/devices/d1/idVendor", "1234\n"},
      {"sys/devices/d1/manufacturer", "Unreached\n"},
  };
  static const struct {
    const char *path, *target;
  } links[] = {
      {"dev/ttyACM9", "missing"},
      {"dev/serial/by-id/usb-Jaszczur_Router_Reset_E66-if02", "../../ttyACM0"},
      {"dev/serial/by-id/usb-Jaszczur_Router_Reset_E66-if00", "../../ttyACM0"},
      {"dev/serial/by-id/usb-FTDI_FT232R-if00-port0", "../../ttyUSB0"},
      {"dev/serial/by-id/usb-loop", "usb-loop"},
      {"dev/serial/by-id/usb-serial-console", "../../ttyS0"},
      {"dev/serial/by-id/usb-console", "../../console"},
      {"dev/serial/by-id/usb-pts", "../../pts/tty5"},
      {"dev/serial/by-id/usb-dangling", "../../ttyACM7"},
      {"dev/serial/by-id/usb-outside", "../../../extra/ttyUSB7"},
      {"sys/class/tty/ttyACM0/device",
       "../../../devices/pci0/usb1/1-2/1-2:1.0"},
      {"sys/class/tty/ttyUSB0/device",
       "../../../devices/pci0/usb1/1-3/1-3:1.0/ttyUSB0"},
      {"sys/class/tty/ttyACM1/device",
       "../../../devices/d1/d2/d3/d4/d5/d6/d7/d8/d9"},
  };
  bool ok = true;
  for (size_t i = 0; ok && i < COUNTOF(dirs); ++i)
    ok = make_dir(dirs[i]);
  for (size_t i = 0; ok && i < COUNTOF(files); ++i)
    ok = write_text(files[i].path, files[i].text);
  for (size_t i = 0; ok && i < COUNTOF(links); ++i)
    ok = make_link(links[i].path, links[i].target);
  return ok;
}

static void test_linux_tree(const char *parent) {
  jb_temp_dir_t *temporary = NULL;
  size_t required = 0;
  if (!expect(jb_temp_dir_create(parent, &temporary) == HAL_OK &&
                  jb_fs_realpath(jb_temp_dir_path(temporary), root, sizeof root,
                                 &required) == HAL_OK,
              "create the Linux fixture root")) {
    (void)jb_temp_dir_remove(&temporary);
    return;
  }
  if (!expect(make_linux_tree(), "write the Linux fixture tree")) {
    (void)jb_temp_dir_remove(&temporary);
    return;
  }
  char dev[2200], sys[2200], acm0[2200], usb0[2200], ttys0[2200];
  (void)at("dev", dev, sizeof dev);
  (void)at("sys", sys, sizeof sys);
  (void)at("dev/ttyACM0", acm0, sizeof acm0);
  (void)at("dev/ttyUSB0", usb0, sizeof usb0);
  (void)at("dev/ttyS0", ttys0, sizeof ttys0);
  /* comports(): a stale duplicate, a port with some fields, a bridge
   * without IDs and a port that is no candidate. */
  const jb_serial_port_info_t ports[] = {
      {.device = acm0, .description = "stale", .manufacturer = "stale"},
      {.device = acm0,
       .description = "Router Reset - JaszczurHAL CDC",
       .hwid = "USB VID:PID=2E8A:000A SER=E66138935F LOCATION=1-2:1.0",
       .manufacturer = "Jaszczur comports",
       .interface = "",
       .location = "1-2:1.0",
       .vid = 0x2E8A,
       .pid = 0x000A,
       .has_vid = true,
       .has_pid = true},
      {.device = usb0,
       .description = "FT232R USB UART",
       .hwid = "USB VID:PID=0403:6001 SER=A10KXYZ"},
      {.device = ttys0, .description = "ttyS0", .hwid = "PNP0501"},
  };
  const jh_serial_source_t source = {JH_SERIAL_LINUX, dev, sys, fixture_visit};
  jb_vector_t records = {0};
  if (!expect(jh_serial_records_init(&records) == HAL_OK, "start records") ||
      !list_ports(&source, ports, COUNTOF(ports), &records)) {
    jh_serial_records_destroy(&records);
    (void)jb_temp_dir_remove(&temporary);
    return;
  }
  const struct {
    const char *device, *rest, *aliases;
  } wanted[] = {
      {"dev/ttyACM0",
       "|E66138935F|Jaszczur comports|Router Reset - JaszczurHAL CDC|"
       "JaszczurHAL CDC|1-2:1.0|"
       "USB VID:PID=2E8A:000A SER=E66138935F LOCATION=1-2:1.0|"
       "Router Reset - JaszczurHAL CDC|"
       "JaszczurHAL CDC Jaszczur Router Reset - JaszczurHAL CDC E66138935F "
       "2e8a 1-2 000a|2e8a|000a",
       "usb-Jaszczur_Router_Reset_E66-if00,usb-Jaszczur_Router_Reset_E66-if02"},
      {"dev/ttyACM1", "|||Deep|||||Deep|-|-", ""},
      {"dev/ttyUSB0",
       "|A10KXYZ|FTDI|FT232R USB UART|FT232R \xef\xbf\xbd UART|1-3|"
       "USB VID:PID=0403:6001 SER=A10KXYZ|FT232R USB UART|"
       "FT232R \xef\xbf\xbd UART FTDI FT232R USB UART A10KXYZ zzzz 1-3 "
       "+0x_6001|-|6001",
       "usb-FTDI_FT232R-if00-port0"},
      {"dev/ttyUSB1", "|||||||||-|-", ""},
      {"extra/ttyUSB7", "|||||||||-|-", "usb-outside"},
  };
  char line[LINE_MAX_BYTES], want[LINE_MAX_BYTES], path[2200];
  if (expect(jb_vector_size(&records) == COUNTOF(wanted),
             "list the Linux candidates")) {
    for (size_t i = 0; i < COUNTOF(wanted); ++i) {
      const jh_serial_record_t *record = jb_vector_const_at(&records, i);
      record_line(record, line, sizeof line);
      (void)snprintf(want, sizeof want, "%s%s",
                     at(wanted[i].device, path, sizeof path), wanted[i].rest);
      (void)expect_text(line, want, "a Linux record of LinuxPlatformAdapter");
      aliases_line(record, line, sizeof line);
      (void)expect_text(line, wanted[i].aliases, "by-id aliases of a record");
      (void)expect(record->platform == JH_SERIAL_LINUX,
                   "Linux records name their platform");
    }
  }

  /* resolve_serial_port(), serial_port_record() and serial_port_exists(). */
  char by_id[2200], outside[2200], extra[2200], dangling[2200], acm1[2200],
      console[2200], pts[2200];
  (void)at("dev/serial/by-id/usb-Jaszczur_Router_Reset_E66-if02", by_id,
           sizeof by_id);
  (void)at("dev/serial/by-id/usb-outside", outside, sizeof outside);
  (void)at("extra/ttyUSB7", extra, sizeof extra);
  (void)at("dev/ttyACM9", dangling, sizeof dangling);
  (void)at("dev/ttyACM1", acm1, sizeof acm1);
  (void)at("dev/serial/by-id/usb-console", console, sizeof console);
  (void)at("dev/serial/by-id/usb-pts", pts, sizeof pts);
  const struct {
    const char *port, *resolved;
    size_t index;
    bool exists;
  } ports_cases[] = {
      {by_id, acm0, 0, true},
      {acm0, acm0, 0, true},
      {"usb-FTDI_FT232R-if00-port0", usb0, 2, true},
      {outside, outside, SIZE_MAX, true},
      {extra, extra, 4, true},
      {dangling, dangling, SIZE_MAX, false},
      {acm1, acm1, 1, true},
      /* Only a tty directly in /dev resolves to its real path. */
      {console, console, SIZE_MAX, true},
      {pts, pts, SIZE_MAX, true},
      {"", "", SIZE_MAX, false},
      {"~jh-no-such-user-5d1c/x", "~jh-no-such-user-5d1c/x", SIZE_MAX, false},
  };
  jb_string_t text = {0};
  if (expect(jb_string_init(&text, jb_heap_allocator()) == HAL_OK,
             "start a string")) {
    for (size_t i = 0; i < COUNTOF(ports_cases); ++i) {
      size_t index = 0;
      bool exists = !ports_cases[i].exists;
      if (expect(jh_serial_resolve(&source, ports_cases[i].port, &text) ==
                     HAL_OK,
                 "resolve a Linux port"))
        (void)expect_text(jb_string_data(&text), ports_cases[i].resolved,
                          "resolve_serial_port() on Linux");
      (void)expect(jh_serial_find(&source, &records, ports_cases[i].port,
                                  &index) == HAL_OK &&
                       index == ports_cases[i].index,
                   "serial_port_record() on Linux");
      (void)expect(jh_serial_exists(&source, &records, ports_cases[i].port,
                                    &exists) == HAL_OK &&
                       exists == ports_cases[i].exists,
                   "serial_port_exists() on Linux");
    }
  }
  jb_string_destroy(&text);

  /* Identity of Linux records: a hint through a by-id name, a bridge whose
   * invalid idVendor is missing, a port without metadata. */
  if (jb_vector_size(&records) == COUNTOF(wanted)) {
    expect_match(jb_vector_const_at(&records, 0),
                 "{\"byIdHint\":\"Router_Reset_E66\"}",
                 "verified 20 byIdHint|| matched byIdHint",
                 "a by-id name satisfies the hint");
    expect_match(jb_vector_const_at(&records, 0),
                 "{\"usbVid\":\"2e8a\",\"usbPid\":\"000a\",\"usbSerialNumber\":"
                 "\"e661-3893-5f\",\"usbLocation\":\"1-2\"}",
                 "verified 170 serialNumber,location,vid,pid|| matched "
                 "serialNumber, location, vid, pid",
                 "normalized metadata match as substrings");
    expect_match(jb_vector_const_at(&records, 2),
                 "{\"usbVid\":\"0403\",\"usbPid\":\"6001\"}",
                 "missing-metadata 30 pid|vid| missing vid",
                 "an invalid idVendor leaves the VID missing");
    expect_match(jb_vector_const_at(&records, 3),
                 "{" E1_JSON ",\"byIdHint\":\"Jaszczur_Fiesta_ECU\"}",
                 "missing-metadata 0 |manufacturer,product,vid,pid| missing "
                 "manufacturer, product, vid, pid",
                 "a port without metadata misses the identity");
    expect_match(jb_vector_const_at(&records, 4), "{\"byIdHint\":\"nothing\"}",
                 "mismatch 0 ||byIdHint mismatched byIdHint",
                 "a by-id name outside /dev is a haystack");
  }
  jh_serial_records_destroy(&records);

  /* glob() matches no name that is not UTF-8 and ignores a directory it
   * cannot read: the candidates stay. */
  char bad[2200], bad_link[2200], by_id_dir[2200];
  (void)at("dev/bad\xff", bad, sizeof bad);
  (void)at("dev/serial/by-id/usb-bad\xff", bad_link, sizeof bad_link);
  (void)at("dev/serial/by-id", by_id_dir, sizeof by_id_dir);
  FILE *file = fopen(bad, "wb");
  if (expect(file != NULL && fclose(file) == 0 &&
                 symlink("../../ttyUSB1", bad_link) == 0 &&
                 jh_serial_records_init(&records) == HAL_OK,
             "add names that are not UTF-8")) {
    (void)expect(list_ports(&source, ports, COUNTOF(ports), &records) &&
                     jb_vector_size(&records) == COUNTOF(wanted),
                 "skip names that are not UTF-8");
    jh_serial_records_destroy(&records);
    (void)expect(chmod(by_id_dir, 0) == 0 &&
                     jh_serial_records_init(&records) == HAL_OK &&
                     list_ports(&source, ports, COUNTOF(ports), &records) &&
                     chmod(by_id_dir, 0755) == 0,
                 "ignore a by-id directory that cannot be read");
  }
  jh_serial_records_destroy(&records);
  (void)unlink(bad);
  (void)unlink(bad_link);

  /* Missing trees list nothing. */
  char missing[2200];
  const jh_serial_source_t empty = {JH_SERIAL_LINUX,
                                    at("missing/dev", missing, sizeof missing),
                                    sys, fixture_visit};
  if (expect(jh_serial_records_init(&records) == HAL_OK, "start records")) {
    (void)expect(list_ports(&empty, ports, COUNTOF(ports), &records) &&
                     jb_vector_size(&records) == 0,
                 "a missing /dev has no candidates");
    const jh_serial_source_t failing = {JH_SERIAL_LINUX, dev, sys,
                                        failing_visit};
    (void)expect(jh_serial_list(&failing, &records) == HAL_EIO,
                 "report a failing enumeration on Linux");
  }
  jh_serial_records_destroy(&records);
#ifdef __linux__
  /* A saved port can be a TTY, a pseudo-terminal slave or a link to one. */
  char tty_link[2200];
  (void)at("tty-link", tty_link, sizeof tty_link);
  const int master = posix_openpt(O_RDWR | O_NOCTTY);
  const char *terminal =
      master >= 0 && grantpt(master) == 0 && unlockpt(master) == 0
          ? ptsname(master)
          : NULL;
  const struct {
    const char *port;
    jh_serial_decision_t decision;
  } available[] = {
      {acm0, JH_PORT_UNAVAILABLE},        {dev, JH_PORT_UNAVAILABLE},
      {dangling, JH_PORT_UNAVAILABLE},    {"/dev/null", JH_PORT_UNAVAILABLE},
      {"/dev/ptmx", JH_PORT_UNAVAILABLE}, {"/dev/tty", JH_PORT_ACCEPTED},
      {tty_link, JH_PORT_ACCEPTED},       {"usb-test-pty", JH_PORT_ACCEPTED},
      {terminal, JH_PORT_ACCEPTED}};
  jb_string_t resolved = {0};
  char pty_alias[2200];
  (void)at("dev/serial/by-id/usb-test-pty", pty_alias, sizeof pty_alias);
  if (expect(terminal != NULL && symlink(terminal, tty_link) == 0 &&
                 symlink(terminal, pty_alias) == 0 &&
                 jb_string_init(&resolved, jb_heap_allocator()) == HAL_OK &&
                 jh_serial_records_init(&records) == HAL_OK,
             "make a link to a device and a pseudo-terminal")) {
    for (size_t i = 0; i < COUNTOF(available); ++i) {
      size_t index = 0;
      jh_serial_match_t match = {0};
      jh_serial_decision_t decision = JH_PORT_UNKNOWN;
      (void)expect(jh_serial_check(&source, available[i].port, NULL, true,
                                   &resolved, &records, &index, &match,
                                   &decision) == HAL_OK &&
                       decision == available[i].decision,
                   available[i].port);
    }
    const char *alias = "usb-test-pty";
    (void)expect(jb_string_assign(&resolved, alias, strlen(alias)) == HAL_OK &&
                     jh_serial_resolve(&source, jb_string_data(&resolved),
                                       &resolved) == HAL_OK &&
                     strcmp(jb_string_data(&resolved), terminal) == 0,
                 "resolve the bare alias in place");
    if (expect(jb_string_assign(&resolved, alias, strlen(alias)) == HAL_OK &&
                   jh_serial_open_name(&source, jb_string_data(&resolved),
                                       &resolved) == HAL_OK,
               "get the path to open for a listed alias")) {
      int slave = open(jb_string_data(&resolved), O_RDWR | O_NOCTTY);
      (void)expect(slave >= 0 && isatty(slave),
                   "open the pseudo-terminal by its bare alias");
      if (slave >= 0)
        (void)close(slave);
    }
  }
  jh_serial_records_destroy(&records);
  jb_string_destroy(&resolved);
  if (master >= 0)
    (void)close(master);
#endif
  (void)expect(jb_temp_dir_remove(&temporary) == HAL_OK,
               "remove the Linux fixture");
}
#endif

int main(int argc, char **argv) {
  if (argc != 2)
    return 2;
  test_parse();
  test_normalize();
  test_windows();
  test_selection();
  test_upload_selection();
  test_linux_names();
#ifndef _WIN32
  test_linux_tree(argv[1]);
#else
  (void)argv;
#endif
  return expect_exit_status();
}
