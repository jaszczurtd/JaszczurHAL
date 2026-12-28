#include "jh_cli_internal.h"
#include <jb/utf8.h>
#include <signal.h>
#include <string.h>
#ifdef _WIN32
#define NOMINMAX
#include <fcntl.h>
#include <io.h>
#include <wchar.h>
#include <windows.h>
#endif

typedef struct {
  const char *name, *value, *description;
} option_spec_t;
static const option_spec_t options[] = {
    {"file", "<path>",
     "Read an input file (feature resolve: the requests with their sources; "
     "board config: the values an assembly owns)"},
    {"schema", "<path>", "Validate with this local schema (json validate)"},
    {"pointer", "<path>", "Select a plain RFC 6901 pointer (default: root)"},
    {"output", "<path>",
     "Atomically write command output (fixture verify: the values of a "
     "passing run)"},
    {"root", "<path>",
     "JaszczurHAL checkout the generator reads (fixture commands: the "
     "checkout whose tests directory holds the fixture)"},
    {"bindings", "<path>",
     "Directory of HAL types (default: <root>/config/hardware/bindings)"},
    {"output-root", "<path>",
     "Root the generated artifact paths are relative to (default: <root>)"},
    {"config-root", "<path>",
     "Configuration the feature registry reads (default: <root>/config)"},
    {"write", NULL, "Refresh the generated artifact"},
    {"check", NULL,
     "Compare the output without changing files; exit 1 on drift"},
    {"report-file", "<path>", "Also save the generated artifact change report"},
    {"max-bytes", "<count>",
     "Maximum input bytes (JSON: default 16777216, maximum 67108864; "
     "UF2: default 134217728)"},
    {"git", "<path>", "Absolute Git executable path (repository files)"},
    {"timeout-ms", "<count>",
     "Child process timeout; zero waits indefinitely (OTA discovery and "
     "upload: positive network wait; bootsel upload: drive wait, positive "
     "with --port, zero checks once; fixture verify: positive report wait)"},
    {"header", "<path>",
     "Project hal_project_config.h to evaluate (config inspect)"},
    {"define", "<NAME[=VALUE]>",
     "Predefine a macro before the header; repeatable (config inspect)"},
    {"preinclude", "<path>",
     "Header read before the project header, like jh_hardware.h"},
    {"context", "<text>",
     "Configuration the resolution findings name (default: command line)"},
    {"target", "<id>",
     "Target whose required features join the resolution (board default: "
     "the target whose default board to print; fixture verify: the target of "
     "the firmware)"},
    {"request", "<SYMBOL[=VALUE]>",
     "Request a feature; repeatable (feature resolve)"},
    {"source", "<text>",
     "Source of the request at the same position; repeatable (esp build: a "
     "project source file)"},
    {"required-feature", "<SYMBOL[=1]>",
     "Feature the target requires; repeatable, needs --target"},
    {"input-root", "<path>",
     "File or directory the feature lint reads; repeatable (default: <root>)"},
    {"report-only", NULL, "Report lint findings as warnings, exit 0"},
    {"include-hardware-fixtures", NULL,
     "Also lint tests/hardware (hardware-fixture checks only)"},
    {"label", "<text>",
     "Name of the manifest in findings (config manifest; default: path)"},
    {"boards-root", "<path>",
     "Board registry directory the board commands read (default: "
     "<root>/boards)"},
    {"clocks", "<path>",
     "Clock registry directory the clock commands read (default: "
     "<root>/config/hardware/clocks)"},
    {"esp-sdkconfig", "<TARGET=PATH>",
     "Also check the sdkconfig an ESP-IDF build of TARGET wrote; repeatable "
     "(clock check)"},
    {"board", "<id>",
     "Board to configure (board config; default: the target's default "
     "board); fixture verify: the board of the firmware"},
    {"feature", "<SYMBOL[=1]>",
     "Request a HAL feature for the board configuration; repeatable"},
    {"output-dir", "<path>",
     "Directory the board configuration writes, below a .build directory or "
     "--output-root"},
    {"config-dir", "<path>", "Directory containing hal_project_config.h"},
    {"variant", "<id>", "Select a declared project variant"},
    {"hardware-header", "<path>",
     "Generated jh_hardware.h read before the project"},
    {"selector", "<macro>", "Explicit target selector (config build adapter)"},
    {"project", "<path>",
     "Project whose completed build selects the flash map"},
    {"assembly", "<name>", "Assembly of the selected firmware build"},
    {"build-dir", "<path>",
     "CMake build directory (default: discover below project/.build)"},
    {"serial", "<id>",
     "Exact picotool device or OpenOCD probe serial (fixture verify: the "
     "serial number the board must report)"},
    {"port", "<path|port>",
     "Serial device (ESP flash/read, monitor, fixture verify) or OTA UDP "
     "destination port"},
    {"tool", "<path>", "Device tool executable (ESP read: ESP-IDF Python)"},
    {"interface", "<script|name>",
     "OpenOCD probe interface configuration (firmware upload) or network "
     "interface of the firewall rule (ota firewall)"},
    {"target-config", "<script>", "OpenOCD target configuration"},
    {"address", "<number|address>",
     "Flash start address, decimal or 0x (firmware read also requires --size); "
     "Bluetooth address of the device, as AA:BB:CC:DD:EE:FF (fixture verify; "
     "default: the device found by --name)"},
    {"size", "<number>",
     "Bytes to read inside the build map; requires --address (fixture "
     "verify: bytes of the long echo; default: the fixture's)"},
    {"reset", NULL, "Allow resetting the selected device for flash read"},
    {"baud", "<count>", "ESP reader or monitor baud rate (default: 115200)"},
    {"flash-size", "<bytes>", "Capacity limit for RP flash data writes"},
    {"reserved-tail-size", "<bytes>", "Reserve bytes at the flash tail"},
    {"reboot", NULL, "Reboot after a verified RP flash data write"},
    {"no-reboot", NULL, "Leave the RP device in BOOTSEL after writing data"},
    {"hardware", "<path>", "Resolved jh_hardware_resolved.json to finalize"},
    {"compiler", "<path>", "GCC or Clang compiler for hardware ABI probes"},
    {"compiler-flag", "<flag>", "Compiler ABI flag; repeatable"},
    {"include-board", NULL,
     "Include the assembly's board definitions and components"},
    {"effective", NULL,
     "Lint the resolved project, assembly and variant matrix"},
    {"resolution-output", "<path>",
     "Write the effective feature report (requires --effective)"},
    {"project-config", "<path>",
     "Directory containing hal_project_config.h (library build)"},
    {"all-features", NULL, "Enable every feature the target supports"},
    {"freertos", NULL, "Enable the pinned FreeRTOS kernel (library build)"},
    {"library-only", NULL, "Build only the libJaszczurHAL.a archive"},
    {"clean", NULL, "Remove the selected build directory first"},
    {"jobs", "<count>", "Parallel build jobs (default: online CPUs)"},
    {"sdk-dir", "<path>", "Pico SDK checkout (library build)"},
    {"toolchain", "<path>",
     "Pico SDK: toolchain root with bin/; STM32: CMake toolchain file"},
    {"picotool-dir", "<path>", "picotool source checkout (library build)"},
    {"picotool-build-dir", "<path>", "picotool build directory below .build"},
    {"example", "<name>",
     "Build examples/<name> through the native app entry (Pico SDK)"},
    {"freertos-kernel", "<path>", "FreeRTOS-Kernel checkout (STM32)"},
    {"prefix", "<path>", "Installed library package directory"},
    {"name", "<name>",
     "ESP-IDF project name (default: the project directory); advertised name "
     "of the BLE device (fixture verify; default: the fixture's)"},
    {"include-dir", "<path>",
     "Extra header directory of the project; repeatable (esp build)"},
    {"link-library", "<path>",
     "Precompiled archive linked into the firmware; repeatable (esp build)"},
    {"idf-dir", "<path>", "Externally managed ESP-IDF checkout"},
    {"credentials", "<path>", "Build the Credentials archive of this project"},
    {"cmake", "<path>", "CMake executable for the Credentials build"},
    {"ninja", "<path>", "Ninja executable for the Credentials build"},
    {"toolchain-bin", "<path>", "Compiler directory for the Credentials build"},
    {"host-environment", "<path>",
     "Managed tools for the Credentials build, firmware write or Cortex-Debug"},
    {"settings", "<path>", "VS Code user settings.json (ide configure-debug)"},
    {"template", "<path>",
     "Install a fresh Credentials directory from this template"},
    {"test", NULL, "Create local Credentials files from public test fixtures"},
    {"dry-run", NULL, "Print the plan without building or writing to a device"},
    {"configure-only", NULL,
     "Run the CMake configure of the planned build and stop (compile)"},
    {"compile-db", NULL, "Build and publish the compile database (compile)"},
    {"neutral-identity", NULL, "Build neutral RP firmware (compile)"},
    {"uf2-copy", "<dir>",
     "Copy the UF2 image of the build into this directory before the build "
     "lock is released (compile)"},
    {"ota-copy", "<dir>",
     "Copy the OTA image of the build into this directory before the build "
     "lock is released (compile)"},
    {"debug", NULL, "Build the debug configuration of the project (compile)"},
    {"python", "<path>",
     "Python interpreter of compile, links resolved: Python3_EXECUTABLE of a "
     "CMake configure (default: JH_COMPONENT_PYTHON, then python3 or python "
     "from PATH) or JH_COMPONENT_PYTHON of an ESP-IDF build"},
    {"bootsel-volume", "<id>",
     "Select a BOOTSEL mount, block path or volume GUID"},
    {"host", "<name|IPv4>",
     "Explicit destination for OTA discovery or upload (fixture verify: where "
     "to look for the device; fixture prepare: IPv4 address of the host that "
     "the firmware uses)"},
    {"listen-port", "<port>",
     "OTA discovery reply or upload TCP callback port (0 selects a free port)"},
    {"password-env", "<name>",
     "Environment variable holding the OTA password (fixture verify: used "
     "before the header of the fixture; default: JH_OTA_TEST_PASSWORD)"},
    {"allow-empty-password", NULL,
     "Authorize an OTA upload with an empty password"},
    {"allow-unverified-port", NULL,
     "Allow a selected upload port without a matching project USB identity"},
    {"slot-size", "<bytes>",
     "OTA payload capacity advertised by the device (excluding the RP header)"},
    {"sha256", "<hex>",
     "Expected SHA-256 of the archive, OTA input file or ESP flash manifest"},
    {"mode", "<pico|probe|esp|any>",
     "Port class the monitor waits for without a port (default: pico)"},
    {"lock-policy", "<wait|replace-own|replace-any>",
     "What the monitor does with a busy port (default: wait)"},
    {"follow-identity", NULL,
     "Monitor only the one port matching the project USB identity"},
    {"identity-token", "<text>",
     "Normalized USB identity text the monitor accepts; repeatable"},
    {"identity-json", "<json>",
     "Project USB identity object (usbVid, usbPid, usbProduct, ...)"},
    {"verified", NULL, "List only verified ports in order of match score"},
    {"require-available", NULL, "Require the selected serial port to exist"},
    {"verbose", NULL, "Set the verbose flag of the project (compile)"},
    {"compiler-cache", NULL,
     "Build with the pinned ccache and report statistics"},
    {"profile", "<name>", "Compile database profile (host or stm32)"},
    {"nm", "<path>", "Symbol reader for RP RAM checks"},
    {"objdump", "<path>", "Disassembler for RP RAM checks"},
    {"atomic-helpers", "<mode>", "Allowed flash helpers (none, wide or all)"},
    {"watch", NULL,
     "Repeat check-hardware when the tree or its bindings change"},
    {"boot", "<uf2>", "Bootloader image to merge"},
    {"application", "<uf2>", "Application image to merge"},
    {"start", "<address>", "First flash address of the UF2 region"},
    {"end", "<address>", "Exclusive end of the UF2 region"},
    {"program-offset", "<bytes>", "Flash offset of the OTA program slot"},
    {"generation", "<number>", "Generation of the unsigned OTA image"},
    {"image-version", "<text>", "Version text of the unsigned OTA image"},
    {"absolute", NULL, "Use an absolute Git hooks path"},
    {"manifest-only", NULL, "Ignore the project's local IDE selection"},
    {"inventory", "<path>", "Component inventory for the SBOM"},
    {"esp-idf-tools", "<path>", "Pinned ESP-IDF tool inventory for the SBOM"},
    {"language", "<name>", "CPD language (cpp or python)"},
    {"minimum-tokens", "<count>",
     "Smallest token count of a reported duplicate"},
    {"component-dir", "<path>",
     "Component checkout directory: verified for Pico SDK, FreeRTOS, ESP-IDF "
     "and jhbase, prepared for other components"},
    {"url", "<url>", "Pinned HTTPS or local file URL of the archive"},
    {"stamp", "<text>", "Version stamp of the archive installation"},
    {"exclude", "<path>", "Archive member to omit and record in the manifest"},
    {"ca-file", "<path>", "PEM trust store for the archive download"},
    {"riscv-gcc", "<path>",
     "Verified RISC-V GCC in the private tools directory"},
    {"submodules", "<paths>", "Override the source component's submodule list"},
    {"init-submodules", NULL,
     "Initialize missing external SDK or kernel submodules"},
    {"entry", "<path>", "Stage runner entry point"},
    {"stage", "<name>", "Quality gate stage to run; repeatable"},
    {"template-only", NULL, "Render IDE files without project customizations"},
    {"usb-product", "<name>", "USB product name in the IDE task description"},
    {"usb-manufacturer", "<name>", "USB manufacturer of the new project"},
    {"by-id-hint", "<text>", "Serial by-id substring of the new project"},
    {"module", "<name>", "Firmware module of the new project"},
    {"force", NULL, "Replace generated project files in an existing directory"},
    {"line-width", "<count>",
     "Base64 characters per C string line (default: 96)"},
    {"code", "<path>", "VS Code command or executable path"},
    {"install", NULL, "Install the missing recommended extensions"},
    {"yes", NULL, "Apply the proposed operation without a prompt"},
    {"network", "<CIDR>", "Local IPv4 network for the OTA firewall rule"},
    {"tools-root", "<path>", "Managed Windows tool directory"},
    {"prefer-managed", NULL,
     "Select pinned Windows tools even when PATH has suitable programs"},
    {"firmware-only", NULL, "Treat editor integrations as optional"},
    {"sources-only", NULL, "Check or prepare the ESP-IDF source checkout only"},
    {"tag", "<name>", "Release tag to compare with VERSION"},
    {"release-ref", "<ref>",
     "Git ref whose history must contain the release tag"},
    {"selection", "<choice>", "Board or assembly from the VS Code picker"},
    {"action", "<action>", "Library workspace action"},
    {"interactive", NULL, "Read a device or board choice from the terminal"},
    {"runtime", "<id>", "Runtime of the fixture firmware (fixture verify)"},
    {"records", "<count>",
     "Records the fixture firmware sends from each core (fixture verify; "
     "default: the fixture's)"},
    {"report", "<path>",
     "Captured fixture output to check instead of a port (fixture verify)"},
    {"require-bus", NULL,
     "Fail a skipped shared CAN bus check (fixture verify)"},
    {"pause-ms", "<count>",
     "How long the host only writes before it reads the echo (fixture "
     "verify; default: the fixture's)"},
    {"dtr-stuck-ms", "<count>",
     "How long the port stays closed with DTR raised; 0 skips the check "
     "(fixture verify; default: the fixture's)"},
    {"identity", NULL,
     "Also check the serial number and a software reset of the board "
     "(fixture verify)"},
    {"skip-reset", NULL,
     "Leave out the checks that reset the board (fixture verify)"},
    {"initiator-port", "<port>",
     "Serial device of the initiator in a fixture of two devices (fixture "
     "verify)"},
    {"responder-port", "<port>",
     "Serial device of the responder in a fixture of two devices (fixture "
     "verify)"},
    {"initiator-log", "<path>",
     "Captured output of the initiator to check instead of its port (fixture "
     "verify)"},
    {"responder-log", "<path>",
     "Captured output of the responder to check instead of its port (fixture "
     "verify)"},
    {"duration-ms", "<count>",
     "How long both ports are read (fixture verify; default: the fixture's)"},
    {"minimum", "<count>",
     "Complete exchanges of the two devices a pass needs (fixture verify; "
     "default: the fixture's)"},
    {"resume-stability", NULL,
     "Only repeat the 30-minute connected interval, after checking that the "
     "firmware still holds the earlier steps (fixture verify)"},
    {"ota-port", "<port>",
     "OTA port of the device and of this host (fixture verify; default: "
     "8266)"},
    {"artifact-dir", "<path>",
     "Build output of the fixture firmware (fixture verify; default: that of "
     "--assembly and --runtime)"},
    {"status-only", NULL,
     "Check what the board reports without an update (fixture verify)"},
    {"coexistence", NULL,
     "Also require BLE, WiFi and MQTT to run through the update (fixture "
     "verify)"},
    {"expected-gspi-hz", "<number>",
     "Clock of the CYW43 bus the board must ask for (fixture verify; default: "
     "31250000)"},
    {"expected-gspi-program", "<0|1>",
     "PIO program of the CYW43 bus the board must use (fixture verify; "
     "default: 0)"},
    {"image-a", "<path>",
     "ESP-IDF build of image A (fixture verify; default: "
     ".build/esp-idf/image-a of the fixture)"},
    {"image-b", "<path>",
     "ESP-IDF build of image B (fixture verify; default: "
     ".build/esp-idf/image-b of the fixture)"},
    {"soak-seconds", "<count>",
     "Keep up traffic this long after the suite (fixture verify; default: no "
     "soak run)"},
    {"reconnects", "<count>",
     "Reconnects, each with a new session (fixture verify; default: the "
     "fixture's)"},
    {"burst", "<count>",
     "Echoes before the restart of BLE (fixture verify; default: 12)"},
    {"stream-seconds", "<count>",
     "Length of the sustained stream, at least 300 (fixture verify; default: "
     "300)"},
    {"stream-rate", "<count>",
     "Echoes a second of the sustained stream, 10 to 100 (fixture verify; "
     "default: 10)"},
    {"saturation-frames", "<count>",
     "Frames sent while the firmware holds its RX queue (fixture verify; "
     "default: 12)"},
    {"saturation-hold-ms", "<count>",
     "How long the firmware holds its RX queue, 2000 to 30000 (fixture "
     "verify; default: 5000)"},
    {"valid-days", "<count>",
     "How long the certificates are valid (fixture prepare; default: 30)"},
    {"json", NULL, "Write a versioned JSON result on stdout"},
    {"json-version", "<major>",
     "Require a supported JSON result major version (1)"},
    {"help", NULL, "Show help"},
    {"version", NULL, "Show the tool version"},
};
JB_STATIC_ASSERT(COUNTOF(options) == opt_count, "option table size");

