include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/jh_project_features.cmake")
# An empty keyword value, such as VARIANT "" from the dispatcher, is an empty
# string; every reader below tests it with STREQUAL "".
if(POLICY CMP0174)
    cmake_policy(SET CMP0174 NEW)
endif()

# jh_config_glob(<out-var> <config dir> <file name>)
#
# A CONFIGURE_DEPENDS pattern for a file in a configuration directory.
# VerifyGlobs.cmake records the pattern as CMake code, where a backslash of a
# Windows path starts an escape sequence; elsewhere a backslash is an ordinary
# file name character and stays.
function(jh_config_glob OUT_VAR CONFIG_DIR NAME)
    set(_jh_cg_dir "${CONFIG_DIR}")
    if(CMAKE_HOST_WIN32)
        file(TO_CMAKE_PATH "${_jh_cg_dir}" _jh_cg_dir)
    endif()
    set(${OUT_VAR} "${_jh_cg_dir}/${NAME}" PARENT_SCOPE)
endfunction()

# The project's hal_project_config.h evaluated by jh config cmake for
# one target and variant, exactly as the compiler sees it before the HAL
# headers. Every build reads project configuration through these helpers.

# _jh_normal_path(<out-var> <path>)
#
# path absolute without . and .. components and without a trailing
# separator, as CMake records the files it reads: Ninja rejects one file under
# two spellings (a root such as link_libraries/x/../..). Windows separators
# become /; elsewhere a backslash is an ordinary file name character and stays.
function(_jh_normal_path OUT_VAR PATH)
    set(_jh_np_path "${PATH}")
    if(CMAKE_HOST_WIN32)
        file(TO_CMAKE_PATH "${_jh_np_path}" _jh_np_path)
    endif()
    # a/b/.. normalizes to a/, which a joined name would turn into a//name.
    cmake_path(ABSOLUTE_PATH _jh_np_path NORMALIZE)
    if(NOT _jh_np_path MATCHES "^(/|[A-Za-z]:/)$")
        string(REGEX REPLACE "/+$" "" _jh_np_path "${_jh_np_path}")
    endif()
    set(${OUT_VAR} "${_jh_np_path}" PARENT_SCOPE)
endfunction()

