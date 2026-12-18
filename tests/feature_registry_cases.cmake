# Independent effective-lint cases. The tiny projects here use no local
# selection, even if a stale private file is present next to the manifest.
function(feature_project name manifest text)
  set(dir "${work}/${name}")
  file(MAKE_DIRECTORY "${dir}")
  if(NOT manifest STREQUAL "")
    file(WRITE "${dir}/.vscode/jaszczurhal.project.json" "${manifest}\n")
  endif()
  if(NOT text STREQUAL "")
    file(WRITE "${dir}/hal_project_config.h" "${text}")
  endif()
  set(project "${dir}" PARENT_SCOPE)
  set(header "${dir}/hal_project_config.h" PARENT_SCOPE)
endfunction()

function(effective count)
  set(path "${project}${ARGN}.json")
  file(REMOVE "${path}")
  invoke(0 ${lint} "${project}" --resolution-output "${path}")
  contains("${stdout}" "linted ${count} effective feature configurations: no findings" "${project}")
  file(READ "${path}" report)
  string(JSON size LENGTH "${report}" configurations)
  if(NOT size EQUAL count)
    message(FATAL_ERROR "${project}: expected ${count} configurations, got ${size}")
  endif()
  if(count EQUAL 1)
    string(JSON record GET "${report}" configurations 0)
    set(record "${record}" PARENT_SCOPE)
  endif()
  set(report "${report}" PARENT_SCOPE)
endfunction()

function(no_axes)
  foreach(name IN LISTS ARGN)
    string(JSON type TYPE "${record}" "${name}")
    if(NOT type STREQUAL "NULL")
      message(FATAL_ERROR "${project}: unexpected ${name} in ${record}")
    endif()
  endforeach()
endfunction()

set(pico [[{"target":"rp2040","board":"pico"}]])
set(stale [[{"target":"invalid-local-target","board":"invalid-local-board"}]])
feature_project(conditions "${pico}" [=[#define JH_PROJECT_VARIANTS(X) X(PROBE, "Probe", ENABLE_WIFI_FOR_PROBE=1)
#if defined(ENABLE_WIFI_FOR_PROBE) && defined(HAL_TARGET_RP2040)
#define HAL_ENABLE_WIFI
#endif
]=])
invoke(0 ${lint} "${project}")
file(WRITE "${header}" "#if defined(SDK_ONLY_SWITCH)\n#define HAL_ENABLE_WIFI\n#endif\n")
invoke(1 ${lint} "${project}")
contains("${stderr}" "[JH-CFG-SCOPE] HAL_ENABLE_WIFI depends on SDK_ONLY_SWITCH" "unknown identifier")
file(WRITE "${header}" [=[#ifndef HAL_PROJECT_CONFIG_H
#define HAL_PROJECT_CONFIG_H
#ifndef HAL_DISABLE_ASSERTS
#define HAL_DISABLE_ASSERTS 1
#endif
#endif
]=])
invoke(0 ${lint} "${project}")

feature_project(targets "${pico}" [=[#pragma once
#define JH_PROJECT_TARGETS(X) X(HAL_TARGET_RP2040) X(HAL_TARGET_STM32G474)
#define JH_PROJECT_VARIANTS(X) \
    X(STREAM, "BLE stream", HAL_ENABLE_BLE_STREAM) \
    X(RP_TLS, "TLS on RP2040", EXAMPLE_TLS=1)
#define HAL_ENABLE_CRC
#define HAL_DISABLE_ASSERTS
#if defined(HAL_TARGET_RP2040)
#define HAL_ENABLE_MQTT
#else
#define HAL_ENABLE_UDP
#endif
#if defined(EXAMPLE_TLS)
#if !defined(HAL_TARGET_RP2040)
#error "RP_TLS: RP2040 only"
#endif
#define HAL_ENABLE_TLS
#endif
]=])
file(WRITE "${project}/.vscode/jaszczurhal.local.json" "${stale}")
effective(5)
set(choices "")
foreach(index RANGE 0 4)
  string(JSON item GET "${report}" configurations ${index})
  string(JSON target GET "${item}" target)
  string(JSON variant GET "${item}" variant)
  list(APPEND choices "${target}:${variant}")
  set(case_${target}_${variant} "${item}")
endforeach()
list(SORT choices)
if(NOT choices STREQUAL "rp2040:;rp2040:RP_TLS;rp2040:STREAM;stm32g474:;stm32g474:STREAM")
  message(FATAL_ERROR "Unexpected matrix with a stale local selection: ${choices}")
endif()
json_equals("${case_rp2040_}" [=[["HAL_DISABLE_ASSERTS","HAL_ENABLE_CRC","HAL_ENABLE_MQTT"]]=]
  "target condition" requestedFeatures)