static const jh_command_spec_t commands[] = {
    {"json",
     "inspect",
     "json.inspect",
     {opt_file, opt_pointer, opt_output, opt_check, opt_max_bytes, opt_count}},
    {"json",
     "validate",
     "json.validate",
     {opt_file, opt_schema, opt_max_bytes, opt_count}},
    {"generate",
     "device-defaults",
     "generate.device-defaults",
     {opt_root, opt_bindings, opt_output_root, opt_write_mode, opt_check,
      opt_count}},
    {"generate",
     "features",
     "generate.features",
     {opt_root, opt_config_root, opt_output_root, opt_write_mode, opt_check,
      opt_count}},
    {"generate",
     "all",
     "generate.all",
     {opt_root, opt_write_mode, opt_check, opt_report_file, opt_count}},
    {"generate",
     "examples",
     "generate.examples",
     {opt_root, opt_write_mode, opt_check, opt_count}},
    {"generate",
     "workspace",
     "generate.workspace",
     {opt_root, opt_write_mode, opt_check, opt_count}},
    {"repository",
     "files",
     "repository.files",
     {opt_root, opt_git, opt_timeout_ms, opt_max_bytes, opt_count}},
    {"config",
     "inspect",
     "config.inspect",
     {opt_header, opt_define, opt_preinclude, opt_count}},
    {"config", "directives", "config.directives", {opt_file, opt_count}},
    {"feature", "list", "feature.list", {opt_root, opt_config_root, opt_count}},
    {"feature",
     "resolve",
     "feature.resolve",
     {opt_root, opt_config_root, opt_context_label, opt_target, opt_request,
      opt_source, opt_required_feature, opt_file, opt_count}},
    {"feature",
     "lint",
     "feature.lint",
     {opt_root, opt_config_root, opt_input_root, opt_report_only,
      opt_include_hardware, opt_effective, opt_resolution_output, opt_count}},
    {"config", "manifest", "config.manifest", {opt_file, opt_label, opt_count}},
    {"board", "list", "board.list", {opt_root, opt_boards_root, opt_count}},
    {"board",
     "validate",
     "board.validate",
     {opt_root, opt_boards_root, opt_count}},
    {"board",
     "default",
     "board.default",
     {opt_root, opt_boards_root, opt_target, opt_count}},
    {"clock",
     "check",
     "clock.check",
     {opt_root, opt_boards_root, opt_clocks_dir, opt_esp_sdkconfig, opt_count}},
    {"clock",
     "list",
     "clock.list",
     {opt_root, opt_boards_root, opt_clocks_dir, opt_count}},
    {"generate",
     "boards",
     "generate.boards",
     {opt_root, opt_boards_root, opt_output_root, opt_write_mode, opt_check,
      opt_count}},
    {"board",
     "config",
     "board.config",
     {opt_root, opt_boards_root, opt_target, opt_board_option, opt_define,
      opt_feature_option, opt_output_dir, opt_output_root, opt_file,
      opt_count}},
    {"config",
     "build",
     "config.build",
     {opt_root, opt_target, opt_selector_option, opt_required_feature,
      opt_project_directory, opt_header, opt_variant_option, opt_define,
      opt_hardware_header, opt_count}},
    {"config",
     "cmake",
     "config.cmake",
     {opt_root, opt_target, opt_project_directory, opt_variant_option,
      opt_define, opt_hardware_header, opt_output, opt_count}},
    {"firmware",
     "read",
     "firmware.read",
     {opt_project, opt_assembly, opt_variant_option, opt_build_dir, opt_output,
      opt_serial, opt_port, opt_tool, opt_address, opt_size, opt_reset,
      opt_timeout_ms, opt_baud, opt_count}},
    {"firmware",
     "upload",
     "firmware.upload",
     {opt_file, opt_tool, opt_probe_interface, opt_probe_target, opt_serial,
      opt_timeout_ms, opt_count}},
    {"firmware",
     "write",
     "firmware.write",
     {opt_root, opt_project, opt_assembly, opt_variant_option, opt_build_dir,
      opt_file, opt_address, opt_flash_size, opt_reserved_tail_size, opt_tool,
      opt_host_environment, opt_serial, opt_timeout_ms, opt_reboot,
      opt_no_reboot, opt_dry_run, opt_count}},
    {"hardware",
     "list",
     "hardware.list",
     {opt_root, opt_project_directory, opt_max_bytes, opt_count}},
    {"hardware",
     "select",
     "hardware.select",
     {opt_root, opt_project_directory, opt_target, opt_assembly, opt_max_bytes,
      opt_count}},
    {"hardware",
     "resolve",
     "hardware.resolve",
     {opt_root, opt_project_directory, opt_target, opt_assembly, opt_output_dir,
      opt_output_root, opt_include_board, opt_max_bytes, opt_count}},
    {"hardware",
     "finalize",
     "hardware.finalize",
     {opt_root, opt_project_directory, opt_hardware, opt_hardware_header,
      opt_variant_option, opt_define, opt_compiler, opt_compiler_flag,
      opt_output_dir, opt_output_root, opt_max_bytes, opt_count}},
    {"hardware",
     "identity",
     "hardware.identity",
     {opt_root, opt_project_directory, opt_target, opt_assembly,
      opt_variant_option, opt_define, opt_compiler, opt_compiler_flag,
      opt_max_bytes, opt_count}},
    {"target", "list", "target.list", {opt_root, opt_boards_root, opt_count}},
    {"target",
     "facts",
     "target.facts",
     {opt_root, opt_boards_root, opt_target, opt_count}},
    {"library",
     "key",
     "library.key",
     {opt_project_directory, opt_assembly, opt_request, opt_count}},
    {"library",
     "build",
     "library.build",
     {opt_root,
      opt_boards_root,
      opt_target,
      opt_board_option,
      opt_assembly,
      opt_variant_option,
      opt_project_config,
      opt_define,
      opt_all_features,
      opt_freertos,
      opt_library_only,
      opt_output,
      opt_clean,
      opt_jobs,
      opt_sdk_dir,
      opt_toolchain,
      opt_picotool_dir,
      opt_picotool_build_dir,
      opt_example,
      opt_freertos_kernel,
      opt_idf_dir,
      opt_credentials,
      opt_build_dir,
      opt_cmake,
      opt_ninja,
      opt_toolchain_bin,
      opt_host_environment,
      opt_dry_run,
      opt_count}},
    {"library",
     "install",
     "library.install",
     {opt_build_dir, opt_prefix, opt_count}},
    {"library", "inspect", "library.inspect", {opt_prefix, opt_count}},
    {"credentials",
     "configure",
     "credentials.configure",
     {opt_project, opt_template, opt_test, opt_count}},
    {"esp",
     "build",
     "esp.build",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_name, opt_output, opt_source, opt_include_dir, opt_link_library,
      opt_variant_option, opt_define, opt_port, opt_clean, opt_all_features,
      opt_project_config, opt_idf_dir, opt_count}},
    {"esp",
     "artifacts",
     "esp.artifacts",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_name, opt_output, opt_source, opt_include_dir, opt_link_library,
      opt_variant_option, opt_define, opt_port, opt_clean, opt_all_features,
      opt_project_config, opt_idf_dir, opt_count}},
    {"esp", "flash", "esp.flash", {opt_root,           opt_project,
                                   opt_target,         opt_board_option,
                                   opt_assembly,       opt_name,
                                   opt_output,         opt_source,
                                   opt_include_dir,    opt_link_library,
                                   opt_variant_option, opt_define,
                                   opt_port,           opt_clean,
                                   opt_all_features,   opt_project_config,
                                   opt_idf_dir,        opt_sha256,
                                   opt_identity_json,  opt_require_available,
                                   opt_count}},
    {"compile",
     "",
     "compile",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_variant_option, opt_port, opt_bootsel_volume, opt_python, opt_verbose,
      opt_debug, opt_dry_run, opt_configure_only, opt_compile_db,
      opt_neutral_identity, opt_uf2_copy, opt_ota_copy, opt_manifest_only,
      opt_count}},
    {"ota",
     "discover",
     "ota.discover",
     {opt_host, opt_port, opt_listen_port, opt_timeout_ms, opt_count}},
    {"ota",
     "upload",
     "ota.upload",
     {opt_file, opt_target, opt_host, opt_port, opt_listen_port, opt_timeout_ms,
      opt_password_env, opt_allow_empty_password, opt_slot_size, opt_sha256,
      opt_output, opt_count}},
    {"serial",
     "list",
     "serial.list",
     {opt_identity_json, opt_verified, opt_count}},
    {"serial",
     "check",
     "serial.check",
     {opt_port, opt_identity_json, opt_require_available, opt_count}},
    {"bootsel", "list", "bootsel.list", {opt_bootsel_volume, opt_count}},
    {"bootsel",
     "validate",
     "bootsel.validate",
     {opt_file, opt_max_bytes, opt_count}},
    {"bootsel",
     "upload",
     "bootsel.upload",
     {opt_file, opt_port, opt_identity_json, opt_bootsel_volume, opt_timeout_ms,
      opt_max_bytes, opt_count}},
    {"monitor",
     "",
     "monitor",
     {opt_port, opt_project, opt_baud, opt_mode, opt_lock_policy,
      opt_follow_identity, opt_identity_token, opt_identity_json, opt_count}},
    {"artifact",
     "package-ota",
     "artifact.package-ota",
     {opt_file, opt_output, opt_target, opt_program_offset, opt_generation,
      opt_image_version, opt_count}},
    {"artifact",
     "merge-uf2",
     "artifact.merge-uf2",
     {opt_boot, opt_application, opt_output, opt_count}},
    {"artifact",
     "check-uf2-range",
     "artifact.check-uf2-range",
     {opt_file, opt_start, opt_end, opt_count}},
    {"components",
     "source",
     "components.source",
     {opt_root, opt_name, opt_check, opt_git, opt_component_dir, opt_submodules,
      opt_init_submodules, opt_count}},
    {"components",
     "check-manifest",
     "components.check-manifest",
     {opt_root, opt_component_dir, opt_name, opt_url, opt_sha256, opt_stamp,
      opt_count}},
