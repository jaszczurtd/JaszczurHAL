# Complexity check of the complexity stage (runalltests.sh --stage complexity):
# cyclomatic complexity measured by Metrix++ and cognitive complexity
# reported by clang-tidy, compared with the committed baseline.
#
#   cmake -DJH_ROOT=<checkout> -DJH_OUTPUT=<directory> -DJH_METRIXPP=<metrix++>
#         "-DJH_TIDY_LOGS=<log>;<log>..." -P scripts/jh_complexity.cmake
#
# config/tooling/complexity.json selects the files: every file with one of
# its extensions under its roots, except paths that start with one of its
# excluded prefixes or contain one of its excluded path parts. Metrix++
# measures every selected file. The clang-tidy logs come from runs of
# readability-function-cognitive-complexity alone (threshold in .clang-tidy);
# only their findings in selected files count, and any other diagnostic in
# them fails the check.
#
# The baseline holds one line for each function above a limit:
#   metric<TAB>path<TAB>function<TAB>value
# metric is cyclomatic (Metrix++ decision points above cyclomaticLimit) or
# cognitive (above the clang-tidy threshold). The value is the highest one
# of that function name in that file, over every clang-tidy run. The check
# fails when a function is newly above a limit or its value grew. A function
# that got simpler or is gone only shows in the report; the measured
# baseline then holds the lower values.
#
# JH_OUTPUT receives the measured baseline (complexity_baseline.tsv), which
# replaces the committed one after an intended change, the report
# (report.txt), the selected files (files.txt), the Metrix++ database and
# its CSV export (metrixpp.csv).
cmake_minimum_required(VERSION 3.22)

foreach(variable IN ITEMS JH_ROOT JH_OUTPUT JH_METRIXPP JH_TIDY_LOGS)
    if("${${variable}}" STREQUAL "")
        message(FATAL_ERROR "jh_complexity.cmake: ${variable} is required")
    endif()
endforeach()
file(REAL_PATH "${JH_ROOT}" root)
# clang-tidy names files as its compile database does: through the checkout
# path given or through its real path.
cmake_path(ABSOLUTE_PATH JH_ROOT NORMALIZE OUTPUT_VARIABLE given_root)
string(REGEX REPLACE "/$" "" given_root "${given_root}")
set(root_prefixes "${root}/" "${given_root}/")
list(REMOVE_DUPLICATES root_prefixes)
set(out "${JH_OUTPUT}")
file(REMOVE_RECURSE "${out}")
file(MAKE_DIRECTORY "${out}")

# Characters CMake lists treat specially travel as placeholders.
string(ASCII 1 semicolon)
string(ASCII 2 open_bracket)
string(ASCII 3 close_bracket)
function(jh_encode variable)
    string(REPLACE ";" "${semicolon}" text "${${variable}}")
    string(REPLACE "[" "${open_bracket}" text "${text}")
    string(REPLACE "]" "${close_bracket}" text "${text}")
    set(${variable} "${text}" PARENT_SCOPE)
endfunction()
function(jh_decode variable)
    string(REPLACE "${semicolon}" ";" text "${${variable}}")
    string(REPLACE "${open_bracket}" "[" text "${text}")
    string(REPLACE "${close_bracket}" "]" text "${text}")
    set(${variable} "${text}" PARENT_SCOPE)
endfunction()
# The lines of text, encoded.
function(jh_lines variable text)
    jh_encode(text)
    string(REGEX MATCHALL "[^\r\n]+" lines "${text}")
    set(${variable} "${lines}" PARENT_SCOPE)
endfunction()

# ── Configuration ────────────────────────────────────────────────────────────
set(config_file "config/tooling/complexity.json")
file(READ "${root}/${config_file}" config)
function(jh_config_list variable key)
    string(JSON count LENGTH "${config}" "${key}")
    set(items "")
    if(count GREATER 0)
        math(EXPR last "${count} - 1")
        foreach(index RANGE ${last})
            string(JSON item GET "${config}" "${key}" ${index})
            list(APPEND items "${item}")
        endforeach()
    endif()
    set(${variable} "${items}" PARENT_SCOPE)
endfunction()
jh_config_list(roots roots)
jh_config_list(extensions extensions)
jh_config_list(excluded_parts excludedPathParts)
jh_config_list(excluded_prefixes excludedPrefixes)
string(JSON limit GET "${config}" cyclomaticLimit)
string(JSON baseline_name GET "${config}" baseline)
if(NOT limit MATCHES "^[0-9]+$" OR roots STREQUAL "" OR extensions STREQUAL "")
    message(FATAL_ERROR "${config_file} needs roots, extensions and an integer cyclomaticLimit")
