/* The persistent serial monitor of jh monitor:
 * port selection (the scenarios of the former Python monitor tests), waiting,
 * the preferred port, port owners, lock policies, readline() and the Linux
 * terminal loop. Usage: jh_monitor_core_test <work directory> <jh> */
#ifndef _WIN32
#define _XOPEN_SOURCE 700 /* fork, kill, symlink, posix_openpt */
#endif
#include "jh_failure.h"
#include "jh_json_file.h"
#include "jh_monitor.h"
#include "jh_process_support.h"
#include "jh_test_support.h"
#include <jb/file.h>
#include <jb/filesystem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#endif

#define YELLOW "\033[1;33m"
#define NC "\033[0m"

static const jh_serial_source_t windows = {JH_SERIAL_WINDOWS, NULL, NULL,
                                           fixture_visit};

#define PICO(device_, serial_, description_)                                   \
  {                                                                            \
    .device = device_, .description = description_,                            \
    .manufacturer = "Jaszczur", .bus_description = description_,               \
    .hwid = "USB VID:PID=2E8A:000A SER=" serial_ " LOCATION=1-1",              \
    .serial_number = serial_, .vid = 0x2E8A, .pid = 0x000A, .has_vid = true,   \
    .has_pid = true                                                            \
  }

static const jb_serial_port_info_t replacement =
    PICO("COM1", "R1", "Router Reset - JaszczurHAL CDC");
static const jb_serial_port_info_t second_match =
    PICO("COM4", "R2", "Router Reset - JaszczurHAL CDC");
static const jb_serial_port_info_t unrelated =
    PICO("COM2", "U1", "Different Device");

/* find_port() over ports with tokens or expected; wanted_port "" is None. */
static void find_case(const char *name, const jb_serial_port_info_t *ports,
                      size_t count, jh_monitor_mode_t mode,
                      const char *preferred, bool tokens, bool follow,
                      const jh_serial_expectation_t *expected,
                      const char *wanted_port, const char *wanted_reason) {
  fixture_ports(ports, count);
  jb_vector_t token_list = {0};
  jb_string_t port = {0}, reason = {0};
  if (!expect(jh_list_init(&token_list) == HAL_OK &&
                  jb_string_init(&port, jb_heap_allocator()) == HAL_OK &&
                  jb_string_init(&reason, jb_heap_allocator()) == HAL_OK,
              "start a find case"))
    return;
  if (tokens) {
    (void)jh_list_push(&token_list, jh_span("routerreset"));
    (void)jh_list_push(&token_list, jh_span("jaszczurrouterreset"));
  }
  const jh_monitor_selection_t selection = {mode,     preferred, &token_list,
                                            expected, follow,    false};
  char label[256];
  (void)snprintf(label, sizeof label, "%s: status", name);
  if (expect(jh_monitor_find_port(&windows, &selection, &port, &reason) ==
                 HAL_OK,
             label)) {
    (void)snprintf(label, sizeof label, "%s: port", name);
    (void)expect_text(jb_string_data(&port), wanted_port, label);
    (void)snprintf(label, sizeof label, "%s: reason", name);
    (void)expect_text(jb_string_data(&reason), wanted_reason, label);
  }
  jh_list_destroy(&token_list);
  jb_string_destroy(&port);
  jb_string_destroy(&reason);
}

#define FIND(name, ports, ...)                                                 \
  find_case(name, ports, COUNTOF(ports), __VA_ARGS__)

static void test_names(void) {
  jh_monitor_mode_t mode = JH_MONITOR_ANY;
  jh_monitor_policy_t policy = JH_MONITOR_WAIT;
  static const char *const modes[] = {"pico", "probe", "esp", "any"};
  for (size_t i = 0; i < COUNTOF(modes); ++i)
    (void)expect(jh_monitor_mode_parse(modes[i], &mode) &&
                     strcmp(jh_monitor_mode_name(mode), modes[i]) == 0,
                 "mode names round trip");
  static const char *const policies[] = {"wait", "replace-own", "replace-any"};
  for (size_t i = 0; i < COUNTOF(policies); ++i)
    (void)expect(jh_monitor_policy_parse(policies[i], &policy) &&
                     strcmp(jh_monitor_policy_name(policy), policies[i]) == 0,
                 "policy names round trip");
  (void)expect(!jh_monitor_mode_parse("Pico", &mode) &&
                   !jh_monitor_mode_parse("", &mode) &&
                   !jh_monitor_policy_parse("replace", &policy),
               "argparse choices are exact");
}

static void test_port_text(void) {
  static const struct {
    uint16_t vid, pid;
    bool has_vid, has_pid;
    const char *description, *text;
  } cases[] = {
      {0x2E8A, 0x000C, true, true, "Probe", "COM5[probe|2e8a:000c|Probe]"},
      {0x2E8A, 0x0004, true, true, "Probe", "COM5[probe|2e8a:0004|Probe]"},
      {0x2E8A, 0x000A, true, true, "Pico", "COM5[pico|2e8a:000a|Pico]"},
      {0x2E8A, 0xF00F, true, true, "Pico", "COM5[pico|2e8a:f00f|Pico]"},
      {0x303A, 0x1001, true, true, "ESP", "COM5[esp|303a:1001|ESP]"},
      {0x0483, 0x374E, true, true, "ST", "COM5[other|0483:374e|ST]"},
      {0x2E8A, 0, true, false, "Half", "COM5[other|?:????|Half]"},
      {0x303A, 0x1001, true, true, NULL, "COM5[esp|303a:1001|no-description]"},
      {0, 0, false, false, "n/a", "COM5[other|?:????|n/a]"}};
  for (size_t i = 0; i < COUNTOF(cases); ++i) {
    const jb_serial_port_info_t port = {.device = "COM5",
                                        .description = cases[i].description,
                                        .vid = cases[i].vid,
                                        .pid = cases[i].pid,
                                        .has_vid = cases[i].has_vid,
                                        .has_pid = cases[i].has_pid};
    fixture_ports(&port, 1);
    jb_vector_t records = {0};
    jb_string_t text = {0};
    if (expect(jh_serial_records_init(&records) == HAL_OK &&
                   jb_string_init(&text, jb_heap_allocator()) == HAL_OK &&
                   jh_serial_list(&windows, &records) == HAL_OK &&
                   jb_vector_size(&records) == 1 &&
                   jh_monitor_port_text(jb_vector_const_at(&records, 0),
                                        &text) == HAL_OK,
               "format a port"))
      (void)expect_text(jb_string_data(&text), cases[i].text,
                        "format_port_info()");
    jh_serial_records_destroy(&records);
    jb_string_destroy(&text);
  }
}

