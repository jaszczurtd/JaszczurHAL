# scripts/jh_complexity.cmake on a throwaway checkout whose path contains
# spaces. A stub Metrix++ records the files it receives and replays the
# results of each case; the clang-tidy logs are fixtures.
cmake_minimum_required(VERSION 3.22)
if(NOT JH_ROOT OR NOT WORK_DIR)
    message(FATAL_ERROR "Specify JH_ROOT and WORK_DIR")
endif()
include("${JH_ROOT}/tools/jh/tests/cli_helpers.cmake")
set(script "${JH_ROOT}/scripts/jh_complexity.cmake")
set(work "${WORK_DIR}/complexity gate")
set(repo "${work}/check out")
set(fake "${work}/fake")
set(out "${work}/output")
set(baseline "${repo}/config/tooling/complexity_baseline.tsv")
file(REMOVE_RECURSE "${work}")
set(ENV{FAKE_DIR} "${fake}")

file(WRITE "${repo}/config/tooling/complexity.json" [=[{
  "roots": ["src", "tools"],
  "extensions": [".c", ".h"],
  "excludedPathParts": [".build"],
  "excludedPrefixes": ["src/vendor/", "src/skip"],
  "cyclomaticLimit": 15,
  "baseline": "config/tooling/complexity_baseline.tsv"
}
]=])
foreach(path IN ITEMS src/a.c src/.mock/b.c src/vendor/v.c src/skipped.c src/.build/c.c
        src/notes.txt tools/t.h tools/quality/q.c docs/d.c)
    file(WRITE "${repo}/${path}" "int x;\n")
endforeach()

file(WRITE "${fake}/metrix++" [=[#!/bin/bash
set -eu
command="$1"
shift
case "${command}" in
    collect)
        database=""
        files=()
        rest=0
        for argument in "$@"; do
            if [[ "${rest}" == 1 ]]; then
                files+=("${argument}")
            elif [[ "${argument}" == --db-file=* ]]; then
                database="${argument#--db-file=}"
            elif [[ "${argument}" == -- ]]; then
                rest=1
            fi
        done
        printf '%s\n' "${files[@]}" > "${FAKE_DIR}/collected.txt"
        : > "${database}"
        ;;
    export)
        echo "file,region,type,modified,line start,line end,std.code.complexity:cyclomatic,std.code.lines:code"
        while read -r file; do
            [[ "${file}" != "$(cat "${FAKE_DIR}/unmeasured" 2>/dev/null || true)" ]] || continue
            echo "./${file},__global__,global,,1,10,,5"
        done < "${FAKE_DIR}/collected.txt"
        ;;
    limit)
        echo "$*" > "${FAKE_DIR}/limit.args"
        cat "${FAKE_DIR}/limit.txt"
        exit "$(cat "${FAKE_DIR}/limit.code")"
        ;;
esac
]=])
file(CHMOD "${fake}/metrix++" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)

function(violation path line region value)
    file(APPEND "${fake}/limit.txt"
        "./${path}:${line}: warning: Metric 'std.code.complexity:cyclomatic' for region '${region}' exceeds the limit.\n"
        "\tMetric name    : std.code.complexity:cyclomatic\n"
        "\tRegion name    : ${region}\n"
        "\tMetric value   : ${value}\n"
        "\tModified       : None\n"
        "\tChange trend   : None\n"
        "\tLimit          : 15.0\n"
        "\tSuppressed     : False\n\n")
endfunction()

function(tidy log path line what value)
    file(APPEND "${work}/${log}" "${path}:${line}:5: warning: ${what} has cognitive complexity "
        "of ${value} (threshold 25) [readability-function-cognitive-complexity]\n"
        "${path}:${line}:5: note: +1, including nesting penalty of 0, nesting level increased to 1\n")
endfunction()

# The results every case starts from, and the baseline they match.
function(reset)
    file(REMOVE_RECURSE "${out}")
    file(REMOVE "${fake}/limit.txt" "${fake}/unmeasured" "${work}/host.log" "${work}/stm32.log")
    violation("src/a.c" 10 "operator[]" 18)
    violation("src/a.c" 40 "parse" 20)
    violation("src/a.c" 70 "parse" 17)
    violation("tools/t.h" 3 "inline_helper" 16)
    file(WRITE "${fake}/limit.code" "4\n")
    file(WRITE "${work}/host.log" "clang-tidy -p=db ${repo}/src/a.c\n4 warnings generated.\n")
    # The same function in two builds counts with its highest value; paths
    # are normalised and only the selected files of the checkout count.
    tidy(host.log "${repo}/src/a.c" 40 "function 'parse'" 28)
    tidy(host.log "${repo}/src/../src/.mock/b.c" 2 "lambda" 26)
    tidy(host.log "${repo}/src/vendor/v.c" 1 "function 'vendored'" 90)
    tidy(host.log "/usr/include/stdio.h" 1 "function 'system'" 90)
    tidy(stm32.log "${repo}/src/a.c" 40 "function 'parse'" 31)
    tidy(stm32.log "${repo}/tools/quality/q.c" 1 "function 'main'" 27)
    file(WRITE "${baseline}"
        "# A comment line.\n"
        "cognitive\tsrc/.mock/b.c\t(lambda)\t26\n"
        "cognitive\tsrc/a.c\tparse\t31\n"
        "cognitive\ttools/quality/q.c\tmain\t27\n"
        "cyclomatic\tsrc/a.c\toperator[]\t18\n"
        "cyclomatic\tsrc/a.c\tparse\t20\n"
        "cyclomatic\ttools/t.h\tinline_helper\t16\n")
endfunction()

