cmake_minimum_required(VERSION 3.22)
if(NOT EXISTS "${JH}")
  message(FATAL_ERROR "Build jh before running its CLI checks")
endif()
file(REMOVE_RECURSE "${JH_WORK}")
file(MAKE_DIRECTORY "${JH_WORK}/cwd")
set(input "${JH_WORK}/dane ż.json")
set(output "${JH_WORK}/generated/result.json")
file(WRITE "${input}" "{\"a/b\":[18446744073709551615,\"ż\"],\"~1\":true}\n")

include("${CMAKE_CURRENT_LIST_DIR}/cli_helpers.cmake")

invoke(0 --help)
if(NOT stdout MATCHES "json inspect" OR NOT stderr STREQUAL "")
  message(FATAL_ERROR "Help is missing or writes to stderr")
endif()
contains("${stdout}" "jh release check --root <path> [--tag <name> --release-ref <ref>]"
  "release check syntax in global help")
invoke(0 json inspect --help --json)
status(HAL_OK)
invoke(0 --version --json)
status(HAL_OK)
set(image "${JH_WORK}/image ż.bin")
file(WRITE "${image}" "M")
invoke(0 artifact image-base64 --file "${image}" --name image_fixture --line-width 3)
if(NOT stdout STREQUAL "static const char image_fixture[] =\n    \"TQ=\"\n    \"=\";\n")
  message(FATAL_ERROR "Base64 declaration lost padding across the line boundary: ${stdout}")
endif()
invoke(0 artifact image-base64 "--file=${image}" --json)
status(HAL_OK)
string(JSON declaration GET "${stdout}" declaration)
contains("${declaration}" "TQ==" "base64 JSON declaration")
file(WRITE "${image}" "")
invoke(0 artifact image-base64 --file "${image}")
if(NOT stdout STREQUAL "static const char image[] =\n    \"\";\n")
  message(FATAL_ERROR "An empty image must still emit a C string: ${stdout}")
endif()
invoke(2 ota firewall --yes --interface eth0 --json)
status(HAL_EINVAL)
set(ota_file "${JH_WORK}/missing.bin")
set(ota_upload ota upload --file "${ota_file}" --target esp32s3 --host 127.0.0.1)
invoke(2 ${ota_upload} --json)
status(HAL_ECONFIG)
unset(ENV{JH_TEST_OTA_PASSWORD})
invoke(2 ${ota_upload} --password-env JH_TEST_OTA_PASSWORD --allow-empty-password --json)
status(HAL_ECONFIG)
invoke(4 ${ota_upload} --allow-empty-password --json)
status(HAL_ENOENT)
set(ENV{JH_TEST_OTA_PASSWORD} "fixture-password")
invoke(4 ${ota_upload} --password-env JH_TEST_OTA_PASSWORD --json)
status(HAL_ENOENT)
unset(ENV{JH_TEST_OTA_PASSWORD})
# An invalid number keeps its own diagnostic instead of the positivity rule.
foreach(ota_command "ota;discover" "${ota_upload}")
  invoke(2 ${ota_command} --port abc --json)
  status(HAL_EINVAL)
  string(JSON ota_message GET "${stdout}" message)
  if(NOT ota_message MATCHES "^--port requires an integer")
    message(FATAL_ERROR "jh ${ota_command} hid the --port diagnostic: ${stdout}")
  endif()
endforeach()
# fixture verify checks its fixture and options before it opens the port.
invoke(2 fixture verify --json)
status(HAL_EINVAL)
contains("${stdout}" "fixtures: esp32s3_adc_scan, esp32s3_phase1, esp32s3_phase2, rp_flash_transaction, rp_freertos_smp, rp_gpio_irq_context, rp_kv_power_loss, rp_storage, rp_usb_cdc_echo, rp_usb_multicore, stm32_fdcan_canhat, stm32_storage_scan, stm32_uart, lora_sx1262_pair, lora_sx1262_commands, bluetooth_gamepad, bluetooth_stream, bluetooth_stream_commands, rp_ota, esp32s3_ota, esp32s3_network"
  "fixture list of a missing name")
invoke(2 fixture verify rp_kv_power_loss --port "${JH_WORK}/no port" --json)
status(HAL_EINVAL)
contains("${stdout}" "requires --target" "required fixture option")
invoke(2 fixture verify rp_kv_power_loss --port "${JH_WORK}/no port" --target esp32s3)
contains("${stderr}" "must be one of: rp2040, rp2350-arm" "fixture target choices")
invoke(2 fixture verify rp_flash_transaction --port "${JH_WORK}/no port" --target rp2040)
contains("${stderr}" "--target does not apply to fixture rp_flash_transaction"
  "option of another fixture")
set(usb_fixture fixture verify rp_usb_multicore --port "${JH_WORK}/no port"
  --target rp2040)
invoke(2 ${usb_fixture} --board pico --runtime zephyr)
contains("${stderr}" "--runtime of fixture rp_usb_multicore must be one of: baremetal, freertos"
  "fixture runtime choices")
invoke(2 ${usb_fixture} --board pico2 --runtime baremetal)
contains("${stderr}" "rp2040 requires --board pico" "board of the fixture target")
invoke(2 ${usb_fixture} --board pico --runtime baremetal --records 1000001)
contains("${stderr}" "--records of fixture rp_usb_multicore must be at most 1000000"
  "record count of the fixture")
invoke(2 ${usb_fixture} --board pico --runtime baremetal --records 0)
contains("${stderr}" "--records requires a positive integer" "zero records")
invoke(2 fixture verify rp_kv_power_loss --port= --target rp2040)
contains("${stderr}" "--port needs a value" "empty fixture port")
invoke(2 fixture verify rp_gpio_irq_context --port "${JH_WORK}/no port" --root=
  --assembly pico)
contains("${stderr}" "--root needs a value" "empty fixture checkout")
# Elapsed time is a 32-bit clock difference, valid up to half its range.
invoke(2 fixture verify rp_kv_power_loss --port "${JH_WORK}/no port" --target rp2040
  --timeout-ms 2147483648)
contains("${stderr}" "--timeout-ms requires a positive integer of at most 2147483647"
  "fixture timeout past half the clock range")
invoke(3 fixture verify rp_kv_power_loss --port "${JH_WORK}/no port" --target rp2040 --json)
contains("${stdout}" "cannot open serial port" "unopenable fixture port")
# The echo payload is held in memory; a zero DTR window skips that check.
invoke(2 fixture verify rp_usb_cdc_echo --port "${JH_WORK}/no port" --size 268435457)
contains("${stderr}" "--size requires a positive integer of at most 268435456"
  "echo payload past its limit")
invoke(3 fixture verify rp_usb_cdc_echo --port "${JH_WORK}/no port" --dtr-stuck-ms 0
  --pause-ms 0 --identity --json)
contains("${stdout}" "cannot open serial port" "zero DTR window and pause")
invoke(2 fixture verify rp_freertos_smp --port "${JH_WORK}/no port" --identity)
contains("${stderr}" "--identity does not apply to fixture rp_freertos_smp"
  "identity check of another fixture")
# The Stream fixtures take no port: the host reaches them through BlueZ. Their
# options are checked before the bus is opened.
set(ble_fixture fixture verify bluetooth_stream --root "${JH_WORK}" --assembly picow
  --runtime baremetal)
invoke(2 fixture verify bluetooth_stream --assembly picow --runtime baremetal)
contains("${stderr}" "fixture bluetooth_stream requires --root" "checkout of a Stream fixture")
invoke(2 ${ble_fixture} --port "${JH_WORK}/no port")
contains("${stderr}" "--port does not apply to fixture bluetooth_stream" "port of a Stream fixture")
invoke(2 ${ble_fixture} --address 2C:CF:67:BB:3E)
contains("${stderr}" "--address requires six bytes as AA:BB:CC:DD:EE:FF" "short BLE address")
invoke(2 ${ble_fixture} --reconnects 49)
contains("${stderr}" "--reconnects must be at least 50" "too few reconnects")
invoke(2 ${ble_fixture} --stream-rate 101)
contains("${stderr}" "--stream-rate must be between 10 and 100" "stream rate past its limit")
# The rate and the time of the stream are decimal numbers.
invoke(2 ${ble_fixture} --stream-rate 100.001)
contains("${stderr}" "--stream-rate must be between 10 and 100" "stream rate a thousandth past its limit")
invoke(2 ${ble_fixture} --stream-rate 12.5 --stream-seconds 299.999)
contains("${stderr}" "--stream-seconds must be at least 300" "stream a millisecond too short")
foreach(rate IN ITEMS 12. .5 12.5001 12,5 1e1)
  invoke(2 ${ble_fixture} --stream-rate ${rate})
  contains("${stderr}" "--stream-rate requires a number with at most three decimal places"
    "stream rate ${rate}")
endforeach()
invoke(2 ${ble_fixture} --stream-seconds 2147483.648)
contains("${stderr}" "--stream-seconds requires a number of at most 2147483.647" "stream time past its limit")
invoke(2 ${ble_fixture} --timeout-ms 999)
contains("${stderr}" "--timeout-ms must be at least 1000" "timeout below a second")
invoke(2 fixture verify bluetooth_stream_commands --root "${JH_WORK}" --assembly picow
  --runtime baremetal --burst 3)
contains("${stderr}" "--burst does not apply to fixture bluetooth_stream_commands"
  "load option of the command router")
invoke(3 fixture verify stm32_uart --port "${JH_WORK}/no port" --serial 0011 --skip-reset)
contains("${stderr}" "cannot open serial port" "serial number and reset options")
# rp_gpio_irq_context reads the pins of --assembly from the fixture's
# device_tree.json below --root before it opens the port: a checkout of the
# HAL registries with a device tree of its own.
set(gpio_fixture fixture verify rp_gpio_irq_context --port "${JH_WORK}/no port")
invoke(2 ${gpio_fixture})
contains("${stderr}" "fixture rp_gpio_irq_context requires --root" "fixture checkout")
invoke(2 fixture verify rp_storage --port "${JH_WORK}/no port" --assembly pico)
contains("${stderr}" "--assembly does not apply to fixture rp_storage"
  "assembly of a fixture without pins")
set(gpio_root "${JH_WORK}/gpio root")
file(COPY "${JH_HAL_SOURCE}/config" "${JH_HAL_SOURCE}/boards"
  DESTINATION "${gpio_root}")
