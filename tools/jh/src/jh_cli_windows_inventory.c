#include "jh_host_tools.h"

#ifdef _WIN32
#include <ctype.h>
#include <jb/filesystem.h>
#include <jb/serial.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

typedef struct {
  jh_cli_t *ctx;
  size_t outstanding;
  /* CIM and Defender facts; "" where PowerShell could not read them. */
  const char *caption, *av, *defender, *exclusions;
} inventory_t;

static void item(inventory_t *inv, const char *name, const char *category,
                 const char *status, const char *found, const char *expected,
                 const char *note) {
  jh_cli_t *ctx = inv->ctx;
  const bool ok = strcmp(status, "ok") == 0;
  if (!ok && strcmp(category, "required") == 0)
    ++inv->outstanding;
  if (ctx->json) {
    jh_result_object(ctx, NULL);
    jh_result_text(ctx, "Name", name);
    jh_result_text(ctx, "Category", category);
    jh_result_text(ctx, "Status", status);
    jh_result_text(ctx, "Found", found);
    jh_result_text(ctx, "Expected", expected);
    jh_result_text(ctx, "Note", note);
    jh_result_object_end(ctx);
  } else {
    (void)printf("  [%-6s] %-28s %s\n", status, name, found);
    if (!ok && expected[0] && strcmp(expected, "-") != 0)
      (void)printf("           expected: %s\n", expected);
    if (!ok && note[0])
      (void)printf("           %s\n", note);
  }
}

static const char *reg_text(jh_cli_t *ctx, const wchar_t *key,
                            const wchar_t *value) {
  wchar_t text[512] = {0};
  DWORD size = sizeof text;
  if (RegGetValueW(HKEY_LOCAL_MACHINE, key, value,
                   RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, NULL, text,
                   &size) != ERROR_SUCCESS)
    return "";
  jb_string_t unicode = {0};
  const char *result = "";
  if (jh_cli_ok(ctx, jb_string_init(&unicode, jb_heap_allocator())) &&
      jh_cli_ok(ctx, jh_win_utf8_text(text, &unicode)))
    result = jh_cli_text(ctx, JH_PARTS(jh_string_span(&unicode)));
  jb_string_destroy(&unicode);
  return result;
}

static const char *stripped(jh_cli_t *ctx, const char *text) {
  while (isspace((unsigned char)*text))
    ++text;
  size_t length = strlen(text);
  while (length && isspace((unsigned char)text[length - 1]))
    --length;
  return jh_cli_text(ctx, JH_PARTS(((jb_json_span_t){text, length})));
}

static const char *probe(jh_cli_t *ctx, const char *path,
                         const char *const *args) {
  jh_process_capture_t output = {0};
  uint32_t code;
  const hal_status_t status =
      jh_host_capture(path, ctx->base, args, 12000, &output, &code);
  const char *found =
      status == HAL_OK && code == 0
          ? jh_cli_text(ctx, JH_PARTS(jh_string_span(&output.out),
                                      jh_string_span(&output.error)))
          : "";
  jh_host_capture_destroy(&output);
  return stripped(ctx, found);
}

/* One PowerShell start reads every CIM and Defender fact. The registry
 * ProductName still says Windows 10 on Windows 11; the CIM caption does not. */
