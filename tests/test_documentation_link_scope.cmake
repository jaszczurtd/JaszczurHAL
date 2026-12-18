cmake_minimum_required(VERSION 3.22)
if(NOT JH_ROOT OR NOT WORK_DIR)
    message(FATAL_ERROR "JH_ROOT and WORK_DIR are required")
endif()
include("${JH_ROOT}/cmake/jh_project_config.cmake")
file(MAKE_DIRECTORY "${WORK_DIR}")
jh_project_config_tool(jh "${JH_ROOT}" "${WORK_DIR}")
find_program(git git REQUIRED)
foreach(key IN ITEMS GIT_DIR GIT_INDEX_FILE GIT_WORK_TREE GIT_COMMON_DIR)
    unset(ENV{${key}})
endforeach()
set(root "${WORK_DIR}/link scope")
file(REMOVE_RECURSE "${root}")
file(MAKE_DIRECTORY "${root}/doc/en")
file(WRITE "${root}/README.md" [=[
[doc](doc/en/a.md#żółć-test)
[duplicate](doc/en/a.md#żółć-test-1)
[explicit](doc/en/a.md#manual)
![image](<doc/en/a%20b.png> "title")
[external](https://example.invalid/page)
]=])
file(WRITE "${root}/doc/en/a.md" [=[
# ŻÓŁĆ **test**!
# Żółć - test
<span id="manual">
~~~text
# ignored
~~~
]=])
file(WRITE "${root}/doc/en/a b.png" "")
file(WRITE "${root}/NOW.md" "[outside](../../NOW.md)\n")
file(WRITE "${root}/doc/en/draft.md" "[gone](missing.md)\n")
file(WRITE "${root}/.gitignore" "/NOW.md\n")
function(check expected)
    execute_process(COMMAND "${jh}" docs links --root "${root}"
        RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err)
    string(REGEX MATCHALL "(missing (local link target|anchor)|local link escapes)" errors "${err}")
    list(LENGTH errors count)
    if(NOT count EQUAL expected OR (expected AND NOT "${code}" STREQUAL "1")
       OR (NOT expected AND NOT "${code}" STREQUAL "0"))
        message(FATAL_ERROR "Expected ${expected} errors, got ${code}: ${out} ${err}")
    endif()
    foreach(fragment IN LISTS ARGN)
        string(FIND "${err}" "${fragment}" at)
        if(at EQUAL -1)
            message(FATAL_ERROR "Missing '${fragment}': ${err}")
        endif()
    endforeach()
    set(last_err "${err}" PARENT_SCOPE)
endfunction()
set(draft "doc/en/draft.md: missing local link target: 'missing.md'")
set(escape "NOW.md: local link escapes the repository: '../../NOW.md'")
# The test tree may itself live under the HAL checkout.
set(ENV{GIT_CEILING_DIRECTORIES} "${WORK_DIR}")
# Outside Git the scan walks only directories that can hold documentation.
# Walking this output tree would fail at the 128-level depth limit of jh.
if(UNIX)
    string(REPEAT "/d" 130 deep)
    file(MAKE_DIRECTORY "${root}/tests/output${deep}")
endif()
check(2 "${draft}" "${escape}")
# Git's own diagnostic for a tree outside Git stays out of the report: two
# problems and the summary line.
string(REGEX MATCHALL "\n" lines "${last_err}")
list(LENGTH lines line_count)
if(NOT line_count EQUAL 3)
    message(FATAL_ERROR "Unexpected diagnostics outside Git: ${last_err}")
endif()
file(REMOVE_RECURSE "${root}/tests/output")
execute_process(COMMAND "${git}" -C "${root}" init -q COMMAND_ERROR_IS_FATAL ANY)
check(1 "${draft}")
execute_process(COMMAND "${git}" -C "${root}" add -f NOW.md COMMAND_ERROR_IS_FATAL ANY)
check(2 "${draft}" "${escape}")
file(WRITE "${root}/NOW.md" "")
file(WRITE "${root}/doc/en/draft.md" "[bad](a.md#ignored)\n[self](#none)\n")
check(2 "doc/en/draft.md: missing anchor #ignored in doc/en/a.md"
    "doc/en/draft.md: missing anchor #none in doc/en/draft.md\n")
# Escapes decode as UTF-8 with U+FFFD for invalid bytes, as Python's unquote
# did, so a bad escape is an ordinary broken link. A NUL is reported.
file(WRITE "${root}/doc/en/draft.md" "[a](a.md#%FF)\n[b](gone%C3%28.md)\n[c](a%00.md)\n")
check(2 "doc/en/draft.md: missing anchor #� in doc/en/a.md"
    "doc/en/draft.md: missing local link target: 'gone%C3%28.md'"
    "doc/en/draft.md: NUL in local link: 'a%00.md'")
file(WRITE "${root}/doc/en/draft.md" "")
check(0)
foreach(dir IN ITEMS tools/jh third_party)
    file(MAKE_DIRECTORY "${root}/${dir}")
    foreach(name IN ITEMS README.md README.pl.md)
        set(path "${dir}/${name}")
        file(WRITE "${root}/${path}" "[gone](missing.md)\n")
        check(1 "${path}: missing local link target: 'missing.md'")
        file(REMOVE "${root}/${path}")
    endforeach()
endforeach()

# Keep structural tests independent of the file list used by the link scan.
file(REMOVE_RECURSE "${root}/doc")
file(MAKE_DIRECTORY "${root}/doc/en" "${root}/doc/pl" "${root}/doc/api/en" "${root}/doc/api/pl")
file(WRITE "${root}/doc/HAL_FLAGS.txt" "")
file(WRITE "${root}/README.md" "[index](doc/table_of_contents.md)\n")
file(WRITE "${root}/README.pl.md" "[spis](doc/table_of_contents.pl.md)\n")
file(WRITE "${root}/doc/table_of_contents.md" "[a](en/a.md)\n")
file(WRITE "${root}/doc/table_of_contents.pl.md" "[a](pl/a.md)\n")
file(WRITE "${root}/doc/en/a.md" "# Title\nHAL_CLOCK\n```\nglue\n```\n")
function(parity_result message)
    execute_process(COMMAND "${jh}" docs parity --root "${root}"
        RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(message)
        if(NOT "${code}" STREQUAL "1" OR NOT err MATCHES "${message}")
            message(FATAL_ERROR "Missing ${message}: ${err}")
        endif()
    elseif(NOT "${code}" STREQUAL "0")
        message(FATAL_ERROR "Valid pair rejected: ${err}")
    endif()
endfunction()
function(parity text message)
    file(WRITE "${root}/doc/pl/a.md" "${text}")
    parity_result("${message}")
endfunction()
parity("# Tytuł\nHAL_CLOCK\n```\nklej\n```\n" "")
parity("## Tytuł\nHAL_CLOCK\n" "heading structure")
parity("# Tytuł\nHAL_CLOCK\n" "fenced-code structure")
parity("# Tytuł\nHAL_OTHER\n" "missing HAL/JH symbol: HAL_CLOCK")
parity("# Tytuł\nHAL_CLOCK\nklej\n" "banned prose term")
parity("# TODO tłumaczenie\nHAL_CLOCK\n" "unfinished translation")
parity("# Tytuł\nHAL_CLOCK\n```\nklej\n```\nDodatkowy akapit, którego nie ma w angielskim oryginale.\n"
    "suspicious translation size")
parity("# Tytuł\nHAL_CLOCK\n```\nklej\n```\n" "")
# Layout of the documentation tree, one stray or missing file at a time.
foreach(case IN ITEMS
        "doc/pl/b.md|doc/pl/b.md: Polish file has no English source doc/en/b.md"
        "doc/stray.md|doc/stray.md: documentation must be placed in doc/en or doc/pl"
        "doc/extra/|doc/extra: unexpected documentation directory"
        "third_party/README.md|third_party/README.pl.md: missing Polish README translation")
    string(REPLACE "|" ";" case "${case}")
    list(GET case 0 path)
    list(GET case 1 message)
    if(path MATCHES "/$")
        file(MAKE_DIRECTORY "${root}/${path}")
    else()
        file(WRITE "${root}/${path}" "# B\n")
    endif()
    parity_result("${message}")
    file(REMOVE_RECURSE "${root}/${path}")
endforeach()
file(WRITE "${root}/doc/table_of_contents.md" "[a](en/b.md)\n")
parity_result("doc/table_of_contents.md: missing entry for en/a.md")
file(WRITE "${root}/doc/table_of_contents.md" "[a](en/a.md)\n")
file(WRITE "${root}/README.md" "[index](doc/other.md)\n")
parity_result("README.md: missing entry for doc/table_of_contents.md")
file(WRITE "${root}/README.md" "[index](doc/table_of_contents.md)\n")
parity_result("")

# CMake strings cannot store NUL. Git emits one after each tracked name.
execute_process(COMMAND "${git}" -C "${root}" ls-files -z -- NOW.md
    OUTPUT_FILE "${root}/doc/pl/a.md" COMMAND_ERROR_IS_FATAL ANY)
file(APPEND "${root}/doc/pl/a.md" "[lost](missing.md)\n")
foreach(mode IN ITEMS links parity)
    execute_process(COMMAND "${jh}" docs ${mode} --root "${root}"
        RESULT_VARIABLE code ERROR_VARIABLE error OUTPUT_QUIET)
    if(NOT code EQUAL 1 OR NOT error MATCHES "NUL in documentation")
        message(FATAL_ERROR "${mode} silently truncated documentation: ${code} ${error}")
    endif()
endforeach()
