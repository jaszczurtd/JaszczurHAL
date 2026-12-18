# Host runs use the native compilers. Only object inspection and linking
# require the cross tools. No target binary is ever executed.
if(NOT JH_ROOT OR NOT WORK_DIR)
    message(FATAL_ERROR "JH_ROOT and WORK_DIR are required")
endif()
file(REAL_PATH "${JH_ROOT}" root)
file(MAKE_DIRECTORY "${WORK_DIR}")
file(REAL_PATH "${WORK_DIR}" work)
include("${root}/cmake/jh_jhbase.cmake")
jh_jhbase_dir(jhbase)
set(fixtures "${root}/tests/fixtures/memory")
set(includes -I "${root}/src" -I "${jhbase}/include")
set(warnings -Wall -Wextra -Werror)
find_program(cc cc REQUIRED)
find_program(cxx c++ REQUIRED)
find_program(objdump objdump REQUIRED)
find_program(arm arm-none-eabi-gcc)
if(arm)
    find_program(nm arm-none-eabi-nm REQUIRED)
endif()

function(run)
    execute_process(COMMAND ${ARGN} WORKING_DIRECTORY "${work}"
        RESULT_VARIABLE code OUTPUT_VARIABLE text ERROR_VARIABLE text)
    if(NOT code STREQUAL "0")
        message(FATAL_ERROR "Failed (${code}) ${ARGN}\n${text}")
    endif()
    set(output "${text}" PARENT_SCOPE)
endfunction()

function(expect_symbol variable symbol)
    # Both linker boundary symbols (without size) and data symbols are
    # reported by nm -S. An absent symbol must fail before comparing ranges.
    # GNU nm prints '?' for linker boundaries of an empty CCM section.
    string(REGEX MATCH "(^|\n)([0-9A-Fa-f]+)[ \t]+([0-9A-Fa-f]+[ \t]+)?[A-Za-z?][ \t]+${symbol}(\r?\n|$)"
        entry "${symbols}")
    if(NOT entry)
        message(FATAL_ERROR "${symbol} missing from:\n${symbols}")
    endif()
    math(EXPR value "0x${CMAKE_MATCH_2}")
    set(${variable} "${value}" PARENT_SCOPE)
endfunction()

function(check_range symbol lower upper)
    expect_symbol(address "${symbol}")
    math(EXPR first "${lower}")
    math(EXPR last "${upper}")
    if(address LESS first OR NOT address LESS last)
        message(FATAL_ERROR "${symbol} at ${address} outside [${lower}, ${upper})")
    endif()
endfunction()

function(check_section tool object section symbol)
    run("${tool}" -t "${object}")
    string(REPLACE "." "[.]" pattern "${section}")
    if(NOT output MATCHES "${pattern}[ \t][^\n]*[ \t]${symbol}(\r?\n|$)")
        message(FATAL_ERROR "${symbol} not in ${section} of ${object}:\n${output}")
    endif()
endfunction()