static void host_facts(inventory_t *inv) {
  static const char script[] =
      "$r=[ordered]@{caption='';av='';defender='';exclusions=''};"
      "try{$r.caption=[string](Get-CimInstance Win32_OperatingSystem).Caption}"
      "catch{};"
      "try{$r.av=@(Get-CimInstance -Namespace root/SecurityCenter2 "
      "-ClassName AntiVirusProduct|Select-Object -ExpandProperty "
      "displayName) -join ', '}catch{};"
      "try{$s=Get-MpComputerStatus;$r.defender='real-time='+"
      "$s.RealTimeProtectionEnabled+', service='+$s.AMServiceEnabled}"
      "catch{$r.defender='unreadable'};"
      "try{$p=Get-MpPreference;$r.exclusions=$(if($p.ExclusionPath)"
      "{$p.ExclusionPath -join '; '}else{'none configured'})}"
      "catch{$r.exclusions='unreadable'};"
      "ConvertTo-Json -Compress -InputObject $r";
  jh_cli_t *ctx = inv->ctx;
  const char **const facts[] = {&inv->caption, &inv->av, &inv->defender,
                                &inv->exclusions};
  static const char *const keys[] = {"caption", "av", "defender", "exclusions"};
  for (size_t i = 0; i < COUNTOF(facts); ++i)
    *facts[i] = "";
  uint32_t code;
  const char *text = jh_powershell(ctx, script, &code);
  jb_json_tree_t *tree = NULL;
  jb_json_tree_view_t root = {0};
  if (code == 0 &&
      jh_json_loads_text(jh_span(stripped(ctx, text)), &tree) == HAL_OK &&
      jb_json_tree_root(tree, &root) == HAL_OK) {
    for (size_t i = 0; i < COUNTOF(facts); ++i) {
      jb_json_span_t value = {0};
      if (jh_json_string(jh_json_field(root, keys[i]), &value) &&
          memchr(value.data, '\0', value.length) == NULL)
        *facts[i] = stripped(ctx, jh_cli_text(ctx, JH_PARTS(value)));
    }
  }
  jb_json_tree_destroy(tree);
}

static bool path_kind(const char *path, jb_fs_kind_t kind) {
  jb_fs_info_t info = {0};
  return jb_fs_status(path, true, &info) == HAL_OK && info.kind == kind;
}

static void system_inventory(inventory_t *inv, const char *root) {
  jh_cli_t *ctx = inv->ctx;
  const wchar_t *current = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
  const char *build = reg_text(ctx, current, L"CurrentBuildNumber");
  const char *product = inv->caption;
  const char *version = reg_text(ctx, current, L"DisplayVersion");
  const char *description = jh_cli_text(
      ctx, JH_PARTS(jh_span(*product ? product : "Windows"), jh_span(" build "),
                    jh_span(build), jh_span(*version ? " (" : ""),
                    jh_span(version), jh_span(*version ? ")" : "")));
  item(inv, "Windows version", "required",
       strtoul(build, NULL, 10) >= 17763 ? "ok" : "fail", description,
       "build >= 17763 (Windows 10 1809)", "");
  SYSTEM_INFO system;
  GetNativeSystemInfo(&system);
  const bool amd64 =
      system.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64;
  item(inv, "Architecture", "required", amd64 ? "ok" : "fail",
       amd64 ? "AMD64" : jh_host_env(ctx, "PROCESSOR_ARCHITECTURE"), "AMD64",
       "Pinned toolchain assets are x64-win only.");
  DWORD enabled = 0, bytes = sizeof enabled;
  const LONG code = RegGetValueW(
      HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\FileSystem",
      L"LongPathsEnabled", RRF_RT_REG_DWORD, NULL, &enabled, &bytes);
  item(inv, "LongPathsEnabled", "required",
       code == ERROR_SUCCESS && enabled == 1 ? "ok" : "fail",
       code == ERROR_SUCCESS ? jh_cli_size(ctx, enabled) : "not set", "1",
       "Pico SDK and Ninja object paths may exceed MAX_PATH.");
  const char *git = jh_host_program(ctx, "git");
  const char *const version_args[] = {"--version", NULL};
  const char *const longpaths[] = {"config", "--get", "core.longpaths", NULL};
  const char *const autocrlf[] = {"config", "--get", "core.autocrlf", NULL};
  const char *git_version = probe(ctx, git, version_args);
  item(inv, "Git", "required", git_version[0] ? "ok" : "absent",
       git_version[0] ? git_version : "not found", "Git for Windows", "");
  const char *longpath = probe(ctx, git, longpaths);
  item(inv, "git core.longpaths", "required",
       strcmp(longpath, "true") == 0 ? "ok" : "fail",
       longpath[0] ? longpath : "unset", "true", "");
  const char *crlf = probe(ctx, git, autocrlf);
  const bool attributes =
      root &&
      path_kind(jh_cli_path(ctx, ".gitattributes", root, false), JB_FS_REGULAR);
  item(inv, "git core.autocrlf", "info",
       attributes || strcmp(crlf, "false") == 0 || strcmp(crlf, "input") == 0
           ? "ok"
           : "warn",
       crlf[0] ? crlf : "unset", "any",
       "Repository attributes protect platform-specific line endings.");
}

