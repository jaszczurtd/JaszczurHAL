cmake_minimum_required(VERSION 3.22)
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/jh_build_dir_guard.cmake")
jh_require_managed_build_dir()
project(jh VERSION 0.1.0 LANGUAGES C CXX)
if(CMAKE_CROSSCOMPILING)
  message(FATAL_ERROR "jh requires a native host compiler; configure it separately from firmware")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/jh_sanitizers.cmake")
# The same jhbase as every HAL build: the pinned third_party/jhbase checkout,
# or the one JH_JHBASE_DIR names.
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/jh_jhbase.cmake")
jh_jhbase_dir(_jh_cli_jhbase)
jh_shared_tools_relative(_jh_shared_tools)
if(NOT EXISTS "${_jh_cli_jhbase}/include/jb/file.h")
  message(FATAL_ERROR "jhbase at ${_jh_cli_jhbase} has no host API (jb/file.h)")
endif()
set(JHBASE_HOST ON CACHE BOOL "Build host file operations" FORCE)
# The type catalogue checks units as printable NFC text through jb::unicode;
# jh_add_jhbase() selects the utf8proc checkout of the component registry.
set(JHBASE_UNICODE ON CACHE BOOL "Build Unicode normalization" FORCE)
jh_native_installer_enabled(_jh_native_default)
option(JH_WITH_INSTALLER "Build jh with the native component installer" "${_jh_native_default}")
if(JH_WITH_INSTALLER)
  include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/jh_install_dependencies.cmake")
  jh_jhbase_dir(_jh_installer_jhbase)
  jh_require_installer_sources("${_jh_installer_jhbase}")
  jh_dependency_root(_jh_installer_root)
  jh_installer_sources("${_jh_installer_jhbase}" "${_jh_installer_root}")
  set(JHBASE_ARCHIVE ON)
  set(JHBASE_DOWNLOAD ON)
  set(JHBASE_INSTALLER ON)
endif()
jh_add_jhbase()
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/jh_pcre2.cmake")
jh_add_pcre2()
get_target_property(_jh_regex_source pcre2-8-static SOURCE_DIR)
# The TLS peers and test certificates of the network fixtures.
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/jh_bearssl.cmake")
jh_bearssl_directory(_jh_tls_source)
jh_add_bearssl_source_library(jh_bearssl)
jh_verify_bearssl_for(jh_bearssl)
# Language levels and warnings of every jh target: C11 for its C sources, as
# jhbase builds them, and C++17 without RTTI for its C++ sources.
function(jh_tool_target target)
  set_target_properties(${target} PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /WX /utf-8 $<$<COMPILE_LANGUAGE:CXX>:/EHsc>
      $<$<COMPILE_LANGUAGE:CXX>:/GR->)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Werror -Wpedantic -Wconversion -Wshadow
      $<$<COMPILE_LANGUAGE:C>:-Wvla> $<$<COMPILE_LANGUAGE:C>:-Wstrict-prototypes>
      $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>)
  endif()
endfunction()
# The failure record of the C modules, repr() of Python strings, which every
# command quotes in its diagnostics, and SHA-256 digests in hex through the
# jhbase core (jb/sha256.h), which hal_sha256_* also calls. C11.
add_library(jh_core STATIC base/jh_failure.c base/jh_git_url.c
  json/jh_python_repr.c json/jh_json_digest.c)
target_include_directories(jh_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/base"
  "${CMAKE_CURRENT_SOURCE_DIR}/json")
