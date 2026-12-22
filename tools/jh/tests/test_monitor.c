/* Ownership markers of the persistent monitor against
 * vscode/runtime/monitor/ownership.py, and the process operations behind
 * them. Usage: jh_monitor_test <work directory> */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L /* fork, kill, setenv */
#endif
#include "jh_failure.h"
#include "jh_json_file.h"
#include "jh_monitor.h"
#include "jh_monitor_ownership.h"
#include "jh_process_support.h"
#include "jh_test_support.h"
#include <jb/file.h>
#include <jb/filesystem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <process.h>
#include <windows.h>
#else
#include <signal.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#endif

static const char *work_argument; /* argv[1], for the command line check */

/* This test links its own copy of jh_monitor_ownership.c, which calls these
 * in place of jb_file_read, jh_json_loads_text and jh_process_publish_new.
 * A status set below fails the next call once. */
static hal_status_t fail_read = HAL_OK;
static hal_status_t fail_parse = HAL_OK;
static hal_status_t fail_publish = HAL_OK;

hal_status_t jh_test_json_loads_text(jb_json_span_t text, jb_json_tree_t **out);
hal_status_t jh_test_json_loads_text(jb_json_span_t text,
                                     jb_json_tree_t **out) {
  const hal_status_t status = fail_parse;
  fail_parse = HAL_OK;
  return status != HAL_OK ? status : jh_json_loads_text(text, out);
}

hal_status_t jh_test_file_read(const char *path, size_t max_bytes,
                               jb_file_data_t *out);
hal_status_t jh_test_file_read(const char *path, size_t max_bytes,
                               jb_file_data_t *out) {
  const hal_status_t status = fail_read;
  fail_read = HAL_OK;
  return status != HAL_OK ? status : jb_file_read(path, max_bytes, out);
}

/* Publish, then fail as flushing the directory of the new entry fails. */
hal_status_t jh_test_publish_new(const char *path, const void *data,
                                 size_t length, bool *created);
hal_status_t jh_test_publish_new(const char *path, const void *data,
                                 size_t length, bool *created) {
  const hal_status_t status =
      jh_process_publish_new(path, data, length, created);
  const hal_status_t injected = fail_publish;
  fail_publish = HAL_OK;
  return status == HAL_OK && injected != HAL_OK ? injected : status;
}

/* Process identities of the fake host: "test:<pid><generation>", none for
 * PID 0. A new generation stands for a restarted process with the same ID. */
typedef struct {
  const char *generation;
  uint32_t notified;
  unsigned notifications;
  hal_status_t notify_status;
  hal_status_t identity_status; /**< Returned instead of an identity. */
} fake_t;

static hal_status_t fake_identity(void *context, uint32_t pid,
                                  jb_string_t *out) {
  const fake_t *fake = context;
  char text[64] = "";
  if (fake->identity_status != HAL_OK)
    return fake->identity_status;
  if (pid != 0)
    (void)snprintf(text, sizeof text, "test:%lu%s", (unsigned long)pid,
                   fake->generation);
  return jb_string_assign(out, text, strlen(text));
}

static hal_status_t fake_notify(void *context, uint32_t pid) {
  fake_t *fake = context;
  fake->notified = pid;
  ++fake->notifications;
  return fake->notify_status;
}

static const jh_serial_source_t windows_rules = {JH_SERIAL_WINDOWS, NULL, NULL,
                                                 NULL};

/* The file at path in out (NUL-terminated), or "" when missing. */
static void read_text(const char *path, char *out, size_t size) {
  jb_file_data_t data = {0};
  out[0] = '\0';
  if (jb_file_read(path, size - 1, &data) == HAL_OK) {
    memcpy(out, data.data, data.length);
    out[data.length] = '\0';
  }
  jb_file_release(&data);
}

static bool write_text(const char *path, const char *text) {
  bool changed = false;
  return jb_file_write_atomic(path, text, strlen(text), false, &changed) ==
         HAL_OK;
}

static bool exists(const char *path) {
  jb_fs_info_t info = {0};
  return jb_fs_status(path, false, &info) == HAL_OK;
}

/* Whether text is prefix, decimal digits and then suffix. */
static bool matches_number(const char *text, const char *prefix,
                           const char *suffix) {
  const size_t length = strlen(prefix);
  if (strncmp(text, prefix, length) != 0)
    return false;
  const char *digits = text + length, *end = digits;
  while (*end >= '0' && *end <= '9')
    ++end;
  return end != digits && strcmp(end, suffix) == 0;
}

/* Whether path is root followed by the marker of the two keys, with either
 * separator. */
static bool marker_at(const char *path, const char *root, const char *project,
                      const char *port, const char *suffix) {
  char wanted[2048], actual[2048];
  const int written =
      snprintf(wanted, sizeof wanted, "%s/jaszczurhal-monitor/%s/%s%s", root,
               project, port, suffix);
  if (written < 0 || (size_t)written >= sizeof wanted ||
      strlen(path) >= sizeof actual)
    return false;
  (void)snprintf(actual, sizeof actual, "%s", path);
  for (char *p = wanted; *p; ++p)
    if (*p == '\\')
      *p = '/';
  for (char *p = actual; *p; ++p)
    if (*p == '\\')
      *p = '/';
  return strcmp(actual, wanted) == 0;
}

