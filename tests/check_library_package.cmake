# Install one HAL build, repair an existing prefix, relocate it, then link
# C and C++ applications using its public headers and archives.
cmake_minimum_required(VERSION 3.22)

foreach(required JH_PACKAGE_BUILD JH_PACKAGE_WORK)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "Missing ${required}")
    endif()
    get_filename_component(${required} "${${required}}" ABSOLUTE)
endforeach()

function(package_cache name output)
    file(STRINGS "${JH_PACKAGE_BUILD}/CMakeCache.txt" entry REGEX "^${name}:[^=]+=")
    # Match once so '=' in compiler flags remains part of the value.
    string(REGEX MATCH "^[^=]+=(.*)$" match "${entry}")
    set(${output} "${CMAKE_MATCH_1}" PARENT_SCOPE)
endfunction()

function(package_compiler language)
    file(GLOB records "${JH_PACKAGE_BUILD}/CMakeFiles/*/CMake${language}Compiler.cmake")
    list(LENGTH records count)
    if(NOT count EQUAL 1)
        message(FATAL_ERROR "Expected one ${language} compiler record, found ${count}")
    endif()
    list(GET records 0 record)
    include("${record}")
    package_cache(CMAKE_${language}_FLAGS flags)
    separate_arguments(options NATIVE_COMMAND "${flags}")
    set(expanded "")
    foreach(option IN LISTS options)
        if(option MATCHES "^@(.+)$")
            file(READ "${CMAKE_MATCH_1}" response)
            separate_arguments(response NATIVE_COMMAND "${response}")
            list(APPEND expanded ${response})
        else()
            list(APPEND expanded "${option}")
        endif()
    endforeach()
    # Keep the machine ABI, without SDK includes, response files or linker specs.
    list(FILTER expanded INCLUDE REGEX "^-m|^-f(no-)?short-enums$|^-fpack-struct")
    list(JOIN expanded " " machine_flags)
    set(JH_PACKAGE_${language}_COMPILER "${CMAKE_${language}_COMPILER}" PARENT_SCOPE)
    set(JH_PACKAGE_${language}_FLAGS "${machine_flags}" PARENT_SCOPE)
endfunction()

package_compiler(C)
package_compiler(CXX)
if(NOT DEFINED JH_PACKAGE_JHBASE_REF)
    file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/../third_party/jhbase_version.conf"
        pin REGEX "^JHBASE_REF=")
    string(REPLACE "JHBASE_REF=" "" JH_PACKAGE_JHBASE_REF "${pin}")
endif()

function(package_run)
    execute_process(COMMAND ${ARGV} RESULT_VARIABLE result
        OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "Package check failed (${result}): ${ARGV}\n${output}\n${error}")
    endif()
endfunction()

set(prefix "${JH_PACKAGE_WORK}/installed")
set(relocated "${JH_PACKAGE_WORK}/relocated prefix")
set(project "${JH_PACKAGE_WORK}/consumer")
file(REMOVE_RECURSE "${JH_PACKAGE_WORK}")
package_run("${CMAKE_COMMAND}" --install "${JH_PACKAGE_BUILD}" --prefix "${prefix}")
set(records "${prefix}/share/JaszczurHAL/generated")
set(hardware_record "share/JaszczurHAL/generated/jh_hardware_config.cmake")
if(EXISTS "${prefix}/${hardware_record}")
    set(device_tree TRUE)
    include("${prefix}/${hardware_record}")
    set(selector "${JH_TARGET_SELECTOR}")
    set(provider "${JH_BOARD_PROVIDER}")
    if("HAL_ENABLE_TLS" IN_LIST JH_BOARD_RESOLVED_FEATURES)
        set(has_tls TRUE)
    endif()
