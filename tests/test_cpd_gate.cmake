# Run the production gate with a local scanner double. Neither a PMD install
# nor a Java runtime is required to exercise source selection and reports.
cmake_minimum_required(VERSION 3.22)
if(NOT WORK_DIR OR NOT EXISTS "${JH_TEST_PMD}" OR NOT EXISTS "${JH_ROOT}/config/tooling/cpd.json")
  message(FATAL_ERROR "Specify WORK_DIR, JH_TEST_PMD and JH_ROOT")
endif()
file(REAL_PATH "${JH_ROOT}" root)
set(JH_WORK "${WORK_DIR}/fixture")
file(REMOVE_RECURSE "${JH_WORK}")
file(MAKE_DIRECTORY "${JH_WORK}/cwd")
include("${root}/cmake/jh_project_config.cmake")
jh_project_config_tool(JH "${root}" "${WORK_DIR}")
include("${root}/tools/jh/tests/cli_helpers.cmake")

invoke(0 cpd gate --help)
string(REGEX REPLACE "[ \r\n]+" " " usage "${stdout}")
contains("${usage}"
  "jh cpd gate --root <path> [--output <directory>] [--tool <pmd>] [--minimum-tokens <count>]"
  "CPD gate syntax")
string(TOLOWER "${stdout}" help)
lacks("${help}" "baseline" "CPD help")
if(EXISTS "${root}/tests/cpd-production-baseline.json")
  message(FATAL_ERROR "The CPD gate must not have a baseline")
endif()

function(scan_sources repo cpp python)
  set(output "${JH_WORK}/inventory")
  invoke(0 cpd gate --root "${repo}" --output "${output}" --tool "${JH_TEST_PMD}")
  foreach(scope IN ITEMS production tests_examples scripts_python)
    file(READ "${output}/${scope}_sources.txt" sources)
    slashed(sources "${sources}")
    set(${scope} "${sources}" PARENT_SCOPE)
    # Without a Python script there is nothing to scan, also after a scan that
    # had one.
    if(scope STREQUAL "scripts_python" AND sources STREQUAL "")
      if(EXISTS "${output}/${scope}_cpd.xml")
        message(FATAL_ERROR "A scope without sources keeps an earlier report")
      endif()
      continue()
    endif()
    file(READ "${output}/${scope}_cpd.xml" report)
    if(scope STREQUAL "scripts_python")
      set(threshold "python ${python}")
    else()
      set(threshold "cpp ${cpp}")
    endif()
    contains("${report}" "<!-- ${threshold} -->" "${scope} scanner arguments")
  endforeach()
endfunction()

scan_sources("${root}" 100 50)
foreach(backend IN ITEMS rp2040 stm32g474)
  foreach(module IN ITEMS time eeprom littlefs i2c can)
    contains("${production}" "/src/hal/impl/${backend}/hal_${module}.cpp\n" "backend scope")
  endforeach()
endforeach()
foreach(path IN ITEMS src/hal/impl/.mock/hal_i2c.cpp src/hal/impl/.mock/hal_littlefs.cpp
    src/hal/impl/.mock/hal_wireguard.cpp src/hal/storage/hal_littlefs.cpp
    src/hal/storage/jh_littlefs_lfs_provider.cpp src/hal/network/wireguard/hal_wireguard.cpp
    tools/jh/json/jh_json_file.c tools/jh/src/main.c tools/quality/triage.c)
  contains("${production}" "/${path}\n" "production scope")
endforeach()
foreach(path IN ITEMS src/utils/unity.c src/hal/network/wireguard/core/wireguard.c tools/jh/tests/)
  lacks("${production}" "/${path}" "production scope")
endforeach()
contains("${tests_examples}" "/tools/jh/tests/c_layer_consumer.c\n" "host tool tests")
lacks("${scripts_python}" "/tests/hardware/" "hardware fixture exclusion")