static void test_find(void) {
  static const char old[] = "COM30";
  /* Automatic, as standard C allows no other object in a static
   * initializer. */
  const jb_serial_port_info_t one[] = {replacement};
  const jb_serial_port_info_t two[] = {replacement, second_match};
  const jb_serial_port_info_t mixed[] = {unrelated, replacement};
  const jb_serial_port_info_t alone[] = {unrelated};
  static const jb_serial_port_info_t none[] = {{.device = "LPT1"}};
  const char *verified = "verified-identity:COM1[pico|2e8a:000a|Router Reset "
                         "- JaszczurHAL CDC]";
  FIND("missing preferred follows", one, JH_MONITOR_PICO, old, true, true, NULL,
       "COM1", verified);
  FIND("missing preferred pinned", one, JH_MONITOR_PICO, old, true, false, NULL,
       "", "preferred-missing:COM30");
  FIND("two matches", two, JH_MONITOR_PICO, old, true, true, NULL, "",
       "identity-ambiguous");
  /* Following an identity without a port never opens the first Pico. */
  FIND("no port, match among others", mixed, JH_MONITOR_PICO, "", true, true,
       NULL, "COM1", verified);
  FIND("no port, no match", alone, JH_MONITOR_PICO, "", true, true, NULL, "",
       "identity-not-found");
  FIND("no port, ambiguous", two, JH_MONITOR_PICO, "", true, true, NULL, "",
       "identity-ambiguous");
  FIND("no port, no ports", none, JH_MONITOR_PICO, "", true, true, NULL, "",
       "identity-not-found");
  FIND("missing preferred, unrelated only", alone, JH_MONITOR_PICO, old, true,
       true, NULL, "", "preferred-missing:COM30");
  const jb_serial_port_info_t old_present[] = {
      PICO("COM30", "R9", "Router Reset - JaszczurHAL CDC"), unrelated};
  FIND("preferred verified", old_present, JH_MONITOR_PICO, old, true, true,
       NULL, "COM30", "preferred:COM30");
  /* A port name can survive while its device changes after reconnection. */
  FIND("preferred changed, match elsewhere", mixed, JH_MONITOR_PICO, "COM2",
       true, true, NULL, "COM1", verified);
  FIND("preferred changed, no match", alone, JH_MONITOR_PICO, "COM2", true,
       true, NULL, "", "preferred-unverified:COM2");
  FIND("pinned keeps its port", alone, JH_MONITOR_PICO, "com2", true, false,
       NULL, "com2", "preferred:com2");
  /* Without tokens or identity, following matches nothing. */
  FIND("follow without tokens", mixed, JH_MONITOR_PICO, "", false, true, NULL,
       "", "identity-not-found");

  /* Project identities also select bridges and non-RP CDC devices. */
  static const struct {
    uint16_t vid, pid;
  } ids[] = {{0x10C4, 0xEA60}, {0x0483, 0x5740}, {0x303A, 0x1001}};
  for (size_t i = 0; i < COUNTOF(ids); ++i) {
    const jb_serial_port_info_t bridge[] = {unrelated,
                                            {.device = "COM12",
                                             .vid = ids[i].vid,
                                             .pid = ids[i].pid,
                                             .has_vid = true,
                                             .has_pid = true}};
    jh_serial_expectation_t expected;
    (void)jh_serial_expectation_init(&expected);
    expected.vid = ids[i].vid;
    expected.pid = ids[i].pid;
    expected.has_vid = expected.has_pid = true;
    char reason[96];
    (void)snprintf(reason, sizeof reason,
                   "verified-identity:COM12[%s|%04x:%04x|no-description]",
                   ids[i].vid == 0x303A ? "esp" : "other", ids[i].vid,
                   ids[i].pid);
    FIND("bridge identity", bridge, JH_MONITOR_PICO, "", false, true, &expected,
         "COM12", reason);
    jh_serial_expectation_destroy(&expected);
  }

  static const jb_serial_port_info_t fiesta[] = {
      {.device = "COM2",
       .manufacturer = "Jaszczur",
       .bus_description = "Fiesta Adjustometer",
       .vid = 0x2E8A,
       .pid = 0x000A,
       .has_vid = true,
       .has_pid = true},
      {.device = "COM10",
       .manufacturer = "Jaszczur",
       .bus_description = "Fiesta ECU",
       .vid = 0x2E8A,
       .pid = 0x0009,
       .has_vid = true,
       .has_pid = true}};
  jh_serial_expectation_t ecu;
  jb_string_t error = {0};
  (void)jb_string_init(&error, jb_heap_allocator());
  static const char ecu_json[] = "{\"usbVid\":\"0x2e8a\",\"usbPid\":9,"
                                 "\"usbManufacturer\":\"Jaszczur\","
                                 "\"usbProduct\":\"Fiesta ECU\"}";
  if (expect(jh_serial_expectation_init(&ecu) == HAL_OK &&
                 jh_serial_expectation_parse(ecu_json, strlen(ecu_json), &ecu,
                                             &error) == HAL_OK,
             "parse the ECU identity")) {
    FIND("ECU among Fiesta devices", fiesta, JH_MONITOR_PICO, "", false, true,
         &ecu, "COM10",
         "verified-identity:COM10[pico|2e8a:0009|no-description]");
    find_case("ECU missing", fiesta, 1, JH_MONITOR_PICO, "", false, true, &ecu,
              "", "identity-not-found");
    /* A configured identity wins over tokens, as in Python. */
    FIND("identity before tokens", two, JH_MONITOR_PICO, "", true, true, &ecu,
         "", "identity-not-found");
  }
  jh_serial_expectation_destroy(&ecu);
  jb_string_destroy(&error);

  static const jb_serial_port_info_t classes[] = {{.device = "COM3",
                                                   .description = "ST",
                                                   .vid = 0x0483,
                                                   .pid = 0x374E,
                                                   .has_vid = true,
                                                   .has_pid = true},
                                                  {.device = "COM7",
                                                   .description = "ESP",
                                                   .vid = 0x303A,
                                                   .pid = 0x1001,
                                                   .has_vid = true,
                                                   .has_pid = true},
                                                  {.device = "COM8",
                                                   .description = "Probe",
                                                   .vid = 0x2E8A,
                                                   .pid = 0x000C,
                                                   .has_vid = true,
                                                   .has_pid = true},
                                                  {.device = "COM9",
                                                   .description = "Pico",
                                                   .vid = 0x2E8A,
                                                   .pid = 0x000A,
                                                   .has_vid = true,
                                                   .has_pid = true}};
  FIND("mode pico", classes, JH_MONITOR_PICO, "", false, false, NULL, "COM9",
       "COM9[pico|2e8a:000a|Pico]");
  FIND("mode probe", classes, JH_MONITOR_PROBE, "", false, false, NULL, "COM8",
       "COM8[probe|2e8a:000c|Probe]");
  FIND("mode esp", classes, JH_MONITOR_ESP, "", false, false, NULL, "COM7",
       "COM7[esp|303a:1001|ESP]");
  FIND("mode any", classes, JH_MONITOR_ANY, "", false, false, NULL, "COM3",
       "COM3[other|0483:374e|ST]");
  find_case("mode without a port", classes, 1, JH_MONITOR_PICO, "", false,
            false, NULL, "", "not-found");
}

/* Fixture trees below the work directory. */
static char root[2048];

static const char *at(const char *relative, char *out, size_t size) {
  (void)snprintf(out, size, "%s/%s", root, relative);
  return out;
}

static bool make_dir(const char *relative) {
  char path[2304];
  return jb_fs_mkdir(at(relative, path, sizeof path), true) == HAL_OK;
}

static bool write_text(const char *relative, const char *text) {
  char path[2304];
  bool changed = false;
  return jb_file_write_atomic(at(relative, path, sizeof path), text,
                              strlen(text), false, &changed) == HAL_OK;
}

static hal_status_t failing_visit(jb_serial_port_fn visit, void *context) {
  (void)visit;
  (void)context;
  return HAL_EIO;
}

/* find_port() lists only where Python lists: a preferred Linux port without
 * --follow-identity needs no listing, so a failing listing leaves it alone.
 * A preferred setting cut at a NUL names no port. */
static void test_find_listing(void) {
  char dev[2304], port[2304], missing[2304], wanted[2560];
  (void)at("lazy/dev", dev, sizeof dev);
  (void)at("lazy/dev/fixture-tty", port, sizeof port);
  (void)at("lazy/dev/missing", missing, sizeof missing);
  jb_string_t found = {0}, reason = {0};
  if (!expect(make_dir("lazy/dev") && write_text("lazy/dev/fixture-tty", "") &&
                  jb_string_init(&found, jb_heap_allocator()) == HAL_OK &&
                  jb_string_init(&reason, jb_heap_allocator()) == HAL_OK,
              "make the listing tree"))
    return;
  const jh_serial_source_t source = {JH_SERIAL_LINUX, dev, dev, failing_visit};
  jh_monitor_selection_t selection = {JH_MONITOR_ANY, port,  NULL,
                                      NULL,           false, false};
  (void)snprintf(wanted, sizeof wanted, "preferred:%s", port);
  if (expect(jh_monitor_find_port(&source, &selection, &found, &reason) ==
                 HAL_OK,
             "a preferred port needs no listing")) {
    (void)expect_text(jb_string_data(&found), port, "the preferred port");
    (void)expect_text(jb_string_data(&reason), wanted, "its reason");
  }
  selection.preferred_cut = true;
  (void)snprintf(wanted, sizeof wanted, "preferred-missing:%s", port);
  if (expect(jh_monitor_find_port(&source, &selection, &found, &reason) ==
                 HAL_OK,
             "a preferred setting cut at a NUL")) {
    (void)expect_text(jb_string_data(&found), "", "names no port");
    (void)expect_text(jb_string_data(&reason), wanted, "and is missing");
  }
  selection.preferred_cut = false;
  selection.preferred = missing;
  (void)snprintf(wanted, sizeof wanted, "preferred-missing:%s", missing);
  if (expect(jh_monitor_find_port(&source, &selection, &found, &reason) ==
                 HAL_OK,
             "a missing preferred port needs no listing"))
    (void)expect_text(jb_string_data(&reason), wanted, "its reason");
  selection.preferred = port;
  selection.follow_identity = true;
  (void)expect(jh_monitor_find_port(&source, &selection, &found, &reason) ==
                       HAL_EIO &&
                   jb_string_size(&found) == 0,
               "--follow-identity lists the ports");
  selection.preferred = "";
  selection.follow_identity = false;
  (void)expect(jh_monitor_find_port(&source, &selection, &found, &reason) ==
                   HAL_EIO,
               "the scan by mode lists the ports");
  /* Windows lists the ports for serial_port_exists(); a cut port is none of
   * them either. */
  static const jb_serial_port_info_t ports[] = {
      PICO("COM1", "R1", "Router Reset - JaszczurHAL CDC")};
  fixture_ports(ports, COUNTOF(ports));
  selection.preferred = "COM1";
  selection.preferred_cut = true;
  if (expect(jh_monitor_find_port(&windows, &selection, &found, &reason) ==
                 HAL_OK,
             "a Windows preferred setting cut at a NUL")) {
    (void)expect_text(jb_string_data(&found), "", "names no Windows port");
    (void)expect_text(jb_string_data(&reason), "preferred-missing:COM1",
                      "and the Windows port is missing");
  }
  jb_string_destroy(&found);
  jb_string_destroy(&reason);
}

