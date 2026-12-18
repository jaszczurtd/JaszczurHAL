cmake_minimum_required(VERSION 3.22)
include("${CMAKE_CURRENT_LIST_DIR}/source_assertions.cmake")
if(NOT JH_ROOT)
    message(FATAL_ERROR "JH_ROOT is required")
endif()
file(REAL_PATH "${JH_ROOT}" root)
set(bt "${root}/src/hal/bluetooth")
set(cyw43 "${root}/src/hal/network/cyw43")
set(reviewed "6c27e47476f17e46190def9043a3e60b1178f044")
file(READ "${root}/third_party/btstack_version.conf" pin)
string(FIND "${pin}" "BTSTACK_REPO=https://github.com/jaszczurtd/btstack.git" repo_pos)
string(FIND "${pin}" "BTSTACK_REF=${reviewed}" ref_pos)
if(repo_pos EQUAL -1 OR ref_pos EQUAL -1)
    message(FATAL_ERROR "BTstack does not match the reviewed JaszczurHAL fork revision")
endif()
if(IS_DIRECTORY "${root}/third_party/BTstack")
    execute_process(COMMAND git rev-parse HEAD WORKING_DIRECTORY "${root}/third_party/BTstack"
        OUTPUT_VARIABLE head OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    if(NOT head STREQUAL reviewed)
        message(FATAL_ERROR "BTstack checkout ${head} differs from reviewed revision ${reviewed}")
    endif()
endif()

# Only the JH controller and event loop may drive the shared CYW43 bus.
file(READ "${root}/cmake/jh_btstack.cmake" btstack_cmake)
file(READ "${root}/cmake/jh_cyw43_driver.cmake" cyw43_cmake)
forbid_fragments(btstack_cmake pico_cyw43_arch pico_btstack_cyw43)
require_fragments(btstack_cmake jh_target_enable_btstack_stage1 "ENABLE_BLE = 1"
    jh_bluetooth_host_runtime.c jh_btstack_host.c jh_bluetooth_hci_transport.c jh_btstack_run_loop.c)
require_fragments(cyw43_cmake BLUETOOTH cybt_shared_bus.c.upstream cybt_shared_bus_driver.c.upstream
    jh_target_enable_btstack_stage1)
foreach(recipe IN ITEMS jh_rp_pico_sdk targets/stm32g474)
    file(READ "${root}/cmake/${recipe}.cmake" recipe_text)
    require_fragments(recipe_text JH_BLUETOOTH_STAGE1_PROBE jh_target_enable_cyw43_feature_stack)
endforeach()

file(READ "${bt}/btstack_config.h" config)
require_fragments(config ENABLE_LE_PERIPHERAL "MAX_NR_HCI_CONNECTIONS 1" "MAX_NR_CONTROLLER_ACL_BUFFERS 3"
    ENABLE_HCI_CONTROLLER_TO_HOST_FLOW_CONTROL "#if defined(JH_BLUETOOTH_CLASSIC_HID_PROBE)"
    "#else /* BLE Peripheral sizing validated by the hardware gates. */")
forbid_fragments(config ENABLE_LE_CENTRAL ENABLE_MESH)
file(READ "${cyw43}/vendor/src/cybt_shared_bus.c.upstream" shared_bus)
file(READ "${cyw43}/vendor/src/cybt_shared_bus_driver.c.upstream" driver)
string(APPEND shared_bus "\n${driver}")
forbid_fragments(shared_bus "assert(" "panic(" cyw43_malloc cyw43_free)

# Fake and physical controllers use the same bounded HCI transport.
file(READ "${bt}/jh_bluetooth_hci_transport.c" transport)
file(READ "${bt}/jh_bluetooth_hci_transport.h" transport_header)
file(READ "${bt}/jh_btstack_hci_transport_cyw43.c" adapter)
require_fragments(transport "length != 0u && length < JH_BLUETOOTH_HCI_FRAME_HEADER_SIZE"
    rx_event_packets rx_acl_packets tx_command_packets tx_acl_packets
    JH_HCI_OPCODE_HOST_BUFFER_SIZE JH_HCI_OPCODE_SET_CONTROLLER_TO_HOST_FLOW_CONTROL)
require_fragments(transport_header "JH_BLUETOOTH_HCI_SERVICE_BUDGET 8u")
forbid_fragments(transport cyw43_bluetooth_hci_)
require_fragments(adapter "jh_bluetooth_controller_backend()" "jh_btstack_run_loop_notify()")
forbid_fragments(adapter btstack_run_loop_poll_data_sources_from_irq)
file(READ "${bt}/jh_bluetooth_controller_cyw43.c" controller)
require_fragments(controller cyw43_bluetooth_hci_init cyw43_bluetooth_hci_read
    cyw43_bluetooth_hci_write jh_cyw43_port_get_mac)
foreach(target IN ITEMS rp2040 stm32g474)
    set(prefix "${root}/src/hal/impl/${target}/drivers/${target}/${target}_cyw43")
    file(READ "${prefix}_bluetooth_controller.cpp" backend)
    require_fragments(backend jh_bluetooth_controller_backend jh_bluetooth_controller_cyw43_instance)
    file(READ "${prefix}_platform.cpp" platform)
    require_fragments(platform jh_cyw43_radio_backend_runtime)
endforeach()

file(READ "${bt}/jh_btstack_run_loop.c" run_loop)
require_fragments(run_loop jh_btstack_run_loop_service_once btstack_run_loop_embedded_execute_once)
file(READ "${bt}/jh_bluetooth_stage1_probe.c" probe)
require_fragments(probe "hci_subevent_le_connection_complete_get_status(packet)"
    "hci_event_disconnection_complete_get_reason(packet)"
    "jh_btstack_host_acquire(" "jh_btstack_host_service(")
forbid_fragments(probe "att_server_register_packet_handler(packet_handler);"
    btstack_run_loop_embedded_execute_once)
source_fragment_position(sm probe "sm_init();")
source_fragment_position(att probe "att_server_init(")
if(NOT sm LESS att)
    message(FATAL_ERROR "Initialize the Security Manager before the ATT server")
endif()

file(READ "${bt}/jh_bluetooth_host_runtime.c" runtime)
require_fragments(runtime JH_BLUETOOTH_HOST_TRANSITION_ADD_PROFILE JH_BLUETOOTH_HOST_TRANSITION_STOP
    next_generation controller_invalidated)
file(READ "${root}/tests/test_bluetooth_host_runtime.cpp" runtime_test)
require_fragments(runtime_test test_profiles_and_duplicate_references_share_one_host
    test_profile_and_power_failures_roll_back_in_reverse_order
    test_failed_second_profile_does_not_reset_the_running_host
    test_invalidation_makes_handles_stale_and_allows_clean_restart)
file(READ "${cyw43}/jh_cyw43_radio.cpp" radio)
require_fragments(radio "jh_board_runtime_set_available(kCyw43Capabilities)"
    "jh_board_runtime_set_failed(kCyw43Capabilities)" "jh_board_runtime_set_inactive(kCyw43Capabilities)")
file(READ "${cyw43}/jh_cyw43_lwip.cpp" lwip)
source_fragment_position(driver_pos lwip "jh_cyw43_driver_service(&host_wake)")
source_fragment_position(client_pos lwip "jh_cyw43_radio_service_clients()")
source_fragment_position(timer_pos lwip "sys_check_timeouts();")
if(NOT driver_pos LESS client_pos OR NOT client_pos LESS timer_pos)
    message(FATAL_ERROR "CYW43 service order must be driver, client stacks, then lwIP timers")
endif()
file(READ "${root}/tests/test_bluetooth_hci_transport.cpp" host_test)
require_fragments(host_test test_receive_drain_is_bounded_and_resumes_next_service
    test_malformed_and_failed_reads_propagate_hal_status
    test_packet_handler_cannot_reenter_transport_service)
file(READ "${root}/src/hal/hal.h" public_hal)
forbid_fragments(public_hal jh_bluetooth_stage1_probe)