target_link_libraries(jh_core PUBLIC jb::host PRIVATE jb::unicode)
jh_tool_target(jh_core)
# The schema validator and its caller-owned arenas. C11.
add_library(jh_schema STATIC json/jh_json_schema.c)
target_include_directories(jh_schema PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/json")
target_link_libraries(jh_schema PUBLIC jb::host PRIVATE jh_core pcre2-8-static jb::unicode)
jh_tool_target(jh_schema)
# JSON files, VS Code settings, schema documents, the validation failures of
# the registry readers and generated-artifact publishing. C11.
add_library(jh_files STATIC json/jh_json_file.c json/jh_json_check.c base/jh_process_support.c
  src/jh_generated_output.c)
target_include_directories(jh_files PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(jh_files PUBLIC jh_core jh_schema jb::host)
jh_tool_target(jh_files)
# The feature registry generator. C11.
add_library(jh_registry STATIC config/jh_feature_registry.c config/jh_board_outputs.c
  config/jh_feature_lint.c config/jh_board_registry.c config/jh_clock_registry.c
  config/jh_project_build.c config/jh_config_expression.c
  config/jh_project_config.c)
target_include_directories(jh_registry PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/config")
target_link_libraries(jh_registry PUBLIC jh_files PRIVATE pcre2-8-static jb::unicode)
jh_tool_target(jh_registry)
# The type catalogue and the device defaults generator. C11.
add_library(jh_host STATIC hardware/jh_type_catalogue.c hardware/jh_catalogue_nodes.c
  hardware/jh_catalogue_check.c hardware/jh_device_defaults.c
  hardware/jh_hardware.c hardware/jh_hardware_values.c hardware/jh_hardware_nodes.c
  hardware/jh_hardware_properties.c hardware/jh_hardware_wiring.c
  hardware/jh_hardware_transport.c hardware/jh_hardware_model.c
  hardware/jh_hardware_output.c hardware/jh_hardware_render.c
  hardware/jh_hardware_header.c hardware/jh_hardware_document.c
  hardware/jh_hardware_board.c hardware/jh_hardware_abi.c
  hardware/jh_hardware_program.c hardware/jh_hardware_finalize.c
  hardware/jh_effective_features.c hardware/jh_effective_project.c
  hardware/jh_usb_identifier.c)
target_include_directories(jh_host PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/hardware"
  "${CMAKE_CURRENT_SOURCE_DIR}/config")
# Keep resolved-document dependencies in step with the bootstrap's external
# inputs. File names are repository-relative, never build-machine paths.
include("${CMAKE_CURRENT_SOURCE_DIR}/../../scripts/jh_tool_inputs.cmake")
set(_jh_tool_inputs "static const char *const jh_tool_input_paths[] = {\n")
foreach(_jh_input IN LISTS JH_TOOL_INPUTS)
  string(APPEND _jh_tool_inputs "  \"${_jh_input}\",\n")
endforeach()
string(APPEND _jh_tool_inputs "};\n")
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/jh_tool_inputs.h" CONTENT "${_jh_tool_inputs}")
target_include_directories(jh_host PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(jh_host PUBLIC jh_registry jb::host jb::unicode PRIVATE pcre2-8-static)
jh_tool_target(jh_host)
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/jh_host_network.cmake")
jh_add_host_network_library(jh_network)
# The host side of a network fixture serves and probes a board over more
# sockets than the firmware defaults hold.
target_compile_definitions(jh_network PUBLIC
  HAL_TCP_SOCKET_MAX_INSTANCES=40u HAL_TCP_LISTENER_MAX_INSTANCES=16u)
# The BOOTSEL backend includes the host's POSIX/Windows file and volume APIs.
add_library(jh_bootsel_platform STATIC device/jh_bootsel_platform.c)
if(WIN32)
  target_sources(jh_bootsel_platform PRIVATE device/jh_bootsel_windows.c)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  target_sources(jh_bootsel_platform PRIVATE device/jh_bootsel_linux.c)
endif()
target_include_directories(jh_bootsel_platform PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/device")
target_link_libraries(jh_bootsel_platform PUBLIC jh_files)
jh_tool_target(jh_bootsel_platform)
add_library(jh_device STATIC device/jh_firmware_build.c device/jh_firmware_read.c
  device/jh_firmware_upload.c
  device/jh_build_metadata.c device/jh_ota_discovery.c device/jh_ota_client.c
  device/jh_ota_upload.c device/jh_bootsel.c device/jh_rp_artifacts.c
  device/jh_serial_ports.c device/jh_serial_identity.c
  device/jh_monitor_ownership.c device/jh_monitor.c)
target_include_directories(jh_device PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/device")
# The firmware tools and their test read integers through HAL's
# hal/core/jh_endian.h, an alias header of jb/endian.h. Only these targets see
# the HAL source root: its wrappers of system headers (unistd.h) must not
# reach the other tool sources.
set(_jh_hal_source_root "${CMAKE_CURRENT_SOURCE_DIR}/../../src")
list(TRANSFORM JH_OTA_HOST_SOURCES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/../../")
add_library(jh_ota_support STATIC ${JH_OTA_HOST_SOURCES})
target_include_directories(jh_ota_support PRIVATE "${_jh_hal_source_root}")
target_compile_definitions(jh_ota_support PUBLIC HAL_ENABLE_CRYPTO HAL_ENABLE_CRC)
target_link_libraries(jh_ota_support PRIVATE jh_network jb::base)
target_compile_features(jh_ota_support PRIVATE c_std_11 cxx_std_11)
# HAL's BearSSL record pump over a HAL TCP socket and its calendar.
list(TRANSFORM JH_TLS_HOST_SOURCES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/../../")
add_library(jh_tls_support STATIC ${JH_TLS_HOST_SOURCES})
target_include_directories(jh_tls_support PUBLIC "${_jh_hal_source_root}")
target_compile_definitions(jh_tls_support PUBLIC HAL_ENABLE_TLS)
target_link_libraries(jh_tls_support PUBLIC jh_network jh_bearssl jb::base)
target_compile_features(jh_tls_support PRIVATE c_std_11 cxx_std_17)
target_include_directories(jh_device PRIVATE "${_jh_hal_source_root}")
target_link_libraries(jh_device PUBLIC jh_files PRIVATE jh_host jh_network jh_ota_support jh_bootsel_platform)
if(WIN32)
  target_link_libraries(jh_device PRIVATE bcrypt)
endif()
jh_tool_target(jh_device)
# The host verifiers of the tests/hardware fixtures and their serial session
# (jh fixture verify). The session reads the host clock through hal_millis().
add_library(jh_verify STATIC verify/jh_verify.c verify/jh_verify_session.c
  verify/jh_verify_match.c verify/jh_verify_keyed.c verify/jh_verify_echo.c
  verify/jh_verify_freertos_smp.c verify/jh_verify_usb_cdc_echo.c
  verify/jh_verify_esp32s3_adc_scan.c verify/jh_verify_esp32s3_phase1.c
  verify/jh_verify_esp32s3_phase2.c verify/jh_verify_flash_transaction.c
  verify/jh_verify_gpio_irq_context.c verify/jh_verify_kv_power_loss.c
  verify/jh_verify_storage.c verify/jh_verify_stm32_fdcan_canhat.c
  verify/jh_verify_stm32_storage_scan.c verify/jh_verify_stm32_uart.c
  verify/jh_verify_usb_multicore.c verify/jh_verify_pair.c
  verify/jh_verify_lora_sx1262_pair.c verify/jh_verify_lora_sx1262_commands.c
  verify/jh_verify_bluetooth_gamepad.c verify/jh_verify_ota.c
  verify/jh_verify_ota_exchange.c verify/jh_verify_rp_ota.c
  verify/jh_verify_esp32s3_ota.c verify/jh_test_certificate.c
  verify/jh_net_peers.c verify/jh_net_probes.c
  verify/jh_verify_esp32s3_network.c verify/jh_ble_stream.c
  verify/jh_verify_bluetooth_stream.c
  verify/jh_verify_bluetooth_stream_commands.c)
# The Stream fixtures reach BlueZ over D-Bus. libdbus is optional: without its
# development files jh builds and the fixtures say what is missing.
option(JH_WITH_BLUEZ "Reach BlueZ with libdbus when its development files are there" ON)
set(JH_BLUEZ OFF)
if(JH_WITH_BLUEZ AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    pkg_check_modules(JH_DBUS QUIET IMPORTED_TARGET dbus-1)
    if(JH_DBUS_FOUND)
      set(JH_BLUEZ ON)
    endif()
  endif()
endif()
if(JH_BLUEZ)
  target_sources(jh_verify PRIVATE verify/jh_bluez.c)
  target_link_libraries(jh_verify PRIVATE PkgConfig::JH_DBUS)
else()
  target_sources(jh_verify PRIVATE verify/jh_bluez_none.c)
endif()
target_include_directories(jh_verify PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/verify")
target_include_directories(jh_verify PRIVATE "${_jh_hal_source_root}")
target_link_libraries(jh_verify PUBLIC jh_core jb::host
  PRIVATE jh_files jh_device jh_network jh_ota_support jh_tls_support pcre2-8-static)
jh_tool_target(jh_verify)
# The library builds of the targets with a linkable-library provider. C11.
add_library(jh_build STATIC build/jh_library_build.c build/jh_build_support.c)
if(JH_WITH_INSTALLER)
  target_compile_definitions(jh_build PUBLIC "JH_SHARED_TOOLS_DIRECTORY=\"${_jh_shared_tools}\"")
endif()
target_sources(jh_build PRIVATE build/jh_credentials.c)
target_include_directories(jh_build PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/build")
target_link_libraries(jh_build PUBLIC jh_registry)
jh_tool_target(jh_build)
# The ESP-IDF backend (jh esp, the esp-idf library builds) on the board,
# hardware and build metadata modules; PCRE2 matches the tools.json version
# probes. C11.
target_sources(jh_build PRIVATE build/jh_esp_build.c build/jh_esp_model.c
  build/jh_esp_artifacts.c build/jh_esp_flash.c build/jh_esp_support.c)
# The firmware build of a VS Code project (jh compile) on the same support
# layer. C11.
target_sources(jh_build PRIVATE build/jh_compile_model.c build/jh_compile_plan.c
  build/jh_compile_run.c build/jh_compile_memory.c)
target_link_libraries(jh_build PUBLIC jh_host jh_device PRIVATE pcre2-8-static)
if(WIN32)
  target_link_libraries(jh_build PRIVATE shell32)
endif()
# jb::host names Threads::Threads, so this directory has to know the target.
find_package(Threads REQUIRED)
add_executable(jh src/main.c src/jh_cli_result.c src/jh_cli_json.c
  src/jh_cli_repository.c src/jh_cli_release.c src/jh_cli_docs.c src/jh_cli_features.c src/jh_cli_boards.c
  src/jh_cli_generate.c src/jh_generate_vscode.c src/jh_cli_compiler_cache.c
  src/jh_cli_tidy.c src/jh_cli_ram.c
  src/jh_cli_config.c src/jh_cli_firmware.c src/jh_cli_firmware_write.c src/jh_cli_hardware.c
  src/jh_cli_library.c src/jh_cli_esp.c src/jh_cli_compile.c src/jh_cli_ota.c
  src/jh_cli_serial.c src/jh_cli_bootsel.c src/jh_cli_artifact.c src/jh_cli_examples.c
  src/jh_example_runner.c src/jh_cli_sbom.c src/jh_cli_cpd.c
  src/jh_cpd_report.c src/jh_cpd_gate.c src/jh_cli_gate.c src/jh_hook_text.c
  src/jh_cli_ide.c src/jh_cli_ide_create.c src/jh_ide_tasks.c src/jh_ide_view.c src/jh_ide_settings_edit.c
  src/jh_ide_state.c src/jh_cli_ide_select.c src/jh_cli_ide_upload.c
  src/jh_cli_ide_debug.c src/jh_cli_ide_hardware.c
  src/jh_cli_ide_library.c
  src/jh_host_tools.c src/jh_cli_extensions.c src/jh_cli_image.c
  src/jh_cli_firewall.c src/jh_firewall_linux.c src/jh_firewall_windows.c
  src/jh_cli_windows_inventory.c src/jh_cli_fixture.c src/jh_cli_fixture_ota.c
  src/jh_cli_fixture_network.c src/jh_cli_fixture_ble.c)
set_source_files_properties(src/jh_cli_image.c PROPERTIES
  COMPILE_DEFINITIONS HAL_ENABLE_CRYPTO
  INCLUDE_DIRECTORIES "${_jh_hal_source_root}")
target_link_libraries(jh PRIVATE jh_host jh_device jh_build jh_verify pcre2-8-static)
if(WIN32)
  target_link_libraries(jh PRIVATE advapi32 shell32)
endif()
target_sources(jh PRIVATE src/jh_cli_components.c src/jh_component_git.c src/jh_cli_esp_setup.c
  src/jh_component_manifest.c)
if(JH_WITH_INSTALLER)
  target_sources(jh PRIVATE src/jh_cli_windows_tools.c src/jh_component_archive.c)
  target_link_libraries(jh PRIVATE jb::tool_recipes jb::installer jb::archive)
  target_compile_definitions(jh PRIVATE JH_WITH_INSTALLER=1)
endif()
target_compile_features(jh PRIVATE c_std_11)
jh_tool_target(jh)
if(MSVC)
  target_sources(jh PRIVATE src/jh.manifest)
  # The same inputs give the same executable: the linker derives the PE and
  # debug directory timestamps from the content instead of the clock, so the
  # bootstrap's SHA-256 of a rebuilt tool stays comparable.
  target_link_options(jh PRIVATE /Brepro)
endif()
target_compile_definitions(jh PRIVATE JH_TOOL_VERSION="${PROJECT_VERSION}")
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/jh_memcheck.cmake")
include(CTest)
option(JH_TEST_VALGRIND "Run CLI subprocess suites under Valgrind" OFF)
if(JH_TEST_VALGRIND AND (NOT UNIX OR JH_ENABLE_SANITIZERS OR JH_ENABLE_THREAD_SANITIZER))
  message(FATAL_ERROR "JH_TEST_VALGRIND needs a native Unix build without sanitizers")
endif()
if(BUILD_TESTING)
  if(UNIX AND (JH_TEST_VALGRIND OR JH_ENABLE_SANITIZERS))
    add_executable(jh_cli_memory_launcher tests/cli_memory_launcher.c)
    target_link_libraries(jh_cli_memory_launcher PRIVATE jb::base)
    jh_tool_target(jh_cli_memory_launcher)
  endif()
  add_executable(jh_schema_test tests/test_schema.c tests/schema_callback.c)
  target_link_libraries(jh_schema_test PRIVATE jh_schema jh_core)
  jh_tool_target(jh_schema_test)
  add_test(NAME jh_schema COMMAND jh_schema_test)
  add_executable(jh_firmware_test tests/test_firmware.c)
  target_link_libraries(jh_firmware_test PRIVATE jh_device)
  jh_tool_target(jh_firmware_test)
  add_test(NAME jh_firmware COMMAND jh_firmware_test "${CMAKE_CURRENT_BINARY_DIR}"
    "$<TARGET_FILE:jh_firmware_test>" "$<TARGET_FILE:jh>")
  set_tests_properties(jh_firmware PROPERTIES LABELS memcheck TIMEOUT 60)
  add_executable(jh_ota_discovery_test tests/test_ota_discovery.c)
  target_link_libraries(jh_ota_discovery_test PRIVATE jh_device jh_network)
  jh_tool_target(jh_ota_discovery_test)
  add_test(NAME jh_ota_discovery COMMAND jh_ota_discovery_test
    "$<TARGET_FILE:jh>" "${CMAKE_CURRENT_SOURCE_DIR}/../.."
    "${CMAKE_CURRENT_BINARY_DIR}")
  set_tests_properties(jh_ota_discovery PROPERTIES LABELS memcheck TIMEOUT 20)
  add_executable(jh_ota_upload_test tests/test_ota_upload.c)
  target_link_libraries(jh_ota_upload_test PRIVATE jh_verify jh_device jh_network jh_ota_support)
  jh_tool_target(jh_ota_upload_test)
  add_test(NAME jh_ota_upload COMMAND jh_ota_upload_test "${CMAKE_CURRENT_BINARY_DIR}")
  set_tests_properties(jh_ota_upload PROPERTIES LABELS memcheck TIMEOUT 35)
  # Checks and the serial port fixture of the serial and monitor tests.
  add_library(jh_test_support STATIC tests/jh_test_support.c)
  target_include_directories(jh_test_support PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/tests")
  target_link_libraries(jh_test_support PUBLIC jb::host)
  jh_tool_target(jh_test_support)
  add_executable(jh_rp_artifacts_test tests/test_rp_artifacts.c)
  target_link_libraries(jh_rp_artifacts_test PRIVATE jh_files jh_test_support)
  jh_tool_target(jh_rp_artifacts_test)
  add_test(NAME jh_rp_artifacts COMMAND jh_rp_artifacts_test
    "${CMAKE_CURRENT_BINARY_DIR}" "$<TARGET_FILE:jh>")
  set_tests_properties(jh_rp_artifacts PROPERTIES LABELS "cli;memcheck" TIMEOUT 60)
  add_executable(jh_serial_test tests/test_serial.c)
  target_link_libraries(jh_serial_test PRIVATE jh_device jh_test_support)
  jh_tool_target(jh_serial_test)
  add_test(NAME jh_serial COMMAND jh_serial_test "${CMAKE_CURRENT_BINARY_DIR}")
  set_tests_properties(jh_serial PROPERTIES LABELS memcheck TIMEOUT 60)
  add_executable(jh_verify_test tests/test_verify.c)
  target_link_libraries(jh_verify_test PRIVATE jh_verify jh_device jh_test_support)
  jh_tool_target(jh_verify_test)
  add_test(NAME jh_verify COMMAND jh_verify_test)
  # The peripheral the Stream verifiers are tested against.
  add_library(jh_ble_device STATIC tests/ble_device.c)
  target_include_directories(jh_ble_device PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/tests"
    PRIVATE "${_jh_hal_source_root}")
  target_link_libraries(jh_ble_device PUBLIC jh_verify jh_bearssl jh_test_support)
  jh_tool_target(jh_ble_device)
  add_executable(jh_verify_ble_test tests/test_verify_ble.c)
  target_link_libraries(jh_verify_ble_test PRIVATE jh_ble_device)
  jh_tool_target(jh_verify_ble_test)
  add_test(NAME jh_verify_ble COMMAND jh_verify_ble_test)
  set_tests_properties(jh_verify jh_verify_ble PROPERTIES LABELS memcheck TIMEOUT 60)
  # The BlueZ link against a peer with the D-Bus interfaces of bluetoothd.
  if(JH_BLUEZ)
    add_executable(jh_bluez_test tests/test_bluez.c)
    target_link_libraries(jh_bluez_test PRIVATE jh_ble_device PkgConfig::JH_DBUS)
    target_link_options(jh_bluez_test PRIVATE
      "LINKER:--wrap=dbus_connection_send_with_reply_and_block")
    jh_tool_target(jh_bluez_test)
    add_test(NAME jh_bluez COMMAND jh_bluez_test)
    set_tests_properties(jh_bluez PROPERTIES LABELS memcheck TIMEOUT 60)
  endif()
  # The servers, certificates and probes of the network fixture over the
  # sockets of the host, with HAL's own TLS client, servers and net console.
  add_executable(jh_verify_network_test tests/test_verify_network.c
    "${_jh_hal_source_root}/hal/network/net_console/hal_net_console.cpp"
    "${_jh_hal_source_root}/hal/network/tls/hal_tls.cpp"
    "${_jh_hal_source_root}/hal/network/tls/BearSSL/jh_bearssl_provider.cpp"
    "${_jh_hal_source_root}/hal/impl/.mock/hal_secure_random.cpp")
  target_compile_definitions(jh_verify_network_test PRIVATE HAL_ENABLE_NET_CONSOLE)
  target_link_libraries(jh_verify_network_test PRIVATE jh_verify jh_network
    jh_tls_support jh_test_support)
  jh_tool_target(jh_verify_network_test)
  foreach(_part IN ITEMS peers services pass fail)
    add_test(NAME jh_verify_network_${_part} COMMAND jh_verify_network_test ${_part})
    set_tests_properties(jh_verify_network_${_part} PROPERTIES
      LABELS memcheck TIMEOUT 120)
  endforeach()
  foreach(_bootsel_test IN ITEMS bootsel bootsel_platform)
    add_executable(jh_${_bootsel_test}_test tests/test_${_bootsel_test}.c)
    target_link_libraries(jh_${_bootsel_test}_test PRIVATE jh_device jh_test_support)
    jh_tool_target(jh_${_bootsel_test}_test)
    add_test(NAME jh_${_bootsel_test} COMMAND jh_${_bootsel_test}_test "${CMAKE_CURRENT_BINARY_DIR}")
    set_tests_properties(jh_${_bootsel_test} PROPERTIES LABELS memcheck TIMEOUT 60)
  endforeach()
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(jh_bootsel_platform_test PRIVATE
      "LINKER:--wrap=stat" "LINKER:--wrap=__xstat" "LINKER:--wrap=statx"
      "LINKER:--wrap=fstat" "LINKER:--wrap=__fxstat" "LINKER:--wrap=fstatfs"
      "LINKER:--wrap=fsync")
  endif()
  target_include_directories(jh_bootsel_test PRIVATE "${_jh_hal_source_root}")
  # Its own copy of jh_monitor_ownership.c redirects the reads of markers,
  # requests and settings and the publication of a marker, to fail them.
  add_library(jh_monitor_test_objects OBJECT device/jh_monitor_ownership.c)
  target_link_libraries(jh_monitor_test_objects PRIVATE jh_device)
  target_compile_definitions(jh_monitor_test_objects PRIVATE
    jb_file_read=jh_test_file_read jh_json_loads_text=jh_test_json_loads_text
    jh_process_publish_new=jh_test_publish_new)
  jh_tool_target(jh_monitor_test_objects)
  add_executable(jh_monitor_test tests/test_monitor.c
    $<TARGET_OBJECTS:jh_monitor_test_objects>)
  target_link_libraries(jh_monitor_test PRIVATE jh_device jh_test_support)
  jh_tool_target(jh_monitor_test)
  add_test(NAME jh_monitor COMMAND jh_monitor_test "${CMAKE_CURRENT_BINARY_DIR}")
  set_tests_properties(jh_monitor PROPERTIES LABELS memcheck TIMEOUT 60)
  add_executable(jh_monitor_core_test tests/test_monitor_core.c)
  target_link_libraries(jh_monitor_core_test PRIVATE jh_device jh_test_support)
  jh_tool_target(jh_monitor_core_test)
  add_test(NAME jh_monitor_core COMMAND jh_monitor_core_test
    "${CMAKE_CURRENT_BINARY_DIR}" "$<TARGET_FILE:jh>"
    "${CMAKE_CURRENT_SOURCE_DIR}/../..")
  set_tests_properties(jh_monitor_core PROPERTIES LABELS memcheck TIMEOUT 60)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  add_test(NAME jh_schema_compat COMMAND "${CMAKE_COMMAND}"
      "-DJH=$<TARGET_FILE:jh>" "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}/../.."
      "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/schema compatibility"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/test_hardware_data.cmake")
  # The regressions of the device defaults generator run this tool; the
  # host build of tests/ has no jh, so they live here.
  add_test(NAME jh_device_defaults COMMAND "${CMAKE_COMMAND}" "-DJH=$<TARGET_FILE:jh>"
    "-DJH_HAL_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}/../.."
    "-DJH_WORK=${CMAKE_CURRENT_BINARY_DIR}/device defaults check"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_device_defaults.cmake")
  # VS Code files and manifests: jh_settings checks the reader itself,
  # jh_settings_compat checks real project files and JSONC edge cases.
  add_executable(jh_settings_test tests/test_settings.c)
  target_link_libraries(jh_settings_test PRIVATE jh_host)
  jh_tool_target(jh_settings_test)
  add_test(NAME jh_settings COMMAND jh_settings_test "${CMAKE_CURRENT_BINARY_DIR}")
  add_executable(jh_settings_probe tests/settings_probe.c)
  target_link_libraries(jh_settings_probe PRIVATE jh_host)
  jh_tool_target(jh_settings_probe)
  add_test(NAME jh_settings_compat COMMAND "${CMAKE_COMMAND}"
      "-DPROBE=$<TARGET_FILE:jh_settings_probe>" "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}/../.."
      "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/settings-compat"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_settings_compat.cmake")
  # The hal_project_config.h reader: jh_config checks it in-process;
  # jh_config_preprocessor also compares it with the preprocessor of a GCC or
  # Clang compiler on fixed headers and on every hal_project_config.h of this
  # checkout outside tests/hardware (MSVC has no -E -dM).
  add_executable(jh_config_test tests/test_project_config.c)
  target_link_libraries(jh_config_test PRIVATE jh_registry)
  jh_tool_target(jh_config_test)
  add_test(NAME jh_config COMMAND jh_config_test "${CMAKE_CURRENT_BINARY_DIR}")
  # The C modules' diagnostics, aliasing, paths, representations and diffs.
  add_executable(jh_c_layer_test tests/c_layer_consumer.c)
  target_link_libraries(jh_c_layer_test PRIVATE jh_host)
  jh_tool_target(jh_c_layer_test)
  add_test(NAME jh_c_layer COMMAND jh_c_layer_test "${CMAKE_CURRENT_BINARY_DIR}")
  add_executable(jh_hardware_test tests/test_hardware.c)
  target_link_libraries(jh_hardware_test PRIVATE jh_host)
  jh_tool_target(jh_hardware_test)
  add_test(NAME jh_hardware COMMAND jh_hardware_test "${CMAKE_CURRENT_SOURCE_DIR}/../.." "${CMAKE_CURRENT_BINARY_DIR}")
  set_tests_properties(jh_hardware PROPERTIES LABELS memcheck TIMEOUT 120)
  if(JH_ENABLE_SANITIZERS)
    # The complete large-tree cases took 113 s under ASan/UBSan.
    set_tests_properties(jh_hardware PROPERTIES TIMEOUT 300)
  endif()
  # The clock tree registry module on edited copies of the registry and on
  # the clock source cases of tests/fixtures/device_tree.
  get_filename_component(_jh_hal_root "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
  add_executable(jh_clocks_test tests/test_clocks.c)
  target_link_libraries(jh_clocks_test PRIVATE jh_registry)
  jh_tool_target(jh_clocks_test)
  add_test(NAME jh_clocks COMMAND jh_clocks_test "${_jh_hal_root}"
    "${CMAKE_CURRENT_BINARY_DIR}")
  # Exercise errors that real allocations, metadata reads and ESP-IDF builds
  # rarely produce. Only the test objects redirect calls; the production
  # libraries are shared. The firmware build steps call a test ESP-IDF backend,
  # so the artifact manifest checks run without an SDK.
  get_target_property(_jh_failure_sources jh SOURCES)
  # The failure harness uses the CLI without the optional archive installer.
  # Source checkouts, manifest checks and ESP setup are available in both builds.
  # Windows firewall calls are intercepted in the test translation unit.
  list(REMOVE_ITEM _jh_failure_sources src/main.c src/jh_cli_windows_tools.c src/jh_firewall_windows.c
    src/jh_component_archive.c)
  add_library(jh_failure_objects OBJECT ${_jh_failure_sources} json/jh_json_file.c
    build/jh_compile_run.c)
  target_link_libraries(jh_failure_objects PRIVATE jh_host jh_device jh_build jh_verify
    pcre2-8-static)
  target_compile_definitions(jh_failure_objects PRIVATE
    jb_fs_status=jh_test_fs_status jb_fs_mkdir=jh_test_fs_mkdir
    jb_thread_start=jh_test_thread_start
    jh_serial_check=jh_test_serial_check jh_serial_list=jh_test_serial_list
    jh_bootsel_scan=jh_test_bootsel_scan jh_bootsel_upload=jh_test_bootsel_upload
    jh_ota_discover=jh_test_ota_discover jh_ota_upload=jh_test_ota_upload
    jh_monitor_find_port=jh_test_find_port jh_monitor_port_exists=jh_test_port_exists
    jh_monitor_release_upload=jh_test_monitor_release_upload
    jh_process_scratch=jh_test_process_scratch
    jh_process_lock_directory_mode=jh_test_lock_directory_mode
    jh_project_config_read=jh_test_config_read jh_esp_run=jh_test_esp_run
    jh_verify_open=jh_test_verify_open)
  jh_tool_target(jh_failure_objects)
  add_executable(jh_cli_failures_test tests/test_cli_failures.c
    $<TARGET_OBJECTS:jh_failure_objects>)
  target_link_libraries(jh_cli_failures_test PRIVATE jh_host jh_device jh_build jh_verify
    pcre2-8-static)
  if(WIN32)
    target_link_libraries(jh_cli_failures_test PRIVATE advapi32 shell32)
  endif()
  target_compile_definitions(jh_cli_failures_test PRIVATE JH_TOOL_VERSION="${PROJECT_VERSION}")
  jh_tool_target(jh_cli_failures_test)
  add_test(NAME jh_cli_failures COMMAND jh_cli_failures_test "${_jh_hal_root}"
    "${CMAKE_CURRENT_BINARY_DIR}")
  set_tests_properties(jh_cli_failures PROPERTIES ENVIRONMENT "JH_TEST_OTA_SECRET=fixture-secret")
  # The library API around its child processes and the ESP-IDF library model
  # without a configured SDK. Its own copy of jh_credentials.c redirects the
  # file checks and the publication of Credentials configure.
  add_library(jh_credentials_test_objects OBJECT build/jh_credentials.c)
  target_link_libraries(jh_credentials_test_objects PRIVATE jh_build)
  target_compile_definitions(jh_credentials_test_objects PRIVATE
    jb_fs_status=jh_test_credentials_status
    jh_process_publish_new=jh_test_credentials_publish)
  jh_tool_target(jh_credentials_test_objects)
  add_executable(jh_library_test tests/test_library.c
    $<TARGET_OBJECTS:jh_credentials_test_objects>)
  target_link_libraries(jh_library_test PRIVATE jh_build)
  jh_tool_target(jh_library_test)
  add_test(NAME jh_library_api COMMAND jh_library_test "${CMAKE_CURRENT_BINARY_DIR}"
    "${CMAKE_COMMAND}" "${_jh_hal_root}")
  # The native test programs run under the memory ceiling of the host tests.
  include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/jh_test_memory_limit.cmake")
  jh_limit_test_memory(jh_schema_test jh_firmware_test jh_settings_test jh_settings_probe
    jh_config_test jh_c_layer_test jh_clocks_test jh_cli_failures_test jh_hardware_test
    jh_library_test jh_ota_discovery_test jh_ota_upload_test jh_rp_artifacts_test jh_serial_test
    jh_monitor_test jh_monitor_core_test jh_bootsel_test jh_bootsel_platform_test
    jh_verify_test jh_verify_network_test jh_verify_ble_test)
  if(JH_BLUEZ)
    jh_limit_test_memory(jh_bluez_test)
  endif()
  set_tests_properties(jh_schema jh_schema_compat jh_device_defaults jh_settings
    jh_settings_compat jh_config jh_c_layer jh_cli_failures jh_library_api PROPERTIES TIMEOUT 120)
  # jh_clocks under Valgrind in the gate took 117.7 s of the former 120 s.
  set_tests_properties(jh_clocks PROPERTIES TIMEOUT 300)
  if(JH_ENABLE_SANITIZERS)
    # Took about 90 s under ASan/UBSan on an idle machine and ran past 120 s
    # in the gate.
    set_tests_properties(jh_cli_failures PROPERTIES TIMEOUT 300)
  endif()
  if(JH_TEST_VALGRIND)
    # The in-process ESP-IDF manifest and Credentials configure cases took
    # jh_library_api past 120 s under Valgrind in CI; locally it took 63 s.
    # With the upload, cache and editor cases, jh_cli_failures took 494 s
    # locally and ran past 600 s in CI. Leave room for slower CI hosts.
    # The simulated gamepad and OTA runs of jh_verify took 125 s locally.
    # The keys and TLS connections of jh_verify_network_services took 109 s
    # in CI and those of jh_verify_network_peers 63 s; locally 29 s and 32 s.
    set_tests_properties(jh_library_api jh_verify jh_verify_network_peers
      jh_verify_network_services PROPERTIES TIMEOUT 600)
    set_tests_properties(jh_cli_failures PROPERTIES TIMEOUT 1500)
  endif()
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    add_test(NAME jh_config_preprocessor COMMAND jh_config_test
      "${CMAKE_CURRENT_BINARY_DIR}/preprocessor" "${CMAKE_C_COMPILER}"
      "${CMAKE_CURRENT_SOURCE_DIR}/../..")
    set_tests_properties(jh_config_preprocessor PROPERTIES TIMEOUT 300)
  endif()
  # The native test programs; the gate runs them under Valgrind (memcheck)
  # and the sanitizers (sanitizer-fuzz).
  set_tests_properties(jh_schema jh_settings jh_config jh_c_layer jh_clocks jh_cli_failures
    jh_library_api PROPERTIES LABELS memcheck)
  add_executable(jh_cpd_scanner_fixture tests/cpd_scanner_fixture.c)
  jh_tool_target(jh_cpd_scanner_fixture)
  add_executable(jh_example_compile_fixture tests/example_compile_fixture.c)
  target_link_libraries(jh_example_compile_fixture PRIVATE jh_build)
  jh_tool_target(jh_example_compile_fixture)
  if(UNIX)
    add_executable(jh_interrupt_fixture tests/interrupt_fixture.c)
    jh_tool_target(jh_interrupt_fixture)
    set(jh_interrupt_fixture "$<TARGET_FILE:jh_interrupt_fixture>")
  endif()
  add_test(NAME jh_cli COMMAND "${CMAKE_COMMAND}" "-DJH=$<TARGET_FILE:jh>"
    "-DJH_INTERRUPT=${jh_interrupt_fixture}"
    "-DJH_TEST_PMD=$<TARGET_FILE:jh_cpd_scanner_fixture>"
    "-DJH_TEST_COMPILE=$<TARGET_FILE:jh_example_compile_fixture>"
    "-DJH_BUILD=${CMAKE_CURRENT_BINARY_DIR}" "-DJH_CONFIG=$<CONFIG>"
    "-DJH_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX}"
    "-DJH_HAL_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}/../.."
    "-DJH_GENERATOR=${CMAKE_GENERATOR}" "-DJH_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
    "-DJH_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
    "-DJH_JHBASE=${_jh_cli_jhbase}" "-DJH_PCRE2=${_jh_regex_source}"
    "-DJH_BEARSSL=${_jh_tls_source}"
    "-DJH_WORK=${CMAKE_CURRENT_BINARY_DIR}/cli-check #% ż" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_cli.cmake")
  set_tests_properties(jh_cli PROPERTIES TIMEOUT 120)
  foreach(check IN ITEMS generate generate_hook generate_profiles tidy)
    add_test(NAME jh_${check} COMMAND "${CMAKE_COMMAND}"
      "-DJH=$<TARGET_FILE:jh>" "-DJH_HAL_SOURCE=${_jh_hal_root}"
      "-DJH_WORK=${CMAKE_CURRENT_BINARY_DIR}/${check} check ż"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_${check}.cmake")
    set_tests_properties(jh_${check} PROPERTIES LABELS cli TIMEOUT 300)
  endforeach()
  if(JH_WITH_INSTALLER)
    add_test(NAME jh_compiler_cache COMMAND "${CMAKE_COMMAND}"
      "-DJH=$<TARGET_FILE:jh>" "-DJH_HAL_SOURCE=${_jh_hal_root}"
      "-DJH_WORK=${CMAKE_CURRENT_BINARY_DIR}/compiler cache $ '"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_compiler_cache.cmake")
    set_tests_properties(jh_compiler_cache PROPERTIES LABELS cli TIMEOUT 120)
  endif()
  add_test(NAME test_release_metadata COMMAND "${CMAKE_COMMAND}"
    "-DJH=$<TARGET_FILE:jh>" "-DJH_HAL_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}/../.."
    "-DJH_WORK=${CMAKE_CURRENT_BINARY_DIR}/release-check ż"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_release_metadata.cmake")
  set_tests_properties(test_release_metadata PROPERTIES LABELS cli TIMEOUT 60)
  if(WIN32 AND JH_WITH_INSTALLER)
    add_executable(jh_windows_tool_fixture tests/windows_tool_fixture.c)
    jh_tool_target(jh_windows_tool_fixture)
    jh_limit_test_memory(jh_windows_tool_fixture)
    set(jh_windows_fixture "$<TARGET_FILE:jh_windows_tool_fixture>")
  endif()
  add_test(NAME jh_components COMMAND "${CMAKE_COMMAND}" "-DJH=$<TARGET_FILE:jh>"
    "-DJH_MODEL=$<TARGET_FILE:jh_library_test>" "-DJH_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX}"
    "-DJH_WORK=${CMAKE_CURRENT_BINARY_DIR}/components-check"
    "-DJH_WITH_INSTALLER=${JH_WITH_INSTALLER}" "-DJH_HAL_SOURCE=${_jh_hal_root}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_components.cmake")
  if(WIN32)
    # The recursive Git fixtures launch hundreds of native git processes.
    set_tests_properties(jh_components PROPERTIES TIMEOUT 600)
  else()
    set_tests_properties(jh_components PROPERTIES TIMEOUT 180)
  endif()
  if(JH_WITH_INSTALLER)
    find_program(JH_TEST_OPENSSL openssl HINTS "$ENV{ProgramFiles}/Git/usr/bin"
      "$ENV{ProgramFiles}/Git/mingw64/bin" REQUIRED)
    add_executable(jh_archive_fixture tests/test_component_manager.c
      "${_jh_cli_jhbase}/tests/https_fixture.c")
    target_include_directories(jh_archive_fixture PRIVATE "${_jh_cli_jhbase}/tests")
    target_link_libraries(jh_archive_fixture PRIVATE jb::host Threads::Threads)
    if(WIN32)
      target_link_libraries(jh_archive_fixture PRIVATE ws2_32)
    endif()
    jh_tool_target(jh_archive_fixture)
    jh_limit_test_memory(jh_archive_fixture)
    add_test(NAME test_component_manager COMMAND "${CMAKE_COMMAND}"
      "-DJH=$<TARGET_FILE:jh>" "-DJH_HAL_SOURCE=${_jh_hal_root}"
      "-DJH_WINDOWS_FIXTURE=${jh_windows_fixture}"
      "-DJH_FIXTURE=$<TARGET_FILE:jh_archive_fixture>" "-DOPENSSL=${JH_TEST_OPENSSL}"
      "-DJH_WORK=${CMAKE_CURRENT_BINARY_DIR}/archive check"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_component_manager.cmake")
    set_tests_properties(test_component_manager PROPERTIES TIMEOUT 180)
  endif()
  # The feature registry commands on edited copies of the HAL configuration.
  add_test(NAME jh_features COMMAND "${CMAKE_COMMAND}" "-DJH=$<TARGET_FILE:jh>"
    "-DJH_HAL_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}/../.."
    "-DJH_WORK=${CMAKE_CURRENT_BINARY_DIR}/features-check ż"
    "-DJH_CC=${CMAKE_C_COMPILER}" "-DJH_CC_ID=${CMAKE_C_COMPILER_ID}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_features.cmake")
  set_tests_properties(jh_features PROPERTIES TIMEOUT 300)
  # The board commands on edited copies of boards/, and the generated board
  # configurations with a compiler: GCC or Clang here, the recorded gnu-arm
  # toolchain on Windows.
  add_test(NAME jh_boards COMMAND "${CMAKE_COMMAND}" "-DJH=$<TARGET_FILE:jh>"
    "-DJH_HAL_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}/../.."
    "-DJH_WORK=${CMAKE_CURRENT_BINARY_DIR}/boards check"
    "-DJH_CC=${CMAKE_C_COMPILER}" "-DJH_CC_ID=${CMAKE_C_COMPILER_ID}" "-DJH_AR=${CMAKE_AR}"
    "-DJH_JHBASE=${_jh_cli_jhbase}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_boards.cmake")
  set_tests_properties(jh_boards PROPERTIES TIMEOUT 300)
  # The target facts and library commands: registry facts, build directory
  # keys and the errors of library build, install and inspect that need no
  # SDK. jh_library_test stands in for the component manager of the
  # Credentials builds.
  add_test(NAME jh_library COMMAND "${CMAKE_COMMAND}" "-DJH=$<TARGET_FILE:jh>"
    "-DJH_HAL_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}/../.."
    "-DJH_WORK=${CMAKE_CURRENT_BINARY_DIR}/library check ż"
    "-DJH_COMPONENT_STUB=$<TARGET_FILE:jh_library_test>"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_library.cmake")
  set_tests_properties(jh_library PROPERTIES TIMEOUT 120)
  add_test(NAME jh_ide_create_example COMMAND "${CMAKE_COMMAND}" "-DJH=$<TARGET_FILE:jh>"
    "-DJH_HAL_SOURCE=${_jh_hal_root}" "-DJH_WORK=${CMAKE_CURRENT_BINARY_DIR}/standalone check"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_create_example.cmake")
  set_tests_properties(jh_ide_create_example PROPERTIES TIMEOUT 120 LABELS cli)
  # The model and plan of a firmware build (jh compile --dry-run) on a
  # fixture project and the examples, then its configure and build with this
  # CMake on a source tree without languages, whose firmware target writes the
  # artifacts; no SDK and no compiler.
  # Reuse the same CMake fixture for repeated calls to the public C API.
  add_executable(jh_compile_copies_test tests/test_compile_copies.c)
  target_link_libraries(jh_compile_copies_test PRIVATE jh_build)
  jh_tool_target(jh_compile_copies_test)
  jh_limit_test_memory(jh_compile_copies_test)
  set(_jh_compile_lock "")
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(jh_compile_lock_test tests/check_compile_lock.c)
    jh_tool_target(jh_compile_lock_test)
    set(_jh_compile_lock "$<TARGET_FILE:jh_compile_lock_test>")
  endif()
  add_test(NAME jh_compile COMMAND "${CMAKE_COMMAND}" "-DJH=$<TARGET_FILE:jh>"
    "-DJH_COMPILE_COPIES=$<TARGET_FILE:jh_compile_copies_test>"
    "-DJH_COMPILE_LOCK=${_jh_compile_lock}"
    "-DJH_HAL_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}/../.."
    "-DJH_GENERATOR=${CMAKE_GENERATOR}"
    "-DJH_TEST_PYTHON=${Python3_EXECUTABLE}"
    "-DJH_WORK=${CMAKE_CURRENT_BINARY_DIR}/compile check Ł"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_compile.cmake")
  set_tests_properties(jh_compile PROPERTIES TIMEOUT 300)
  # Trigger edits at exact points of the real watcher and of configure-debug
  # without sleeping.
  add_library(jh_ide_watch_objects OBJECT src/jh_cli_ide_hardware.c src/jh_cli_ide_debug.c)
  target_link_libraries(jh_ide_watch_objects PRIVATE jh_build)
  target_compile_definitions(jh_ide_watch_objects PRIVATE
    jh_hardware_resolve=jh_test_resolve jh_monitor_pause=jh_test_pause
    jh_host_confirm=jh_test_confirm)
  jh_tool_target(jh_ide_watch_objects)
  add_executable(jh_ide_watch_test tests/test_ide_watch.c src/jh_cli_result.c
    src/jh_ide_state.c src/jh_host_tools.c $<TARGET_OBJECTS:jh_ide_watch_objects>)
  target_link_libraries(jh_ide_watch_test PRIVATE jh_build)
  jh_tool_target(jh_ide_watch_test)
  jh_limit_test_memory(jh_ide_watch_test)
  add_test(NAME jh_ide_tools COMMAND "${CMAKE_COMMAND}" "-DJH=$<TARGET_FILE:jh>"
    "-DJH_WATCH=$<TARGET_FILE:jh_ide_watch_test>"
    "-DJH_HAL_SOURCE=${_jh_hal_root}" "-DJH_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX}"
    "-DJH_WORK=${CMAKE_CURRENT_BINARY_DIR}/ide tools Ł"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_ide_tools.cmake")
  set_tests_properties(jh_ide_tools PROPERTIES TIMEOUT 300 LABELS cli)
  add_test(NAME jh_ide_workflow COMMAND "${CMAKE_COMMAND}" "-DJH=$<TARGET_FILE:jh>"
    "-DJH_HAL_SOURCE=${_jh_hal_root}" "-DJH_WORK=${CMAKE_CURRENT_BINARY_DIR}/ide workflow Ł"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_ide_workflow.cmake")
  set_tests_properties(jh_ide_workflow PROPERTIES TIMEOUT 600 LABELS cli)
  add_test(NAME jh_esp_contract COMMAND "${CMAKE_COMMAND}" "-DJH=$<TARGET_FILE:jh>"
    "-DJH_MODEL=$<TARGET_FILE:jh_library_test>"
    "-DJH_HAL_SOURCE=${_jh_hal_root}"
    "-DJH_WORK=${CMAKE_CURRENT_BINARY_DIR}/esp contract"
    "-DJH_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_esp_contract.cmake")
  set_tests_properties(jh_esp_contract PROPERTIES TIMEOUT 300)
  # The launcher bootstrap: builds this tool from an exported tree with the
  # checkouts of this checkout, so it runs for several minutes.
  add_test(NAME jh_bootstrap COMMAND "${CMAKE_COMMAND}"
    "-DJH_HAL_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}/../.."
    "-DJH_WORK=${CMAKE_CURRENT_BINARY_DIR}/bootstrap-check"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_bootstrap.cmake")
  set_tests_properties(jh_bootstrap PROPERTIES TIMEOUT 1800)
  set_tests_properties(jh_cli jh_features jh_boards jh_library jh_compile jh_esp_contract jh_schema_compat
    jh_device_defaults PROPERTIES LABELS cli)
  # Preserve the old host test selectors as CTest labels. A transport test
  # shared by several launchers runs only once when selecting all labels.
  set_property(TEST jh_ide_workflow jh_ide_tools jh_cli jh_compile
    APPEND PROPERTY LABELS test_vscode_native_workflow)
  set_property(TEST jh_ide_workflow jh_ide_tools jh_cli_failures jh_compile jh_esp_contract
    APPEND PROPERTY LABELS test_vscode_build_environment)
  set_property(TEST jh_cli_failures jh_compile jh_ota_discovery jh_ota_upload
    jh_monitor_core APPEND PROPERTY LABELS test_vscode_native_upload)
  set_property(TEST jh_serial jh_monitor jh_monitor_core jh_cli_failures
    APPEND PROPERTY LABELS test_vscode_windows_serial)
  set_property(TEST jh_serial jh_monitor jh_monitor_core
    APPEND PROPERTY LABELS test_vscode_serial_persistent)
  set_property(TEST jh_rp_artifacts APPEND PROPERTY LABELS test_rp_ota_artifacts)
  if(WIN32)
    set_property(TEST jh_cli_failures APPEND PROPERTY LABELS test_ota_firewall_config)
  elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set_property(TEST jh_cli APPEND PROPERTY LABELS test_ota_firewall_config)
  endif()
  set_property(TEST jh_bootsel jh_bootsel_platform jh_cli_failures
    APPEND PROPERTY LABELS test_vscode_windows_bootsel)
  set_property(TEST jh_ide_tools jh_cli_failures jh_monitor_core
    APPEND PROPERTY LABELS test_vscode_platform_adapter)
  set_property(TEST jh_ide_tools jh_cli jh_generate jh_ide_create_example
    APPEND PROPERTY LABELS test_vscode_windows_tooling)
  if(JH_WITH_INSTALLER)
    set_property(TEST jh_compiler_cache APPEND PROPERTY LABELS test_vscode_windows_tooling)
  endif()
  if(TARGET jh_cli_memory_launcher)
    jh_limit_test_memory(jh_cli_memory_launcher)
    set(_jh_valgrind "")
    if(JH_TEST_VALGRIND)
      find_program(_jh_valgrind_program NAMES valgrind REQUIRED)
      set(_jh_valgrind "${_jh_valgrind_program}")
      # Valgrind repeats startup for each CLI invocation. The feature suite
      # took 1167 s locally; leave room for slower CI hosts. The editor
      # workflow ran past its native limit of 600 s.
      set_tests_properties(jh_cli jh_features jh_boards jh_library jh_compile jh_esp_contract jh_schema_compat
        jh_device_defaults jh_ide_workflow jh_ide_tools jh_ide_create_example PROPERTIES TIMEOUT 3600)
      # The complete hardware suite, including a 2048-node tree, took 1109 s
      # under Debug Memcheck. Leave room for slower CI hosts.
      set_tests_properties(jh_hardware PROPERTIES TIMEOUT 2400)
    else()
      # The sanitizers instrument each of the about 240 CLI invocations: the
      # CLI suite took 92 s locally, four suites at a time, and ran past its
      # native limit of 120 s in CI. Natively it takes 20 to 35 s.
      set_tests_properties(jh_cli PROPERTIES TIMEOUT 300)
    endif()
    add_test(NAME jh_cli_memory COMMAND "${CMAKE_COMMAND}"
      "-DJH_BUILD=${CMAKE_CURRENT_BINARY_DIR}" "-DJH_CONFIG=$<CONFIG>"
      "-DJH_WRAPPER=$<TARGET_FILE:jh_cli_memory_launcher>"
      "-DJH_CTEST=${CMAKE_CTEST_COMMAND}" "-DJH_VALGRIND=${_jh_valgrind}"
      "-DJH_REPORTS=${CMAKE_CURRENT_BINARY_DIR}/cli-memory-reports"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_cli_memory.cmake")
    set_tests_properties(jh_cli_memory PROPERTIES LABELS cli-memory TIMEOUT 7500 RUN_SERIAL TRUE)
  endif()
endif()
install(TARGETS jh RUNTIME DESTINATION bin COMPONENT jh)
install(FILES "${_jh_regex_source}/LICENCE.md"
  DESTINATION share/jh/licenses/pcre2 COMPONENT jh)
install(FILES "${_jh_tls_source}/LICENSE.txt"
  DESTINATION share/jh/licenses/BearSSL COMPONENT jh)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/../../LICENSE"
  DESTINATION share/jh/licenses/JaszczurHAL COMPONENT jh)
install(FILES "${_jh_cli_jhbase}/LICENSE"
  DESTINATION share/jh/licenses/jhbase COMPONENT jh)
install(FILES "${_jh_cli_jhbase}/third_party/ryu/LICENSE-Apache2"
  "${_jh_cli_jhbase}/third_party/ryu/LICENSE-Boost"
  DESTINATION share/jh/licenses/ryu COMPONENT jh)
install(FILES "${JHBASE_UTF8PROC_DIR}/LICENSE.md"
  DESTINATION share/jh/licenses/utf8proc COMPONENT jh)