static void test_paths(const char *temporary) {
  fake_t fake = {"", 0, 0, HAL_OK, HAL_OK};
  const jh_monitor_host_t host = {.serial = &windows_rules,
                                  .temporary = temporary,
                                  .identity = fake_identity,
                                  .notify = fake_notify,
                                  .context = &fake};
  /* Keys of _ownership_paths() with the Windows rules of the port; the
   * projects need no normcase() on either host. */
  static const struct {
    const char *project, *port, *project_key, *port_key;
  } cases[] = {
      {"c:\\proj\\ecu", "com7", "c15a1e5b1714c81c", "31ba603e60722a35"},
      {"c:\\projekty\\\xc5\xbc\xc3\xb3\xc5\x82w",
       "\xc5\x81\xc3\x93"
       "D\xc5\xb9",
       "957f79b55d3acaf2", "61b87354d033f18b"},
      {"", "\\\\.\\COM12", "e3b0c44298fc1c14", "72b9c44b49b258f7"},
  };
  jb_string_t marker = {0}, release = {0};
  if (!expect(jb_string_init(&marker, jb_heap_allocator()) == HAL_OK &&
                  jb_string_init(&release, jb_heap_allocator()) == HAL_OK,
              "start strings"))
    return;
  for (size_t i = 0; i < COUNTOF(cases); ++i) {
    const bool ok = jh_monitor_paths(&host, cases[i].project, cases[i].port,
                                     &marker, &release) == HAL_OK;
    (void)expect(ok && marker_at(jb_string_data(&marker), temporary,
                                 cases[i].project_key, cases[i].port_key,
                                 ".json"),
                 "the marker path of _ownership_paths()");
    (void)expect(ok && marker_at(jb_string_data(&release), temporary,
                                 cases[i].project_key, cases[i].port_key,
                                 ".release.json"),
                 "the release path of _ownership_paths()");
  }
  jb_string_destroy(&marker);
  jb_string_destroy(&release);
}

/* A project text with every escape of json.dumps(ensure_ascii=True). */
#define PROJECT                                                                \
  "c:\\proj\\\xc5\xbc\xc3\xb3\xc5\x82w \"q\"\t\x7f\xf0\x9f\x98\x80"
#define PROJECT_JSON                                                           \
  "\"c:\\\\proj\\\\\\u017c\\u00f3\\u0142w \\\"q\\\"\\t\\u007f\\ud83d\\ude00\""

static bool load(const jh_monitor_host_t *host, const char *project,
                 const char *port, bool cleanup, jh_monitor_owner_t *owner) {
  bool found = false;
  jh_monitor_owner_destroy(owner);
  (void)jh_monitor_owner_init(owner);
  (void)expect(jh_monitor_owner_load(host, project, port, cleanup, owner,
                                     &found) == HAL_OK,
               "load a marker");
  return found;
}