# _jh_tool_configure_depends(<JaszczurHAL root> <jh executable>)
#
# The generators run with this jh, so the build reconfigures when the
# executable changes and when the inputs of its bootstrap key below root
# change (tools/jh and JH_TOOL_INPUTS): new sources need another jh, which
# configure then verifies. Once per root and tool in a directory.
function(_jh_tool_configure_depends ROOT TOOL)
    if(CMAKE_SCRIPT_MODE_FILE)
        return()
    endif()
    _jh_normal_path(_jh_td_root "${ROOT}")
    _jh_normal_path(_jh_td_tool "${TOOL}")
    get_property(_jh_td_seen DIRECTORY PROPERTY JH_TOOL_CONFIGURE_DEPENDS)
    if("${_jh_td_root}|${_jh_td_tool}" IN_LIST _jh_td_seen)
        return()
    endif()
    set_property(DIRECTORY APPEND PROPERTY JH_TOOL_CONFIGURE_DEPENDS
        "${_jh_td_root}|${_jh_td_tool}")
    set(_jh_td_files "${_jh_td_tool}")
    if(EXISTS "${_jh_td_root}/scripts/jh_tool_inputs.cmake")
        include("${_jh_td_root}/scripts/jh_tool_inputs.cmake")
        foreach(_jh_td_input IN LISTS JH_TOOL_INPUTS)
            if(EXISTS "${_jh_td_root}/${_jh_td_input}")
                list(APPEND _jh_td_files "${_jh_td_root}/${_jh_td_input}")
            endif()
        endforeach()
    endif()
    jh_config_glob(_jh_td_pattern "${_jh_td_root}/tools/jh" "*")
    file(GLOB_RECURSE _jh_td_sources CONFIGURE_DEPENDS "${_jh_td_pattern}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        ${_jh_td_files} ${_jh_td_sources})
endfunction()

# jh_project_config_tool(<out-var> <JaszczurHAL root> <scratch dir>)
#
# The jh host CLI that evaluates the header. Configure never builds it: it
# takes JH_EXECUTABLE from the environment (jh-vscode, the examples dispatcher
# and the gate pass it) unless JH_EXECUTABLE_ROOT names another checkout, or
# the one scripts/jh_bootstrap.cmake verifies as built from these sources by
# runmefirst, the gate or scripts/jh. Either way the build depends on the
# tool (_jh_tool_configure_depends).
function(jh_project_config_tool OUT_VAR ROOT SCRATCH)
    if(DEFINED ENV{JH_EXECUTABLE} AND EXISTS "$ENV{JH_EXECUTABLE}")
        set(_jh_pt_same TRUE)
        if(DEFINED ENV{JH_EXECUTABLE_ROOT} AND NOT "$ENV{JH_EXECUTABLE_ROOT}" STREQUAL "")
            file(REAL_PATH "$ENV{JH_EXECUTABLE_ROOT}" _jh_pt_given)
            file(REAL_PATH "${ROOT}" _jh_pt_root)
            if(NOT _jh_pt_given STREQUAL _jh_pt_root)
                set(_jh_pt_same FALSE)
            endif()
        endif()
        if(_jh_pt_same)
            _jh_tool_configure_depends("${ROOT}" "$ENV{JH_EXECUTABLE}")
            set(${OUT_VAR} "$ENV{JH_EXECUTABLE}" PARENT_SCOPE)
            return()
        endif()
    endif()
    include("${ROOT}/cmake/jh_jhbase.cmake")
    jh_native_installer_enabled(_jh_native)
    # Callers may share a generated-header directory. Keep the bootstrap
    # reply private to this invocation and out of the published files.
    string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef _jh_pt_nonce)
    set(_jh_pt_result "${SCRATCH}/jh-tool-${_jh_pt_nonce}.txt")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" "-DJH_ROOT=${ROOT}" -DJH_VERIFY_ONLY=ON
            "-DJH_WITH_INSTALLER=${_jh_native}"
            "-DJH_RESULT_FILE=${_jh_pt_result}" -P "${ROOT}/scripts/jh_bootstrap.cmake"
        RESULT_VARIABLE _jh_pt_code
        OUTPUT_VARIABLE _jh_pt_output
        ERROR_VARIABLE _jh_pt_output)
    if(NOT _jh_pt_code EQUAL 0 OR NOT EXISTS "${_jh_pt_result}")
        file(REMOVE "${_jh_pt_result}")
        string(STRIP "${_jh_pt_output}" _jh_pt_output)
        message(FATAL_ERROR "Project configuration needs the jh host CLI: ${_jh_pt_output}")
    endif()
    file(STRINGS "${_jh_pt_result}" _jh_pt_lines LIMIT_COUNT 1 ENCODING UTF-8)
    file(REMOVE "${_jh_pt_result}")
    _jh_tool_configure_depends("${ROOT}" "${_jh_pt_lines}")
    set(${OUT_VAR} "${_jh_pt_lines}" PARENT_SCOPE)
endfunction()

function(jh_verify_freertos_kernel ROOT DIRECTORY)
    include("${ROOT}/cmake/jh_jhbase.cmake")
    jh_native_installer_enabled(_jh_native)
    if(_jh_native)
        jh_project_config_tool(_jh "${ROOT}" "${CMAKE_CURRENT_BINARY_DIR}")
        execute_process(
            COMMAND "${_jh}" components ensure --root "${ROOT}" --name freertos
                --component-dir "${DIRECTORY}" --check
            RESULT_VARIABLE _jh_status)
        if(NOT _jh_status EQUAL 0)
            message(FATAL_ERROR
                "FreeRTOS-Kernel at ${DIRECTORY} failed verification. "
                "Run scripts/ensure_freertos_kernel.sh --enable.")
        endif()
        message(STATUS "FreeRTOS-Kernel synchronized at ${DIRECTORY}")
    else()
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        include("${ROOT}/cmake/jh_version_pins.cmake")
        jh_read_version_pin("${ROOT}/third_party/freertos_core_version.conf"
            FREERTOS_KERNEL_DIR _jh_kernel_default)
        get_filename_component(_jh_kernel_default "${_jh_kernel_default}"
            ABSOLUTE BASE_DIR "${ROOT}")
        set(_jh_kernel_args "")
        if(NOT DIRECTORY STREQUAL _jh_kernel_default)
            list(APPEND _jh_kernel_args --kernel-dir "${DIRECTORY}")
        endif()
        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E env JH_WITH_INSTALLER=OFF
                "JH_COMPONENT_PYTHON=${Python3_EXECUTABLE}"
                "${CMAKE_COMMAND}" -P "${ROOT}/scripts/jh_components.cmake" --
                component freertos --enable --repo-root "${ROOT}" ${_jh_kernel_args}
            RESULT_VARIABLE _jh_status)
        if(NOT _jh_status EQUAL 0)
            message(FATAL_ERROR "Failed to prepare FreeRTOS-Kernel at ${DIRECTORY}")
        endif()
    endif()
