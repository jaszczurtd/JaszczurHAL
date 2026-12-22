cmake_minimum_required(VERSION 3.22)
# Check ESP32 builds, failure reporting and artifact publication without
# starting either a gate stage or a firmware build.
if(NOT JH_ROOT)
    message(FATAL_ERROR "JH_ROOT is required")
endif()
file(READ "${JH_ROOT}/.github/workflows/ci.yml" workflow)
file(READ "${JH_ROOT}/runalltests.sh" gate)
include("${CMAKE_CURRENT_LIST_DIR}/source_assertions.cmake")

function(require_text variable)
    foreach(fragment IN LISTS ARGN)
        string(FIND "${${variable}}" "${fragment}" at)
        if(at LESS 0)
            message(FATAL_ERROR "${variable} is missing '${fragment}'")
        endif()
    endforeach()
endfunction()

function(forbid_text variable fragment)
    string(FIND "${${variable}}" "${fragment}" at)
    if(NOT at LESS 0)
        message(FATAL_ERROR "${variable} contains unexpected '${fragment}'")
    endif()
endfunction()

function(check_order variable first second)
    require_text("${variable}" "${first}" "${second}")
    string(FIND "${${variable}}" "${first}" begin)
    string(FIND "${${variable}}" "${second}" end)
    if(NOT begin LESS end)
        message(FATAL_ERROR "${variable} must put '${first}' before '${second}'")
    endif()
endfunction()

# Work inside one job or step. A fragment in a later job must never satisfy
# an assertion about an earlier one. Shell functions use shell_function_body.
function(section out variable marker boundary)
    require_text("${variable}" "${marker}")
    string(FIND "${${variable}}" "${marker}" begin)
    string(LENGTH "${marker}" length)
    math(EXPR begin "${begin}+${length}")
    string(SUBSTRING "${${variable}}" ${begin} -1 rest)
    string(REGEX MATCH "${boundary}" next "${rest}")
    if(next)
        string(FIND "${rest}" "${next}" end)
        string(SUBSTRING "${rest}" 0 ${end} rest)
    endif()
    set(${out} "${rest}" PARENT_SCOPE)
endfunction()

function(require_build variable project target board)
    if(NOT "${${variable}}" MATCHES "(^|[^A-Za-z0-9_])esp build([^A-Za-z0-9_]|$)")
        message(FATAL_ERROR "${variable} does not use jh esp build")
    endif()
    if(NOT "${${variable}}" MATCHES "--target ${target}([ \t\r\n]|$)")
        message(FATAL_ERROR "${variable} does not select ${target}")
    endif()
    require_text("${variable}" --root --project "tests/fixtures/${project}"
        "--board ${board}" --clean)
    foreach(obsolete IN ITEMS build_esp_idf.py build_esp_idf_phase0.py --jobs)
        forbid_text("${variable}" "${obsolete}")
    endforeach()
endfunction()

set(job_end "\n  [a-z0-9-]+:\n")
set(step_end "\n      - (name|uses):")
section(windows workflow "\n  windows-tooling:\n" "${job_end}")
section(linux workflow "\n  test:\n" "${job_end}")
set(build_name "Build ESP32-S3 Phase 3 fixture with pinned ESP-IDF")
set(images_name "Upload ESP32-S3 Phase 3 build artifacts")
set(failure_name "Upload ESP32-S3 Phase 3 failure diagnostics")
set(phase3 ".build/gate/esp-idf/esp32s3-phase3")
set(gamepad ".build/gate/esp-idf/esp32-gamepad")
set(cache_inputs "hashFiles('third_party/esp_idf_version.conf', 'security/esp_idf_tools.json', 'tools/jh/src/jh_cli_esp_setup.c', 'tools/jh/src/jh_component_git.c', 'scripts/jh_components.cmake', 'scripts/jh_component_bootstrap.cmake', 'tools/jh/build/jh_esp_*.c', 'config/tooling/esp_idf_components.json')")

foreach(job IN ITEMS windows linux)
    require_text("${job}" "uses: actions/cache@v5" third_party/esp-idf "~/.espressif" "${cache_inputs}")
    forbid_text("${job}" "uses: actions/cache@v4")
    section(${job}_images "${job}" "      - name: ${images_name}\n" "${step_end}")
    require_text(${job}_images jh_esp_idf_artifacts.json build.log bootloader/bootloader.bin
        partition_table/partition-table.bin ota_data_initial.bin esp32s3_phase3.bin
        "if-no-files-found: error" "include-hidden-files: true")
    section(${job}_failure "${job}" "      - name: ${failure_name}\n" "${step_end}")
    require_text(${job}_failure "failure() && !cancelled() &&" "uses: actions/upload-artifact@v6"
        jh_esp_idf_failure.txt build.log generated/jaszczurhal/ CMakeCache.txt CMakeConfigureLog.yaml
        project_description.json compile_commands.json flasher_args.json sdkconfig
        "if-no-files-found: warn" "include-hidden-files: true")
