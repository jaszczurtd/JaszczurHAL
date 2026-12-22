cmake_minimum_required(VERSION 3.22)
# Check declarations and stored reports on the host. This test never
# connects to a device or executes a firmware image.
if(NOT JH_ROOT OR NOT WORK_DIR OR NOT JH_TEST_PYTHON)
    message(FATAL_ERROR "JH_ROOT, WORK_DIR and JH_TEST_PYTHON are required")
endif()
file(REAL_PATH "${JH_ROOT}" root)
file(MAKE_DIRECTORY "${WORK_DIR}/cwd")
file(REAL_PATH "${WORK_DIR}" JH_WORK)
include("${root}/cmake/jh_project_config.cmake")
jh_project_config_tool(JH "${root}" "${JH_WORK}")
set(ENV{JH_EXECUTABLE} "${JH}")
set(ENV{JH_EXECUTABLE_ROOT} "${root}")
include("${root}/tools/jh/tests/cli_helpers.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/source_assertions.cmake")
set(hardware "${root}/tests/hardware")
include("${CMAKE_CURRENT_LIST_DIR}/check_hardware_fixture_builds.cmake")

# A fixture carries its own procedure and the appropriate language guide
# links to it. Keep the two checks independent of the general docs lint.
file(GLOB entries RELATIVE "${hardware}" "${hardware}/*")
foreach(language IN ITEMS en pl)
    set(file README.md)
    if(language STREQUAL "pl")
        set(file README.pl.md)
    endif()
    file(READ "${root}/doc/api/${language}/03_build_tests.md" guide)
    foreach(name IN LISTS entries)
        set(fixture "${hardware}/${name}")
        if(NOT IS_DIRECTORY "${fixture}" OR name STREQUAL "__pycache__")
            continue()
        endif()
        file(READ "${fixture}/${file}" readme)
        contains("${readme}" "tests/hardware/${name}" "${name} ${file}")
        contains("${readme}" "```" "${name} ${file}")
        lacks("${readme}" "03_build_tests.md#" "${name} ${file}")
        contains("${guide}" "(../../../tests/hardware/${name}/${file})" "${language} fixture index")
    endforeach()
endforeach()

# Validate the private gamepad verifier and sanitized reports without
# starting a Bluetooth scan or replaying pairing commands.
set(gamepad "${hardware}/bluetooth_gamepad")
file(READ "${gamepad}/verify_zero2.py" verifier)
require_fragments(verifier
    "DISCONNECT_TIMEOUT_S = 60.0" "RECONNECT_CYCLES = 5" "RECONNECT_SETTLE_MS = 3_000"
    "RECONNECT_TIMEOUT_S = 180.0" "STABILITY_DURATION_MS = 30 * 60 * 1000"
    [=[probe.command("DISCOVER")]=] [=[probe.command("AUTHORIZE")]=] [=[probe.command("DISCONNECT")]=]
    [=["--resume-stability"]=] [=["hostVerifierResumed"]=] health_counter [=["gamepad": "unavailable"]=]
    [=[DEFAULT_RESULT_PATH = Path(__file__).with_name("zero2_pico2w_c6_result.json")]=]
    [=["descriptorsRejected"]=] [=["droppedSnapshots"]=] [=["reportsRejected"]=])
contains("${verifier}" "known-pad reconnect in cycle" "gamepad reconnect check")
foreach(secret IN ITEMS bd_addr_to_str [=["linkKey":]=] [=["deviceAddress":]=])
    lacks("${verifier}" "${secret}" "gamepad privacy")
endforeach()

set(pair "[0-9A-Fa-f][0-9A-Fa-f]")
foreach(version IN ITEMS c5 c6)
    set(path "${gamepad}/zero2_pico2w_${version}_result.json")
    if(version STREQUAL c5 AND NOT EXISTS "${path}")
        continue()
    endif()
    file(READ "${path}" result)
    string(JSON status GET "${result}" result)
    string(JSON capture GET "${result}" capture)
    string(JSON firmware GET "${result}" firmware gamepad)
    if(NOT status STREQUAL "pass" OR NOT capture STREQUAL "zero2_android_dinput.json" OR
       NOT firmware STREQUAL "unavailable" OR result MATCHES "${pair}:${pair}:${pair}:${pair}:${pair}:${pair}")
        message(FATAL_ERROR "${path}: unexpected gamepad result or a Bluetooth address is present")
    endif()
endforeach()

# The C6 report must demonstrate successful parsing with the documented limits.
string(JSON parser GET "${result}" parser)
set(fields descriptorLimit reportLimit queueCapacity descriptorsAccepted descriptorsRejected
    reportsRejected droppedSnapshots)
set(values 256 32 16 1 0 0 0)
foreach(field expected IN ZIP_LISTS fields values)
    string(JSON actual GET "${parser}" "${field}")
    string(JSON type TYPE "${parser}" "${field}")
    if(NOT type STREQUAL "NUMBER" OR NOT actual EQUAL expected)
        message(FATAL_ERROR "C6 parser: expected ${field} ${expected}, got ${actual}")
    endif()
