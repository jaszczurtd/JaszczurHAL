#include "hal/core/jh_endian.h"
#include "jh_firmware_read.h"
#include "jh_firmware_upload.h"
#include <jb/filesystem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <aclapi.h>
#include <windows.h>
#else
#include <sys/stat.h>
#endif

static unsigned failures;
static jb_string_t last_error;
static void expect(bool condition, const char *message) {
  if (!condition) {
    (void)fprintf(stderr, "firmware: %s\n", message);
    ++failures;
  }
}

static const unsigned char upload_elf[52] = {0x7f, 'E', 'L',      'F',      1,
                                             1,    1,   [16] = 2, [18] = 40};
static const char upload_source[] = "source firmware.elf";
static const char flash_data[] = "data outside the firmware image";
#ifndef _WIN32
static const char upload_tmp_name[] = "tcl $[]\"\\ path";
#endif

static int fake_openocd_upload(int argc, char **argv) {
  const bool selected = argc == 13;
  if ((!selected && argc != 11) ||
      strcmp(argv[8],
             "reset_config srst_only srst_nogate connect_assert_srst") ||
      strcmp(argv[6], "fixture target.cfg"))
    return 73;
  if (selected && strcmp(argv[10], "adapter serial PROBE-1"))
    return 74;
  const char *script = argv[argc - 1];
  static const char prefix[] = "set image \"";
  if (strncmp(script, prefix, sizeof prefix - 1) ||
      strstr(script, upload_source) || !strstr(script, "reset init;") ||
      !strstr(script, "flash write_image erase $image;") ||
      !strstr(script, "verify_image $image;") || !strstr(script, "reset run") ||
      !strstr(script, "shutdown error"))
    return 75;
  char file[4096];
  size_t used = 0;
  const char *part = script + sizeof prefix - 1;
  for (; *part && *part != '"' && used < sizeof file - 1; ++part) {
    if (*part == '\\') {
      ++part;
      if (!*part || !strchr("\\\"$[]", *part))
        return 76;
    } else if (strchr("$[]", *part)) {
      return 76;
    }
    file[used++] = *part;
  }
  if (strncmp(part, "\"; if {[catch", sizeof "\"; if {[catch" - 1))
    return 76;
  file[used] = '\0';
#ifndef _WIN32
  const char *tmp = getenv("TMPDIR");
  if (tmp != NULL && strstr(tmp, upload_tmp_name) != NULL &&
      strncmp(file, tmp, strlen(tmp)) != 0)
    return 76;
#endif
  jb_file_data_t image = {0};
  const bool matches =
      jb_file_read(file, sizeof upload_elf, &image) == HAL_OK &&
      image.length == sizeof upload_elf &&
      memcmp(image.data, upload_elf, sizeof upload_elf) == 0;
  jb_file_release(&image);
  return matches ? 0 : 77;
}

static int fake_picotool_write(int argc, char **argv) {
  const bool load = strcmp(argv[1], "load") == 0;
  const bool verify = strcmp(argv[1], "verify") == 0;
  if ((!load && !verify && argc != 4) || (load && argc != 11) ||
      (verify && argc != 9) || strcmp(argv[argc - 2], "--ser"))
    return 78;
  const bool fail_verify = strcmp(argv[argc - 1], "VERIFY-FAIL") == 0;
  if (!fail_verify && strcmp(argv[argc - 1], "PROBE-1"))
    return 79;
  const char *marker = load ? "ran-load" : verify ? "ran-verify" : "ran-reboot";
  FILE *trace = fopen(marker, "wb");
  if (trace == NULL || fclose(trace) != 0)
    return 80;
  if (!load && !verify)
    return 0;
  if (load && (strcmp(argv[2], "--ignore-partitions") || strcmp(argv[3], "-v")))
    return 81;
  const int file = load ? 4 : 2;
  if (strstr(argv[file], "fixture data.whx") || strcmp(argv[file + 1], "-t") ||
      strcmp(argv[file + 2], "bin") || strcmp(argv[file + 3], "-o") ||
      strcmp(argv[file + 4], "0x10200000"))
    return 82;
  jb_file_data_t image = {0};
  const bool matches =
      jb_file_read(argv[file], sizeof flash_data, &image) == HAL_OK &&
      image.length == sizeof flash_data - 1 &&
      memcmp(image.data, flash_data, image.length) == 0;
  jb_file_release(&image);
  if (!matches)
    return 83;
  return verify && fail_verify ? 7 : 0;
}

/* A deliberately strict substitute for the three external readers. Independent
 * addresses and argument spellings catch wrong target/range/device selection.
 */