static void test_waiting(void) {
  static const jb_serial_port_info_t ports[] = {{.device = "COM3",
                                                 .description = "ST",
                                                 .vid = 0x0483,
                                                 .pid = 0x374E,
                                                 .has_vid = true,
                                                 .has_pid = true},
                                                {.device = "COM10",
                                                 .description = "Pico",
                                                 .vid = 0x2E8A,
                                                 .pid = 0x000A,
                                                 .has_vid = true,
                                                 .has_pid = true}};
  jb_string_t text = {0};
  if (!expect(jb_string_init(&text, jb_heap_allocator()) == HAL_OK,
              "start the waiting text"))
    return;
  fixture_ports(ports, COUNTOF(ports));
  if (expect(jh_monitor_waiting_ports(&windows, &text) == HAL_OK,
             "waiting ports"))
    (void)expect_text(jb_string_data(&text),
                      " (COM3[other|0483:374e|ST], COM10[pico|2e8a:000a|Pico])",
                      "waiting suffix of listed ports");
  fixture_ports(NULL, 0);
  if (expect(jh_monitor_waiting_ports(&windows, &text) == HAL_OK,
             "waiting without ports"))
    (void)expect_text(jb_string_data(&text), "",
                      "Windows falls back to no candidates");
  bool exists = true;
  (void)expect(jh_monitor_port_exists(&windows, "COM3", &exists) == HAL_OK &&
                   !exists,
               "a Windows port exists only among the records");
  fixture_ports(ports, COUNTOF(ports));
  (void)expect(jh_monitor_port_exists(&windows, "\\\\.\\com10", &exists) ==
                       HAL_OK &&
                   exists,
               "a normalized Windows port exists");
#ifndef _WIN32
  /* Linux falls back to the ttyACM* and ttyUSB* entries, existing or not. */
  char dev[2304], sys[2304], path[2304];
  if (expect(make_dir("wait/dev") && make_dir("wait/sys"), "make /dev")) {
    (void)at("wait/dev", dev, sizeof dev);
    (void)at("wait/sys", sys, sizeof sys);
    const jh_serial_source_t linux_source = {JH_SERIAL_LINUX, dev, sys,
                                             fixture_visit};
    fixture_ports(NULL, 0);
    (void)expect(
        symlink("missing", at("wait/dev/ttyUSB1", path, sizeof path)) == 0 &&
            symlink("missing", at("wait/dev/ttyACM9", path, sizeof path)) ==
                0 &&
            write_text("wait/dev/ttyS0", ""),
        "make dangling tty links");
    char wanted[4800];
    (void)snprintf(wanted, sizeof wanted, " (%s/ttyACM9, %s/ttyUSB1)", dev,
                   dev);
    if (expect(jh_monitor_waiting_ports(&linux_source, &text) == HAL_OK,
               "Linux waiting ports"))
      (void)expect_text(jb_string_data(&text), wanted,
                        "Linux fallback candidates");
    (void)expect(jh_monitor_port_exists(&linux_source, path, &exists) ==
                         HAL_OK &&
                     !exists,
                 "a dangling Linux port does not exist");
    (void)expect(write_text("wait/dev/ttyACM9.real", "") &&
                     jb_fs_remove(path, false) == HAL_OK &&
                     symlink("ttyACM9.real", path) == 0 &&
                     jh_monitor_port_exists(&linux_source, path, &exists) ==
                         HAL_OK &&
                     exists,
                 "a Linux port exists through its link");
  }
#endif
  jb_string_destroy(&text);
}

static void preferred_case(const char *port, const char *project,
                           const char *wanted, const char *description) {
  jb_string_t out = {0};
  if (expect(jb_string_init(&out, jb_heap_allocator()) == HAL_OK &&
                 jh_monitor_preferred_port(port, project, &out) == HAL_OK,
             description))
    (void)expect_text(jb_string_data(&out), wanted, description);
  jb_string_destroy(&out);
}

static void test_preferred(void) {
  char project[2304];
  (void)at("project", project, sizeof project);
  if (!expect(make_dir("project/.vscode"), "make the project"))
    return;
  preferred_case("COM20", project, "COM20", "the command line port wins");
  preferred_case("", NULL, "", "no project, no port");
  preferred_case("", project, "", "no settings");
  (void)write_text("project/.vscode/settings.json",
                   "{\"jaszczurhal.uploadPort\": \"COM3\", "
                   "\"serial.port\": \"COM4\"}");
  preferred_case("", project, "COM3", "settings.json");
  (void)write_text("project/.vscode/jaszczurhal.local.json",
                   "{\"uploadPort\": \" \\u00a0COM11\\t\"}");
  preferred_case("", project, "COM11", "the local port wins, stripped");
  preferred_case(" ", project, " ", "a blank command line port is kept");
  (void)write_text("project/.vscode/jaszczurhal.local.json",
                   "{\"uploadPort\": 5, \"uploadPort\": \"  \"}");
  preferred_case("", project, "COM3", "a blank local port falls through");
  (void)write_text("project/.vscode/jaszczurhal.local.json", "[\"COM11\"]");
  preferred_case("", project, "COM3", "a local list is no object");
  (void)write_text("project/.vscode/jaszczurhal.local.json",
                   "{\"uploadPort\": \"COM11\",}");
  preferred_case("", project, "COM3", "invalid local JSON");
  (void)write_text("project/.vscode/settings.json",
                   "{\"jaszczurhal.uploadPort\": null, "
                   "\"persistentSerialMonitor.port\": \"\", "
                   "\"serial.port\": \"/dev/ttyACM4\"}");
  preferred_case("", project, "/dev/ttyACM4", "the settings keys in order");
  (void)write_text("project/.vscode/settings.json",
                   "{\"persistentSerialMonitor.port\": \"COM8\", "
                   "\"serial.port\": \"COM9\"}");
  preferred_case("", project, "COM8", "the monitor setting before serial");
  (void)write_text(
      "project/.vscode/settings.json",
      "{\"jaszczurhal.uploadPort\": 5, \"serial.port\": \"COM9\"}");
  preferred_case("", project, "COM9", "a number is no port");
  (void)write_text("project/.vscode/settings.json",
                   "// comment\n{\"serial.port\": \"COM9\"}");
  preferred_case("", project, "", "json.loads() refuses comments");
  (void)write_text("project/.vscode/settings.json",
                   "\xef\xbb\xbf{\"serial.port\": \"COM9\"}");
  preferred_case("", project, "", "json.loads() refuses a BOM");
  (void)write_text("project/.vscode/settings.json",
                   "{\"serial.port\": \"COM\xff\"}");
  preferred_case("", project, "", "text that is not UTF-8");
  /* str keeps a NUL; the monitor then finds no port of that name. */
  (void)write_text("project/.vscode/settings.json",
                   "{\"serial.port\": \"/dev/pts/0\\u0000-unused\"}");
  jb_string_t whole = {0};
  static const char cut[] = "/dev/pts/0\0-unused";
  (void)expect(jb_string_init(&whole, jb_heap_allocator()) == HAL_OK &&
                   jh_monitor_preferred_port("", project, &whole) == HAL_OK &&
                   jb_string_size(&whole) == sizeof cut - 1 &&
                   memcmp(jb_string_data(&whole), cut, sizeof cut - 1) == 0,
               "a NUL stays in the preferred port");
  jb_string_destroy(&whole);
  jb_string_t marker = {0};
  if (expect(jb_string_init(&marker, jb_heap_allocator()) == HAL_OK &&
                 jh_monitor_upload_marker(project, &marker) == HAL_OK,
             "upload marker path")) {
    /* Windows joins with backslashes and normalizes the project too, as
     * pathlib does; compare with one separator. */
    char text[2400], expected[2400];
    (void)snprintf(text, sizeof text, "%s", jb_string_data(&marker));
    (void)snprintf(expected, sizeof expected,
                   "%s/.vscode/.jh-upload-in-progress", project);
    for (char *c = text; *c != '\0'; ++c)
      *c = *c == '\\' ? '/' : *c;
    for (char *c = expected; *c != '\0'; ++c)
      *c = *c == '\\' ? '/' : *c;
    if (!expect(strcmp(text, expected) == 0, "upload_marker()"))
      fprintf(stderr, "  got %s\n  expected %s\n", jb_string_data(&marker),
              expected);
  }
  jb_string_destroy(&marker);
}

/* A fake host for owners and policies. Processes have start identities;
 * PID 1000 is this process. */