endfunction()

# Hand JH_PROJECT_CONFIG_VARIABLES, the variables it names,
# JH_PROJECT_CONFIG_LOADED and the extra names in ARGN from a reading function
# to its caller; a name the function left undefined is unset there too.
macro(_jh_project_config_export)
    foreach(_jh_pc_variable IN LISTS JH_PROJECT_CONFIG_VARIABLES ITEMS
            JH_PROJECT_CONFIG_VARIABLES JH_PROJECT_CONFIG_LOADED ${ARGN})
        if(DEFINED ${_jh_pc_variable})
            set(${_jh_pc_variable} "${${_jh_pc_variable}}" PARENT_SCOPE)
        else()
            unset(${_jh_pc_variable} PARENT_SCOPE)
        endif()
    endforeach()
endmacro()

# jh_read_project_config(ROOT <JaszczurHAL root> CONFIG_DIR <dir>
#     TARGET <registry id> OUTPUT_DIR <dir> [VARIANT <id>]
#     [HARDWARE_HEADER <generated jh_hardware.h>]
#     [DEFINES <NAME or NAME=VALUE>...])
#
# DEFINES are the -D values a static library build passes; a project build
# selects a VARIANT instead. A device tree build names its HARDWARE_HEADER,
# which the reader loads before the header like the hook does. Sets in the caller's scope JH_PROJECT_FEATURES,
# JH_PROJECT_DEFINITIONS (to compile with), JH_PROJECT_TARGETS,
# JH_PROJECT_VARIANTS, JH_PROJECT_VARIANT and the macro values read through
# jh_project_defined() and jh_project_value(). A function, so arguments such
# as Windows paths reach it unchanged. The build reconfigures when a file the
# reader read changes or the header appears.
function(jh_read_project_config)
    cmake_parse_arguments(PARSE_ARGV 0 _JH_PC ""
        "ROOT;CONFIG_DIR;TARGET;VARIANT;OUTPUT_DIR;HARDWARE_HEADER" "DEFINES")
    file(MAKE_DIRECTORY "${_JH_PC_OUTPUT_DIR}")
    jh_project_config_tool(_jh_pc_tool "${_JH_PC_ROOT}" "${_JH_PC_OUTPUT_DIR}")
    set(_jh_pc_command
        "${_jh_pc_tool}" config cmake --root "${_JH_PC_ROOT}"
        --target "${_JH_PC_TARGET}"
        --output "${_JH_PC_OUTPUT_DIR}/jh_project_config.cmake")
    if(NOT "${_JH_PC_CONFIG_DIR}" STREQUAL "")
        list(APPEND _jh_pc_command --config-dir "${_JH_PC_CONFIG_DIR}")
    endif()
    # A variant id is any C identifier, including CMake false constants.
    if(NOT "${_JH_PC_VARIANT}" STREQUAL "")
        list(APPEND _jh_pc_command --variant "${_JH_PC_VARIANT}")
    endif()
    foreach(_jh_pc_define IN LISTS _JH_PC_DEFINES)
        list(APPEND _jh_pc_command "--define=${_jh_pc_define}")
    endforeach()
    if(NOT "${_JH_PC_HARDWARE_HEADER}" STREQUAL "")
        list(APPEND _jh_pc_command --hardware-header "${_JH_PC_HARDWARE_HEADER}")
    endif()
    execute_process(
        COMMAND ${_jh_pc_command}
        RESULT_VARIABLE _jh_pc_result
        ERROR_VARIABLE _jh_pc_error)
    if(NOT _jh_pc_result EQUAL 0)
        string(STRIP "${_jh_pc_error}" _jh_pc_error)
        message(FATAL_ERROR "Project configuration failed: ${_jh_pc_error}")
    endif()
    include("${_JH_PC_OUTPUT_DIR}/jh_project_config.cmake")
    if(NOT CMAKE_SCRIPT_MODE_FILE AND NOT "${_JH_PC_CONFIG_DIR}" STREQUAL "")
        jh_config_glob(_jh_pc_pattern "${_JH_PC_CONFIG_DIR}" hal_project_config.h)
        file(GLOB _jh_pc_header CONFIGURE_DEPENDS "${_jh_pc_pattern}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
            ${JH_PROJECT_CONFIG_FILES})
    endif()
    set(JH_PROJECT_CONFIG_LOADED TRUE)
    _jh_project_config_export()
