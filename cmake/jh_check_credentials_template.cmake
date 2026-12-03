cmake_minimum_required(VERSION 3.22)
# Check that jh credentials configure --template installs the public
# Credentials template CREDENTIALS_TEMPLATE: the check runs that installation
# with the test data in a scratch directory below the working directory and
# removes it again, so the rules of jh are the only list of required files.
# Script mode:
#
#   cmake -DCREDENTIALS_TEMPLATE=<dir> -P cmake/jh_check_credentials_template.cmake
#
# jh comes from JH_EXECUTABLE or from the bootstrap result that runmefirst,
# a jh-vscode build or scripts/jh prepared (jh_project_config_tool).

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

get_filename_component(_jh_ct_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
include("${_jh_ct_root}/cmake/jh_project_config.cmake")
string(RANDOM LENGTH 12 _jh_ct_suffix)
set(_jh_ct_scratch "${CMAKE_CURRENT_BINARY_DIR}/.jh-credentials-check-${_jh_ct_suffix}")
jh_project_config_tool(_jh_ct_tool "${_jh_ct_root}" "${_jh_ct_scratch}")
execute_process(
    COMMAND "${_jh_ct_tool}" credentials configure
        --project "${_jh_ct_scratch}/Credentials"
        --template "${CREDENTIALS_TEMPLATE}" --test
    RESULT_VARIABLE _jh_ct_code
    OUTPUT_VARIABLE _jh_ct_output
    ERROR_VARIABLE _jh_ct_output)
file(REMOVE_RECURSE "${_jh_ct_scratch}")
if(NOT _jh_ct_code EQUAL 0)
    string(STRIP "${_jh_ct_output}" _jh_ct_output)
    message(FATAL_ERROR "jh credentials configure cannot install ${CREDENTIALS_TEMPLATE}: ${_jh_ct_output}")
endif()
