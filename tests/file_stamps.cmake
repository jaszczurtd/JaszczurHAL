# Detect a rewrite by a step that must leave files alone. CMake 3.22 does
# not expand the sub-second %f, so stamps have whole-second resolution.
include_guard(GLOBAL)

# file_stamps(<out> [SETTLE] <path>...): set out to "path=seconds" for each
# path. SETTLE then waits two seconds, so a later write gets another stamp
# even on a filesystem with two-second resolution, however fast it follows.
function(file_stamps out)
    cmake_parse_arguments(PARSE_ARGV 1 _fs "SETTLE" "" "")
    set(_fs_stamps "")
    foreach(_fs_path IN LISTS _fs_UNPARSED_ARGUMENTS)
        file(TIMESTAMP "${_fs_path}" _fs_stamp "%s" UTC)
        list(APPEND _fs_stamps "${_fs_path}=${_fs_stamp}")
    endforeach()
    if(_fs_SETTLE)
        execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 2)
    endif()
    set(${out} "${_fs_stamps}" PARENT_SCOPE)
endfunction()
