cmake_minimum_required(VERSION 3.22)
if(NOT EXISTS "${JH}" OR NOT JH_WORK)
    message(FATAL_ERROR "Pass JH and JH_WORK")
endif()
file(REMOVE_RECURSE "${JH_WORK}")
file(MAKE_DIRECTORY "${JH_WORK}/cwd" "${JH_WORK}/build")
file(REAL_PATH "${JH_WORK}" root)
function(expect_string doc expected what)
    string(JSON actual GET "${doc}" ${ARGN})
    if(NOT actual STREQUAL expected)
        message(FATAL_ERROR "${what}: expected ${expected}, got ${actual}")
    endif()
endfunction()
include("${CMAKE_CURRENT_LIST_DIR}/cli_helpers.cmake")
set(command tidy files --root "${root}" --build-dir "${root}/build" --output "${root}/out/db.json")
set(db "${root}/build/compile_commands.json")
file(WRITE "${db}" [=[
[
 {"file":"../src/utils/helper.c","command":"cc -c helper.c"},
 {"file":"../src/hal/mod/one+#.cpp","command":"c++ -DFIRST -c one.cpp","output":"first.o"},
 {"file":"../src/hal/mod/one+#.cpp","command":"c++ -DSECOND -c one.cpp"},
 {"file":"../src/hal/mod/two.h","command":"cc"},
 {"file":"../src/hal/.cpp","command":"c++"},
 {"file":"../src/hal/.c","command":"cc"},
 {"file":"../src/hal/impl/rp2040/a.c","command":"cc"},
 {"file":"../src/hal/codecs/cjson/cJSON.c","command":"cc"},
 {"file":"../src/utils/unity.c","command":"cc"},
 {"file":"../src/utils/internal/two.c","command":"cc"},
 {"file":"../src/hal/impl/.mock/mock.c","command":"cc"},
 {"file":"../tools/jh/src/tool.c","command":"cc"},
 {"file":"../tools/jh/tests/tool_test.c","command":"cc"},
 {"file":"../tools/quality/triage.c","command":"cc"},
 {"file":"../src/hal/impl/stm32g474/app.c","arguments":["clang","app.c"]}
]
]=])
invoke(0 ${command} --profile host)
contains("${stdout}" [=[/src/hal/mod/one\+\#\.cpp$]=] "escaped source")
file(READ "${root}/out/db.json" data)
string(JSON count LENGTH "${data}")
if(NOT count EQUAL 2)
    message(FATAL_ERROR "Expected two owned sources: ${data}")
endif()
expect_string("${data}" "first.o" "first compile command" 0 output)
expect_string("${data}" "${root}/src/utils/helper.c" "resolved source" 1 file)
# The mock backend and the host tools, without the tool's tests.
invoke(0 ${command} --profile mock)
file(READ "${root}/out/db.json" data)
string(JSON count LENGTH "${data}")
if(NOT count EQUAL 1)
    message(FATAL_ERROR "Expected the mock backend only: ${data}")
endif()
expect_string("${data}" "${root}/src/hal/impl/.mock/mock.c" "mock source" 0 file)
invoke(0 ${command} --profile tools)
file(READ "${root}/out/db.json" data)
string(JSON count LENGTH "${data}")
if(NOT count EQUAL 2)
    message(FATAL_ERROR "Expected the host tools without their tests: ${data}")
endif()
expect_string("${data}" "${root}/tools/jh/src/tool.c" "tool source" 0 file)
expect_string("${data}" "${root}/tools/quality/triage.c" "quality tool source" 1 file)
invoke(0 ${command} --profile stm32)
file(READ "${root}/out/db.json" data)
string(JSON count LENGTH "${data}" 0 arguments)
expect_string("${data}" "clang" "other compiler unchanged" 0 arguments 0)
expect_string("${data}" "app.c" "other compiler unchanged" 0 arguments 1)
if(NOT count EQUAL 2)
    message(FATAL_ERROR "Arguments of another compiler were rewritten: ${data}")
endif()
invoke(2 ${command} --profile invalid)
file(WRITE "${db}" [=[[{"file":"../src/hal/u.c","output\u0000key":"alpha"}]]=])
invoke(1 ${command} --profile host)
contains("${stderr}" "NUL in compile database key" "truncated key")
foreach(bad IN ITEMS 3 "{}")
    file(WRITE "${db}" "[{\"file\":\"../src/hal/impl/stm32g474/u.c\",\"arguments\":${bad},\"command\":\"clang\"}]")
    invoke(1 ${command} --profile stm32)
    contains("${stderr}" "array of compiler arguments" "incorrect fallback")
endforeach()
if(UNIX)
    set(cc "${root}/arm-none-eabi-gcc")
    file(WRITE "${cc}" [=[#!/bin/sh
set -eu
case "$*" in
"-mcpu=cortex-m4 -mthumb -E -v -x c /dev/null") ;;
"-mcpu=cortex-m4 -mthumb -E -v -x c++ /dev/null") ;;
*) exit 1 ;;
esac
echo "$6" >> "$0.calls"
echo '#include <...> search starts here:
 /tool/lib/gcc/private
 /tool/include-fixed
 /tool/include/c++/14
 /tool/include
End of search list.' >&2
]=])
    file(CHMOD "${cc}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
    set(dir "../src/hal/impl/stm32g474")
    file(WRITE "${db}" "[{\"file\":\"${dir}/a.c\",\"command\":\"'${cc}' -mcpu=cortex-m4 -mthumb '-DNAME=A #1'\"},
        {\"file\":\"${dir}/b.c\",\"arguments\":[\"${cc}\",\"-mcpu=cortex-m4\",\"-mthumb\",\"b.c\"]},
        {\"file\":\"${dir}/c.cpp\",\"arguments\":[\"${cc}\",\"-mcpu=cortex-m4\",\"-mthumb\",\"c.cpp\"]}]")
    invoke(0 ${command} --profile stm32)
    # The C sources share one probe; a C++ source probes the C++ headers.
    file(READ "${cc}.calls" calls)
    if(NOT calls STREQUAL "c\nc++\n")
        message(FATAL_ERROR "Compiler probes not shared per language: ${calls}")
    endif()
    file(READ "${root}/out/db.json" data)
    expect_string("${data}" "--target=arm-none-eabi" "cross target" 0 arguments 1)
    expect_string("${data}" "/tool/include/c++/14" "C++ order" 0 arguments 3)
    expect_string("${data}" "/tool/include" "public stdint first" 1 arguments 5)
    expect_string("${data}" "/tool/lib/gcc/private" "compiler headers" 1 arguments 7)
    expect_string("${data}" "-DNAME=A #1" "quoted hash" 0 arguments 12)
    file(WRITE "${cc}" "#!/bin/sh\nexit 42\n")
    invoke(1 ${command} --profile stm32)
    file(READ "${root}/out/db.json" unchanged)
    if(NOT unchanged STREQUAL data OR stdout)
        message(FATAL_ERROR "failed compiler probe published an incomplete database")
    endif()
endif()
file(REMOVE_RECURSE "${JH_WORK}")
