# Both assemblies use the same target and board. Only a header evaluated
# with the assembly's own jh_hardware.h sees the relay on PC4 (pin 36).
function(write_device_tree_variants directory)
  file(READ "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/fixtures/device_tree/hal/nucleo-canhat/device_tree.json" data)
  string(JSON second GET "${data}" assemblies canhat)
  string(JSON second SET "${second}" nodes hat.relay1 pins out [["PC4"]])
  string(JSON data SET "${data}" assemblies canhat-b "${second}")
  file(WRITE "${directory}/device_tree.json" "${data}\n")
  file(WRITE "${directory}/hal_project_config.h" [=[#pragma once
#define HAL_ENABLE_STM32G474_FDCAN
#define JH_PROJECT_VARIANTS(X) X(SERIAL, "Adds the UART", HAL_ENABLE_UART)
#if defined(HAL_ENABLE_UART) && JH_HW_NODE_HAT_RELAY1_PIN_OUT == 36U
#error "the UART collides with the relay on PC4"
#endif
]=])
endfunction()