static int reader(int argc, char **argv) {
  const char *mode = "OK";
  const char *filename = "firmware.bin";
  char stm_filename[160] = {0}, stm_command[384];
  bool partial = false;
  if (strcmp(argv[1], "save") == 0) {
    partial = argc > 4 && strcmp(argv[3], "0x12340080") == 0;
    if (argc > 5)
      filename = argv[5];
    if ((argc != 10 && argc != 11) || strcmp(argv[2], "-r") ||
        (!partial && strcmp(argv[3], "0x12340000")) ||
        strcmp(argv[4], "0x12340100") || strcmp(argv[6], "-t") ||
        strcmp(argv[7], "bin") || strcmp(argv[8], "--ser") ||
        (argc == 11 && strcmp(argv[10], "-F")))
      return 61;
    mode = argv[9];
  } else if (strcmp(argv[1], "-c") == 0) {
    static const char prefix[] = "init; halt; flash read_bank 0 ";
    if (argc == 11 && !strncmp(argv[10], prefix, strlen(prefix))) {
      const char *start = argv[10] + strlen(prefix);
      const char *end = strchr(start, ';');
      if (end && (size_t)(end - start) < sizeof stm_filename) {
        memcpy(stm_filename, start, (size_t)(end - start));
        filename = stm_filename;
      }
    }
    (void)snprintf(stm_command, sizeof stm_command,
                   "init; halt; flash read_bank 0 %s; resume; shutdown",
                   filename);
    if (argc != 11 ||
        strcmp(argv[2],
               "gdb_port disabled; tcl_port disabled; telnet_port disabled") ||
        strcmp(argv[3], "-f") || strcmp(argv[4], "interface/stlink.cfg") ||
        strcmp(argv[5], "-f") || strcmp(argv[6], "target/stm32g4x.cfg") ||
        strcmp(argv[7], "-c") || strcmp(argv[8], "adapter serial OK") ||
        strcmp(argv[9], "-c") || strcmp(argv[10], stm_command))
      return 62;
  } else if (strcmp(argv[1], "-m") == 0) {
    const int shift = argc == 17 ? 2 : 0;
    if (argc == 15 || argc == 17)
      filename = argv[14 + shift];
    if ((argc != 15 && argc != 17) || strcmp(argv[2], "esptool") ||
        strcmp(argv[3], "--chip") || strcmp(argv[4], "esp32s3") ||
        strcmp(argv[5], "--port") ||
        (strcmp(argv[6], "fixture-port") && strcmp(argv[6], "fast-port")) ||
        (shift &&
         (strcmp(argv[7], "--baud") ||
          strcmp(argv[8],
                 !strcmp(argv[6], "fast-port") ? "921600" : "115200"))) ||
        strcmp(argv[7 + shift], "--before") ||
        strcmp(argv[8 + shift], "default-reset") ||
        strcmp(argv[9 + shift], "--after") ||
        strcmp(argv[10 + shift], "hard-reset") ||
        strcmp(argv[11 + shift], "read-flash") ||
        strcmp(argv[12 + shift], "0x0") || strcmp(argv[13 + shift], "ALL"))
      return 63;
  } else {
    return 64;
  }
  if (strcmp(mode, "WAIT") == 0) {
    const time_t until = time(NULL) + 3;
    while (time(NULL) < until) {
    }
    return 65;
  }
  /* Old and corrected staging names, for running regressions on both. */
  if (strcmp(filename, "firmware.bin") && strncmp(filename, "../.jb-dir-", 11))
    return 70;
  FILE *file = fopen(filename, "wb");
  if (file == NULL)
    return 66;
#ifdef _WIN32
  PSECURITY_DESCRIPTOR descriptor = NULL;
  PACL access = NULL;
  const DWORD security = GetNamedSecurityInfoA(
      (char *)filename, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL,
      &access, NULL, &descriptor);
  const bool private_file =
      security == ERROR_SUCCESS && access && access->AceCount == 1;
  if (descriptor)
    (void)LocalFree(descriptor);
  if (!private_file) {
    (void)fclose(file);
    (void)fprintf(stderr, "reader staging does not have a private DACL\n");
    return 71;
  }
#else
  struct stat metadata;
  if (strcmp(filename, "firmware.bin") &&
      (stat(filename, &metadata) != 0 || (metadata.st_mode & 0777) != 0600)) {
    (void)fclose(file);
    return 71;
  }
#endif
  const unsigned length = partial                      ? 128u
                          : strcmp(argv[1], "-m") == 0 ? 1024u * 1024u
                          : strcmp(mode, "SHORT") == 0 ? 255u
                          : strcmp(mode, "LONG") == 0  ? 257u
                                                       : 256u;
  for (unsigned i = 0; i < length; ++i)
    if (fputc((int)(i & 255u), file) == EOF) {
      (void)fclose(file);
      return 67;
    }
  if (fclose(file) != 0)
    return 68;
  (void)puts("complete");
  return strcmp(mode, "FAIL") == 0 ? 69 : 0;
}

static const char *owned(jb_vector_t *strings, jb_json_span_t text) {
  expect(jh_list_push(strings, text) == HAL_OK, "store test path");
  return jb_string_data(jh_list_at(strings, jb_vector_size(strings) - 1));
}
static const char *path(jb_vector_t *strings, const char *base,
                        const char *name) {
  jb_string_t result = {0};
  (void)jb_string_init(&result, jb_heap_allocator());
  expect(jh_path_join(base, name, &result) == HAL_OK, "join path");
  const char *out = owned(strings, jh_string_span(&result));
  jb_string_destroy(&result);
  return out;
}
static void write_bytes(const char *file, const void *bytes, size_t length) {
  bool changed = false;
  expect(jb_file_write_atomic(file, bytes, length, false, &changed) == HAL_OK,
         "write fixture");
}
static void write_text(const char *file, const char *text) {
  write_bytes(file, text, strlen(text));
}