typedef enum { NOTIFY_IGNORE, NOTIFY_RELEASE, NOTIFY_FAIL } notify_mode_t;
typedef struct {
  uint32_t clock, slept, owners[8];
  size_t owner_count;
  struct {
    uint32_t pid;
    char start[32];
  } processes[8];
  size_t process_count;
  notify_mode_t notify;
  hal_status_t terminate_status;
  unsigned notified, terminated, sleeps;
  uint32_t notified_pid;
  jh_monitor_owner_t *registered;
  jh_monitor_release_t requested;
  unsigned restart_after, cancel_after; /* sleeps; 0 never */
  bool canceled;
} fake_t;

static bool fake_alive(const fake_t *fake, uint32_t pid, size_t *index) {
  for (size_t i = 0; i < fake->process_count; ++i)
    if (fake->processes[i].pid == pid) {
      *index = i;
      return true;
    }
  return false;
}

static void fake_spawn(fake_t *fake, uint32_t pid, const char *start) {
  size_t index = 0;
  if (!fake_alive(fake, pid, &index))
    index = fake->process_count++;
  fake->processes[index].pid = pid;
  (void)snprintf(fake->processes[index].start,
                 sizeof fake->processes[index].start, "%s", start);
}

static void fake_drop_owner(fake_t *fake, uint32_t pid) {
  size_t kept = 0;
  for (size_t i = 0; i < fake->owner_count; ++i)
    if (fake->owners[i] != pid)
      fake->owners[kept++] = fake->owners[i];
  fake->owner_count = kept;
}

static hal_status_t fake_identity(void *context, uint32_t pid,
                                  jb_string_t *out) {
  const fake_t *fake = context;
  size_t index = 0;
  const char *start =
      fake_alive(fake, pid, &index) ? fake->processes[index].start : "";
  return jb_string_assign(out, start, strlen(start));
}

static hal_status_t fake_notify(void *context, uint32_t pid) {
  fake_t *fake = context;
  ++fake->notified;
  fake->notified_pid = pid;
  if (fake->notify == NOTIFY_FAIL)
    return HAL_EPERM;
  if (fake->notify == NOTIFY_RELEASE) {
    (void)jh_monitor_release_action(fake->registered, &fake->requested);
    (void)jh_monitor_owner_unregister(fake->registered);
    fake_drop_owner(fake, pid);
  }
  return HAL_OK;
}

static hal_status_t fake_owners(void *context, const char *port,
                                jb_vector_t *pids) {
  const fake_t *fake = context;
  (void)port;
  return jb_vector_append(pids, fake->owners, fake->owner_count);
}

static hal_status_t fake_command_line(void *context, uint32_t pid,
                                      jb_string_t *out) {
  (void)context;
  char text[32] = "";
  if (pid != 9)
    (void)snprintf(text, sizeof text, "cmd %lu", (unsigned long)pid);
  return jb_string_assign(out, text, strlen(text));
}

static hal_status_t fake_terminate(void *context, uint32_t pid) {
  fake_t *fake = context;
  ++fake->terminated;
  if (fake->terminate_status != HAL_OK)
    return fake->terminate_status;
  size_t index = 0;
  if (fake_alive(fake, pid, &index))
    fake->processes[index] = fake->processes[--fake->process_count];
  fake_drop_owner(fake, pid);
  return HAL_OK;
}

static uint32_t fake_clock(void *context) {
  return ((const fake_t *)context)->clock;
}

static void fake_sleep(void *context, uint32_t ms) {
  fake_t *fake = context;
  fake->clock += ms;
  fake->slept += ms;
  ++fake->sleeps;
  if (fake->restart_after != 0 && fake->sleeps == fake->restart_after)
    fake_spawn(fake, 7, "restarted");
  if (fake->cancel_after != 0 && fake->sleeps == fake->cancel_after)
    fake->canceled = true;
}

static bool fake_canceled(void *context) {
  return ((const fake_t *)context)->canceled;
}

static jh_monitor_host_t fake_host(fake_t *fake,
                                   const jh_serial_source_t *serial,
                                   const char *temporary) {
  const jh_monitor_host_t host = {.serial = serial,
                                  .temporary = temporary,
                                  .identity = fake_identity,
                                  .notify = fake_notify,
                                  .owners = fake_owners,
                                  .command_line = fake_command_line,
                                  .terminate = fake_terminate,
                                  .clock_ms = fake_clock,
                                  .sleep_ms = fake_sleep,
                                  .canceled = fake_canceled,
                                  .context = fake,
                                  .pid = 1000};
  return host;
}

static void test_owners(const char *temporary) {
  fake_t fake = {0};
  const jh_monitor_host_t host = fake_host(&fake, &windows, temporary);
  fixture_ports(NULL, 0);
  jb_vector_t pids = {0};
  jb_string_t lines = {0}, error = {0};
  jh_monitor_owner_t owner;
  if (!expect(jb_vector_init(&pids, sizeof(uint32_t), jb_heap_allocator()) ==
                      HAL_OK &&
                  jb_string_init(&lines, jb_heap_allocator()) == HAL_OK &&
                  jb_string_init(&error, jb_heap_allocator()) == HAL_OK &&
                  jh_monitor_owner_init(&owner) == HAL_OK,
              "start the owner checks"))
    return;
  const uint32_t given[] = {7, 3, 1000, 7, 3, 12};
  memcpy(fake.owners, given, sizeof given);
  fake.owner_count = COUNTOF(given);
  if (expect(jh_monitor_owner_pids(&host, "COM7", &pids) == HAL_OK &&
                 jb_vector_size(&pids) == 4,
             "owners are distinct")) {
    const uint32_t *values = jb_vector_const_data(&pids);
    (void)expect(values[0] == 3 && values[1] == 7 && values[2] == 12 &&
                     values[3] == 1000,
                 "owners are sorted");
  }
  fake_spawn(&fake, 7, "start-7");
  fake.owners[0] = 9;
  fake.owner_count = 3; /* 9, 3, 1000 */
  if (expect(jh_monitor_owner_register(&host, "", "COM7", 7, &owner, &error) ==
                 HAL_OK,
             "register monitor 7") &&
      expect(jh_monitor_owner_lines(&host, "", "COM7", &lines) == HAL_OK,
             "format the owners"))
    (void)expect_text(jb_string_data(&lines),
                      "  PID 3: cmd 3\n  PID 7: cmd 7 [JaszczurHAL monitor "
                      "marker]\n  PID 9: ?\n",
                      "format_port_owners() with a marker");
  (void)jh_monitor_owner_unregister(&owner);
  fake.owners[0] = 1000;
  fake.owner_count = 1;
  if (expect(jh_monitor_owner_lines(&host, "", "COM7", &lines) == HAL_OK,
             "format no owners on Windows"))
    (void)expect_text(jb_string_data(&lines),
                      "  PID unavailable: no verified JaszczurHAL monitor "
                      "marker for the busy COM port\n",
                      "Windows names the missing marker");
  static const jh_serial_source_t linux_rules = {JH_SERIAL_LINUX, "/fixture",
                                                 "/fixture", fixture_visit};
  const jh_monitor_host_t linux_host =
      fake_host(&fake, &linux_rules, temporary);
  if (expect(jh_monitor_owner_lines(&linux_host, "", "/fixture/ttyACM0",
                                    &lines) == HAL_OK,
             "format no owners on Linux"))
    (void)expect_text(jb_string_data(&lines), "", "Linux prints no line");
  jb_vector_destroy(&pids);
  jb_string_destroy(&lines);
  jb_string_destroy(&error);
  jh_monitor_owner_destroy(&owner);
}

typedef struct {
  const char *name;
  jh_monitor_policy_t policy;
  uint32_t owners[4];
  size_t owner_count;
  bool marker;
  notify_mode_t notify;
  hal_status_t terminate_status;
  unsigned restart_after, cancel_after;
  bool restarted; /* the marker's process ID belongs to a new process */
  bool free;
  const char *report;
  unsigned notified, terminated;
  uint32_t slept;
} policy_case_t;