endif()

# ── Selected files ───────────────────────────────────────────────────────────
set(files "")
foreach(directory IN LISTS roots)
    if(NOT IS_DIRECTORY "${root}/${directory}")
        message(FATAL_ERROR "${config_file}: the root ${directory} does not exist")
    endif()
    file(GLOB_RECURSE found LIST_DIRECTORIES false RELATIVE "${root}" "${root}/${directory}/*")
    foreach(path IN LISTS found)
        get_filename_component(extension "${path}" LAST_EXT)
        if(NOT extension IN_LIST extensions)
            continue()
        endif()
        string(REPLACE "/" ";" parts "${path}")
        set(skip FALSE)
        foreach(part IN LISTS excluded_parts)
            if(part IN_LIST parts)
                set(skip TRUE)
            endif()
        endforeach()
        foreach(prefix IN LISTS excluded_prefixes)
            string(FIND "${path}" "${prefix}" position)
            if(position EQUAL 0)
                set(skip TRUE)
            endif()
        endforeach()
        if(NOT skip)
            list(APPEND files "${path}")
        endif()
    endforeach()
endforeach()
list(REMOVE_DUPLICATES files)
list(SORT files)
list(LENGTH files file_count)
if(file_count EQUAL 0)
    message(FATAL_ERROR "${config_file} selects no files")
endif()
string(REPLACE ";" "\n" listing "${files}")
file(WRITE "${out}/files.txt" "${listing}\n")
foreach(path IN LISTS files)
    string(MD5 hash "${path}")
    set(selected_${hash} TRUE)
endforeach()

# Keeps the highest value of each metric, file and function.
set(keys "")
macro(jh_record metric path name value)
    set(_key "${metric}\t${path}\t${name}")
    string(MD5 _hash "${_key}")
    if(NOT DEFINED current_${_hash})
        list(APPEND keys "${_key}")
        set(current_${_hash} "${value}")
    elseif(${value} GREATER ${current_${_hash}})
        set(current_${_hash} "${value}")
    endif()
endmacro()

# ── Metrix++: cyclomatic complexity ──────────────────────────────────────────
set(database "${out}/metrixpp.db")
execute_process(COMMAND "${JH_METRIXPP}" collect "--db-file=${database}" --log-level=WARNING
        --std.code.complexity.cyclomatic --std.code.lines.code -- ${files}
    WORKING_DIRECTORY "${root}" RESULT_VARIABLE code
    OUTPUT_VARIABLE output ERROR_VARIABLE output)
file(WRITE "${out}/metrixpp_collect.log" "${output}")
if(NOT code STREQUAL "0")
    message(FATAL_ERROR "Metrix++ collect failed (${code}):\n${output}")
endif()
execute_process(COMMAND "${JH_METRIXPP}" export "--db-file=${database}" --log-level=WARNING
    WORKING_DIRECTORY "${root}" RESULT_VARIABLE code
    OUTPUT_FILE "${out}/metrixpp.csv" ERROR_VARIABLE output)
if(NOT code STREQUAL "0")
    message(FATAL_ERROR "Metrix++ export failed (${code}):\n${output}")
endif()
# Every measured file has one global region.
file(STRINGS "${out}/metrixpp.csv" globals REGEX "^[^,]+,__global__,global,")
list(LENGTH globals measured)
if(NOT measured EQUAL file_count)
    message(FATAL_ERROR "Metrix++ measured ${measured} of the ${file_count} selected files; "
        "see ${out}/metrixpp.csv and ${out}/files.txt")
endif()
execute_process(COMMAND "${JH_METRIXPP}" limit "--db-file=${database}" --log-level=WARNING
        "--max-limit=std.code.complexity:cyclomatic:${limit}"
    WORKING_DIRECTORY "${root}" RESULT_VARIABLE code
    OUTPUT_VARIABLE output ERROR_VARIABLE errors)
file(WRITE "${out}/metrixpp_limit.log" "${output}${errors}")
jh_lines(lines "${output}")
set(reported 0)
set(region "")
foreach(line IN LISTS lines)
    if(line MATCHES "^\\./(.+):[0-9]+: warning: Metric 'std\\.code\\.complexity:cyclomatic' for region '(.*)' exceeds the limit\\.$")
        set(path "${CMAKE_MATCH_1}")
        set(region "${CMAKE_MATCH_2}")
        math(EXPR reported "${reported} + 1")
    elseif(line MATCHES "^[ \t]*Metric value[ \t]*: ([0-9]+)(\\.0)?$" AND NOT region STREQUAL "")
        string(MD5 hash "${path}")
        if(NOT selected_${hash})
            message(FATAL_ERROR "Metrix++ reported ${path}, which is not a selected file")
        endif()
        jh_record(cyclomatic "${path}" "${region}" "${CMAKE_MATCH_1}")
        set(region "")
    endif()