endforeach()
string(JSON accepted GET "${parser}" reportsAccepted)
string(JSON type TYPE "${parser}" reportsAccepted)
if(NOT type STREQUAL "NUMBER" OR NOT accepted GREATER 0)
    message(FATAL_ERROR "No gamepad reports were accepted")
endif()

set(phase2 "${hardware}/esp32s3_phase2")
file(READ "${phase2}/app.cpp" app)
file(READ "${phase2}/hal_project_config.h" config)
require_fragments(app "s_timer_pool = hal_timer_pool_create_auto(1u);" "hal_timer_create(s_timer_pool"
    "hal_timer_pool_destroy(s_timer_pool);" "hal_stack_guard_init_ex()")
forbid_fragments(app "hal_timer_pool_create_auto(1u) != nullptr" "hal_enter_bootloader() == HAL_EUNSUPPORTED"
    "hal_stack_guard_init_ex() == HAL_EUNSUPPORTED")
require_fragments(config "#define HAL_ENABLE_STACK_GUARD 1")

# A library that opens its own bus must follow the generated hardware
# macros when the fixture has a device tree.
file(GLOB configs "${hardware}/*/hal_project_config.h")
set(features HAL_ENABLE_GPS HAL_ENABLE_SDLOGGER)
set(settings HAL_GPS_UART_PORT HAL_SDLOGGER_SPI_BUS)
set(define "#[ \t\r\n]*define[ \t\r\n]+")
foreach(path IN LISTS configs)
    get_filename_component(directory "${path}" DIRECTORY)
    if(NOT EXISTS "${directory}/device_tree.json")
        continue()
    endif()
    file(READ "${path}" config)
    foreach(feature setting IN ZIP_LISTS features settings)
        if(config MATCHES "${define}${feature}([^A-Za-z0-9_]|$)" AND
           NOT config MATCHES "${define}${setting}([^A-Za-z0-9_\n][^\n]*)?[^A-Za-z0-9_\n]JH_HW_")
            message(FATAL_ERROR "${path}: ${setting} must come from device_tree.json")
        endif()
    endforeach()
endforeach()

invoke(0 feature lint --effective --input-root "${hardware}" --root "${root}" --include-hardware-fixtures)
invoke(0 docs links --root "${root}" --include-hardware-fixtures)
invoke(0 docs parity --root "${root}" --include-hardware-fixtures)

# jhbase 65116e1 still invokes the flash adapter. Exercise its CLI against
# an isolated launcher, without the retired project_config module or a port.
if(UNIX)
    set(compat "${JH_WORK}/legacy HAL")
    file(COPY "${root}/scripts/build_esp_idf.py" DESTINATION "${compat}/scripts")
    file(WRITE "${compat}/scripts/jh" [=[#!/bin/sh
printf '%s\n' "$@"
exit 39
]=])
    file(CHMOD "${compat}/scripts/jh" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
    execute_process(COMMAND "${JH_TEST_PYTHON}" -B "${compat}/scripts/build_esp_idf.py"
        flash --project "device test" --assembly esp32s3-zero --target esp32s3
        --name jhbase_device --output "output dir" --link-library libjhbase.a
        --include-dir include --include-dir generated --port "fixture port"
        WORKING_DIRECTORY "${JH_WORK}/cwd" OUTPUT_VARIABLE forwarded RESULT_VARIABLE rc)
    if(NOT rc EQUAL 39)
        message(FATAL_ERROR "Flash launcher exit code lost: ${rc}")
    endif()
    contains("${forwarded}" "esp\nflash\n--root\n${compat}\n" "legacy ESP flash checkout")
    foreach(option IN ITEMS "project=device test" assembly=esp32s3-zero target=esp32s3
            name=jhbase_device "output=output dir" link-library=libjhbase.a
            include-dir=include include-dir=generated "port=fixture port")
        contains("${forwarded}" "--${option}\n" "legacy ESP flash argument")
    endforeach()
endif()

# Exercise the Python verifiers themselves with a synthetic ESP report and
# a fake clock/serial stream for the RP verifier deadline tests.
execute_process(COMMAND "${JH_TEST_PYTHON}" -B "${root}/tests/test_hardware_verifiers.py" "${root}"
    COMMAND_ERROR_IS_FATAL ANY)

# Only parse options. RP obtains its choices from the native hardware model
# before parsing --help. Neither verifier opens a port in this mode.
foreach(family IN ITEMS rp esp32s3)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env
        "JH_EXECUTABLE=${CMAKE_CURRENT_LIST_FILE}" "JH_EXECUTABLE_ROOT=${JH_WORK}"
        "JH_BOOTSTRAP_CMAKE=${CMAKE_COMMAND}" "${JH_TEST_PYTHON}" -B
        "${hardware}/${family}_ota/verify_ota.py" --help
        WORKING_DIRECTORY "${JH_WORK}/cwd" OUTPUT_VARIABLE help COMMAND_ERROR_IS_FATAL ANY)
    contains("${help}" "--port" "${family} verifier arguments")
    if(family STREQUAL "rp")
        foreach(assembly IN ITEMS picow pico2w pico-rm2)
            contains("${help}" "${assembly}" "RP OTA assembly")
        endforeach()
    endif()
endforeach()