static void run_policy(const char *temporary, const policy_case_t *c) {
  fake_t fake = {0};
  fake.notify = c->notify;
  fake.terminate_status = c->terminate_status;
  fake.restart_after = c->restart_after;
  fake.cancel_after = c->cancel_after;
  memcpy(fake.owners, c->owners, c->owner_count * sizeof c->owners[0]);
  fake.owner_count = c->owner_count;
  fake_spawn(&fake, 5, "start-5");
  fake_spawn(&fake, 7, "start-7");
  const jh_monitor_host_t host = fake_host(&fake, &windows, temporary);
  jh_monitor_owner_t owner;
  jb_string_t report = {0}, error = {0};
  char label[256];
  (void)snprintf(label, sizeof label, "%s: start", c->name);
  if (!expect(jh_monitor_owner_init(&owner) == HAL_OK &&
                  jb_string_init(&report, jb_heap_allocator()) == HAL_OK &&
                  jb_string_init(&error, jb_heap_allocator()) == HAL_OK,
              label))
    return;
  fake.registered = &owner;
  (void)snprintf(label, sizeof label, "%s: register", c->name);
  if (c->marker)
    (void)expect(jh_monitor_owner_register(&host, "/project", "COM7", 7, &owner,
                                           &error) == HAL_OK,
                 label);
  if (c->restarted)
    fake_spawn(&fake, 7, "restarted");
  bool free = !c->free;
  (void)snprintf(label, sizeof label, "%s: status", c->name);
  if (expect(jh_monitor_lock_policy(&host, "/project", "COM7", c->policy,
                                    &report, &free) == HAL_OK,
             label)) {
    (void)snprintf(label, sizeof label, "%s: free", c->name);
    (void)expect(free == c->free, label);
    (void)snprintf(label, sizeof label, "%s: report", c->name);
    (void)expect_text(jb_string_data(&report), c->report, label);
    (void)snprintf(label, sizeof label, "%s: notifications", c->name);
    (void)expect(fake.notified == c->notified &&
                     (c->notified == 0 || fake.notified_pid == 7),
                 label);
    (void)snprintf(label, sizeof label, "%s: terminations", c->name);
    (void)expect(fake.terminated == c->terminated, label);
    (void)snprintf(label, sizeof label, "%s: waited %lu ms", c->name,
                   (unsigned long)fake.slept);
    (void)expect(fake.slept == c->slept, label);
  }
  (void)jh_monitor_owner_unregister(&owner);
  jh_monitor_owner_destroy(&owner);
  jb_string_destroy(&report);
  jb_string_destroy(&error);
}

static void test_upload_release(const char *temporary) {
  fake_t fake = {.notify = NOTIFY_RELEASE, .owners = {7, 5}, .owner_count = 2};
  fake_spawn(&fake, 1000, "upload");
  fake_spawn(&fake, 1234, "live");
  fake_spawn(&fake, 5, "other");
  fake_spawn(&fake, 7, "monitor");
  const jh_monitor_host_t host = fake_host(&fake, &windows, temporary);
  jh_monitor_owner_t owner = {0};
  jb_string_t marker = {0}, report = {0};
  bool released = false;
  fake.registered = &owner;
  if (!expect(jh_monitor_owner_init(&owner) == HAL_OK &&
                  jb_string_init(&marker, jb_heap_allocator()) == HAL_OK &&
                  jb_string_init(&report, jb_heap_allocator()) == HAL_OK &&
                  jh_monitor_owner_register(&host, temporary, "COM7", 7, &owner,
                                            &report) == HAL_OK,
              "upload monitor registered"))
    goto done;
  (void)expect(jh_monitor_release_upload(&host, temporary, "COM7", &marker,
                                         &report, &released) == HAL_OK &&
                   !released && !fake.notified && !fake.terminated &&
                   !marker.length,
               "foreign owner prevents upload and signaling");
  fake_drop_owner(&fake, 5);
  jb_fs_info_t info = {0};
  if (expect(write_text(".vscode/.jh-upload-in-progress", "1234"),
             "another upload already has a marker")) {
    char path[2304];
    at(".vscode/.jh-upload-in-progress", path, sizeof path);
    (void)expect(jh_monitor_release_upload(&host, temporary, "COM7", &marker,
                                           &report, &released) == HAL_EBUSY &&
                     !released && !fake.notified && !marker.length &&
                     jb_fs_status(path, false, &info) == HAL_OK &&
                     info.size == 4,
                 "leave the original upload marker and monitor alone");
    (void)expect(write_text(".vscode/.jh-upload-in-progress", "1235"),
                 "retain a dead uploader's PID after forced termination");
  }
  (void)expect(
      jh_monitor_release_upload(&host, temporary, "COM7", &marker, &report,
                                &released) == HAL_OK &&
          released && fake.notified == 1 && fake.notified_pid == 7 &&
          fake.requested == JH_MONITOR_RELEASE_UPLOAD && !fake.terminated &&
          jb_fs_status(jb_string_data(&marker), false, &info) == HAL_OK &&
          info.kind == JB_FS_REGULAR,
      "reclaim a dead uploader's marker and pause our monitor");
  if (marker.length) {
    bool active = false;
    const char *path = jb_string_data(&marker);
    (void)expect(jh_monitor_upload_active(&host, path, &active) == HAL_OK &&
                     active && jb_fs_status(path, false, &info) == HAL_OK,
                 "wait while the uploader is running");
    fake_spawn(&fake, 1000, "reused");
    (void)expect(jh_monitor_upload_active(&host, path, &active) == HAL_OK &&
                     !active && jb_fs_status(path, false, &info) == HAL_ENOENT,
                 "PID reuse does not keep the monitor waiting");
    (void)expect(jh_monitor_upload_active(&host, path, &active) == HAL_OK &&
                     !active,
                 "an absent marker lets the monitor reconnect");
    (void)jb_fs_remove(jb_string_data(&marker), false);
  }
done:
  (void)jh_monitor_owner_unregister(&owner);
  jh_monitor_owner_destroy(&owner);
  jb_string_destroy(&marker);
  jb_string_destroy(&report);
}

static void test_upload_timeout(const char *temporary, bool reused) {
  fake_t fake = {.notify = NOTIFY_IGNORE,
                 .owners = {7},
                 .owner_count = 1,
                 .terminate_status = HAL_OK,
                 .restart_after = reused ? 1u : 0u};
  fake_spawn(&fake, 1000, "upload");
  fake_spawn(&fake, 7, "monitor");
  const jh_monitor_host_t host = fake_host(&fake, &windows, temporary);
  jh_monitor_owner_t owner = {0};
  jb_string_t marker = {0}, report = {0};
  bool released = false;
  if (expect(jh_monitor_owner_init(&owner) == HAL_OK &&
                 jb_string_init(&marker, jb_heap_allocator()) == HAL_OK &&
                 jb_string_init(&report, jb_heap_allocator()) == HAL_OK &&
                 jh_monitor_owner_register(&host, temporary, "COM7", 7, &owner,
                                           &report) == HAL_OK,
             "register a non-cooperative monitor")) {
    const hal_status_t status = jh_monitor_release_upload(
        &host, temporary, "COM7", &marker, &report, &released);
    if (!expect(
            status == HAL_OK && fake.notified == 1 && fake.slept >= 3000 &&
                released != reused && fake.terminated == (reused ? 0u : 1u),
            "after upload timeout signal only the original monitor process"))
      fprintf(
          stderr,
          "reuse %d status %d notify %u sleep %lu released %d terminated %u\n",
          reused, (int)status, fake.notified, (unsigned long)fake.slept,
          released, fake.terminated);
    if (marker.length)
      (void)jb_fs_remove(jb_string_data(&marker), false);
  }
  (void)jh_monitor_owner_unregister(&owner);
  jh_monitor_owner_destroy(&owner);
  jb_string_destroy(&marker);
  jb_string_destroy(&report);
}

static bool write_upload_pid(const char *name, uint32_t owner) {
  char pid[16];
  (void)snprintf(pid, sizeof pid, "%lu", (unsigned long)owner);
  return write_text(name, pid);
}

static void test_upload_owner(void) {
  const char *name = ".vscode/.jh-upload-in-progress";
  char path[2304];
  at(name, path, sizeof path);
  bool active = false;
  jb_fs_info_t info = {0};
  (void)expect(write_upload_pid(name, jh_process_id()) &&
                   jh_monitor_upload_active(NULL, path, &active) == HAL_OK &&
                   active && jh_monitor_upload_finish(path) == HAL_OK &&
                   jb_fs_status(path, false, &info) == HAL_ENOENT,
               "a live legacy PID blocks reconnect until its owner finishes");
#ifndef _WIN32
  /* After waitpid there is no /proc entry. The PID is in range for
   * kill(pid, 0), so only ESRCH confirms that the uploader is gone. */
  const pid_t child = fork();
  if (child == 0) {
    pause();
    _exit(1);
  }
  if (expect(child > 0, "start an uploader to reap")) {
    (void)kill(child, SIGKILL);
    int status = 0;
    pid_t waited;
    do {
      waited = waitpid(child, &status, 0);
    } while (waited < 0 && errno == EINTR);
    (void)expect(waited == child && WIFSIGNALED(status) &&
                     WTERMSIG(status) == SIGKILL &&
                     write_upload_pid(name, (uint32_t)child) &&
                     jh_monitor_upload_active(NULL, path, &active) == HAL_OK &&
                     !active && jb_fs_status(path, false, &info) == HAL_ENOENT,
                 "remove the marker of a reaped uploader");
  }
#endif
  (void)expect(write_text(name, "4294967295") &&
                   jh_monitor_upload_finish(path) == HAL_EBUSY &&
                   jb_fs_status(path, false, &info) == HAL_OK &&
                   jh_monitor_upload_active(NULL, path, &active) == HAL_OK &&
                   !active && jb_fs_status(path, false, &info) == HAL_ENOENT,
               "only stale recovery may remove another process's marker");
  (void)expect(write_text(name, "12x") &&
                   jh_monitor_upload_active(NULL, path, &active) == HAL_EBUSY &&
                   jb_fs_status(path, false, &info) == HAL_OK,
               "never guess the owner of an invalid marker");
  (void)jb_fs_remove(path, false);
}