static void check_upload(jb_vector_t *strings, const char *directory,
                         const char *tool) {
  const char *source = path(strings, directory, upload_source);
  write_bytes(source, upload_elf, sizeof upload_elf);
  jh_firmware_upload_options_t options = {.base = directory,
                                          .file = source,
                                          .tool = tool,
                                          .interface_file = "fixture probe.cfg",
                                          .target_file = "fixture target.cfg",
                                          .serial = "PROBE-1",
                                          .timeout_ms = 5000};
  jh_failure_t failure;
  jb_process_result_t process;
  jh_failure_init(&failure);
  expect(jh_firmware_upload(&options, &process, &failure) == HAL_OK &&
             process.exited && process.exit_code == 0,
         "OpenOCD verifies a private copy for the selected probe");
  options.serial = NULL;
  expect(jh_firmware_upload(&options, &process, &failure) == HAL_OK,
         "default probe selection works without an adapter serial");
  options.target_file = "fail program.cfg";
  expect(jh_firmware_upload(&options, &process, &failure) == HAL_EIO &&
             process.exited && process.exit_code == 73,
         "OpenOCD failure propagates to the caller");
  jh_failure_destroy(&failure);
  jh_failure_init(&failure);
  options.target_file = "fixture target.cfg";
  write_text(source, "bad ELF");
  expect(jh_firmware_upload(&options, &process, &failure) == HAL_EINVAL &&
             !process.started,
         "invalid firmware is refused before starting OpenOCD");
  jh_failure_destroy(&failure);
}
static void cache(jb_vector_t *strings, const char *build, const char *project,
                  const char *target, const char *tool) {
  jb_string_t text = {0};
  (void)jb_string_init(&text, jb_heap_allocator());
  expect(jh_join(&text,
                 JH_PARTS(jh_span("JH_PROJECT_DIR:PATH="), jh_span(project),
                          jh_span("\nJH_ASSEMBLY:STRING=fixture\nJH_VARIANT:"
                                  "STRING=\nJH_TARGET:STRING="),
                          jh_span(target), jh_span("\nJH_ARTIFACT_DIR:PATH="),
                          jh_span(build),
                          jh_span("\nJH_PICOTOOL_EXECUTABLE:FILEPATH="),
                          jh_span(tool), jh_span("\nOPENOCD_BIN:FILEPATH="),
                          jh_span(tool),
                          jh_span("\nOPENOCD_INTERFACE:STRING=interface/"
                                  "stlink.cfg\nOPENOCD_TARGET:STRING=target/"
                                  "stm32g4x.cfg\n"))) == HAL_OK,
         "compose cache");
  write_bytes(path(strings, build, "CMakeCache.txt"), jb_string_data(&text),
              jb_string_size(&text));
  jb_string_destroy(&text);
}
static jh_firmware_result_t run(const jh_firmware_options_t *options,
                                hal_status_t expected) {
  jh_failure_t error;
  jh_json_location_t location;
  jh_failure_init(&error);
  jh_json_location_init(&location);
  jh_firmware_result_t result;
  const hal_status_t status =
      jh_firmware_read(options, &result, &location, &error);
  if (status != expected)
    (void)fprintf(stderr, "expected %s, got %s: %s\n",
                  hal_status_to_string(expected), hal_status_to_string(status),
                  jb_string_data(&error.message));
  expect(status == expected, "read status");
  expect(jb_string_assign(&last_error, jb_string_data(&error.message),
                          jb_string_size(&error.message)) == HAL_OK,
         "retain error message");
  jh_failure_destroy(&error);
  jh_json_location_destroy(&location);
  return result;
}
static void unchanged(const char *output) {
  jb_file_data_t data = {0};
  expect(jb_file_read(output, 1024, &data) == HAL_OK && data.length == 8 &&
             memcmp(data.data, "previous", 8) == 0,
         "failure preserves previous output");
  jb_file_release(&data);
}
static bool canceled(void *context) {
  unsigned *calls = context;
  return ++*calls > 1;
}
static bool cancel_before_read(void *context) {
  (void)context;
  return true;
}

static hal_status_t block_publication(void *context, jb_process_stream_t stream,
                                      const unsigned char *data,
                                      size_t length) {
  (void)stream;
  (void)data;
  if (length) {
    const char *output = context;
    expect(jb_fs_mkdir(output, false) == HAL_OK,
           "block destination after read");
  }
  return HAL_OK;
}

static void output_failures(jb_vector_t *strings,
                            const jh_firmware_options_t *initial) {
  jh_firmware_options_t options = *initial;
  const char *directory = path(strings, options.project, "destination");
  options.output = path(strings, directory, "backup.bin");
  /* Missing parents still work; a read-only parent must prevent tool launch. */
  (void)run(&options, HAL_OK);
  expect(jb_fs_remove(options.output, false) == HAL_OK,
         "remove destination fixture");
#ifndef _WIN32
  expect(chmod(directory, 0555) == 0, "make destination read-only");
  FILE *probe = fopen(options.output, "wb");
  if (probe == NULL) {
    const jh_firmware_result_t denied = run(&options, HAL_EPERM);
    expect(!denied.attempted && !strcmp(denied.device_state, "unchanged"),
           "unwritable destination rejected before touching hardware");
    expect(strstr(jb_string_data(&last_error), options.output) != NULL,
           "destination failure names output");
  } else {
    (void)fclose(probe);
    expect(jb_fs_remove(options.output, false) == HAL_OK,
           "remove privilege probe");
    (void)fprintf(
        stderr,
        "permission test skipped: filesystem permits writes despite 0555\n");
  }
  expect(chmod(directory, 0700) == 0, "restore destination access");
#endif
  options.log = block_publication;
  options.context = (void *)options.output;
  const jh_firmware_result_t failed = run(&options, HAL_ETYPE);
  expect(failed.attempted && !failed.published &&
             !strcmp(failed.device_state, "bootsel"),
         "publication failure keeps completed tool state");
  const char *marker = strstr(jb_string_data(&last_error), "retained at ");
  expect(marker != NULL && strstr(jb_string_data(&last_error), options.output),
         "publication failure names destination and recovery file");
  if (marker) {
    const char *saved = marker + strlen("retained at ");
    jb_file_data_t bytes = {0};
    expect(jb_file_read(saved, 256, &bytes) == HAL_OK && bytes.length == 256,
           "complete dump survives publication failure");
    for (size_t i = 0; i < bytes.length; ++i)
      expect(bytes.data[i] == (unsigned char)i, "retained dump bytes");
    jb_file_release(&bytes);
    expect(jb_fs_remove(saved, false) == HAL_OK,
           "remove recovered dump fixture");
  }
  expect(jb_fs_remove(directory, true) == HAL_OK, "remove output fixtures");
}