#ifdef JH_WITH_INSTALLER
    {"components",
     "ensure",
     "components.ensure",
     {opt_root, opt_name, opt_check, opt_cmake, opt_git, opt_jobs,
      opt_component_dir, opt_sdk_dir, opt_submodules, opt_init_submodules,
      opt_count}},
    {"components",
     "install-archive",
     "components.install-archive",
     {opt_root, opt_name, opt_component_dir, opt_url, opt_sha256, opt_stamp,
      opt_exclude, opt_check, opt_ca_file, opt_count}},
#endif
    {"example",
     "list",
     "example.list",
     {opt_root, opt_input_root, opt_example, opt_count}},
    {"compiler-cache", "", "compiler-cache", {opt_root, opt_name, opt_count}},
    {"tidy",
     "files",
     "tidy.files",
     {opt_root, opt_build_dir, opt_profile, opt_output, opt_count}},
    {"ram",
     "check",
     "ram.check",
     {opt_file, opt_nm, opt_objdump, opt_atomic_helpers, opt_count}},
    {"example",
     "build",
     "example.build",
     {opt_root, opt_input_root, opt_target, opt_example, opt_jobs, opt_python,
      opt_verbose, opt_compiler_cache, opt_count}},
    {"repository",
     "install-hooks",
     "repository.install-hooks",
     {opt_root, opt_git, opt_absolute, opt_count}},
    {"repository", "normalize", "repository.normalize", {opt_file, opt_count}},
    {"repository",
     "check-message",
     "repository.check-message",
     {opt_file, opt_count}},
    {"config", "matrix", "config.matrix", {opt_root, opt_project, opt_count}},
    {"sbom",
     "",
     "sbom",
     {opt_root, opt_inventory, opt_esp_tools, opt_output, opt_check,
      opt_count}},
    {"release",
     "check",
     "release.check",
     {opt_root, opt_tag, opt_release_ref, opt_count}},
    {"docs",
     "links",
     "docs.links",
     {opt_root, opt_include_hardware, opt_count}},
    {"docs",
     "parity",
     "docs.parity",
     {opt_root, opt_include_hardware, opt_count}},
    {"cpd",
     "scan",
     "cpd.scan",
     {opt_root, opt_tool, opt_file, opt_output, opt_language,
      opt_minimum_tokens, opt_count}},
    {"cpd", "inspect", "cpd.inspect", {opt_root, opt_file, opt_count}},
    {"cpd",
     "gate",
     "cpd.gate",
     {opt_root, opt_output, opt_tool, opt_minimum_tokens, opt_count}},
    {"gate",
     "run",
     "gate.run",
     {opt_root, opt_entry, opt_stage, opt_jobs, opt_output, opt_file, opt_tool,
      opt_count}},
    {"ide",
     "vscode",
     "ide.vscode",
     {opt_root, opt_project, opt_check, opt_dry_run, opt_template_only,
      opt_file, opt_assembly, opt_target, opt_board_option, opt_name,
      opt_usb_product, opt_count}},
    {"ide",
     "create-example",
     "ide.create-example",
     {opt_root, opt_output, opt_name, opt_module, opt_target, opt_board_option,
      opt_usb_manufacturer, opt_usb_product, opt_by_id_hint, opt_force,
      opt_dry_run, opt_count}},
    {"ide",
     "sync-board-picker",
     "ide.sync-board-picker",
     {opt_root, opt_project, opt_verbose, opt_count}},
    {"ide",
     "extensions",
     "ide.extensions",
     {opt_root, opt_code, opt_install, opt_yes, opt_count}},
    {"ide",
     "library",
     "ide.library",
     {opt_root, opt_action, opt_project_directory, opt_assembly,
      opt_variant_option, opt_selection, opt_interactive, opt_count}},
    {"ide",
     "refresh-intellisense",
     "ide.refresh-intellisense",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_variant_option, opt_port, opt_bootsel_volume, opt_python, opt_verbose,
      opt_count}},
    {"ide",
     "build",
     "ide.build",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_variant_option, opt_port, opt_bootsel_volume, opt_python, opt_verbose,
      opt_count}},
    {"ide",
     "build-debug",
     "ide.build-debug",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_variant_option, opt_port, opt_bootsel_volume, opt_python, opt_verbose,
      opt_count}},
    {"ide",
     "debug",
     "ide.build-debug",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_variant_option, opt_port, opt_bootsel_volume, opt_python, opt_verbose,
      opt_count}},
    {"ide",
     "clean",
     "ide.clean",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_variant_option, opt_count}},
    {"ide",
     "config-dump",
     "ide.config-dump",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_variant_option, opt_port, opt_bootsel_volume, opt_verbose,
      opt_count}},
    {"ide",
     "debug-tools",
     "ide.debug-tools",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_variant_option, opt_verbose, opt_count}},
    {"ide",
     "configure-debug",
     "ide.configure-debug",
     {opt_root, opt_host_environment, opt_settings, opt_check, opt_yes,
      opt_count}},
    {"ide",
     "check-hardware",
     "ide.check-hardware",
     {opt_root, opt_project, opt_watch, opt_verbose, opt_count}},
    {"ide",
     "ota-discover",
     "ide.ota-discover",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_variant_option, opt_port, opt_bootsel_volume, opt_verbose, opt_host,
      opt_count}},
    {"ide",
     "resolve-selection",
     "ide.resolve-selection",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_count}},
    {"ide",
     "select-board",
     "ide.select-board",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_selection, opt_interactive, opt_count}},
    {"ide",
     "monitor",
     "ide.monitor",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_variant_option, opt_port, opt_bootsel_volume, opt_verbose, opt_baud,
      opt_lock_policy, opt_count}},
    {"ide",
     "monitor-probe",
     "ide.monitor-probe",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_variant_option, opt_port, opt_bootsel_volume, opt_verbose, opt_baud,
      opt_lock_policy, opt_count}},
    {"ide",
     "monitor-any",
     "ide.monitor-any",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_variant_option, opt_port, opt_bootsel_volume, opt_verbose, opt_baud,
      opt_lock_policy, opt_count}},
    {"ide",
     "list-ports",
     "ide.list-ports",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_port, opt_bootsel_volume, opt_verbose, opt_count}},
    {"ide",
     "change-port",
     "ide.change-port",
     {opt_root, opt_project, opt_port, opt_count}},
    {"ide",
     "upload",
     "ide.upload",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_variant_option, opt_port, opt_bootsel_volume, opt_python, opt_verbose,
      opt_allow_unverified_port, opt_count}},
    {"ide",
     "clear-identity",
     "ide.clear-identity",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_variant_option, opt_port, opt_bootsel_volume, opt_python, opt_verbose,
      opt_allow_unverified_port, opt_count}},
    {"ide",
     "upload-uf2",
     "ide.upload-uf2",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_variant_option, opt_port, opt_bootsel_volume, opt_python, opt_verbose,
      opt_count}},
    {"ide",
     "upload-ota",
     "ide.upload-ota",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_variant_option, opt_port, opt_bootsel_volume, opt_python, opt_verbose,
      opt_host, opt_interactive, opt_count}},
    {"project",
     "clean",
     "project.clean",
     {opt_root, opt_project, opt_target, opt_board_option, opt_assembly,
      opt_variant_option, opt_manifest_only, opt_count}},
    {"artifact",
     "image-base64",
     "artifact.image-base64",
     {opt_file, opt_output, opt_name, opt_line_width, opt_count}},
    {"ota",
     "firewall",
     "ota.firewall",
     {opt_port, opt_probe_interface, opt_network, opt_yes, opt_check,
      opt_dry_run, opt_count}},
    {"windows",
     "inventory",
     "windows.inventory",
     {opt_root, opt_firmware_only, opt_count}},
