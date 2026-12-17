cmake_minimum_required(VERSION 3.22)
# Exercise the generator through its CLI with independent literal and
# diagnostic expectations. Each edited catalogue starts from tracked types.
include("${CMAKE_CURRENT_LIST_DIR}/cli_helpers.cmake")
file(REMOVE_RECURSE "${JH_WORK}")
file(MAKE_DIRECTORY "${JH_WORK}/cwd")
file(REAL_PATH "${JH_HAL_SOURCE}" root)
set(bindings "${root}/config/hardware/bindings")
file(READ "${root}/config/tooling/artifacts.json" layout)
string(JSON header GET "${layout}" generatedArtifacts deviceDefaultsHeader)
file(READ "${root}/${header}" tracked)
foreach(line IN ITEMS
    "#define JH_DEFAULT_WAVESHARE_CORE1262_HF_RADIO_RF_SWITCH_MODE JH_ENUM_SEMTECH_SX1262_RF_SWITCH_MODE_DUAL_GPIO"
    "#define JH_DEFAULT_WAVESHARE_CORE1262_HF_RADIO_TCXO_VOLTAGE JH_ENUM_SEMTECH_SX1262_TCXO_VOLTAGE_1V8"
    "#define JH_ENUM_SEMTECH_SX1262_TCXO_VOLTAGE_1V8 2U"
    "#define JH_DEFAULT_WAVESHARE_CORE1262_HF_RADIO_TCXO_STARTUP_US 5000U"
    "#define JH_DEFAULT_WAVESHARE_CORE1262_HF_RADIO_MIN_TX_POWER_DBM (-9)"
    "#define JH_DEFAULT_WAVESHARE_CORE1262_HF_RADIO_RF_SWITCH_RX_LEVEL_B 1"
    "#define JH_DEFAULT_WAVESHARE_CORE1262_HF_RADIO_RF_SWITCH_IDLE_LEVEL_A 0"
    "#define JH_DEFAULT_SEMTECH_SX1262_MIN_FREQUENCY_HZ 150000000U"
    "#define JH_DEFAULT_WAVESHARE_CORE1262_HF_RADIO_MIN_FREQUENCY_HZ 850000000U"
    "#define JH_DEFAULT_MICROCHIP_MCP2515_OSCILLATOR_HZ 8000000U"
    "#define JH_DEFAULT_MICROCHIP_MCP2515_BITRATE_HZ 500000U")
  contains("${tracked}" "${line}\n" "tracked device defaults")
endforeach()
lacks("${tracked}" "JH_DEFAULT_SEMTECH_SX1262_TCXO_VOLTAGE " "chip-level default")

set(generate_args generate device-defaults --root "${root}" --json)
set(output "${JH_WORK}/output")
set(check_args ${generate_args} --bindings "${bindings}" --output-root "${output}")
invoke(1 ${check_args} --check)
status(HAL_ESTATE)
contains("${stderr}" "missing generated artifact" "missing header")
invoke(0 ${check_args} --write)
file(SHA256 "${root}/${header}" tracked_digest)
file(SHA256 "${output}/${header}" written_digest)
if(NOT tracked_digest STREQUAL written_digest)
  message(FATAL_ERROR "The generated device defaults differ from the tracked header")
endif()
file(APPEND "${output}/${header}" "/* edit */\n")
invoke(1 ${check_args} --check)
contains("${stderr}" "stale" "edited header")
contains("${stderr}" "+++ generated:" "edited header diff")

function(copy_binding case name)
  set(directory "${JH_WORK}/${case}")
  file(COPY "${bindings}" DESTINATION "${directory}")
  set(path "${directory}/bindings/${name}.json")
  file(READ "${path}" json)
  set(edited_args ${generate_args} --bindings "${directory}/bindings"
    --output-root "${directory}/output" --write PARENT_SCOPE)
  set(binding_path "${path}" PARENT_SCOPE)
  set(binding "${json}" PARENT_SCOPE)
  set(edited_header "${directory}/output/${header}" PARENT_SCOPE)
endfunction()

copy_binding(enum_collision jaszczurhal-gpio-input)
string(JSON count LENGTH "${binding}" properties pull enum)
string(JSON binding SET "${binding}" properties pull enum ${count} [=["Up"]=])
file(WRITE "${binding_path}" "${binding}")
invoke(2 ${edited_args})
string(JSON diagnostic GET "${stdout}" message)
contains("${diagnostic}" "JH_ENUM_JASZCZURHAL_GPIO_INPUT_PULL_UP is produced by" "enum token collision")

copy_binding(property_collision waveshare-core1262-hf)
string(JSON binding SET "${binding}" properties [=[{"radioMaxTxPowerDbm":{
  "type":"integer","cType":"int8","description":"Clash.","unit":"dBm","default":1}}]=])
file(WRITE "${binding_path}" "${binding}")
invoke(2 ${edited_args})
string(JSON diagnostic GET "${stdout}" message)
contains("${diagnostic}" "JH_DEFAULT_WAVESHARE_CORE1262_HF_RADIO_MAX_TX_POWER_DBM is produced by"
  "module property collides with child property")

function(gain_fixture case c_type literal)
  copy_binding("${case}" jaszczurhal-pwm-output)
  string(JSON binding SET "${binding}" properties gain
    "{\"type\":\"number\",\"cType\":\"${c_type}\",\"description\":\"Gain.\",\"unit\":\"1\",\"default\":\"@GAIN@\"}")
  # Keep the decimal token verbatim, including digits beyond binary64's precision.
  string(REPLACE "\"@GAIN@\"" "${literal}" binding "${binding}")
  file(WRITE "${binding_path}" "${binding}")
  set(edited_args "${edited_args}" PARENT_SCOPE)
  set(edited_header "${edited_header}" PARENT_SCOPE)
endfunction()

function(check_gain case c_type literal expected)
  gain_fixture("${case}" "${c_type}" "${literal}")
  invoke(0 ${edited_args})
  file(READ "${edited_header}" rendered)
  contains("${rendered}" "#define JH_DEFAULT_JASZCZURHAL_PWM_OUTPUT_GAIN ${expected}\n" "${case}")
endfunction()

check_gain(float float 0.22 2.19999999e-01f)
check_gain(double double 0.22 2.2000000000000000e-01)
# The value is just above a binary32 midpoint. Converting through binary64
# would lose the final digit and round to the wrong binary32 value.
check_gain(float_midpoint float 1.0000000596046447753906250000000000000000001 1.00000012e+00f)
gain_fixture(float_underflow float 1e-50)
invoke(2 ${edited_args})
string(JSON code GET "${stdout}" code)
string(JSON pointer GET "${stdout}" pointer)
string(JSON diagnostic GET "${stdout}" message)
if(NOT code STREQUAL "JH-HW-BINDING" OR NOT pointer STREQUAL "/properties/gain/default")
  message(FATAL_ERROR "The catalogue did not reject the underflowing float default: ${stdout}")
endif()
contains("${diagnostic}" "a value that fits float" "float default underflow")