static hal_status_t cli_output(void *context, jb_process_stream_t stream,
                               const unsigned char *data, size_t length) {
  jb_string_t *text = context;
  if (stream != JB_PROCESS_STDOUT)
    return HAL_OK;
  if (length > 65536 - jb_string_size(text))
    return HAL_EOVERFLOW;
  return jb_string_append(text, (const char *)data, length);
}

static void check_data_cli(jb_vector_t *strings, const char *work,
                           const char *tool, const char *jh) {
  const char *project = path(strings, work, "flash data project");
  const char *build = path(strings, project, ".build/fixture");
  cache(strings, build, project, "rp2040", tool);
  const char *manifest =
      path(strings, project, ".vscode/jaszczurhal.project.json");
  const char *local = path(strings, project, ".vscode/jaszczurhal.local.json");
  write_text(manifest, "{\"assembly\":\"different-default\"}");
  write_text(local,
             "{\n // Select the completed build\n \"assembly\":\"fixture\"}\n");
  write_text(path(strings, build, "firmware.elf.map"),
             "Memory Configuration\n"
             "FLASH 0x10000000 0x3fe000 xr\n"
             "Linker script and memory map\n"
             "0x10000000 __jh_flash_device_start = __flash_binary_start\n"
             "0x00400000 __jh_flash_device_size = 0x400000\n"
             "0x10080020 PROVIDE (__flash_binary_end = .)\n");
  write_text(path(strings, build, "jh_flash_data.json"),
             "{\"address\":270532608,\"flashSize\":4194304,"
             "\"reservedTailSize\":8192,\"file\":\"fixture data.whx\"}");
  write_text(path(strings, project, "fixture data.whx"), flash_data);
  const char *marker = path(strings, project, "ran-reboot");
  const char *loaded = path(strings, project, "ran-load");
  const char *verified = path(strings, project, "ran-verify");
  struct {
    const char *serial, *option, *diagnostic;
    uint32_t exit_code;
    bool no_usb, reboot;
  } cases[] = {
      {"PROBE-1", "--dry-run", "\"reboot\"", 0, true, false},
      {"PROBE-1", "--address=0x10080021", "overlaps the firmware image", 2,
       true, false},
      {"PROBE-1", "--address=0x103fdfff", "overlaps the reserved tail", 2, true,
       false},
      {"PROBE-1", "--reserved-tail-size=4096", "cannot be smaller", 2, true,
       false},
      {"PROBE-1", "--flash-size=2097152", "beyond the flash range", 2, true,
       false},
      {"VERIFY-FAIL", NULL, "picotool failed", 7, false, false},
      {"PROBE-1", "--no-reboot", "\"status\":\"HAL_OK\"", 0, false, false},
      {"PROBE-1", NULL, "\"status\":\"HAL_OK\"", 0, false, true}};
  for (size_t i = 0; i < COUNTOF(cases); ++i) {
    if (i == 1) {
      expect(jb_fs_remove(local, false) == HAL_OK, "remove local assembly");
      write_text(manifest, "{\"assembly\":\"fixture\"}");
    }
    (void)jb_fs_remove(marker, false);
    (void)jb_fs_remove(loaded, false);
    (void)jb_fs_remove(verified, false);
    const char *args[] = {
        "firmware",  "write",         "--root",   project,
        "--project", project,         "--serial", cases[i].serial,
        "--json",    cases[i].option, NULL};
    jb_string_t text = {0};
    (void)jb_string_init(&text, jb_heap_allocator());
    const jb_process_options_t process = {jh,    args,       project, NULL,
                                          10000, cli_output, NULL,    &text};
    jb_process_result_t child;
    const hal_status_t status = jb_process_run(&process, &child);
    const bool success = status == HAL_OK && child.exited &&
                         child.exit_code == cases[i].exit_code;
    if (!success || !strstr(jb_string_data(&text), cases[i].diagnostic))
      (void)fprintf(stderr, "flash data case %zu: %s\n", i,
                    jb_string_data(&text));
    expect(success, "flash data CLI exit code");
    expect(strstr(jb_string_data(&text), cases[i].diagnostic) != NULL,
           "flash data CLI diagnostics and dry-run plan");
    jb_fs_info_t info;
    expect(jb_fs_status(marker, false, &info) ==
               (cases[i].reboot ? HAL_OK : HAL_ENOENT),
           "reboot only follows verified writes with reboot enabled");
    expect(jb_fs_status(loaded, false, &info) ==
                   (cases[i].no_usb ? HAL_ENOENT : HAL_OK) &&
               jb_fs_status(verified, false, &info) ==
                   (cases[i].no_usb ? HAL_ENOENT : HAL_OK),
           "load and verify are invoked only for an accepted live write");
    jb_string_destroy(&text);
  }
}