static unsigned long version_part(const char **text) {
  char *end = NULL;
  const unsigned long value = strtoul(*text, &end, 10);
  *text = *end == '.' ? end + 1 : end;
  return value;
}

static void tool_inventory(inventory_t *inv) {
  jh_cli_t *ctx = inv->ctx;
  const char *const version_args[] = {"--version", NULL};
  const char *const dump_version[] = {"-dumpversion", NULL};
  static const struct {
    const char *label, *program, *category;
    bool gcc;
  } tools[] = {{"CMake", "cmake", "required", false},
               {"Ninja", "ninja", "required", false},
               {"GNU Arm Embedded", "arm-none-eabi-gcc", "required", true},
               {"GNU RISC-V", "riscv32-unknown-elf-gcc", "optional", true},
               {"picotool", "picotool", "optional", false},
               {"openocd", "openocd", "optional", false},
               {"winget (convenience)", "winget", "info", false},
               {"choco (convenience)", "choco", "info", false}};
  for (size_t i = 0; i < COUNTOF(tools); ++i) {
    const char *path = jh_host_program(ctx, tools[i].program);
    const char *version =
        path ? probe(ctx, path, tools[i].gcc ? dump_version : version_args)
             : "";
    const char *status = path && (i >= 3 || version[0]) ? "ok" : "absent";
    const char *expected = i == 0 ? ">= 3.20" : tools[i].program;
    if (i == 0 && *version) {
      const char *start = version + strcspn(version, "0123456789");
      const unsigned long major = version_part(&start);
      const unsigned long minor = version_part(&start);
      status = major >= 4 ? "warn" : major == 3 && minor >= 20 ? "ok" : "fail";
    }
    const char *found =
        path
            ? jh_cli_text(
                  ctx, JH_PARTS(jh_span(version), jh_span(*version ? " (" : ""),
                                jh_span(path), jh_span(*version ? ")" : "")))
            : "not found";
    item(inv, tools[i].label, tools[i].category, status, found, expected,
         i == 0 ? "CMake 4.x is outside the pinned Pico SDK range." : "");
  }
  static const char query[] =
      "import sys; print('.'.join(map(str, sys.version_info[:3])))";
  const char *const labels[] = {"Python (py -3)", "Python (python)"};
  const char *const commands[] = {"py", "python"};
  bool python = false;
  const char *satisfying = "none";
  for (size_t i = 0; i < 2; ++i) {
    const char *path = jh_host_program(ctx, commands[i]);
    const char *const args[] = {"-c", query, NULL};
    const char *python_path = i == 0 ? jh_windows_py3(ctx, path) : path;
    const char *version = probe(ctx, python_path, args);
    const char *start = version;
    const unsigned long major = version_part(&start);
    const unsigned long minor = version_part(&start);
    const bool match = major > 3 || (major == 3 && minor >= 9);
    if (match) {
      satisfying = version;
      python = true;
    }
    item(inv, labels[i], "info",
         !path                                      ? "absent"
         : major == 3 && minor >= 11 && minor <= 13 ? "ok"
                                                    : "warn",
         *version ? version
         : path   ? "version unreadable"
                  : "not found",
         "3.9+, tested 3.11-3.13", "");
  }
  item(inv, "Python satisfying contract", "required", python ? "ok" : "fail",
       satisfying, "at least one interpreter >= 3.9",
       "The managed venv also supplies pyserial.");
  const char *local = jh_host_env(ctx, "LOCALAPPDATA");
  if (*local) {
    jb_fs_info_t stub = {0};
    const char *path =
        jh_cli_path(ctx, "Microsoft/WindowsApps/python3.exe", local, false);
    if (jb_fs_status(path, true, &stub) == HAL_OK &&
        stub.kind == JB_FS_REGULAR && stub.size == 0)
      item(inv, "python3 Store alias", "info", "warn", "0-byte stub present",
           "excluded from detection", "");
  }
}