set(gpio_assembly [=[
      "target": "rp2040", "board": "pico", "clock": {"tree": "default"},
      "statusLed": {"node": "board.statusLed"}, "buses": {},
      "nodes": {"ctxA": {"present": true, "pins": {"in": 6}},
                "ctxB": ]=])
file(WRITE "${gpio_root}/tests/hardware/rp_gpio_irq_context/device_tree.json"
  "{\"schemaVersion\": 1, \"nodes\": {
    \"ctxA\": {\"compatible\": \"jaszczurhal,gpio-input\"},
    \"ctxB\": {\"compatible\": \"jaszczurhal,gpio-input\"}},
  \"assemblies\": {
    \"bare\": {${gpio_assembly}{\"present\": false}}},
    \"pico\": {${gpio_assembly}{\"present\": true, \"pins\": {\"in\": 7}}}}}}\n")
invoke(2 ${gpio_fixture} --root "${gpio_root}")
contains("${stderr}" "fixture rp_gpio_irq_context requires --assembly"
  "assembly of the fixture firmware")
invoke(2 ${gpio_fixture} --root "${gpio_root}" --assembly nope)
contains("${stderr}" "unknown assembly 'nope'; known: ['bare', 'pico']"
  "assembly of the fixture device tree")
invoke(2 ${gpio_fixture} --root "${gpio_root}" --assembly bare)
contains("${stderr}" "ctxB.in has no SoC pin in bare" "fixture pin without a SoC pin")
invoke(3 ${gpio_fixture} --root "${gpio_root}" --assembly pico --json)
contains("${stdout}" "cannot open serial port" "fixture pins read before the port")
invoke(2 fixture verify rp_storage --port "${JH_WORK}/no port" --require-bus)
contains("${stderr}" "--require-bus does not apply to fixture rp_storage"
  "shared bus of another fixture")
invoke(2 fixture verify rp_storage --port "${JH_WORK}/no port"
  --report "${JH_WORK}/capture.txt")
contains("${stderr}" "--report does not apply to fixture rp_storage"
  "capture of a fixture that only runs live")
# An ESP32-S3 port may be away after an upload: the fixture waits for it.
invoke(3 fixture verify esp32s3_adc_scan --port "${JH_WORK}/no port" --timeout-ms 200
  --json)
contains("${stdout}" "cannot open serial port" "ESP32-S3 port that does not appear")
# esp32s3_phase1 checks a captured report against the target cores and the
# board flash and PSRAM of --assembly.
file(WRITE "${gpio_root}/tests/hardware/esp32s3_phase1/device_tree.json"
  "{\"schemaVersion\": 1, \"nodes\": {}, \"assemblies\": {\"esp32s3-zero\": {
    \"target\": \"esp32s3\", \"board\": \"waveshare-esp32-s3-zero\",
    \"clock\": {\"tree\": \"default\"}, \"statusLed\": {\"node\": \"board.statusLed\"},
    \"buses\": {}, \"nodes\": {}}}}\n")
set(phase1_fixture fixture verify esp32s3_phase1 --root "${gpio_root}"
  --assembly esp32s3-zero)
invoke(2 ${phase1_fixture})
contains("${stderr}" "fixture esp32s3_phase1 requires --port or --report"
  "source of a fixture with captures")
invoke(2 ${phase1_fixture} --port "${JH_WORK}/no port" --report "${JH_WORK}/capture.txt")
contains("${stderr}" "fixture esp32s3_phase1 takes --port or --report, not both"
  "port and capture together")
invoke(3 ${phase1_fixture} --report "${JH_WORK}/capture.txt")
contains("${stderr}" "cannot read report" "missing capture")
set(phase1_report "JH_ESP32_PHASE1 phase=task0 sequence=7 target=esp32s3 board=waveshare-esp32-s3-zero model_match=1 cores=2 expected_cores=2 flash=4194304 expected_flash=4194304 psram_initialized=1")
file(WRITE "${JH_WORK}/capture.txt"
  "I (100) boot\r\nI (123) stdout: ${phase1_report} psram=2097152 expected_psram=2097152 status=PASS\r\n")
invoke(0 ${phase1_fixture} --report "${JH_WORK}/capture.txt" --json)
status(HAL_OK)
string(JSON phase1_result GET "${stdout}" result)
if(NOT phase1_result STREQUAL "pass")
  message(FATAL_ERROR "phase1 capture: ${stdout}")
endif()
json_equals("${stdout}" [=[{"target": "esp32s3", "board": "waveshare-esp32-s3-zero",
  "cores": 2, "flash": 4194304, "psram": 2097152}]=] "phase1 descriptor values"
  values expected)
json_equals("${stdout}" "7" "phase1 capture sequence" values report sequence)
string(JSON phase1_source GET "${stdout}" report)
contains("${phase1_source}" "capture.txt" "phase1 capture path")
invoke(0 ${phase1_fixture} --report "${JH_WORK}/capture.txt")
contains("${stdout}" "esp32s3_phase1: pass\n  heartbeat: 1\n  expected:\n    target: esp32s3\n"
  "phase1 capture text")
file(WRITE "${JH_WORK}/capture.txt"
  "${phase1_report} psram=1048576 expected_psram=2097152 status=FAIL\n")
invoke(1 ${phase1_fixture} --report "${JH_WORK}/capture.txt" --json)
status(HAL_OK)
string(JSON phase1_message GET "${stdout}" message)
if(NOT phase1_message MATCHES "^hardware contract mismatch: expected=")
  message(FATAL_ERROR "phase1 mismatch: ${stdout}")
endif()
file(WRITE "${JH_WORK}/capture.txt" "I (123) firmware started\r\n")
invoke(3 ${phase1_fixture} --report "${JH_WORK}/capture.txt")
contains("${stderr}" "esp32s3_phase1: no report in" "capture without a report")
# bluetooth_gamepad reads the descriptor of the pad from its capture below
# --root and refuses an --output it cannot write, both before the port opens.
set(pad_capture "${gpio_root}/tests/fixtures/bluetooth_gamepad/zero2_android_dinput.json")
set(pad_fixture fixture verify bluetooth_gamepad --port "${JH_WORK}/no port")
invoke(2 ${pad_fixture})
contains("${stderr}" "fixture bluetooth_gamepad requires --root" "capture of the gamepad")
invoke(2 fixture verify rp_storage --port "${JH_WORK}/no port" --output "${JH_WORK}/x.json")
contains("${stderr}" "--output does not apply to fixture rp_storage"
  "saved report of another fixture")
invoke(2 fixture verify rp_storage --port "${JH_WORK}/no port" --resume-stability)
contains("${stderr}" "--resume-stability does not apply to fixture rp_storage"
  "stability interval of another fixture")
list(APPEND pad_fixture --root "${gpio_root}")
invoke(3 ${pad_fixture} --json)
status(HAL_ENOENT)
file(WRITE "${pad_capture}" "{\"reportDescriptor\": {\"btstackExtraction\": {
  \"length\": 136, \"fnv1a32\": \"e51f7bbe\"}}}\n")
invoke(2 ${pad_fixture})
contains("${stderr}" "has no integer reportDescriptor.btstackExtraction.fnv1a32"
  "capture without a descriptor hash")
file(COPY "${JH_HAL_SOURCE}/tests/fixtures/bluetooth_gamepad/zero2_android_dinput.json"
  DESTINATION "${gpio_root}/tests/fixtures/bluetooth_gamepad")
foreach(output IN ITEMS "${JH_WORK}" "${JH_WORK}/missing/pad.json" "${pad_capture}/pad.json")
  invoke(3 ${pad_fixture} --output "${output}")
  cmake_path(NATIVE_PATH output native)
  contains("${stderr}" "cannot write ${native}" "gamepad report at ${output}")
endforeach()
file(WRITE "${JH_WORK}/pad.json" "earlier report\n")
invoke(3 ${pad_fixture} --output "${JH_WORK}/pad.json" --resume-stability --json)
contains("${stdout}" "cannot open serial port" "gamepad options read before the port")
file(READ "${JH_WORK}/pad.json" pad_report)
file(GLOB pad_files RELATIVE "${JH_WORK}" "${JH_WORK}/pad.json*")
if(NOT pad_report STREQUAL "earlier report\n" OR NOT pad_files STREQUAL "pad.json"
   OR EXISTS "${JH_WORK}/missing")
  message(FATAL_ERROR "a gamepad run that did not start changed files: ${pad_files}")
endif()
if(UNIX)
  # Root writes there all the same.
  execute_process(COMMAND id -u OUTPUT_VARIABLE pad_uid OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(NOT pad_uid STREQUAL "0")
    set(pad_locked "${JH_WORK}/locked")
    file(WRITE "${pad_locked}/old.json" "earlier report\n")
    file(CHMOD "${pad_locked}" PERMISSIONS OWNER_READ OWNER_EXECUTE)
    foreach(output IN ITEMS new old)
      invoke_unchecked(${pad_fixture} --output "${pad_locked}/${output}.json")
      set(pad_${output} "${code} ${stderr}")
    endforeach()
    file(CHMOD "${pad_locked}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
    foreach(output IN ITEMS new old)
      contains("${pad_${output}}" "3 jh: cannot write ${pad_locked}/${output}.json (HAL_EPERM)"
        "${output} gamepad report in a read-only directory")
    endforeach()
    file(REMOVE_RECURSE "${pad_locked}")
  endif()
endif()
# rp_ota reads the password and the build of --assembly and --runtime before
# the port opens; --status-only needs neither. No message shows a password.
unset(ENV{JH_OTA_TEST_PASSWORD})
set(ota_directory "${gpio_root}/tests/hardware/rp_ota")
file(WRITE "${ota_directory}/device_tree.json"
  "{\"schemaVersion\": 1, \"nodes\": {}, \"assemblies\": {\"picow\": {
    \"target\": \"rp2040\", \"board\": \"picow\", \"clock\": {\"tree\": \"default\"},
    \"statusLed\": {\"node\": \"board.statusLed\"}, \"buses\": {}, \"nodes\": {}}}}\n")
set(ota_fixture fixture verify rp_ota --port "${JH_WORK}/no port" --timeout-ms 100
  --assembly picow)
invoke(2 ${ota_fixture} --runtime baremetal)
contains("${stderr}" "fixture rp_ota requires --root" "checkout of an OTA fixture")
list(APPEND ota_fixture --root "${gpio_root}" --runtime)
foreach(option IN ITEMS "--ota-port;0" "--ota-port;65536" "--expected-gspi-hz;0"
    "--expected-gspi-program;2")
  invoke(2 ${ota_fixture} baremetal --status-only ${option})
  list(GET option 0 option)
  contains("${stderr}" "${option} requires " "range of ${option}")
endforeach()
invoke(2 ${ota_fixture} baremetal --image-a "${JH_WORK}")
contains("${stderr}" "--image-a does not apply to fixture rp_ota" "images of an ESP fixture")
invoke(2 fixture verify rp_storage --port "${JH_WORK}/no port" --host 127.0.0.1)
contains("${stderr}" "--host does not apply to fixture rp_storage" "host without an update")
invoke(3 ${ota_fixture} baremetal --status-only)
contains("${stderr}" "cannot open serial port" "status of an OTA fixture without an update")
invoke(3 ${ota_fixture} baremetal)
cmake_path(NATIVE_PATH ota_directory native)
contains("${stderr}" "cannot read ${native}" "OTA fixture without a header")
file(WRITE "${ota_directory}/ota_test_secrets.h"
  "#define JH_OTA_TEST_WIFI_PASSWORD \"private-net\"\n#define JH_OTA_TEST_PASSWORD private-ota\n")
invoke(2 ${ota_fixture} baremetal)
contains("${stderr}" "ota_test_secrets.h: no usable JH_OTA_TEST_PASSWORD" "header without a password")
if("${stdout}${stderr}" MATCHES "private-")
  message(FATAL_ERROR "a message shows a password")
endif()
file(WRITE "${ota_directory}/ota_test_secrets.h"
  "#define JH_OTA_TEST_PASSWORD \"private-ota\"\n")
foreach(case IN ITEMS "baremetal;" "freertos;/variants/FREERTOS")
  list(GET case 0 runtime)
  list(GET case 1 variant)
  set(ota_binary "${gpio_root}/.build/hardware/rp_ota/rp2040/picow${variant}/firmware.bin")
  cmake_path(NATIVE_PATH ota_binary native)
  invoke(3 ${ota_fixture} ${runtime})
  contains("${stderr}" "cannot read ${native}" "missing build of the ${runtime} fixture")
endforeach()
set(ota_build "${JH_WORK}/ota build")
string(REPEAT "firmware" 64 firmware)
file(WRITE "${ota_build}/firmware.bin" "${firmware}")
file(WRITE "${ota_build}/firmware.ota" "${firmware}")
list(APPEND ota_fixture baremetal --artifact-dir "${ota_build}")
invoke(2 ${ota_fixture})
contains("${stderr}" "firmware.ota: no OTA image" "container that is no OTA image")
foreach(target IN ITEMS rp2350-arm rp2040)
  invoke(0 artifact package-ota --file "${ota_build}/firmware.bin"
    --output "${ota_build}/firmware.ota" --target ${target}
    --program-offset 131072 --generation 1 --image-version fixture)
  if(target STREQUAL "rp2040")
    break()
  endif()
  invoke(2 ${ota_fixture})
  contains("${stderr}" "firmware.ota: an OTA image of another target"
    "container of another target")
endforeach()
invoke(3 ${ota_fixture} --json)
contains("${stdout}" "cannot open serial port" "OTA fixture read before the port")
file(REMOVE "${ota_directory}/ota_test_secrets.h")
set(ENV{JH_TEST_OTA_PASSWORD} "fixture-password")
invoke(3 ${ota_fixture} --password-env JH_TEST_OTA_PASSWORD)
contains("${stderr}" "cannot open serial port" "OTA password of the environment")
unset(ENV{JH_TEST_OTA_PASSWORD})
# esp32s3_ota checks both ESP-IDF builds against their manifests.
set(esp_directory "${gpio_root}/tests/hardware/esp32s3_ota")
file(WRITE "${esp_directory}/ota_test_config.h"
  "#define JH_OTA_TEST_PASSWORD \"private-ota\"\n")
set(esp_fixture fixture verify esp32s3_ota --port "${JH_WORK}/no port" --timeout-ms 100
  --root "${gpio_root}")
invoke(2 ${esp_fixture} --host 127.0.0.1)
contains("${stderr}" "--host does not apply to fixture esp32s3_ota" "host of an ESP fixture")
function(esp_image name target feature content)
  set(build "${esp_directory}/.build/esp-idf/${name}")
  file(WRITE "${build}/app.bin" "application ${name}")
  file(SHA256 "${build}/app.bin" sha256)
  file(SIZE "${build}/app.bin" size)
  file(WRITE "${build}/app.bin" "${content}")
  file(WRITE "${build}/jh_esp_idf_artifacts.json" "{\"target\": \"${target}\",
    \"artifacts\": {\"applicationBinary\": \"app.bin\"},
    \"integration\": {\"resolvedFeatures\": [\"HAL_ENABLE_WIFI\", \"${feature}\"]},
    \"flashImages\": [{\"path\": \"boot.bin\", \"size\": 1, \"sha256\": \"\"},
      {\"path\": \"app.bin\", \"size\": ${size}, \"sha256\": \"${sha256}\"}]}\n")
endfunction()
invoke(2 ${esp_fixture})
contains("${stderr}" "jh_esp_idf_artifacts.json: invalid JSON" "ESP fixture without a build")
esp_image(image-a esp32s3 HAL_ENABLE_OTA "application image-b")
invoke(2 ${esp_fixture})
contains("${stderr}" "app.bin: differs from its manifest" "changed ESP application")
esp_image(image-a esp32s3 HAL_ENABLE_UDP "application image-a")
invoke(2 ${esp_fixture})
contains("${stderr}" "the build has no HAL_ENABLE_OTA" "ESP build without OTA")
esp_image(image-a esp32s3 HAL_ENABLE_OTA "application image-a")
esp_image(image-b esp32 HAL_ENABLE_OTA "application image-b")
invoke(2 ${esp_fixture})
contains("${stderr}" "a build for another target" "ESP builds of two targets")
esp_image(image-b esp32s3 HAL_ENABLE_OTA "application image-b")
invoke(3 ${esp_fixture} --json)
contains("${stdout}" "cannot open serial port" "ESP builds read before the port")
invoke(3 ${esp_fixture} --image-b "${esp_directory}/.build/esp-idf/image-a")
contains("${stderr}" "cannot open serial port" "ESP build of an option")
# esp32s3_network reads the certificates that fixture prepare wrote; a client
# other than the BearSSL of both sides accepts them.
set(net_directory "${gpio_root}/tests/hardware/esp32s3_network")
set(net_prepare fixture prepare esp32s3_network --root "${gpio_root}" --host)
invoke(2 fixture prepare rp_ota --root "${gpio_root}" --host 192.0.2.1)
contains("${stderr}" "needs a fixture with certificates: esp32s3_network" "fixture without certificates")
invoke(2 ${net_prepare} example.org)
contains("${stderr}" "requires --host with the IPv4 address" "certificates of a host name")
invoke(2 ${net_prepare} 192.0.2.1 --valid-days 0)
contains("${stderr}" "--valid-days requires " "range of --valid-days")
invoke(3 ${net_prepare} 192.0.2.1)
contains("${stderr}" "cannot create " "certificates in a checkout without the fixture")
file(MAKE_DIRECTORY "${net_directory}")
invoke(0 ${net_prepare} 192.0.2.1 --json)
status(HAL_OK)
string(JSON net_name GET "${stdout}" hostname)
file(READ "${net_directory}/net_test_tls.h" net_header)
if(NOT net_name STREQUAL "192-0-2-1.sslip.io"
   OR NOT net_header MATCHES "#define JH_NET_TEST_TLS_HOSTNAME \"192-0-2-1.sslip.io\"\n"
   OR NOT net_header MATCHES "kNetTestTlsCa\\[\\] = {\n    0x30, 0x82, "
   OR NOT net_header MATCHES "kNetTestTlsOtherCa\\[\\] = {\n    0x30, 0x82, ")
  message(FATAL_ERROR "fixture prepare: ${stdout}\n${net_header}")
endif()
find_program(openssl openssl)
if(openssl)
  # Names relative to the directory: a native openssl of Windows reads its
  # arguments in the ANSI code page, which may lack a letter of JH_WORK.
  foreach(name IN ITEMS ca server)
    execute_process(COMMAND "${openssl}" x509 -inform DER -in ${name}.der -out ${name}.pem
      WORKING_DIRECTORY "${net_directory}/.tls" COMMAND_ERROR_IS_FATAL ANY)
  endforeach()
  execute_process(COMMAND "${openssl}" verify -CAfile ca.pem -purpose sslserver
    -verify_hostname ${net_name} -verify_ip 192.0.2.1 server.pem
    WORKING_DIRECTORY "${net_directory}/.tls" OUTPUT_QUIET COMMAND_ERROR_IS_FATAL ANY)
endif()
set(net_fixture fixture verify esp32s3_network --port "${JH_WORK}/no port" --timeout-ms 100
  --root "${gpio_root}")
invoke(2 ${net_fixture} --soak-seconds 0)
contains("${stderr}" "--soak-seconds requires a positive integer" "length of the soak run")
invoke(3 ${net_fixture} --soak-seconds 5)
contains("${stderr}" "cannot open serial port" "certificates read before the port")
# A fixture with two devices reads two ports or two logs.
set(lora_fixture fixture verify lora_sx1262_pair)
set(lora_logs --initiator-log "${JH_WORK}/lora initiator.txt"
  --responder-log "${JH_WORK}/lora responder.txt")
foreach(sources IN ITEMS "" "--initiator-log=a" "--responder-port=a"
    "--initiator-port=a;--responder-log=b"
    "--initiator-port=a;--responder-port=b;--initiator-log=c;--responder-log=d")
  invoke(2 ${lora_fixture} ${sources})
  contains("${stderr}" "requires --initiator-port and --responder-port, or --initiator-log and --responder-log"
    "sources of two devices: ${sources}")
endforeach()
invoke(2 ${lora_fixture} --initiator-port a --responder-port a)
contains("${stderr}" "must be different" "one port for two devices")
invoke(2 ${lora_fixture} ${lora_logs} --port a)
contains("${stderr}" "--port does not apply to fixture lora_sx1262_pair"
  "single port of a fixture with two devices")
invoke(2 fixture verify lora_sx1262_commands ${lora_logs} --minimum 2)
contains("${stderr}" "--minimum of fixture lora_sx1262_commands must be at least 3"
  "minimum of the command fixture")
invoke(3 ${lora_fixture} --initiator-port "${JH_WORK}/no port" --responder-port
  "${JH_WORK}/no other port" --duration-ms 100 --json)
contains("${stdout}" "cannot open serial port" "unopenable port of two devices")
file(WRITE "${JH_WORK}/lora initiator.txt" "TX ping sequence=7\r\n"
  "RX 'JHLORA1 PONG 7 tone' RSSI=-70 dBm SNR=9 dB\r\n")
invoke(3 ${lora_fixture} ${lora_logs})
contains("${stderr}" "cannot read report" "missing log of the responder")
file(WRITE "${JH_WORK}/lora responder.txt"
  "RX 'JHLORA1 PING 7 tone' RSSI=-60 dBm SNR=8 dB\nTX reply sequence=7\n"
  "Sleep/wake sequence=7 sleep=HAL_OK wake=HAL_OK\n"
  "Reinitialize sequence=7 status=HAL_OK\n"
  "Async diagnostics sequence=7 irq=1 callbacks=1 cancelled=1\n")
invoke(0 ${lora_fixture} ${lora_logs} --minimum 1 --json)
status(HAL_OK)
json_equals("${stdout}" "[7]" "sequences of two logs" values completeSequences)
string(JSON lora_log GET "${stdout}" responderLog)
contains("${lora_log}" "lora responder.txt" "log of the responder")
invoke(1 ${lora_fixture} ${lora_logs} --minimum 2)
contains("${stdout}" "lora_sx1262_pair: fail\n  only 1 complete exchanges; expected 2\n  completeExchanges: 1\n  completeSequences: 7\n"
  "integers of two logs in text")
# Listing accepts an omitted selector on a host with any number of drives.
invoke(0 bootsel list --json)
status(HAL_OK)
foreach(field bootsel bootselRecords)
  string(JSON kind TYPE "${stdout}" ${field})
  if(NOT kind STREQUAL "ARRAY")
    message(FATAL_ERROR "bootsel list: expected array ${field}: ${stdout}")
  endif()
endforeach()
invoke(0 bootsel list --bootsel-volume=JH_NO_SUCH_GUID --json)
status(HAL_OK)
string(JSON candidates LENGTH "${stdout}" bootsel)
if(NOT candidates EQUAL 0)
  message(FATAL_ERROR "bootsel list accepted an unknown volume ID: ${stdout}")
endif()
# The invalid artifact must fail before discovery, mounting or a serial touch.
foreach(action validate upload)
  invoke(6 bootsel ${action} --file "${input}" --json)
  status(HAL_EPROTO)
  contains("${stdout}" "not a multiple of 512" "bootsel ${action}")
  invoke(6 bootsel ${action} --file "${input}" --max-bytes=2 --json)
  status(HAL_EPROTO)
  contains("${stdout}" "2-byte snapshot limit" "bootsel ${action} --max-bytes")
endforeach()
invoke(6 bootsel upload --file "${input}" --port=JH_NO_SUCH_PORT
  --bootsel-volume=JH_NO_SUCH_GUID --identity-json "{}" --timeout-ms=1 --json)
status(HAL_EPROTO)
contains("${stdout}" "not a multiple of 512" "bootsel upload with a port")
# A touch needs a deadline to see the drive it creates: refused before reading.
invoke(2 bootsel upload --file "${input}" --port=JH_NO_SUCH_PORT
  --timeout-ms=0 --json)
status(HAL_EINVAL)
contains("${stdout}" "requires a positive timeout" "bootsel upload --timeout-ms=0")
invoke(2 bootsel upload --file "${input}" --identity-json "{}" --json)
status(HAL_EINVAL)
contains("${stdout}" "--identity-json requires --port" "bootsel upload without a port")
# The project identity is checked before any port is listed.
invoke(2 serial list --identity-json "[]" --json)
status(HAL_ETYPE)
string(JSON serial_message GET "${stdout}" message)
contains("${serial_message}" "invalid --identity-json: --identity-json must contain an object"
  "jh serial list")
invoke(2 serial list --identity-json "{\"usbVid\":\"zz\"}")
contains("${stderr}"
  "invalid --identity-json: usbVid must be an integer or a USB hexadecimal identifier"
  "jh serial list")
# The monitor rejects its arguments before it lists or opens a port.
invoke(2 monitor --json)
contains("${stdout}" "monitor does not write a JSON result" "jh monitor --json")
invoke(2 monitor --mode Pico)
contains("${stderr}" "--mode requires pico, probe, esp or any" "jh monitor")
invoke(2 monitor --lock-policy replace)
contains("${stderr}" "--lock-policy requires wait, replace-own or replace-any"
  "jh monitor")
invoke(2 monitor --baud 0)
contains("${stderr}" "--baud must be positive" "jh monitor")
invoke(2 monitor --baud 12x)
contains("${stderr}" "--baud requires an integer" "jh monitor")
invoke(2 monitor --follow-identity --identity-json "{\"usbPid\":-1}")
contains("${stderr}" "invalid --identity-json: usbPid" "jh monitor")
# Unsupported majors must fail before writing the requested output.
invoke(0 --version --json --json-version 1)
status(HAL_OK)
invoke(2 json inspect --file "${input}" --output "${output}" --json --json-version 2)
status(HAL_EUNSUPPORTED)
if(EXISTS "${output}")
  message(FATAL_ERROR "Unsupported JSON version published output")
endif()
invoke(2 --version --json-version 1)
invoke(2 --version --json --json-version -1)
status(HAL_EINVAL)
# Keep Git's tracked/untracked/ignored selection, order and raw NUL bytes.
find_program(git NAMES git REQUIRED)
include("${CMAKE_CURRENT_LIST_DIR}/repository_fixture.cmake")
set(repository "${JH_WORK}/repository ż")
jh_repository_fixture("${git}" "${repository}" "${JH_WORK}/git.raw")
execute_process(COMMAND "${JH}" repository files --root "${repository}" --git "${git}"
  OUTPUT_FILE "${JH_WORK}/jh.raw" COMMAND_ERROR_IS_FATAL ANY)
jh_expect_listing("${JH_WORK}/git.raw" "${JH_WORK}/jh.raw" "Native repository files changed Git's binary output")
invoke(0 repository files --root "${repository}" --git "${git}" --json --json-version 1)
status(HAL_OK)
string(JSON paths_count LENGTH "${stdout}" paths)
string(JSON first GET "${stdout}" paths 0)
string(JSON exit_code GET "${stdout}" exitCode)
if(NOT paths_count EQUAL 3 OR NOT first STREQUAL "untracked file" OR NOT exit_code EQUAL 0)
  message(FATAL_ERROR "Repository selection or process result changed: ${stdout}")
endif()
invoke(4 repository files --root "${repository}" --git "${git}" --max-bytes 0 --json)
status(HAL_EOVERFLOW)
invoke(3 repository files --root "${repository}" --git "${repository}/absent" --json)
status(HAL_ENOENT)
string(JSON native_error GET "${stdout}" nativeError)
if(native_error EQUAL 0)
  message(FATAL_ERROR "Missing executable lost its native error: ${stdout}")
endif()
file(MAKE_DIRECTORY "${JH_WORK}/not-repository")
file(WRITE "${JH_WORK}/not-repository/.git" "gitdir: missing\n")
invoke(128 repository files --root "${JH_WORK}/not-repository" --git "${git}" --json)
# Git's own failure is returned unchanged (normally 128).
set(schema "${JH_WORK}/schema ż.json")
file(WRITE "${schema}" "{\"properties\":{\"~1\":{\"$ref\":\"rules.json#/$defs/flag\"}}}")
file(WRITE "${JH_WORK}/rules.json" "{\"$defs\":{\"flag\":{\"type\":\"boolean\"}}}")
invoke(0 json validate --file "${input}" --schema "${schema}" --json)
status(HAL_OK)
file(WRITE "${JH_WORK}/invalid.json" "{\"~1\":0}")
invoke(2 json validate --file "${JH_WORK}/invalid.json" --schema "${schema}" --json)
status(HAL_ECONFIG)
string(JSON pointer GET "${stdout}" errors 0 instancePointer)
string(JSON rule GET "${stdout}" errors 0 schemaPointer)
string(JSON reason GET "${stdout}" errors 0 reason)
string(JSON rule_uri GET "${stdout}" errors 0 schemaUri)
if(NOT pointer STREQUAL "/~01" OR NOT rule STREQUAL "/$defs/flag/type" OR NOT reason STREQUAL "type")
  message(FATAL_ERROR "Schema report lost the instance or referenced rule: ${stdout}")
endif()
if(NOT rule_uri MATCHES "/cli-check%20%23%25%20%C5%BC/rules[.]json$")
  message(FATAL_ERROR "Schema identity did not escape the actual UTF-8 filename: ${stdout}")
endif()
invoke(2 json validate --file "${input}" --json)
status(HAL_EINVAL)
invoke(2 json validate --file "${input}" --schema "${schema}" --output ignored --json)
status(HAL_EINVAL)
invoke(2 json inspect --file "${input}" --schema "${schema}" --json)
status(HAL_EINVAL)
invoke(0 json inspect --file "${input}" --pointer /a~1b/0)
if(NOT stdout STREQUAL "18446744073709551615\n")
  message(FATAL_ERROR "The number token changed: ${stdout}")
endif()
invoke(0 --json json inspect --file "${input}" --pointer=/~01)
status(HAL_OK)
string(JSON value GET "${stdout}" value)
if(NOT value)
  message(FATAL_ERROR "The escaped member did not resolve")
endif()
invoke(0 json inspect --file "../dane ż.json" --json)
status(HAL_OK)
if(NOT stdout MATCHES "18446744073709551615" OR NOT stdout MATCHES "ż")
  message(FATAL_ERROR "Machine output lost input bytes")
endif()
invoke(1 json inspect --file "${input}" --pointer /a~1b/0 --output "${output}" --check --json)
status(HAL_ESTATE)
if(EXISTS "${JH_WORK}/generated")
  message(FATAL_ERROR "Check mode created the output directory")
endif()
invoke(0 json inspect --file "${input}" --pointer /a~1b/0 --output "${output}" --json)
status(HAL_OK)
file(READ "${output}" actual)
if(NOT actual STREQUAL "18446744073709551615\n")
  message(FATAL_ERROR "Published bytes differ: ${actual}")
endif()
file(TIMESTAMP "${output}" before "%s")
invoke(0 json inspect --file "${input}" --pointer /a~1b/0 --output "${output}" --json)
status(HAL_OK)
string(JSON changed GET "${stdout}" changed)
file(TIMESTAMP "${output}" after "%s")
if(changed OR NOT before STREQUAL after)
  message(FATAL_ERROR "An identical output was rewritten")
endif()
invoke(0 json inspect --file "${input}" --pointer /a~1b/0 --output "${output}" --check --json)
status(HAL_OK)
file(WRITE "${output}" "old\n")
invoke(1 json inspect --file "${input}" --pointer /a~1b/0 --output "${output}" --check --json)
status(HAL_ESTATE)
file(READ "${output}" actual)
if(NOT actual STREQUAL "old\n")
  message(FATAL_ERROR "Check mode changed an outdated output")
endif()
foreach(pointer /a~1b/4294967296 /a~1b/18446744073709551616 /missing)
  invoke(2 json inspect --file "${input}" --pointer "${pointer}" --json)
  status(HAL_ENOENT)
  string(JSON reported GET "${stdout}" pointer)
  if(NOT reported STREQUAL pointer)
    message(FATAL_ERROR "The error lost its JSON Pointer: ${stdout}")
  endif()
endforeach()
invoke(2 json inspect --file "${input}" --pointer /~ --json)
status(HAL_EPROTO)
invoke(3 json inspect --file "${JH_WORK}/missing.json" --json)
status(HAL_ENOENT)
invoke(4 json inspect --file "${input}" --max-bytes=2 --json)
status(HAL_EOVERFLOW)
foreach(arguments "json;inspect;--unknown" "json;inspect;--check" "json;inspect;--file"
    "json;inspect;--file;${input};--check" "json;inspect;--file;${input};--file;${input}"
    "json;inspect;--file;${input};--max-bytes=-1" "json;inspect;--file;${input};--max-bytes=67108865"
    "json;inspect;--file;${input};--max-bytes=18446744073709551616" "other" "json;inspect;extra")
  invoke(2 ${arguments} --json)
  status(HAL_EINVAL)
endforeach()
set(bad "${JH_WORK}/bad.json")
file(WRITE "${bad}" "{\n\"x\": ]}")
invoke(2 json inspect --file "${bad}" --json)
status(HAL_EPROTO)
string(JSON line GET "${stdout}" line)
string(JSON column GET "${stdout}" column)
if(NOT line EQUAL 2 OR NOT column EQUAL 6 OR NOT stderr MATCHES ":2:6:")
  message(FATAL_ERROR "Wrong source location: ${stdout} ${stderr}")
endif()
file(WRITE "${bad}" "{\"a\":0,\"\\u0061\":1}")
invoke(2 json inspect --file "${bad}" --json)
status(HAL_EPROTO)
string(JSON reason GET "${stdout}" jsonError)
if(NOT reason EQUAL 4)
  message(FATAL_ERROR "Duplicate-key diagnostic lost: ${stdout}")
endif()
string(ASCII 255 invalid)
file(WRITE "${bad}" "\"${invalid}\"")
invoke(2 json inspect --file "${bad}" --json)
status(HAL_EPROTO)
string(REPEAT "[" 257 opening)
string(REPEAT "]" 257 closing)
file(WRITE "${bad}" "${opening}0${closing}")
invoke(4 json inspect --file "${bad}" --json)
status(HAL_EOVERFLOW)
# The device defaults generator reproduces the tracked header byte for byte,
# publishes it elsewhere, reports a missing or edited copy and rejects a type
# catalogue with the specification's code and JSON Pointer.
file(READ "${JH_HAL_SOURCE}/config/tooling/artifacts.json" artifacts)
string(JSON defaults_header GET "${artifacts}" generatedArtifacts deviceDefaultsHeader)
invoke(0 generate device-defaults --root "${JH_HAL_SOURCE}" --check --json)
status(HAL_OK)
string(JSON changed GET "${stdout}" changed)
string(JSON root GET "${stdout}" root)
if(changed OR root MATCHES "[/\\\\]$")
  message(FATAL_ERROR "The tracked header differs from the generator or the root kept a separator: ${stdout}")
endif()
set(defaults_root "${JH_WORK}/defaults ż")
invoke(1 generate device-defaults --root "${JH_HAL_SOURCE}" --output-root "${defaults_root}" --check --json)
status(HAL_ESTATE)
if(NOT stderr MATCHES "missing generated artifact" OR EXISTS "${defaults_root}")
  message(FATAL_ERROR "A missing header was not reported, or check mode wrote: ${stderr}")
endif()
invoke(0 generate device-defaults --root "${JH_HAL_SOURCE}" --output-root "${defaults_root}" --write --json)
status(HAL_OK)
file(READ "${JH_HAL_SOURCE}/${defaults_header}" expected_header)
file(READ "${defaults_root}/${defaults_header}" produced_header)
if(NOT produced_header STREQUAL expected_header)
  message(FATAL_ERROR "The published header differs from the tracked one")
endif()
invoke(0 generate device-defaults --root "${JH_HAL_SOURCE}" --output-root "${defaults_root}" --write --json)
status(HAL_OK)
string(JSON changed GET "${stdout}" changed)
if(changed)
  message(FATAL_ERROR "An identical header was rewritten")
endif()
file(APPEND "${defaults_root}/${defaults_header}" "/* edit */\n")
invoke(1 generate device-defaults --root "${JH_HAL_SOURCE}" --output-root "${defaults_root}" --check --json)
status(HAL_ESTATE)
if(NOT stderr MATCHES "stale generated artifact" OR NOT stderr MATCHES "\\+\\+\\+ generated:" OR NOT stderr MATCHES "\n-/\\* edit \\*/\n")
  message(FATAL_ERROR "The stale header diff is missing: ${stderr}")
endif()
file(READ "${defaults_root}/${defaults_header}" edited_header)
if(NOT edited_header MATCHES "/\\* edit \\*/\n$")
  message(FATAL_ERROR "Check mode changed the edited header")
endif()
file(COPY "${JH_HAL_SOURCE}/config/hardware/bindings/" DESTINATION "${JH_WORK}/types")
if(UNIX)
  string(ASCII 243 non_utf8)
  set(note "${JH_WORK}/types/notatka-${non_utf8}.txt")
  file(WRITE "${note}" "Not a binding.\n")
  invoke(0 generate device-defaults --root "${JH_HAL_SOURCE}"
    --bindings "${JH_WORK}/types" --output-root "${JH_WORK}/types-out" --write --json)
  file(REMOVE "${note}")
  file(READ "${JH_WORK}/types-out/${defaults_header}" with_note)
  if(NOT with_note STREQUAL expected_header)
    message(FATAL_ERROR "An unrelated non-UTF-8 filename changed device defaults")
  endif()
endif()
file(RENAME "${JH_WORK}/types/nxp-pcf8574.json" "${JH_WORK}/types/pcf8574.json")
invoke(2 generate device-defaults --root "${JH_HAL_SOURCE}" --bindings "${JH_WORK}/types"
  --output-root "${JH_WORK}/types-out" --check --json)
status(HAL_ECONFIG)
string(JSON code GET "${stdout}" code)
string(JSON reported GET "${stdout}" pointer)
string(JSON source GET "${stdout}" source)
if(NOT code STREQUAL "JH-HW-BINDING" OR NOT reported STREQUAL "/compatible" OR NOT source MATCHES "pcf8574[.]json$")
  message(FATAL_ERROR "The catalogue error lost its code, source or pointer: ${stdout}")
endif()
foreach(arguments "generate;device-defaults;--check" "generate;device-defaults;--root;${JH_HAL_SOURCE}"
    "generate;device-defaults;--root;${JH_HAL_SOURCE};--check;--write"
    "generate;device-defaults;--root;${JH_HAL_SOURCE};--check;--file;${input}"
    "generate;device-defaults;--root;${JH_HAL_SOURCE};--check;--max-bytes=16"
    "generate;device-defaults;extra;--root;${JH_HAL_SOURCE};--check")
  invoke(2 ${arguments} --json)
  status(HAL_EINVAL)
endforeach()
invoke(3 generate device-defaults --root "${JH_WORK}/no such root" --check --json)
status(HAL_ENOENT)
# The feature registry generator reproduces both tracked artifacts, publishes
# them elsewhere with mode 0644 whatever the umask, reports a missing or edited
# copy and rejects an implies cycle with the Python generator's message.
string(JSON features_header GET "${artifacts}" generatedArtifacts featureHeader)
string(JSON features_cmake GET "${artifacts}" generatedArtifacts featureCmake)
invoke(0 generate features --root "${JH_HAL_SOURCE}" --check --json)
status(HAL_OK)
string(JSON changed GET "${stdout}" changed)
string(JSON command GET "${stdout}" command)
if(NOT changed EQUAL 0 OR NOT command STREQUAL "generate.features")
  message(FATAL_ERROR "The tracked feature artifacts differ from the generator: ${stdout}")
endif()
set(features_root "${JH_WORK}/features ż")
invoke(1 generate features --root "${JH_HAL_SOURCE}" --output-root "${features_root}" --check --json)
status(HAL_ESTATE)
string(JSON changed GET "${stdout}" changed)
if(NOT changed EQUAL 2 OR NOT stderr MATCHES "missing generated artifact" OR EXISTS "${features_root}")
  message(FATAL_ERROR "Missing feature artifacts were not reported, or check mode wrote: ${stdout} ${stderr}")
endif()
set(publish_features "${JH}" generate features --root "${JH_HAL_SOURCE}" --output-root "${features_root}" --write --json)
if(UNIX)
  set(publish_features sh -c "umask 077 && exec \"$0\" \"$@\"" ${publish_features})
endif()
execute_process(COMMAND ${publish_features} WORKING_DIRECTORY "${JH_WORK}/cwd"
  RESULT_VARIABLE code OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr ENCODING UTF-8)
status(HAL_OK)
string(JSON changed GET "${stdout}" changed)
if(NOT code EQUAL 0 OR NOT changed EQUAL 2)
  message(FATAL_ERROR "Feature artifacts were not published: ${code} ${stdout} ${stderr}")
endif()
foreach(artifact "${features_header}" "${features_cmake}")
  file(READ "${JH_HAL_SOURCE}/${artifact}" expected_artifact)
  file(READ "${features_root}/${artifact}" produced_artifact)
  if(NOT produced_artifact STREQUAL expected_artifact)
    message(FATAL_ERROR "The published ${artifact} differs from the tracked one")
  endif()
endforeach()
function(expect_feature_modes)
  if(NOT UNIX)
    return()
  endif()
  foreach(artifact "${features_header}" "${features_cmake}")
    execute_process(COMMAND stat -c %a "${features_root}/${artifact}" OUTPUT_VARIABLE mode
      OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    if(NOT mode STREQUAL "644")
      message(FATAL_ERROR "${artifact} has mode ${mode}, expected 644")
    endif()
  endforeach()
endfunction()
expect_feature_modes()
invoke(0 generate features --root "${JH_HAL_SOURCE}" --output-root "${features_root}" --write --json)
string(JSON changed GET "${stdout}" changed)
if(NOT changed EQUAL 0)
  message(FATAL_ERROR "Identical feature artifacts were rewritten: ${stdout}")
endif()
if(UNIX)
  # Identical contents with other permission bits count as a change.
  file(CHMOD "${features_root}/${features_cmake}" PERMISSIONS OWNER_READ OWNER_WRITE)
  invoke(0 generate features --root "${JH_HAL_SOURCE}" --output-root "${features_root}" --write --json)
  string(JSON changed GET "${stdout}" changed)
  if(NOT changed EQUAL 1)
    message(FATAL_ERROR "A permission-only difference was not repaired: ${stdout}")
  endif()
  expect_feature_modes()
endif()
file(APPEND "${features_root}/${features_header}" "/* edit */\n")
invoke(1 generate features --root "${JH_HAL_SOURCE}" --output-root "${features_root}" --check)
if(NOT stderr MATCHES "stale generated artifact" OR NOT stderr MATCHES "\\+\\+\\+ generated:${features_header}"
    OR NOT stderr MATCHES "\n-/\\* edit \\*/\n")
  message(FATAL_ERROR "The stale feature header diff is missing: ${stderr}")
endif()
file(READ "${features_root}/${features_header}" edited_header)
if(NOT edited_header MATCHES "/\\* edit \\*/\n$")
  message(FATAL_ERROR "Check mode changed the edited feature header")
endif()
set(cycle_config "${JH_WORK}/config ż")
file(COPY "${JH_HAL_SOURCE}/config/features" "${JH_HAL_SOURCE}/config/features.schema.json"
  DESTINATION "${cycle_config}")
file(READ "${cycle_config}/features/buses.json" buses)
string(JSON buses SET "${buses}" symbols HAL_ENABLE_SPI implies "[\"HAL_ENABLE_HC595\"]")
file(WRITE "${cycle_config}/features/buses.json" "${buses}")
invoke(2 generate features --root "${JH_HAL_SOURCE}" --config-root "${cycle_config}"
  --output-root "${JH_WORK}/cycle-out" --write --json)
status(HAL_ECONFIG)
if(NOT stderr MATCHES "feature registry: implies cycle: [^\n]*HAL_ENABLE_HC595"
    OR NOT stderr MATCHES "HAL_ENABLE_SPI" OR EXISTS "${JH_WORK}/cycle-out")
  message(FATAL_ERROR "The implies cycle was not rejected before writing: ${stderr}")
endif()
# An artifact path of artifacts.json never leads outside the output root: the
# generators reject it before writing anything.
set(escape_root "${JH_WORK}/escape root")
file(MAKE_DIRECTORY "${escape_root}/config/tooling")
file(WRITE "${escape_root}/victim.h" "victim\n")
foreach(field featureHeader featureCmake deviceDefaultsHeader)
  foreach(bad "../victim.h" "${escape_root}/victim.h" "generated/../../victim.h" "..\\\\victim.h"
      "C:victim.h")
    string(JSON escaped SET "${artifacts}" generatedArtifacts ${field} "\"${bad}\"")
    file(WRITE "${escape_root}/config/tooling/artifacts.json" "${escaped}")
    if(field STREQUAL "deviceDefaultsHeader")
      invoke(2 generate device-defaults --root "${escape_root}" --output-root "${escape_root}/out" --write --json)
    else()
      invoke(2 generate features --root "${escape_root}" --config-root "${JH_HAL_SOURCE}/config"
        --output-root "${escape_root}/out" --write --json)
    endif()
    status(HAL_ECONFIG)
    file(READ "${escape_root}/victim.h" victim)
    if(NOT stderr MATCHES "generatedArtifacts[.]${field} must be repository-relative"
        OR NOT victim STREQUAL "victim\n" OR EXISTS "${escape_root}/out")
      message(FATAL_ERROR "${field} ${bad} was not rejected before writing: ${stderr}")
    endif()
  endforeach()
endforeach()
# feature list gives the registry the generator writes, with closures;
# feature resolve one build's resolution, findings and provenance.
invoke(0 feature list --root "${JH_HAL_SOURCE}" --json)
status(HAL_OK)
set(registry "${stdout}")
string(JSON registry_digest GET "${registry}" registryDigest)
file(READ "${JH_HAL_SOURCE}/${features_header}" tracked_header)
if(NOT tracked_header MATCHES "JH_HAL_FEATURE_REGISTRY_DIGEST \"${registry_digest}\"")
  message(FATAL_ERROR "feature list and the generated header disagree on the registry digest")
endif()
string(JSON feature_count LENGTH "${registry}" features)
math(EXPR last_feature "${feature_count} - 1")
set(implying "")
foreach(index RANGE ${last_feature})
  string(JSON implies_count LENGTH "${registry}" features ${index} implies)
  string(JSON kind GET "${registry}" features ${index} kind)
  if(implies_count GREATER 0 AND kind STREQUAL "feature")
    string(JSON implying GET "${registry}" features ${index} name)
    string(JSON closure GET "${registry}" features ${index} closure)
    string(JSON direct GET "${registry}" features ${index} implies 0)
    if(NOT closure MATCHES "\"${direct}\"")
      message(FATAL_ERROR "The closure of ${implying} lacks ${direct}: ${closure}")
    endif()
    break()
  endif()
endforeach()
invoke(0 feature list --config-root "${JH_HAL_SOURCE}/config")
if(NOT stdout MATCHES "(^|\n)${implying} feature [a-z-]+\n")
  message(FATAL_ERROR "feature list text lacks ${implying}: ${stdout}")
endif()
invoke(0 feature resolve --root "${JH_HAL_SOURCE}" --request ${implying})
if(NOT stdout MATCHES "(^|\n)${direct}\n" OR NOT stderr STREQUAL "")
  message(FATAL_ERROR "feature resolve did not resolve what ${implying} implies: ${stdout} ${stderr}")
endif()
invoke(1 feature resolve --root "${JH_HAL_SOURCE}" --context "ctx ż"
  --request ${implying} --source "h ż.h:3" --request HAL_ENABLE_NOT_REGISTERED --source "h ż.h:4"
  --request "${implying}=0" --source "h ż.h:5" --request ${implying} --source "nowhere"
  --target "t ż" --required-feature "${direct}=1" --required-feature "${implying}" --json)
status(HAL_ECONFIG)
json_strings(requested requestedFeatures)
json_strings(sources provenance ${implying})
json_strings(required_sources provenance ${direct})
json_strings(resolved_names resolvedFeatures)
list(JOIN resolved_names "\n" resolved_text)
string(SHA256 resolved_digest "${resolved_text}")
string(JSON reported_digest GET "${stdout}" resolvedFeaturesDigest)
json_strings(finding_list findings)
list(JOIN finding_list "\n" findings)
foreach(expected
    "h ż.h:4: \\[JH-CFG-UNKNOWN\\] unknown feature HAL_ENABLE_NOT_REGISTERED"
    "h ż.h:5: \\[JH-CFG-VALUE\\] ${implying}=0 is unsupported"
    "ctx ż: \\[JH-CFG-REDUNDANT\\] ${implying} is requested 2 times by h ż.h:3, nowhere")
  if(NOT findings MATCHES "${expected}" OR NOT stderr MATCHES "${expected}")
    message(FATAL_ERROR "feature resolve lacks the finding ${expected}: ${findings} ${stderr}")
  endif()
endforeach()
if(NOT requested STREQUAL "${implying}"
    OR NOT sources STREQUAL "h ż.h:3;nowhere;target:t ż:requiredFeatures[1]"
    OR NOT "target:t ż:requiredFeatures[0]" IN_LIST required_sources
    OR NOT direct IN_LIST resolved_names
    OR NOT resolved_digest STREQUAL reported_digest)
  message(FATAL_ERROR "feature resolve requested, provenance or digest is wrong: ${stdout}")
endif()
invoke(2 feature resolve --config-root "${cycle_config}" --request ${implying} --json)
status(HAL_ECONFIG)
if(NOT stderr MATCHES "feature registry: implies cycle")
  message(FATAL_ERROR "feature resolve accepted a registry with an implies cycle: ${stderr}")
endif()
# feature lint checks the requests of every header and manifest below the
# input roots, skipping build trees and tests/hardware unless asked;
# config manifest checks one manifest as jh-vscode reads it.
set(lint_root "${JH_WORK}/lint ż")
file(WRITE "${lint_root}/app/hal_project_config.h"
  "#define ${implying}\n#define HAL_ENABLE_NOT_REGISTERED\n#define ${implying} 0\n"
  "#define JH_PROJECT_VARIANTS(X) X(V, \"v\", ${direct}=2)\n")
file(WRITE "${lint_root}/app/.vscode/jaszczurhal.project.json"
  "{\"variants\": [], \"cmake\": {\"cache\": {\"JH_VARIANT\": \"x\", \"${implying}\": 1}}}\n")
file(WRITE "${lint_root}/build-out/hal_project_config.h" "#define HAL_ENABLE_SKIPPED\n")
file(WRITE "${lint_root}/tests/hardware/hal_project_config.h" "#define HAL_ENABLE_FIXTURE\n")
set(app_header "${lint_root}/app/hal_project_config.h")
set(app_manifest "${lint_root}/app/.vscode/jaszczurhal.project.json")
invoke(1 feature lint --root "${JH_HAL_SOURCE}" --input-root "${lint_root}")
slashed(lint_text "${stderr}")
foreach(expected
    "error: ${app_header}:2: \\[JH-CFG-UNKNOWN\\] unknown feature HAL_ENABLE_NOT_REGISTERED"
    "error: ${app_header}:3: \\[JH-CFG-VALUE\\] ${implying}=0 is unsupported"
    "error: ${app_header}:JH_PROJECT_VARIANTS\\(V\\): \\[JH-CFG-VALUE\\] ${direct} has unsupported value '2'"
    "error: ${app_manifest}: \\[JH-CFG-MANIFEST\\] 'variants' is not a manifest field"
    "error: ${app_manifest}: cmake.cache.JH_VARIANT: \\[JH-CFG-MANIFEST\\] the manifest does not pick a variant"
    "error: ${app_manifest}: cmake.cache.${implying}: \\[JH-CFG-MANIFEST\\] project configuration belongs"
    "linted 2 feature inputs: 6 finding\\(s\\)")
  if(NOT lint_text MATCHES "${expected}")
    message(FATAL_ERROR "feature lint lacks ${expected}: ${stderr}")
  endif()
endforeach()
if(stderr MATCHES "SKIPPED|FIXTURE")
  message(FATAL_ERROR "feature lint read a build tree or tests/hardware: ${stderr}")
endif()
invoke(0 feature lint --root "${JH_HAL_SOURCE}" --input-root "${lint_root}" --report-only
  --include-hardware-fixtures --json)
status(HAL_OK)
# Findings hold semicolons, so count them as JSON.
string(JSON lint_input_count LENGTH "${stdout}" inputs)
string(JSON lint_finding_count LENGTH "${stdout}" findings)
if(NOT lint_input_count EQUAL 3 OR NOT lint_finding_count EQUAL 7
    OR NOT stderr MATCHES "warning: [^\n]*HAL_ENABLE_FIXTURE")
  message(FATAL_ERROR "feature lint --include-hardware-fixtures --report-only is wrong (${lint_input_count} inputs, ${lint_finding_count} findings): ${stderr}")
endif()
invoke(2 feature lint --root "${JH_HAL_SOURCE}" --input-root "${lint_root}/nothing" --json)
status(HAL_ENOENT)
if(NOT stderr MATCHES "lint input root does not exist")
  message(FATAL_ERROR "A missing lint root was not reported: ${stderr}")
endif()
file(WRITE "${lint_root}/commented.json" "// a comment\n{\"example\": 1}\n")
invoke(1 config manifest --file "${lint_root}/commented.json" --label "m ż" --json)
status(HAL_ECONFIG)
json_strings(manifest_findings findings)
if(NOT manifest_findings MATCHES "^m ż: \\[JH-CFG-MANIFEST\\] 'example' is not a manifest field")
  message(FATAL_ERROR "config manifest did not read the commented manifest: ${stdout}")
endif()
invoke(0 config manifest --file "${lint_root}/absent.json" --json)
status(HAL_OK)
string(JSON manifest_exists GET "${stdout}" exists)
if(manifest_exists)
  message(FATAL_ERROR "A missing manifest was reported as present: ${stdout}")
endif()
foreach(arguments "feature;list" "feature;resolve;--request;${implying}"
    "feature;resolve;--root;${JH_HAL_SOURCE};--request;${implying};--source;a;--source;b"
    "feature;resolve;--root;${JH_HAL_SOURCE};--required-feature;${direct}"
    "feature;list;--root;${JH_HAL_SOURCE};--request;${implying}"
    "feature;list;--root;${JH_HAL_SOURCE};--config-root="
    "feature;lint;--config-root;${JH_HAL_SOURCE}/config"
    "feature;lint;--root;${JH_HAL_SOURCE};--request;${implying}"
    "config;manifest" "config;manifest;--file;x;--input-root;y")
  invoke(2 ${arguments} --json)
  status(HAL_EINVAL)
endforeach()
# --file gives the requests and sources whole: this source alone outgrows the
# 32767 characters of a Windows command line.
string(REPEAT "p" 40000 long_directory)
set(long_source "/${long_directory}/h ż.h:7")
set(escaped_source "esc\\aped \"q\" ż:2")
set(request_file "${JH_WORK}/requests ż.json")
file(WRITE "${request_file}" "{\"requests\": [
  {\"request\": \"${implying}\", \"source\": \"${long_source}\"},
  {\"source\": \"esc\\\\aped \\\"q\\\" \\u017c:2\", \"request\": \"HAL_ENABLE_NOT_REGISTERED=1\"}]}")
invoke(1 feature resolve --root "${JH_HAL_SOURCE}" --file "${request_file}" --json)
status(HAL_ECONFIG)
json_strings(sources provenance ${implying})
json_strings(requested requestedFeatures)
json_strings(finding_list findings)
if(NOT sources STREQUAL long_source OR NOT requested STREQUAL implying
    OR NOT "${escaped_source}: [JH-CFG-UNKNOWN] unknown feature HAL_ENABLE_NOT_REGISTERED"
    IN_LIST finding_list)
  message(FATAL_ERROR "feature resolve --file lost a request or source: ${stdout}")
endif()
# A registry failure does not name the request file it never read.
invoke(2 feature resolve --config-root "${cycle_config}" --file "${request_file}" --json)
string(JSON source_name ERROR_VARIABLE source_error GET "${stdout}" source)
if(NOT stderr MATCHES "implies cycle" OR NOT source_error)
  message(FATAL_ERROR "feature resolve named the request file for a registry failure: ${stdout}")
endif()
foreach(text [=[[]]=] [=[{"requests": {}}]=] [=[{"requests": [], "other": 1}]=]
    [=[{"requests": [{"request": "HAL_ENABLE_X"}]}]=]
    [=[{"requests": [{"request": "HAL_ENABLE_X", "source": 1}]}]=]
    [=[{"requests": [{"request": "HAL_ENABLE_X", "source": "s", "other": 1}]}]=])
  file(WRITE "${JH_WORK}/bad-requests.json" "${text}")
  invoke(2 feature resolve --root "${JH_HAL_SOURCE}" --file "${JH_WORK}/bad-requests.json" --json)
  status(HAL_ETYPE)
  string(JSON source_name GET "${stdout}" source)
  slashed(source_name "${source_name}")
  if(NOT source_name STREQUAL "${JH_WORK}/bad-requests.json")
    message(FATAL_ERROR "feature resolve accepted the request file ${text}: ${stdout}")
  endif()
endforeach()
invoke(3 feature resolve --root "${JH_HAL_SOURCE}" --file "${JH_WORK}/missing.json" --json)
status(HAL_ENOENT)
foreach(arguments "--file;${request_file};--request;${implying}" "--file=")
  invoke(2 feature resolve --root "${JH_HAL_SOURCE}" ${arguments} --json)
  status(HAL_EINVAL)
endforeach()
foreach(arguments "generate;features;--check" "generate;features;--root;${JH_HAL_SOURCE}"
    "generate;features;--root;${JH_HAL_SOURCE};--check;--write"
    "generate;features;--root;${JH_HAL_SOURCE};--check;--bindings;${JH_WORK}"
    "generate;features;extra;--root;${JH_HAL_SOURCE};--check")
  invoke(2 ${arguments} --json)
  status(HAL_EINVAL)
endforeach()
file(GLOB_RECURSE leftovers "${JH_WORK}/*.tmp-*")
if(leftovers)
  message(FATAL_ERROR "Temporary files leaked: ${leftovers}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" --install "${JH_BUILD}" --config "${JH_CONFIG}"
  --component jh --prefix "${JH_WORK}/installed" RESULT_VARIABLE install_status
  OUTPUT_VARIABLE install_output ERROR_VARIABLE install_error)
if(NOT install_status EQUAL 0)
  message(FATAL_ERROR "CLI installation failed: ${install_output}${install_error}")
endif()
file(RENAME "${JH_WORK}/installed" "${JH_WORK}/relocated prefix")
foreach(license pcre2/LICENCE.md JaszczurHAL/LICENSE jhbase/LICENSE ryu/LICENSE-Apache2 ryu/LICENSE-Boost
    utf8proc/LICENSE.md BearSSL/LICENSE.txt)
  if(NOT EXISTS "${JH_WORK}/relocated prefix/share/jh/licenses/${license}")
    message(FATAL_ERROR "Installed CLI lacks license ${license}")
  endif()
endforeach()
jh_test_tool("${JH_WORK}/relocated prefix/bin/jh${JH_SUFFIX}")
invoke(0 json inspect --file "${input}" --pointer=/~01 --json)
status(HAL_OK)
invoke(0 json validate --file "${input}" --schema "${schema}" --json)
status(HAL_OK)
invoke(0 generate device-defaults --root "${JH_HAL_SOURCE}" --check --json)
status(HAL_OK)
set(checkout "${JH_WORK}/dependency check")
# HAL must select its own utf8proc checkout: preparing one inside the managed
# jhbase tree would make that dependency fail its source verification.
set(unicode_source "${JH_BUILD}/unicode consumer ż")
file(REMOVE_RECURSE "${unicode_source}")
file(MAKE_DIRECTORY "${unicode_source}")
file(WRITE "${unicode_source}/CMakeLists.txt"
  "cmake_minimum_required(VERSION 3.22)\nproject(unicode_consumer C)\n"
  "include(\"${JH_HAL_SOURCE}/cmake/jh_jhbase.cmake\")\n"
  "set(JHBASE_UNICODE ON)\njh_add_jhbase()\n"
  "add_executable(unicode_consumer main.c)\n"
  "add_executable(process_fixture process.c)\n"
  "target_link_libraries(process_fixture PRIVATE jb::base)\n"
  "if(MSVC)\n  target_compile_options(process_fixture PRIVATE /W4 /WX /utf-8)\nendif()\n"
  "target_link_libraries(unicode_consumer PRIVATE jb::unicode)\n"
  "enable_testing()\nadd_test(NAME nfc COMMAND unicode_consumer)\n")
file(WRITE "${unicode_source}/main.c" [=[
#include <jb/array.h>
#include <jb/unicode.h>
#include <string.h>
int main(void) {
    const char input[] = "e\xCC\x81";
    const char expected[] = "\xC3\xA9";
    int32_t scratch[8];
    size_t required = 0, length = 0;
    const char *text = NULL;
    if (jb_unicode_nfc_measure(input, COUNTOF(input) - 1, 64, &required) != HAL_OK ||
        required > COUNTOF(scratch))
        return 1;
    if (jb_unicode_nfc(input, COUNTOF(input) - 1, scratch, COUNTOF(scratch), 64,
                       &text, &length) != HAL_OK)
        return 2;
    return length != COUNTOF(expected) - 1 ||
           memcmp(text, expected, COUNTOF(expected) - 1) != 0;
}
]=])
# A stalled external tool must be stopped and reaped before the CLI returns.
file(WRITE "${unicode_source}/process.c" [=[
#include <jb/array.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif
#ifdef _WIN32
int wmain(int argc, wchar_t **argv) {
  wchar_t *ready = NULL;
  size_t ready_length = 0;
  if (_wdupenv_s(&ready, &ready_length, L"JH_CLI_PROCESS_READY")) return 20;
#else
int main(int argc, char **argv) {
  const char *ready = getenv("JH_CLI_PROCESS_READY");
#endif
  const char *expected[] = {"-C", "", "ls-files", "--cached", "--others", "--exclude-standard", "-z"};
  if (argc != (int)COUNTOF(expected) + 1) return 19;
  for (int i = 1; i < argc; ++i) {
    if (i == 2) continue;
    size_t j = 0;
    while (expected[i - 1][j] && argv[i][j] == expected[i - 1][j]) ++j;
    if (argv[i][j] || expected[i - 1][j]) return 19;
  }
  if (!ready) {
#ifdef _WIN32
    FILE *cwd = NULL;
    if (fopen_s(&cwd, "process-fixture-cwd", "w")) return 24;
#else
    FILE *cwd = fopen("process-fixture-cwd", "w");
#endif
    if (!cwd || fclose(cwd)) return 24;
    fwrite("a\0", 1, 2, stdout);
    fputs("fixture stderr\n", stderr);
    return 23;
  }
#ifdef _WIN32
  FILE *file = NULL;
  const int open_error = _wfopen_s(&file, ready, L"w");
  free(ready);
  if (open_error) return 20;
#else
  FILE *file = fopen(ready, "w");
#endif
  if (!file) return 20;
#ifdef _WIN32
  fprintf(file, "%lu", (unsigned long)GetCurrentProcessId());
#else
  fprintf(file, "%ld", (long)getpid());
#endif
  if (fclose(file)) return 21;
#ifdef _WIN32
  Sleep(30000);
#else
  sleep(30);
#endif
  return 22;
}
]=])
set(unicode_generator -G "${JH_GENERATOR}")
if(NOT JH_PLATFORM STREQUAL "")
  list(APPEND unicode_generator -A "${JH_PLATFORM}")
endif()
if(NOT JH_TOOLSET STREQUAL "")
  list(APPEND unicode_generator -T "${JH_TOOLSET}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" ${unicode_generator} -S "${unicode_source}"
    -B "${unicode_source}/.build/invalid" -DBUILD_TESTING=OFF
    -DJHBASE_UTF8PROC_DIR:PATH=OFF
  RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(result EQUAL 0 OR NOT output MATCHES "must be an absolute path")
  message(FATAL_ERROR "Explicit invalid utf8proc path was not rejected: ${output}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" ${unicode_generator} -S "${unicode_source}"
    -B "${unicode_source}/.build/consumer" -DBUILD_TESTING=OFF
  RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(NOT result EQUAL 0)
  message(FATAL_ERROR "HAL Unicode configure failed: ${output}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${unicode_source}/.build/consumer"
    --config "${JH_CONFIG}" --target unicode_consumer process_fixture
  RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(NOT result EQUAL 0)
  message(FATAL_ERROR "HAL Unicode build failed: ${output}")
endif()
find_program(ctest NAMES ctest REQUIRED)
execute_process(COMMAND "${ctest}" --test-dir "${unicode_source}/.build/consumer"
    -C "${JH_CONFIG}" --output-on-failure
  RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(NOT result EQUAL 0)
  message(FATAL_ERROR "HAL Unicode consumer failed: ${output}")
endif()
set(process_fixture "${unicode_source}/.build/consumer/process_fixture${JH_SUFFIX}")
if(NOT EXISTS "${process_fixture}")
  set(process_fixture "${unicode_source}/.build/consumer/${JH_CONFIG}/process_fixture${JH_SUFFIX}")
endif()
invoke(23 repository files --root "${repository}" --git "${process_fixture}" --json)
status(HAL_EIO)
string(JSON child_exit GET "${stdout}" exitCode)
if(NOT child_exit EQUAL 23 OR NOT stderr MATCHES "fixture stderr"
    OR NOT EXISTS "${JH_WORK}/cwd/process-fixture-cwd")
  message(FATAL_ERROR "Child exit or stderr was lost: ${stdout} ${stderr}")
endif()
set(ENV{JH_CLI_PROCESS_READY} "${JH_WORK}/process-ready")
invoke(124 repository files --root "${repository}" --git "${process_fixture}" --timeout-ms 1000 --json)
status(HAL_ETIMEOUT)
if(NOT EXISTS "$ENV{JH_CLI_PROCESS_READY}")
  message(FATAL_ERROR "Timeout did not exercise a running child")
endif()
unset(ENV{JH_CLI_PROCESS_READY})
if(UNIX)
  set(ENV{JH_CLI_PROCESS_READY} "${JH_WORK}/cancel-ready")
  execute_process(COMMAND "${JH_INTERRUPT}" launcher "$ENV{JH_CLI_PROCESS_READY}" "${JH}"
      repository files --root "${repository}" --git "${process_fixture}" --json
    OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr RESULT_VARIABLE code TIMEOUT 50)
  unset(ENV{JH_CLI_PROCESS_READY})
  if(NOT code STREQUAL "0")
    message(FATAL_ERROR "SIGINT while reading repository files: ${code}\n${stdout}\n${stderr}")
  endif()
  status(HAL_ECANCELED)
  # Invalid UTF-8 and LF in POSIX filenames remain exact bytes in raw mode.
  string(ASCII 255 10 raw)
  file(WRITE "${repository}/raw-${raw}" "x")
  execute_process(COMMAND "${git}" -C "${repository}" ls-files --cached --others --exclude-standard -z
    OUTPUT_FILE "${JH_WORK}/git-files.raw" COMMAND_ERROR_IS_FATAL ANY)
  execute_process(COMMAND "${JH}" repository files --root "${repository}" --git "${git}"
    OUTPUT_FILE "${JH_WORK}/jh-files.raw" COMMAND_ERROR_IS_FATAL ANY)
  file(REMOVE "${repository}/raw-${raw}")
  execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files
    "${JH_WORK}/git-files.raw" "${JH_WORK}/jh-files.raw" COMMAND_ERROR_IS_FATAL ANY)
endif()
file(MAKE_DIRECTORY "${checkout}/cmake" "${checkout}/third_party")
file(COPY "${JH_HAL_SOURCE}/cmake/jh_verify_pcre2.cmake" "${JH_HAL_SOURCE}/cmake/jh_jhbase.cmake"
  DESTINATION "${checkout}/cmake")
file(COPY "${JH_HAL_SOURCE}/third_party/pcre2_version.conf" DESTINATION "${checkout}/third_party")
file(COPY "${JH_PCRE2}/" DESTINATION "${checkout}/third_party/pcre2")
find_program(git NAMES git REQUIRED)
set(dependency "${checkout}/third_party/pcre2")
# Run the verifier script of a pinned checkout, as a build of jh does.
function(check_pin script expected_error)
  # The verifier must read the mutated copy, also when the environment names
  # another dependency checkout.
  execute_process(COMMAND "${CMAKE_COMMAND}" -E env "JH_DEPENDENCY_ROOT=${checkout}"
      "${CMAKE_COMMAND}" "-DJH_VERIFY_JHBASE_DIR=${JH_JHBASE}"
      -P "${checkout}/cmake/${script}"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
  if(expected_error STREQUAL "")
    if(NOT result EQUAL 0)
      message(FATAL_ERROR "Clean verification by ${script} failed: ${output}")
    endif()
  elseif(result EQUAL 0 OR NOT output MATCHES "${expected_error}")
    message(FATAL_ERROR "Expected ${script} rejection ${expected_error}: ${result}, ${output}")
  endif()
endfunction()
check_pin(jh_verify_pcre2.cmake "")
execute_process(COMMAND "${git}" -C "${dependency}" remote get-url origin
  OUTPUT_VARIABLE origin OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${git}" -C "${dependency}" remote set-url origin https://example.invalid/wrong.git
  COMMAND_ERROR_IS_FATAL ANY)
check_pin(jh_verify_pcre2.cmake "Wrong origin")
execute_process(COMMAND "${git}" -C "${dependency}" remote set-url origin "${origin}"
  COMMAND_ERROR_IS_FATAL ANY)
file(APPEND "${dependency}/src/pcre2_compile.c" "\n/* hidden mutation */\n")
execute_process(COMMAND "${git}" -C "${dependency}" update-index --assume-unchanged src/pcre2_compile.c
  COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${git}" --no-optional-locks -C "${dependency}" status --porcelain
  OUTPUT_VARIABLE dirty COMMAND_ERROR_IS_FATAL ANY)
if(NOT dirty STREQUAL "")
  message(FATAL_ERROR "PCRE2 mutation must be hidden from status for this regression")
endif()
check_pin(jh_verify_pcre2.cmake "source bytes differ")
file(COPY "${JH_PCRE2}/src/pcre2_compile.c" DESTINATION "${dependency}/src")
check_pin(jh_verify_pcre2.cmake "")
# The build of jh runs cmake/jh_bearssl.cmake as a script to verify BearSSL.
file(COPY "${JH_HAL_SOURCE}/cmake/jh_bearssl.cmake" "${JH_HAL_SOURCE}/cmake/jh_version_pins.cmake"
  DESTINATION "${checkout}/cmake")
file(COPY "${JH_HAL_SOURCE}/third_party/bearssl_version.conf" DESTINATION "${checkout}/third_party")
file(COPY "${JH_BEARSSL}/" DESTINATION "${checkout}/third_party/BearSSL")
set(dependency "${checkout}/third_party/BearSSL")
check_pin(jh_bearssl.cmake "")
file(APPEND "${dependency}/src/ssl/ssl_server.c" "\n/* hidden mutation */\n")
execute_process(COMMAND "${git}" -C "${dependency}" update-index --assume-unchanged src/ssl/ssl_server.c
  COMMAND_ERROR_IS_FATAL ANY)
check_pin(jh_bearssl.cmake "source bytes differ")
# jh esp: the failures of scripts/build_esp_idf.py that need no SDK, with its
# stage names and messages, exit code 1 and the diagnostic in the build
# directory; a later run replaces the diagnostic of the one before.
set(esp_project "${JH_WORK}/esp project")
file(REMOVE_RECURSE "${esp_project}")
file(MAKE_DIRECTORY "${esp_project}")
file(WRITE "${esp_project}/app.c" "void app_start(void) {}\n")
set(esp_build "${esp_project}/.build/esp-idf/esp32s3/waveshare-esp32-s3-zero")
set(esp_failure "${esp_build}/jh_esp_idf_failure.txt")
function(esp_fails stage message)
  invoke(1 ${ARGN})
  set(stderr "${stderr}" PARENT_SCOPE)
  set(expected "stage=${stage} failed: ${message}")
  contains("${stderr}" "jh: ${expected}" "jh ${ARGN}")
  if(stage STREQUAL "resolve-build-directory" OR stage STREQUAL "resolve-build-model")
    return()
  endif()
  file(READ "${esp_failure}" diagnostic)
  string(FIND "${diagnostic}" "jh: ${expected}" at)
  if(NOT at EQUAL 0 OR NOT diagnostic MATCHES "\n$")
    message(FATAL_ERROR "jh ${ARGN} wrote the diagnostic '${diagnostic}'")
  endif()
  # Path.write_text() of the runner: text mode ends lines with \r\n on
  # Windows and with \n elsewhere, which Python's later checks compare.
  # file(READ) translates \r\n on Windows, so the bytes are read as hex.
  file(READ "${esp_failure}" raw HEX)
  string(REGEX MATCH "^(..)*0d" carriage "${raw}")
  if(CMAKE_HOST_WIN32 AND NOT raw MATCHES "0d0a$")
    message(FATAL_ERROR "jh ${ARGN} wrote the diagnostic without the \\r\\n of text mode")
  elseif(NOT CMAKE_HOST_WIN32 AND carriage)
    message(FATAL_ERROR "jh ${ARGN} wrote a \\r into the diagnostic")
  endif()
endfunction()
invoke(2 esp build --root "${JH_HAL_SOURCE}")
contains("${stderr}" "esp build requires --project" "esp build without --project")
esp_fails(validate-command "--clean is supported only by the build action"
  esp artifacts --root "${JH_HAL_SOURCE}" --project "${esp_project}" --clean)
esp_fails(validate-command "The flash action requires --port"
  esp flash --root "${JH_HAL_SOURCE}" --project "${esp_project}")
esp_fails(validate-command "--clean is supported only by the build action"
  esp flash --root "${JH_HAL_SOURCE}" --project "${esp_project}" --port fixture --clean)
esp_fails(validate-command "--port is supported only by the flash action"
  esp build --root "${JH_HAL_SOURCE}" --project "${esp_project}" --port /dev/null)
esp_fails(resolve-build-model "Unknown JaszczurHAL target: 'esp32c3'"
  esp build --root "${JH_HAL_SOURCE}" --project "${esp_project}" --target esp32c3)
esp_fails(resolve-build-model "The ESP-IDF dispatcher owns HAL_TARGET_ESP32"
  esp build --root "${JH_HAL_SOURCE}" --project "${esp_project}" --define HAL_TARGET_ESP32)
esp_fails(resolve-build-directory "Build directory must be below a managed .build root"
  esp build --root "${JH_HAL_SOURCE}" --project "${esp_project}" --output "${JH_HAL_SOURCE}/.build")
# The Python runner's model: the default name of the project directory and
# the first missing artifact of the build it validates.
esp_fails(artifact-validation "Missing build artifact: "
  esp artifacts --root "${JH_HAL_SOURCE}" --project "${esp_project}")
slashed(missing "${stderr}")
contains("${missing}" "/esp-idf/esp32s3/waveshare-esp32-s3-zero/esp_project.elf"
  "esp artifacts of a missing build")
file(REMOVE_RECURSE "${esp_project}")

set(sbom "${JH_WORK}/generated/sbom.json")
set(sbom_args sbom --root "${JH_HAL_SOURCE}" --output "${sbom}")
invoke(0 ${sbom_args} --json)
status(HAL_OK)
file(SHA256 "${JH_HAL_SOURCE}/security/sbom.cdx.json" tracked_sbom)
file(SHA256 "${sbom}" generated_sbom)
if(NOT tracked_sbom STREQUAL generated_sbom)
  message(FATAL_ERROR "native SBOM differs from the tracked inventory")
endif()
invoke(0 ${sbom_args} --check)
file(WRITE "${sbom}" "{}\n")
invoke(1 ${sbom_args} --check)
file(READ "${sbom}" stale_sbom)
if(NOT stale_sbom STREQUAL "{}\n")
  message(FATAL_ERROR "SBOM check rewrote the stale output")
endif()
file(REMOVE "${sbom}")
invoke(1 ${sbom_args} --check)
if(EXISTS "${sbom}")
  message(FATAL_ERROR "SBOM check wrote the missing output")
endif()
# Each inventory the generator must reject, with the rule it names.
file(READ "${JH_HAL_SOURCE}/security/third_party.json" inventory)
set(invalid "${JH_WORK}/invalid_inventory.json")
# The inventory stays out of ARGN: its notes hold semicolons.
function(sbom_rejects message action)
  string(JSON invalid_inventory ${action} "${inventory}" ${ARGN})
  file(WRITE "${invalid}" "${invalid_inventory}")
  invoke(1 ${sbom_args} --inventory "${invalid}")
  contains("${stderr}" "${message}" "SBOM inventory validation")
endfunction()
string(JSON sbom_count LENGTH "${inventory}" components)
math(EXPR sbom_last "${sbom_count} - 1")
foreach(index RANGE ${sbom_last})
  string(JSON name GET "${inventory}" components ${index} name)
  if(name STREQUAL "cJSON")
    set(cjson ${index})
  elseif(name STREQUAL "Raspberry Pi Pico SDK")
    set(pico_sdk ${index})
  endif()
endforeach()
file(STRINGS "${JH_HAL_SOURCE}/third_party/cjson_version.conf" cjson_ref
  REGEX "^CJSON_REF=")
string(REPLACE "CJSON_REF=" "" cjson_ref "${cjson_ref}")
sbom_rejects("must be derived from its pin"
  SET components 0 commit "\"0000000000000000000000000000000000000000\"")
sbom_rejects("names undefined pin field PICO_SDK_NO_SUCH_KEY"
  SET components ${pico_sdk} version "\"{PICO_SDK_NO_SUCH_KEY}\"")
sbom_rejects("uses a {KEY} placeholder without a pin"
  REMOVE components ${pico_sdk} pin)
sbom_rejects("third_party/missing_version.conf" SET
  components ${pico_sdk} pin "{\"file\":\"third_party/missing_version.conf\"}")
sbom_rejects("project requires a nonempty repository"
  REMOVE project repository)
sbom_rejects("SBOM component has no name"
  SET components ${cjson} name "\"\"")
sbom_rejects("cJSON is pinned to its release"
  SET components ${cjson} release commit "\"${cjson_ref}\"")
sbom_rejects("cJSON release has no exact commit"
  SET components ${cjson} release commit "\"c859b25\"")
sbom_rejects("cJSON release needs a version"
  SET components ${cjson} release version "\"\"")
sbom_rejects("cJSON release needs a GitHub purl"
  SET components ${cjson} purl "\"pkg:generic/cjson@{CJSON_VERSION}\"")

set(cpd "${JH_WORK}/duplicate report.xml")
file(WRITE "${cpd}" [=[<?xml version="1.0"?>
<p:pmd-cpd xmlns:p="https://pmd.github.io/schema/cpd-report">
  <file path="src/a&amp;b.c" totalNumberOfTokens="120"/>
  <file path="src/c.c" totalNumberOfTokens="140"/>
  <duplication tokens="100" lines="7">
    <file path="src/a&amp;b.c" line="2" begintoken="1" endtoken="100"/>
    <file path="src/c.c" line="3" begintoken="10" endtoken="109"/>
    <codefragment><![CDATA[int f(void) { return 1; }]]></codefragment>
  </duplication>
</p:pmd-cpd>
]=])
invoke(0 cpd inspect --root "${JH_HAL_SOURCE}" --file "${cpd}" --json)
status(HAL_OK)
string(JSON occurrence GET "${stdout}" groups 0 occurrences 0 path)
if(NOT occurrence STREQUAL "src/a&b.c")
  message(FATAL_ERROR "CPD failed to decode and locate the first occurrence: ${stdout}")
endif()
string(JSON group_tokens GET "${stdout}" groups 0 tokens)
string(JSON file_tokens GET "${stdout}" files 1 tokens)
string(JSON begin_token GET "${stdout}" groups 0 occurrences 1 beginToken)
string(JSON end_token GET "${stdout}" groups 0 occurrences 1 endToken)
if(NOT "${group_tokens}:${file_tokens}:${begin_token}:${end_token}" STREQUAL "100:140:10:109")
  message(FATAL_ERROR "CPD lost token counts or ranges: ${stdout}")
endif()
file(APPEND "${cpd}" "extra text")
invoke(2 cpd inspect --root "${JH_HAL_SOURCE}" --file "${cpd}" --json)
status(HAL_ECONFIG)
file(WRITE "${cpd}" "<pmd-cpd bogus=/>")
invoke(2 cpd inspect --root "${JH_HAL_SOURCE}" --file "${cpd}" --json)
status(HAL_ECONFIG)

set(cpd_repo "${JH_WORK}/CPD policy")
file(MAKE_DIRECTORY "${cpd_repo}/config/tooling")
file(READ "${JH_HAL_SOURCE}/config/tooling/cpd.json" cpd_policy)
string(JSON cpd_policy SET "${cpd_policy}" minimumTokens cpp 109)
string(JSON cpd_policy SET "${cpd_policy}" minimumTokens python 53)
string(JSON cpd_policy SET "${cpd_policy}" excludedPathParts 1 "\"cache\"")
file(WRITE "${cpd_repo}/config/tooling/cpd.json" "${cpd_policy}")
set(cpd_production "src/public.C;tools/jh/cli.c;tools/quality/triage.c")
set(cpd_tests "examples/example.cpp;tests/test.c;tools/jh/tests/cli_test.c")
set(cpd_scripts "scripts/tool.py;tests/host.py;vscode/runtime/serial.py")
set(cpd_ignored
  "src/.build/generated.c;src/cache/different.c;src/hal/generated/hal.c;src/utils/unity.c;tests/hardware/on_device.c;scripts/not_python.c")
foreach(source IN LISTS cpd_production cpd_tests cpd_scripts cpd_ignored)
  file(WRITE "${cpd_repo}/${source}" "\n")
endforeach()
if(UNIX)
  file(WRITE "${JH_WORK}/external.c" "\n")
  file(CREATE_LINK "${JH_WORK}/external.c" "${cpd_repo}/src/external.c" SYMBOLIC)
  set(cpd_root "${JH_WORK}/CPD alias")
  file(CREATE_LINK "${cpd_repo}" "${cpd_root}" SYMBOLIC)
else()
  set(cpd_root "${cpd_repo}")
endif()
set(cpd_output "${JH_WORK}/CPD output")
set(cpd_args --root "${cpd_root}" --tool "${JH_TEST_PMD}" --output "${cpd_output}")
invoke(0 cpd gate ${cpd_args})
foreach(scope IN ITEMS production tests_examples scripts_python)
  if(scope STREQUAL "production")
    set(sources "${cpd_production}")
  elseif(scope STREQUAL "tests_examples")
    set(sources "${cpd_tests}")
  else()
    set(sources "${cpd_scripts}")
  endif()
  set(expected "")
  foreach(source IN LISTS sources)
    string(APPEND expected "${cpd_repo}/${source}\n")
  endforeach()
  file(READ "${cpd_output}/${scope}_sources.txt" selected)
  string(REPLACE "\\" "/" selected "${selected}")
  if(NOT selected STREQUAL expected)
    message(FATAL_ERROR "Wrong CPD ${scope} sources: ${selected}")
  endif()
endforeach()
function(cpd_thresholds cpp)
  foreach(scope IN ITEMS production tests_examples)
    file(READ "${cpd_output}/${scope}_cpd.xml" report)
    contains("${report}" "<!-- cpp ${cpp} -->" "${scope} CPD threshold")
  endforeach()
  file(READ "${cpd_output}/scripts_python_cpd.xml" report)
  contains("${report}" "<!-- python 53 -->" "Python CPD threshold")
endfunction()
cpd_thresholds(109)
invoke(0 cpd gate ${cpd_args} --minimum-tokens 117)
cpd_thresholds(117)
set(ENV{JH_TEST_OMIT_CPD_REPORT} 1)
invoke(2 cpd gate ${cpd_args})
contains("${stderr}" "PMD did not produce its XML report" "missing CPD report")
unset(ENV{JH_TEST_OMIT_CPD_REPORT})
# The fixture reports the first two sources of a list as duplicates, under
# the absolute paths of the list: every group blocks the gate, and scan and
# inspect name the sources relative to the resolved root.
set(ENV{JH_TEST_CPD_DUPLICATE} 1)
invoke(1 cpd gate ${cpd_args})
contains("${stderr}" "CPD gate failed with 3 duplicate group(s)" "blocking CPD groups")
contains("${stdout}" "120 tokens: scripts/tool.py:1 <-> tests/host.py:2" "Python CPD group report")
contains("${stdout}" "120 tokens: src/public.C:1 <-> tools/jh/cli.c:2" "CPD group report")
set(cpd_scan "${JH_WORK}/CPD scan.xml")
invoke(0 cpd scan --root "${cpd_root}" --tool "${JH_TEST_PMD}" --language cpp
  --file "${cpd_output}/production_sources.txt" --output "${cpd_scan}" --json)
unset(ENV{JH_TEST_CPD_DUPLICATE})
foreach(command IN ITEMS scan inspect)
  if(command STREQUAL "inspect")
    invoke(0 cpd inspect --root "${cpd_root}" --file "${cpd_scan}" --json)
  endif()
  string(JSON cpd_groups LENGTH "${stdout}" groups)
  string(JSON first GET "${stdout}" groups 0 occurrences 0 path)
  string(JSON second GET "${stdout}" groups 0 occurrences 1 path)
  if(NOT "${cpd_groups}:${first}:${second}" STREQUAL "1:src/public.C:tools/jh/cli.c")
    message(FATAL_ERROR "cpd ${command} lost the group or its relative paths: ${stdout}")
  endif()
endforeach()
if(UNIX)
  file(REMOVE "${cpd_root}" "${cpd_repo}/src/external.c")
endif()

# The Git hooks name the text file they cannot read.
set(hook_text "${JH_WORK}/hook message.txt")
invoke(3 repository check-message --file "${hook_text}")
slashed(hook_error "${stderr}")
contains("${hook_error}" "cannot open hook text file ${hook_text}" "missing hook text")
if(UNIX)
  execute_process(COMMAND id -u OUTPUT_VARIABLE hook_uid OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(NOT hook_uid STREQUAL "0")
    file(WRITE "${hook_text}" "text \n")
    file(CHMOD "${hook_text}" PERMISSIONS OWNER_WRITE)
    invoke(3 repository normalize --file "${hook_text}")
    contains("${stderr}" "cannot read hook text file ${hook_text}" "unreadable hook text")
    # file(CHMOD) cannot see a file it cannot read.
    execute_process(COMMAND chmod u+r "${hook_text}" COMMAND_ERROR_IS_FATAL ANY)
    file(REMOVE "${hook_text}")
  endif()
endif()

# gate run starts each stage through the real entry script, also when the
# checkout is reached through a link; the worker check of runalltests.sh
# compares JH_EXECUTABLE_ROOT with that script's directory.
if(UNIX)
  set(gate_real "${JH_WORK}/gate checkout")
  set(gate_link "${JH_WORK}/gate link")
  file(REMOVE_RECURSE "${gate_real}" "${gate_link}")
  file(WRITE "${gate_real}/runalltests.sh" [=[
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
[[ "${JH_EXECUTABLE_ROOT:-}" -ef "${SCRIPT_DIR}" ]] || exit 7
printf '%s|%s|%s\n' "${BASH_SOURCE[0]}" "$(pwd -P)" "$*" >> "${SCRIPT_DIR}/calls.txt"
[[ "$2" != beta ]]
]=])
  file(CREATE_LINK "gate checkout" "${gate_link}" SYMBOLIC)
  file(REAL_PATH "${gate_real}" gate_resolved)
  set(ENV{JH_EXECUTABLE_ROOT} "${gate_link}")
  invoke(0 gate run --root "${gate_link}" --entry "${gate_link}/runalltests.sh" --tool bash
    --jobs 3 --output "${gate_real}/times.tsv" --stage alpha)
  contains("${stdout}" "ALL STAGES PASSED" "gate stages")
  file(READ "${gate_real}/calls.txt" gate_calls)
  if(NOT gate_calls STREQUAL "${gate_resolved}/runalltests.sh|${gate_resolved}|--run-stage alpha --jobs 3\n")
    message(FATAL_ERROR "gate run did not start the resolved entry in the checkout: ${gate_calls}")
  endif()
  file(READ "${gate_real}/times.tsv" gate_times)
  if(NOT gate_times MATCHES "^stage\tseconds\nalpha\t[0-9]+\n$")
    message(FATAL_ERROR "gate run stage times: ${gate_times}")
  endif()
  invoke(1 gate run --root "${gate_link}" --entry "${gate_link}/runalltests.sh" --tool bash
    --output "${gate_real}/times.tsv" --stage alpha --stage beta --stage gamma)
  contains("${stderr}" "quality gate stage failed: beta" "failed gate stage")
  if(stdout MATCHES "gamma|ALL STAGES PASSED")
    message(FATAL_ERROR "gate run continued after a failed stage: ${stdout}")
  endif()
  unset(ENV{JH_EXECUTABLE_ROOT})
  invoke(1 gate run --root "${gate_link}" --entry "${gate_link}/runalltests.sh" --tool bash
    --output "${gate_real}/times.tsv" --stage alpha)
  contains("${stderr}" "quality gate stage failed: alpha" "gate worker outside the entry point")
  file(REMOVE "${gate_link}")
  file(REMOVE_RECURSE "${gate_real}")
endif()

if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
  execute_process(COMMAND id -u OUTPUT_VARIABLE uid OUTPUT_STRIP_TRAILING_WHITESPACE)
  set(firewall_bin "${JH_WORK}/firewall-bin")
  file(MAKE_DIRECTORY "${firewall_bin}")
  foreach(tool IN ITEMS env yes tr head sleep bash dirname mktemp rm ln)
    find_program(firewall_${tool} NAMES ${tool} REQUIRED)
    file(CREATE_LINK "${firewall_${tool}}" "${firewall_bin}/${tool}" SYMBOLIC)
  endforeach()
  file(WRITE "${firewall_bin}/ip" [=[#!/bin/sh
printf 'default proto static\n    nexthop via 192.168.22.1 dev fixture0\n'
]=])
  file(WRITE "${firewall_bin}/iptables" "#!/bin/sh\nexit 0\n")
  file(WRITE "${firewall_bin}/sudo" [=[#!/bin/sh
if [ "$1" != "-n" ] || [ "$2" != "--" ]; then
    printf 'interactive sudo invoked\n' > "$JH_TEST_SUDO_LOG"
    exit 97
fi
shift 2
if [ "$JH_TEST_SUDO_READY" != 1 ]; then
    exit 1
fi
[ "$1" != true ] || exit 0
exec "$@"
]=])
  file(CHMOD "${firewall_bin}/ip" "${firewall_bin}/iptables" "${firewall_bin}/sudo"
    PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  set(saved_path "$ENV{PATH}")
  set(ENV{PATH} "${firewall_bin}")
  set(ENV{JH_TEST_SUDO_LOG} "${JH_WORK}/interactive-sudo")
  set(ENV{JH_TEST_SUDO_READY} 1)
  set(ENV{JH_TEST_FIREWALL_RULES} "${JH_WORK}/firewall-rules")
  # Run the same launcher as runmefirst.sh, isolating the bootstrap and all
  # firewall utilities so this test always uses the binary under test.
  set(saved_bootstrap "$ENV{JH_BOOTSTRAP_CMAKE}")
  file(WRITE "${firewall_bin}/bootstrap" [=[#!/bin/sh
for arg in "$@"; do
  case "$arg" in
    -DJH_RESULT_FILE=*) printf '%s\n' "$JH_TEST_BINARY" > "${arg#*=}" && exit 0 ;;
  esac
done
exit 1
]=])
  file(CHMOD "${firewall_bin}/bootstrap" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  set(ENV{JH_BOOTSTRAP_CMAKE} "${firewall_bin}/bootstrap")
  set(ENV{JH_TEST_BINARY} "${JH}")
  set(firewall_args ota firewall --interface fixture0 --network 192.168.22.0/24)
  invoke(0 ${firewall_args} --dry-run)
  contains("${stdout}" "package:   iptables-persistent" "firewall package consent")
  contains("${stdout}" "/etc/iptables/rules.v4" "firewall storage consent")
  contains("${stdout}" "netfilter-persistent.service" "firewall boot consent")
  file(WRITE "${firewall_bin}/ss" [=[#!/bin/sh
[ "$2" != -lun ] || printf 'UNCONN 0 0 0.0.0.0:8266 0.0.0.0:*\n'
]=])
  file(CHMOD "${firewall_bin}/ss" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  invoke(1 ${firewall_args} --dry-run --json)
  status(HAL_ECONFIG)
  contains("${stdout}" "an OTA port is already in use" "occupied OTA port")
  file(REMOVE "${firewall_bin}/ss")
  invoke(0 ota firewall --network 192.168.22.0/24 --dry-run --json)
  status(HAL_OK)
  string(JSON firewall_if GET "${stdout}" interface)
  if(NOT firewall_if STREQUAL "fixture0")
    message(FATAL_ERROR "The firewall did not use the interface from the default nexthop")
  endif()
  invoke(1 ota firewall --interface fixture0 --network 203.0.113.0/24 --dry-run --json)
  status(HAL_ECONFIG)
  file(WRITE "${firewall_bin}/ufw" [=[#!/bin/sh
[ "$1" != status ] || printf 'Status: active\n'
]=])
  file(CHMOD "${firewall_bin}/ufw" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  invoke(0 ${firewall_args} --dry-run --json)
  status(HAL_OK)
  string(JSON firewall_backend GET "${stdout}" backend)
  if(NOT firewall_backend STREQUAL "ufw")
    message(FATAL_ERROR "The firewall did not choose active UFW")
  endif()
  file(REMOVE "${firewall_bin}/ufw")
  file(WRITE "${firewall_bin}/firewall-cmd" [=[#!/bin/sh
case "$*" in
    --state) printf 'running\n';;
    --get-zone-of-interface*) printf 'public\n';;
    *--query-rich-rule*) exit 1;;
    --permanent*) printf '%s\n' "$*" >> "$JH_TEST_FIREWALL_RULES";;
    *) printf 'Error: INVALID_RULE\n' >&2; exit 13;;
esac
]=])
  file(CHMOD "${firewall_bin}/firewall-cmd" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  invoke(0 ${firewall_args} --dry-run --json)
  status(HAL_OK)
  string(JSON firewall_backend GET "${stdout}" backend)
  if(NOT firewall_backend STREQUAL "firewalld")
    message(FATAL_ERROR "The firewall did not choose active firewalld")
  endif()
  # A failed runtime rule removes the permanent rule added for it; the
  # diagnostic carries the tool's message without its line break.
  invoke(1 ${firewall_args} --yes --json)
  status(HAL_EIO)
  string(JSON firewall_message GET "${stdout}" message)
  if(NOT firewall_message STREQUAL "cannot add runtime firewalld rule: Error: INVALID_RULE")
    message(FATAL_ERROR "Unexpected firewalld diagnostic: '${firewall_message}'")
  endif()
  file(READ "$ENV{JH_TEST_FIREWALL_RULES}" rule_calls)
  foreach(action IN ITEMS add remove)
    contains("${rule_calls}" "--permanent --zone public --${action}-rich-rule rule \
family=\"ipv4\" source address=\"192.168.22.0/24\" port port=\"8266\" protocol=\"tcp\" accept"
      "firewalld install and rollback")
  endforeach()
  file(REMOVE "$ENV{JH_TEST_FIREWALL_RULES}" "${firewall_bin}/firewall-cmd")
  if(NOT uid STREQUAL "0")
    set(ENV{JH_TEST_SUDO_READY} 0)
    foreach(flag IN ITEMS --check --yes)
      invoke(2 ${firewall_args} ${flag})
      contains("${stderr}" "sudo -v" "uncached noninteractive sudo guidance")
    endforeach()
    file(WRITE "${JH_WORK}/firewall-answer" "y\n")
    execute_process(COMMAND "${JH}" ${firewall_args}
      WORKING_DIRECTORY "${JH_WORK}/cwd" INPUT_FILE "${JH_WORK}/firewall-answer"
      RESULT_VARIABLE code OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr TIMEOUT 5)
    if(NOT code STREQUAL "2" OR EXISTS "$ENV{JH_TEST_SUDO_LOG}" OR
       stdout MATCHES "\\[y/N\\]")
      message(FATAL_ERROR "Firewall consent did not avoid interactive sudo: ${code}\n${stderr}")
    endif()
    contains("${stdout}" "iptables-persistent" "package consent before confirmation")
    contains("${stderr}" "sudo -v" "uncached sudo guidance before confirmation")
    execute_process(COMMAND "${JH_HAL_SOURCE}/scripts/jh" ${firewall_args} --yes
      WORKING_DIRECTORY "${JH_WORK}/cwd" RESULT_VARIABLE code
      OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr TIMEOUT 20)
    if(NOT code STREQUAL "2")
      message(FATAL_ERROR "The OTA launcher did not propagate the native exit status: ${code}\n${stderr}")
    endif()
    contains("${stderr}" "sudo -v" "uncached sudo guidance through the OTA launcher")
  endif()
  set(ENV{JH_TEST_SUDO_READY} 1)
  file(WRITE "${JH_WORK}/firewall-answer" "yes                                                                 no\n")
  execute_process(COMMAND "${JH}" ${firewall_args}
    WORKING_DIRECTORY "${JH_WORK}/cwd" INPUT_FILE "${JH_WORK}/firewall-answer"
    RESULT_VARIABLE code OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr TIMEOUT 20)
  if(NOT code STREQUAL "0" OR EXISTS "${JH_WORK}/firewall-rules")
    message(FATAL_ERROR "The firewall accepted a truncated response: ${code}\n${stderr}")
  endif()
  # 17 MiB of two-byte characters after one byte on stdout alone (an error
  # stream would become the diagnostic): the 16 KiB diagnostic prefix ends
  # inside a character, which the cut must drop.
  file(WRITE "${firewall_bin}/apt-get" [=[#!/bin/sh
[ "$1" != update ] || exit 0
printf x
yes ą 2>/dev/null | tr -d '\n' 2>/dev/null | head -c 17825792
printf 'completed\n' > "$JH_TEST_APT_RESULT"
exit 42
]=])
  file(CHMOD "${firewall_bin}/apt-get" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  set(ENV{JH_TEST_APT_RESULT} "${JH_WORK}/apt-result")
  invoke(1 ${firewall_args} --yes --json)
  status(HAL_EIO)
  string(JSON package_message GET "${stdout}" message)
  string(LENGTH "${package_message}" package_length)
  if(NOT package_message MATCHES "^cannot install iptables persistence: x(ą)+$" OR
     NOT package_length EQUAL 16420)
    message(FATAL_ERROR "The package diagnostic is not the whole-character prefix: ${package_length} bytes")
  endif()
  string(LENGTH "${stderr}" package_diagnostic)
  if(NOT EXISTS "$ENV{JH_TEST_APT_RESULT}" OR package_diagnostic GREATER 18000)
    message(FATAL_ERROR "Package output aborted apt-get or escaped the diagnostic limit")
  endif()
  # A terminal interrupts the process group. A calling script can also
  # interrupt just the launcher. In either case jh must wait for apt-get.
  file(WRITE "${firewall_bin}/apt-get" [=[#!/bin/sh
[ "$1" != update ] || exit 0
printf '%s' "$$" > "$JH_TEST_APT_STARTED"
sleep 1
printf 'completed\n' > "$JH_TEST_APT_RESULT"
]=])
  set(ENV{JH_TEST_APT_STARTED} "${JH_WORK}/apt-started")
  foreach(target IN ITEMS group launcher)
    file(REMOVE "$ENV{JH_TEST_APT_RESULT}" "$ENV{JH_TEST_APT_STARTED}")
    execute_process(COMMAND "${JH_INTERRUPT}" ${target} "$ENV{JH_TEST_APT_STARTED}"
        "${JH_HAL_SOURCE}/scripts/jh" ${firewall_args} --yes
      WORKING_DIRECTORY "${JH_WORK}/cwd" RESULT_VARIABLE code
      OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr TIMEOUT 60)
    if(NOT code STREQUAL "0" OR NOT EXISTS "$ENV{JH_TEST_APT_RESULT}")
      message(FATAL_ERROR "Ctrl+C (${target}) during apt-get: ${code}\n${stdout}\n${stderr}")
    endif()
  endforeach()
  set(ENV{JH_BOOTSTRAP_CMAKE} "${saved_bootstrap}")
  unset(ENV{JH_TEST_BINARY})
  unset(ENV{JH_TEST_APT_STARTED})
  unset(ENV{JH_TEST_APT_RESULT})
  file(REMOVE "${firewall_bin}/apt-get")
  foreach(program IN ITEMS netfilter-persistent iptables-save cat)
    file(WRITE "${firewall_bin}/${program}" "#!/bin/sh\nexit 1\n")
    file(CHMOD "${firewall_bin}/${program}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  endforeach()
  file(WRITE "${firewall_bin}/iptables" [=[#!/bin/sh
case "$3" in
    -C) exit 1;;
    -I|-D) printf '%s\n' "$*" >> "$JH_TEST_FIREWALL_RULES";;
esac
case "$3 $*" in
    '-I '*'-p udp '*) exit 12;;
esac
exit 0
]=])
  invoke(1 ${firewall_args} --yes --json)
  status(HAL_EIO)
  file(READ "${JH_WORK}/firewall-rules" rule_calls)
  foreach(expected IN ITEMS "-I INPUT 1 -i fixture0 -s 192.168.22.0/24 -p tcp"
                            "-I INPUT 1 -i fixture0 -s 192.168.22.0/24 -p udp"
                            "-D INPUT -i fixture0 -s 192.168.22.0/24 -p tcp")
    contains("${rule_calls}" "${expected}" "iptables install/rollback")
  endforeach()
  if(rule_calls MATCHES "-D [^\n]+-p udp")
    message(FATAL_ERROR "Rollback deleted an iptables rule whose insertion failed")
  endif()
  include("${CMAKE_CURRENT_LIST_DIR}/check_firewall.cmake")
  set(ENV{PATH} "${saved_path}")
  unset(ENV{JH_TEST_SUDO_LOG})
  unset(ENV{JH_TEST_SUDO_READY})
  unset(ENV{JH_TEST_FIREWALL_RULES})
endif()

set(extension_root "${JH_WORK}/editor")
file(MAKE_DIRECTORY "${extension_root}/config/tooling")
file(WRITE "${extension_root}/config/tooling/vscode_extensions.json"
  [=[{"recommendations":["fixture.one","fixture.two","fixture.three"]}]=])
set(installed "${extension_root}/installed.txt")
file(WRITE "${installed}" "FIXTURE.ONE\n")
if(CMAKE_HOST_WIN32)
  set(code_tool "${extension_root}/code.cmd")
  # TYPE expects native separators. Use the path derived by cmd.exe.
  file(WRITE "${code_tool}" [=[@echo off
if "%1"=="--list-extensions" (
  if not exist "%~dp0installed.txt" exit 1
  type "%~dp0installed.txt"
  if errorlevel 1 exit 1
  exit 0
)
if "%1"=="--install-extension" (
  >>"%~dp0installed.txt" echo %2
  if errorlevel 1 exit 1
  exit 0
)
exit 2
]=])
else()
  set(ENV{JH_TEST_INSTALLED_EXTENSIONS} "${installed}")
  set(code_tool "${extension_root}/code")
  file(WRITE "${code_tool}" [=[#!/bin/sh
case "$1" in
    --list-extensions) cat "$JH_TEST_INSTALLED_EXTENSIONS";;
    --install-extension) printf '%s\n' "$2" >> "$JH_TEST_INSTALLED_EXTENSIONS";;
    *) exit 2;;
esac
]=])
  file(CHMOD "${code_tool}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
endif()
set(extensions ide extensions --root "${extension_root}" --code "${code_tool}")
invoke(1 ${extensions})
contains("${stdout}" "  fixture.two" "missing second extension")
contains("${stdout}" "  fixture.three" "missing third extension")
lacks("${stdout}" "  fixture.one" "first extension is already installed")
file(WRITE "${extension_root}/answer" "n\n")
execute_process(COMMAND "${JH}" ${extensions} --install
  WORKING_DIRECTORY "${JH_WORK}/cwd" INPUT_FILE "${extension_root}/answer"
  RESULT_VARIABLE code OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
file(READ "${installed}" listed)
if(NOT code STREQUAL "1" OR NOT listed STREQUAL "FIXTURE.ONE\n")
  message(FATAL_ERROR "Extension check or refusal changed the profile: ${code}\n${stdout}\n${stderr}")
endif()
invoke(0 ${extensions} --install --yes)
invoke(0 ${extensions})
file(READ "${installed}" listed)
if(NOT listed STREQUAL "FIXTURE.ONE\nfixture.two\nfixture.three\n")
  message(FATAL_ERROR "The extension installer wrote unexpected entries: ${listed}")
endif()
# Without --code jh finds code on PATH, on Windows the code.cmd of VS Code.
set(ide_saved_path "$ENV{PATH}")
set(ide_saved_code "$ENV{JH_VSCODE_CODE}")
unset(ENV{JH_VSCODE_CODE})
if(CMAKE_HOST_WIN32)
  set(other_editor "${JH_WORK}/other editor")
  file(MAKE_DIRECTORY "${other_editor}")
  file(COPY_FILE "${JH}" "${other_editor}/code.exe")
  set(ENV{PATH} "${extension_root};${other_editor};${ide_saved_path}")
else()
  set(ENV{PATH} "${extension_root}:${ide_saved_path}")
endif()
invoke(0 ide extensions --root "${extension_root}")
contains("${stdout}" "All recommended VS Code extensions are installed."
  "code found on PATH")
set(ENV{PATH} "${ide_saved_path}")
set(ENV{JH_VSCODE_CODE} "${ide_saved_code}")
file(REMOVE "${installed}")
invoke(1 ${extensions})
contains("${stderr}" "code --list-extensions failed" "unreadable extension fixture")
unset(ENV{JH_TEST_INSTALLED_EXTENSIONS})

set(ide "${JH_WORK}/IDE workspace")
file(MAKE_DIRECTORY "${ide}/.vscode")
file(COPY "${JH_HAL_SOURCE}/examples/13_adc/device_tree.json"
  "${JH_HAL_SOURCE}/examples/13_adc/hal_project_config.h" DESTINATION "${ide}")
file(WRITE "${ide}/.vscode/jaszczurhal.project.json" [=[{"assembly":"pico","targetProfiles":{
  "rp2040":{"artifacts":{"compileCommands":"${buildDir}/compile_commands_patched.json"}}}}]=])
file(WRITE "${ide}/.vscode/tasks.json" [=[{"inputs":[{"id":"user"}],"tasks":[
  {"label":"Project: Upload (UF2 / BOOTSEL)"},
  {"label":"User task","command":"${config:jaszczurhal.vscodeEntry}"}
]}]=])
file(WRITE "${ide}/.vscode/settings.json" [=[{// A legal VS Code comment.
  "custom.setting": true,
  "jaszczurhal.upload\u0050ort": "COM17", // Device selection.
  /* Keep the exclusion and its comment. */
  "search.exclude": {"**/notes": true, /* local filter */ "**/.build": false},
  "files.exclude": {"first-only": true /* shadowed but preserved */},
  "files.exclude": {"**/.build": true, /* keep sibling */ "**/private": true},
  "jaszczurhal.root": "old"
}]=])
file(WRITE "${ide}/.vscode/launch.json" [=[{"configurations":[{"name":"User debugger"}]}]=])
set(ide_args --root "${JH_HAL_SOURCE}" --project "${ide}")
# Folder-open sync must leave unrelated settings, tasks and debuggers alone,
# including extra fields on the picker itself. Validate both files before
# changing them or removing a stale local board selection.
set(picker_cli ide sync-board-picker ${ide_args})
set(picker_state "${ide}/.vscode/jaszczurhal.local.json")
set(picker_tasks "${ide}/.vscode/tasks.json")
set(picker_launch "${ide}/.vscode/launch.json")
file(READ "${picker_tasks}" original_tasks)
file(READ "${picker_launch}" original_launch)
file(SHA256 "${ide}/.vscode/settings.json" original_settings_hash)
file(WRITE "${picker_state}" [=[{"target":"rp2040","board":"picow","uploadPort":"COM17","assembly":"picow"}]=])
file(WRITE "${picker_tasks}" [=[{"inputs":[{"id":"user"},{"id":"boardSelection","custom":"picker"}],
  "tasks":[{"label":"User task"},{"label":"Project: Sync board picker","custom":true},
           {"label":"Project: Build (Debug) obsolete"}],"extension":{"value":3}}]=])
file(SHA256 "${picker_tasks}" unsynced)
file(WRITE "${picker_launch}" [=[{"configurations":{}}]=])
invoke(3 ${picker_cli})
file(SHA256 "${picker_tasks}" after_error)
file(READ "${picker_state}" local_selection)
if(NOT unsynced STREQUAL after_error)
  message(FATAL_ERROR "a rejected picker sync changed the project")
endif()
json_equals("${local_selection}" [=[{"target":"rp2040","board":"picow","uploadPort":"COM17","assembly":"picow"}]=]
  "board path survives failed sync")
file(WRITE "${picker_launch}" "${original_launch}")
invoke(0 ${picker_cli} --json)
status(HAL_OK)
string(JSON picker_command GET "${stdout}" command)
string(JSON picker_files LENGTH "${stdout}" files)
if(NOT picker_command STREQUAL "ide.sync-board-picker" OR NOT picker_files EQUAL 2)
  message(FATAL_ERROR "expected the picker command and only its two files")
endif()
json_equals("${stdout}" "2" "picker updates both files" changed)
contains("${stderr}" "target=rp2040 board=picow" "removed local board path")
lacks("${stderr}" "updated: " "picker lists written files only with --verbose")
file(READ "${picker_tasks}" synced_tasks)
file(READ "${picker_launch}" synced_launch)
json_equals("${stdout}" "${synced_tasks}" "reported picker tasks" files tasks.json)
json_equals("${stdout}" "${synced_launch}" "reported debug profiles" files launch.json)
file(READ "${picker_state}" local_selection)
json_equals("${local_selection}" [=[{"uploadPort":"COM17","assembly":"picow"}]=] "keep local assembly and port")
json_equals("${synced_tasks}" [=[{"id":"user"}]=] "keep input position" inputs 0)
string(JSON input_custom GET "${synced_tasks}" inputs 1 custom)
string(JSON picker_default GET "${synced_tasks}" inputs 1 default)
string(JSON task_custom GET "${synced_tasks}" tasks 1 custom)
string(JSON run_on GET "${synced_tasks}" tasks 1 runOptions runOn)
if(NOT input_custom STREQUAL "picker" OR NOT picker_default STREQUAL "pico - rp2040/pico"
   OR NOT task_custom OR NOT run_on STREQUAL "folderOpen")
  message(FATAL_ERROR "picker lost extension fields, the manifest default or the folder-open task")
endif()
json_equals("${synced_tasks}" [=[{"label":"User task"}]=] "keep user's task" tasks 0)
json_equals("${synced_tasks}" "3" "keep top-level extension" extension value)
contains("${synced_launch}" "variants/SCAN/firmware.elf" "picker variant executable")
contains("${synced_launch}" "User debugger" "picker keeps user debugger")
file(SHA256 "${ide}/.vscode/settings.json" after_picker)
if(NOT original_settings_hash STREQUAL after_picker OR synced_tasks MATCHES "obsolete|Project: Upload")
  message(FATAL_ERROR "folder-open sync changed settings or installed unrelated tasks")
endif()
file(WRITE "${picker_state}" [=[{"board":"pico"}]=])
invoke(0 ${picker_cli} --verbose)
contains("${stdout}" "are current" "idempotent picker sync")
contains("${stdout}" "board=pico" "text output reports the removed board")
if(EXISTS "${picker_state}")
  message(FATAL_ERROR "an empty board-path state file was left behind")
endif()
invoke(0 ${picker_cli} --verbose --json)
status(HAL_OK)
json_equals("${stdout}" "0" "verbose JSON picker sync is idempotent" changed)
contains("${stderr}" "are current" "text summary stays outside the JSON result")
# --verbose names each written file, and only those: here launch.json.
file(WRITE "${picker_launch}" "${original_launch}")
invoke(0 ${picker_cli} --verbose)
slashed(picker_written "${stderr}")
contains("${picker_written}" "updated: " "verbose picker sync lists the written file")
contains("${picker_written}" "/IDE workspace/.vscode/launch.json"
  "verbose picker sync names launch.json")
lacks("${picker_written}" "tasks.json" "verbose picker sync skips the unchanged tasks")
file(READ "${picker_launch}" verbose_launch)
if(NOT verbose_launch STREQUAL synced_launch)
  message(FATAL_ERROR "verbose picker sync wrote different debug profiles")
endif()
foreach(duplicate IN ITEMS [=[{"inputs":[{"id":"boardSelection"},{"id":"boardSelection"}],"tasks":[]}]=]
    [=[{"tasks":[{"label":"Project: Sync board picker"},{"label":"Project: Sync board picker"}]}]=])
  file(WRITE "${picker_tasks}" "${duplicate}")
  invoke(3 ${picker_cli})
  contains("${stderr}" "duplicate" "reject ambiguous picker updates")
endforeach()
file(WRITE "${picker_tasks}" "${original_tasks}")
file(WRITE "${picker_launch}" "${original_launch}")
# A project with only ESP assemblies has no managed Cortex-Debug profile.
# The folder-open task must not manufacture a configurations field.
set(esp_picker "${JH_WORK}/ESP picker")
file(MAKE_DIRECTORY "${esp_picker}/.vscode")
file(WRITE "${esp_picker}/.vscode/tasks.json" [=[{"tasks":[]}]=])
file(WRITE "${esp_picker}/.vscode/jaszczurhal.project.json" [=[{"assembly":"esp32s3-zero"}]=])
file(READ "${JH_HAL_SOURCE}/examples/25_ota/device_tree.json" ota_tree)
string(JSON esp_tree REMOVE "${ota_tree}" assemblies picow)
string(JSON esp_tree REMOVE "${esp_tree}" assemblies pico2w)
file(WRITE "${esp_picker}/device_tree.json" "${esp_tree}")
file(COPY "${JH_HAL_SOURCE}/examples/25_ota/hal_project_config.h" DESTINATION "${esp_picker}")
invoke(0 ide sync-board-picker --root "${JH_HAL_SOURCE}" --project "${esp_picker}")
file(READ "${esp_picker}/.vscode/launch.json" esp_launch)
json_equals("${esp_launch}" [=[{"version":"0.2.0"}]=] "no empty debug entries for ESP")
invoke(1 ide vscode check ${ide_args})
invoke(0 ide vscode sync ${ide_args} --json)
status(HAL_OK)
contains("${stdout}" "Project: Refresh IntelliSense variant: SCAN" "native IntelliSense task")
contains("${stdout}" "variants/SCAN/firmware.elf" "native Cortex-Debug profile")
contains("${stdout}" "User task" "keep custom task")
contains("${stdout}" "User debugger" "keep custom debugger")
invoke(0 ide vscode check --project "${ide}")
file(READ "${ide}/.vscode/settings.json" ide_settings)
contains("${ide_settings}" "compile_commands_patched.json" "native compile database override")
contains("${ide_settings}" "custom.setting" "read custom settings from JSONC")
contains("${ide_settings}" [=["jaszczurhal.upload\u0050ort": "COM17", // Device selection.]=]
  "keep upload port, original spelling, and comment")
contains("${ide_settings}" "// A legal VS Code comment." "preserve top-level comment")
contains("${ide_settings}" [=["**/notes": true, /* local filter */ "**/.build": true]=]
  "update managed search exclusion while keeping sibling and comment")
contains("${ide_settings}" [=[/* keep sibling */ "**/private": true]=]
  "preserve sibling of a removed exclusion")
contains("${ide_settings}" [=["files.exclude": {"first-only": true /* shadowed but preserved */}]=]
  "preserve earlier duplicate object")
if(ide_settings MATCHES "\"files.exclude\"[^}]*\\*\\*/\\.build")
  message(FATAL_ERROR "Managed build entry was not removed from files.exclude")
endif()

file(WRITE "${ide}/.vscode/settings.json" [=[{
  "files.exclude": { /* keep this comment */ "**/.build": true }
}]=])
invoke(0 ide vscode sync ${ide_args})
invoke(0 ide vscode check ${ide_args})
file(READ "${ide}/.vscode/settings.json" ide_settings)
contains("${ide_settings}" [=["files.exclude": { /* keep this comment */]=]
  "keep comment inside emptied exclusion")

# A generated task with another command, or one this run no longer
# generates, is replaced or dropped instead of kept beside the generated one;
# tasks.json and launch.json keep their indentation.
file(WRITE "${ide}/.vscode/tasks.json" [=[{
    "tasks": [
        {"label": "Project: Check device tree", "command": "./my-check.sh"},
        {"label": "Project: Build (Debug) gone", "command": "true"}
    ]
}]=])
file(WRITE "${ide}/.vscode/launch.json" "{\n  \"configurations\": []\n}\n")
invoke(0 ide vscode sync ${ide_args})
file(READ "${ide}/.vscode/tasks.json" ide_tasks)
string(REGEX MATCHALL "\"Project: Check device tree\"" checks "${ide_tasks}")
list(LENGTH checks checks)
if(NOT checks EQUAL 1 OR ide_tasks MATCHES "my-check|Debug\\) gone")
  message(FATAL_ERROR "Sync kept a changed or stale generated task: ${ide_tasks}")
endif()
contains("${ide_tasks}" "\n    \"version\": \"2.0.0\"" "tasks.json indentation")
file(READ "${ide}/.vscode/launch.json" ide_launch)
contains("${ide_launch}" "\n  \"version\": \"0.2.0\"" "launch.json indentation")
# The result of sync --json holds every setting, however many.
set(many_settings "{\n")
foreach(index RANGE 79)
  string(APPEND many_settings "    \"fixture.key${index}\": ${index},\n")
endforeach()
file(WRITE "${ide}/.vscode/settings.json" "${many_settings}    \"fixture.last\": true\n}\n")
invoke(0 ide vscode sync ${ide_args} --json)
json_equals("${stdout}" "79" "sync result with many settings"
  files settings.json fixture.key79)
# A broken or missing project file is named, a parse error with its place.
file(WRITE "${ide}/.vscode/tasks.json" "{\n  \"tasks\": [\n    {broken\n")
invoke(2 ide vscode sync ${ide_args} --json)
status(HAL_EPROTO)
string(JSON ide_source GET "${stdout}" source)
contains("${ide_source}" "tasks.json" "source of a broken tasks.json")
json_equals("${stdout}" "3" "line of a broken tasks.json" line)
contains("${stderr}" "tasks.json:3:" "place of a broken tasks.json")
file(RENAME "${ide}/.vscode/jaszczurhal.project.json" "${ide}/manifest.json")
invoke(3 ide vscode sync ${ide_args} --json)
status(HAL_ENOENT)
string(JSON ide_command GET "${stdout}" command)
if(NOT ide_command STREQUAL "ide.vscode")
  message(FATAL_ERROR "A missing manifest lost the command: ${stdout}")
endif()
contains("${stderr}" "jaszczurhal.project.json" "missing manifest")
file(RENAME "${ide}/manifest.json" "${ide}/.vscode/jaszczurhal.project.json")

file(WRITE "${ide}/.vscode/tasks.json" "{broken")
file(WRITE "${ide}/.vscode/settings.json" "{broken")
invoke(0 ide vscode sync ${ide_args} --template-only --dry-run --json)
status(HAL_OK)
if(stdout MATCHES "User (task|debugger)|COM17")
  message(FATAL_ERROR "Template-only mode included existing editor data")
endif()

set(alias_hal "${JH_WORK}/IDE template checkout")
file(MAKE_DIRECTORY "${alias_hal}/vscode")
file(COPY "${JH_HAL_SOURCE}/boards" "${JH_HAL_SOURCE}/config"
  DESTINATION "${alias_hal}")
file(COPY "${JH_HAL_SOURCE}/vscode/examples" DESTINATION "${alias_hal}/vscode")
file(WRITE "${alias_hal}/config/tooling/vscode_task_aliases.json"
  [=[{"Old serial task":"Project: Serial Monitor"}]=])
file(WRITE "${ide}/.vscode/settings.json" "{}\n")
file(WRITE "${ide}/.vscode/tasks.json" [=[{"tasks":[
  {"label":"Old serial task"},
  {"label":"Local command","dependsOn":["Old serial task","Another task"]},
  {"label":"Another task","dependsOn":"Old serial task"},
  {"label":"Identified","dependsOn":[{"type":"shell","task":"Old serial task"}],
   "windows":{"dependsOn":"Old serial task"},"osx":{"dependsOn":["Old serial task"]}}
]}]=])
file(WRITE "${ide}/.vscode/launch.json" [=[{"configurations":[
  {"name":"My debugger","preLaunchTask":"Old serial task","postDebugTask":"Old serial task",
   "linux":{"preLaunchTask":"Old serial task"}}
],"compounds":[
  {"name":"My compound","configurations":["My debugger"],"preLaunchTask":"Old serial task"}
]}]=])
set(alias_args --root "${alias_hal}" --project "${ide}")
invoke(1 ide vscode check ${alias_args})
invoke(0 ide vscode sync ${alias_args} --json)
lacks("${stdout}" "Old serial task" "renamed task and all its references")
file(READ "${ide}/.vscode/tasks.json" renamed_tasks)
contains("${renamed_tasks}" "\"dependsOn\": \"Project: Serial Monitor\"" "scalar dependency")
file(READ "${ide}/.vscode/launch.json" renamed_launch)
contains("${renamed_launch}" "\"preLaunchTask\": \"Project: Serial Monitor\"" "launch reference")
contains("${renamed_launch}" "\"postDebugTask\": \"Project: Serial Monitor\"" "post-debug reference")
invoke(0 ide vscode check ${alias_args})
# An alias maps a label the template no longer has to one it has.
foreach(alias IN ITEMS [=[{"Project: Clean":"Project: Serial Monitor"}]=]
                       [=[{"Old serial task":"No such task"}]=])
  file(WRITE "${alias_hal}/config/tooling/vscode_task_aliases.json" "${alias}")
  invoke(1 ide vscode check ${alias_args})
  contains("${stderr}" "invalid VS Code task alias" "alias ${alias}")
endforeach()

set(ide_saved_jh "$ENV{JH_EXECUTABLE}")
set(ide_saved_jh_root "$ENV{JH_EXECUTABLE_ROOT}")
set(ENV{JH_EXECUTABLE} "${JH}")
set(ENV{JH_EXECUTABLE_ROOT} "")
set(fresh "${JH_WORK}/Fresh IDE project")
invoke(0 ide create-example --root "${JH_HAL_SOURCE}" --output "${fresh}")
invoke(0 ide vscode check --root "${JH_HAL_SOURCE}" --project "${fresh}")

# Native generation on a small checkout: after a task rename with its
# alias one generate leaves nothing for check, and check finds an example
# task the template does not generate.
set(dispatcher_hal "${JH_WORK}/Dispatcher checkout")
file(MAKE_DIRECTORY "${dispatcher_hal}/vscode" "${dispatcher_hal}/examples")
file(COPY "${JH_HAL_SOURCE}/config"
  "${JH_HAL_SOURCE}/boards" DESTINATION "${dispatcher_hal}"
  PATTERN "__pycache__" EXCLUDE)
file(COPY "${JH_HAL_SOURCE}/vscode/examples"
  DESTINATION "${dispatcher_hal}/vscode" PATTERN "__pycache__" EXCLUDE)
file(COPY "${JH_HAL_SOURCE}/examples/13_adc"
  "${JH_HAL_SOURCE}/examples/01_core_runtime"
  DESTINATION "${dispatcher_hal}/examples")
set(task_config "${dispatcher_hal}/config/tooling/vscode_project.json")
file(READ "${task_config}" task_source)
string(REPLACE [=["label": "Project: Config Dump"]=]
  [=["label": "Project: Config Dump (effective)"]=] renamed_source "${task_source}")
if(renamed_source STREQUAL task_source)
  message(FATAL_ERROR "The rename fixture no longer finds Project: Config Dump")
endif()
file(WRITE "${task_config}" "${renamed_source}")
file(WRITE "${dispatcher_hal}/config/tooling/vscode_task_aliases.json"
  [=[{"Project: Config Dump":"Project: Config Dump (effective)"}]=])
invoke(1 generate examples --root "${dispatcher_hal}" --check)
contains("${stderr}" "vscode/examples/tasks.json" "template drift before generate")
invoke(0 generate examples --root "${dispatcher_hal}" --write)
invoke(0 generate examples --root "${dispatcher_hal}" --check)
set(example_tasks "${dispatcher_hal}/examples/13_adc/.vscode/tasks.json")
file(READ "${example_tasks}" example_text)
contains("${example_text}" "Project: Config Dump (effective)" "renamed example task")
# Where jh would keep a task of the project: after the generated ones.
set(tasks_end "\n    ]\n}\n")
string(LENGTH "${example_text}" example_size)
string(LENGTH "${tasks_end}" end_size)
math(EXPR example_size "${example_size} - ${end_size}")
string(SUBSTRING "${example_text}" ${example_size} -1 actual_end)
string(SUBSTRING "${example_text}" 0 ${example_size} example_text)
if(NOT actual_end STREQUAL tasks_end)
  message(FATAL_ERROR "Unexpected end of ${example_tasks}")
endif()
file(WRITE "${example_tasks}" "${example_text},\n        {\n            \"label\": \"Foreign task\"\n        }${tasks_end}")
invoke(1 generate examples --root "${dispatcher_hal}" --check)
contains("${stderr}" "examples/13_adc/.vscode/tasks.json" "foreign example task")
# An argument error after the examples were read names no manifest.
invoke(2 example build --root "${JH_HAL_SOURCE}" --input-root
  "${dispatcher_hal}/examples" --target rp2040 --jobs 0 --json)
status(HAL_EINVAL)
lacks("${stdout}" "\"source\"" "source of an argument error")
# Two workers build both examples at once and report each of them once.
set(ENV{JH_EXECUTABLE} "${JH_TEST_COMPILE}")
invoke(0 example build --root "${dispatcher_hal}" --target rp2040 --jobs 4)
contains("${stdout}" "scheduler: 2 project worker(s), 2 compiler job(s) each" "two example workers")
contains("${stdout}" "built 4 configuration(s) from 2 example project(s) for rp2040" "built examples")
string(REGEX MATCHALL "pass [0-9a-z_]+@rp2040/pico " passed "${stdout}")
list(SORT passed)
if(NOT passed STREQUAL "pass 01_core_runtime@rp2040/pico ;pass 13_adc@rp2040/pico ")
  message(FATAL_ERROR "Expected one result of each example: ${stdout}")
endif()
file(REMOVE_RECURSE "${dispatcher_hal}/example-calls")
set(ENV{JH_TEST_FAIL_EXAMPLE} "13_adc")
invoke(1 example build --root "${dispatcher_hal}" --target rp2040 --jobs 2)
unset(ENV{JH_TEST_FAIL_EXAMPLE})
contains("${stdout}" "pass 01_core_runtime@rp2040/pico " "example next to a failing one")
contains("${stdout}" "fail 13_adc:SCAN@rp2040/pico " "failing example variant")
contains("${stderr}" "broken 13_adc" "log of the failing example")
if(UNIX)
  # An interrupt must end a compiler that ignores SIGINT and reap it before
  # the native scheduler returns. Use a disposable checkout for its log.
  set(hanging_jh "${JH_WORK}/hanging-jh")
  file(WRITE "${hanging_jh}" [=[#!/bin/sh
test "$1" = compile || exit 3
trap '' INT TERM
echo $$ > "$JH_TEST_HANG_LOG"
exec sleep 50
]=])
  file(CHMOD "${hanging_jh}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  file(WRITE "${JH_WORK}/interrupt.sh" [=[
set -eu
export JH_EXECUTABLE="$3" JH_EXECUTABLE_ROOT="" JH_TEST_HANG_LOG="$4"
rm -f -- "$JH_TEST_HANG_LOG"
"$1" example build --root "$2" --target rp2040 --jobs 1 &
parent=$!
trap 'kill -KILL "$parent" 2>/dev/null || true' EXIT
# Under Valgrind the runner takes far longer to start the child.
for i in {1..2400}; do
    test ! -s "$JH_TEST_HANG_LOG" || break
    sleep 0.05
done
if ! test -s "$JH_TEST_HANG_LOG"; then
    echo 'the example runner did not start the child' >&2
    exit 1
fi
child=$(cat "$JH_TEST_HANG_LOG")
kill -INT "$parent"
status=0
wait "$parent" || status=$?
trap - EXIT
if kill -0 "$child" 2>/dev/null; then
    kill -KILL "$child"
    echo 'interrupt left the child running' >&2
    exit 1
fi
test "$status" = 130
]=])
  execute_process(COMMAND bash "${JH_WORK}/interrupt.sh"
      "${JH}" "${dispatcher_hal}" "${hanging_jh}" "${JH_WORK}/hanging-jh.log"
    RESULT_VARIABLE interrupted ERROR_VARIABLE diagnostic TIMEOUT 240)
  if(NOT interrupted STREQUAL "0")
    message(FATAL_ERROR "The example runner did not stop a hanging child: ${diagnostic}")
  endif()
endif()
set(ENV{JH_EXECUTABLE} "${ide_saved_jh}")
set(ENV{JH_EXECUTABLE_ROOT} "${ide_saved_jh_root}")

message(STATUS "jh CLI: PASS")