typedef struct {
  const char *elf, *probe, *status, *diagnostic, *name;
  uint32_t exit_code;
} upload_cli_case_t;

static void run_upload_cli(const char *jh, const char *directory,
                           const upload_cli_case_t *test,
                           const char *const *environment) {
  const char *args[] = {"firmware",        "upload",
                        "--file",          test->elf,
                        "--tool",          test->probe,
                        "--interface",     "fixture probe.cfg",
                        "--target-config", "fixture target.cfg",
                        "--timeout-ms",    "5000",
                        "--json",          NULL};
  jb_string_t text = {0};
  (void)jb_string_init(&text, jb_heap_allocator());
  const jb_process_options_t process = {
      jh, args, directory, environment, 10000, cli_output, NULL, &text};
  jb_process_result_t child;
  expect(jb_process_run(&process, &child) == HAL_OK && child.exited &&
             child.exit_code == test->exit_code,
         test->name);
  jb_json_tree_t *tree = NULL;
  jb_json_tree_view_t root = {0};
  expect(jh_json_tree_from_text(jh_string_span(&text), &tree) == HAL_OK &&
             jb_json_tree_root(tree, &root) == HAL_OK,
         "upload CLI emits a JSON result");
  jb_json_span_t status = {0}, state = {0};
  expect(jb_json_tree_text(jh_json_field(root, "status"), &status) == HAL_OK &&
             jh_span_equal(status, jh_span(test->status)),
         test->name);
  expect(jb_json_tree_text(jh_json_field(root, "deviceState"), &state) ==
                 HAL_OK &&
             jh_span_equal(state,
                           jh_span(test->exit_code ? "unchanged" : "running")),
         "upload CLI reports device state");
  if (test->exit_code != 0) {
    expect(strstr(jb_string_data(&text), test->diagnostic) != NULL, test->name);
    expect(jh_json_field(root, "started").tree == NULL,
           "upload CLI reports no process for preflight failure");
  }
  jb_json_tree_destroy(tree);
  jb_string_destroy(&text);
}

static void check_upload_cli(jb_vector_t *strings, const char *directory,
                             const char *jh, const char *probe) {
  const char *source = path(strings, directory, upload_source);
  const char *malformed = path(strings, directory, "truncated.elf");
  const char *foreign = path(strings, directory, "foreign.elf");
  const char *missing_image = path(strings, directory, "absent-image.elf");
  const char *missing_tool = path(strings, directory, "absent-probe.exe");
  const char *unusable_tool = path(strings, directory, "plain-probe.exe");
  write_bytes(source, upload_elf, sizeof upload_elf);
  write_text(malformed, "bad ELF");
  unsigned char other_machine[sizeof upload_elf];
  memcpy(other_machine, upload_elf, sizeof other_machine);
  jh_store_le16(other_machine + 18, 3); /* EM_386 */
  write_bytes(foreign, other_machine, sizeof other_machine);
  write_text(unusable_tool, "not a program");
  const upload_cli_case_t cases[] = {
      {malformed, probe, "HAL_EINVAL",
       "expected a little-endian ARM executable ELF",
       "malformed ELF is a configuration error", 2},
      {foreign, probe, "HAL_EINVAL",
       "expected a little-endian ARM executable ELF",
       "machine type must be ARM", 2},
      {missing_image, probe, "HAL_ENOENT", "absent-image.elf",
       "missing ELF names its path", 3},
      {source, missing_tool, "HAL_ENOENT", "absent-probe.exe",
       "absent explicit probe never starts", 3},
      {source, "jh-test-absent-openocd", "HAL_ENOENT",
       "executable not found: jh-test-absent-openocd",
       "missing probe on PATH has a distinct diagnostic", 3},
#ifdef _WIN32
      {source, unusable_tool, "HAL_ETYPE", "plain-probe.exe",
       "file must be a Windows executable", 3},
#else
      {source, unusable_tool, "HAL_EPERM", "plain-probe.exe",
       "file must allow execution", 3},
#endif
  };
  for (size_t i = 0; i < COUNTOF(cases); ++i)
    run_upload_cli(jh, directory, &cases[i], NULL);
#ifndef _WIN32
  const char *tmp = path(strings, directory, upload_tmp_name);
  expect(jb_fs_mkdir(tmp, false) == HAL_OK, "create a Tcl-sensitive TMPDIR");
  jb_string_t setting = {0};
  (void)jb_string_init(&setting, jb_heap_allocator());
  expect(jh_join(&setting, JH_PARTS(jh_span("TMPDIR="), jh_span(tmp))) ==
             HAL_OK,
         "configure a Tcl-sensitive TMPDIR");
  const char *environment[] = {jb_string_data(&setting), NULL};
  const upload_cli_case_t escaped = {
      source, probe, "HAL_OK", NULL, "Tcl quotes the staged path", 0};
  run_upload_cli(jh, directory, &escaped, environment);
  jb_string_destroy(&setting);
#endif
}

typedef enum {
  CLI_READ_OK,
  CLI_READER_FAILURE,
  CLI_MISSING_READER
} read_cli_case_t;