endforeach()
# limit exits with the number of functions it reports; the system keeps the
# low byte of it.
math(EXPR expected "${reported} % 256")
if(NOT code STREQUAL "${expected}" OR NOT region STREQUAL "")
    message(FATAL_ERROR "Metrix++ limit exited with ${code} after reporting ${reported} functions; "
        "see ${out}/metrixpp_limit.log")
endif()

# ── clang-tidy: cognitive complexity ─────────────────────────────────────────
set(thresholds "")
set(problems "")
set(check "readability-function-cognitive-complexity")
foreach(log IN LISTS JH_TIDY_LOGS)
    if(NOT EXISTS "${log}")
        message(FATAL_ERROR "Missing clang-tidy log ${log}")
    endif()
    file(READ "${log}" text)
    jh_lines(lines "${text}")
    foreach(line IN LISTS lines)
        if(NOT line MATCHES ":[0-9]+:[0-9]+: (warning|error): ")
            continue()
        endif()
        if(NOT line MATCHES "^(.+):[0-9]+:[0-9]+: warning: (function '(.*)'|lambda) has cognitive complexity of ([0-9]+) \\(threshold ([0-9]+)\\) ${open_bracket}${check}${close_bracket}$")
            list(APPEND problems "${line}")
            continue()
        endif()
        set(path "${CMAKE_MATCH_1}")
        set(name "${CMAKE_MATCH_3}")
        if(CMAKE_MATCH_2 STREQUAL "lambda")
            set(name "(lambda)")
        endif()
        set(value "${CMAKE_MATCH_4}")
        list(APPEND thresholds "${CMAKE_MATCH_5}")
        cmake_path(SET path NORMALIZE "${path}")
        foreach(prefix IN LISTS root_prefixes)
            string(FIND "${path}" "${prefix}" position)
            if(position EQUAL 0)
                string(LENGTH "${prefix}" length)
                string(SUBSTRING "${path}" ${length} -1 relative)
                string(MD5 hash "${relative}")
                if(selected_${hash})
                    jh_record(cognitive "${relative}" "${name}" "${value}")
                endif()
                break()
            endif()
        endforeach()
    endforeach()
endforeach()
if(NOT problems STREQUAL "")
    list(LENGTH problems count)
    list(SUBLIST problems 0 20 shown)
    string(REPLACE ";" "\n" shown "${shown}")
    jh_decode(shown)
    message(FATAL_ERROR "clang-tidy reported ${count} diagnostics other than ${check}; "
        "the cognitive complexity of those files is incomplete:\n${shown}")
endif()
list(REMOVE_DUPLICATES thresholds)
list(LENGTH thresholds count)
if(count GREATER 1)
    message(FATAL_ERROR "The clang-tidy runs used different thresholds: ${thresholds}")
endif()
set(threshold "${thresholds}")
if(threshold STREQUAL "")
    set(threshold "the .clang-tidy threshold")
endif()

# ── Baseline ─────────────────────────────────────────────────────────────────
set(baseline_keys "")
set(baseline_file "${root}/${baseline_name}")
if(EXISTS "${baseline_file}")
    file(READ "${baseline_file}" text)
    jh_lines(lines "${text}")
    foreach(line IN LISTS lines)
        if(line MATCHES "^#")
            continue()
        endif()
        if(NOT line MATCHES "^((cyclomatic|cognitive)\t[^\t]+\t[^\t]+)\t([0-9]+)$")
            jh_decode(line)
            message(FATAL_ERROR "${baseline_name}: malformed line '${line}'")
        endif()
        set(key "${CMAKE_MATCH_1}")
        string(MD5 hash "${key}")
        if(DEFINED baseline_${hash})
            jh_decode(key)
            message(FATAL_ERROR "${baseline_name}: '${key}' appears twice")
        endif()
        set(baseline_${hash} "${CMAKE_MATCH_3}")
        list(APPEND baseline_keys "${key}")
    endforeach()
endif()