static void editor_inventory(inventory_t *inv, const char *root) {
  jh_cli_t *ctx = inv->ctx;
  const char *category =
      ctx->args.present[opt_firmware_only] ? "optional" : "required";
  const char *program = jh_code_find(ctx, "code");
  uint32_t code;
  const char *version = jh_code_call(ctx, program, "--version", NULL, &code);
  item(inv, "VS Code", category, program && code == 0 ? "ok" : "absent",
       program && code == 0 ? version : "not found", "any recent", "");
  const char *extensions =
      jh_code_call(ctx, program, "--list-extensions", NULL, &code);
  const char *cpp = "ms-vscode.cpptools", *debug = "marus25.cortex-debug";
  const bool cpp_ok = code == 0 && jh_code_has_extension(extensions, cpp);
  const bool debug_ok = code == 0 && jh_code_has_extension(extensions, debug);
  item(inv, "VS Code extensions", category,
       !program             ? "absent"
       : cpp_ok && debug_ok ? "ok"
                            : "fail",
       cpp_ok && debug_ok
           ? "required extensions installed"
           : jh_cli_text(
                 ctx, JH_PARTS(jh_span("missing: "), jh_span(cpp_ok ? "" : cpp),
                               jh_span(!cpp_ok && !debug_ok ? ", " : ""),
                               jh_span(debug_ok ? "" : debug))),
       "ms-vscode.cpptools, marus25.cortex-debug", "");
  const char *optional[] = {"ms-vscode.cmake-tools",
                            "ms-vscode.vscode-serial-monitor"};
  for (size_t i = 0; i < COUNTOF(optional); ++i) {
    const bool present =
        code == 0 && jh_code_has_extension(extensions, optional[i]);
    item(inv, optional[i], "optional", present ? "ok" : "absent",
         present ? "installed" : "not installed", "-", "");
  }
  if (root && program) {
    jb_json_tree_t *tree = NULL;
    jh_failure_t error;
    jh_failure_init(&error);
    jh_json_location_t location;
    jh_json_location_init(&location);
    bool exists = false;
    const hal_status_t status = jh_json_read_settings(
        &location,
        jh_cli_path(ctx, "vscode/examples/extensions.json", root, false), 65536,
        &tree, &exists, &error);
    jb_json_tree_view_t settings = {0};
    if (tree)
      (void)jb_json_tree_root(tree, &settings);
    const jb_json_tree_view_t recommended =
        jh_json_field(settings, "recommendations");
    bool match = code == 0 && status == HAL_OK && exists &&
                 jh_json_type(recommended) == JB_JSON_ARRAY;
    for (size_t i = 0; match && i < jh_json_count(recommended); ++i) {
      jb_json_span_t id = {0};
      match = jh_json_string(jh_json_item(recommended, i), &id) &&
              jh_code_has_extension(extensions, jh_cli_text(ctx, JH_PARTS(id)));
    }
    item(inv, "Declared recommendations", "info", match ? "ok" : "warn",
         match    ? "all installed"
         : exists ? "missing or unreadable"
                  : "template absent",
         "vscode/examples/extensions.json", "");
    jb_json_tree_destroy(tree);
    jh_json_location_destroy(&location);
    jh_failure_destroy(&error);
  }
}

static hal_status_t port_name(void *opaque, const jb_serial_port_info_t *port) {
  jb_string_t *list = opaque;
  if (!port->device || !port->device[0])
    return HAL_OK;
  hal_status_t status = HAL_OK;
  if (jb_string_size(list))
    jh_put(list, &status, ", ");
  jh_put(list, &status, port->device);
  return status;
}