static const char missing_reader_name[] = "missing-reader.exe";

static void check_cli(const char *tool, const jh_firmware_options_t *options,
                      read_cli_case_t test) {
  const bool success = test == CLI_READ_OK;
  const char *args[] = {
      "firmware",    "read",
      "--project",   options->project,
      "--assembly",  "fixture",
      "--serial",    test == CLI_READER_FAILURE ? "FAIL" : "OK",
      "--output",    options->output,
      "--json",      options->tool ? "--tool" : NULL,
      options->tool, NULL};
  jb_string_t text = {0};
  (void)jb_string_init(&text, jb_heap_allocator());
  const jb_process_options_t process = {
      tool, args, options->project, NULL, 5000, cli_output, NULL, &text};
  jb_process_result_t result;
  expect(jb_process_run(&process, &result) == HAL_OK && result.exited &&
             result.exit_code == (success ? 0u : 3u),
         "CLI exit status");
  jb_json_tree_t *tree = NULL;
  jb_json_tree_view_t root = {0};
  expect(jh_json_tree_from_text(jh_string_span(&text), &tree) == HAL_OK,
         "CLI emits JSON without tool diagnostics on stdout");
  expect(jb_json_tree_root(tree, &root) == HAL_OK, "CLI result root");
  jb_json_span_t state = {0};
  const char *expected_state = success                      ? "bootsel"
                               : test == CLI_READER_FAILURE ? "unknown"
                                                            : "unchanged";
  expect(jb_json_tree_text(jh_json_field(root, "deviceState"), &state) ==
                 HAL_OK &&
             jh_span_equal(state, jh_span(expected_state)),
         "CLI device state");
  if (success) {
    bool complete = false;
    jb_json_span_t size = {0};
    expect(jb_json_tree_get_bool(jh_json_field(root, "completeFlash"),
                                 &complete) == HAL_OK &&
               complete,
           "CLI marks a complete backup");
    expect(jb_json_tree_text(jh_json_field(root, "size"), &size) == HAL_OK &&
               jh_span_equal(size, jh_span("256")),
           "CLI includes storage beyond app region");
  }
  if (test == CLI_MISSING_READER) {
    jb_json_span_t status = {0};
    expect(jb_json_tree_text(jh_json_field(root, "status"), &status) ==
                   HAL_OK &&
               jh_span_equal(status, jh_span("HAL_ENOENT")),
           "missing reader status");
    const char *json = jb_string_data(&text);
    expect(strstr(json, "executable not found: ") &&
               strstr(json, missing_reader_name),
           "missing reader diagnostic names the executable");
    expect(jh_json_field(root, "started").tree == NULL,
           "missing reader is refused before starting a process");
  }
  jb_json_tree_destroy(tree);
  jb_string_destroy(&text);
}

static void check_esp_cli(const char *tool,
                          const jh_firmware_options_t *options,
                          bool explicit_limits) {
  const char *args[] = {"firmware",
                        "read",
                        "--project",
                        options->project,
                        "--assembly",
                        options->assembly,
                        "--build-dir",
                        options->build_directory,
                        "--output",
                        options->output,
                        "--tool",
                        options->tool,
                        "--port",
                        explicit_limits ? "fast-port" : "fixture-port",
                        "--reset",
                        "--json",
                        "--baud",
                        "921600",
                        "--timeout-ms",
                        "0",
                        NULL};
  if (!explicit_limits)
    args[16] = NULL;
  jb_string_t text = {0};
  (void)jb_string_init(&text, jb_heap_allocator());
  const jb_process_options_t process = {
      tool, args, options->project, NULL, 5000, cli_output, NULL, &text};
  jb_process_result_t result;
  expect(jb_process_run(&process, &result) == HAL_OK && result.exited &&
             result.exit_code == 0,
         "ESP CLI completes");
  jb_json_tree_t *tree = NULL;
  jb_json_tree_view_t root = {0};
  expect(jh_json_tree_from_text(jh_string_span(&text), &tree) == HAL_OK &&
             jb_json_tree_root(tree, &root) == HAL_OK,
         "ESP CLI JSON");
  jb_json_span_t value = {0};
  expect(
      jb_json_tree_text(jh_json_field(root, "baudRate"), &value) == HAL_OK &&
          jh_span_equal(value, jh_span(explicit_limits ? "921600" : "115200")),
      "CLI reports effective baud rate");
  expect(jb_json_tree_text(jh_json_field(root, "timeoutMs"), &value) ==
                 HAL_OK &&
             jh_span_equal(value, jh_span(explicit_limits ? "0" : "242045")),
         "CLI distinguishes automatic timeout from explicit zero");
  jb_json_tree_destroy(tree);
  jb_string_destroy(&text);
}