#ifdef JH_WITH_INSTALLER
    {"windows",
     "tools",
     "windows.tools",
     {opt_root, opt_tools_root, opt_build_dir, opt_python, opt_check,
      opt_prefer_managed, opt_cmake, opt_git, opt_riscv_gcc, opt_count}},
#endif
    {"esp",
     "setup",
     "esp.setup",
     {opt_root, opt_git, opt_idf_dir, opt_python, opt_check, opt_sources_only,
      opt_submodules, opt_init_submodules, opt_count}},
    {"fixture",
     "verify",
     "fixture.verify",
     {opt_port,
      opt_report,
      opt_root,
      opt_assembly,
      opt_target,
      opt_board_option,
      opt_runtime,
      opt_records,
      opt_timeout_ms,
      opt_require_bus,
      opt_size,
      opt_pause_ms,
      opt_dtr_stuck_ms,
      opt_identity,
      opt_serial,
      opt_skip_reset,
      opt_initiator_port,
      opt_responder_port,
      opt_initiator_log,
      opt_responder_log,
      opt_duration_ms,
      opt_minimum,
      opt_resume_stability,
      opt_output,
      opt_host,
      opt_ota_port,
      opt_password_env,
      opt_artifact_dir,
      opt_status_only,
      opt_coexistence,
      opt_expected_gspi_hz,
      opt_expected_gspi_program,
      opt_image_a,
      opt_image_b,
      opt_soak_seconds,
      opt_address,
      opt_name,
      opt_reconnects,
      opt_burst,
      opt_stream_seconds,
      opt_stream_rate,
      opt_saturation_frames,
      opt_saturation_hold_ms,
      opt_count}},
    {"fixture",
     "prepare",
     "fixture.prepare",
     {opt_root, opt_host, opt_valid_days, opt_count}},
};

