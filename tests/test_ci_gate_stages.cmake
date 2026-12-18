cmake_minimum_required(VERSION 3.22)
if(NOT ROOT OR NOT CHECKER)
    message(FATAL_ERROR "Pass ROOT and the path to the compiled workflow CHECKER")
endif()
file(REAL_PATH "${ROOT}" root)
include("${CMAKE_CURRENT_LIST_DIR}/source_assertions.cmake")
set(script "${root}/runalltests.sh")
file(READ "${script}" gate)
file(READ "${root}/scripts/run_sanitizer_fuzz.sh" sanitizer)
file(READ "${root}/scripts/install_host_tools.sh" tools)

# Keep the expected lists independent of both the gate and the workflow.
# Only query the three lists. Never execute a stage from this test.
set(libraries rp2040:picow rp2350-arm:pico2w rp2350-riscv:pico2 stm32g474:nucleo-g474re)
set(local examples-rp2040 examples-stm32g474 examples-esp32s3)
set(stages tools repository host sanitizer-fuzz memcheck cppcheck clang-tidy cpd complexity stm32
    rp esp-idf)
foreach(pair IN LISTS libraries)
    string(REGEX REPLACE ":.*$" "" target "${pair}")
    list(APPEND stages "library-${target}")
endforeach()
list(APPEND stages ${local} security)

function(check_list option expected)
    execute_process(COMMAND bash "${script}" "${option}" OUTPUT_VARIABLE output
        WORKING_DIRECTORY "${root}" COMMAND_ERROR_IS_FATAL ANY)
    string(REGEX MATCHALL "[^ \t\n\r]+" names "${output}")
    if(NOT names STREQUAL "${${expected}}")
        message(FATAL_ERROR "${option}: got ${names}, expected ${${expected}}")
    endif()
endfunction()
check_list(--list-stages stages)
check_list(--list-local-stages local)
check_list(--list-libraries libraries)
set(ci_stages "${stages}")
list(REMOVE_ITEM ci_stages ${local})
set(tree "tests/fixtures/device_tree/hal/library")
execute_process(COMMAND "${CHECKER}" .github/workflows/ci.yml "${tree}" ${libraries} -- ${ci_stages}
    WORKING_DIRECTORY "${root}" COMMAND_ERROR_IS_FATAL ANY)
# A Windows step naming a missing test script fails, whether the script is
# a quoted path or a bare -P argument.
file(READ "${root}/.github/workflows/ci.yml" workflow)
get_filename_component(scratch "${CHECKER}" DIRECTORY)
foreach(form IN ITEMS "-P tests/[^ \t\r\n'\"]+[.]cmake" "'tests/[^']+[.]py'")
    string(REGEX MATCH "${form}" path "${workflow}")
    if(path STREQUAL "")
        continue()
    endif()
    string(REPLACE "tests/" "tests/missing_" missing "${path}")
    string(REPLACE "${path}" "${missing}" mutant "${workflow}")
    file(WRITE "${scratch}/ci_gate_missing_script.yml" "${mutant}")
    execute_process(COMMAND "${CHECKER}" "${scratch}/ci_gate_missing_script.yml" "${tree}" ${libraries}
        -- ${ci_stages} WORKING_DIRECTORY "${root}" RESULT_VARIABLE code ERROR_VARIABLE error)
    if(code STREQUAL "0" OR NOT error MATCHES "missing test script tests/missing_")
        message(FATAL_ERROR "The workflow check accepted a missing script in ${missing}: ${error}")
    endif()
endforeach()
file(REMOVE "${scratch}/ci_gate_missing_script.yml")

function(require_text variable text)
    string(FIND "${${variable}}" "${text}" position)
    if(position EQUAL -1)
        message(FATAL_ERROR "${variable} is missing: ${text}")
    endif()
endfunction()

# The gate defines shell functions at the beginning of a line. Keep each
# assertion inside the named function, even when other stages share commands.
foreach(name IN ITEMS build_library stage_library stage_security stage_repository run_tidy_pass
        stage_clang_tidy run_on_commit stage_tools stage_sanitizer_fuzz)
    shell_function_body("${name}" gate "${name}")
endforeach()
require_text(gate "DEVICE_TREE_LIBRARY_CONFIG=\"${tree}\"")
require_text(build_library "--all-features")
require_text(build_library [=["${JH_EXECUTABLE}" library build --root]=])
require_text(stage_library [=["${JH_EXECUTABLE}" compile --root]=])
require_text(stage_security [=[-e "${SCRIPT_DIR}/third_party/esp-idf/.git"]=])
require_text(stage_repository [=["${JH_EXECUTABLE}" generate all --root "${SCRIPT_DIR}" --check]=])
foreach(bypass IN ITEMS "generate features --root" "generate boards --root"
        "generate workspace --root" "generate examples --root" "scripts/check_sbom.sh")
    string(FIND "${gate}" "${bypass}" position)
    if(NOT position EQUAL -1)
        message(FATAL_ERROR "runalltests.sh bypasses the shared generator: ${bypass}")
    endif()
