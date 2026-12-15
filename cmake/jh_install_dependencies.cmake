if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  cmake_minimum_required(VERSION 3.22)
endif()
include_guard(GLOBAL)

function(jh_require_installer_sources jhbase)
  file(STRINGS "${jhbase}/CMakeLists.txt" supported REGEX "add_library\\(jb::tool_recipes ")
  if(supported STREQUAL "")
    message(FATAL_ERROR "The pinned jhbase does not support external installer sources")
  endif()
endfunction()

# The jhbase checkout supplies the pins. Keep their source checkouts in the
# HAL dependency root, like utf8proc, so staged sources can share them.
function(jh_installer_sources jhbase dependency_root)
  include("${jhbase}/cmake/archive_pin.cmake")
  include("${jhbase}/cmake/download_pin.cmake")
  foreach(dependency IN ITEMS libarchive zlib curl)
    string(TOUPPER "${dependency}" prefix)
    set(directory "${dependency_root}/.build/installer-sources/${dependency}/${${prefix}_REF}")
    if(JH_PREPARE_INSTALLER_SOURCES)
      jb_ensure_git_dependency("${dependency} ${${prefix}_VERSION}" "${directory}"
        "${${prefix}_REPO}" "${${prefix}_REF}" "${CMAKE_CURRENT_FUNCTION_LIST_FILE}"
        LOCK_DIR "${dependency_root}/.build/installer-sources/locks")
    endif()
    set(JHBASE_${prefix}_DIR "${directory}" PARENT_SCOPE)
    set(JH_INSTALLER_${prefix}_REF "${${prefix}_REF}" PARENT_SCOPE)
  endforeach()
endfunction()

if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  include("${CMAKE_CURRENT_LIST_DIR}/jh_jhbase.cmake")
  jh_jhbase_dir(jhbase)
  jh_require_installer_sources("${jhbase}")
  jh_dependency_root(dependency_root)
  set(JH_PREPARE_INSTALLER_SOURCES ON)
  jh_installer_sources("${jhbase}" "${dependency_root}")
endif()