static const char usage[] =
    "Usage: jh [--help | --version] [--json]\n"
    "       jh json inspect --file <path> [options]\n"
    "       jh hardware (list | select | resolve | finalize | identity) --root "
    "<path>"
    " --config-dir <path> [options]\n"
    "       jh firmware read --project <path> --assembly <name> --output "
    "<path> [options]\n"
    "       jh firmware upload --file <ELF> --interface <script> "
    "--target-config <script> [options]\n"
    "       jh firmware write --root <path> --project <path> [file] [options]\n"
    "       jh json validate --file <path> --schema <path> [--json]\n"
    "       jh generate device-defaults --root <path> (--check | --write)"
    " [options]\n"
    "       jh generate features --root <path> (--check | --write)"
    " [options]\n"
    "       jh generate boards --root <path> (--check | --write)"
    " [--boards-root <path>] [--output-root <path>]\n"
    "       jh generate examples --root <path> (--check | --write)\n"
    "       jh generate workspace --root <path> (--check | --write)\n"
    "       jh generate all --root <path> (--check | --write)"
    " [--report-file <path>]\n"
    "       jh repository files --root <path> --git <executable> "
    "[options]\n"
    "       jh repository install-hooks --root <path> [--git <path>]"
    " [--absolute]\n"
    "       jh config inspect [--header <path>] [--define <NAME[=VALUE]>]..."
    " [--preinclude <path>]\n"
    "       jh config directives --file <path>\n"
    "       jh config build --root <path> --target <id> [options] --json\n"
    "       jh config matrix --root <path> --project <path> --json\n"
    "       jh config cmake --root <path> --target <id> --output <path> "
    "[options]\n"
    "       jh feature list (--root <path> | --config-root <path>)\n"
    "       jh feature resolve (--root <path> | --config-root <path>)"
    " [--request <SYMBOL[=VALUE]> [--source <text>]]... [options]\n"
    "       jh feature resolve (--root <path> | --config-root <path>)"
    " --file <path> [options]\n"
    "       jh feature lint (--root <path> | --config-root <path>)"
    " [--input-root <path>]... [options]\n"
    "       jh config manifest --file <path> [--label <text>]\n"
    "       jh board (list | validate) --root <path> [--boards-root <path>]\n"
    "       jh board default --root <path> [--boards-root <path>]"
    " --target <id>\n"
    "       jh board config --root <path> --target <id> [--board <id>]"
    " (--output-dir <path> | --json) [options]\n"
    "       jh clock check --root <path> [--boards-root <path>]"
    " [--clocks <path>] [--esp-sdkconfig <TARGET=PATH>]...\n"
    "       jh clock list --root <path> [--boards-root <path>]"
    " [--clocks <path>]\n"
    "       jh target list --root <path> [--boards-root <path>]\n"
    "       jh target facts --root <path> [--boards-root <path>]"
    " --target <id>\n"
    "       jh library key --config-dir <path> [--assembly <name>]"
    " [--request <text>]...\n"
    "       jh library build --root <path> --target <id> [options]\n"
    "       jh library build --root <path> --credentials <path> --target <id> "
    "[options]\n"
    "       jh credentials configure --project <path> [--template <path>] "
    "[--test]\n"
    "       jh library install --build-dir <path> --prefix <path>\n"
    "       jh library inspect --prefix <path>\n"
    "       jh esp (build | artifacts) --root <path> --project <path>"
    " [options]\n"
    "       jh esp flash --root <path> --project <path> --port <port>"
    " [--sha256 <hex>] [--identity-json <json>] [--require-available] "
    "[options]\n"
    "       jh compile --root <path> --project <path>"
    " [--dry-run | --configure-only] [--compile-db | --neutral-identity]"
    " [--uf2-copy <dir>] [--ota-copy <dir>] [options]\n";
static const char workflow_usage[] =
    "       jh esp setup --root <path> [--check | --sources-only]\n"
    "       jh components source --root <path> --name <component>"
    " [--component-dir <path>] [--check]\n"
    "       jh components check-manifest --root <path> --component-dir <path>"
    " --name <executable> [--url <url> --sha256 <hex> --stamp <text>]\n"
#ifdef JH_WITH_INSTALLER
    "       jh windows tools --root <path> [--check] [--prefer-managed]\n"
    "       jh components ensure --root <path> --name <component>"
    " [--check] [--jobs <count>]\n"
    "       jh components install-archive --root <path> --component-dir "
    "<path>\n"
    "          --name <executable> --url <url> --sha256 <hex> --stamp <text>"
    " [--exclude <path>] [--ca-file <path>] [--check]\n"
#endif
    "       jh example list --root <path>\n"
    "       jh ide refresh-intellisense --root <path> --project <path>"
    " [--assembly <name>] [--variant <id>]\n"
    "       jh ide build|build-debug|clean --root <path> --project <path>"
    " [--assembly <name>] [--variant <id>]\n"
    "       jh ide config-dump --root <path> --project <path> [--json]\n"
    "       jh ide debug-tools --root <path> --project <path> [--json]\n"
    "       jh ide configure-debug --root <path> [--host-environment <path>]\n"
    "          [--settings <path>] [--check | --yes]\n"
    "       jh ide check-hardware --root <path> --project <path> [--watch]\n"
    "       jh vscode --root <path> [<action>] [options]\n"
    "       jh ide ota-discover --root <path> --project <path> [--host "
    "<address>] [--json]\n"
    "       jh ide resolve-selection --root <path> --project <path>"
    " (--target <id> [--board <id>] | --assembly <name>) --json\n"
    "       jh ide sync-board-picker --root <path> --project <path> "
    "[--verbose] [--json]\n"
    "       jh ide select-board --root <path> --project <path>"
    " [--selection <choice> | --interactive]\n"
    "       jh ide monitor|monitor-probe|monitor-any --root <path> --project "
    "<path>"
    " [--port <port>] [--baud <count>] [--lock-policy <policy>]\n"
    "       jh ide list-ports --root <path> [--project <path>] [--json]\n"
    "       jh ide change-port --project <path> [--port <port>]\n"
    "       jh ide upload|clear-identity --root <path> --project <path>"
    " [--assembly <name>] [--variant <id>] [--port <port>]\n"
    "          [--bootsel-volume <id>] [--allow-unverified-port]\n"
    "       jh ide upload-uf2|upload-ota --root <path> --project <path>"
    " [--assembly <name>] [--variant <id>]\n"
    "       jh example build --root <path> --target <id> [--example <name>]..."
    " [--jobs <count>] [--compiler-cache]\n"
    "       jh compiler-cache --root <path> --name <label> [--json]\n"
    "       jh tidy files --root <path> --build-dir <path> --profile "
    "host|mock|stm32|tools [--output <path>]\n"
    "       jh ram check --file <ELF> --nm <path> --objdump <path> "
    "[--atomic-helpers none|wide|all]\n"
    "       jh sbom --root <path> [--check | --output <path>]\n"
    "       jh release check --root <path> [--tag <name> --release-ref <ref>]\n"
    "       jh docs links|parity --root <path> [--include-hardware-fixtures]\n"
    "       jh cpd scan --root <path> --tool <pmd> --file <source list>\n"
    "          --output <report> --language <cpp|python> [--minimum-tokens "
    "<count>]\n"
    "       jh cpd inspect --root <path> --file <report> [--json]\n"
    "       jh cpd gate --root <path> [--output <directory>] [--tool <pmd>]\n"
    "          [--minimum-tokens <count>]\n"
    "       jh gate run --root <path> --entry <path> --output "
    "<stage-times.tsv>\n"
    "          --stage <name> [--stage <name>]... [--tool <interpreter>]\n"
    "       jh ide create-example --root <path> [--output <dir>] [--name "
    "<name>]\n"
    "          [--module <name>] [--target <id>] [--board <id>] [--force] "
    "[--dry-run]\n"
    "          [--usb-manufacturer <name>] [--usb-product <name>] "
    "[--by-id-hint <text>]\n"
    "       jh ide vscode sync|check --project <path> [--root <path>] [--file "
    "<project additions>]\n"
    "       jh ide library --root <path> --action <action> [--selection "
    "<target:board> | --config-dir <path> [--assembly <id>] [--variant <id>]] "
    "[--interactive]\n"
    "       jh ide extensions --root <path> [--install [--yes]] [--code "
    "<path>]\n"
    "       jh project clean --root <path> --project <path> [options]\n"
    "       jh windows inventory [--root <path>] [--firmware-only] [--json]\n"
    "       jh repository (normalize | check-message) --file <path>\n"
    "\n";
static const char device_usage[] =
    "       jh artifact image-base64 --file <path> [--output <path>]"
    " [--name <identifier>] [--line-width <count>] [--json]\n"
    "       jh ota firewall [--interface <name>] [--network <CIDR>]"
    " [--port <port>] [--check | --dry-run | --yes] [--json]\n"
    "       jh artifact package-ota --file <bin> --output <ota> --target <id>\n"
    "          --program-offset <bytes> --generation <number> --image-version "
    "<text>\n"
    "       jh artifact merge-uf2 --boot <uf2> --application <uf2> --output "
    "<uf2>\n"
    "       jh artifact check-uf2-range --file <uf2> --start <address> --end "
    "<address>\n"
    "       jh ota discover [--host <name|IPv4>] [--port <port>]\n"
    "          [--listen-port <port>] [--timeout-ms <count>] [--json]\n"
    "       jh ota upload --file <path> --target <id> --host <name|IPv4>\n"
    "          [--password-env <name>] [--allow-empty-password] [--port "
    "<port>]\n"
    "          [--listen-port <port>] [--slot-size <bytes>] [--sha256 <hex>]\n"
    "          [--output <signed.ota>] [--timeout-ms <count>] [--json]\n"
    "       jh serial list [--identity-json <json>] [--verified] [--json]\n"
    "       jh serial check --port <port> [--identity-json <json>] "
    "[--require-available]\n"
    "       jh bootsel list [--bootsel-volume <id>] [--json]\n"
    "       jh bootsel validate --file <uf2> [--json]\n"
    "       jh bootsel upload --file <uf2> [--bootsel-volume <id>] [--port "
    "<port>]\n"
    "          [--identity-json <json>] [--timeout-ms <count>] [--json]\n"
    "       jh monitor [--port <port>] [--project <path>] [--baud <count>]\n"
    "          [--mode <pico|probe|esp|any>] [--lock-policy <policy>]\n"
    "          [--follow-identity] [--identity-json <json>]\n"
    "          [--identity-token <text>]...\n"
    "       jh fixture verify <fixture> [--port <port> | --report <path> |\n"
    "          --initiator-port <port> --responder-port <port> |\n"
    "          --initiator-log <path> --responder-log <path>]\n"
    "          [--root <path>] [--assembly <name>] [--target <id>]\n"
    "          [--board <id>] [--runtime <id>] [--records <count>]\n"
    "          [--timeout-ms <count>] [--require-bus] [--size <number>]\n"
    "          [--pause-ms <count>] [--dtr-stuck-ms <count>] [--identity]\n"
    "          [--serial <id>] [--skip-reset] [--duration-ms <count>]\n"
    "          [--minimum <count>] [--resume-stability] [--output <path>]\n"
    "          [--host <name|IPv4>] [--ota-port <port>] [--password-env "
    "<name>]\n"
    "          [--artifact-dir <path>] [--status-only] [--coexistence]\n"
    "          [--expected-gspi-hz <number>] [--expected-gspi-program <0|1>]\n"
    "          [--image-a <path>] [--image-b <path>]\n"
    "          [--soak-seconds <count>] [--address <address>] [--name <name>]\n"
    "          [--reconnects <count>] [--burst <count>]\n"
    "          [--stream-seconds <count>] [--stream-rate <count>]\n"
    "          [--saturation-frames <count>] [--saturation-hold-ms <count>]\n"
    "          [--json]\n"
    "       jh fixture prepare <fixture> --root <path> --host <IPv4>\n"
    "          [--valid-days <count>] [--json]\n\n"
    "Read JSON, select a value and optionally compare or write it,\n"
    "generate the C defaults of the HAL component types or the feature\n"
    "registry artifacts, evaluate a project's hal_project_config.h as\n"
    "the build reads it, or list the feature registry, resolve the\n"
    "features one build requests and lint the feature requests of project\n"
    "headers and manifests, validate and list the board registry,\n"
    "generate its artifacts and the configuration of one build, or\n"
    "check and list the clock tree registry, list the targets with a\n"
    "linkable library and their build facts, build, install and\n"
    "inspect the linkable library of a target, or build and verify an\n"
    "ESP-IDF firmware project.\n";