static void host_information(inventory_t *inv, const char *root) {
  jh_cli_t *ctx = inv->ctx;
  const char *av = inv->av;
  const char *defender = inv->defender;
  const char *exclusions = inv->exclusions;
  const bool av_read = *av != '\0';
  const bool defender_read = *defender && strcmp(defender, "unreadable") != 0;
  const bool exclusions_read = *exclusions &&
                               !strstr(exclusions, "unreadable") &&
                               !strstr(exclusions, "N/A") &&
                               !strstr(exclusions, "must be an administrator");
  const bool recognized =
      av_read &&
      (strstr(av, "Windows Defender") || strstr(av, "Microsoft Defender")) &&
      strchr(av, ',') == NULL;
  item(inv, "Anti-malware products", "info", recognized ? "ok" : "warn",
       av_read ? av : "unreadable", "-",
       "A third-party scanner can slow builds.");
  item(inv, "Defender state", "info", defender_read ? "ok" : "warn",
       defender_read ? defender : "unreadable", "-", "");
  item(inv, "Defender exclusions", "info", exclusions_read ? "ok" : "warn",
       exclusions_read ? exclusions : "unreadable", "-", "");
  const char *usbipd = jh_host_program(ctx, "usbipd");
  const char *const arguments[] = {"list", NULL};
  const char *list = probe(ctx, usbipd, arguments);
  const bool attached = strstr(list, "Attached") != NULL;
  item(inv, "usbipd-win", "info",
       !usbipd    ? "absent"
       : attached ? "warn"
                  : "ok",
       !usbipd    ? "not found"
       : attached ? "device(s) attached to WSL"
                  : "nothing attached",
       "-", "");
  jb_string_t ports = {0};
  if (jh_cli_ok(ctx, jb_string_init(&ports, jb_heap_allocator()))) {
    const hal_status_t status = jb_serial_visit(port_name, &ports);
    item(inv, "COM ports", "info", status == HAL_OK ? "ok" : "warn",
         jb_string_size(&ports) ? jb_string_data(&ports)
         : status == HAL_OK     ? "none present"
                                : "unreadable",
         "-", "");
  }
  jb_string_destroy(&ports);
  wchar_t system[MAX_PATH] = {0};
  ULARGE_INTEGER available;
  if (GetWindowsDirectoryW(system, COUNTOF(system)) &&
      GetDiskFreeSpaceExW(system, &available, NULL, NULL)) {
    const size_t gib = (size_t)(available.QuadPart >> 30);
    item(inv, "Free space (system drive)", "info", gib >= 10 ? "ok" : "warn",
         jh_cli_text(ctx,
                     JH_PARTS(jh_span(jh_cli_size(ctx, gib)), jh_span(" GiB"))),
         ">= 10 GB recommended", "");
  }
  if (root) {
    const bool attributes = path_kind(
        jh_cli_path(ctx, ".gitattributes", root, false), JB_FS_REGULAR);
    item(inv, ".gitattributes", "info", attributes ? "ok" : "warn",
         attributes ? "present" : "absent", "present", "");
    jb_file_data_t entry = {0};
    if (jb_file_read(jh_cli_path(ctx, "vscode/entry/jh-vscode", root, false),
                     65536, &entry) == HAL_OK) {
      bool crlf = false;
      for (size_t i = 1; i < entry.length && !crlf; ++i)
        crlf = entry.data[i - 1] == '\r' && entry.data[i] == '\n';
      item(inv, "jh-vscode line endings", "info", crlf ? "warn" : "ok",
           crlf ? "CRLF" : "LF", "LF",
           "A CRLF shebang breaks the Unix launcher.");
    }
    jb_file_release(&entry);
  }
}
#endif

int jh_cli_windows_inventory(jh_cli_t *ctx) {
#ifdef _WIN32
  if (!jh_cli_install_cancellation(ctx))
    return 0;
  const char *root = ctx->args.present[opt_root] ? jh_cli_checkout(ctx) : NULL;
  inventory_t inv = {.ctx = ctx};
  if (ctx->json) {
    jh_result_begin(ctx, 1u << 18, 24);
    jh_result_text(ctx, "command", "windows.inventory");
    jh_result_array(ctx, "items");
  } else {
    (void)puts("JaszczurHAL Windows host inventory");
  }
  host_facts(&inv);
  system_inventory(&inv, root);
  tool_inventory(&inv);
  editor_inventory(&inv, root);
  host_information(&inv, root);
  if (ctx->json) {
    jh_result_array_end(ctx);
    jh_result_text(ctx, "status", inv.outstanding ? "HAL_ECONFIG" : "HAL_OK");
    jh_result_number(ctx, "outstanding", inv.outstanding);
    (void)jh_result_finish(ctx);
  } else {
    (void)printf("Required items outstanding: %zu\n", inv.outstanding);
  }
  return inv.outstanding ? 1 : 0;
#else
  (void)jh_cli_require(ctx, HAL_EUNSUPPORTED, 2,
                       "windows inventory requires native Windows");
  return 0;
#endif
}
