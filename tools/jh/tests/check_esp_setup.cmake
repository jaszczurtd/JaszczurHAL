# Run esp setup on the local, pinned SDK from check_components. A copy of
# jh_library_test answers each interpreter call, including pip and the
# second distribution query after a repair.
function(check_sdk_tools)
  file(WRITE "${root}/third_party/esp_idf_version.conf"
    "ESP_IDF_REF=${ref}\nESP_IDF_VERSION=6.0.2\nESP_IDF_TARGETS=esp32,esp32s3\n")
  string(SHA256 digest "{}\n")
  set(snapshot [=[{
    "schemaVersion":2,
    "espIdf":{"version":"6.0.2","commit":"@ref@","targets":["esp32","esp32s3"],
      "toolsJsonSha256":"@digest@"},
    "binaryTools":[{"name":"ninja","version":"1.0","sourceLicense":"Apache",
      "license":"Apache","upstream":"ninja"}],
    "pythonTools":[
      {"name":"esp-coredump","version":"1.16.0","license":"GPL","upstream":"esp-coredump"},
      {"name":"esptool","version":"5.3.1","license":"GPL","upstream":"esptool"}]
  }]=])
  file(CONFIGURE OUTPUT "${root}/security/esp_idf_tools.json" CONTENT "${snapshot}" @ONLY)
  set(tools "${JH_WORK}/sdk tools")
  set(venv "${tools}/managed env")
  if(WIN32)
    set(python "${venv}/Scripts/python.exe")
  else()
    set(python "${venv}/bin/python")
  endif()
  cmake_path(GET python PARENT_PATH dir)
  file(MAKE_DIRECTORY "${dir}")
  file(COPY_FILE "${JH_MODEL}" "${python}")
  set(log "${tools}/calls")
  set(installed "${tools}/installed")
  set(cache "${root}/.build/python-cache")
  set(ENV{IDF_PYTHON_ENV_PATH} "${venv}")
  set(ENV{IDF_TOOLS_PATH} "${tools}")
  set(ENV{JH_TEST_ESP_SETUP} "${installed}")
  set(ENV{JH_TEST_COMPONENT_LOG} "${log}")
  unset(ENV{JH_TEST_COMPONENT_EXIT})
  unset(ENV{JH_TEST_ESP_RETRY})
  unset(ENV{PYTHONPYCACHEPREFIX})
  unset(ENV{PYTHONDONTWRITEBYTECODE})
  set(setup esp setup --root "${root}" --python "${JH_MODEL}" --json)
  invoke(1 ${setup} --check)
  contains("${stdout}" "esp-coredump" "ESP-IDF distribution name")
  contains("${stdout}" "expected '1.16.0', found '1.17.0'" "ESP-IDF distribution drift")
  file(READ "${log}" calls)
  slashed(calls "${calls}")
  set(prefix "--idf-path\t${destination}\t")
  set(checks "${prefix}check\n${prefix}check-python-dependencies\n")
  if(EXISTS "${installed}" OR EXISTS "${cache}" OR NOT calls STREQUAL checks)
    message(FATAL_ERROR "Verification tried to install the SDK or write bytecode: ${calls}")
  endif()

  file(REMOVE "${log}")
  set(constraints "${tools}/espidf.constraints.v6.0.txt")
  file(WRITE "${constraints}" "esp-coredump~=1.14\n")
  invoke(0 ${setup})
  file(READ "${log}" calls)
  slashed(calls "${calls}")
  contains("${calls}" "${prefix}install\t--targets=esp32,esp32s3\n${prefix}install-python-env\t--features=+core\n${checks}"
    "SDK install and verification sequence")
  contains("${calls}" "pip\tinstall" "SDK repair")
  contains("${calls}" "--constraint\t${constraints}\tesp-coredump==1.16.0\tesptool==5.3.1"
    "SDK repair constraints")
  if(NOT EXISTS "${installed}" OR NOT IS_DIRECTORY "${cache}")
    message(FATAL_ERROR "The SDK repair or isolated bytecode cache was missing")
  endif()
  invoke(0 ${setup} --check)
  unset(ENV{JH_TEST_ESP_SETUP})
  unset(ENV{JH_TEST_COMPONENT_LOG})
  unset(ENV{IDF_PYTHON_ENV_PATH})
  unset(ENV{IDF_TOOLS_PATH})
endfunction()
check_sdk_tools()