# Change the policy in another checkout. Exclusions apply even to nested
# build trees, hardware fixtures and custom path components.
set(repo "${JH_WORK}/checkout")
file(MAKE_DIRECTORY "${repo}/config/tooling")
file(REAL_PATH "${repo}" repo)
file(READ "${root}/config/tooling/cpd.json" policy)
string(JSON policy SET "${policy}" minimumTokens [[{"cpp":109,"python":53}]])
string(JSON policy SET "${policy}" extensions cpp [=[[".C"]]=])
string(JSON count LENGTH "${policy}" excludedPathParts)
string(JSON policy SET "${policy}" excludedPathParts ${count} [["temporary"]])
set(config "${repo}/config/tooling/cpd.json")
file(WRITE "${config}" "${policy}")
foreach(path IN ITEMS src/main.c src/temporary/generated.c src/wrong-extension.cpp
    tests/fixture/app.c tests/fixture/.build/CMakeCCompilerId.c tests/hardware/board_check/app.c
    tools/jh/tests/test.c tools/quality/triage.c examples/example.c scripts/tool.py scripts/tool.sh
    scripts/.build/generated.py tests/hardware/verify.py tests/host.py vscode/runtime/serial.py)
  file(WRITE "${repo}/${path}" "")
endforeach()
scan_sources("${repo}" 109 53)
if(NOT production STREQUAL "${repo}/src/main.c\n${repo}/tools/quality/triage.c\n"
    OR NOT tests_examples STREQUAL "${repo}/examples/example.c\n${repo}/tests/fixture/app.c\n${repo}/tools/jh/tests/test.c\n"
    OR NOT scripts_python STREQUAL "${repo}/scripts/tool.py\n${repo}/tests/host.py\n${repo}/vscode/runtime/serial.py\n")
  message(FATAL_ERROR "Wrong CPD scope:\n${production}${tests_examples}${scripts_python}")
endif()

# Duplicate ranges [0,99] and [50,99] in the mock backend contribute only
# 100 tokens. The denominator also counts files with no duplicates.
file(WRITE "${repo}/production.xml" [[<pmd-cpd>
  <file path="src/hal/impl/.mock/a.cpp" totalNumberOfTokens="200"/>
  <file path="src/hal/impl/rp2040/a.cpp" totalNumberOfTokens="400"/>
  <file path="src/hal/time/a.cpp" totalNumberOfTokens="100"/>
  <file path="src/utils/a.cpp" totalNumberOfTokens="100"/>
  <duplication tokens="100" lines="7">
    <file path="src/hal/impl/.mock/a.cpp" line="1" begintoken="0" endtoken="99"/>
    <file path="src/hal/impl/rp2040/a.cpp" line="1" begintoken="1000" endtoken="1099"/>
  </duplication>
  <duplication tokens="50" lines="3">
    <file path="src/hal/impl/.mock/a.cpp" line="10" begintoken="50" endtoken="99"/>
    <file path="src/hal/time/a.cpp" line="1" begintoken="2000" endtoken="2049"/>
  </duplication>
</pmd-cpd>]])
file(WRITE "${repo}/scripts.xml" [[<pmd-cpd>
  <file path="scripts/tool.py" totalNumberOfTokens="75"/>
  <file path="tools/jh/json/reader.c" totalNumberOfTokens="25"/>
</pmd-cpd>]])
set(ENV{JH_TEST_CPD_COVERAGE} 1)
invoke(1 cpd gate --root "${repo}" --output "${JH_WORK}/coverage" --tool "${JH_TEST_PMD}")
unset(ENV{JH_TEST_CPD_COVERAGE})
contains("${stderr}" "CPD gate failed with 4 duplicate group(s)" "both C++ scopes block")
string(REGEX REPLACE " +" " " summary "${stdout}")
foreach(row IN ITEMS "mock 50.000% (100/200 tokens)" "rp2040 25.000% (100/400 tokens)"
    "portable-hal 50.000% (50/100 tokens)" "portable-other 0.000% (0/100 tokens)"
    "global 31.250% (250/800 tokens)" "tools 0.000% (0/25 tokens)"
    "scripts-python 0.000% (0/75 tokens)" "global 0.000% (0/100 tokens)")
  contains("${summary}" "${row}" "coverage")
endforeach()

file(REMOVE "${repo}/scripts/tool.py" "${repo}/tests/host.py" "${repo}/vscode/runtime/serial.py")
scan_sources("${repo}" 109 53)
if(NOT scripts_python STREQUAL "")
  message(FATAL_ERROR "Python scripts in a checkout without them: ${scripts_python}")
endif()

string(JSON policy REMOVE "${policy}" coverage)
file(WRITE "${config}" "${policy}")
invoke(2 cpd gate --root "${repo}" --output "${JH_WORK}/invalid" --tool "${JH_TEST_PMD}")
contains("${stderr}" "invalid CPD policy" "required coverage rules")
if(EXISTS "${JH_WORK}/invalid/production_cpd.xml")
  message(FATAL_ERROR "Invalid policy must fail before scanning")
endif()
