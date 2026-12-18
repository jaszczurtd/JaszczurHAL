cmake_minimum_required(VERSION 3.22)
include("${CMAKE_CURRENT_LIST_DIR}/source_assertions.cmake")
if(NOT JH_ROOT)
    message(FATAL_ERROR "JH_ROOT is required")
endif()
file(REAL_PATH "${JH_ROOT}" root)
set(bt "${root}/src/hal/bluetooth")
include("${root}/tools/jh/tests/cli_helpers.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/check_bluetooth_gamepad_capture.cmake")

# Compile the collision fix from the reviewed fork. Role selection must not
# pull in unrelated Classic services or an unused AVRCP controller.
file(READ "${root}/third_party/BTstack/src/hci.c" hci)
require_fragments(hci incoming_classic_collision RECEIVED_CONNECTION_REQUEST ACCEPTED_CONNECTION_REQUEST)
file(READ "${root}/cmake/jh_btstack.cmake" btstack)
require_fragments(btstack [=["${_jh_btstack_root}/src/hci.c"]=]
    _jh_btstack_base_sources _jh_btstack_ble_sources _jh_btstack_classic_sources
    _jh_btstack_hid_host_sources _jh_btstack_hid_device_sources _jh_btstack_a2dp_sink_sources
    _jh_btstack_avrcp_target_sources src/btstack_hid.c src/classic/btstack_link_key_db_memory.c
    src/classic/hid_host.c src/classic/sdp_client.c src/classic/sdp_util.c
    jh_bluetooth_gamepad_parser.c jh_bluetooth_classic_hid_memory_probe.c
    jh_bluetooth_classic_hid_probe_logic.c src/btstack_hid_parser.c
    src/classic/hid_device.c src/classic/sdp_server.c "elseif(JH_BTSTACK_CLASSIC_HID_DEVICE_FIXTURE)"
    "if(JH_BTSTACK_BLE)" "if(JH_BTSTACK_CLASSIC)" "if(JH_BTSTACK_HID_HOST)")
forbid_fragments(btstack _jh_btstack_patch "git apply" PUBLIC_CLASSIC_BLE PUBLIC_HID_HOST_BLE)
source_section(classic btstack "set(_jh_btstack_classic_sources" "set(_jh_btstack_hid_host_sources")
source_section(host btstack "set(_jh_btstack_hid_host_sources" "set(_jh_btstack_hid_device_sources")
set(minimal "${classic}${host}")
forbid_fragments(minimal src/classic/rfcomm.c src/classic/a2dp src/classic/avrcp src/classic/hfp)
source_section(avrcp btstack "set(_jh_btstack_avrcp_target_sources" "set(_jh_jh_base_sources")
require_fragments(avrcp src/classic/avrcp.c src/classic/avrcp_target.c)
forbid_fragments(avrcp src/classic/avrcp_controller.c)

# Connection diagnostics give enough context to identify a collision without
# revealing the full Bluetooth address.
file(READ "${bt}/jh_bluetooth_classic_btstack_backend.c" backend)
foreach(text IN ITEMS "Bluetooth Classic HCI connection request class=0x%06lx "
        "link=0x%02x known=%u" "connection complete status=0x%02x "
        "handle=0x%04x link=0x%02x encrypted=%u known=%u")
    contains("${backend}" "${text}" "Classic connection diagnostics")
endforeach()
lacks("${backend}" "addr=%" "Classic connection diagnostics")
forbid_fragments(backend bd_addr_to_str)
require_fragments(backend "bool scan_stop_pending;" "s_backend.scan_stop_pending = true;"
    "if (s_backend.scan_stop_pending) { complete_scan_stop();")

# Check the union of the HID and A2DP allocation wrappers. Both modes use
# L2CAP services, L2CAP channels and the in-memory link-key database.
require_fragments(btstack "ENABLE_CLASSIC = 1" "ENABLE_SDP_EXTRA_QUERIES = 1"
    "JH_BLUETOOTH_CLASSIC_HID_PROBE = 1" jh_bluetooth_a2dp_memory_probe.c)