static void test_register(const char *temporary) {
  fake_t fake = {"", 0, 0, HAL_OK, HAL_OK};
  const jh_monitor_host_t host = {.serial = &windows_rules,
                                  .temporary = temporary,
                                  .identity = fake_identity,
                                  .notify = fake_notify,
                                  .context = &fake};
  jh_monitor_owner_t owner, other;
  jb_string_t error = {0};
  char text[4096];
  if (!expect(jh_monitor_owner_init(&owner) == HAL_OK &&
                  jh_monitor_owner_init(&other) == HAL_OK &&
                  jb_string_init(&error, jb_heap_allocator()) == HAL_OK,
              "start the owners"))
    return;
  const bool registered =
      expect(jh_monitor_owner_register(&host, PROJECT, "com7", 4242, &owner,
                                       &error) == HAL_OK,
             "register a monitor");
  if (registered) {
    (void)expect_text(jb_string_data(&owner.port), "COM7",
                      "the marker holds the resolved port");
    (void)expect(
        owner.pid == 4242 &&
            strcmp(jb_string_data(&owner.process_start), "test:4242") == 0 &&
            strcmp(jb_string_data(&owner.project), PROJECT) == 0 &&
            owner.created_ns > 0,
        "the registered owner");
    read_text(jb_string_data(&owner.marker_path), text, sizeof text);
    (void)expect(matches_number(text, "{\"createdNs\": ",
                                ", \"pid\": 4242, \"port\": \"COM7\", "
                                "\"processStart\": \"test:4242\", "
                                "\"project\": " PROJECT_JSON
                                ", \"version\": 1}\n"),
                 "the marker is json.dumps(payload, sort_keys=True)");
    if (!expect(load(&host, PROJECT, "\\\\.\\com7", true, &other),
                "load a live marker by another spelling of the port"))
      fprintf(stderr, "  marker: %s\n", text);
    (void)expect(other.pid == 4242 && other.created_ns == owner.created_ns &&
                     strcmp(jb_string_data(&other.marker_path),
                            jb_string_data(&owner.marker_path)) == 0 &&
                     strcmp(jb_string_data(&other.release_path),
                            jb_string_data(&owner.release_path)) == 0,
                 "the loaded owner");
    (void)expect(jh_monitor_owner_register(&host, PROJECT, "com7", 5000, &other,
                                           &error) == HAL_EBUSY,
                 "refuse a second monitor of the port");
    (void)expect_text(jb_string_data(&error),
                      "port com7 already belongs to monitor PID 4242",
                      "the conflict message of Python");

    /* Only the owner of the current marker removes it. */
    jh_monitor_owner_destroy(&other);
    (void)jh_monitor_owner_init(&other);
    (void)jb_string_assign(&other.marker_path,
                           jb_string_data(&owner.marker_path),
                           jb_string_size(&owner.marker_path));
    (void)jb_string_assign(&other.process_start, "test:4242", 9);
    other.pid = 1;
    (void)expect(jh_monitor_owner_unregister(&other) == HAL_OK &&
                     exists(jb_string_data(&owner.marker_path)),
                 "keep the marker of another monitor");
    (void)expect(write_text(jb_string_data(&owner.release_path), "{}\n"),
                 "write a release request");
    (void)expect(jh_monitor_owner_unregister(&owner) == HAL_OK &&
                     !exists(jb_string_data(&owner.marker_path)) &&
                     !exists(jb_string_data(&owner.release_path)),
                 "unregister removes the marker and the request");
  }

  /* A restarted process leaves a stale marker. */
  if (expect(jh_monitor_owner_register(&host, PROJECT, "COM7", 4242, &owner,
                                       &error) == HAL_OK,
             "register again") &&
      expect(write_text(jb_string_data(&owner.release_path), "{}\n"),
             "write a release request")) {
    fake.generation = "-restarted";
    (void)expect(!load(&host, PROJECT, "COM7", false, &other) &&
                     exists(jb_string_data(&owner.marker_path)),
                 "a stale marker stays without cleanup");
    (void)expect(!load(&host, PROJECT, "COM7", true, &other) &&
                     !exists(jb_string_data(&owner.marker_path)) &&
                     !exists(jb_string_data(&owner.release_path)),
                 "cleanup removes a stale marker and its request");
    (void)expect(
        write_text(jb_string_data(&owner.marker_path), "{\"version\": 1}"),
        "write an invalid marker");
    (void)expect(jh_monitor_owner_register(&host, PROJECT, "COM7", 4242, &owner,
                                           &error) == HAL_OK,
                 "replace an invalid marker");
    (void)expect(jh_monitor_owner_unregister(&owner) == HAL_OK, "unregister");
    fake.generation = "";
  }

  /* No memory while a live marker or its request is read: Python raises
   * MemoryError and removes nothing. */
  if (expect(jh_monitor_owner_register(&host, PROJECT, "COM7", 4242, &owner,
                                       &error) == HAL_OK,
             "register for failed reads")) {
    bool found = false;
    jh_monitor_owner_destroy(&other);
    (void)jh_monitor_owner_init(&other);
    fail_read = HAL_ENOMEM;
    (void)expect(jh_monitor_owner_load(&host, PROJECT, "COM7", true, &other,
                                       &found) == HAL_ENOMEM &&
                     !found && exists(jb_string_data(&owner.marker_path)),
                 "no memory keeps a live marker");
    (void)expect(load(&host, PROJECT, "COM7", true, &other) &&
                     other.pid == 4242,
                 "the kept marker loads");
    fail_parse = HAL_ENOMEM;
    (void)expect(jh_monitor_owner_load(&host, PROJECT, "COM7", true, &other,
                                       &found) == HAL_ENOMEM &&
                     !found && exists(jb_string_data(&owner.marker_path)),
                 "no memory to parse keeps a live marker");
    jh_monitor_release_t action = JH_MONITOR_RELEASE_NONE;
    (void)expect(write_text(jb_string_data(&owner.release_path),
                            "{\"action\": \"upload\"}\n"),
                 "write a release request");
    fail_read = HAL_ENOMEM;
    (void)expect(jh_monitor_release_action(&owner, &action) == HAL_ENOMEM &&
                     action == JH_MONITOR_RELEASE_NONE,
                 "no memory reads no release request");
    jb_string_t port = {0};
    fail_read = HAL_ENOMEM;
    (void)expect(jb_string_init(&port, jb_heap_allocator()) == HAL_OK &&
                     jh_monitor_preferred_port("", temporary, &port) ==
                         HAL_ENOMEM,
                 "no memory reads no settings");
    fail_read = HAL_OK;
    jb_string_destroy(&port);
    (void)expect(jh_monitor_owner_unregister(&owner) == HAL_OK &&
                     !exists(jb_string_data(&owner.marker_path)),
                 "unregister after failed reads");
  }

  /* A failure after the marker appeared removes it: the next attempt would
   * otherwise find this live process holding the port. */
  fail_publish = HAL_EIO;
  (void)expect(jh_monitor_owner_register(&host, PROJECT, "COM7", 4242, &owner,
                                         &error) == HAL_EIO &&
                   !exists(jb_string_data(&owner.marker_path)),
               "a failed publication removes its marker");
  (void)expect(jh_monitor_owner_register(&host, PROJECT, "COM7", 4242, &owner,
                                         &error) == HAL_OK &&
                   jh_monitor_owner_unregister(&owner) == HAL_OK,
               "register after a failed publication");

  (void)expect(jh_monitor_owner_register(&host, PROJECT, "COM7", 0, &owner,
                                         &error) == HAL_ESTATE &&
                   strcmp(jb_string_data(&error),
                          "cannot determine process start identity for PID "
                          "0") == 0,
               "refuse a process without a start identity");
  fake.identity_status = HAL_EIO;
  (void)expect(jh_monitor_owner_register(&host, PROJECT, "COM7", 4242, &owner,
                                         &error) == HAL_EIO,
               "pass on a failed start identity lookup");
  fake.identity_status = HAL_OK;

  /* An entry that is no marker blocks the exclusive creation. */
  jb_string_t marker = {0}, release = {0};
  (void)jb_string_init(&marker, jb_heap_allocator());
  (void)jb_string_init(&release, jb_heap_allocator());
  if (expect(jh_monitor_paths(&host, PROJECT, "COM7", &marker, &release) ==
                     HAL_OK &&
                 jb_fs_mkdir(jb_string_data(&marker), true) == HAL_OK,
             "occupy the marker path")) {
    (void)expect(jh_monitor_owner_register(&host, PROJECT, "COM7", 4242, &owner,
                                           &error) == HAL_EBUSY,
                 "report an occupied marker path");
    (void)expect_text(jb_string_data(&error),
                      "port COM7 ownership raced with monitor",
                      "the race message of Python");
    (void)expect(jb_fs_remove(jb_string_data(&marker), false) == HAL_OK,
                 "free the marker path");
  }

  /* Markers as _parse_ownership() and the checks of the loader read them. */
  static const struct {
    const char *json;
    bool found;
  } markers[] = {
      {"{\"version\": \"1\", \"pid\": \" 4242 \", \"port\": \"com7\", "
       "\"processStart\": \"test:4242\", \"project\": " PROJECT_JSON
       ", \"createdNs\": true}",
       true},
      {"{\"pid\": 1, \"version\": true, \"port\": \"COM7\", \"processStart\": "
       "\"test:4242\", \"project\": " PROJECT_JSON
       ", \"createdNs\": 1, \"pid\": 4242}",
       true},
      {"{\"version\": 2, \"pid\": 4242, \"port\": \"COM7\", \"processStart\": "
       "\"test:4242\", \"project\": " PROJECT_JSON ", \"createdNs\": 1}",
       false},
      {"{\"version\": 1, \"pid\": 0, \"port\": \"COM7\", \"processStart\": "
       "\"test:0\", \"project\": " PROJECT_JSON ", \"createdNs\": 1}",
       false},
      {"{\"version\": 1, \"pid\": -4242, \"port\": \"COM7\", \"processStart\": "
       "\"test:4242\", \"project\": " PROJECT_JSON ", \"createdNs\": 1}",
       false},
      {"{\"version\": 1, \"pid\": 4242, \"port\": \"COM7\", \"processStart\": "
       "\"\", \"project\": " PROJECT_JSON ", \"createdNs\": 1}",
       false},
      {"{\"version\": 1, \"pid\": 4242, \"port\": \"COM7\", \"processStart\": "
       "\"test:4242\", \"project\": " PROJECT_JSON "}",
       false},
      {"{\"version\": 1, \"pid\": \"0x10\", \"port\": \"COM7\", "
       "\"processStart\": \"test:16\", \"project\": " PROJECT_JSON
       ", \"createdNs\": 1}",
       false},
      {"{\"version\": 1, \"pid\": 4242, \"port\": \"COM8\", \"processStart\": "
       "\"test:4242\", \"project\": " PROJECT_JSON ", \"createdNs\": 1}",
       false},
      {"{\"version\": 1, \"pid\": 4242, \"port\": \"COM7\", \"processStart\": "
       "\"test:4242\", \"project\": \"elsewhere\", \"createdNs\": 1}",
       false},
      {"{\"version\": 1, \"pid\": 4242, \"port\": \"COM7\", \"processStart\": "
       "\"test:4243\", \"project\": " PROJECT_JSON ", \"createdNs\": 1}",
       false},
      /* Python compares whole strings, NUL characters included. */
      {"{\"version\": 1, \"pid\": 4242, \"port\": \"COM7\", \"processStart\": "
       "\"test:4242\\u0000x\", \"project\": " PROJECT_JSON
       ", \"createdNs\": 1}",
       false},
      {"{\"version\": 1, \"pid\": 4242, \"port\": \"COM7\\u0000\", "
       "\"processStart\": \"test:4242\", \"project\": " PROJECT_JSON
       ", \"createdNs\": 1}",
       false},
      {"{\"version\": 1, \"pid\": 4242, \"port\": \"COM7\", \"processStart\": "
       "\"test:4242\", \"project\": \"c:\\\\proj\\\\\\u017c\\u00f3\\u0142w "
       "\\\"q\\\"\\t\\u007f\\ud83d\\ude00\\u0000x\", \"createdNs\": 1}",
       false},
      /* int() strips no U+001C to U+001F, but other Unicode spaces. */
      {"{\"version\": 1, \"pid\": \"\\u001c4242\", \"port\": \"COM7\", "
       "\"processStart\": \"test:4242\", \"project\": " PROJECT_JSON
       ", \"createdNs\": 1}",
       false},
      {"{\"version\": 1, \"pid\": \"\\u00854242\\u3000\", \"port\": \"COM7\", "
       "\"processStart\": \"test:4242\", \"project\": " PROJECT_JSON
       ", \"createdNs\": 1}",
       true},
      {"[1]", false},
      {"{\"version\": 1,", false},
      {"\xff", false},
  };
  for (size_t i = 0; i < COUNTOF(markers); ++i) {
    (void)jb_fs_remove(jb_string_data(&marker), false);
    (void)expect(write_text(jb_string_data(&marker), markers[i].json),
                 "write a marker");
    if (!expect(load(&host, PROJECT, "COM7", true, &other) == markers[i].found,
                "load_monitor_ownership() of a marker"))
      fprintf(stderr, "  marker %s\n", markers[i].json);
    (void)expect(exists(jb_string_data(&marker)) == markers[i].found,
                 "cleanup removes exactly the rejected markers");
    if (markers[i].found)
      (void)expect(other.pid == 4242, "the PID of a loaded marker");
  }
  (void)jh_monitor_owner_unregister(&other);
  jb_string_destroy(&marker);
  jb_string_destroy(&release);
  jh_monitor_owner_destroy(&owner);
  jh_monitor_owner_destroy(&other);
  jb_string_destroy(&error);
}