json_equals("${case_rp2040_}" [=[["hal_project_config.h:9"]]=] "header provenance" provenance HAL_ENABLE_MQTT)
json_equals("${case_rp2040_RP_TLS}" [=[["HAL_DISABLE_ASSERTS","HAL_ENABLE_CRC","HAL_ENABLE_MQTT","HAL_ENABLE_TLS"]]=]
  "variant switch" requestedFeatures)
json_equals("${case_stm32g474_STREAM}" [=[["HAL_DISABLE_ASSERTS","HAL_ENABLE_BLE_STREAM","HAL_ENABLE_CRC","HAL_ENABLE_UDP"]]=]
  "base and variant" requestedFeatures)
json_equals("${case_stm32g474_STREAM}" [=[["hal_project_config.h:JH_PROJECT_VARIANTS(STREAM)"]]=]
  "variant provenance" provenance HAL_ENABLE_BLE_STREAM)
set(stdout "${case_stm32g474_STREAM}")
json_strings(features resolvedFeatures)
if(NOT HAL_ENABLE_BLE IN_LIST features OR NOT HAL_ENABLE_CRYPTO IN_LIST features)
  message(FATAL_ERROR "Incomplete stream variant closure: ${features}")
endif()
effective(5 -second)
file(SHA256 "${project}.json" first)
file(SHA256 "${project}-second.json" second)
if(NOT first STREQUAL second)
  message(FATAL_ERROR "Effective report bytes differ between invocations")
endif()

feature_project(profiles [=[{"target":"rp2040","board":"pico","targetProfiles":{
  "rp2040":{"board":"rp2040-zero"},"rp2350-arm":{"board":"pico2w"},"stm32g474":{}}}]=] "")
effective(3)
set(boards "")
foreach(index RANGE 0 2)
  string(JSON target GET "${report}" configurations ${index} target)
  string(JSON board GET "${report}" configurations ${index} board)
  list(APPEND boards "${target}:${board}")
endforeach()
list(SORT boards)
if(NOT boards STREQUAL "rp2040:rp2040-zero;rp2350-arm:pico2w;stm32g474:nucleo-g474re")
  message(FATAL_ERROR "Wrong effective profile boards: ${boards}")
endif()

feature_project(required [[{"target":"esp32s3","board":"waveshare-esp32-s3-zero"}]] "")
effective(1)
json_equals("${record}" "[]" "implicit feature" requestedFeatures)
json_equals("${record}" [=[["HAL_ENABLE_FREERTOS"]]=] "target requirement" resolvedFeatures)
json_equals("${record}" [=[["target:esp32s3:requiredFeatures[0]"]]=]
  "target provenance" provenance HAL_ENABLE_FREERTOS)
file(WRITE "${header}" "#define HAL_ENABLE_FREERTOS\n")
effective(1)
json_equals("${record}" [=[["HAL_ENABLE_FREERTOS"]]=] "explicit requirement" requestedFeatures)
json_equals("${record}" [=[["hal_project_config.h:1","target:esp32s3:requiredFeatures[0]"]]=]
  "explicit and mandatory provenance" provenance HAL_ENABLE_FREERTOS)
file(WRITE "${header}" "#define HAL_DISABLE_FREERTOS\n")
invoke(1 ${lint} "${project}")
contains("${stderr}" "[JH-CFG-TARGET-REQUIRED] esp32s3 requires HAL_ENABLE_FREERTOS; HAL_DISABLE_FREERTOS cannot be requested"
  "disabled target requirement")

feature_project(local "{}" "#define HAL_ENABLE_CRC\n")
file(WRITE "${project}/.vscode/jaszczurhal.local.json" "${stale}")
effective(1)
no_axes(target board)
feature_project(reference "" "")
file(WRITE "${project}/jaszczurhal.project.json" "${pico}\n")
effective(0)
json_equals("${report}" "[]" "reference manifest" configurations)
feature_project(empty-header "" "#pragma once\n")
effective(0)
json_equals("${report}" "[]" "no requests" configurations)
feature_project(standalone "" "#define HAL_ENABLE_KV\n")
effective(1)
no_axes(target board variant)
json_equals("${record}" [=[["HAL_ENABLE_KV"]]=] "standalone request" requestedFeatures)
json_equals("${record}" [=[["HAL_ENABLE_CRC","HAL_ENABLE_EEPROM","HAL_ENABLE_KV"]]=]
  "standalone closure" resolvedFeatures)
json_equals("${record}" [=[["hal_project_config.h:1"]]=] "standalone provenance" provenance HAL_ENABLE_KV)
feature_project(duplicate "${pico}" [=[#define JH_PROJECT_VARIANTS(X) X(AGAIN, "Again", HAL_ENABLE_WIFI=1)
#define HAL_ENABLE_WIFI
]=])
invoke(1 ${lint} "${project}")
contains("${stderr}" "[JH-CFG-REDUNDANT]" "duplicate effective request")