endforeach()

# Windows invokes the native backend directly.
check_order(windows "      - name: ${build_name}\n" "      - name: ${failure_name}\n")
section(windows_build windows "      - name: ${build_name}\n" "${step_end}")
require_build(windows_build esp32s3_phase3 esp32s3 waveshare-esp32-s3-zero)
require_text(windows_build "id: esp32_phase3_build" "$buildExitCode = $LASTEXITCODE"
    jh_esp_idf_failure.txt "ESP-IDF failure diagnostic:" "Missing failure diagnostic:"
    "exit $buildExitCode" "$env:GITHUB_WORKSPACE")
check_order(windows_build "Get-Content -LiteralPath $buildLog -Tail 300"
    "Get-Content -LiteralPath $failureDiagnostic")
require_text(windows_failure "steps.esp32_phase3_build.outcome == 'failure'")

# Linux runs both configurations in the regular test job.
if(NOT linux MATCHES "[.]/runalltests[.]sh --stage ([^ \t\r\n]*,)?esp-idf([, \t\r\n]|$)")
    message(FATAL_ERROR "The Linux test job does not run the esp-idf gate stage")
endif()
require_text(linux_images "${phase3}/")
require_text(linux_failure "hashFiles('${phase3}/jh_esp_idf_failure.txt')")
section(gamepad_images linux "      - name: Upload ESP32 Classic gamepad build artifacts\n" "${step_end}")
section(gamepad_failure linux "      - name: Upload ESP32 Classic gamepad failure diagnostics\n" "${step_end}")
require_text(gamepad_images linux-esp32-gamepad)
require_text(gamepad_failure "hashFiles('${gamepad}/jh_esp_idf_failure.txt')")

# Both platforms print the failing log tail before the short diagnostic.
shell_function_body(esp_stage gate stage_esp_idf)
require_build(esp_stage esp32s3_phase3 esp32s3 waveshare-esp32-s3-zero)
require_build(esp_stage esp32_gamepad esp32 esp32-devkitc-v4)
require_text(esp_stage
    [["${GATE_BUILD_ROOT}/esp-idf/esp32s3-phase3"]] [["${LOG_ROOT}/jh_esp32s3_phase3.log"]]
    [["${GATE_BUILD_ROOT}/esp-idf/esp32-gamepad"]] [["${LOG_ROOT}/jh_esp32_gamepad.log"]]
    [["${JH_EXECUTABLE}" library build --root "${SCRIPT_DIR}"]] "--target esp32s3" --all-features
    [["${GATE_BUILD_ROOT}/link-libraries/esp32s3"]] [["${LOG_ROOT}/jh_esp32s3_link_library.log"]]
    libJaszczurHAL.a include/generated/jh_board_config.h)
shell_function_body(failure gate run_esp_build)
require_text(failure jh_esp_idf_failure.txt "ESP-IDF failure diagnostic:" "Missing failure diagnostic:" "exit 1")
check_order(failure [[tail -n 300 "${output}/build.log"]] [[sed -n '1,120p' "${output}/jh_esp_idf_failure.txt"]])

forbid_text(windows "test_esp32s3_phase1")
forbid_text(workflow "tests/hardware")
forbid_text(gate "build_rp_pico_parity_fixtures.sh")
require_text(windows tests/test_esp_idf_phase0.cmake tests/test_esp32s3_phase2.cmake
    tests/test_esp32s3_phase3.cmake tests/test_esp_ci_contract.cmake)
if(workflow MATCHES "\n  [a-z0-9-]*esp[a-z0-9-]*:\n")
    message(FATAL_ERROR "ESP builds must remain stages of the regular jobs")
endif()
shell_function_body(library gate stage_library)
forbid_text(library esp32s3)
if(gate MATCHES "\n[ \t]+esp32s3:")
    message(FATAL_ERROR "ESP-IDF must not join the library-* stages")
endif()
shell_function_body(examples gate stage_examples)
require_text(examples [["${JH_EXECUTABLE}" example build --root "${SCRIPT_DIR}"]]
    [[--target "$1"]] [["${LOG_ROOT}/jh_examples_$1_build.log"]])
if(NOT gate MATCHES "\nEXAMPLE_TARGETS=[(]([^\n]*[ \t])?esp32s3([ \t)]|$)")
    message(FATAL_ERROR "runalltests.sh has no examples-esp32s3 stage")
endif()