endfunction()

# jh_read_library_config(ROOT <root> TARGET <id> OUTPUT_DIR <dir>
#     DEFINES <library -D values>...)
#
# A static library build: its -D inputs and HAL_ENABLE_* CMake variables,
# normalized into EXTRA_HAL_DEFINES, plus the optional project header from
# HAL_PROJECT_CONFIG_DIR (one directory). Sets JH_PROJECT_* like
# jh_read_project_config(), EXTRA_HAL_DEFINES and JH_REQUESTED_FEATURES /
# JH_RESOLVED_FEATURES in the caller's scope.
function(jh_read_library_config)
    cmake_parse_arguments(PARSE_ARGV 0 _JH_LC ""
        "ROOT;TARGET;OUTPUT_DIR" "DEFINES")
    list(LENGTH HAL_PROJECT_CONFIG_DIR _jh_lc_config_dirs)
    if(_jh_lc_config_dirs GREATER 1)
        message(FATAL_ERROR
            "HAL_PROJECT_CONFIG_DIR names one directory, got "
            "'${HAL_PROJECT_CONFIG_DIR}'")
    endif()
    jh_merge_library_defines(EXTRA_HAL_DEFINES ${_JH_LC_DEFINES})
    jh_read_project_config(
        ROOT "${_JH_LC_ROOT}"
        CONFIG_DIR "${HAL_PROJECT_CONFIG_DIR}"
        TARGET "${_JH_LC_TARGET}"
        OUTPUT_DIR "${_JH_LC_OUTPUT_DIR}"
        DEFINES ${EXTRA_HAL_DEFINES})
    jh_resolve_feature_defines(
        JH_REQUESTED_FEATURES JH_RESOLVED_FEATURES ${JH_PROJECT_FEATURES})
    _jh_project_config_export(
        EXTRA_HAL_DEFINES JH_REQUESTED_FEATURES JH_RESOLVED_FEATURES)
endfunction()

# jh_merge_library_defines(<out-var> <definitions>...)
#
# The -D inputs of a static library build with its HAL_ENABLE_* CMake
# variables, normalized. The build merges several lists (target defaults,
# --freertos, all features, HAL_ENABLE_* variables), so a feature can arrive
# twice and in both spellings. The first one stays as written; the reader then
# reports repeats only in the project's own configuration.
function(jh_merge_library_defines OUT_VAR)
    jh_collect_cmake_feature_defines(_jh_md_cmake_features)
    jh_normalize_feature_defines(_jh_md_defines ${ARGN} ${_jh_md_cmake_features})
    set(_jh_md_result "")
    set(_jh_md_seen "")
    foreach(_jh_md_define IN LISTS _jh_md_defines)
        string(REGEX REPLACE "^(HAL_(ENABLE|DISABLE)_[A-Z0-9_]+)=1$" "\\1"
            _jh_md_key "${_jh_md_define}")
        list(FIND _jh_md_seen "${_jh_md_key}" _jh_md_index)
        if(_jh_md_index EQUAL -1)
            list(APPEND _jh_md_seen "${_jh_md_key}")
            list(APPEND _jh_md_result "${_jh_md_define}")
        endif()
    endforeach()
    set(${OUT_VAR} ${_jh_md_result} PARENT_SCOPE)
endfunction()

function(_jh_project_require_certain NAME)
    if(NOT JH_PROJECT_CONFIG_LOADED)
        message(FATAL_ERROR
            "jh_read_project_config() must run before reading ${NAME}")
    endif()
    if(DEFINED JH_PROJECT_UNCERTAIN_${NAME})
        message(FATAL_ERROR
            "[JH-CFG-SCOPE] ${JH_PROJECT_CONFIG_HEADER}: ${NAME} depends on "
            "${JH_PROJECT_UNCERTAIN_${NAME}}, which the build does not pass "
            "to the compiler before this header")
    endif()
endfunction()

# TRUE when the evaluated configuration defines NAME.
function(jh_project_defined OUT_VAR NAME)
    _jh_project_require_certain("${NAME}")
    list(FIND JH_PROJECT_MACROS "${NAME}" _jh_index)
    if(_jh_index EQUAL -1)
        set(${OUT_VAR} FALSE PARENT_SCOPE)
    else()
        set(${OUT_VAR} TRUE PARENT_SCOPE)
    endif()
