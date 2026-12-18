# Host-side ESP phase checks share the native tool of this checkout. Only the
# explicit phase 1 check has a dependency on a hardware verifier.
if(NOT JH_ROOT OR NOT WORK_DIR)
    message(FATAL_ERROR "JH_ROOT and WORK_DIR are required")
endif()
file(REAL_PATH "${JH_ROOT}" root)
file(MAKE_DIRECTORY "${WORK_DIR}/cwd")
file(REAL_PATH "${WORK_DIR}" JH_WORK)
include("${root}/cmake/jh_project_config.cmake")
jh_project_config_tool(JH "${root}" "${JH_WORK}")
set(ENV{JH_EXECUTABLE} "${JH}")
set(ENV{JH_EXECUTABLE_ROOT} "${root}")
include("${root}/tools/jh/tests/cli_helpers.cmake")
