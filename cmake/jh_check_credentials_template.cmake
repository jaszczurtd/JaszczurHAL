cmake_minimum_required(VERSION 3.22)

if(NOT IS_DIRECTORY "${CREDENTIALS_TEMPLATE}/config")
    message(FATAL_ERROR "Credentials template is missing: ${CREDENTIALS_TEMPLATE}")
endif()
foreach(path IN ITEMS CMakeLists.txt scripts/build.py scripts/build.sh
                      scripts/configure.py scripts/configure.sh)
    if(EXISTS "${CREDENTIALS_TEMPLATE}/${path}" OR
       IS_SYMLINK "${CREDENTIALS_TEMPLATE}/${path}")
        message(FATAL_ERROR "Build Credentials with jh. Remove ${CREDENTIALS_TEMPLATE}/${path}")
    endif()
endforeach()