static void test_policies(const char *temporary) {
  static const policy_case_t cases[] = {
      {"free port",
       JH_MONITOR_WAIT,
       {0},
       0,
       false,
       NOTIFY_IGNORE,
       HAL_OK,
       0,
       0,
       false,
       true,
       "",
       0,
       0,
       0},
      {"only this process",
       JH_MONITOR_REPLACE_OWN,
       {1000},
       1,
       false,
       NOTIFY_IGNORE,
       HAL_OK,
       0,
       0,
       false,
       true,
       "",
       0,
       0,
       0},
      {"wait for a foreign owner",
       JH_MONITOR_WAIT,
       {5},
       1,
       false,
       NOTIFY_IGNORE,
       HAL_OK,
       0,
       0,
       false,
       false,
       YELLOW "Port COM7 is busy; waiting. Owners:" NC "\n  PID 5: cmd 5\n",
       0,
       0,
       0},
      {"wait for an own monitor",
       JH_MONITOR_WAIT,
       {1000},
       1,
       true,
       NOTIFY_IGNORE,
       HAL_OK,
       0,
       0,
       false,
       false,
       YELLOW "Port COM7 is busy; waiting. Owners:" NC
              "\n  PID 7: cmd 7 [JaszczurHAL monitor marker]\n",
       0,
       0,
       0},
      {"foreign beside the own monitor",
       JH_MONITOR_REPLACE_OWN,
       {5, 7},
       2,
       true,
       NOTIFY_RELEASE,
       HAL_OK,
       0,
       0,
       false,
       false,
       YELLOW "Port COM7 is busy and no verified own monitor can be "
              "replaced. Owners:" NC
              "\n  PID 5: cmd 5\n  PID 7: cmd 7 [JaszczurHAL monitor marker]\n",
       0,
       0,
       0},
      {"foreign without a marker",
       JH_MONITOR_REPLACE_ANY,
       {5},
       1,
       false,
       NOTIFY_RELEASE,
       HAL_OK,
       0,
       0,
       false,
       false,
       YELLOW "Port COM7 is busy and no verified own monitor can be "
              "replaced. Owners:" NC "\n  PID 5: cmd 5\n",
       0,
       0,
       0},
      {"cooperative monitor",
       JH_MONITOR_REPLACE_OWN,
       {7},
       1,
       true,
       NOTIFY_RELEASE,
       HAL_OK,
       0,
       0,
       false,
       true,
       "",
       1,
       0,
       0},
      {"cooperative monitor, replace-any",
       JH_MONITOR_REPLACE_ANY,
       {7, 1000},
       2,
       true,
       NOTIFY_RELEASE,
       HAL_OK,
       0,
       0,
       false,
       true,
       "",
       1,
       0,
       0},
      {"unresponsive monitor",
       JH_MONITOR_REPLACE_OWN,
       {7},
       1,
       true,
       NOTIFY_IGNORE,
       HAL_OK,
       0,
       0,
       false,
       true,
       "",
       1,
       1,
       2000},
      /* Windows names no owners: only the marker holds the port. */
      {"marker without owners",
       JH_MONITOR_REPLACE_OWN,
       {0},
       0,
       true,
       NOTIFY_IGNORE,
       HAL_OK,
       0,
       0,
       false,
       true,
       "",
       1,
       1,
       2000},
      {"monitor that cannot be stopped",
       JH_MONITOR_REPLACE_OWN,
       {7},
       1,
       true,
       NOTIFY_IGNORE,
       HAL_EPERM,
       0,
       0,
       false,
       false,
       "",
       1,
       1,
       2000},
      {"monitor restarted meanwhile",
       JH_MONITOR_REPLACE_OWN,
       {7},
       1,
       true,
       NOTIFY_IGNORE,
       HAL_OK,
       5,
       0,
       false,
       false,
       "",
       1,
       0,
       2000},
      /* A stale marker's PID reused by a process holding the port is no
       * own monitor. */
      {"restarted marker process",
       JH_MONITOR_REPLACE_OWN,
       {7},
       1,
       true,
       NOTIFY_RELEASE,
       HAL_OK,
       0,
       0,
       true,
       false,
       YELLOW "Port COM7 is busy and no verified own monitor can be "
              "replaced. Owners:" NC "\n  PID 7: cmd 7\n",
       0,
       0,
       0},
      {"release refused",
       JH_MONITOR_REPLACE_OWN,
       {7},
       1,
       true,
       NOTIFY_FAIL,
       HAL_OK,
       0,
       0,
       false,
       false,
       "",
       1,
       0,
       0},
      {"canceled while waiting",
       JH_MONITOR_REPLACE_OWN,
       {7},
       1,
       true,
       NOTIFY_IGNORE,
       HAL_OK,
       0,
       3,
       false,
       false,
       "",
       1,
       0,
       300},
  };
  for (size_t i = 0; i < COUNTOF(cases); ++i)
    run_policy(temporary, &cases[i]);
  /* A marker whose monitor is gone frees the port and is removed. */
  fake_t fake = {0};
  fake_spawn(&fake, 7, "start-7");
  const jh_monitor_host_t host = fake_host(&fake, &windows, temporary);
  jh_monitor_owner_t owner;
  jb_string_t report = {0}, error = {0};
  bool free = false;
  if (expect(jh_monitor_owner_init(&owner) == HAL_OK &&
                 jb_string_init(&report, jb_heap_allocator()) == HAL_OK &&
                 jb_string_init(&error, jb_heap_allocator()) == HAL_OK &&
                 jh_monitor_owner_register(&host, "/project", "COM7", 7, &owner,
                                           &error) == HAL_OK,
             "register a monitor that ends")) {
    fake.process_count = 0;
    jb_fs_info_t info = {0};
    (void)expect(jh_monitor_lock_policy(&host, "/project", "COM7",
                                        JH_MONITOR_WAIT, &report,
                                        &free) == HAL_OK &&
                     free &&
                     jb_fs_status(jb_string_data(&owner.marker_path), false,
                                  &info) != HAL_OK,
                 "a stale marker frees the port");
  }
  jh_monitor_owner_destroy(&owner);
  jb_string_destroy(&report);
  jb_string_destroy(&error);
}

/* A scripted port: each read returns the next chunk after its delay. */
typedef struct {
  const char *chunks[6];
  uint32_t delays[6];
  hal_status_t statuses[6];
  size_t count, next;
  fake_t *fake;
} script_t;

static hal_status_t script_read(void *context, void *data, size_t size,
                                uint32_t timeout_ms, size_t *count) {
  script_t *script = context;
  *count = 0;
  if (script->next == script->count) {
    script->fake->clock += timeout_ms;
    return HAL_ETIMEOUT;
  }
  const size_t i = script->next++;
  script->fake->clock += script->delays[i];
  if (script->statuses[i] != HAL_OK)
    return script->statuses[i];
  const size_t length = strlen(script->chunks[i]);
  *count = length < size ? length : size;
  memcpy(data, script->chunks[i], *count);
  return HAL_OK;
}

/* One step of readline(): the line so far and whether it is complete. */
typedef struct {
  const char *raw;
  bool complete;
} step_t;

static void expect_steps(script_t *script, const step_t *steps, size_t count,
                         hal_status_t last, const char *description) {
  fake_t fake = {0};
  script->fake = &fake;
  fake.cancel_after = 0;
  const jh_monitor_host_t host = fake_host(&fake, &windows, NULL);
  jh_monitor_reader_t reader;
  jh_monitor_reader_init(&reader, script_read, script);
  jb_string_t raw = {0};
  if (!expect(jb_string_init(&raw, jb_heap_allocator()) == HAL_OK, description))
    return;
  for (size_t i = 0; i < count; ++i) {
    bool complete = !steps[i].complete;
    const hal_status_t status =
        jh_monitor_readline(&reader, &host, &raw, &complete);
    char label[256];
    (void)snprintf(label, sizeof label, "%s: step %zu", description, i);
    if (expect(status == (i + 1 == count ? last : HAL_OK), label) &&
        expect(status != HAL_OK || complete == steps[i].complete, label))
      (void)expect_text(jb_string_data(&raw), steps[i].raw, label);
    if (complete)
      jb_string_clear(&raw);
  }
  jb_string_destroy(&raw);
}