static void arguments_init(jh_arguments_t *args) {
  memset(args, 0, sizeof *args);
  for (size_t i = 0; i < opt_count; ++i) {
    args->values[i] = "";
    (void)jh_list_init(&args->lists[i]);
  }
  (void)jh_list_init(&args->command);
}

static void arguments_destroy(jh_arguments_t *args) {
  for (size_t i = 0; i < opt_count; ++i)
    jh_list_destroy(&args->lists[i]);
  jh_list_destroy(&args->command);
}

static void parse_arguments(jh_cli_t *ctx, size_t argc,
                            const char *const *argv) {
  jh_arguments_t parsed;
  arguments_init(&parsed);
  bool positional = false;
  for (size_t i = 1; i < argc && ctx->failure.status == HAL_OK; ++i) {
    const char *text = argv[i];
    size_t bad;
    if (!jh_cli_require(ctx, jb_utf8_validate(text, strlen(text), &bad), 2,
                        "argument is not valid UTF-8"))
      break;
    if (!positional && strcmp(text, "--") == 0) {
      positional = true;
      continue;
    }
    if (positional || text[0] != '-') {
      (void)jh_cli_ok(ctx, jh_list_push(&parsed.command, jh_span(text)));
      continue;
    }
    const char *expanded = strcmp(text, "-h") == 0   ? "--help"
                           : strcmp(text, "-V") == 0 ? "--version"
                                                     : text;
    const char *equal = strchr(expanded, '=');
    const jb_json_span_t name = {expanded, equal == NULL
                                               ? strlen(expanded)
                                               : (size_t)(equal - expanded)};
    size_t id = 0;
    while (id < opt_count) {
      const size_t length = strlen(options[id].name);
      if (name.length == length + 2 && expanded[0] == '-' &&
          expanded[1] == '-' &&
          memcmp(expanded + 2, options[id].name, length) == 0)
        break;
      ++id;
    }
    if (id == opt_count) {
      (void)jh_cli_error(ctx, HAL_EINVAL, 2,
                         JH_PARTS(jh_span("unknown option: "), jh_span(text)));
      break;
    }
    const bool repeatable =
        id == opt_define || id == opt_request || id == opt_compiler_flag ||
        id == opt_source || id == opt_required_feature ||
        id == opt_input_root || id == opt_esp_sdkconfig ||
        id == opt_feature_option || id == opt_include_dir ||
        id == opt_link_library || id == opt_identity_token ||
        id == opt_example || id == opt_stage;
    if (parsed.present[id] && !repeatable) {
      (void)jh_cli_error(
          ctx, HAL_EINVAL, 2,
          JH_PARTS(jh_span("option specified more than once: "), name));
      break;
    }
    parsed.present[id] = true;
    if (options[id].value != NULL) {
      if (equal != NULL)
        parsed.values[id] = equal + 1;
      else {
        if (i + 1 == argc || strncmp(argv[i + 1], "--", 2) == 0) {
          (void)jh_cli_error(
              ctx, HAL_EINVAL, 2,
              JH_PARTS(jh_span("option requires a value: "), name));
          break;
        }
        parsed.values[id] = argv[++i];
        if (!jh_cli_require(ctx,
                            jb_utf8_validate(parsed.values[id],
                                             strlen(parsed.values[id]), &bad),
                            2, "argument is not valid UTF-8"))
          break;
      }
      if (repeatable)
        (void)jh_cli_ok(
            ctx, jh_list_push(&parsed.lists[id], jh_span(parsed.values[id])));
    } else if (equal != NULL) {
      (void)jh_cli_error(
          ctx, HAL_EINVAL, 2,
          JH_PARTS(jh_span("flag does not take a value: "), name));
    }
  }
  if (ctx->failure.status == HAL_OK) {
    arguments_destroy(&ctx->args);
    ctx->args = parsed;
  } else
    arguments_destroy(&parsed);
}

static void select_command(jh_cli_t *ctx) {
  const size_t count = jb_vector_size(&ctx->args.command);
  if (count == 0 || ctx->failure.status != HAL_OK)
    return;
  if (count <= 3) {
    const char *first = jb_string_data(jh_list_at(&ctx->args.command, 0));
    const char *second =
        count >= 2 ? jb_string_data(jh_list_at(&ctx->args.command, 1)) : "";
    for (size_t i = 0; i < COUNTOF(commands); ++i)
      if ((count < 3 || i == cmd_firmware_write || i == cmd_ide_vscode ||
           i == cmd_fixture_verify || i == cmd_fixture_prepare) &&
          strcmp(first, commands[i].first) == 0 &&
          strcmp(second, commands[i].second) == 0) {
        ctx->command = &commands[i];
        return;
      }
  }
  (void)jh_cli_require(ctx, HAL_EINVAL, 2, "unknown command; use jh --help");
}

static void reject_foreign_options(jh_cli_t *ctx) {
  for (size_t id = 0; id < opt_machine && ctx->failure.status == HAL_OK; ++id) {
    if (!ctx->args.present[id])
      continue;
    const jh_option_id_t *accepted = ctx->command->accepted;
    bool found = false;
    for (size_t i = 0; accepted[i] != opt_count; ++i)
      found = found || (size_t)accepted[i] == id;
    if (!found)
      (void)jh_cli_error(
          ctx, HAL_EINVAL, 2,
          JH_PARTS(jh_span("--"), jh_span(options[id].name),
                   jh_span(" does not apply to "), jh_span(ctx->command->first),
                   jh_span(ctx->command->second[0] != '\0' ? " " : ""),
                   jh_span(ctx->command->second)));
  }
}

/* Setup and workspace management commands are separate from editor tasks. */
static bool vscode_action(size_t id) {
  return strcmp(commands[id].first, "ide") == 0 && id != cmd_ide_vscode &&
         id != cmd_ide_configure_debug && id != cmd_ide_create_example &&
         id != cmd_ide_extensions && id != cmd_ide_library &&
         id != cmd_ide_resolve_selection;
}

/* List global options and the options accepted by at least one command in
 * the requested interface. The launcher supplies its own HAL root. */
static bool option_listed(size_t id, bool vscode) {
  if (vscode && id == opt_root)
    return false;
  if (id >= opt_machine)
    return true;
  for (size_t c = 0; c < COUNTOF(commands); ++c) {
    if (vscode && !vscode_action(c))
      continue;
    for (size_t i = 0; commands[c].accepted[i] != opt_count; ++i)
      if ((size_t)commands[c].accepted[i] == id)
        return true;
  }
  return false;
}

static void show_help(jh_cli_t *ctx, bool vscode) {
  jb_string_t text = {0};
  hal_status_t status = jb_string_init(&text, jb_heap_allocator());
  if (vscode) {
    jh_put(&text, &status, "usage: jh-vscode [action] [options]\n\nActions:\n");
    for (size_t i = 0; i < COUNTOF(commands); ++i) {
      if (!vscode_action(i))
        continue;
      jh_put(&text, &status, "  ");
      jh_put(&text, &status, commands[i].second);
      jh_put(&text, &status, "\n");
    }
    jh_put(&text, &status, "\nOptions:\n");
  } else {
    jh_put(&text, &status, usage);
    jh_put(&text, &status, workflow_usage);
    jh_put(&text, &status, device_usage);
  }
  for (size_t i = 0; i < COUNTOF(options) && status == HAL_OK; ++i) {
    if (!option_listed(i, vscode))
      continue;
    jh_put(&text, &status, "  --");
    jh_put(&text, &status, options[i].name);
    if (options[i].value != NULL) {
      jh_put(&text, &status, " ");
      jh_put(&text, &status, options[i].value);
    }
    jh_put(&text, &status, "\n      ");
    jh_put(&text, &status, options[i].description);
    jh_put(&text, &status, "\n");
  }
  (void)jh_cli_ok(ctx, status);
  if (ctx->json) {
    jh_result_begin(ctx, jb_string_size(&text), 32);
    jh_result_text(ctx, "command", "help");
    jh_result_text(ctx, "status", "HAL_OK");
    jh_result_string(ctx, "help", jh_string_span(&text));
    (void)jh_result_finish(ctx);
  } else
    (void)jh_cli_stdout(ctx, jh_string_span(&text));
  jb_string_destroy(&text);
}