int main(int argc, char **argv) {
  if (argc > 1 && (!strcmp(argv[1], "load") || !strcmp(argv[1], "verify") ||
                   !strcmp(argv[1], "reboot")))
    return fake_picotool_write(argc, argv);
  if (argc > 4 && !strcmp(argv[1], "-c") &&
      !strcmp(argv[4], "fixture probe.cfg"))
    return fake_openocd_upload(argc, argv);
  if (argc > 1 && (!strcmp(argv[1], "save") || !strcmp(argv[1], "-c") ||
                   !strcmp(argv[1], "-m")))
    return reader(argc, argv);
  if (argc != 4)
    return 2;
  (void)jb_string_init(&last_error, jb_heap_allocator());
  jb_temp_dir_t *temporary = NULL;
  if (jb_temp_dir_create(argv[1], &temporary) != HAL_OK)
    return 3;
  jb_vector_t strings = {0};
  (void)jh_list_init(&strings);
  const char *project = jb_temp_dir_path(temporary);
  check_upload(&strings, project, argv[2]);
  check_upload_cli(&strings, project, argv[3], argv[2]);
  check_data_cli(&strings, project, argv[2], argv[3]);
  const char *build = path(&strings, project, ".build/rp/fixture");
  const char *output = path(&strings, project, "output ż.bin");
  cache(&strings, build, project, "rp2040", argv[2]);
  const char *map = path(&strings, build, "firmware.map");
  write_text(
      map,
      "Memory Configuration\r\n\r\nName Origin Length Attributes\r\n"
      "FLASH 0x12340000 0x80 xr\r\nRAM 0x30000000 0x100 xrw\r\n"
      "HAL_LITTLEFS_FLASH 0x12340080 0x0 r\r\n"
      "HAL_EEPROM_FLASH 0x12340080 0x80 r\r\n"
      "Linker script and memory map\r\n"
      " 0x12340000 __jh_flash_device_start = __flash_binary_start - 0x0\r\n"
      " 0x100 __jh_flash_device_size = 0x100\r\n");
  jh_firmware_options_t options = {0};
  options.project = project;
  options.assembly = "fixture";
  options.output = output;
  options.serial = "OK";
  options.timeout_ms = 5000;
  /* An unrelated incomplete ESP build must not poison discovery. */
  const char *other = path(&strings, project, ".build/esp/old");
  write_text(path(&strings, other, "CMakeCache.txt"), "");
  write_text(path(&strings, other, "jh_esp_idf_artifacts.json"),
             "{\"assembly\":\"other-esp\",\"target\":\"esp32s3\"}");
  jh_firmware_result_t result = run(&options, HAL_OK);
  options.build_directory = other;
  result = run(&options, HAL_ECONFIG);
  expect(!result.attempted,
         "explicit mismatching ESP build rejected before reader");
  options.build_directory = NULL;
  expect(jb_fs_remove(other, true) == HAL_OK, "remove unrelated ESP fixture");
  result = run(&options, HAL_OK);
  expect(result.address == 0x12340000 && result.size == 256,
         "map selects default region");
  expect(
      !strcmp(
          result.sha256,
          "40aff2e9d2d8922e47afd4648e6967497158785fbd1da870e7110266bf944880"),
      "independent SHA-256 of bytes 0..255");
  expect(!strcmp(result.device_state, "bootsel"), "RP reports BOOTSEL");
  options.output = "relative-firmware-test.bin";
  (void)run(&options, HAL_OK);
  expect(jb_fs_remove(options.output, false) == HAL_OK,
         "remove relative output");
  options.output = output;
  output_failures(&strings, &options);
  options.reset = true;
  result = run(&options, HAL_OK);
  expect(!result.published, "identical output is retained");
  options.reset = false;
  options.address = "0x12340080";
  options.size = "128";
  result = run(&options, HAL_OK);
  expect(!result.complete && result.size == 128,
         "mapped storage can be read separately");
  options.address = NULL;
  options.size = NULL;
  check_cli(argv[3], &options, CLI_READ_OK);
  const char *targets[] = {"rp2350-arm", "rp2350-riscv", "stm32g474"};
  for (size_t i = 0; i < COUNTOF(targets); ++i) {
    cache(&strings, build, project, targets[i], argv[2]);
    result = run(&options, HAL_OK);
    expect(result.target && !strcmp(result.target, targets[i]),
           "reader selected from target");
  }
  write_text(output, "previous");
  const char *missing_reader = path(&strings, project, missing_reader_name);
  options.tool = missing_reader;
  check_cli(argv[3], &options, CLI_MISSING_READER);
  unchanged(output);
  options.tool = NULL;
  cache(&strings, build, project, "stm32g474", missing_reader);
  check_cli(argv[3], &options, CLI_MISSING_READER);
  unchanged(output);
  cache(&strings, build, project, "rp2040", argv[2]);
  check_cli(argv[3], &options, CLI_READER_FAILURE);
  unchanged(output);
  const char *modes[] = {"FAIL", "SHORT", "LONG", "WAIT"};
  const hal_status_t statuses[] = {HAL_EIO, HAL_EIO, HAL_EOVERFLOW,
                                   HAL_ETIMEOUT};
  for (size_t i = 0; i < COUNTOF(modes); ++i) {
    options.serial = modes[i];
    options.timeout_ms = i == 3 ? 50 : 5000;
    result = run(&options, statuses[i]);
    expect(result.attempted, "tool failure came from child");
    if (i == 0 || i == 3)
      expect(!strcmp(result.device_state, "unknown"),
             "failed tool leaves state unknown");
    unchanged(output);
  }
  options.serial = "OK";
  options.timeout_ms = 5000;
  options.address = "0x30000000";
  options.size = "256";
  result = run(&options, HAL_EINVAL);
  expect(!result.attempted, "RAM rejected before process");
  options.address = "0x1233ffff";
  (void)run(&options, HAL_EINVAL);
  options.address = "0x123400ff";
  options.size = "2";
  (void)run(&options, HAL_EINVAL);
  options.address = "18446744073709551616";
  (void)run(&options, HAL_EINVAL);
  options.address = "0x12340000";
  options.size = "0";
  (void)run(&options, HAL_EINVAL);
  options.size = NULL;
  (void)run(&options, HAL_EINVAL);
  options.address = NULL;
  options.serial = "OK;reset";
  (void)run(&options, HAL_EINVAL);
  options.serial = "OK";
  unsigned cancel_calls = 0;
  options.canceled = canceled;
  options.context = &cancel_calls;
  (void)run(&options, HAL_ECANCELED);
  options.canceled = NULL;
  unchanged(output);
  options.assembly = "other";
  (void)run(&options, HAL_ENOENT);
  options.build_directory = build;
  (void)run(&options, HAL_ECONFIG);
  options.assembly = "fixture";
  options.variant = "missing";
  (void)run(&options, HAL_ECONFIG);
  options.variant = NULL;
  options.build_directory = NULL;
  const char *second = path(&strings, project, ".build/second");
  cache(&strings, second, project, "rp2040", argv[2]);
  (void)run(&options, HAL_ECONFIG);
  expect(jb_fs_remove(second, true) == HAL_OK, "remove duplicate build");
  /* Discovery sorts names, so this copy without firmware.map comes before
   * the real build; the duplicate must still win over its missing map. */
  const char *earlier = path(&strings, project, ".build/a-copy");
  cache(&strings, earlier, project, "rp2040", argv[2]);
  (void)run(&options, HAL_ECONFIG);
  expect(jb_fs_remove(earlier, true) == HAL_OK, "remove earlier duplicate");
  /* ESP's partition coordinates differ deliberately from the native map. */
  options.build_directory = build;
  options.serial = NULL;
  options.port = "fixture-port";
  options.reset = true;
  options.tool = argv[2];
  write_text(path(&strings, project, "hal_project_config.h"), "");
  write_text(
      path(&strings, build, "project.json"),
      "{\"projectConfigHeader\":{\"path\":\"hal_project_config.h\",\"sha256\":"
      "\"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855\"},"
      "\"projectSourceSha256\":{}}");
  write_text(path(&strings, build, "hardware.json"),
             "{\"software\":{\"variant\":null}}");
  write_text(path(&strings, build, "flasher.json"),
             "{\"app\":{\"offset\":\"0x21000\"},\"flash_settings\":{\"flash_"
             "size\":\"1MB\"}}");
  /* Hash of this independent 32-byte partition fixture is fixed below. */
  unsigned char partition[32] = {0xaa, 0x50};
  jh_store_le32(partition + 4, 0x21000);
  jh_store_le32(partition + 8, 0x100);
  write_bytes(path(&strings, build, "partition.bin"), partition,
              sizeof partition);
  write_text(path(&strings, build, "jh_esp_idf_artifacts.json"),
             "{\"assembly\":\"fixture\",\"target\":\"esp32s3\",\"artifacts\":{"
             "\"projectConfig\":\"project.json\",\"resolvedBoardConfig\":"
             "\"hardware.json\","
             "\"flasherArgs\":\"flasher.json\"},\"configuration\":{"
             "\"partitionTable\":{"
             "\"path\":\"partition.bin\",\"sha256\":"
             "\"8c42e078d0929096f09577de85b7109add894dbe9d9f57c529fa51f1eaa8fa8"
             "a\"}}}");
  result = run(&options, HAL_OK);
  expect(result.address == 0 && result.size == 1024 * 1024 && result.complete &&
             !strcmp(result.device_state, "running"),
         "ESP complete flash and reset result");
  check_esp_cli(argv[3], &options, false);
  check_esp_cli(argv[3], &options, true);
  options.automatic_timeout = true;
  result = run(&options, HAL_OK);
  expect(result.timeout_ms == 242045 && result.baud_rate == 115200,
         "default UART budget covers framing and escaping for 1 MiB");
  options.baud_rate = 921600;
  options.port = "fast-port";
  result = run(&options, HAL_OK);
  expect(result.timeout_ms == 120000 && result.baud_rate == 921600,
         "explicit baud reaches reader and changes automatic timeout");
  options.canceled = cancel_before_read;
  options.baud_rate = 1;
  write_text(path(&strings, build, "flasher.json"),
             "{\"app\":{\"offset\":\"0x21000\"},\"flash_settings\":{\"flash_"
             "size\":\"64MB\"}}");
  result = run(&options, HAL_ECANCELED);
  expect(!result.attempted && result.size == 64u * 1024u * 1024u &&
             result.timeout_ms == UINT32_MAX,
         "large flash timeout saturates without overflow or unlimited wait");
  options.automatic_timeout = false;
  options.timeout_ms = 0;
  result = run(&options, HAL_ECANCELED);
  expect(result.timeout_ms == 0, "explicit unlimited timeout retained");
  options.timeout_ms = 1234;
  result = run(&options, HAL_ECANCELED);
  expect(result.timeout_ms == 1234, "explicit timeout overrides size budget");
  options.canceled = NULL;
  write_text(path(&strings, project, "hal_project_config.h"), "changed");
  result = run(&options, HAL_ECONFIG);
  expect(!result.attempted, "stale ESP project rejected before reader");
  expect(jb_temp_dir_remove(&temporary) == HAL_OK,
         "remove fixtures and reader staging");
  jh_list_destroy(&strings);
  jb_string_destroy(&last_error);
  return failures ? 1 : 0;
}
