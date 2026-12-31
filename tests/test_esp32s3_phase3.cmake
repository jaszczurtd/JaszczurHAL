cmake_minimum_required(VERSION 3.22)
include("${CMAKE_CURRENT_LIST_DIR}/esp_phase_helpers.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/source_assertions.cmake")

# Compare the native registry view with the descriptor on disk.
file(READ "${root}/boards/targets/esp32s3.json" target)
invoke(0 target facts --root "${root}" --target esp32s3 --json)
function(compare_fact field)
    string(JSON expected GET "${target}" ${ARGN})
    string(JSON actual GET "${stdout}" "${field}")
    if(NOT actual STREQUAL expected)
        message(FATAL_ERROR "${field}: ${actual} disagrees with descriptor ${expected}")
    endif()
endfunction()
compare_fact(target id)
compare_fact(targetStatus status)
compare_fact(isa architecture isa)
compare_fact(defaultBoard defaultBoard)
compare_fact(provider build provider)
compare_fact(supportedFeatures supportedFeatures)
json_strings(features supportedFeatures)
set(sorted "${features}")
list(REMOVE_DUPLICATES sorted)
list(SORT sorted)
if(NOT features STREQUAL sorted)
    message(FATAL_ERROR "ESP32-S3 supported features must be sorted and unique")
endif()

file(READ "${root}/cmake/esp-idf/components/jh_bearssl/CMakeLists.txt" bearssl_component)
require_fragments(bearssl_component jh_bearssl_source_manifest idf_component_register)

# Check the guard inside each function, so the next function cannot satisfy it.
file(READ "${root}/src/hal/impl/esp32/hal_ota.cpp" ota)
forbid_fragments(ota "(void)jh_hal_mutex_create_once(&s_ota.mutex)")
require_fragments(ota "bool ensure_mutex() { return jh_hal_mutex_create_once(&s_ota.mutex) != nullptr;")
function(check_guard signature failure)
    source_function_body(body ota "${signature}")
    source_has_fragment(guarded body "if (!ensure_mutex()) { return ${failure};")
    if(guarded)
        source_fragment_position(guard body "if (!ensure_mutex()) { return ${failure};")
        source_fragment_position(use body "hal_mutex_lock(s_ota.mutex)")
    endif()
    if(NOT guarded OR use LESS guard)
        message(FATAL_ERROR "${signature} must return ${failure} on mutex allocation failure")
    endif()
endfunction()
check_guard("bool hal_ota_set_port(uint16_t port)" false)
check_guard("bool hal_ota_set_hostname(const char *hostname)" false)
check_guard("bool hal_ota_set_password(const char *password)" false)
foreach(event IN ITEMS start end progress error)
    check_guard("bool hal_ota_on_${event}(hal_ota_on_${event}_callback_t callback, void *user)" false)
endforeach()
check_guard("bool hal_ota_begin(void)" false)
check_guard("void hal_ota_handle(void)" "")
check_guard("bool hal_ota_is_started(void)" false)
check_guard("hal_status_t hal_ota_confirm_boot_ex(void)" HAL_ENOMEM)
check_guard("hal_status_t hal_ota_get_boot_info_ex(hal_ota_boot_info_t *out_info)" HAL_ENOMEM)

file(READ "${root}/src/hal/impl/esp32/hal_system.cpp" stack_guard)
require_fragments(stack_guard CONFIG_FREERTOS_CHECK_STACKOVERFLOW_CANARY
    CONFIG_FREERTOS_WATCHPOINT_END_OF_STACK)
file(READ "${root}/src/hal/impl/esp32/hal_timer.cpp" esp_timer)
require_fragments(esp_timer "HAL_ATOMIC_LOAD(&s_default_pool.timer, HAL_ATOMIC_ACQUIRE)"
    "HAL_ATOMIC_STORE(&pool.timer, timer, HAL_ATOMIC_RELEASE)")

# Access to shared timer fields must use an atomic helper on the same line.
file(STRINGS "${root}/src/hal/timers/hal_timer_ext.cpp" lines)
set(number 0)
foreach(line IN LISTS lines)
    math(EXPR number "${number}+1")
    if(line MATCHES "(^|[^A-Za-z0-9_])(t|timer)->(state|alarm_id|next_fire_us|period_us)([^A-Za-z0-9_]|$)"
       AND NOT line MATCHES "HAL_ATOMIC_")
        message(FATAL_ERROR "Non-atomic timer access at line ${number}: ${line}")
    endif()
endforeach()

foreach(path IN ITEMS
        network/hal_wifi.cpp network/hal_tcp.cpp network/hal_udp.cpp
        network/tls/hal_tls.cpp network/mqtt/hal_mqtt.cpp
        network/wireguard/hal_wireguard_provider.cpp network/adapters/bsd/hal_bsd_sockets.cpp
        time/hal_time_ntp.cpp impl/esp32/esp32_network_backend.cpp
        network/native_sockets/jh_native_sockets.c)
    file(READ "${root}/src/hal/${path}" "${path}")
    forbid_fragments("${path}" "(void)jh_hal_mutex_create_once")
    require_fragments("${path}" HAL_ENOMEM)
endforeach()

# Keep cancellation and publication of a reused SDK alarm ID ordered.
file(READ "${root}/src/hal/impl/rp2040/hal_timer.cpp" rp_timer)
require_fragments(rp_timer timer_dispatch_callback cancelled_id "entry->firing"
    "__get_current_exception() == 0u")
source_section(add_alarm rp_timer "hal_timer_pool_add_alarm_us_ex(" "bool hal_timer_pool_cancel_alarm(")
set(previous -1)
foreach(fragment IN ITEMS "HAL_ATOMIC_ADD_FETCH(&dispatch->publishing" "alarm_pool_add_alarm_in_us("
        "HAL_ATOMIC_STORE(&entry.cancelled_id, HAL_ALARM_INVALID" "HAL_ATOMIC_STORE(&entry.active_id")
    source_fragment_position(at add_alarm "${fragment}")
    if(at LESS_EQUAL previous)
        message(FATAL_ERROR "Out-of-order alarm publication step ${fragment}")
    endif()
    set(previous ${at})
endforeach()
source_fragment_position(publish_end add_alarm "HAL_ATOMIC_SUB_FETCH(&dispatch->publishing" ${previous})
source_section(callback rp_timer "static int64_t HAL_RAM_FUNC(timer_dispatch_callback)("
    "static inline void timer_store_result(")
require_fragments(callback "HAL_ATOMIC_LOAD(&dispatch->publishing" "publishing != 0u ||")

file(READ "${root}/src/hal/network/hal_wifi.cpp" wifi)
require_fragments(wifi quiesce_persistent_services "const hal_status_t status = ops->set_mode(mode);
    if (status == HAL_OK && mode == HAL_WIFI_MODE_OFF) { jh_network_facade_reset_handles();")
file(READ "${root}/src/hal/impl/esp32/esp32_network_backend.cpp" backend)
source_fragment_position(attach backend "esp_netif_attach_wifi_station(s_station_netif)")
source_fragment_position(published backend "s_station_attached = true" ${attach})