foreach(pool IN ITEMS l2cap_service l2cap_channel btstack_link_key_db_memory_entry
        hid_host_connection hci_connection service_record_item avdtp_stream_endpoint
        avdtp_connection avrcp_connection)
    require_fragments(btstack "--wrap=btstack_memory_${pool}_get")
endforeach()
require_fragments(btstack "if(JH_BTSTACK_HID_HOST AND NOT JH_BTSTACK_A2DP_SINK)"
    [=["-Wl,--wrap=btstack_memory_hci_connection_get"]=])
file(READ "${bt}/btstack_config.h" config)
require_fragments(config [=[#include "hal/core/hal_project_config_hook.h"]=]
    "MAX_NR_HCI_CONNECTIONS 1" "MAX_NR_HID_HOST_CONNECTIONS 1"
    "MAX_NR_BTSTACK_LINK_KEY_DB_MEMORY_ENTRIES 1" "MAX_NR_L2CAP_CHANNELS 3"
    "MAX_NR_L2CAP_SERVICES 2")
contains("${config}" "Classic HID probe cannot be combined with a BLE mode" "BTstack config")

file(READ "${root}/cmake/jh_cyw43_driver.cmake" cyw43)
require_fragments(cyw43 jh_target_enable_btstack_classic_hid)
foreach(text IN ITEMS "The private Classic HID probe cannot use a public profile"
        JH_CYW43_FEATURE_UNPARSED_ARGUMENTS "Unknown CYW43 feature-stack arguments")
    contains("${cyw43}" "${text}" "CYW43 selector")
endforeach()
file(READ "${root}/link_libraries/stm32_lib/CMakeLists.txt" stm32_static)
require_fragments(stm32_static [=[CLASSIC "${_jh_stm32_has_bluetooth_classic}" HID_HOST "${_jh_stm32_has_bluetooth_hid_host}"]=])
forbid_fragments(stm32_static GAMEPAD)
file(READ "${root}/cmake/jh_rp_pico_sdk.cmake" rp)
contains("${rp}" "Bluetooth Classic HID requires a CYW43 network backend" "RP recipe")

# Pairing requires an explicit command. A known peer can reconnect or be
# replaced without exposing a page scan at startup.
file(READ "${bt}/jh_bluetooth_classic_hid_probe.c" probe)
require_fragments(probe
    "hci_set_link_key_db(btstack_link_key_db_memory_instance())"
    "sdp_client_init();"
    "hid_host_init(s_hid_descriptor, sizeof(s_hid_descriptor));"
    "jh_bluetooth_gamepad_parser_configure("
    "jh_bluetooth_gamepad_parser_parse_input("
    "hid_host_register_packet_handler(packet_handler);"
    "jh_btstack_host_acquire("
    JH_BLUETOOTH_HOST_PROFILE_CLASSIC_HID
    "gap_inquiry_start("
    "sdp_client_query_uuid16("
    "sdp_client_service_search("
    "sdp_parser_init_service_search();"
    BLUETOOTH_SERVICE_CLASS_HUMAN_INTERFACE_DEVICE_SERVICE
    BLUETOOTH_SERVICE_CLASS_PNP_INFORMATION
    "hid_host_connect(s_candidate_address, HID_PROTOCOL_MODE_REPORT, &hid_cid)"
    "hid_host_accept_connection(hid_cid, HID_PROTOCOL_MODE_BOOT)"
    "hid_host_send_set_protocol_mode("
    s_snapshot.descriptor_matches_capture
    "gap_ssp_set_auto_accept(0)"
    "gap_ssp_confirmation_response("
    "gap_pin_code_response("
    "jh_bluetooth_classic_hid_probe_logic_disconnected(&s_logic)"
    s_known_address "memcpy(s_candidate_address, s_known_address")
forbid_fragments(probe "gap_discoverable_control(1" valid_zero2_report JH_ZERO2_REPORT_ID "report[5]")
source_section(start_body probe "hal_status_t jh_bluetooth_classic_hid_probe_start("
    "hal_status_t jh_bluetooth_classic_hid_probe_service(void)")
forbid_fragments(start_body start_inquiry_cycle gap_inquiry_start)
source_section(pairing_body probe "hal_status_t jh_bluetooth_classic_hid_probe_open_pairing_window(void)"
    "hal_status_t jh_bluetooth_classic_hid_probe_authorize_pairing(void)")
require_fragments(pairing_body JH_CLASSIC_HID_PHASE_KNOWN_IDLE)

file(READ "${bt}/hal_bluetooth_classic.cpp" facade)
require_fragments(facade "return hal_text_format_mac_ex(address->bytes, out, out_size)"
    "jh_secure_zeroize(&blob, sizeof(blob))"
    "jh_secure_zeroize(&identity, sizeof(identity))"
    "jh_secure_zeroize(&s_classic.pending_key, sizeof(s_classic.pending_key))"
    "jh_secure_zeroize(&slot->identity, sizeof(slot->identity))")
file(READ "${bt}/jh_bluetooth_classic_hid_probe_logic.c" logic)
require_fragments(logic JH_CLASSIC_HID_DISCOVERY_WINDOW_MS
    "const jh_bluetooth_gamepad_snapshot_t *snapshot")
forbid_fragments(logic "report[")
file(READ "${bt}/jh_bluetooth_gamepad_identity.h" identity)
require_fragments(identity JH_BLUETOOTH_GAMEPAD_EXPECTED_NAME JH_BLUETOOTH_GAMEPAD_EXPECTED_VENDOR_ID
    JH_BLUETOOTH_GAMEPAD_EXPECTED_PRODUCT_ID JH_BLUETOOTH_GAMEPAD_EXPECTED_VERSION)
file(READ "${bt}/jh_bluetooth_gamepad_parser.h" parser)
require_fragments(parser "JH_BLUETOOTH_GAMEPAD_DESCRIPTOR_MAX = 256u"
    "JH_BLUETOOTH_GAMEPAD_REPORT_MAX = 32u" "JH_BLUETOOTH_GAMEPAD_QUEUE_CAPACITY = 16u"
    "jh_bluetooth_gamepad_parser_parse_input(" "jh_bluetooth_gamepad_parser_next(")
file(READ "${bt}/jh_bluetooth_classic_hid_memory_probe.c" memory_probe)
require_fragments(memory_probe allocation_failures high_water hci_connections)
file(READ "${root}/src/hal/hal.h" public_hal)
forbid_fragments(public_hal jh_bluetooth_classic_hid)

# Authorize each pairing once. A failed outgoing connection leaves the
# bounded reconnect loop active until the gamepad becomes ready.
file(READ "${root}/examples/29_bluetooth_gamepad/app.c" gamepad)
require_fragments(gamepad "if (!info->pairing_pending)" "else if (!s_pairingReplySent)"
    "s_pairingReplySent = true" "RECONNECT_RETRY_MS = 250u"
    "hal_elapsed_u32(now, s_reconnectAttemptMs, RECONNECT_RETRY_MS)"
    "status != HAL_EBUSY" "status != HAL_EAGAIN"
    "if (info->state != HAL_GAMEPAD_STATE_READY) { return; } s_reconnectStarted = false;")
file(READ "${root}/examples/30_bluetooth_speaker/app.c" speaker)
require_fragments(speaker "SPEAKER_CLASS_OF_DEVICE = 0x240414u"
    "identity.class_of_device = SPEAKER_CLASS_OF_DEVICE"
    "a2dp.decoded_frames != s_pairing_decoded_frames")
forbid_fragments(speaker "if (info.peer_count != 0u && info.pairing_window_open) {")