set(added "")
set(increased "")
set(decreased "")
set(removed "")
set(measured_lines "")
set(ranked "")
foreach(key IN LISTS keys)
    string(MD5 hash "${key}")
    set(value "${current_${hash}}")
    list(APPEND measured_lines "${key}\t${value}")
    string(LENGTH "${value}" length)
    math(EXPR padding "8 - ${length}")
    string(REPEAT "0" ${padding} zeros)
    list(APPEND ranked "${zeros}${value}\t${key}")
    if(NOT DEFINED baseline_${hash})
        list(APPEND added "${key}\t${value}")
    elseif(value GREATER baseline_${hash})
        list(APPEND increased "${key}\t${baseline_${hash}} -> ${value}")
    elseif(value LESS baseline_${hash})
        list(APPEND decreased "${key}\t${baseline_${hash}} -> ${value}")
    endif()
endforeach()
foreach(key IN LISTS baseline_keys)
    string(MD5 hash "${key}")
    if(NOT DEFINED current_${hash})
        list(APPEND removed "${key}\t${baseline_${hash}}")
    endif()
endforeach()

list(SORT measured_lines)
string(REPLACE ";" "\n" text "${measured_lines}")
jh_decode(text)
if(NOT text STREQUAL "")
    string(APPEND text "\n")
endif()
file(WRITE "${out}/complexity_baseline.tsv"
    "# Functions above the limits of the complexity stage (runalltests.sh --stage\n"
    "# complexity): metric, path, function and value, separated by tabs.\n"
    "# cyclomatic: Metrix++ decision points above cyclomaticLimit in\n"
    "# config/tooling/complexity.json; cognitive: clang-tidy\n"
    "# readability-function-cognitive-complexity above its .clang-tidy threshold.\n"
    "# Written by scripts/jh_complexity.cmake: after an intended change, replace\n"
    "# this file with complexity_baseline.tsv from the stage output.\n"
    "${text}")

# ── Report ───────────────────────────────────────────────────────────────────
function(jh_section variable title)
    set(items "${${variable}}")
    list(LENGTH items count)
    set(text "")
    if(count GREATER 0)
        list(SORT items)
        string(REPLACE ";" "\n  " body "${items}")
        jh_decode(body)
        string(REPLACE "\t" "  " body "${body}")
        set(text "${title} (${count}):\n  ${body}\n")
    endif()
    set(section "${text}" PARENT_SCOPE)
endfunction()
function(jh_highest metric)
    set(items "${ranked}")
    list(FILTER items INCLUDE REGEX "^[0-9]+\t${metric}\t")
    list(SORT items ORDER DESCENDING)
    list(LENGTH items count)
    if(count GREATER 10)
        list(SUBLIST items 0 10 items)
    endif()
    set(text "")
    foreach(item IN LISTS items)
        string(REGEX REPLACE "^0*([0-9]+)\t${metric}\t([^\t]+)\t(.*)$" "  \\1  \\2  \\3\n" line "${item}")
        jh_decode(line)
        string(APPEND text "${line}")
    endforeach()
    set(highest "${text}" PARENT_SCOPE)
endfunction()

set(summary "")
foreach(metric IN ITEMS cyclomatic cognitive)
    set(items "${keys}")
    list(FILTER items INCLUDE REGEX "^${metric}\t")
    list(LENGTH items count_${metric})
endforeach()
string(APPEND summary
    "Complexity of ${file_count} files selected by ${config_file}\n"
    "cyclomatic (Metrix++ decision points above ${limit}): ${count_cyclomatic} functions\n"
    "cognitive (clang-tidy, above ${threshold}): ${count_cognitive} functions\n")
foreach(metric IN ITEMS cognitive cyclomatic)
    jh_highest(${metric})
    if(NOT highest STREQUAL "")
        string(APPEND summary "Highest ${metric}:\n${highest}")
    endif()
endforeach()
set(failures "")
jh_section(added "Newly above a limit")
string(APPEND failures "${section}")
jh_section(increased "More complex than the baseline")
string(APPEND failures "${section}")
set(notes "")
jh_section(decreased "Simpler than the baseline")
string(APPEND notes "${section}")
jh_section(removed "No longer above a limit")
string(APPEND notes "${section}")
file(WRITE "${out}/report.txt" "${summary}${failures}${notes}")

set(update "replace ${baseline_name} with ${out}/complexity_baseline.tsv")
if(failures STREQUAL "")
    if(notes STREQUAL "")
        message("${summary}The functions above the limits match ${baseline_name}.")
    else()
        message("${summary}${notes}No function is newly above a limit or more complex. "
            "To record the lower values, ${update}.")
    endif()
    return()
endif()
message("${summary}${failures}${notes}Simplify the functions newly above a limit or grown "
    "more complex. Accepting them instead takes a deliberate decision: then ${update}.")
message(FATAL_ERROR "Functions are newly above a complexity limit or more complex than "
    "${baseline_name}.")
