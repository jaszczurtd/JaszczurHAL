# Files outside tools/jh that the jh build reads. The bootstrap key covers them
# together with the tools/jh sources, and tools/jh/tests/check_bootstrap.cmake
# exports them into its stand-alone tree.
include("${CMAKE_CURRENT_LIST_DIR}/../cmake/jh_host_network.cmake")
jh_host_network_sources(_jh_host_network_sources)
set(JH_OTA_HOST_SOURCES
  src/hal/network/ota/jh_ota_image.cpp
  src/hal/network/ota/jh_ota_protocol.cpp
  src/hal/security/hal_crc.cpp
  src/hal/security/hal_crypto.cpp
  src/hal/security/jh_secure_random.cpp
  src/hal/network/wireguard/core/crypto/chacha20.c
  src/hal/network/wireguard/core/crypto/chacha20poly1305.c
  src/hal/network/wireguard/core/crypto/crypto.c
  src/hal/network/wireguard/core/crypto/poly1305-donna.c)
set(JH_TLS_HOST_SOURCES
  src/hal/network/tls/BearSSL/jh_bearssl_engine.cpp
  src/hal/network/tls/BearSSL/jh_bearssl_hal_tcp_io.cpp
  src/hal/time/jh_calendar.c)
set(JH_TOOL_INPUTS
  cmake/jh_host_network.cmake ${_jh_host_network_sources}
  ${JH_OTA_HOST_SOURCES} ${JH_TLS_HOST_SOURCES}
  src/hal/network/tls/BearSSL/jh_bearssl_engine.h
  src/hal/network/tls/BearSSL/jh_bearssl_hal_tcp_io.h
  src/hal/network/tls/BearSSL/jh_bearssl_transport.h
  src/hal/time/jh_calendar.h
  src/hal/network/ota/jh_ota_image.h
  src/hal/network/ota/jh_ota_protocol.h
  src/hal/security/hal_crc.h
  src/hal/security/hal_crypto.h
  src/hal/security/jh_secure_random.h
  src/hal/network/wireguard/core/crypto/blake2s.h
  src/hal/network/wireguard/core/crypto/chacha20.h
  src/hal/network/wireguard/core/crypto/chacha20poly1305.h
  src/hal/network/wireguard/core/crypto/crypto.h
  src/hal/network/wireguard/core/crypto/poly1305-donna.h
  src/hal/network/wireguard/core/crypto/poly1305-donna-32.h
  src/hal/network/wireguard/core/crypto/x25519.h
  cmake/jh_jhbase.cmake cmake/jh_pcre2.cmake cmake/jh_verify_pcre2.cmake
  cmake/jh_bearssl.cmake cmake/jh_version_pins.cmake
  cmake/jh_install_dependencies.cmake
  cmake/jh_build_dir_guard.cmake cmake/jh_sanitizers.cmake cmake/jh_memcheck.cmake
  third_party/jhbase_version.conf
  third_party/pcre2_version.conf third_party/bearssl_version.conf config/tooling/managed_components.json
  scripts/jh_bootstrap.cmake scripts/jh_msvc_environment.cmake scripts/jh_tool_inputs.cmake
  # Host network headers, including the POSIX system-header wrappers.
  src/arpa/inet.h
  src/fcntl.h
  src/hal/bluetooth/hal_ble.h
  src/hal/core/hal_array.h
  src/hal/core/hal_assert.h
  src/hal/core/hal_compat.h
  src/hal/core/hal_compiler.h
  src/hal/core/hal_config.h
  src/hal/core/hal_layout_check.h
  src/hal/core/hal_math.h
  src/hal/core/hal_mutex_once.h
  src/hal/core/hal_project_config_hook.h
  src/hal/core/hal_runtime_config.h
  src/hal/core/hal_status.h
  src/hal/core/hal_target.h
  src/hal/core/hal_text.h
  src/hal/core/jh_endian.h
  src/hal/core/jh_handle_pool.h
  src/hal/debug/hal_debug_format.h
  src/hal/debug/jh_serial_port.h
  src/hal/generated/jh_board_fallback_config.h
  src/hal/generated/jh_board_registry.h
  src/hal/generated/jh_hal_features.h
  src/hal/gpio/hal_gpio.h
  src/hal/i2c/hal_i2c.h
  src/hal/i2c/hal_i2c_slave.h
  src/hal/impl/.mock/hal_mock.h
  src/hal/impl/.mock/host_ipv4_interfaces.h
  src/hal/network/hal_net.h
  src/hal/network/hal_network_utils.h
  src/hal/network/hal_tcp.h
  src/hal/network/hal_udp.h
  src/hal/network/hal_wifi.h
  src/hal/network/http/hal_http_files.h
  src/hal/network/http/hal_http_server.h
  src/hal/network/http/jh_http_server.h
  src/hal/network/http/jh_http_text.h
  src/hal/network/jh_net_address_utils.h
  src/hal/network/jh_net_listener.h
  src/hal/network/jh_net_nonblocking.h
  src/hal/network/jh_net_validation.h
  src/hal/network/jh_network_architecture.h
  src/hal/network/jh_network_backend.h
  src/hal/network/jh_network_facade.h
  src/hal/network/jh_network_handle_pool.h
  src/hal/network/jh_network_runtime.h
  src/hal/network/native_sockets/jh_native_sockets.h
  src/hal/network/net_console/hal_net_console.h
  src/hal/network/websocket/hal_websocket.h
  src/hal/serial/hal_serial.h
  src/hal/serial/hal_uart_config.h
  src/hal/serial/jh_serial_tx_buffer.h
  src/hal/system/hal_board.h
  src/hal/system/hal_sync.h
  src/hal/system/hal_system.h
  src/hal/system/hal_system_common.h
  src/hal/system/jh_board_runtime.h
  src/hal/time/hal_time.h
  src/netdb.h
  src/netinet/in.h
  src/sys/select.h
  src/sys/socket.h
  src/unistd.h)
unset(_jh_host_network_sources)
