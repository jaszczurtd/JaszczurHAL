if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
    cmake_minimum_required(VERSION 3.22)
endif()
include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/jh_jhbase.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/jh_version_pins.cmake")

function(jh_bearssl_directory OUT_DIR)
    jh_dependency_root(_jh_bearssl_dependencies)
    set(${OUT_DIR} "${_jh_bearssl_dependencies}/third_party/BearSSL"
        PARENT_SCOPE)
endfunction()

# Stop unless the checkout holds the unmodified sources of the pin. The host
# tool jh calls it, as its other source dependencies are verified.
# JH_VERIFY_JHBASE_DIR names the jhbase checkout with the checker; without it
# jh_jhbase_dir() gives one.
function(jh_verify_bearssl)
    set(_jh_bearssl_pin
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../third_party/bearssl_version.conf")
    jh_read_version_pin("${_jh_bearssl_pin}" BEARSSL_REPO _jh_bearssl_repo)
    jh_read_version_pin("${_jh_bearssl_pin}" BEARSSL_REF _jh_bearssl_ref)
    jh_bearssl_directory(_jh_bearssl_root)
    if(NOT DEFINED JH_VERIFY_JHBASE_DIR)
        jh_jhbase_dir(JH_VERIFY_JHBASE_DIR)
    endif()
    include("${JH_VERIFY_JHBASE_DIR}/cmake/git_dependency.cmake")
    jb_check_git_dependency("${_jh_bearssl_root}" "${_jh_bearssl_repo}"
        "${_jh_bearssl_ref}" _jh_bearssl_error)
    if(NOT _jh_bearssl_error STREQUAL "")
        message(FATAL_ERROR "${_jh_bearssl_error}. Run scripts/ensure_bearssl.sh")
    endif()
endfunction()

# Verify the checkout now and before every build of TARGET_NAME, and configure
# again when the pin changes. A build reads the checkouts that the
# configuration found.
function(jh_verify_bearssl_for TARGET_NAME)
    jh_jhbase_dir(JH_VERIFY_JHBASE_DIR)
    jh_verify_bearssl()
    jh_dependency_root(_jh_bearssl_dependencies)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../third_party/bearssl_version.conf")
    add_custom_target(jh_verify_bearssl
        COMMAND "${CMAKE_COMMAND}" -E env
            "JH_DEPENDENCY_ROOT=${_jh_bearssl_dependencies}"
            "${CMAKE_COMMAND}" "-DJH_VERIFY_JHBASE_DIR=${JH_VERIFY_JHBASE_DIR}"
            -P "${CMAKE_CURRENT_FUNCTION_LIST_FILE}"
        COMMENT "Verifying the clean BearSSL pin" VERBATIM)
    add_dependencies(${TARGET_NAME} jh_verify_bearssl)
endfunction()

function(jh_bearssl_source_manifest OUT_SOURCES OUT_INCLUDES)
    jh_bearssl_directory(_jh_bearssl_root)
    if(NOT EXISTS "${_jh_bearssl_root}/inc/bearssl.h" OR
       NOT EXISTS "${_jh_bearssl_root}/LICENSE.txt")
        message(FATAL_ERROR
            "Pinned BearSSL checkout is missing; run "
            "third_party/update_components.sh")
    endif()

    # The checkout is pinned and verified before configuration. Avoid
    # CONFIGURE_DEPENDS: ESP-IDF also evaluates component requirements in
    # script mode, and a permanent VERIFY_GLOBS edge would make the
    # post-build `ninja -n` freshness contract report false pending work.
    file(GLOB_RECURSE _jh_bearssl_upstream_sources
        "${_jh_bearssl_root}/src/*.c")
    if(NOT _jh_bearssl_upstream_sources)
        message(FATAL_ERROR "Pinned BearSSL source set is empty")
    endif()

    set(${OUT_SOURCES} ${_jh_bearssl_upstream_sources} PARENT_SCOPE)
    set(${OUT_INCLUDES}
        "${_jh_bearssl_root}/inc"
        "${_jh_bearssl_root}/src"
        PARENT_SCOPE)
endfunction()

function(jh_add_bearssl_source_library TARGET_NAME)
    jh_bearssl_source_manifest(
        _jh_bearssl_upstream_sources
        _jh_bearssl_include_dirs)
    add_library(${TARGET_NAME} STATIC ${_jh_bearssl_upstream_sources})
    target_include_directories(${TARGET_NAME} PUBLIC
        ${_jh_bearssl_include_dirs})
    set_target_properties(${TARGET_NAME} PROPERTIES
        C_STANDARD 11
        C_STANDARD_REQUIRED ON)
    if(MSVC)
        # Upstream warnings are not ours to fix.
        target_compile_options(${TARGET_NAME} PRIVATE /W0)
    else()
        target_compile_options(${TARGET_NAME} PRIVATE
            -ffunction-sections
            -fdata-sections)
    endif()
    if(JH_ENABLE_SANITIZERS AND CMAKE_C_COMPILER_ID MATCHES "Clang")
        # BearSSL implements C polymorphism through prefix-compatible vtables
        # and uses native unaligned loads on architectures that support them.
        # Clang diagnoses both deliberate upstream optimizations as UB.
        target_compile_options(${TARGET_NAME} PRIVATE
            -fno-sanitize=function,alignment)
    endif()
endfunction()

# Run as a script, as the build of jh does, this file verifies the checkout.
if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
    jh_verify_bearssl()
endif()