else()
    file(READ "${records}/jh_board_resolved.json" record)
    string(JSON provider GET "${record}" provider)
    string(JSON target GET "${record}" target)
    string(MAKE_C_IDENTIFIER "HAL_TARGET_${target}" selector)
    string(TOUPPER "${selector}" selector)
    string(JSON features GET "${record}" resolvedFeatures)
    if(features MATCHES "\"HAL_ENABLE_TLS\"")
        set(has_tls TRUE)
    endif()
endif()
set(check_tls FALSE)
if(has_tls AND provider MATCHES "^(pico-sdk|jh-stm32-baremetal)$")
    set(check_tls TRUE)
endif()
set(bearssl "${prefix}/lib/libjh_bearssl.a")
set(bearssl_license "${prefix}/share/JaszczurHAL/licenses/BearSSL.txt")
foreach(header abi.h array.h status.h)
    if(NOT EXISTS "${prefix}/include/jb/${header}")
        message(FATAL_ERROR "Installed status header is missing: jb/${header}")
    endif()
endforeach()
file(GLOB_RECURSE headers "${prefix}/include/*.h")
foreach(header IN LISTS headers)
    file(STRINGS "${header}" includes REGEX "^[ \t]*#[ \t]*include[ \t]*[<\"]jb/")
    foreach(include IN LISTS includes)
        string(REGEX MATCH "jb/[^>\"]+" name "${include}")
        if(NOT EXISTS "${prefix}/include/${name}")
            message(FATAL_ERROR "${header} includes ${name}, missing from the package")
        endif()
    endforeach()
endforeach()
# An upgrade must repair an incomplete or damaged status package.
file(WRITE "${prefix}/include/jb/status.h" "#error incomplete installation\n")
file(REMOVE "${prefix}/include/jb/abi.h")
if(check_tls)
    file(REMOVE "${bearssl}" "${bearssl_license}")
else()
    file(WRITE "${bearssl}" "stale BearSSL archive\n")
    file(MAKE_DIRECTORY "${prefix}/share/JaszczurHAL/licenses")
    file(WRITE "${bearssl_license}" "stale BearSSL license\n")
endif()
package_run("${CMAKE_COMMAND}" --install "${JH_PACKAGE_BUILD}" --prefix "${prefix}")
if(check_tls)
    if(NOT EXISTS "${bearssl}" OR NOT EXISTS "${bearssl_license}")
        message(FATAL_ERROR "Installed TLS package is missing BearSSL or its license")
    endif()
elseif(EXISTS "${bearssl}" OR EXISTS "${bearssl_license}")
    message(FATAL_ERROR "A package without a BearSSL companion retained stale files")
endif()
file(RENAME "${prefix}" "${relocated}")