static void test_release(const char *temporary) {
  fake_t fake = {"", 0, 0, HAL_OK, HAL_OK};
  const jh_monitor_host_t host = {.serial = &windows_rules,
                                  .temporary = temporary,
                                  .identity = fake_identity,
                                  .notify = fake_notify,
                                  .context = &fake};
  jh_monitor_owner_t owner;
  jb_string_t error = {0};
  char text[4096];
  jh_monitor_release_t action = JH_MONITOR_RELEASE_NONE;
  if (!expect(jh_monitor_owner_init(&owner) == HAL_OK &&
                  jb_string_init(&error, jb_heap_allocator()) == HAL_OK,
              "start an owner") ||
      !expect(jh_monitor_paths(&host, "", "COM3", &owner.marker_path,
                               &owner.release_path) == HAL_OK &&
                  write_text(jb_string_data(&owner.release_path),
                             "{\"version\": 1, \"pid\": 4242, "
                             "\"processStart\": \"test:4242\", \"port\": "
                             "\"COM3\", \"action\": \"upload\"}"),
              "leave a release request of an earlier monitor") ||
      !expect(jh_monitor_owner_register(&host, "", "COM3", 4242, &owner,
                                        &error) == HAL_OK,
              "register a monitor")) {
    jh_monitor_owner_destroy(&owner);
    jb_string_destroy(&error);
    return;
  }
  (void)expect(jh_monitor_release_action(&owner, &action) == HAL_OK &&
                   action == JH_MONITOR_RELEASE_NONE,
               "registration drops an earlier release request");
  (void)expect(jh_monitor_release_request(
                   &host, &owner, JH_MONITOR_RELEASE_UPLOAD) == HAL_OK &&
                   fake.notified == 4242 && fake.notifications == 1,
               "request a release for an upload");
  read_text(jb_string_data(&owner.release_path), text, sizeof text);
  (void)expect(matches_number(text,
                              "{\"action\": \"upload\", \"pid\": 4242, "
                              "\"port\": \"COM3\", \"processStart\": "
                              "\"test:4242\", \"requestedNs\": ",
                              ", \"version\": 1}\n"),
               "the release request is json.dumps(payload, sort_keys=True)");
  (void)expect(jh_monitor_release_action(&owner, &action) == HAL_OK &&
                   action == JH_MONITOR_RELEASE_UPLOAD,
               "read an upload request");
  (void)expect(jh_monitor_release_request(
                   &host, &owner, JH_MONITOR_RELEASE_REPLACE) == HAL_OK &&
                   jh_monitor_release_action(&owner, &action) == HAL_OK &&
                   action == JH_MONITOR_RELEASE_REPLACE,
               "request a release for a replacing monitor");
  (void)expect(jh_monitor_release_request(
                   &host, &owner, JH_MONITOR_RELEASE_NONE) == HAL_EINVAL,
               "refuse an unknown release action");
  fake.generation = "-restarted";
  (void)expect(jh_monitor_release_request(
                   &host, &owner, JH_MONITOR_RELEASE_UPLOAD) == HAL_ENOENT &&
                   fake.notifications == 2,
               "a restarted owner gets no request (ProcessLookupError)");
  (void)expect(jh_monitor_release_action(&owner, &action) == HAL_OK &&
                   action == JH_MONITOR_RELEASE_REPLACE,
               "the refused request leaves the previous one");
  fake.generation = "";
  fake.notify_status = HAL_EPERM;
  (void)expect(jh_monitor_release_request(
                   &host, &owner, JH_MONITOR_RELEASE_UPLOAD) == HAL_EPERM,
               "report a refused notification");

  static const struct {
    const char *json;
    jh_monitor_release_t action;
  } requests[] = {
      {"{\"version\": \"1\", \"pid\": 4242, \"processStart\": \"test:4242\", "
       "\"port\": \"com3\", \"action\": \"replace\"}",
       JH_MONITOR_RELEASE_REPLACE},
      {"{\"version\": 2, \"pid\": 4242, \"processStart\": \"test:4242\", "
       "\"port\": \"COM3\", \"action\": \"upload\"}",
       JH_MONITOR_RELEASE_NONE},
      {"{\"version\": 1, \"pid\": 4243, \"processStart\": \"test:4242\", "
       "\"port\": \"COM3\", \"action\": \"upload\"}",
       JH_MONITOR_RELEASE_NONE},
      {"{\"version\": 1, \"pid\": 4242, \"processStart\": \"test:1\", "
       "\"port\": \"COM3\", \"action\": \"upload\"}",
       JH_MONITOR_RELEASE_NONE},
      {"{\"version\": 1, \"pid\": 4242, \"processStart\": \"test:4242\", "
       "\"port\": \"COM4\", \"action\": \"upload\"}",
       JH_MONITOR_RELEASE_NONE},
      {"{\"version\": 1, \"pid\": 4242, \"processStart\": \"test:4242\", "
       "\"port\": \"COM3\", \"action\": \"flash\"}",
       JH_MONITOR_RELEASE_NONE},
      {"{\"pid\": 4242, \"processStart\": \"test:4242\", \"port\": \"COM3\", "
       "\"action\": \"upload\"}",
       JH_MONITOR_RELEASE_NONE},
      {"{\"version\": 1, \"pid\": 4242, \"processStart\": \"test:4242\", "
       "\"port\": \"COM3\"}",
       JH_MONITOR_RELEASE_NONE},
      {"\"upload\"", JH_MONITOR_RELEASE_NONE},
      /* Python compares whole strings, NUL characters included. */
      {"{\"version\": 1, \"pid\": 4242, \"processStart\": \"test:4242\", "
       "\"port\": \"COM3\", \"action\": \"upload\\u0000\"}",
       JH_MONITOR_RELEASE_NONE},
      {"{\"version\": 1, \"pid\": 4242, \"processStart\": "
       "\"test:4242\\u0000x\", \"port\": \"COM3\", \"action\": \"upload\"}",
       JH_MONITOR_RELEASE_NONE},
      {"{\"version\": 1, \"pid\": 4242, \"processStart\": \"test:4242\", "
       "\"port\": \"COM3\\u0000\", \"action\": \"upload\"}",
       JH_MONITOR_RELEASE_NONE},
      /* int() strips no U+001C to U+001F. */
      {"{\"version\": 1, \"pid\": \"\\u001c4242\", \"processStart\": "
       "\"test:4242\", \"port\": \"COM3\", \"action\": \"upload\"}",
       JH_MONITOR_RELEASE_NONE},
      {"{\"version\": 1, \"pid\": \" 4242\\u0085\", \"processStart\": "
       "\"test:4242\", \"port\": \"COM3\", \"action\": \"upload\"}",
       JH_MONITOR_RELEASE_UPLOAD},
  };
  for (size_t i = 0; i < COUNTOF(requests); ++i) {
    (void)expect(
        write_text(jb_string_data(&owner.release_path), requests[i].json),
        "write a release request");
    if (!expect(jh_monitor_release_action(&owner, &action) == HAL_OK &&
                    action == requests[i].action,
                "monitor_release_action() of a request"))
      fprintf(stderr, "  request %s\n", requests[i].json);
  }
  (void)expect(jh_monitor_owner_unregister(&owner) == HAL_OK &&
                   jh_monitor_release_action(&owner, &action) == HAL_OK &&
                   action == JH_MONITOR_RELEASE_NONE,
               "no request after unregistering");
  jh_monitor_owner_destroy(&owner);
  jb_string_destroy(&error);
}