endfunction()

# Value of NAME: the integer when it evaluates to one, otherwise its text;
# empty when NAME is not defined. A value built from names the configuration
# does not define (SDK macros, C symbols) exists only for the compiler.
function(jh_project_value OUT_VAR NAME)
    _jh_project_require_certain("${NAME}")
    if(DEFINED JH_PROJECT_UNRESOLVED_${NAME})
        message(FATAL_ERROR
            "[JH-CFG-SCOPE] ${JH_PROJECT_CONFIG_HEADER}: the value of ${NAME} "
            "uses ${JH_PROJECT_UNRESOLVED_${NAME}}, which the project "
            "configuration does not define, so the build cannot read it; "
            "give ${NAME} a value the header computes itself")
    endif()
    if(DEFINED JH_PROJECT_RANGE_${NAME})
        message(FATAL_ERROR
            "[JH-CFG-SCOPE] ${JH_PROJECT_CONFIG_HEADER}: the value of ${NAME} "
            "(${JH_PROJECT_RANGE_${NAME}}) exceeds the signed 64-bit range of "
            "jh, so the build cannot read it")
    endif()
    if(DEFINED JH_PROJECT_LIMIT_${NAME})
        message(FATAL_ERROR
            "${JH_PROJECT_LIMIT_${NAME}}, so the build cannot read the value "
            "of ${NAME}")
    endif()
    if(DEFINED JH_PROJECT_INT_${NAME})
        set(${OUT_VAR} "${JH_PROJECT_INT_${NAME}}" PARENT_SCOPE)
    elseif(DEFINED JH_PROJECT_DEFINE_${NAME})
        set(${OUT_VAR} "${JH_PROJECT_DEFINE_${NAME}}" PARENT_SCOPE)
    else()
        set(${OUT_VAR} "" PARENT_SCOPE)
    endif()
endfunction()

# TRUE when the build defines NAME: the project configuration (header and its
# -D inputs) or the board's compile definitions passed as ARGN.
function(jh_build_defined OUT_VAR NAME)
    jh_project_defined(_jh_defined "${NAME}")
    if(NOT _jh_defined)
        foreach(_jh_definition IN LISTS ARGN)
            if("${_jh_definition}" STREQUAL "${NAME}" OR
               "${_jh_definition}" MATCHES "^${NAME}=")
                set(_jh_defined TRUE)
            endif()
        endforeach()
    endif()
    set(${OUT_VAR} ${_jh_defined} PARENT_SCOPE)
endfunction()

# Value of NAME for the build, from the project configuration or else from the
# board's compile definitions passed as ARGN. A board value keeps no C integer
# suffix (u, U, l, L), so the linker can take it. Empty when undefined.
function(jh_build_define_value OUT_VAR NAME)
    jh_project_defined(_jh_defined "${NAME}")
    if(_jh_defined)
        jh_project_value(_jh_value "${NAME}")
        set(${OUT_VAR} "${_jh_value}" PARENT_SCOPE)
        return()
    endif()
    set(_jh_value "")
    foreach(_jh_definition IN LISTS ARGN)
        if("${_jh_definition}" MATCHES "^${NAME}=(.+)$")
            set(_jh_value "${CMAKE_MATCH_1}")
        endif()
    endforeach()
    string(REGEX REPLACE "[uUlL]+$" "" _jh_value "${_jh_value}")
    set(${OUT_VAR} "${_jh_value}" PARENT_SCOPE)
endfunction()

# Split a definition list into its plain definitions and its HAL feature
# definitions. The compiler gets both; feature selection and its checks take
# features only from the project configuration, which already applied the
# header to the feature definitions (a header may #undef one).
function(jh_split_project_definitions PLAIN_OUT FEATURE_OUT)
    set(_jh_plain ${ARGN})
    set(_jh_features ${ARGN})
    set(_jh_feature_regex "^(-D)?HAL_(ENABLE|DISABLE)_[A-Z0-9_]+(=.*)?$")
    list(FILTER _jh_plain EXCLUDE REGEX "${_jh_feature_regex}")
    list(FILTER _jh_features INCLUDE REGEX "${_jh_feature_regex}")
    set(${PLAIN_OUT} ${_jh_plain} PARENT_SCOPE)
    set(${FEATURE_OUT} ${_jh_features} PARENT_SCOPE)
endfunction()
