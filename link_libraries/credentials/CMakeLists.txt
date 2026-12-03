cmake_minimum_required(VERSION 3.22)

foreach(_input CREDENTIALS_PROJECT_DIR CREDENTIALS_TARGET
               CREDENTIALS_JASZCZURHAL_ROOT CREDENTIALS_ARCHIVE_DIR)
    if(NOT DEFINED ${_input} OR "${${_input}}" STREQUAL "")
        message(FATAL_ERROR "Build this recipe with jh library build --credentials")
    endif()
endforeach()

if(NOT EXISTS "${CREDENTIALS_PROJECT_DIR}/config/CredentialsData.local.h" OR
   NOT EXISTS "${CREDENTIALS_PROJECT_DIR}/config/MacHostMapping.local.cpp")
    message(FATAL_ERROR "Run jh credentials configure --project and fill the generated local files")
endif()

if(DEFINED PICO_PLATFORM)
    # jh passes the Pico SDK that the HAL library build would use.
    if(NOT EXISTS "${PICO_SDK_PATH}/pico_sdk_init.cmake")
        message(FATAL_ERROR "Pico SDK not found at '${PICO_SDK_PATH}'; build this recipe with jh library build --credentials")
    endif()
    include("${PICO_SDK_PATH}/pico_sdk_init.cmake")
endif()

project(Credentials LANGUAGES C CXX)

add_library(Credentials STATIC
    "${CREDENTIALS_PROJECT_DIR}/Credentials.cpp"
    "${CREDENTIALS_PROJECT_DIR}/config/MacHostMapping.local.cpp"
)
target_include_directories(Credentials PUBLIC
    "${CREDENTIALS_PROJECT_DIR}"
    "${CREDENTIALS_PROJECT_DIR}/src"
)
include("${CREDENTIALS_JASZCZURHAL_ROOT}/cmake/jh_jhbase.cmake")
jh_jhbase_include_dir(CREDENTIALS_JHBASE_INCLUDE)
target_include_directories(Credentials PRIVATE
    "${CREDENTIALS_JASZCZURHAL_ROOT}/src"
    "${CREDENTIALS_JHBASE_INCLUDE}"
)
target_compile_features(Credentials PRIVATE cxx_std_17)
target_compile_options(Credentials PRIVATE
    -Os
    -ffunction-sections
    -fdata-sections
    $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>
    $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>
)
set_target_properties(Credentials PROPERTIES
    ARCHIVE_OUTPUT_DIRECTORY "${CREDENTIALS_ARCHIVE_DIR}"
    OUTPUT_NAME Credentials
)

if(DEFINED CREDENTIALS_IDF_TARGET)
    # Get the target flags and headers from the same libc component as firmware.
    include("$ENV{IDF_PATH}/tools/cmake/idf.cmake")
    idf_build_process("${CREDENTIALS_IDF_TARGET}"
        COMPONENTS esp_libc
        SDKCONFIG "${CMAKE_BINARY_DIR}/sdkconfig"
        BUILD_DIR "${CMAKE_BINARY_DIR}"
    )
    target_link_libraries(Credentials PRIVATE idf::esp_libc)
endif()