function(check expected)
    if(NOT DEFINED checkout)
        set(checkout "${repo}")
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" "-DJH_ROOT=${checkout}" "-DJH_OUTPUT=${out}"
            "-DJH_METRIXPP=${fake}/metrix++" "-DJH_TIDY_LOGS=${work}/host.log;${work}/stm32.log"
            -P "${script}"
        RESULT_VARIABLE code OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(expected EQUAL 0 AND NOT code EQUAL 0 OR NOT expected EQUAL 0 AND code EQUAL 0)
        message(FATAL_ERROR "Expected the check to return ${expected}, got ${code}:\n${output}")
    endif()
    # CMake wraps error messages at spaces: compare with spaces collapsed.
    string(REGEX REPLACE "[ \n]+" " " flat "${output}")
    foreach(fragment IN LISTS ARGN)
        string(REGEX REPLACE "[ \n]+" " " fragment "${fragment}")
        contains("${flat}" "${fragment}" "complexity check")
    endforeach()
    set(output "${output}" PARENT_SCOPE)
endfunction()

function(edit_baseline from to)
    file(READ "${baseline}" text)
    string(REPLACE "${from}" "${to}" text "${text}")
    file(WRITE "${baseline}" "${text}")
endfunction()

# Matching results pass, and the measured baseline is the committed one
# without its comments.
reset()
check(0 "Complexity of 4 files selected by config/tooling/complexity.json"
    "cyclomatic (Metrix++ decision points above 15): 3 functions"
    "cognitive (clang-tidy, above 25): 3 functions"
    "Highest cognitive:\n  31  src/a.c  parse\n  27  tools/quality/q.c  main\n  26  src/.mock/b.c  (lambda)\n"
    "match config/tooling/complexity_baseline.tsv")
file(STRINGS "${fake}/collected.txt" collected)
if(NOT collected STREQUAL "src/.mock/b.c;src/a.c;tools/quality/q.c;tools/t.h")
    message(FATAL_ERROR "Unexpected files measured by Metrix++: ${collected}")
endif()
file(READ "${fake}/limit.args" arguments)
contains("${arguments}" "--max-limit=std.code.complexity:cyclomatic:15" "Metrix++ limit")
file(STRINGS "${baseline}" committed REGEX "^[^#]")
file(STRINGS "${out}/complexity_baseline.tsv" measured REGEX "^[^#]")
if(NOT committed STREQUAL measured)
    message(FATAL_ERROR "The measured baseline differs:\n${measured}\nexpected\n${committed}")
endif()
foreach(name IN ITEMS report.txt files.txt metrixpp.csv metrixpp.db)
    if(NOT EXISTS "${out}/${name}")
        message(FATAL_ERROR "The check did not write ${name}")
    endif()
endforeach()

# Through a link to the checkout, clang-tidy still names the real files.
reset()
file(CREATE_LINK "${repo}" "${work}/linked checkout" SYMBOLIC)
set(checkout "${work}/linked checkout")
check(0 "cognitive (clang-tidy, above 25): 3 functions")
unset(checkout)

# A function newly above a limit or grown more complex fails, and the
# report names it.
reset()
edit_baseline("cognitive\ttools/quality/q.c\tmain\t27\n" "")
check(1 "Newly above a limit (1):\n  cognitive  tools/quality/q.c  main  27"
    "Simplify the functions newly above a limit")
reset()
edit_baseline("parse\t20" "parse\t19")
check(1 "More complex than the baseline (1):\n  cyclomatic  src/a.c  parse  19 -> 20")
# A simpler or removed function only shows in the report, also next to a
# failure.
reset()
edit_baseline("parse\t31" "parse\t33")
check(0 "Simpler than the baseline (1):\n  cognitive  src/a.c  parse  33 -> 31"
    "No function is newly above a limit or more complex"
    "replace config/tooling/complexity_baseline.tsv with")
lacks("${output}" "Simplify the functions" "a simpler function")
file(READ "${out}/report.txt" report)
contains("${report}" "Simpler than the baseline (1):" "report of a simpler function")
reset()
file(APPEND "${baseline}" "cyclomatic\tsrc/a.c\tremoved\t30\n")
check(0 "No longer above a limit (1):\n  cyclomatic  src/a.c  removed  30")
reset()
edit_baseline("parse\t20" "parse\t19")
file(APPEND "${baseline}" "cyclomatic\tsrc/a.c\tremoved\t30\n")
check(1 "More complex than the baseline (1):" "No longer above a limit (1):")
reset()
file(APPEND "${baseline}" "cyclomatic\tsrc/a.c\tbroken\n")
check(1 "malformed line 'cyclomatic\tsrc/a.c\tbroken'")
reset()
file(APPEND "${baseline}" "cyclomatic\ttools/t.h\tinline_helper\t16\n")
check(1 "'cyclomatic\ttools/t.h\tinline_helper' appears twice")

# An incomplete measurement fails before any comparison.
reset()
file(APPEND "${work}/stm32.log" "${repo}/src/a.c:3:1: error: unknown type name 'uint8_t' [clang-diagnostic-error]\n")
check(1 "other than readability-function-cognitive-complexity" "unknown type name 'uint8_t'")
reset()
file(WRITE "${fake}/unmeasured" "tools/t.h\n")
check(1 "Metrix++ measured 3 of the 4 selected files")
reset()
file(WRITE "${fake}/limit.code" "3\n")
check(1 "Metrix++ limit exited with 3 after reporting 4 functions")
reset()
file(APPEND "${work}/host.log" "${repo}/src/a.c:5:5: warning: function 'other' has cognitive "
    "complexity of 40 (threshold 20) [readability-function-cognitive-complexity]\n")
check(1 "different thresholds")

file(REMOVE_RECURSE "${work}")
message(STATUS "jh_complexity.cmake: OK")