/* A port that sends bytes without a line feed as fast as they are read. */
static hal_status_t flood_read(void *context, void *data, size_t size,
                               uint32_t timeout_ms, size_t *count) {
  (void)context;
  (void)timeout_ms;
  memset(data, 'x', size);
  *count = size;
  return HAL_OK;
}

static void test_readline(void) {
  {
    script_t s = {{"abc\ndef\n"}, {0}, {HAL_OK}, 1, 0, NULL};
    static const step_t steps[] = {
        {"abc\n", true}, {"def\n", true}, {"", true}};
    expect_steps(&s, steps, COUNTOF(steps), HAL_OK, "buffered lines");
  }
  {
    script_t s = {{"ab", "c\r\nx"}, {10, 100}, {HAL_OK, HAL_OK}, 2, 0, NULL};
    static const step_t steps[] = {{"abc\r\n", true}, {"x", true}, {"", true}};
    expect_steps(&s, steps, COUNTOF(steps), HAL_OK, "a line across reads");
  }
  {
    /* pyserial reads each byte with its own 0.5 s timeout: a slow line
     * continues over the steps that end after 0.5 s. */
    script_t s = {{"a", "b", "\xc5", "\xbc", "d\n"},
                  {0, 300, 300, 300, 300},
                  {HAL_OK, HAL_OK, HAL_OK, HAL_OK, HAL_OK},
                  5,
                  0,
                  NULL};
    static const step_t steps[] = {{"ab\xc5", false},
                                   {"ab\xc5\xbc"
                                    "d\n",
                                    true}};
    expect_steps(&s, steps, COUNTOF(steps), HAL_OK, "a slow line");
  }
  {
    script_t s = {{"ab", ""}, {0, 0}, {HAL_OK, HAL_EIO}, 2, 0, NULL};
    static const step_t steps[] = {{"", false}};
    expect_steps(&s, steps, COUNTOF(steps), HAL_EIO, "a failed read");
  }
  {
    script_t s = {{"", "ok\n"}, {0, 0}, {HAL_EAGAIN, HAL_OK}, 2, 0, NULL};
    static const step_t steps[] = {{"", true}, {"ok\n", true}};
    expect_steps(&s, steps, COUNTOF(steps), HAL_OK, "no data is no failure");
  }
  {
    fake_t fake = {0};
    fake.canceled = true;
    script_t s = {{"abc\n"}, {0}, {HAL_OK}, 1, 0, &fake};
    const jh_monitor_host_t host = fake_host(&fake, &windows, NULL);
    jh_monitor_reader_t reader;
    jh_monitor_reader_init(&reader, script_read, &s);
    jb_string_t raw = {0};
    bool complete = true;
    (void)jb_string_init(&raw, jb_heap_allocator());
    (void)expect(jh_monitor_readline(&reader, &host, &raw, &complete) ==
                         HAL_OK &&
                     !complete && jb_string_size(&raw) == 0 && s.next == 0,
                 "cancellation ends the step before a read");
    fake.canceled = false;
    (void)expect(jh_monitor_readline(&reader, &host, &raw, &complete) ==
                         HAL_OK &&
                     complete && strcmp(jb_string_data(&raw), "abc\n") == 0,
                 "the next step reads the line");
    jb_string_destroy(&raw);
  }
  {
    fake_t fake = {0};
    const jh_monitor_host_t host = fake_host(&fake, &windows, NULL);
    jh_monitor_reader_t reader;
    jh_monitor_reader_init(&reader, flood_read, NULL);
    jb_string_t raw = {0};
    bool complete = false;
    (void)jb_string_init(&raw, jb_heap_allocator());
    (void)expect(jh_monitor_readline(&reader, &host, &raw, &complete) ==
                         HAL_OK &&
                     complete && jb_string_size(&raw) == JH_MONITOR_LINE_MAX,
                 "a line without a line feed ends at the limit");
    jb_string_destroy(&raw);
  }
  static const struct {
    const char *raw, *text;
  } texts[] = {{"a\r\nb\rc\n", "a\nb\nc"},
               {"\n\n", ""},
               {"x\r", "x"},
               {"\xff"
                "a\xe2\x82",
                "\xef\xbf\xbd"
                "a\xef\xbf\xbd"},
               {"\xc5\xbc\xc3\xb3\xc5\x82w\n", "\xc5\xbc\xc3\xb3\xc5\x82w"},
               {"tab\tkept  \n", "tab\tkept  "}};
  jb_string_t out = {0};
  (void)jb_string_init(&out, jb_heap_allocator());
  for (size_t i = 0; i < COUNTOF(texts); ++i)
    if (expect(jh_monitor_line_text(jh_span(texts[i].raw), &out) == HAL_OK,
               "decode a line"))
      (void)expect_text(jb_string_data(&out), texts[i].text, "line text");
  jb_string_destroy(&out);
}

#ifndef _WIN32
/* fuser and lsof name a process that holds a file open; with neither on
 * PATH, the file has no owner. */
static void test_owner_tools(void) {
  char file[2304], dev[2304], alias[2304];
  (void)at("held", file, sizeof file);
  (void)at("owners/dev", dev, sizeof dev);
  (void)at("owners/dev/serial/by-id/usb-owned", alias, sizeof alias);
  if (!expect(write_text("held", "x") && make_dir("owners/dev/serial/by-id") &&
                  symlink(file, alias) == 0,
              "make the held file and its by-id alias"))
    return;
  jb_string_t executable = {0};
  jh_failure_t failure;
  jh_failure_init(&failure);
  (void)jb_string_init(&executable, jb_heap_allocator());
  const bool tools = jh_process_executable("fuser", root, false, &executable,
                                           &failure) == HAL_OK ||
                     jh_process_executable("lsof", root, false, &executable,
                                           &failure) == HAL_OK;
  jb_string_destroy(&executable);
  jh_failure_destroy(&failure);
  int ready[2];
  if (!expect(pipe(ready) == 0, "make a pipe"))
    return;
  const pid_t child = fork();
  if (child == 0) {
    FILE *held = fopen(file, "r");
    char byte = 1;
    if (held != NULL && write(ready[1], &byte, 1) == 1)
      pause();
    _exit(1);
  }
  char byte = 0;
  close(ready[1]);
  const bool started = child > 0 && read(ready[0], &byte, 1) == 1;
  close(ready[0]);
  const jh_serial_source_t linux_rules = {JH_SERIAL_LINUX, dev, NULL, NULL};
  const jh_monitor_host_t host = {.serial = &linux_rules,
                                  .working_directory = root};
  jb_vector_t pids = {0};
  (void)jb_vector_init(&pids, sizeof(uint32_t), jb_heap_allocator());
  if (!tools) {
    fprintf(stderr, "SKIP: neither fuser nor lsof is on PATH\n");
  } else if (expect(started, "start the holder") &&
             expect(jh_monitor_owner_pids(&host, "usb-owned", &pids) == HAL_OK,
                    "ask fuser and lsof about a bare by-id alias")) {
    bool found = false;
    for (size_t i = 0; i < jb_vector_size(&pids); ++i)
      found = found || *(const uint32_t *)jb_vector_const_at(&pids, i) ==
                           (uint32_t)child;
    (void)expect(found, "the holder owns the file behind the by-id alias");
  }
  const char *path = getenv("PATH");
  char *saved = path != NULL ? strdup(path) : NULL;
  (void)setenv("PATH", "", 1);
  (void)expect(jh_monitor_owner_pids(&host, file, &pids) == HAL_OK &&
                   jb_vector_size(&pids) == 0,
               "missing tools name no owner");
  if (saved != NULL) {
    (void)setenv("PATH", saved, 1);
    free(saved);
  }
  static const jh_serial_source_t windows_rules = {JH_SERIAL_WINDOWS, NULL,
                                                   NULL, NULL};
  const jh_monitor_host_t windows_host = {.serial = &windows_rules};
  (void)expect(jh_monitor_owner_pids(&windows_host, file, &pids) == HAL_OK &&
                   jb_vector_size(&pids) == 0,
               "Windows names no owner");
  if (child > 0) {
    (void)kill(child, SIGKILL);
    (void)waitpid(child, NULL, 0);
  }
  jb_vector_destroy(&pids);
}
#endif

#ifdef __linux__
static pid_t start_monitor(const char *jh, const char *const *args,
                           const char *bin, const char *log_name) {
  char path[2304], log[2304];
  (void)at(bin, path, sizeof path);
  (void)at(log_name, log, sizeof log);
  const pid_t child = fork();
  if (child == 0) {
    if (chdir(root) == 0 && setenv("TMPDIR", root, 1) == 0 &&
        setenv("PATH", path, 1) == 0 && freopen(log, "w", stdout) != NULL)
      execv(jh, (char *const *)args);
    _exit(125);
  }
  return child;
}

static bool wait_for_path(const char *path) {
  for (unsigned attempt = 0; attempt < 400; ++attempt) {
    if (access(path, F_OK) == 0)
      return true;
    jh_monitor_pause(NULL, 10);
  }
  return false;
}