static bool set_environment(const char *name, const char *value) {
#ifdef _WIN32
  return _putenv_s(name, value != NULL ? value : "") == 0;
#else
  return value != NULL ? setenv(name, value, 1) == 0 : unsetenv(name) == 0;
#endif
}

#ifndef _WIN32
/* Keep the exited child in /proc until the caller reaps it. Unlike an
 * absent PID, this gives us a successful read of zero bytes. */
static void check_empty_cmdline(pid_t child, jb_string_t *text) {
  siginfo_t info = {0};
  if (!expect(child > 0 &&
                  waitid(P_PID, (id_t)child, &info, WEXITED | WNOWAIT) == 0,
              "wait for the child without reaping it"))
    return;
  (void)expect(jh_process_command_line(jh_process_id(), text) == HAL_OK &&
                   jb_string_size(text) > 0 &&
                   jh_process_command_line((uint32_t)child, text) == HAL_OK &&
                   jb_string_size(text) == 0,
               "an empty command line clears the previous result");
}
#endif

static void test_process(const char *temporary) {
  jb_string_t text = {0}, again = {0}, old = {0};
  if (!expect(jb_string_init(&text, jb_heap_allocator()) == HAL_OK &&
                  jb_string_init(&again, jb_heap_allocator()) == HAL_OK &&
                  jb_string_init(&old, jb_heap_allocator()) == HAL_OK,
              "start strings"))
    return;
  const uint32_t self = jh_process_id();
#ifdef _WIN32
  static const char prefix[] = "windows:";
#else
  static const char prefix[] = "linux:";
#endif
  (void)expect(jh_process_start_identity(self, &text) == HAL_OK &&
                   strncmp(jb_string_data(&text), prefix, strlen(prefix)) ==
                       0 &&
                   jh_process_start_identity(self, &again) == HAL_OK &&
                   strcmp(jb_string_data(&text), jb_string_data(&again)) == 0,
               "a stable start identity of this process");
  (void)expect(jh_process_start_identity(0, &text) == HAL_OK &&
                   jb_string_size(&text) == 0 &&
                   jh_process_start_identity(UINT32_MAX, &text) == HAL_OK &&
                   jb_string_size(&text) == 0,
               "no start identity of a missing process");
  (void)expect(jh_process_command_line(self, &text) == HAL_OK &&
                   strstr(jb_string_data(&text), "jh_monitor_test") != NULL,
               "the command line of this process");
#ifndef _WIN32
  char arguments[2200];
  (void)snprintf(arguments, sizeof arguments, "jh_monitor_test %s",
                 work_argument);
  (void)expect(strstr(jb_string_data(&text), arguments) != NULL,
               "arguments of the command line are separated by spaces");
#endif
  (void)expect(jh_process_command_line(0, &text) == HAL_OK &&
                   jb_string_size(&text) == 0,
               "no command line of a missing process");
#ifdef _WIN32
  SetLastError(ERROR_ACCESS_DENIED); /* no error of an earlier call */
  (void)expect(jh_process_terminate(0) == HAL_ENOENT, "terminate no process");
  (void)expect(jh_process_request_release(self) == HAL_EUNSUPPORTED,
               "Windows has no release signal");
#else
  /* PID 0 must not reach kill(), which would signal the process group: a
   * child in a session of its own tries, and only it would end. */
  const pid_t lone = fork();
  if (lone == 0) {
    (void)setsid();
    _exit(jh_process_terminate(0) == HAL_ENOENT &&
                  jh_process_request_release(0) == HAL_ENOENT
              ? 0
              : 1);
  }
  check_empty_cmdline(lone, &text);
  int lone_status = 0;
  (void)expect(lone > 0 && waitpid(lone, &lone_status, 0) == lone &&
                   WIFEXITED(lone_status) && WEXITSTATUS(lone_status) == 0,
               "signal no process group for PID 0");
  /* A command line past the 1 MiB read of other /proc files, within the
   * arguments execve() takes. */
  enum { PIECES = 10, PIECE = 120 * 1024 };
  char *piece = malloc(PIECE + 1);
  if (sysconf(_SC_ARG_MAX) >= 3L * 1024 * 1024 / 2 &&
      expect(piece != NULL, "allocate a long argument")) {
    memset(piece, 'a', PIECE);
    piece[PIECE] = '\0';
    static char shell[] = "sh", option[] = "-c", script[] = "sleep 30";
    char *command[PIECES + 4] = {shell, option, script};
    for (size_t i = 0; i < PIECES; ++i)
      command[3 + i] = piece;
    const pid_t big = fork();
    if (big == 0) {
      execv("/bin/sh", command);
      _exit(127);
    }
    const size_t wanted = strlen("sh -c sleep 30") + PIECES * (PIECE + 1u);
    size_t length = 0;
    for (int tries = 0; big > 0 && tries < 500 && length != wanted; ++tries) {
      length = jh_process_command_line((uint32_t)big, &text) == HAL_OK
                   ? jb_string_size(&text)
                   : 0;
      const struct timespec pause = {0, 10 * 1000 * 1000};
      if (length != wanted)
        (void)nanosleep(&pause, NULL);
    }
    (void)expect(length == wanted, "a command line past 1 MiB");
    if (big > 0) {
      (void)kill(big, SIGKILL);
      (void)waitpid(big, NULL, 0);
    }
  }
  free(piece);
  jb_file_data_t boot = {0};
  if (expect(jb_file_read("/proc/sys/kernel/random/boot_id", 4096, &boot) ==
                     HAL_OK &&
                 boot.length > 1,
             "read the boot ID")) {
    char wanted[128];
    (void)snprintf(wanted, sizeof wanted, "linux:%.*s:", (int)(boot.length - 1),
                   (const char *)boot.data);
    (void)expect(strncmp(jb_string_data(&again), wanted, strlen(wanted)) == 0,
                 "the start identity names the boot");
  }
  jb_file_release(&boot);
  /* SIGTERM and SIGUSR1 end a child that does not handle them. */
  const int signals[] = {SIGTERM, SIGUSR1};
  for (size_t i = 0; i < COUNTOF(signals); ++i) {
    const pid_t child = fork();
    if (child == 0) {
      for (;;)
        pause();
    }
    if (!expect(child > 0, "start a child process"))
      continue;
    jb_string_t start = {0};
    (void)jb_string_init(&start, jb_heap_allocator());
    (void)expect(jh_process_start_identity((uint32_t)child, &start) == HAL_OK &&
                     jb_string_size(&start) != 0 &&
                     strcmp(jb_string_data(&start), jb_string_data(&again)) !=
                         0,
                 "a child has its own start identity");
    const hal_status_t sent = signals[i] == SIGTERM
                                  ? jh_process_terminate((uint32_t)child)
                                  : jh_process_request_release((uint32_t)child);
    int status = 0;
    if (sent != HAL_OK)
      (void)kill(child, SIGKILL);
    (void)expect(sent == HAL_OK && waitpid(child, &status, 0) == child &&
                     WIFSIGNALED(status) && WTERMSIG(status) == signals[i],
                 "send the signal of the Python adapter");
    (void)expect(jh_process_start_identity((uint32_t)child, &start) == HAL_OK &&
                     jb_string_size(&start) == 0,
                 "an ended child has no start identity");
    (void)expect(jh_process_terminate((uint32_t)child) == HAL_ENOENT,
                 "terminate an ended child");
    jb_string_destroy(&start);
  }
#endif

  /* tempfile.gettempdir(): TMPDIR first, made absolute and normal. */
  jh_failure_t failure;
  jh_failure_init(&failure);
  bool had = false;
  char spelled[2048], missing[2048];
  (void)snprintf(spelled, sizeof spelled, "%s/./sub/..", temporary);
  (void)snprintf(missing, sizeof missing, "%s/missing", temporary);
  (void)jh_process_environment("TMPDIR", &old, &had);
  if (expect(set_environment("TMPDIR", spelled), "set TMPDIR")) {
    (void)expect(jh_process_temp_directory(&text, &failure) == HAL_OK,
                 "find the temporary directory");
    for (char *p = (char *)jb_string_data(&text); *p; ++p)
      if (*p == '\\')
        *p = '/';
    char wanted[2048];
    (void)snprintf(wanted, sizeof wanted, "%s", temporary);
    for (char *p = wanted; *p; ++p)
      if (*p == '\\')
        *p = '/';
    (void)expect_text(jb_string_data(&text), wanted,
                      "TMPDIR as os.path.abspath() spells it");
  }
  if (expect(set_environment("TMPDIR", missing), "set TMPDIR")) {
    (void)expect(jh_process_temp_directory(&text, &failure) == HAL_OK &&
                     strstr(jb_string_data(&text), "missing") == NULL,
                 "skip a TMPDIR that cannot hold entries");
  }
  /* Python keeps "." and finds the markers in the working directory. */
  if (expect(set_environment("TMPDIR", ".") &&
                 jh_working_directory(&again, &failure) == HAL_OK,
             "set TMPDIR to the working directory"))
    (void)expect(jh_process_temp_directory(&text, &failure) == HAL_OK &&
                     strcmp(jb_string_data(&text), jb_string_data(&again)) == 0,
                 "TMPDIR . is the working directory");
  (void)set_environment("TMPDIR", had ? jb_string_data(&old) : NULL);
  jh_failure_destroy(&failure);
  jb_string_destroy(&text);
  jb_string_destroy(&again);
  jb_string_destroy(&old);
}

int main(int argc, char **argv) {
  jb_temp_dir_t *temporary = NULL;
  if (argc != 2 || jb_temp_dir_create(argv[1], &temporary) != HAL_OK)
    return 2;
  work_argument = argv[1];
  const char *root = jb_temp_dir_path(temporary);
  test_paths(root);
  test_register(root);
  test_release(root);
  test_process(root);
  (void)expect(jb_temp_dir_remove(&temporary) == HAL_OK,
               "remove the work directory");
  return expect_exit_status();
}