endforeach()
file(STRINGS "${script}" lines REGEX "generate all")
foreach(line IN LISTS lines)
    if(line MATCHES "--write" AND NOT line MATCHES "^[ \t]*(#|fail )")
        message(FATAL_ERROR "runalltests.sh rewrites generated files: ${line}")
    endif()
endforeach()

# Keep stderr, fail on concrete diagnostics and check all four databases.
require_text(run_tidy_pass "run-clang-tidy ")
require_text(run_tidy_pass "2>&1")
require_text(stage_clang_tidy ":[0-9]+:[0-9]+: (warning|error):")
set(pattern "^[ \t]+run_tidy_pass \"[^\"]+\" \"[$][{]([A-Za-z0-9_]+)[}]\" ([A-Za-z0-9_]+) ")
string(REPLACE "\n" ";" tidy_lines "${stage_clang_tidy}")
set(passes)
foreach(line IN LISTS tidy_lines)
    if(line MATCHES "${pattern}")
        list(APPEND passes "${CMAKE_MATCH_1}:${CMAKE_MATCH_2}")
    endif()
endforeach()
list(SORT passes)
set(expected HOST_BUILD:host STM32_ARM_BUILD:stm32 STM32_HOST_BUILD:stm32 plain_host:host)
if(NOT passes STREQUAL expected)
    message(FATAL_ERROR "clang-tidy databases and profiles changed: ${passes}")
endif()
if(NOT gate MATCHES "\"[$][{]STM32_HOST_BUILD[}]\" -S link_libraries/stm32_lib \\\\\n[ \t\n]+-DJH_STM32_HOST_SANITY=ON")
    message(FATAL_ERROR "STM32_HOST_BUILD must use the host-compiler STM32 database")
endif()

# No selected stage may run on a commit copy with unverified components.
set(handover [=[exec "${worktree}/runalltests.sh"]=])
require_text(run_on_commit "${handover}")
string(FIND "${run_on_commit}" "${handover}" end)
string(SUBSTRING "${run_on_commit}" 0 ${end} before_handover)
require_text(before_handover [=["${worktree}/third_party/update_components.sh" --verify-only]=])
require_text(before_handover [=["${worktree}/scripts/jh" esp setup --root "${worktree}" --check --sources-only]=])
require_text(before_handover [=[ensure_git_component("esp-idf", Path(sys.argv[1]), verify_only=True)]=])

require_text(stage_tools [=["${SCRIPT_DIR}/scripts/install_host_tools.sh" --check]=])
require_text(tools [=["${SCRIPT_DIR}/run_sanitizer_fuzz.sh" --check-tools]=])
require_text(stage_sanitizer_fuzz [=["${SCRIPT_DIR}/scripts/run_sanitizer_fuzz.sh"]=])
require_text(stage_sanitizer_fuzz [=["${GATE_BUILD_ROOT}/sanitizer-fuzz"]=])
foreach(fragment IN ITEMS "-DJH_ENABLE_SANITIZERS=ON" "-DJH_ENABLE_FUZZING=ON"
        "UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1" "ASAN_OPTIONS=detect_leaks=1:strict_string_checks=1"
        "fuzz_http_server fuzz_websocket fuzz_http_multipart"
        [=[cmake -S "${REPO_ROOT}/tools/jh" -B "${JH_BUILD_DIR}"]=]
        "-DJH_ENABLE_THREAD_SANITIZER=ON" "TSAN_OPTIONS=halt_on_error=1")
    require_text(sanitizer "${fragment}")
endforeach()

# The cache setup must print only shell assignments, without verification
# logs. Apply them exactly as the gate does and query the selected launcher.
set(cli "$ENV{JH_EXECUTABLE}")
if(NOT cli)
    set(cli "${root}/scripts/jh")
endif()
execute_process(COMMAND "${cli}" compiler-cache --root "${root}" --name gate-regression
    OUTPUT_VARIABLE setup WORKING_DIRECTORY "${root}" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND bash -euc "${setup}\n\"$CMAKE_C_COMPILER_LAUNCHER\" --get-config base_dir"
    OUTPUT_VARIABLE base OUTPUT_STRIP_TRAILING_WHITESPACE WORKING_DIRECTORY "${root}"
    COMMAND_ERROR_IS_FATAL ANY)
if(NOT base STREQUAL root)
    message(FATAL_ERROR "Unexpected compiler cache base directory: ${base}")
endif()