static bool monitor_exited_ok(pid_t child) {
  for (unsigned attempt = 0; attempt < 400; ++attempt) {
    int status;
    const pid_t waited = waitpid(child, &status, WNOHANG);
    if (waited == child)
      return WIFEXITED(status) && WEXITSTATUS(status) == 0;
    if (waited < 0 && errno != EINTR)
      return false;
    jh_monitor_pause(NULL, 10);
  }
  (void)kill(child, SIGKILL);
  (void)waitpid(child, NULL, 0);
  return false;
}

static bool read_monitor_log(const char *name, char *out, size_t capacity) {
  char path[2304];
  FILE *log = fopen(at(name, path, sizeof path), "r");
  if (log == NULL)
    return false;
  const size_t size = fread(out, 1, capacity - 1, log);
  out[size] = '\0';
  return fclose(log) == 0 && size != 0;
}

static void test_monitor_canceled(const char *jh, const char *port, int slave) {
  /* The owner tool signals that it started, then waits to be canceled. */
  static const char scanner[] =
      "#!/bin/sh\n: > owner-scan-started\nexec /bin/sleep 30\n";
  char fuser[2304], ready[2304], log[4096];
  struct termios before, after;
  (void)at("scanner/fuser", fuser, sizeof fuser);
  (void)at("owner-scan-started", ready, sizeof ready);
  if (!expect(make_dir("scanner") && write_text("scanner/fuser", scanner) &&
                  chmod(fuser, 0700) == 0 && tcgetattr(slave, &before) == 0,
              "prepare an owner scan for a held port"))
    return;
  const char *const args[] = {jh, "monitor", "--port", port, NULL};
  const pid_t child = start_monitor(jh, args, "scanner", "canceled.log");
  if (!expect(child > 0, "start a monitor to interrupt"))
    return;
  if (expect(wait_for_path(ready), "wait for the owner scan to start"))
    (void)expect(kill(child, SIGINT) == 0, "interrupt the active owner scan");
  (void)expect(monitor_exited_ok(child), "interrupted monitor exits normally");
  (void)expect(read_monitor_log("canceled.log", log, sizeof log) &&
                   strstr(log, "Done.") != NULL &&
                   strstr(log, "Connected to ") == NULL,
               "interrupted monitor stops before connecting");
  (void)expect(
      tcgetattr(slave, &after) == 0 && after.c_iflag == before.c_iflag &&
          after.c_oflag == before.c_oflag && after.c_cflag == before.c_cflag &&
          after.c_lflag == before.c_lflag &&
          memcmp(after.c_cc, before.c_cc, sizeof before.c_cc) == 0,
      "interrupted scan leaves the holder's terminal settings intact");
}

static void test_upload_reconnect(const jh_monitor_host_t *host,
                                  jh_monitor_owner_t *owner) {
  const char *name = "editor project/.vscode/.jh-upload-in-progress";
  const char *monitor = jb_string_data(&owner->marker_path);
  char marker[2304];
  at(name, marker, sizeof marker);
  const pid_t uploader = fork();
  if (uploader == 0) {
    pause();
    _exit(1);
  }
  if (!expect(uploader > 0, "start a temporary uploader"))
    return;
  if (expect(write_upload_pid(name, (uint32_t)uploader) &&
                 jh_monitor_release_request(
                     host, owner, JH_MONITOR_RELEASE_UPLOAD) == HAL_OK,
             "request a pause for an upload")) {
    for (unsigned attempt = 0; attempt < 400 && access(monitor, F_OK) == 0;
         ++attempt)
      jh_monitor_pause(NULL, 10);
    jh_monitor_pause(NULL, 650);
    (void)expect(access(monitor, F_OK) != 0 && access(marker, F_OK) == 0,
                 "monitor stays paused while the uploader is alive");
  }
  (void)kill(uploader, SIGKILL);
  (void)expect(wait_for_path(monitor) && access(marker, F_OK) != 0,
               "monitor reconnects even before the dead uploader is reaped");
  (void)waitpid(uploader, NULL, 0);
}

static void test_monitor_replaced(const char *jh, const char *port,
                                  const char *hal, const char *mode) {
  char log[4096];
  char project[2304], command[64], manifest[512];
  const bool ide = mode != NULL;
  const char *const direct[] = {jh, "monitor", "--port", port, NULL};
  const char *const editor[] = {jh,  "ide",       command, "--root",
                                hal, "--project", project, NULL};
  if (ide) {
    (void)at("editor project", project, sizeof project);
    (void)snprintf(command, sizeof command, "monitor-%s", mode);
    (void)snprintf(manifest, sizeof manifest,
                   "{\"target\":\"rp2040\",\"board\":\"pico\","
                   "\"upload\":{\"port\":\"%s\"}}\n",
                   port);
    if (!expect(
            make_dir("editor project/.vscode") &&
                write_text("editor project/.vscode/jaszczurhal.project.json",
                           manifest),
            "write the IDE monitor fixture with a configured serial port"))
      return;
  }
  const jh_monitor_host_t host = {.temporary = root};
  jh_monitor_owner_t owner = {0};
  bool found = false;
  if (!expect(make_dir("empty-path") &&
                  jh_monitor_owner_init(&owner) == HAL_OK &&
                  jh_monitor_paths(&host, ide ? project : "", port,
                                   &owner.marker_path,
                                   &owner.release_path) == HAL_OK,
              "prepare the monitored port's ownership paths"))
    goto done;
  const pid_t child =
      start_monitor(jh, ide ? editor : direct, "empty-path", "replaced.log");
  if (!expect(child > 0, "start a monitor to replace"))
    goto done;
  if (expect(wait_for_path(jb_string_data(&owner.marker_path)) &&
                 jh_monitor_owner_load(&host, ide ? project : "", port, false,
                                       &owner, &found) == HAL_OK &&
                 found && owner.pid == (uint32_t)child,
             "monitor publishes its ownership marker")) {
    if (ide && !strcmp(mode, "probe"))
      test_upload_reconnect(&host, &owner);
    (void)expect(jh_monitor_release_request(
                     &host, &owner, JH_MONITOR_RELEASE_REPLACE) == HAL_OK,
                 "request that the running monitor yield its port");
  }
  (void)expect(monitor_exited_ok(child), "replaced monitor exits normally");
  const bool logged = read_monitor_log("replaced.log", log, sizeof log);
  (void)expect(logged && strstr(log, "Monitor replaced by another JaszczurHAL "
                                     "session.") != NULL,
               "replacement takes the expected terminal-loop result");
  if (ide)
    (void)expect(logged && strstr(log, mode) != NULL &&
                     strstr(log, project) != NULL,
                 "IDE monitor uses the selected mode and workspace");
  jb_fs_info_t info = {0};
  (void)expect(jb_fs_status(jb_string_data(&owner.marker_path), false, &info) ==
                       HAL_ENOENT &&
                   jb_fs_status(jb_string_data(&owner.release_path), false,
                                &info) == HAL_ENOENT,
               "replaced monitor deletes its marker and release request");
done:
  jh_monitor_owner_destroy(&owner);
}

static void test_monitor_cli(const char *jh, const char *hal) {
  const int master = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
  if (!expect(master >= 0, "open a pseudoterminal"))
    return;
  if (expect(grantpt(master) == 0 && unlockpt(master) == 0,
             "prepare a pseudoterminal slave")) {
    const char *port = ptsname(master);
    const int slave =
        port != NULL ? open(port, O_RDWR | O_NOCTTY | O_CLOEXEC) : -1;
    if (expect(slave >= 0, "hold the port open without an exclusive lock")) {
      test_monitor_canceled(jh, port, slave);
      (void)close(slave);
      test_monitor_replaced(jh, port, NULL, NULL);
      test_monitor_replaced(jh, port, hal, "probe");
      test_monitor_replaced(jh, port, hal, "any");
    }
  }
  (void)close(master);
}
#endif

int main(int argc, char **argv) {
  jb_temp_dir_t *temporary = NULL;
  if (argc != 4 || jb_temp_dir_create(argv[1], &temporary) != HAL_OK)
    return 2;
  (void)snprintf(root, sizeof root, "%s", jb_temp_dir_path(temporary));
  test_names();
  test_port_text();
  test_find();
  test_waiting();
  test_preferred();
  test_find_listing();
  test_owners(root);
  test_policies(root);
  test_upload_release(root);
  test_upload_timeout(root, false);
  test_upload_timeout(root, true);
  test_upload_owner();
  test_readline();
#ifndef _WIN32
  test_owner_tools();
#endif
#ifdef __linux__
  test_monitor_cli(argv[2], argv[3]);
#endif
  (void)expect(jb_temp_dir_remove(&temporary) == HAL_OK,
               "remove the work directory");
  return expect_exit_status();
}