/* Both launchers forward argv intact. Keep editor exit codes and version
 * output here, then use the same commands and validation as 'jh ide'. */
static bool select_vscode_action(jh_cli_t *ctx) {
  const size_t count = jb_vector_size(&ctx->args.command);
  if (ctx->args.present[opt_version] && !ctx->args.present[opt_help]) {
    (void)jh_cli_stdout(ctx, jh_span("jh-vscode " JH_TOOL_VERSION "\n"));
    return false;
  }
  if (count == 1 || ctx->args.present[opt_help]) {
    show_help(ctx, true);
    return false;
  }
  if (!jh_cli_require(ctx, count == 2 ? HAL_OK : HAL_EINVAL, 2,
                      "jh-vscode takes one action"))
    return false;
  const char *action = jb_string_data(jh_list_at(&ctx->args.command, 1));
  for (size_t i = 0; i < COUNTOF(commands); ++i) {
    if (vscode_action(i) && strcmp(action, commands[i].second) == 0) {
      ctx->command = &commands[i];
      return true;
    }
  }
  return jh_cli_error(
      ctx, HAL_EUNSUPPORTED, 8,
      JH_PARTS(jh_span("unsupported action '"), jh_span(action), jh_span("'")));
}

static bool validate_json_version(jh_cli_t *ctx) {
  if (ctx->args.present[opt_json_version]) {
    if (!jh_cli_require(ctx, ctx->json ? HAL_OK : HAL_EINVAL, 2,
                        "--json-version requires --json"))
      return false;
    const size_t requested =
        jh_cli_count(ctx, opt_json_version, 1, UINT32_MAX,
                     "--json-version requires an unsigned major version");
    if (!jh_cli_require(ctx, requested == 1 ? HAL_OK : HAL_EUNSUPPORTED, 2,
                        "unsupported JSON result version; supported: 1"))
      return false;
  }
  return true;
}

static int dispatch(jh_cli_t *ctx, size_t argc, const char *const *argv) {
  parse_arguments(ctx, argc, argv);
  if (jb_vector_size(&ctx->args.command) &&
      strcmp(jb_string_data(jh_list_at(&ctx->args.command, 0)), "vscode") ==
          0) {
    if (!select_vscode_action(ctx))
      return 0;
  } else {
    select_command(ctx);
  }
  if (ctx->failure.status != HAL_OK)
    return 0;
  if (!validate_json_version(ctx))
    return 0;
  if (ctx->args.present[opt_help] || argc == 1) {
    show_help(ctx, false);
    return 0;
  }
  if (ctx->args.present[opt_version]) {
    for (size_t id = 0; id < opt_machine; ++id)
      if (ctx->args.present[id]) {
        (void)jh_cli_require(ctx, HAL_EINVAL, 2,
                             "--version does not take command options");
        return 0;
      }
    if (!jh_cli_require(
            ctx, jb_vector_size(&ctx->args.command) == 0 ? HAL_OK : HAL_EINVAL,
            2, "--version is a root option"))
      return 0;
    if (ctx->json) {
      jh_result_begin(ctx, 128, 32);
      jh_result_text(ctx, "command", "version");
      jh_result_text(ctx, "status", "HAL_OK");
      jh_result_text(ctx, "version", JH_TOOL_VERSION);
      (void)jh_result_finish(ctx);
    } else
      (void)jh_cli_stdout(ctx, jh_span("jh " JH_TOOL_VERSION "\n"));
    return 0;
  }
  if (!jh_cli_require(ctx, ctx->command != NULL ? HAL_OK : HAL_EINVAL, 2,
                      "a command is required"))
    return 0;
  reject_foreign_options(ctx);
  jb_string_t base = {0};
  (void)jh_cli_ok(ctx, jb_string_init(&base, jb_heap_allocator()));
  if (ctx->failure.status == HAL_OK)
    (void)jh_cli_ok(ctx, jh_working_directory(&base, &ctx->failure));
  ctx->base = jh_cli_text(ctx, JH_PARTS(jh_string_span(&base)));
  jb_string_destroy(&base);
  if (ctx->failure.status != HAL_OK)
    return 0;
  switch ((jh_command_id_t)(ctx->command - commands)) {
  case cmd_inspect:
    return jh_cli_inspect(ctx);
  case cmd_validate:
    return jh_cli_validate(ctx);
  case cmd_defaults:
    return jh_cli_defaults(ctx);
  case cmd_features:
    return jh_cli_features(ctx);
  case cmd_generate_all:
    return jh_cli_generate_all(ctx);
  case cmd_generate_examples:
  case cmd_generate_workspace:
    return jh_cli_generate_vscode(ctx);
  case cmd_repository:
    return jh_cli_repository(ctx);
  case cmd_repository_hooks:
    return jh_cli_repository_hooks(ctx);
  case cmd_config:
    return jh_cli_config(ctx);
  case cmd_directives:
    return jh_cli_directives(ctx);
  case cmd_feature_list:
    return jh_cli_feature_list(ctx);
  case cmd_feature_resolve:
    return jh_cli_feature_resolve(ctx);
  case cmd_feature_lint:
    return jh_cli_feature_lint(ctx);
  case cmd_manifest:
    return jh_cli_manifest(ctx);
  case cmd_board_list:
    return jh_cli_board_list(ctx);
  case cmd_board_validate:
    return jh_cli_board_validate(ctx);
  case cmd_board_default:
    return jh_cli_board_default(ctx);
  case cmd_clock_check:
    return jh_cli_clock_check(ctx);
  case cmd_clock_list:
    return jh_cli_clock_list(ctx);
  case cmd_boards:
    return jh_cli_boards(ctx);
  case cmd_board_config:
    return jh_cli_board_config(ctx);
  case cmd_project_build:
    return jh_cli_project_build(ctx, false);
  case cmd_project_cmake:
    return jh_cli_project_build(ctx, true);
  case cmd_firmware:
    return jh_cli_firmware(ctx);
  case cmd_firmware_upload:
    return jh_cli_firmware_upload(ctx);
  case cmd_firmware_write:
    return jh_cli_firmware_write(ctx);
  case cmd_hardware_list:
  case cmd_hardware_select:
  case cmd_hardware_resolve:
  case cmd_hardware_finalize:
  case cmd_hardware_identity:
    return jh_cli_hardware(ctx, (jh_command_id_t)(ctx->command - commands));
  case cmd_target_list:
    return jh_cli_target_list(ctx);
  case cmd_target_facts:
    return jh_cli_target_facts(ctx);
  case cmd_library_key:
    return jh_cli_library_key(ctx);
  case cmd_library_build:
    return jh_cli_library_build(ctx);
  case cmd_library_install:
    return jh_cli_library_install(ctx);
  case cmd_library_inspect:
    return jh_cli_library_inspect(ctx);
  case cmd_credentials_configure:
    return jh_cli_credentials_configure(ctx);
  case cmd_esp_build:
  case cmd_esp_flash:
  case cmd_esp_artifacts:
    return jh_cli_esp(ctx, (jh_command_id_t)(ctx->command - commands));
  case cmd_compile:
  case cmd_project_clean:
  case cmd_ide_intellisense:
  case cmd_ide_build:
  case cmd_ide_build_debug:
  case cmd_ide_debug:
  case cmd_ide_clean:
  case cmd_ide_config_dump:
  case cmd_ide_debug_tools:
  case cmd_ide_ota_discover:
  case cmd_ide_resolve_selection:
  case cmd_ide_monitor:
  case cmd_ide_monitor_probe:
  case cmd_ide_monitor_any:
  case cmd_ide_list_ports:
  case cmd_ide_upload:
  case cmd_ide_clear_identity:
  case cmd_ide_upload_uf2:
  case cmd_ide_upload_ota:
    return jh_cli_compile(ctx);
  case cmd_ide_check_hardware:
    return jh_cli_ide_check_hardware(ctx);
  case cmd_ide_configure_debug:
    return jh_cli_ide_configure_debug(ctx);
  case cmd_ide_change_port:
    return jh_cli_ide_change_port(ctx);
  case cmd_ide_select_board:
    return jh_cli_ide_select_board(ctx);
  case cmd_esp_setup:
    return jh_cli_esp_setup(ctx);
  case cmd_components_manifest:
    return jh_cli_component_manifest(ctx);
  case cmd_components_source:
#ifdef JH_WITH_INSTALLER
  case cmd_components_ensure:
#endif
    return jh_cli_components(ctx);
#ifdef JH_WITH_INSTALLER
  case cmd_components_archive:
    return jh_cli_component_archive(ctx);
  case cmd_windows_tools:
    return jh_cli_windows_tools(ctx);
#endif
  case cmd_compiler_cache:
    return jh_cli_compiler_cache(ctx);
  case cmd_tidy:
    return jh_cli_tidy(ctx);
  case cmd_ram:
    return jh_cli_ram(ctx);
  case cmd_examples_list:
  case cmd_examples_build:
    return jh_cli_examples(ctx);
  case cmd_project_matrix:
    return jh_cli_project_matrix(ctx);
  case cmd_sbom:
    return jh_cli_sbom(ctx);
  case cmd_release_check:
    return jh_cli_release(ctx);
  case cmd_docs_links:
  case cmd_docs_parity:
    return jh_cli_docs(ctx);
  case cmd_cpd_scan:
  case cmd_cpd_inspect:
    return jh_cli_cpd(ctx);
  case cmd_cpd_gate:
    return jh_cli_cpd_gate(ctx);
  case cmd_gate_run:
    return jh_cli_gate(ctx);
  case cmd_repository_normalize:
  case cmd_repository_check_message:
    return jh_cli_hook_text(ctx);
  case cmd_ide_vscode:
  case cmd_ide_create_example:
  case cmd_ide_sync_board_picker:
    return jh_cli_ide_vscode(ctx);
  case cmd_ide_extensions:
    return jh_cli_ide_extensions(ctx);
  case cmd_ide_library:
    return jh_cli_ide_library(ctx);
  case cmd_image_base64:
    return jh_cli_image_base64(ctx);
  case cmd_ota_firewall:
    return jh_cli_ota_firewall(ctx);
  case cmd_windows_inventory:
    return jh_cli_windows_inventory(ctx);
  case cmd_ota_discover:
    return jh_cli_ota_discover(ctx);
  case cmd_ota_upload:
    return jh_cli_ota_upload(ctx);
  case cmd_serial_list:
    return jh_cli_serial_list(ctx);
  case cmd_serial_check:
    return jh_cli_serial_check(ctx);
  case cmd_bootsel_list:
    return jh_cli_bootsel_list(ctx);
  case cmd_bootsel_validate:
    return jh_cli_bootsel_validate(ctx);
  case cmd_bootsel_upload:
    return jh_cli_bootsel_upload(ctx);
  case cmd_monitor:
    return jh_cli_monitor(ctx);
  case cmd_artifact_package_ota:
  case cmd_artifact_merge_uf2:
  case cmd_artifact_check_uf2_range:
    return jh_cli_artifact(ctx, (jh_command_id_t)(ctx->command - commands));
  case cmd_fixture_verify:
    return jh_cli_fixture_verify(ctx);
  case cmd_fixture_prepare:
    return jh_cli_fixture_prepare(ctx);
  }
  (void)jh_cli_require(ctx, HAL_EINTERNAL, 3, "unexpected failure");
  return 0;
}

