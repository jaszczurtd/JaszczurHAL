include_guard(GLOBAL)

function(jh_host_network_sources output)
  set(${output}
    src/hal/impl/.mock/host_ipv4_interfaces.c
    src/hal/impl/.mock/host_network_backend.cpp
    src/hal/impl/.mock/hal_serial.cpp
    src/hal/impl/.mock/hal_sync.cpp
    src/hal/impl/.mock/hal_system.cpp
    src/hal/core/hal_assert.cpp
    src/hal/core/hal_config.cpp
    src/hal/core/hal_text.cpp
    src/hal/core/jh_endian.cpp
    src/hal/core/jh_handle_pool.cpp
    src/hal/debug/hal_debug_format.cpp
    src/hal/serial/hal_serial.cpp
    src/hal/system/hal_board.cpp
    src/hal/network/hal_net.cpp
    src/hal/network/hal_network_utils.cpp
    src/hal/network/hal_tcp.cpp
    src/hal/network/hal_udp.cpp
    src/hal/network/hal_wifi.cpp
    src/hal/network/jh_network_backend.cpp
    src/hal/network/jh_network_handle_pool.cpp
    src/hal/network/native_sockets/jh_native_sockets.c
    src/hal/network/jh_tcp_transport.c
    src/hal/network/http/hal_http_server.c
    src/hal/network/http/hal_http_files.c
    src/hal/network/websocket/hal_websocket.c PARENT_SCOPE)
endfunction()

# Static HAL library for host programs and tools: the mock target with
# HAL_NETWORK_BACKEND_HOST, so hal_tcp, hal_udp, the resolver, the HTTP server,
# HTTP file serving and the WebSocket server run over the operating system's
# sockets (POSIX or Winsock), and HAL_HOST_REAL_TIME, so hal_millis() follows
# the host's monotonic clock and hal_delay_ms() sleeps. Link it instead of
# hal_mock; other peripherals keep the mock target's behaviour.
#
# Requires the jb::host target: set JHBASE_HOST ON before jh_add_jhbase() from
# cmake/jh_jhbase.cmake. It gives the sockets, the HTTP server and the threads of
# hostname lookups that do not wait.
function(jh_add_host_network_library TARGET_NAME)
    if(NOT TARGET jb::host)
        message(FATAL_ERROR
            "jh_add_host_network_library requires jb::host; set JHBASE_HOST "
            "ON and call jh_add_jhbase() first")
    endif()
    set(_jh_src "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src")
    jh_host_network_sources(_jh_sources)
    list(TRANSFORM _jh_sources PREPEND "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../")
    add_library(${TARGET_NAME} STATIC ${_jh_sources})
    # Consumers compile HAL headers too; C11 and C++17 are what they need.
    target_compile_features(${TARGET_NAME} PUBLIC c_std_11 cxx_std_17)
    target_include_directories(${TARGET_NAME} PUBLIC "${_jh_src}")
    target_link_libraries(${TARGET_NAME} PUBLIC jb::status PRIVATE jb::host)
    target_compile_definitions(${TARGET_NAME} PUBLIC
        HAL_TARGET_MOCK
        HAL_NETWORK_BACKEND_HOST
        HAL_HOST_REAL_TIME
        HAL_ENABLE_TCP
        HAL_ENABLE_UDP
        HAL_ENABLE_HTTP_SERVER
        HAL_ENABLE_HTTP_FILES
        HAL_ENABLE_WEBSOCKET
    )
    find_package(Threads REQUIRED)
    target_link_libraries(${TARGET_NAME} PUBLIC Threads::Threads)
    if(WIN32)
        target_link_libraries(${TARGET_NAME} PUBLIC ws2_32 iphlpapi)
    endif()
endfunction()