set(source [=[
#include <hal/core/hal_status.h>
#include <hal/core/hal_array.h>
#include <hal/core/hal_math.h>

JB_STATIC_ASSERT(sizeof(hal_status_t) == 4, "status must remain 32 bits");
static const int values[] = {10, 20};
int main(void) {
    hal_status_t status = COUNTOF(values) == 2 ? HAL_OK : HAL_EINVAL;
    return hal_status_is_ok(status) && hal_math_percent_from_value(20, 40) == 50
               ? 0 : 1;
}
]=])
file(MAKE_DIRECTORY "${project}")
file(WRITE "${project}/app.c" "${source}")
file(WRITE "${project}/app.cpp" "${source}")
if(check_tls)
    file(WRITE "${project}/tls.c" [=[
#include <hal/network/tls/hal_tls.h>

#ifdef HAL_TARGET_STM32G474
/* Stand-ins for firmware startup hooks unused by certificate decoding. */
int g474_debug_uart_is_app_owned(void) { return 0; }
void exception_info_discard_last(void) {}
#endif

static const unsigned char der[] = {0x30, 0x00};
static hal_tls_trust_anchor_storage_t storage;
int main(void) {
    return (int)hal_tls_trust_anchor_from_der_ex(der, sizeof(der), &storage);
}
]=])
endif()
# No HAL source path or generator is passed to this independent project.
file(TO_CMAKE_PATH "${relocated}" JH_PACKAGE_PREFIX)
set(consumer [=[
cmake_minimum_required(VERSION 3.22)
project(installed_hal_consumer C CXX)
set(prefix "@JH_PACKAGE_PREFIX@")
find_package(jhbase 0.1 REQUIRED CONFIG
    PATHS "${prefix}/lib/cmake/jhbase" NO_DEFAULT_PATH)
math(EXPR bits "${CMAKE_SIZEOF_VOID_P} * 8")
if(NOT jhbase_ABI_PROFILE STREQUAL "natural-ptr${bits}-status32-bool8")
    message(FATAL_ERROR "Installed jhbase ABI does not match this compiler")
endif()
if(NOT jhbase_REVISION MATCHES "^[0-9a-f]+$" OR
   NOT jhbase_REVISION STREQUAL "@JH_PACKAGE_JHBASE_REF@")
    message(FATAL_ERROR "Installed jhbase revision differs from the build pin")
endif()
get_target_property(headers jb::status INTERFACE_INCLUDE_DIRECTORIES)
if(NOT headers STREQUAL "${prefix}/include")
    message(FATAL_ERROR "Status headers depend on a path outside the package: ${headers}")
endif()
foreach(language c cpp)
    add_executable(consumer_${language} app.${language})
    target_compile_options(consumer_${language} PRIVATE -Wall -Wextra -Werror)
    target_link_options(consumer_${language} PRIVATE
        -nostdlib -Wl,-e,main -Wl,--gc-sections)
    target_link_libraries(consumer_${language} PRIVATE jb::status
        "${prefix}/lib/libJaszczurHAL.a" gcc c)
endforeach()
if(@check_tls@)
    add_executable(consumer_tls tls.c)
    target_include_directories(consumer_tls PRIVATE "${prefix}/include/generated")
    target_compile_definitions(consumer_tls PRIVATE @selector@=1 HAL_ENABLE_TLS=1)
    if(EXISTS "${prefix}/include/generated/jh_hardware.h")
        target_compile_definitions(consumer_tls PRIVATE
            JH_HARDWARE_HEADER=\"jh_hardware.h\")
    endif()
    target_compile_options(consumer_tls PRIVATE -Wall -Wextra -Werror)
    target_link_options(consumer_tls PRIVATE
        -nostdlib -Wl,-e,main -Wl,--gc-sections)
    if("@provider@" STREQUAL "pico-sdk")
        # The all-features Pico build selects CYW43 even for a board without
        # an onboard radio. Compile the certificate probe with that backend.
        target_compile_definitions(consumer_tls PRIVATE
            HAL_NETWORK_BACKEND_CYW43=1 HAL_CYW43_BUS_PICO_PIO=1
            HAL_CYW43_STACK_LWIP=1)
        # The SDK link script provides these symbols in firmware.
        target_link_options(consumer_tls PRIVATE
            -Wl,--defsym=__StackBottom=0 -Wl,--defsym=__StackOneBottom=0)
    endif()
    target_link_libraries(consumer_tls PRIVATE jb::status
        "${prefix}/lib/libJaszczurHAL.a" "${prefix}/lib/libjh_bearssl.a" gcc c gcc)
endif()
]=])
string(CONFIGURE "${consumer}" consumer @ONLY)
file(WRITE "${project}/CMakeLists.txt" "${consumer}")
package_run("${CMAKE_COMMAND}" -S "${project}" -B "${project}/.build"
    -DCMAKE_SYSTEM_NAME=Generic -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY
    "-DCMAKE_C_COMPILER=${JH_PACKAGE_C_COMPILER}"
    "-DCMAKE_CXX_COMPILER=${JH_PACKAGE_CXX_COMPILER}"
    "-DCMAKE_C_FLAGS=${JH_PACKAGE_C_FLAGS}"
    "-DCMAKE_CXX_FLAGS=${JH_PACKAGE_CXX_FLAGS}")
package_run("${CMAKE_COMMAND}" --build "${project}/.build" --parallel 2)
message(STATUS "Installed HAL package links C and C++ consumers after repair and relocation")

if(check_tls AND device_tree)
    # Reproduce the requests of the device tree build in the application.
    get_filename_component(hal_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
    include("${hal_root}/cmake/jh_project_features.cmake")
    package_cache(HAL_PROJECT_CONFIG_DIR config)
    package_cache(EXTRA_HAL_DEFINES defines)
    package_cache(JH_ENABLE_ALL_FEATURES all_features)
    if(all_features)
        jh_all_features_for_target(all_defines "${JH_RESOLVED_TARGET}" FEATURES_ONLY)
        list(APPEND defines ${all_defines})
    endif()
    set(package_project "${JH_PACKAGE_WORK}/device-tree consumer")
    file(MAKE_DIRECTORY "${package_project}")
    file(COPY "${project}/tls.c" DESTINATION "${package_project}")
    set(package_consumer [=[
cmake_minimum_required(VERSION 3.22)
project(tls_package_consumer C)
include("@hal_root@/cmake/jh_hal_package.cmake")
add_executable(consumer tls.c)
set(defines [==[@defines@]==])
jh_link_hal_package(consumer PACKAGE "@relocated@" CONFIG_DIR "@config@"
    ASSEMBLY "@JH_ASSEMBLY@" VARIANT "@JH_PROJECT_VARIANT@" DEFINES ${defines})
if(LEGACY_BEARSSL)
    target_link_libraries(consumer PRIVATE "${LEGACY_BEARSSL}")
    set(bearssl "${LEGACY_BEARSSL}")
else()
    set(bearssl "@relocated@/lib/libjh_bearssl.a")
endif()
get_target_property(libraries consumer LINK_LIBRARIES)
if(NOT libraries STREQUAL "@relocated@/lib/libJaszczurHAL.a;${bearssl}")
    message(FATAL_ERROR "Unexpected TLS libraries: ${libraries}")
endif()
]=])
    string(CONFIGURE "${package_consumer}" package_consumer @ONLY)
    file(WRITE "${package_project}/CMakeLists.txt" "${package_consumer}")
    set(configure "${CMAKE_COMMAND}" -S "${package_project}" -B "${package_project}/.build"
        -DCMAKE_SYSTEM_NAME=Generic -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY
        "-DCMAKE_C_COMPILER=${JH_PACKAGE_C_COMPILER}"
        "-DCMAKE_C_FLAGS=${JH_PACKAGE_C_FLAGS}")
    package_run(${configure})

    # A new package must diagnose a missing archive during configure.
    set(archive "${relocated}/lib/libjh_bearssl.a")
    set(external "${JH_PACKAGE_WORK}/legacy BearSSL.a")
    file(RENAME "${archive}" "${external}")
    execute_process(COMMAND ${configure} RESULT_VARIABLE result
        OUTPUT_QUIET ERROR_VARIABLE error)
    if(result EQUAL 0 OR NOT error MATCHES "\\[JH-HW-PACKAGE\\] The TLS package is missing")
        message(FATAL_ERROR "A broken TLS package needs a configure error: ${error}")
    endif()

    # An older record left BearSSL linking to the application.
    set(record "${relocated}/${hardware_record}")
    file(READ "${record}" current_record)
    string(REGEX REPLACE "set\\(JH_HAL_PACKAGE_BEARSSL_LIBRARY [^\n]*\n" ""
        legacy_record "${current_record}")
    file(WRITE "${record}" "${legacy_record}")
    package_run(${configure} "-DLEGACY_BEARSSL=${external}")
    file(WRITE "${record}" "${current_record}")
    file(RENAME "${external}" "${archive}")
endif()