static void fallback_json(bool requested, hal_status_t status) {
  if (requested) {
    (void)fprintf(stdout,
                  "{\"formatVersion\":1,\"command\":\"jh\",\"status\":\"%s\","
                  "\"message\":\"operation failed\"}\n",
                  hal_status_to_string(status));
    (void)fflush(stdout);
  }
}

static const char *failure_message(const jh_failure_t *failure) {
  if (jb_string_size(&failure->message) != 0)
    return jb_string_data(&failure->message);
  return failure->status == HAL_ENOMEM || failure->status == HAL_EOVERFLOW
             ? "allocation failed"
             : "operation failed";
}

static int report_failure(jh_cli_t *ctx) {
  /* A fresh record permits rendering the original error; keep its owned
   * strings alive until the result has been published. */
  jh_failure_t error = ctx->failure;
  memset(&ctx->failure, 0, sizeof ctx->failure);
  jh_failure_init(&ctx->failure);
  const bool no_message = jb_string_size(&error.message) == 0;
  const char *message = failure_message(&error);
  int exit_code = error.status == HAL_ENOMEM ? 4 : error.exit_code;
  if (ctx->location.located && !no_message)
    (void)fprintf(stderr, "%s:%zu:%zu: %s (%s)\n",
                  jb_string_data(&ctx->location.source), ctx->location.line,
                  ctx->location.column, message,
                  hal_status_to_string(error.status));
  else
    (void)fprintf(stderr, "jh: %s (%s)\n", message,
                  hal_status_to_string(error.status));
  if (no_message)
    fallback_json(ctx->json, error.status);
  else if (ctx->json) {
    jh_result_begin(
        ctx,
        jb_string_size(&ctx->location.source) + jb_string_size(&error.message) +
            jb_string_size(&error.detail) + jb_string_size(&error.related) +
            jb_string_size(&error.argument) + 1024,
        /* Includes structured hardware diagnostic detail. */
        48);
    jh_result_text(ctx, "command",
                   ctx->command == NULL ? "jh" : ctx->command->name);
    jh_result_text(ctx, "status", hal_status_to_string(error.status));
    jh_result_string(ctx, "message", jh_string_span(&error.message));
    if (ctx->command == &commands[cmd_firmware] ||
        ctx->command == &commands[cmd_firmware_upload] ||
        ctx->command == &commands[cmd_firmware_write])
      jh_result_text(ctx, "deviceState",
                     ctx->device_state ? ctx->device_state : "unchanged");
    if (ctx->command == &commands[cmd_firmware])
      jh_result_boolean(ctx, "changed", ctx->firmware_published);
    if (ctx->command == &commands[cmd_project_build] ||
        ctx->command == &commands[cmd_project_cmake])
      jh_result_boolean(ctx, "configurationRejected",
                        ctx->configuration_rejected);
    if (ctx->process_attempted)
      jh_result_process(ctx);
    if (jb_string_size(&error.code) != 0) {
      jh_result_string(ctx, "code", jh_string_span(&error.code));
      jh_result_string(ctx, "source", jh_string_span(&error.source));
      jh_result_string(ctx, "pointer", jh_string_span(&error.pointer));
      if (jb_string_size(&error.detail) != 0)
        jh_result_string(ctx, "detail", jh_string_span(&error.detail));
      if (jb_string_size(&error.argument) != 0)
        jh_result_string(ctx, "argument", jh_string_span(&error.argument));
      if (jb_string_size(&error.related) != 0) {
        jh_result_array(ctx, "related");
        jh_result_item(ctx, jh_string_span(&error.related));
        jh_result_array_end(ctx);
      }
    } else {
      if (jb_string_size(&ctx->location.source) != 0)
        jh_result_string(ctx, "source", jh_string_span(&ctx->location.source));
      if (ctx->args.present[opt_pointer])
        jh_result_text(ctx, "pointer", ctx->args.values[opt_pointer]);
    }
    if (ctx->location.located) {
      jh_result_number(ctx, "jsonError", ctx->location.error.code);
      jh_result_number(ctx, "offset", ctx->location.error.offset);
      jh_result_number(ctx, "line", ctx->location.line);
      jh_result_number(ctx, "column", ctx->location.column);
    } else if (error.line != 0) {
      jh_result_number(ctx, "line", error.line);
      jh_result_number(ctx, "column", error.column != 0 ? error.column : 1);
    }
    if (!jh_result_finish(ctx)) {
      fallback_json(true, ctx->failure.status);
      (void)fprintf(stderr, "jh: %s (%s)\n", failure_message(&ctx->failure),
                    hal_status_to_string(ctx->failure.status));
      exit_code = ctx->failure.exit_code;
    }
  }
  jh_failure_destroy(&error);
  return exit_code;
}

static int run(size_t argc, const char *const *argv, bool requested_json) {
  jh_cli_t ctx = {0};
  jh_failure_init(&ctx.failure);
  jh_json_location_init(&ctx.location);
  arguments_init(&ctx.args);
  ctx.json = requested_json;
  (void)jh_cli_ok(&ctx, jh_list_init(&ctx.strings));
  (void)jh_cli_ok(&ctx, jb_vector_init(&ctx.workspace, 1, jb_heap_allocator()));
  (void)jh_cli_ok(&ctx, jb_string_init(&ctx.result, jb_heap_allocator()));
  int result = ctx.failure.status == HAL_OK ? dispatch(&ctx, argc, argv) : 0;
  if (ctx.failure.status != HAL_OK)
    result = report_failure(&ctx);
  jb_string_destroy(&ctx.result);
  jb_vector_destroy(&ctx.workspace);
  jh_list_destroy(&ctx.strings);
  arguments_destroy(&ctx.args);
  jh_json_location_destroy(&ctx.location);
  jh_failure_destroy(&ctx.failure);
  return result;
}

/* Give each generator an independent parser, result and failure context. */
int jh_cli_run(size_t argc, const char *const *argv) {
  return run(argc, argv, false);
}

#ifdef _WIN32
int wmain(int argc, wchar_t **argv) {
  bool requested_json = false;
  for (int i = 1; i < argc; ++i)
    requested_json = requested_json || wcscmp(argv[i], L"--json") == 0;
  if (_setmode(_fileno(stdout), _O_BINARY) == -1)
    return 3;
  jb_vector_t texts = {0}, pointers = {0};
  hal_status_t status = jh_list_init(&texts);
  if (status == HAL_OK)
    status =
        jb_vector_init(&pointers, sizeof(const char *), jb_heap_allocator());
  const char *message = "allocation failed";
  int code = 4;
  for (int i = 0; i < argc && status == HAL_OK; ++i) {
    jb_string_t text = {0};
    status = jb_string_init(&text, jb_heap_allocator());
    const int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
                                           argv[i], -1, NULL, 0, NULL, NULL);
    if (length == 0) {
      status = HAL_EPROTO;
      message = "argument is not valid UTF-16";
      code = 2;
    }
    if (status == HAL_OK)
      status = jb_string_resize(&text, (size_t)length, '\0');
    if (status == HAL_OK &&
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, argv[i], -1,
                            jb_string_mutable_data(&text), length, NULL,
                            NULL) != length) {
      status = HAL_EPROTO;
      message = "cannot convert argument to UTF-8";
      code = 2;
    }
    if (status == HAL_OK)
      status = jb_string_resize(&text, (size_t)length - 1, '\0');
    if (status == HAL_OK)
      status = jb_vector_append(&texts, &text, 1);
    if (status != HAL_OK)
      jb_string_destroy(&text);
  }
  for (size_t i = 0; i < jb_vector_size(&texts) && status == HAL_OK; ++i) {
    const char *text = jb_string_data(jh_list_at(&texts, i));
    status = jb_vector_append(&pointers, &text, 1);
  }
  if (status == HAL_OK)
    code = run((size_t)argc, jb_vector_const_data(&pointers), requested_json);
  else {
    fallback_json(requested_json, status);
    (void)fprintf(stderr, "jh: %s (%s)\n", message,
                  hal_status_to_string(status));
  }
  jb_vector_destroy(&pointers);
  jh_list_destroy(&texts);
  return code;
}
#else
int main(int argc, char **argv) {
  bool requested_json = false;
  for (int i = 1; i < argc; ++i)
    requested_json = requested_json || strcmp(argv[i], "--json") == 0;
  (void)signal(SIGPIPE, SIG_IGN);
  return run((size_t)argc, (const char *const *)argv, requested_json);
}
#endif
