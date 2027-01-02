# Network connectivity

*Also available in [Polish](../pl/15_connectivity.md).*

> **Part of [JaszczurHAL API Reference](../../en/JaszczurHAL_API.md)**

This chapter covers WiFi connections, TCP/UDP, HTTP/HTTPS and MQTT clients, HTTP and WebSocket servers, notifications, a diagnostic console, OTA updates, and WireGuard. Shared network types are defined in `hal_net.h`; the optional `HAL_ENABLE_BSD_SOCKETS` adapter provides a subset of BSD/POSIX compatibility.

JaszczurHAL supports IPv4 networking. IPv6 may work through native ESP32
or host stacks, including Windows, but it is outside the library's supported
feature set. Portable applications should use IPv4.

## Status-returning network API

Use the `_ex` variants in new code to receive a precise `hal_status_t` result for WiFi, name resolution, TCP, UDP, MQTT, and WireGuard. The existing API remains available. Status variants return the operation result-such as a byte count, accepted socket, or peer state-through an explicit output parameter. This extends the API without requiring existing code to migrate.

The mock and RP-family implementations perform WiFi, name resolution, TCP, and UDP operations in the status-returning functions. Legacy boolean, numeric, and handle-returning functions call the corresponding status variant rather than maintaining separate I/O implementations.

Representative entries include `hal_wifi_begin_station_ex()`,
`hal_wifi_ping_status_ex()`, `hal_net_resolve_ipv4_ex()`,
`hal_tcp_socket_{connect,send,recv}_ex()`,
`hal_tcp_listener_{bind,listen,accept}_ex()`,
`hal_udp_socket_{bind,sendto,recvfrom}_ex()`, legacy-packet UDP `_ex` helpers,
`hal_mqtt_{connect,publish,subscribe}_ex()` and
`hal_notify_{open,send,poll,close}()` and
`hal_wireguard_{begin,peer_up,kick_handshake}_ex()`.

Available status-returning variants:

```c
// WiFi and resolver
hal_status_t hal_wifi_set_mode_ex(hal_wifi_mode_t mode);
hal_status_t hal_wifi_disconnect_ex(bool erase_credentials);
hal_status_t hal_wifi_set_hostname_ex(const char *hostname);
hal_status_t hal_wifi_begin_station_ex(const char *ssid, const char *password,
                                       bool non_blocking);
hal_status_t hal_wifi_set_timeout_ms_ex(uint32_t timeout_ms);
hal_status_t hal_wifi_get_local_ip_ex(char *out, size_t out_size);
hal_status_t hal_wifi_get_dns_ip_ex(char *out, size_t out_size);
hal_status_t hal_wifi_get_mac_ex(char *out, size_t out_size);
hal_status_t hal_wifi_ping_status_ex(const char *host_or_ip,
                                     uint32_t timeout_ms, int *out_result);
hal_status_t hal_wifi_scan_networks_ex(int *out_count);
hal_status_t hal_wifi_get_scan_result_ex(size_t index,
                                         hal_wifi_scan_result_t *out);
hal_status_t hal_net_resolve_ipv4_ex(
    const char *host_or_ip, uint8_t out_addr[HAL_NET_IPV4_ADDR_LEN]);

// Handle-based TCP
hal_status_t hal_tcp_socket_open_ex(hal_tcp_socket_t *out_socket);
hal_status_t hal_tcp_socket_connect_ex(hal_tcp_socket_t socket,
                                       const hal_net_endpoint_t *remote,
                                       uint32_t timeout_ms);
hal_status_t hal_tcp_socket_send_ex(hal_tcp_socket_t socket, const void *data,
                                    size_t len, size_t *out_sent);
hal_status_t hal_tcp_socket_recv_ex(hal_tcp_socket_t socket, void *buffer,
                                    size_t max_len, uint32_t timeout_ms,
                                    size_t *out_received);
hal_status_t hal_tcp_listener_bind_ex(hal_tcp_listener_t listener,
                                      const hal_net_endpoint_t *local);
hal_status_t hal_tcp_listener_listen_ex(hal_tcp_listener_t listener,
                                        uint8_t backlog);
hal_status_t hal_tcp_listener_accept_ex(hal_tcp_listener_t listener,
                                        hal_net_endpoint_t *remote,
                                        uint32_t timeout_ms,
                                        hal_tcp_socket_t *out_socket);
hal_status_t hal_tcp_listener_open_ex(hal_tcp_listener_t *out_listener);

// Handle-based and compatibility UDP
hal_status_t hal_udp_socket_open_ex(hal_udp_socket_t *out_socket);
hal_status_t hal_udp_socket_bind_ex(hal_udp_socket_t socket,
                                    const hal_net_endpoint_t *local);
hal_status_t hal_udp_socket_sendto_ex(hal_udp_socket_t socket, const void *data,
                                      size_t len,
                                      const hal_net_endpoint_t *remote,
                                      size_t *out_sent);
hal_status_t hal_udp_socket_recvfrom_ex(hal_udp_socket_t socket, void *buffer,
                                        size_t max_len,
                                        hal_net_endpoint_t *remote,
                                        uint32_t timeout_ms,
                                        size_t *out_received);
hal_status_t hal_udp_begin_ex(uint16_t local_port);
hal_status_t hal_udp_parse_packet_ex(int *out_size);
hal_status_t hal_udp_read_ex(uint8_t *buffer, uint16_t max_len,
                             uint16_t *out_read);
hal_status_t hal_udp_remote_ip_ex(char *out, size_t out_size);
hal_status_t hal_udp_remote_port_ex(uint16_t *out_port);
hal_status_t hal_udp_begin_packet_ex(const char *host_or_ip,
                                     uint16_t remote_port);
hal_status_t hal_udp_begin_packet_remote_ex(void);
hal_status_t hal_udp_write_ex(const uint8_t *data, uint16_t len,
                              uint16_t *out_written);
hal_status_t hal_udp_write_str_ex(const char *text, uint16_t *out_written);
hal_status_t hal_udp_end_packet_ex(void);

// MQTT
hal_status_t hal_mqtt_set_server_ex(const char *host, uint16_t port);
hal_status_t hal_mqtt_set_callback_ex(hal_mqtt_message_callback_t callback,
                                      void *user);
hal_status_t hal_mqtt_set_keepalive_ex(uint16_t keepalive_s);
hal_status_t hal_mqtt_set_socket_timeout_ex(uint16_t timeout_s);
hal_status_t hal_mqtt_set_buffer_size_ex(uint16_t size);
hal_status_t hal_mqtt_connect_ex(const char *client_id);
hal_status_t hal_mqtt_connect_auth_ex(const char *client_id, const char *user,
                                      const char *pass);
hal_status_t hal_mqtt_loop_ex(void);
hal_status_t hal_mqtt_publish_ex(const char *topic, const uint8_t *payload,
                                 uint16_t payload_len, bool retained);
hal_status_t hal_mqtt_publish_str_ex(const char *topic, const char *payload,
                                     bool retained);
hal_status_t hal_mqtt_subscribe_ex(const char *topic, uint8_t qos);
hal_status_t hal_mqtt_unsubscribe_ex(const char *topic);

// WireGuard
hal_status_t hal_wireguard_begin_ex(
    const uint8_t local_ip[HAL_WIREGUARD_IPV4_OCTETS],
    const char *private_key, const char *remote_peer_address,
    const char *remote_peer_public_key, uint16_t remote_peer_port);
hal_status_t hal_wireguard_begin_advanced_ex(
    const uint8_t local_ip[HAL_WIREGUARD_IPV4_OCTETS], const char *private_key,
    const char *remote_peer_address, const char *remote_peer_public_key,
    uint16_t remote_peer_port,
    const uint8_t allowed_ip[HAL_WIREGUARD_IPV4_OCTETS],
    const uint8_t allowed_mask[HAL_WIREGUARD_IPV4_OCTETS]);
hal_status_t hal_wireguard_peer_up_ex(char *endpoint_ip_out,
                                      size_t endpoint_ip_out_size,
                                      uint16_t *endpoint_port_out,
                                      bool *out_peer_up);
hal_status_t hal_wireguard_kick_handshake_ex(
    const uint8_t probe_ip[HAL_WIREGUARD_IPV4_OCTETS], uint16_t probe_port,
    uint32_t min_interval_ms);
```

Common validation reports `HAL_EINVAL`. Resolver/lookup absence uses
`HAL_ENOENT`, an unavailable accept uses `HAL_EAGAIN`, pool exhaustion uses
`HAL_ENOMEM`, and an operation attempted in the wrong socket state uses
`HAL_ESTATE`. On RP CYW43 backends, public status operations consistently
report:

- `HAL_EUNSUPPORTED` when the selected board profile does not declare all
  required radio hardware;
- `HAL_EUNINIT` when that hardware is declared but has not initialized
  successfully;
- `HAL_EHW` after a probe or initialization has marked the hardware failed.

The initialization call itself returns its original driver status; later
network access reports the sticky `HAL_EHW` state. Pico+PIM730 requires both
the CYW43 and external-radio-frontend capabilities. Failed preflight does not
touch the backend or radio pins. Numeric IPv4 parsing, WireGuard address
parsing, and configuration-only MQTT setters remain usable offline. Native
transport failures that do not change the board hardware state use `HAL_EIO`.
See the public module headers for complete signatures.

## Shared network types

`hal_net.h` contains plain C value types shared by handle-based UDP, TCP, and
BSD/POSIX compatibility layers. Endpoints have family-tagged storage for IPv4
and IPv6. IPv6 storage and capability bits describe native backend behavior
and do not extend the IPv4 support boundary above. A backend returns
`HAL_EUNSUPPORTED` for address families it does not implement.

Include the shared types from their public header:

```c
#include <hal/network/hal_net.h>
```

The header defines `hal_net_family_t`, `hal_net_endpoint_t`, and
`hal_net_capabilities_t`. Capability flags are `HAL_NET_CAP_IPV4`,
`HAL_NET_CAP_IPV6`, and `HAL_NET_CAP_DUAL_STACK`; `HAL_NET_TIMEOUT_FOREVER`
requests a wait without a fixed deadline. The header is the reference for
[complete declarations](../../../src/hal/network/hal_net.h).

When `HAL_ENABLE_WIFI` is enabled, `hal_net_get_capabilities_ex(...)` reports
the selected backend's address-family capabilities. `hal_net_service()`
allows it to make bounded progress; the resolver functions are described below.

Address bytes are stored in network byte order. `addr_len` is four for IPv4
and sixteen for IPv6; `scope_id` carries an IPv6 interface scope. The `port`
field is in host byte order; POSIX adapters perform their own `htons()` /
`ntohs()` translation at the API boundary.

**Resolver notes:**
- `hal_net_resolve_ex(...)` accepts numeric addresses or hostnames, a family
  hint, and a bounded caller-owned result array. `HAL_EOVERFLOW` reports the
  required result count without writing a partial result. An unknown name and
  one without an address of the family give `HAL_ENOENT`.
- `hal_net_resolve_ipv4(...)` accepts a dotted IPv4 literal or hostname and
  writes the four octets of its first IPv4 address. The caller keeps the
  transport port separately. A name may have up to 8 IPv4 addresses, 16 on the
  host backend; `hal_net_resolve_ipv4_ex(...)` reports more as
  `HAL_EOVERFLOW`.
- The host backend returns each address once, also when the host database
  lists it several times or the C library repeats it per socket type.
- The mock backend resolves IPv4 literals, `localhost`, and test entries added
  with `hal_mock_net_set_dns_entry(...)`.
- CYW43 backends resolve numeric literals locally and use their owned lwIP
  resolver for hostnames. Hostname resolution requires initialized hardware;
  literal parsing does not.
- ESP32-S3 asks the DNS client of ESP-IDF lwIP once the WiFi/`esp_netif`
  lifecycle reaches a usable state, and returns every address the stack holds
  for the name (`CONFIG_LWIP_DNS_MAX_HOST_IP`). A resolver of your own behind
  `LWIP_HOOK_DNS_EXTERNAL_RESOLVE` can return as many at once, but passes only
  one through its later callback.
- The host backend parses IPv4 and IPv6 literals itself and resolves hostnames
  through the operating system's `getaddrinfo()`.

**Mock name-resolution functions:**
```c
void hal_mock_net_reset(void);
bool hal_mock_net_set_dns_entry(const char *host, const char *ip);
```

### ESP32-S3 native backend and verification boundary

The ESP32-S3 provider initializes NVS, `esp_netif`, the default ESP event loop,
the station netif, and the native WiFi driver behind the existing public HAL
facades. Event handlers translate station start/connect/disconnect, IPv4 lease,
scan, authentication, missing-network, reconnect, and teardown state. TCP and
UDP handles use bounded generation-checked pools over native lwIP sockets and
`select()`; the host backend shares this socket code. `HAL_ENABLE_BSD_SOCKETS` exposes ESP-IDF's native BSD API instead of
defining the shared compatibility symbols a second time.

The same graph builds the shared BearSSL TLS client, HTTP/HTTPS client,
plaintext HTTP server, plaintext WebSocket server, MQTT with optional TLS,
NTP/time, raw ESP application OTA, and WireGuard over the target's lwIP
extension port. The public API has no TLS server, HTTPS server, WSS, or
WebSocket client. `tests/fixtures/esp32s3_phase3` proves feature resolution,
source/dependency selection, compilation, linking, partitions, and artifacts;
it does not prove runtime hardware, lifecycle, rollback, or negative-security
behavior.

Hardware-validated on the Waveshare ESP32-S3-Zero against a host fixture:

- [`tests/hardware/esp32s3_network`](../../../tests/hardware/esp32s3_network/README.md)
  (basic suite): WiFi lifecycle, scan, authentication and missing-network
  failures, DHCP, DNS, ping, IPv4 UDP and TCP, sockets
  used from both application tasks, a teardown that ends receives blocked in
  the other task, the native BSD API, HTTP routes and files, network
  commands, WebSocket, the net console, malformed and slow clients, pool
  exhaustion, restart, and a stop with clients connected;
- the same fixture's `SERVICES` variant: NTP with an unreachable and an
  unresolvable primary, libc time, the TLS client with its wrong-host,
  wrong-CA, expired, not-yet-valid, missing-time, entropy, cancel,
  dropped-handshake and timeout rejections, HTTP and HTTPS clients, MQTT and
  MQTTS, and WireGuard split and full tunnels, begin/end cycles, a host-name
  endpoint, teardown with open tunnel connections, and WiFi loss under the
  tunnel;
- [`tests/hardware/esp32s3_ota`](../../../tests/hardware/esp32s3_ota/README.md):
  raw application OTA with discovery, AUTH2 rejections, faulty images and an
  interrupted transfer, trial, rollback and confirmation;
- sustained TCP, UDP and DNS traffic from both tasks, and UDP and TCP through
  a WireGuard tunnel across key renewals.

The ESP32-S3 fixture also probes native IPv6 link-local UDP and TCP. These
are additional backend diagnostics, not a supported JaszczurHAL feature.

Not yet verified on hardware: loss of the DHCP address without a disconnect,
WireGuard entropy failure, and OTA power loss.

### Host backend for programs and tools

`HAL_NETWORK_BACKEND_HOST` runs the HAL network modules inside a program on the
development machine: TCP and UDP handles, the resolver, the HTTP server, file
serving and the WebSocket server work over the operating system's sockets on
Linux (POSIX) and Windows (Winsock). It needs `HAL_TARGET_MOCK`, which supplies
the rest of the host runtime. A tool can serve a page or stream data on
`127.0.0.1` with the same API a device uses on WiFi.

CMake builds the library with one call; the HAL host tests link the same
library:

```cmake
include(${JASZCZURHAL_ROOT}/cmake/jh_jhbase.cmake)
include(${JASZCZURHAL_ROOT}/cmake/jh_host_network.cmake)
set(JHBASE_HOST ON)
jh_add_jhbase()
jh_add_host_network_library(my_tool_hal)
target_link_libraries(my_tool PRIVATE my_tool_hal)
```

The library enables `HAL_ENABLE_TCP`, `HAL_ENABLE_UDP`,
`HAL_ENABLE_HTTP_SERVER`, `HAL_ENABLE_HTTP_FILES` and `HAL_ENABLE_WEBSOCKET`,
selects `HAL_HOST_REAL_TIME` and links `ws2_32` on Windows. `JHBASE_HOST` adds
`jb::host` with the sockets and with the threads for hostname lookups that must
not wait. A tool raises the static limits on its library target, for example
`target_compile_definitions(my_tool_hal PUBLIC HAL_WEBSOCKET_MAX_PAYLOAD_SIZE=8192u)`.

A host TCP listener can bind with `local.port = 0` to let the system choose
an available port. After binding, call
`hal_tcp_listener_port_ex(listener, &port)` to read it in host byte order.

To send an IPv4 broadcast, bind a UDP socket and call
`hal_udp_socket_set_broadcast_ex(socket, true)` before sending the datagram.
`hal_net_host_visit_ipv4_broadcasts()` visits the broadcast addresses of the
host's active IPv4 interfaces. Copy an endpoint inside the callback if you
need it later, and set its port before passing it to
`hal_udp_socket_sendto_ex()`. A host without a broadcast interface yields
an empty list.

`hal_net_host_visit_ipv4_interfaces()` visits each assigned IPv4 address and
its subnet mask on active interfaces, including loopback and point-to-point
links. The callback receives host-order integers. Use `address & netmask`
for the subnet address and copy the record if you need it after the callback.
Its `index` is the number of the interface, the `scope_id` of link-local IPv6
endpoints on it, or 0 when the system does not give one.

What differs from a device:

- The operating system controls the network link. `hal_wifi` functions
  return `HAL_EUNSUPPORTED` and `hal_wifi_is_connected()` returns `false`.
- The program uses the system's own BSD socket API, so
  `HAL_ENABLE_BSD_SOCKETS` is rejected at compile time. WireGuard is not
  available.
- Winsock starts on the first socket operation and stays up until the
  process exits.
- Child processes started by the program do not inherit HAL sockets.
- A listener can bind its port again right after the previous one closed.
  On Windows the bound address is exclusive, so another process cannot take
  it over.
- With `HAL_HOST_REAL_TIME`, `hal_millis()`, `hal_micros()` and
  `hal_micros64()` count time since their first call on the host's monotonic
  clock, and `hal_delay_ms()`/`hal_delay_us()` put the thread to sleep, so the
  HTTP and WebSocket server timeouts run in real time. The mock time helpers
  (`hal_mock_set_millis()` and the like) do not exist in this build.

<a id="hal_wifi---wifi--optional---hal_enable_wifi"></a>

## `hal_wifi` - WiFi connections  *(optional - `HAL_ENABLE_WIFI`)*

For RP WiFi, select a board with an onboard radio (`picow` or `pico2w`),
or add a `pimoroni,pim730` node to a plain Pico assembly in `device_tree.json`.
ESP32-S3 uses the native radio declared by its board profile.
`HAL_ENABLE_WIFI` enables the shared API; dependent modules such as MQTT and
WireGuard enable it automatically. Network modules can also be compiled for
a plain Pico without a radio, but public calls then return `HAL_EUNSUPPORTED`
without accessing CYW43 pins.

With a radio present, `hal_wifi_set_mode_ex(HAL_WIFI_MODE_STA)` and
`hal_wifi_begin_station_ex(...)` explicitly initialize it. State queries,
scans and transport opens do not initialize the radio implicitly.

CYW43 profiles keep the radio's factory MAC address when it is present in the
module OTP. This includes Raspberry Pi-assigned addresses such as
`28:CD:C1:xx:xx:xx`. If the radio reports that its OTP MAC is unset, JaszczurHAL
uses the Pico SDK fallback convention: a locally administered unicast address
derived from the least-significant six bytes of the board UID. The fallback is
stable for a board and does not reuse the common UID prefix shared by multiple
RP boards. `hal_wifi_get_mac_ex()` and the lwIP interface both use the address
stored in the CYW43 controller state after initialization; applications must
not substitute a separately generated board-UID address when OTP is present.

For RP CYW43 profiles, `hal_wifi_begin_station_ex(..., true)` starts the join
request and returns once CYW43 accepts it. The caller may release or overwrite
the SSID and password buffers after the call returns. Service the connection by
polling `hal_wifi_get_state_ex()` or `hal_wifi_is_connected()`; those calls
advance the polling backend and expose connecting, no-network, authentication,
DHCP and connected states. Passing `false` retains the bounded blocking join
that waits for a DHCP lease.

Experimental STM32G474 support uses an external CYW43/PIM730 declared in
`device_tree.json`,
using one-wire gSPI and the same pinned lwIP stack. For example,
`examples/08_mqtt` provides the `nucleo-pim730` assembly. The base
`nucleo-g474re` board has no radio and rejects a CYW43 network build
without such a node. Station join on STM32G474 accepts
both forms: the blocking one is bounded by the configured timeout, and the
non-blocking one starts the association and reports progress through
`hal_wifi_get_state_ex()` while the service loop advances it.

```c
#include <hal/network/hal_wifi.h>

typedef enum {
    HAL_WIFI_MODE_OFF    = 0,
    HAL_WIFI_MODE_STA    = 1,
    HAL_WIFI_MODE_AP     = 2,
    HAL_WIFI_MODE_AP_STA = 3,
} hal_wifi_mode_t;

typedef enum {
    HAL_WIFI_ENC_UNKNOWN = 0,
    HAL_WIFI_ENC_NONE,
    HAL_WIFI_ENC_WPA,
    HAL_WIFI_ENC_WPA2,
    HAL_WIFI_ENC_AUTO,
} hal_wifi_encryption_t;

typedef struct {
    char                  ssid[HAL_WIFI_SSID_MAX_LEN];
    uint8_t               bssid[HAL_WIFI_BSSID_LEN];
    hal_wifi_encryption_t encryption;
    int32_t               rssi;
    int32_t               channel;
} hal_wifi_scan_result_t;

bool    hal_wifi_set_mode(hal_wifi_mode_t mode);
bool    hal_wifi_disconnect(bool erase_credentials);
bool    hal_wifi_set_hostname(const char *hostname);
const char *hal_wifi_state_to_string(hal_wifi_state_t state);
bool    hal_wifi_begin_station(const char *ssid, const char *password, bool non_blocking);
bool    hal_wifi_set_timeout_ms(uint32_t timeout_ms);
bool    hal_wifi_is_connected(void);
int     hal_wifi_status(void);
bool    hal_wifi_has_local_ip(void);
int32_t hal_wifi_rssi(void);                        // dBm
int     hal_wifi_get_strength(void);                // 0..5 bars
bool    hal_wifi_get_local_ip(char *out, size_t out_size);
bool    hal_wifi_get_dns_ip(char *out, size_t out_size);
bool    hal_wifi_get_mac(char *out, size_t out_size);
hal_status_t hal_wifi_set_mode_ex(hal_wifi_mode_t mode);
hal_status_t hal_wifi_disconnect_ex(bool erase_credentials);
hal_status_t hal_wifi_set_hostname_ex(const char *hostname);
hal_status_t hal_wifi_begin_station_ex(const char *ssid, const char *password,
                                       bool non_blocking);
hal_status_t hal_wifi_set_timeout_ms_ex(uint32_t timeout_ms);
hal_status_t hal_wifi_get_local_ip_ex(char *out, size_t out_size);
hal_status_t hal_wifi_get_dns_ip_ex(char *out, size_t out_size);
hal_status_t hal_wifi_get_mac_ex(char *out, size_t out_size);
int     hal_wifi_ping(const char *host_or_ip);      // >=0 ok, <0 error (uses timeout set by hal_wifi_set_timeout_ms)
int     hal_wifi_ping_ex(const char *host_or_ip, uint32_t timeout_ms); // >=0 ok, <0 error (per-call timeout)
hal_status_t hal_wifi_ping_status_ex(const char *host_or_ip,
                                     uint32_t timeout_ms, int *out_result);
int     hal_wifi_scan_networks(void);               // >=0 result count, <0 error
bool    hal_wifi_get_scan_result(size_t index, hal_wifi_scan_result_t *out);
hal_status_t hal_wifi_scan_networks_ex(int *out_count);
hal_status_t hal_wifi_get_scan_result_ex(size_t index,
                                         hal_wifi_scan_result_t *out);
const char *hal_wifi_encryption_to_string(hal_wifi_encryption_t encryption);
```

- **impl/rp2040:** JaszczurHAL-owned CYW43 driver and lwIP stack over PIO/gSPI.
- **impl/stm32g474:** the same CYW43/lwIP owner over the STM32G474 one-wire gSPI
  transport.
- **impl/esp32:** native ESP-IDF station lifecycle over NVS, `esp_netif`, the
  default event loop, `esp_wifi`, DHCP/DNS, scan, ping, and reconnect events.
- **impl/.mock:** state injection via mock helpers.

**Wrong WPA2 password:** the CYW43 driver does not report a wrong pre-shared
key as `HAL_WIFI_STATE_AUTH_FAILED`. The access point answers a failed four-way
handshake with a deauthentication the driver treats as a transient condition,
and it keeps retrying the association. The observable symptom on every CYW43
board is a station that stays in `HAL_WIFI_STATE_CONNECTING` (sometimes
alternating with `HAL_WIFI_STATE_CONNECTED_NO_IP`) and never reaches
`HAL_WIFI_STATE_CONNECTED`. Treat a station that never leaves those states as a
credential or signal problem; `hal_wifi_state_to_string()` names the state for a
log line. `HAL_WIFI_STATE_AUTH_FAILED` still reports
authentication failures the firmware reports as such.

**Thread safety:** The RP, STM32G474, and ESP32-S3 hardware backends serialize
public HAL wrapper calls. Internal singleton mutexes protect provider state,
network service progress, and stack access. The mock backend is a deterministic
state-injection test double for single-threaded tests.

**Mock helpers:**
```c
void        hal_mock_wifi_reset(void);
void        hal_mock_wifi_set_connected(bool connected);
void        hal_mock_wifi_set_status(int status);
void        hal_mock_wifi_set_rssi(int32_t rssi);
void        hal_mock_wifi_set_local_ip(const char *ip);
void        hal_mock_wifi_set_dns_ip(const char *ip);
void        hal_mock_wifi_set_mac(const char *mac);
void        hal_mock_wifi_set_ping_result(int result);
const char *hal_mock_wifi_get_hostname(void);
uint32_t    hal_mock_wifi_get_timeout_ms(void);
bool        hal_mock_wifi_set_scan_result(size_t index,
                                          const char *ssid,
                                          hal_wifi_encryption_t encryption,
                                          const uint8_t bssid[HAL_WIFI_BSSID_LEN],
                                          int32_t channel,
                                          int32_t rssi);
```

### CYW43 backend configuration and lifecycle

A CYW43 hardware configuration selects the shared API implementation, one bus, and its associated lwIP stack:

```c
#define HAL_NETWORK_BACKEND_CYW43
#define HAL_CYW43_STACK_LWIP
```

The RP board or device-tree configuration generates
`HAL_CYW43_BUS_PICO_PIO` and the matching pins. Pico W,
Pico 2 W, and Pico+PIM730 use the same provider lifecycle. The PIO transport
derives its 16.8 clock divider from the live `clk_sys` and
`HAL_CYW43_GSPI_TARGET_HZ` (31.25 MHz by default), selecting the matching
high/low-speed sampling program without exceeding the target. Changing
`clk_sys` while the provider is active is rejected; deinitialize the network,
change the clock, and initialize it again.

For STM32G474, declare a `pimoroni,pim730` node on `nucleo-g474re` and
select its assembly. The generated headers supply the backend, bus, stack,
and encoded pins; applications must not repeat these definitions manually.
The `nucleo-pim730` assembly in `examples/08_mqtt` uses these connections:

| PIM730 | STM32G474 | Nucleo connector |
|---|---|---|
| `CS` | `PB12` | CN10 pin 16 |
| `DAT` | `PB15` | CN10 pin 26 |
| `WL_ON` | `PB14` | CN10 pin 28 |
| `CLK` | `PB13` | CN10 pin 30 |
| `GND` | GND | CN10 pin 20 |
| `3V3` | 3.3 V | CN7 pin 16 |

PIM730 is a 3.0-3.3 V device; never connect it to 5 V. `DAT` is the combined
data input/output and host-wake line. Use short, direct wiring. The supported
PIM730 binding assumes that the PIM730 cuttable `BT_ON`-to-`WL_ON` trace is intact, so
`BT_ON`/`BL_ON` remains otherwise unconnected. Inspect that trace before using
the assembly; a cut trace requires separate Bluetooth power control, which
the PIM730 binding does not currently support.

The equivalent generated configuration is:

```c
#define HAL_NETWORK_BACKEND_CYW43
#define HAL_CYW43_BUS_STM32_GSPI
#define HAL_CYW43_STACK_LWIP
#define HAL_CYW43_PIN_WL_ON       /* encoded STM32 GPIO */
#define HAL_CYW43_PIN_CHIP_SELECT /* encoded STM32 GPIO */
#define HAL_CYW43_PIN_DATA        /* shared DAT/host-wake GPIO */
#define HAL_CYW43_PIN_CLOCK       /* encoded STM32 GPIO */
#define HAL_CYW43_MAX_TRANSACTION_BYTES 2048u
```

The four pins must be distinct, valid STM32G474 GPIOs. Transaction capacity is
at least eight bytes and a multiple of four. The polling gSPI data path is
paced from DWT cycle counts, preserving its conservative half-period across
system-clock changes. DAT changes direction between transmit and receive. The
host-wake edge is handled by a high-priority one-shot EXTI: the
ISR masks the line and schedules work, and the service path rearms it after
draining CYW43/lwIP work.

Both target backends own CYW43 power-up, firmware download, lwIP netif, DHCP,
DNS, ICMP echo, raw UDP/TCP, scans, and teardown. `hal_net_service()` performs
one bounded service pass. RP bare-metal and STM32G474 use the poll execution
model; FreeRTOS callers still use the same serialized stack context. Init,
socket/listener pools, and deinit are protected separately so teardown closes
all facade handles before stopping lwIP, the radio, and the bus.

Network memory is bounded by compile-time pools. The main controls are
`HAL_TCP_SOCKET_MAX_INSTANCES` (default 4),
`HAL_TCP_LISTENER_MAX_INSTANCES` (default 2),
`HAL_UDP_SOCKET_MAX_INSTANCES` (default 4),
`HAL_LWIP_TCP_RX_LIMIT` (default 16 KiB per TCP engine),
`HAL_LWIP_TCP_ACCEPT_QUEUE_DEPTH` (default 5), and
`HAL_LWIP_UDP_RX_QUEUE_DEPTH` (default 4). Size these together with
`HAL_CYW43_MAX_TRANSACTION_BYTES` and the selected lwIP configuration for the
target's SRAM budget.

---

<a id="halhttpclient-httphttps-client-opt-in-halenablehttpclient"></a>

<a id="hal_http_client---httphttps-client--opt-in---hal_enable_http_client"></a>

## `hal_http_client` - HTTP and HTTPS requests  *(opt-in - `HAL_ENABLE_HTTP_CLIENT`)*

Perform a single HTTP/1.1 request with a timeout. HTTP uses HAL TCP; HTTPS uses the certificate-verifying BearSSL TLS client. `HAL_ENABLE_HTTP_CLIENT` enables TCP and WiFi. HTTPS additionally requires `HAL_ENABLE_TLS`.

```c
#include <hal/network/http/hal_http_client.h>

hal_http_client_request_t request;
hal_http_client_request_init(&request);
request.transport = HAL_HTTP_CLIENT_TRANSPORT_PLAINTEXT;
request.host = "example.com";
request.port = 80u;
request.method = "GET";
request.path = "/";
request.timeout_ms = 15000u;

uint8_t body[512];
hal_http_client_response_t response;
hal_status_t status =
    hal_http_client_perform_ex(&request, body, sizeof(body), &response);
```

The request can reference caller-owned headers and an optional body. Input
validation rejects empty hosts, invalid methods, non-absolute paths, CR/LF
injection, zero ports/timeouts, and inconsistent pointer/count pairs.
`hal_http_client_request_init()` selects plaintext GET `/`, port 80, and a
15-second deadline.

For HTTPS, set `transport` to `HAL_HTTP_CLIENT_TRANSPORT_TLS`, normally use
port 443, and point `tls_security` at a configured trust store, time callback,
and entropy callback. The one-shot call creates a bounded-worker TLS client,
uses the request timeout for connect/read/write/shutdown, verifies the request
hostname through BearSSL, and closes the transport before returning. The trust
anchor and callback storage must remain valid for the entire call.

The client sends `Connection: close`, parses HTTP/1.0 or HTTP/1.1 status lines,
recognizes `Content-Length`, and reads the body until the declared length or
connection close. Response bodies are copied without a terminator.
`HAL_EOVERFLOW` reports the required body length when the caller buffer is too
small. Chunked transfer encoding returns `HAL_EUNSUPPORTED`.

A response to a HEAD request and every 204 or 304 response has no body,
whatever `Content-Length` says: the call returns when the headers end, and
`content_length` still reports the declared value. `Content-Length: 0` also
completes at the end of the headers. Interim 1xx responses are skipped until
the final response arrives; 101 is reported as `HAL_EPROTO`.

- **Implementation:** `hal/network/http/hal_http_client.cpp`.
- **Tests:** `test_hal_http_client` covers validation, fragmented response
  headers, response metadata, and bounded body copies.
  `test_hal_http_client_plaintext_compile` keeps the plaintext-only flag
  combination buildable. The verified HTTP/HTTPS client path is part of
  [`examples/18_freertos_suite`](../../../examples/18_freertos_suite/README.md).

---

<a id="halnotify-notifications-opt-in-halenablenotify"></a>

<a id="hal_notify---notifications--opt-in---hal_enable_notify"></a>

## `hal_notify` - sending notifications  *(opt-in - `HAL_ENABLE_NOTIFY`)*

Send notifications through configured channels. Each channel has a default format, timeout, and its own synchronization. Generation-tagged handles detect stale references. The shared implementation manages channel creation and closure, while the selected backend stores protocol-specific configuration.

```c
#include <hal/network/notify/hal_notify.h>

hal_notify_telegram_config_t telegram;
hal_notify_telegram_config_init(&telegram);
telegram.bot_token = TELEGRAM_BOT_TOKEN;
telegram.default_chat_id = TELEGRAM_CHAT_ID;
telegram.tls_security = &telegram_tls_security;

hal_notify_config_t notify;
hal_notify_config_init(&notify);
notify.backend = hal_notify_telegram_backend();
notify.backend_config = &telegram;
notify.device_name = "garage";

hal_notify_channel_t channel;
hal_notify_open(&notify, &channel);

hal_notify_message_t message;
hal_notify_message_init(&message);
message.title = "ECU alert";
message.body = "Coolant temperature threshold exceeded.";
message.severity = HAL_NOTIFY_SEVERITY_ERROR;

hal_notify_receipt_t receipt;
hal_notify_send(channel, &message, &receipt);
```

The first backend is enabled by `HAL_ENABLE_NOTIFY_TELEGRAM`, which propagates
`HAL_ENABLE_NOTIFY`, `HAL_ENABLE_HTTP_CLIENT`, `HAL_ENABLE_TLS` and
`HAL_ENABLE_CJSON`. It sends Telegram Bot API `sendMessage` calls through
`hal_http_client_perform_ex()`. Public `api.telegram.org` delivery requires
HTTPS and a non-NULL `hal_tls_security_config_t`; plain HTTP is accepted only
for a caller-provided custom host such as a local proxy or local Bot API
deployment. Public-host matching is ASCII case-insensitive and accepts the DNS
absolute-name trailing dot, so spelling variants cannot bypass this policy.

Backend configs keep referenced strings and TLS security storage caller-owned.
JaszczurHAL does not persist or provision the bot token or chat ID. Applications
should obtain them from their credentials/storage component, keep the referenced
buffers alive through `hal_notify_close()`, and then release them according to
that component's ownership rules. Channel-level `device_name` is inherited
by messages that do not provide their own override.

The Telegram backend prepends severity and optional device identity, for
example `[ERROR] [garage] ECU alert`. Plain-text messages longer than the
per-request `HAL_NOTIFY_TELEGRAM_TEXT_MAX` limit (3500 bytes by default) are
split at UTF-8 boundaries, preferably near whitespace, and marked `(1/N)`,
`(2/N)`, and so on. The limit includes the generated prefix and leaves margin
below Telegram's 4096-character `sendMessage` limit. Rich MarkdownV2/HTML text
is not split automatically because splitting may break caller-supplied entities;
an oversized rich-text message returns `HAL_EOVERFLOW`.

`HAL_NOTIFY_MESSAGE_SILENT` maps to Telegram `disable_notification`, while
`HAL_NOTIFY_MESSAGE_SUPPRESS_LINK_PREVIEW` uses Telegram link preview options.
Telegram HTTP/API failures are reported through `hal_status_t` and optional
`hal_notify_receipt_t` fields: HTTP/API status, provider error, retry-after and
provider message ID. `parts_sent` and `parts_total` expose multipart progress;
`HAL_NOTIFY_RECEIPT_PARTIAL_DELIVERY` means at least one part was accepted
before a later part failed. Multipart delivery is therefore not atomic.

`hal_notify_send()` is a bounded synchronous call and may perform multiple HTTP
requests for a split message. Call it from a dedicated application/RTOS worker
when the main control loop must remain responsive. `hal_notify_poll()` only
services backends that implement poll-driven progress; it does not make a
synchronous backend asynchronous. `hal_notify_close()` returns the backend
close status when closure is immediate. If another operation already holds the
channel, close is deferred and its result is returned by that final operation
when the operation itself otherwise succeeds.

- **Implementation:** `hal/network/notify/hal_notify.cpp` and
  `hal/network/notify/hal_notify_telegram.cpp`.
- **Tests:** `test_hal_notify` covers facade validation, fake-backend dispatch,
  handle lifetime and close errors, Telegram request JSON/prefixes, normalized
  public-host HTTP rejection, multipart delivery and rate-limit mapping.
  `test_hal_notify_c_compile` covers the C header interface.

---

<a id="hal_http_server---http11-server--opt-in---hal_enable_http_server"></a>

## `hal_http_server` - handling HTTP requests  *(opt-in - `HAL_ENABLE_HTTP_SERVER`)*

Handle HTTP/1.1 requests through registered routes without a dedicated server thread. The application calls the polling function regularly. The server uses `hal_tcp` sockets; `HAL_ENABLE_HTTP_SERVER` enables `HAL_ENABLE_TCP` and, in current network configurations, `HAL_ENABLE_WIFI`.

Supported behavior:

- exact method/path route matching,
- one request per TCP connection,
- `GET`, `HEAD`, `POST`, `PUT`, `DELETE` and `OPTIONS` method parsing,
- query string, request headers and request body exposure to the handler,
- buffered response body with automatic `Content-Length`,
- exact and prefix route registration,
- explicit status, content-type and response-header helpers,
- cooperative `hal_http_server_poll()` service loop.

```c
#include <hal/network/http/hal_http_server.h>

typedef enum {
  HAL_HTTP_METHOD_UNKNOWN = 0,
  HAL_HTTP_METHOD_GET,
  HAL_HTTP_METHOD_HEAD,
  HAL_HTTP_METHOD_POST,
  HAL_HTTP_METHOD_PUT,
  HAL_HTTP_METHOD_DELETE,
  HAL_HTTP_METHOD_OPTIONS
} hal_http_method_t;

typedef struct {
  const char *name;
  const char *value;
} hal_http_header_t;

typedef struct {
  hal_http_method_t method;
  const char *path;
  const char *query;
  const char *body;
  size_t body_len;
  const hal_http_header_t *headers;
  size_t header_count;
  hal_net_endpoint_t remote;
} hal_http_request_t;

typedef hal_status_t (*hal_http_handler_t)(const hal_http_request_t *request,
                                           hal_http_response_t *response,
                                           void *user);

hal_status_t hal_http_server_route(hal_http_method_t method, const char *path,
                                   hal_http_handler_t handler, void *user);
hal_status_t hal_http_server_route_prefix(hal_http_method_t method,
                                          const char *path_prefix,
                                          hal_http_handler_t handler,
                                          void *user);
void hal_http_server_clear_routes(void);
hal_status_t hal_http_server_start(uint16_t port);
hal_status_t hal_http_server_start_ex(const hal_net_endpoint_t *local);
void hal_http_server_stop(void);
bool hal_http_server_is_running(void);
void hal_http_server_poll(void);

hal_status_t hal_http_response_set_status(hal_http_response_t *response,
                                          uint16_t status_code,
                                          const char *reason);
hal_status_t hal_http_response_set_content_type(
    hal_http_response_t *response,
    const char *content_type);
hal_status_t hal_http_response_set_header(hal_http_response_t *response,
                                          const char *name,
                                          const char *value);
hal_status_t hal_http_response_write(hal_http_response_t *response,
                                     const void *data,
                                     size_t len);
hal_status_t hal_http_response_write_str(hal_http_response_t *response,
                                         const char *text);
const char *hal_http_request_get_header(const hal_http_request_t *request,
                                        const char *name);
const char *hal_http_method_to_string(hal_http_method_t method);
```

Example handler:

```c
static hal_status_t status_route(const hal_http_request_t *request,
                                 hal_http_response_t *response,
                                 void *user) {
  (void)user;
  const char *content_type =
      hal_http_request_get_header(request, "Content-Type");
  (void)content_type;
  hal_status_t status =
      hal_http_response_set_content_type(response, "application/json");
  if (status != HAL_OK) {
    return status;
  }
  return hal_http_response_write_str(response, "{\"ok\":true}");
}
```

Start and service from the application loop:

```c
hal_http_server_route(HAL_HTTP_METHOD_GET, "/api/status", status_route, NULL);
hal_http_server_start(80);

for (;;) {
  hal_http_server_poll();
}
```

`hal_http_server_start(port)` listens on every IPv4 interface.
`hal_http_server_start_ex()` takes one local address instead; a loopback
address keeps the server reachable only from the same machine, which suits
host tools:

```c
hal_net_endpoint_t local = {0};
local.family = HAL_NET_AF_INET;
local.addr_len = HAL_NET_IPV4_ADDR_LEN;
local.addr[0] = 127u;
local.addr[3] = 1u;
local.port = 8080u;
hal_status_t status = hal_http_server_start_ex(&local);
```

Both return `HAL_EINVAL` for port 0 or a malformed address,
`HAL_EUNSUPPORTED` when the backend lacks the address family and
`HAL_EBUSY` when the address is already in use. While the server runs, a
further start call returns `HAL_OK` and keeps the current listener.

Default static limits can be overridden before including HAL headers:

```c
#define HAL_HTTP_SERVER_MAX_ROUTES 8u
#define HAL_HTTP_SERVER_MAX_CLIENTS 2u
#define HAL_HTTP_SERVER_REQUEST_BUFFER_SIZE 512u
#define HAL_HTTP_SERVER_RESPONSE_BUFFER_SIZE 1024u
#define HAL_HTTP_SERVER_MAX_REQUEST_HEADERS 12u
#define HAL_HTTP_SERVER_MAX_RESPONSE_HEADERS 8u
#define HAL_HTTP_SERVER_RESPONSE_HEADER_SIZE 512u
#define HAL_HTTP_SERVER_DEFAULT_BACKLOG 2u
#define HAL_HTTP_SERVER_FIRST_BYTE_TIMEOUT_MS 5000u
#define HAL_HTTP_SERVER_REQUEST_TIMEOUT_MS 15000u
#define HAL_HTTP_SERVER_RESPONSE_TIMEOUT_MS 15000u
#define HAL_HTTP_SERVER_IDLE_TIMEOUT_MS 5000u
```

A client has to send the first byte and the whole request within their timeouts,
counted from the accept, and may not pause longer than the idle timeout. The
server checks these limits before it reads, so a request whose last bytes it
finds too late gets 408 and reaches no handler. Call `hal_http_server_poll()`
more often than the shortest limit; a slow handler uses up the time of the other
clients. An answer to HEAD has no body, also when it reports an error.

One poll call takes at most `HAL_HTTP_SERVER_MAX_CLIENTS` + 1 new connections. It
closes a connection that its client has ended before, so clients that gave up do
not push out the one behind them, and it disconnects a client that finds no free
place. A client that has closed only its sending side still gets the whole
answer.

A connection carries one request, and the server ignores bytes behind it. The
whole request may have `HAL_HTTP_SERVER_REQUEST_BUFFER_SIZE` - 2 bytes. A larger
one gets 413, for a long body as soon as the headers announce it.

Each client owns a response buffer sized as `HAL_HTTP_SERVER_RESPONSE_HEADER_SIZE`
plus `HAL_HTTP_SERVER_RESPONSE_BUFFER_SIZE` (1536 bytes by default). The handler
runs once; `hal_http_server_poll()` attempts one write per client and resumes
partial writes or `HAL_EAGAIN` on later calls. Other clients continue to be
serviced while a response waits for TCP capacity. The connection closes when
TCP has accepted all response bytes, on a transport error, or after the response
or idle timeout. Both timeouts start when the response is prepared; send progress
resets only the idle timeout. Setting a timeout to zero disables that limit.

`hal_http_response_write()` reserves one byte for a trailing NUL and rejects
oversized lengths, including values near `SIZE_MAX`, with `HAL_EOVERFLOW`.
Rejected writes leave the existing body and its length unchanged.

`hal_http_response_set_header()` copies the name and the value and checks them at
once. It returns `HAL_EINVAL` for CR or LF, for a name with a space, a colon or
a character outside printable ASCII, and for `Content-Type`, `Content-Length`,
`Transfer-Encoding` and `Connection`, which the server writes itself. Headers that
do not fit in `HAL_HTTP_SERVER_RESPONSE_HEADER_SIZE` give `HAL_EOVERFLOW`; this
buffer needs at least 129 bytes. The status line and all headers together may be
one byte shorter than the buffer. `Content-Length` always counts with as many
digits as the longest body needs, four with the default sizes, also for a short
or empty body, so a body written later cannot make the headers too long.

- **Implementation:** `hal/network/http/hal_http_server.c` over the HTTP server of
  jhbase (`jb/http_server.h`).
- **impl/.mock:** covered through the mock TCP listener/socket backend and
  `test_hal_http_server`; `test_hal_host_network` serves a request over the
  host backend on `127.0.0.1`.

---

<a id="hal_http_files---file-serving-and-upload--opt-in---hal_enable_http_files"></a>

## `hal_http_files` - HTTP file serving and uploads  *(opt-in - `HAL_ENABLE_HTTP_FILES`)*

Serve and receive files through `hal_http_server`. The application supplies file operations, so the module does not require a particular filesystem. `HAL_ENABLE_HTTP_FILES` also enables `HAL_ENABLE_HTTP_SERVER`, `HAL_ENABLE_TCP`, and `HAL_ENABLE_WIFI`.

The adapter is filesystem-neutral. It maps HTTP URLs to a mounted root and
calls application/backend callbacks for `stat`, `read` and optional `write`.
That keeps the HTTP layer reusable for RAM assets, LittleFS, FatFs/SD, flash
assets or tests.

Supported behavior:

- `GET` / `HEAD` file serving through prefix routes,
- MIME type selection from extension,
- generated weak ETags from path, size and mtime,
- `If-None-Match` -> `304 Not Modified`,
- raw `PUT` upload to a path under the mounted prefix,
- multipart/form-data `POST` upload with `path` and `file` fields,
- path traversal rejection for `..` and backslashes.

A short text such as `Uploaded` is left out when the response buffer does not
hold it. The status stays the same.

The read callback fills at most `HAL_HTTP_FILES_IO_BUFFER_SIZE` bytes per call and
fewer when the response has less room left, so it has to follow `max_len`. When it
reports more bytes, the client gets 500. `hal_http_files_clear()` forgets the
mounts and removes their routes from the server.

```c
#include <hal/network/http/hal_http_files.h>

typedef struct {
  bool exists;
  bool is_dir;
  size_t size;
  uint32_t mtime;
  const char *content_type;
  const char *etag;
} hal_http_file_info_t;

typedef hal_status_t (*hal_http_file_stat_cb_t)(
    const char *path,
    hal_http_file_info_t *out_info,
    void *user);

typedef hal_status_t (*hal_http_file_read_cb_t)(
    const char *path,
    size_t offset,
    void *buffer,
    size_t max_len,
    size_t *out_len,
    void *user);

typedef hal_status_t (*hal_http_file_write_cb_t)(
    const char *path,
    size_t offset,
    const void *data,
    size_t len,
    bool final,
    void *user);

typedef enum {
  HAL_HTTP_FILE_UPLOAD_RAW = 0,
  HAL_HTTP_FILE_UPLOAD_MULTIPART
} hal_http_file_upload_t;

typedef hal_status_t (*hal_http_file_authorize_cb_t)(
    const hal_http_request_t *request,
    hal_http_file_upload_t upload,
    void *user);

typedef struct {
  const char *url_prefix;
  const char *fs_root;
  const char *index_name;
  const char *upload_path;
  bool enable_upload;
  hal_http_file_stat_cb_t stat;
  hal_http_file_read_cb_t read;
  hal_http_file_write_cb_t write;
  hal_http_file_authorize_cb_t authorize_upload;
  void *user;
} hal_http_files_config_t;

hal_status_t hal_http_files_mount(const hal_http_files_config_t *config);
void hal_http_files_clear(void);
const char *hal_http_files_content_type_for_path(const char *path);
hal_status_t hal_http_files_make_etag(const char *path,
                                      const hal_http_file_info_t *info,
                                      char *out,
                                      size_t out_size);
```

Basic flow:

```c
hal_http_files_config_t cfg = {0};
cfg.url_prefix = "/files";
cfg.fs_root = "/www";
cfg.upload_path = "/upload";
cfg.enable_upload = true;
cfg.stat = my_stat;
cfg.read = my_read;
cfg.write = my_write;
cfg.authorize_upload = my_authorize_upload;

hal_http_files_mount(&cfg);
hal_http_server_start(80);

for (;;) {
  hal_http_server_poll();
}
```

Uploads are fail-closed: `enable_upload = true` requires both `write` and
`authorize_upload`. The authorization callback runs before multipart parsing or
filesystem writes and must return `HAL_OK`; every other status produces HTTP
403. Use TLS when credentials cross an untrusted network.

Multipart upload example:

```http
POST /upload HTTP/1.1
Content-Type: multipart/form-data; boundary=AaB03x

--AaB03x
Content-Disposition: form-data; name="path"

logs
--AaB03x
Content-Disposition: form-data; name="file"; filename="boot.txt"
Content-Type: text/plain

hello
--AaB03x--
```

With the config above, the file callback receives path
`/www/logs/boot.txt`.

A part ends at the complete boundary of the form, so a file may contain lines that
start with `--`. The name and the file name may stand without quotes. A form with
damaged part headers gets 400, and a NUL in the directory or in a file name gets
500. The service stores the files one after another, so those before a damaged
part are already written.

The current `hal_http_server` buffers each request and response in fixed-size
static buffers, so this adapter is intended for small embedded files,
configuration uploads and diagnostics rather than large streaming transfers.

Default static limits can be overridden before including HAL headers:

```c
#define HAL_HTTP_FILES_MAX_MOUNTS 2u
#define HAL_HTTP_FILES_PATH_MAX 128u
#define HAL_HTTP_FILES_ETAG_MAX 48u
#define HAL_HTTP_FILES_IO_BUFFER_SIZE 128u
```

- **Implementation:** `hal/network/http/hal_http_files.c` over the file service of
  jhbase (`jb/http_files.h`).
- **impl/.mock:** covered through mock HTTP/TCP and `test_hal_http_files`.

---

<a id="hal_websocket---websocket-server--opt-in---hal_enable_websocket"></a>

## `hal_websocket` - WebSocket server  *(opt-in - `HAL_ENABLE_WEBSOCKET`)*

Accept WebSocket connections and exchange messages with clients. HAL runs one
jhbase server over `hal_tcp`. Call `hal_websocket_server_poll()` regularly from
the same task that sends messages. `HAL_ENABLE_WEBSOCKET` enables
`HAL_ENABLE_TCP` and, in current network configurations, `HAL_ENABLE_WIFI`.

After accepting a TCP connection, the server performs the HTTP Upgrade handshake for one configured path. It then reads WebSocket frames from that socket. Supported behavior includes:

- RFC 6455 `Sec-WebSocket-Accept` handshake,
- masked client frames and unmasked server frames,
- single-frame text/binary messages,
- automatic pong response to ping (skipped without retry if TCP has no room for the first byte),
- close frame handling with disconnect callback,
- per-client send helpers and broadcast helpers,
- cooperative `hal_websocket_server_poll()` service loop.

It does not implement fragmented messages, permessage-deflate, TLS, cookies or
subprotocol negotiation. Put authentication or session policy in the
application protocol or in the HTTP page that opens the socket.

```c
#include <hal/network/websocket/hal_websocket.h>

typedef jb_websocket_client_t hal_websocket_client_t;
typedef jb_websocket_message_type_t hal_websocket_message_type_t;
typedef jb_websocket_callbacks_t hal_websocket_callbacks_t;
#define HAL_WEBSOCKET_MESSAGE_TEXT JB_WEBSOCKET_MESSAGE_TEXT
#define HAL_WEBSOCKET_MESSAGE_BINARY JB_WEBSOCKET_MESSAGE_BINARY

hal_status_t hal_websocket_server_set_callbacks(
    const hal_websocket_callbacks_t *callbacks,
    void *user);
hal_status_t hal_websocket_server_start(uint16_t port, const char *path);
hal_status_t hal_websocket_server_start_ex(const hal_net_endpoint_t *local,
                                          const char *path);
void hal_websocket_server_stop(void);
bool hal_websocket_server_is_running(void);
void hal_websocket_server_poll(void);

size_t hal_websocket_client_count(void);
bool hal_websocket_client_is_connected(hal_websocket_client_t client);

hal_status_t hal_websocket_send(hal_websocket_client_t client,
                                hal_websocket_message_type_t type,
                                const void *data,
                                size_t len);
hal_status_t hal_websocket_send_text(hal_websocket_client_t client,
                                     const char *text);
hal_status_t hal_websocket_broadcast(hal_websocket_message_type_t type,
                                     const void *data,
                                     size_t len,
                                     size_t *sent_count);
hal_status_t hal_websocket_broadcast_text(const char *text,
                                          size_t *sent_count);
hal_status_t hal_websocket_close(hal_websocket_client_t client,
                                 uint16_t close_code);
```

Minimal callback setup:

```c
static void ws_message(hal_websocket_client_t client,
                       hal_websocket_message_type_t type,
                       const uint8_t *data,
                       size_t len,
                       void *user) {
  (void)type;
  (void)user;
  hal_websocket_send(client, HAL_WEBSOCKET_MESSAGE_TEXT, data, len);
}

hal_websocket_callbacks_t cb = {0};
cb.on_message = ws_message;
hal_websocket_server_set_callbacks(&cb, NULL);
hal_websocket_server_start(81, "/ws");

for (;;) {
  hal_websocket_server_poll();
}
```

`hal_websocket_server_start(port, path)` listens on every IPv4 interface;
`hal_websocket_server_start_ex(&local, path)` binds one local address, for
example `127.0.0.1`, with the same results as `hal_http_server_start_ex()`.
The server copies the endpoint and the path.

`hal_websocket_send()` and the broadcast helpers send each frame whole or not
at all. `HAL_EAGAIN` means TCP had no room and took no byte: the client stays
open and the same message can be sent again later. When TCP takes only part of
a frame, the rest cannot follow without breaking the stream, so the server
closes the client, calls `on_disconnect` with code 1006 and returns `HAL_EIO`.
A socket error ends the same way. The server uses one static transmit buffer
and a separate receive buffer for each client.

The server copies the callbacks and passes them the supplied `user` pointer.
Keep that context alive until you replace or clear the callbacks. Stopping
the server keeps the callbacks installed. A callback may send a reply, close
a client or stop the server. Copy any message bytes you need after
`on_message` returns. The server can reuse a client index after disconnect.

Broadcasting telemetry:

```c
char msg[64];
size_t sent_count = 0u;
snprintf(msg, sizeof(msg), "uptime=%lu", (unsigned long)hal_millis());
hal_websocket_broadcast_text(msg, &sent_count);
```

Set these limits when building HAL and use the same definitions in the
application. The defaults allow two clients, a path of up to 127 bytes and
an Upgrade request of up to 510 bytes. The request buffer reserves one byte
to detect overflow and one for the terminator. The frame buffer must hold
the payload and eight bytes of overhead.
The payload limit includes control frames. Use at least two bytes for a close
code. With a one-byte limit the server closes the socket without a close frame.

```c
#define HAL_WEBSOCKET_MAX_CLIENTS 2u
#define HAL_WEBSOCKET_REQUEST_BUFFER_SIZE 512u
#define HAL_WEBSOCKET_MAX_PAYLOAD_SIZE 256u
#define HAL_WEBSOCKET_FRAME_BUFFER_SIZE (HAL_WEBSOCKET_MAX_PAYLOAD_SIZE + 8u)
#define HAL_WEBSOCKET_PATH_MAX 128u
#define HAL_WEBSOCKET_DEFAULT_BACKLOG 2u
#define HAL_WEBSOCKET_FIRST_BYTE_TIMEOUT_MS 5000u
#define HAL_WEBSOCKET_HANDSHAKE_TIMEOUT_MS 15000u
#define HAL_WEBSOCKET_HANDSHAKE_IDLE_TIMEOUT_MS 5000u
```

The timeouts limit the handshake in the same way as a request of
`hal_http_server`. A handshake that the server finds complete only after a limit
gets 408. Zero disables a limit. As in `hal_http_server`, a connection that its
client has ended before the server accepts it takes no place.

- `hal/network/websocket/hal_websocket.c` supplies the listener and buffers.
  HTTP and WebSocket use the same TCP operations in `hal/network/jh_tcp_transport.c`.
- **impl/.mock:** covered through the mock TCP listener/socket backend and
  `test_hal_websocket`; `test_hal_host_network` completes a handshake and a
  broadcast over the host backend on `127.0.0.1`.

---

<a id="hal_net_console---tcp-debug-console--opt-in---hal_enable_net_console"></a>

## `hal_net_console` - TCP diagnostic console  *(opt-in - `HAL_ENABLE_NET_CONSOLE`)*

Read logs and send commands remotely through a password-protected TCP console. The module uses `hal_tcp` sockets. `HAL_ENABLE_NET_CONSOLE` enables `HAL_ENABLE_TCP` and, in network configurations, `HAL_ENABLE_WIFI`.

The console supplements the normal debug port rather than replacing it. `hal_serial`, `deb`, and `derr` still write to UART/USB; authenticated TCP clients receive a copy. The application receives network input through a per-line callback or a polled RX buffer and can use it for a command shell or diagnostic interface.

**Security:** The API requires a non-empty password, but the connection is plain, unencrypted TCP. A password does not provide transport confidentiality. Use the console on a trusted network or through a secure tunnel or VPN.

```c
#include <hal/network/net_console/hal_net_console.h>

#define HAL_NET_CONSOLE_DEFAULT_PORT 2323u

typedef uint8_t hal_net_console_client_t;

typedef enum {
  HAL_NET_CONSOLE_EVENT_CONNECT = 0,
  HAL_NET_CONSOLE_EVENT_AUTHENTICATED,
  HAL_NET_CONSOLE_EVENT_DISCONNECT
} hal_net_console_event_t;

typedef void (*hal_net_console_event_cb_t)(hal_net_console_client_t client,
                                           hal_net_console_event_t event,
                                           void *user);
typedef hal_status_t (*hal_net_console_line_cb_t)(
    hal_net_console_client_t client,
    const char *line,
    void *user);

hal_status_t hal_net_console_set_callbacks(hal_net_console_event_cb_t event_cb,
                                           hal_net_console_line_cb_t line_cb,
                                           void *user);
hal_status_t hal_net_console_start(uint16_t port, const char *password);
void hal_net_console_stop(void);
bool hal_net_console_is_running(void);
void hal_net_console_poll(void);

size_t hal_net_console_client_count(void);
size_t hal_net_console_authenticated_count(void);
bool hal_net_console_client_is_authenticated(hal_net_console_client_t client);

hal_status_t hal_net_console_write(const void *data, size_t len);
hal_status_t hal_net_console_write_text(const char *text);
hal_status_t hal_net_console_write_to(hal_net_console_client_t client,
                                      const void *data,
                                      size_t len);
hal_status_t hal_net_console_write_text_to(hal_net_console_client_t client,
                                           const char *text);

int hal_net_console_available(void);
int hal_net_console_read(void *buffer, size_t max_len);
void hal_net_console_close(hal_net_console_client_t client);
```

Minimal command callback:

```c
static hal_status_t console_line(hal_net_console_client_t client,
                                 const char *line,
                                 void *user) {
  (void)user;
  if (strcmp(line, "status") == 0) {
    return hal_net_console_write_text_to(client, "ok\r\n");
  }
  return hal_net_console_write_text_to(client, "unknown\r\n");
}

hal_net_console_set_callbacks(NULL, console_line, NULL);
hal_net_console_start(HAL_NET_CONSOLE_DEFAULT_PORT, "change-me");

for (;;) {
  hal_net_console_poll();
}
```

Default static limits can be overridden before including HAL headers:

```c
#define HAL_NET_CONSOLE_MAX_CLIENTS 2u
#define HAL_NET_CONSOLE_RX_BUFFER_SIZE 256u
#define HAL_NET_CONSOLE_TX_BUFFER_SIZE 1024u
#define HAL_NET_CONSOLE_LINE_BUFFER_SIZE 128u
#define HAL_NET_CONSOLE_PASSWORD_MAX 64u
#define HAL_NET_CONSOLE_DEFAULT_BACKLOG 2u
#define HAL_NET_CONSOLE_AUTH_FIRST_BYTE_TIMEOUT_MS 5000u
#define HAL_NET_CONSOLE_AUTH_TIMEOUT_MS 15000u
#define HAL_NET_CONSOLE_AUTH_IDLE_TIMEOUT_MS 5000u
```

The timeouts limit the login. The console closes a client that has not completed
its password in time, also when the rest of it waits to be read. Zero disables
a limit. A connection that its client has ended before the console accepts it
takes no place.

- **shared thematic implementation:** `hal/network/net_console/hal_net_console.cpp`.
- **impl/.mock:** covered through the mock TCP listener/socket backend and
  `test_hal_net_console`.

---

<a id="hal_net_commands---httpwebsocket-command-layer--opt-in---hal_enable_net_commands"></a>

## `hal_net_commands` - commands over HTTP and WebSocket  *(opt-in - `HAL_ENABLE_NET_COMMANDS`)*

Expose application commands over HTTP and WebSocket as text or JSON. The module parses a request, dispatches it to the shared default [`hal_command_router`](23_commands.md), and writes the response to a bounded buffer. `HAL_ENABLE_NET_COMMANDS` also enables `HAL_ENABLE_COMMAND_ROUTER`, `HAL_ENABLE_HTTP_SERVER`, `HAL_ENABLE_WEBSOCKET`, `HAL_ENABLE_CJSON`, `HAL_ENABLE_TCP`, and `HAL_ENABLE_WIFI`.

Requests can be plain text:

```text
status
echo hello
```

or JSON parsed by cJSON:

```json
{"cmd":"status","args":{"verbose":true}}
```

`cmd` and `command` are accepted as command-name fields. `args` and `params`
are exposed to handlers as `json_args`; string args are also mirrored through
`args_text`.

A generic `hal_command_handler_t` sees text arguments as the binary-safe bytes
remaining after the command name. For JSON it sees the compact serialization
of the `args` or `params` value alone; a missing value produces an empty
argument view. Network requests use request, peer and session identifiers zero
and currently report no command security flags.

```c
#include <hal/network/net_commands/hal_net_commands.h>

typedef enum {
  HAL_NET_COMMANDS_FORMAT_TEXT = 0,
  HAL_NET_COMMANDS_FORMAT_JSON,
  HAL_NET_COMMANDS_FORMAT_AUTO
} hal_net_commands_format_t;

typedef hal_command_source_t hal_net_commands_source_t;

#define HAL_NET_COMMANDS_SOURCE_DIRECT HAL_COMMAND_SOURCE_DIRECT
#define HAL_NET_COMMANDS_SOURCE_HTTP HAL_COMMAND_SOURCE_HTTP
#define HAL_NET_COMMANDS_SOURCE_WEBSOCKET HAL_COMMAND_SOURCE_WEBSOCKET

typedef struct {
  hal_net_commands_source_t source;
  const char *command;
  const char *args_text;
  const cJSON *json_root;
  const cJSON *json_args;
  const hal_http_request_t *http_request;
  hal_websocket_client_t websocket_client;
} hal_net_command_request_t;

typedef hal_command_response_t hal_net_command_response_t;

typedef hal_status_t (*hal_net_command_handler_t)(
    const hal_net_command_request_t *request,
    hal_net_command_response_t *response,
    void *user);

hal_status_t hal_net_commands_register(const char *name,
                                       hal_net_command_handler_t handler,
                                       void *user);
hal_status_t hal_net_commands_unregister(const char *name);
hal_status_t hal_net_commands_clear(void);
size_t hal_net_commands_count(void);

hal_status_t hal_net_commands_execute_text(
    const char *text,
    hal_net_command_response_t *response);
hal_status_t hal_net_commands_execute_json(
    const char *json,
    size_t len,
    hal_net_command_response_t *response);
hal_status_t hal_net_commands_execute(
    const void *data,
    size_t len,
    hal_net_commands_format_t format,
    hal_net_command_response_t *response);

hal_status_t hal_net_commands_register_http_route(
    const char *path,
    hal_net_commands_format_t format);
hal_status_t hal_net_commands_handle_http_request(
    const hal_http_request_t *request,
    hal_http_response_t *response,
    hal_net_commands_format_t format);
hal_status_t hal_net_commands_handle_websocket_message(
    hal_websocket_client_t client,
    hal_websocket_message_type_t type,
    const uint8_t *data,
    size_t len,
    hal_net_commands_format_t format);
```

The compatibility registration functions store handlers in the default
router, but limit them to direct, HTTP and WebSocket sources because their
request view contains network-only parsed fields. Register a
`hal_command_definition_t` directly on the default router when one binary-safe
handler must also accept LoRa or another adapter. The network paths currently
assert no command security flags, so router policies requiring such flags
reject those requests. `hal_net_commands_count()`, unregister and clear view
the same shared handler set. `hal_net_commands_clear()` removes generic
registrations too when no handler is active, and returns `hal_status_t`:
`HAL_EBUSY` during active dispatch anywhere on the shared default router
leaves the handler set unchanged.

Response helpers append to a fixed response buffer and use `hal_status_t`:

```c
void hal_net_command_response_reset(hal_net_command_response_t *response);
hal_status_t hal_net_command_response_set_status(
    hal_net_command_response_t *response,
    hal_status_t status,
    const char *message);
hal_status_t hal_net_command_response_set_content_type(
    hal_net_command_response_t *response,
    const char *content_type);
hal_status_t hal_net_command_response_write(
    hal_net_command_response_t *response,
    const void *data,
    size_t len);
hal_status_t hal_net_command_response_write_str(
    hal_net_command_response_t *response,
    const char *text);
hal_status_t hal_net_command_response_write_json(
    hal_net_command_response_t *response,
    const cJSON *json);

const char *hal_net_commands_format_to_string(
    hal_net_commands_format_t format);
```

The shared response preserves the order of the established network fields and
adds `encoding` at the end. `message` and `content_type` are borrowed pointers;
handler-provided values must remain valid until the response has been formatted
and sent.

Basic flow:

```c
static hal_status_t status_command(const hal_net_command_request_t *request,
                                   hal_net_command_response_t *response,
                                   void *user) {
  (void)request;
  (void)user;
  cJSON *root = cJSON_CreateObject();
  if (!root) {
    return HAL_ENOMEM;
  }
  cJSON_AddStringToObject(root, "status", "ok");
  hal_status_t status = hal_net_command_response_write_json(response, root);
  cJSON_Delete(root);
  return status;
}

hal_net_commands_register("status", status_command, NULL);
hal_net_commands_register_http_route(HAL_NET_COMMANDS_DEFAULT_HTTP_PATH,
                                     HAL_NET_COMMANDS_FORMAT_AUTO);
```

For WebSocket, call the helper from the normal message callback:

```c
static void ws_message(hal_websocket_client_t client,
                       hal_websocket_message_type_t type,
                       const uint8_t *data,
                       size_t len,
                       void *user) {
  (void)user;
  hal_net_commands_handle_websocket_message(
      client, type, data, len, HAL_NET_COMMANDS_FORMAT_AUTO);
}
```

If a handler does not write a body, the dispatcher emits a small default
response in the request format. Unknown commands return `HAL_ENOENT`; JSON
parse errors return `HAL_EPROTO`. HTTP integration maps common HAL failures to
HTTP status codes (`400`, `403`, `404`, `413`, `500`) and still returns
`HAL_OK` to the HTTP server once a response was written.

Default static limits can be overridden before including HAL headers:

```c
#define HAL_COMMAND_ROUTER_MAX_COMMANDS 8u
#define HAL_COMMAND_ROUTER_NAME_MAX 32u
#define HAL_NET_COMMANDS_TEXT_BUFFER_SIZE 256u
#define HAL_COMMAND_RESPONSE_BUFFER_SIZE 512u
```

The previous `HAL_NET_COMMANDS_MAX_COMMANDS`, `HAL_NET_COMMANDS_NAME_MAX` and
`HAL_NET_COMMANDS_RESPONSE_BUFFER_SIZE` spellings remain aliases of the shared
router limits. If both forms are defined, their values must match.

- **shared thematic implementation:** `hal/network/net_commands/hal_net_commands.cpp`.
- **impl/.mock:** covered through mock HTTP/WebSocket TCP backends and
  `test_hal_net_commands`.

---


<a id="hal_ota---firmware-update-with-optional-auth2--opt-in---hal_enable_ota"></a>

## `hal_ota` - firmware updates over the network  *(opt-in - `HAL_ENABLE_OTA`)*

Receive firmware updates over HAL UDP/TCP, with optional AUTH2 authentication. RP and ESP32-S3 share discovery, data transfer, callbacks, and the public boot-state model. AUTH2 uses HMAC-SHA256 with a password-derived key. Image format and activation depend on the platform. The API synchronizes calls from multiple tasks.

```c
#include <hal/network/ota/hal_ota.h>

typedef enum {
  HAL_OTA_COMMAND_SKETCH = 0,
  HAL_OTA_COMMAND_FILESYSTEM = 1,
  HAL_OTA_COMMAND_UNKNOWN = 255
} hal_ota_command_t;

typedef enum {
  HAL_OTA_ERROR_AUTH = 1,
  HAL_OTA_ERROR_BEGIN = 2,
  HAL_OTA_ERROR_CONNECT = 3,
  HAL_OTA_ERROR_RECEIVE = 4,
  HAL_OTA_ERROR_END = 5,
  HAL_OTA_ERROR_UNKNOWN = 255
} hal_ota_error_t;

typedef void (*hal_ota_on_start_callback_t)(hal_ota_command_t command, void *user);
typedef void (*hal_ota_on_end_callback_t)(void *user);
typedef void (*hal_ota_on_progress_callback_t)(uint32_t progress, uint32_t total, void *user);
typedef void (*hal_ota_on_error_callback_t)(hal_ota_error_t error, void *user);

bool hal_ota_set_port(uint16_t port);
bool hal_ota_set_hostname(const char *hostname);
bool hal_ota_set_password(const char *password);

bool hal_ota_on_start(hal_ota_on_start_callback_t callback, void *user);
bool hal_ota_on_end(hal_ota_on_end_callback_t callback, void *user);
bool hal_ota_on_progress(hal_ota_on_progress_callback_t callback, void *user);
bool hal_ota_on_error(hal_ota_on_error_callback_t callback, void *user);

bool hal_ota_begin(void);
void hal_ota_handle(void);
bool hal_ota_is_started(void);

hal_status_t hal_ota_confirm_boot_ex(void);
hal_status_t hal_ota_get_boot_info_ex(hal_ota_boot_info_t *out_info);
```

**Behavior notes:**
- Module is available only when `HAL_ENABLE_OTA` is defined.
- It propagates `WIFI`, `UDP`, `TCP`, `CRYPTO` and `CRC`.
- `hal_ota_begin()` initializes OTA service and registers internal event hooks.
- `hal_ota_handle()` polls OTA transport and dispatches queued events to user callbacks.
- Callback handlers can be replaced or unregistered by passing `NULL`.
- Re-entering `hal_ota_begin()` clears queued mock/driver events before processing.
- With a configured non-empty password, AUTH2 binds the command, callback
  port, image size, image MD5, and independent device/client nonces. Authentication is
  accepted only from the invitation's UDP address and source port; the TCP
  callback must come from the same peer address. Legacy AUTH/200 messages are
  rejected and a non-empty host password cannot accept a direct `OK`.
- AUTH2 uses strict ASCII field framing and shortest-form decimal numbers;
  ambiguous whitespace, embedded NULs, extra fields/lines, malformed lengths,
  and leading-zero numeric aliases are rejected. Device/client nonces come
  from the target secure-random provider and host OS CSPRNG respectively.
- Omitting `hal_ota_set_password()` or passing an empty string skips AUTH2.
  This mode is unauthenticated and is suitable only for isolated development
  networks.
- RP native images contain target id, program offset, generation, version,
  payload SHA-256, HMAC-SHA256 and header CRC. The HMAC key is derived from the
  same application password used by transport authentication.
- RP native flash is split into a 16 KiB immutable boot region, equal
  `program`/`staging` slots, a phase journal, scratch sector, two redundant
  state sectors and the existing LittleFS/EEPROM tail.
- The RP boot applier swaps `program` and `staging` sector by sector. Its monotonic
  phase journal lets it resume after power loss. The staging hash is checked
  only before the swap starts; a swap that fails after the program slot
  changed is retried on the next boot instead of starting a mixed image. An
  unconfirmed trial is reverted after `HAL_RP_OTA_MAX_BOOT_ATTEMPTS` boots.
- RP accepts a new image only in the stable state. During a trial the staging
  slot holds the rollback copy, so confirm the trial first; in other states
  the upload ends with `ERR: Update Begin`.
- ESP32-S3 accepts a raw ESP application BIN, verifies the transfer MD5 and
  ESP-IDF image validation, writes the inactive OTA app partition through
  `esp_ota_*`, selects it for boot, and restarts. Its generated defaults select
  `two-ota-large` with ESP-IDF app rollback enabled. Boot status maps the
  running/boot partitions and ESP OTA image states into the public stable,
  pending, trial, rollback, and recovery modes.
- Call `hal_ota_confirm_boot_ex()` only after application self-tests have
  passed. On ESP32-S3 this calls
  `esp_ota_mark_app_valid_cancel_rollback()`. Calling it while stable is
  harmless.

- **impl/rp2040:** staging/applier implementation for RP2040 and RP2350.
- **impl/esp32:** native ESP-IDF OTA partitions and raw application images. The
  AUTH2 password is optional at the device API level; deployed systems must
  configure a non-empty secret and apply the ESP-IDF secure-boot/flash-encryption
  policy appropriate to their threat model.
- **impl/.mock:** deterministic event-injection test double.

**Thread safety:** RP-family and ESP32-S3 backends are thread-safe and
multicore-safe for public APIs. A singleton `hal_mutex_t` serializes all wrapper
calls and callback dispatch is performed outside that lock. Lazy mutex
allocation is fail-closed: boolean operations return `false`, status operations
return `HAL_ENOMEM`, and the service handler returns without touching state.

**Mock helpers:**
```c
void        hal_mock_ota_reset(void);
void        hal_mock_ota_set_begin_result(bool result);
void        hal_mock_ota_inject_start(hal_ota_command_t command);
void        hal_mock_ota_inject_end(void);
void        hal_mock_ota_inject_progress(uint32_t progress, uint32_t total);
void        hal_mock_ota_inject_error(hal_ota_error_t error);
uint16_t    hal_mock_ota_get_port(void);
const char *hal_mock_ota_get_hostname(void);
const char *hal_mock_ota_get_password(void);
uint32_t    hal_mock_ota_get_handle_count(void);
```

The target-specific project, firmware, VS Code, firewall, confirmation,
rollback, recovery, and security requirements are documented in
[Native OTA Workflow](../../en/OTAWorkflow.md). The RP reference application is
available in [`examples/25_ota`](../../../examples/25_ota/).

---

<a id="hal_udp---udp-datagrams--opt-in---hal_enable_udp"></a>

## `hal_udp` - sending and receiving datagrams  *(opt-in - `HAL_ENABLE_UDP`)*

Send and receive datagrams through independent, handle-based UDP sockets. The legacy single-socket `hal_udp_*` API remains available and uses a default handle.

```c
#include <hal/network/hal_udp.h>

#define HAL_UDP_IP_STR_LEN 16u

typedef struct hal_udp_socket_impl_t *hal_udp_socket_t;

hal_udp_socket_t hal_udp_socket_open(void);
bool hal_udp_socket_bind(hal_udp_socket_t socket,
                         const hal_net_endpoint_t *local);
int  hal_udp_socket_sendto(hal_udp_socket_t socket,
                           const void *data,
                           size_t len,
                           const hal_net_endpoint_t *remote);
int  hal_udp_socket_recvfrom(hal_udp_socket_t socket,
                             void *buffer,
                             size_t max_len,
                             hal_net_endpoint_t *remote,
                             uint32_t timeout_ms);
bool hal_udp_socket_can_recv(hal_udp_socket_t socket);
bool hal_udp_socket_can_send(hal_udp_socket_t socket);
void hal_udp_socket_close(hal_udp_socket_t socket);

bool hal_udp_begin(uint16_t local_port);
void hal_udp_stop(void);

int  hal_udp_parse_packet(void);
int  hal_udp_read(uint8_t *buffer, uint16_t max_len);

bool     hal_udp_remote_ip(char *out, size_t out_size);
uint16_t hal_udp_remote_port(void);

bool     hal_udp_begin_packet(const char *host_or_ip, uint16_t remote_port);
bool     hal_udp_begin_packet_remote(void);
uint16_t hal_udp_write(const uint8_t *data, uint16_t len);
uint16_t hal_udp_write_str(const char *text);
bool     hal_udp_end_packet(void);
```

**Behavior notes:**
- Module is available only when `HAL_ENABLE_UDP` is defined.
- `hal_udp_socket_open()` allocates a socket from
  `HAL_UDP_SOCKET_MAX_INSTANCES`; close unused sockets with
  `hal_udp_socket_close()`.
- `hal_udp_socket_bind(...)` binds a local IPv4 endpoint. On the host backend,
  port zero lets the operating system assign an ephemeral port. Embedded
  backends require a fixed port. `hal_udp_socket_bind_ex()` reports `HAL_EPERM`
  if the host denies access to the requested port.
- `hal_udp_socket_sendto(...)` sends one datagram to an IPv4 endpoint and
  returns the accepted byte count or `<0` on error.
- `hal_udp_socket_recvfrom(...)` reads from one bound socket. `timeout_ms == 0`
  is an immediate poll; `HAL_NET_TIMEOUT_FOREVER` requests a blocking wait. With
  any other timeout a datagram found after it stays for the next call.
- `hal_udp_socket_can_recv(...)` and `hal_udp_socket_can_send(...)` are
  non-consuming readiness probes for compatibility layers such as BSD
  `select()`.
- `hal_udp_begin(...)` opens/binds the legacy default UDP socket.
- `hal_udp_parse_packet()` returns packet size, `0` when no packet is available.
- `hal_udp_remote_ip(...)` and `hal_udp_remote_port()` expose sender endpoint
  captured from the last successful `hal_udp_parse_packet()`.
- `hal_udp_begin_packet_remote()` sends response datagram to that captured sender.
- `hal_udp_write(...)` / `hal_udp_write_str(...)` append payload bytes to the
  datagram opened by `hal_udp_begin_packet*()`.
- `hal_udp_stop()` clears cached remote endpoint and active packet-send context.
- When `hal_wireguard` is active, datagrams to destinations covered by the
  WireGuard route/AllowedIPs are carried through the encrypted tunnel.

- **impl/rp2040:** JaszczurHAL-owned lwIP raw UDP engine with a static socket
  pool.
- **impl/esp32:** bounded HAL handle pool over native ESP-IDF lwIP UDP sockets
  and `select()` readiness/timeouts.
- **impl/.mock:** deterministic multi-socket test double with injected inbound
  packets, captured outbound packet metadata and payload.
- **host backend:** the socket pool shared with the ESP32 backend, over the
  operating system's UDP sockets (POSIX `poll()` or Winsock `select()`); the
  single-socket legacy API is not provided. A datagram longer than the buffer
  is truncated to the buffer size and consumed, on Linux and Windows alike.

**Thread safety:** RP-family and ESP32-S3 backends are thread-safe and
multicore-safe for public APIs. Backend-local mutexes protect their static UDP
pools and stack operations. The host backend uses the same facade and socket
pool mutexes.

**Mock helpers:**
```c
void        hal_mock_udp_reset(void);
void        hal_mock_udp_inject_packet(const char *remote_ip,
                                       uint16_t remote_port,
                                       const uint8_t *payload,
                                       uint16_t len);
void        hal_mock_udp_inject_packet_to(hal_udp_socket_t socket,
                                          const char *remote_ip,
                                          uint16_t remote_port,
                                          const uint8_t *payload,
                                          uint16_t len);
void        hal_mock_udp_set_end_packet_result(bool result);
void        hal_mock_udp_set_end_packet_result_for(hal_udp_socket_t socket,
                                                   bool result);
uint16_t    hal_mock_udp_get_local_port(void);
uint16_t    hal_mock_udp_get_local_port_for(hal_udp_socket_t socket);
const char *hal_mock_udp_get_last_begin_packet_host(void);
uint16_t    hal_mock_udp_get_last_begin_packet_port(void);
const uint8_t *hal_mock_udp_get_last_tx_payload(void);
const uint8_t *hal_mock_udp_get_last_tx_payload_for(hal_udp_socket_t socket);
uint16_t    hal_mock_udp_get_last_tx_len(void);
uint16_t    hal_mock_udp_get_last_tx_len_for(hal_udp_socket_t socket);
bool        hal_mock_udp_get_last_tx_remote_for(hal_udp_socket_t socket,
                                                hal_net_endpoint_t *out);
bool        hal_mock_udp_was_end_packet_called(void);
```

---

<a id="hal_tcp---tcp-sockets-and-listeners--opt-in---hal_enable_tcp"></a>

## `hal_tcp` - client and server connections  *(opt-in - `HAL_ENABLE_TCP`)*

Establish TCP connections, transfer data, and accept incoming connections. The API distinguishes connected socket handles from listeners; accepted connections have their own handles.

```c
#include <hal/network/hal_tcp.h>

typedef struct hal_tcp_socket_impl_t *hal_tcp_socket_t;
typedef struct hal_tcp_listener_impl_t *hal_tcp_listener_t;

hal_tcp_socket_t hal_tcp_socket_open(void);
bool hal_tcp_socket_connect(hal_tcp_socket_t socket,
                            const hal_net_endpoint_t *remote,
                            uint32_t timeout_ms);
int  hal_tcp_socket_send(hal_tcp_socket_t socket,
                         const void *data,
                         size_t len);
int  hal_tcp_socket_recv(hal_tcp_socket_t socket,
                         void *buffer,
                         size_t max_len,
                         uint32_t timeout_ms);
bool hal_tcp_socket_can_recv(hal_tcp_socket_t socket);
bool hal_tcp_socket_can_send(hal_tcp_socket_t socket);
bool hal_tcp_socket_is_connected(hal_tcp_socket_t socket);
void hal_tcp_socket_shutdown(hal_tcp_socket_t socket);
void hal_tcp_socket_close(hal_tcp_socket_t socket);

hal_tcp_listener_t hal_tcp_listener_open(void);
bool hal_tcp_listener_bind(hal_tcp_listener_t listener,
                           const hal_net_endpoint_t *local);
bool hal_tcp_listener_listen(hal_tcp_listener_t listener, uint8_t backlog);
hal_tcp_socket_t hal_tcp_listener_accept(hal_tcp_listener_t listener,
                                         hal_net_endpoint_t *remote,
                                         uint32_t timeout_ms);
bool hal_tcp_listener_can_accept(hal_tcp_listener_t listener);
void hal_tcp_listener_close(hal_tcp_listener_t listener);
```

**Behavior notes:**
- Module is available only when `HAL_ENABLE_TCP` is defined.
- `hal_tcp_socket_open()` allocates a client socket from
  `HAL_TCP_SOCKET_MAX_INSTANCES`; close unused sockets with
  `hal_tcp_socket_close()`.
- `hal_tcp_socket_connect(...)` connects to an IPv4 endpoint. The address
  family must be `HAL_NET_AF_INET` and the port must be non-zero. The timeout
  covers the whole call, and a connection made after it gives `HAL_ETIMEOUT`,
  too.
- Close the socket and open another one to connect to a different endpoint. On
  a PC and on the ESP32, such a call returns `HAL_ESTATE` and changes nothing
  during an attempt, on a connected socket or while another call still waits
  for the outcome. There a timeout ends only the wait: repeat the call with the
  same endpoint to go on with the attempt or to use a connection made in the
  meantime. After `hal_tcp_socket_shutdown()`, a call makes a new connection. It
  does so too once the peer has ended the old one and you have read its last
  bytes.
- RP2040, RP2350 and STM32G474 end the attempt at the timeout and drop the
  previous attempt or connection on every call. A connect that still waits for
  the dropped attempt and a receive that waits for data of the dropped
  connection return `HAL_ECANCELED`, also when the new attempt fails.
- `timeout_ms == 0` means an immediate/non-blocking receive poll.
  `HAL_NET_TIMEOUT_FOREVER` requests a blocking receive without a fixed
  deadline. With any other timeout a receive or an accept takes nothing after
  the time has passed: bytes and clients that it finds too late, for example
  because a task of a higher priority was running, stay for the next call.
- `hal_tcp_socket_send(...)` returns the accepted byte count or `<0` on error. A
  peer that has ended only its own side still gets the bytes.
- Use `hal_tcp_socket_send_ex(...)` to distinguish temporary send-buffer
  exhaustion (`HAL_EAGAIN`) from connection errors. Writes may be partial;
  resume after `out_sent` bytes. The shared lwIP backend also returns
  `HAL_EAGAIN` when `tcp_write()` temporarily lacks queue memory.
- `hal_tcp_socket_recv(...)` returns bytes read, `0` on timeout/no data/peer
  close, or `<0` for invalid handles/arguments. After a lost connection the
  bytes that arrived before the loss come first and an error follows, also when
  a send met the loss before the receive.
- `hal_tcp_socket_is_connected(...)` returns `false` once the peer has closed
  its side and every received byte has been read. Bytes that arrived before
  the close stay readable, so after a `0` from `hal_tcp_socket_recv(...)`
  this call tells the end of the stream apart from an idle connection on
  every backend.
- `hal_tcp_socket_can_recv(...)` and `hal_tcp_socket_can_send(...)` are
  non-consuming readiness probes for compatibility layers such as BSD
  `select()`.
- `hal_tcp_socket_shutdown(...)` stops I/O but keeps the handle allocated. It
  also ends an attempt in progress; a connect that waits for it returns
  `HAL_ECANCELED`, and a receive that waits for data returns `HAL_OK` without
  bytes.
- `hal_tcp_socket_close(...)` stops the backend client and returns the handle
  to the static pool. Unread input makes the system reset the connection, and the
  peer can then lose the end of what was sent to it. A PC and the ESP32 first read
  up to 8 KiB of such input.
- `hal_tcp_listener_open()` allocates a listener from
  `HAL_TCP_LISTENER_MAX_INSTANCES`; close unused listeners with
  `hal_tcp_listener_close()`.
- `hal_tcp_listener_bind(...)` binds an IPv4 local endpoint
  (`HAL_NET_AF_INET`) with a non-zero port. Some native backends also accept
  IPv6 endpoints as backend behavior outside JaszczurHAL's support guarantees.
- `hal_tcp_listener_listen(...)` starts accepting clients with a non-zero
  backlog. The portable mock caps pending clients at
  `HAL_TCP_LISTENER_BACKLOG_MAX`; real backends may apply their own platform
  limit.
- `hal_tcp_listener_accept(...)` returns a connected `hal_tcp_socket_t` from
  the normal TCP socket pool. `timeout_ms == 0` polls immediately and
  `HAL_NET_TIMEOUT_FOREVER` requests a blocking wait. The client may have ended
  its connection while it waited in the queue; check it with
  `hal_tcp_socket_is_connected(...)`.
- `hal_tcp_listener_can_accept(...)` probes pending-client readiness without
  consuming the accepted socket.
- `hal_tcp_listener_close(...)` stops only the listener. Already accepted
  client sockets remain independent and must be closed separately.
- When `hal_wireguard` is active, connections to destinations covered by the
  WireGuard route/AllowedIPs are carried through the encrypted tunnel.

- **impl/rp2040:** JaszczurHAL-owned lwIP raw TCP engine with static socket and
  listener pools.
- **impl/esp32:** bounded HAL handle pool over the sockets of jhbase
  (`jb/socket.h`) on native ESP-IDF lwIP, including timed connect,
  bind/listen/accept, shutdown, and `select()` readiness.
  Sockets stay non-blocking: a send to a peer that stops reading returns a
  partial count or `HAL_EAGAIN` instead of stalling the caller. A WiFi
  disconnect or shutdown ends a receive, accept or connect that another task
  waits in within about 50 ms with `HAL_ECANCELED`, also for UDP, where lwIP
  does not wake the waiter itself.
- **impl/.mock:** deterministic client/listener test double with scripted
  connect result, injected RX bytes, captured TX payload, captured remote
  endpoint and per-listener pending-client queues.
- **host backend:** the sockets of jhbase as in the ESP32 backend, over the
  operating system's TCP sockets, with the same timed connect,
  bind/listen/accept, readiness checks and non-blocking send;
  `test_hal_host_network` runs it over loopback.

**Thread safety:** RP-family and ESP32-S3 backends are thread-safe and
multicore-safe for public APIs. Backend-local mutexes protect their static TCP
pools and stack operations. The host backend uses the same facade and socket
pool mutexes.

**Mock helpers:**
```c
void        hal_mock_tcp_reset(void);
void        hal_mock_tcp_set_connect_result(bool result);
void        hal_mock_tcp_set_connect_pending_polls(uint32_t polls);
void        hal_mock_tcp_set_connect_step_ms(uint32_t ms);
bool        hal_mock_tcp_queue_connect_status(hal_status_t status);
void        hal_mock_tcp_inject_rx(hal_tcp_socket_t socket,
                                   const uint8_t *payload,
                                   uint16_t len);
void        hal_mock_tcp_set_next_rx(const uint8_t *payload, uint16_t len);
bool        hal_mock_tcp_queue_next_rx(const uint8_t *payload, uint16_t len);
const uint8_t *hal_mock_tcp_get_last_tx_payload(hal_tcp_socket_t socket);
uint16_t    hal_mock_tcp_get_last_tx_len(hal_tcp_socket_t socket);
uint16_t    hal_mock_tcp_get_unread_len(hal_tcp_socket_t socket);
bool        hal_mock_tcp_get_remote_endpoint(hal_tcp_socket_t socket,
                                             hal_net_endpoint_t *out);
bool        hal_mock_tcp_listener_inject_client(hal_tcp_listener_t listener,
                                                const hal_net_endpoint_t *remote);
bool        hal_mock_tcp_listener_inject_ended_client(
    hal_tcp_listener_t listener, const hal_net_endpoint_t *remote);
uint16_t    hal_mock_tcp_listener_get_local_port(hal_tcp_listener_t listener);
uint8_t     hal_mock_tcp_listener_get_backlog(hal_tcp_listener_t listener);
uint8_t     hal_mock_tcp_listener_get_pending_count(hal_tcp_listener_t listener);
```

---

<a id="hal_tls---tls-client--opt-in---hal_enable_tls"></a>

## `hal_tls` - encrypted client connections  *(opt-in - `HAL_ENABLE_TLS`)*

Establish encrypted TLS client connections with server verification through BearSSL. The shared API is transport-independent and uses generation-tagged handles. Enabling the module also enables TCP and WiFi, but neither enables nor requires the BSD adapter.

```c
#include <hal/network/tls/hal_tls.h>

hal_tls_client_config_t config;
hal_tls_client_t client = NULL;
hal_tls_trust_anchor_storage_t ca_storage;

hal_tls_trust_anchor_from_der_ex(ca_der, ca_der_length, &ca_storage);

hal_tls_security_config_t security = {
    .trust_anchors = &ca_storage.anchor,
    .trust_anchor_count = 1u,
    .get_time = hal_tls_default_time,
    .get_entropy = hal_tls_default_entropy,
};

hal_tls_client_config_init(&config);
hal_tls_client_create_ex(&config, &client);
hal_tls_client_configure_server_ex(client, "example.com", 443u);
hal_tls_client_configure_security_ex(client, &security);
hal_tls_client_connect_ex(client);

while (hal_tls_client_poll_ex(client) == HAL_EAGAIN) {
  hal_net_service();
}

hal_tls_client_write_ex(client, request, request_length, &written);
hal_tls_client_read_ex(client, response, sizeof(response), &received);
hal_tls_client_shutdown_ex(client);
hal_tls_client_close_ex(client);
```

`hal_tls_client_config_init()` selects poll execution, a 5-second finite
transport timeout, a 15-second operation timeout, and four provider steps per
poll. Applications may select `HAL_TLS_EXECUTION_BOUNDED_WORKER` when a
task created by the application makes the connect call and may wait in it.
JaszczurHAL does not create or schedule that task. Both timeout fields must
remain finite and non-zero.

With poll execution `hal_tls_client_connect_ex()` only starts the connection:
it records the deadline and returns `HAL_EAGAIN`. Each
`hal_tls_client_poll_ex()` then performs one short step. The steps are the time
and entropy callbacks, the hostname lookup, the TCP connection to the resolved
addresses in sequence, and the handshake. A step that fails is the result of
that poll, so check the status of every poll and not only of the connect call.

With `HAL_TLS_EXECUTION_BOUNDED_WORKER` the connect call performs the same
steps itself, up to the first step of the handshake, and sleeps between them
while the network owes an answer. The connecting task is then the only one
that advances the client: `hal_tls_client_poll_ex()` from another task returns
`HAL_EBUSY` until the call ends. Other tasks may still close the client or
cancel the connection, which the connecting task ends with `HAL_ECANCELED`.

`operation_timeout_ms` covers the whole setup, from the connect call to the
connected state. `transport_timeout_ms` limits one TCP attempt; when it passes,
the client tries the next resolved address, also when the connection completes
just after the limit. A connection or a handshake that completes after
`operation_timeout_ms` gives `HAL_ETIMEOUT`. `hal_tls_client_cancel_ex()` ends
the setup at any step and releases the pending lookup, the socket and the
BearSSL state.

The time and entropy callbacks run inside one step, so with poll execution they
must return quickly. A callback that fails ends the setup with its status;
`HAL_EAGAIN` would read as a setup in progress, so the client reports `HAL_EIO`
instead. A cancel request or the deadline that passes while a security callback
runs ends the operation as soon as the callback returns.

On the host backend a worker thread asks the system
resolver, so the lookup takes no longer than the other steps. The system
resolver cannot be interrupted: a lookup that was cancelled or timed out keeps
its thread until the resolver returns. The backend runs four lookups at a
time, and a connection that needs a fifth fails with `HAL_EBUSY`.

Security configuration requires at least one RSA or EC trust anchor plus time
and entropy callbacks. `hal_tls_trust_anchor_from_der_ex()` decodes a DER CA
certificate into fixed caller-owned storage; all referenced trust buffers must
remain alive until the client closes. `hal_tls_default_time()` requires a
plausible synchronized clock, and `hal_tls_default_entropy()` uses the selected
target's secure entropy provider.

A handshake with an RSA-2048 certificate uses about 4.3 KB of the stack of the
task that polls the client, so give that task at least 6 KB. In FreeRTOS builds
and on ESP32 `HAL_FREERTOS_TASK0_STACK` sets it. On RP2040 and RP2350 without
FreeRTOS the stack of core 0 is limited to 4 KB, and the rest goes to the stack
memory of core 1. TLS works there only while core 1 is unused and
`HAL_ENABLE_STACK_GUARD` is off. An application that needs TLS and both cores
should use FreeRTOS.

BearSSL receives the configured hostname for SNI and certificate identity
verification. It validates the chain, certificate validity period, and
hostname. An optional `server_public_key_sha256` adds a SHA-256 public-key pin
after certificate validation. Cancellation and service callbacks allow long
operations to stop cooperatively and keep the network/watchdog progressing.
Client handles are generation-checked; close releases the pool slot and stale
copies remain invalid.

The core TLS path looks the hostname up in steps that do not wait and owns a
native `hal_tcp_socket_t`. A name with more than 8 addresses, IPv4 and IPv6
together (16 on the host backend), ends with `HAL_EOVERFLOW`. BearSSL record progression uses a small private transport
interface rather than POSIX descriptors. This keeps TLS usable when
`HAL_ENABLE_BSD_SOCKETS` is disabled.

BSD sockets remain independently supported TLS transports. When both flags are
enabled, the BearSSL BSD adapter maps an existing descriptor's non-blocking
`send()`/`recv()` operations into the same private BearSSL transport interface.
Applications and third-party TLS clients that use BSD I/O continue to operate
over the public socket API; enabling native `hal_tls` does not change descriptor
ownership or BSD semantics.

**Implementation:**

- `hal_tls.cpp` owns lifecycle, DNS resolution, native HAL TCP transport and
  provider-independent security configuration;
- `hal/network/tls/BearSSL/jh_bearssl_hal_tcp_io.*` adapts HAL TCP;
- `hal/network/tls/BearSSL/jh_bearssl_bsd_io.*` is the optional
  TLS-over-BSD bridge;
- `hal/network/tls/BearSSL/jh_bearssl_engine.*` advances records through
  either transport without depending on either socket representation.

**Tests:** `test_hal_tls` covers the public lifecycle, `test_bearssl_provider`
covers native transport-independent engine behavior and TLS-over-BSD I/O, and
the configuration probes exercise independent TLS/BSD selection.
`tests/run_bearssl_native_integration.sh` creates a temporary RSA CA and a
`localhost` server certificate with DNS/IP SANs, starts a loopback OpenSSL
server, and verifies the valid case plus wrong-host, before-validity, and
after-validity failures. The generated private keys and certificates are
removed on exit.

---

## BSD sockets adapter  *(opt-in - `HAL_ENABLE_BSD_SOCKETS`)*

Enabling this module automatically enables UDP, TCP and WiFi. CYW43 and mock
builds use the minimal IPv4 BSD/POSIX compatibility layer over `hal_udp` and
`hal_tcp` described below. ESP32-S3 exposes the native BSD API already provided
by ESP-IDF lwIP; the shared adapter deliberately defines no competing socket
symbols on that target.

```c
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <fcntl.h>
#include <sys/select.h>
#include <unistd.h>

int socket(int domain, int type, int protocol);
int bind(int sockfd, const struct sockaddr *addr, socklen_t addrlen);
int listen(int sockfd, int backlog);
int accept(int sockfd, struct sockaddr *addr, socklen_t *addrlen);
int connect(int sockfd, const struct sockaddr *addr, socklen_t addrlen);
ssize_t send(int sockfd, const void *buf, size_t len, int flags);
ssize_t recv(int sockfd, void *buf, size_t len, int flags);
ssize_t sendto(int sockfd, const void *buf, size_t len, int flags,
               const struct sockaddr *dest_addr, socklen_t addrlen);
ssize_t recvfrom(int sockfd, void *buf, size_t len, int flags,
                 struct sockaddr *src_addr, socklen_t *addrlen);
int setsockopt(int sockfd, int level, int optname,
               const void *optval, socklen_t optlen);
int getsockopt(int sockfd, int level, int optname,
               void *optval, socklen_t *optlen);
int getsockname(int sockfd, struct sockaddr *addr, socklen_t *addrlen);
int getpeername(int sockfd, struct sockaddr *addr, socklen_t *addrlen);
int shutdown(int sockfd, int how);
int fcntl(int fd, int cmd, ...);
int select(int nfds, fd_set *readfds, fd_set *writefds, fd_set *exceptfds,
           struct timeval *timeout);
int close(int fd);
ssize_t read(int fd, void *buf, size_t count);
ssize_t write(int fd, const void *buf, size_t count);

uint16_t htons(uint16_t hostshort);
uint16_t ntohs(uint16_t netshort);
uint32_t htonl(uint32_t hostlong);
uint32_t ntohl(uint32_t netlong);
in_addr_t inet_addr(const char *cp);
int inet_pton(int af, const char *src, void *dst);
const char *inet_ntop(int af, const void *src, char *dst, socklen_t size);

struct addrinfo;
int getaddrinfo(const char *node, const char *service,
                const struct addrinfo *hints, struct addrinfo **res);
void freeaddrinfo(struct addrinfo *res);
const char *gai_strerror(int errcode);
```

**Shared-adapter MVP scope:** `AF_INET`, `SOCK_STREAM`, `SOCK_DGRAM`, TCP/UDP protocols,
`sockaddr_in`, byte-order helpers, IPv4 text/binary conversion, and one-result
IPv4 `getaddrinfo()`. Descriptor values start at `HAL_BSD_SOCKET_FD_BASE` and
are stored in a table sized by `HAL_BSD_SOCKET_MAX_FDS`.

**Behavior notes:**
- `socket(AF_INET, SOCK_DGRAM, 0/IPPROTO_UDP)` maps to
  `hal_udp_socket_open()`.
- `socket(AF_INET, SOCK_STREAM, 0/IPPROTO_TCP)` maps to
  `hal_tcp_socket_open()`.
- The adapter inherits normal `hal_udp`/`hal_tcp` routing. When
  `hal_wireguard` is active, traffic to destinations covered by the WireGuard
  route/AllowedIPs is carried through the encrypted tunnel. This is network-layer
  tunneling and does not replace TLS sockets, which provide end-to-end
  application/session-layer encryption.
- BSD sockets can be used as the transport for TLS libraries. The bundled
  BearSSL BSD adapter remains available when both `HAL_ENABLE_BSD_SOCKETS` and
  `HAL_ENABLE_TLS` are selected; the native `hal_tls` facade uses HAL TCP
  directly and therefore does not force BSD sockets into unrelated builds.
- UDP `sendto()` auto-binds to an ephemeral local port when the socket was not
  explicitly bound.
- UDP `connect()` stores a default peer endpoint and auto-binds if needed.
  After that, `send()`/`write()` transmit datagrams to that peer, while
  `recv()`/`read()` receive datagrams without returning a source address. Unlike
  POSIX connected UDP, the adapter does not filter incoming datagrams by that
  peer; it accepts the next datagram delivered by the HAL UDP socket.
- TCP `bind()` stages the local endpoint; `listen()` converts the descriptor to
  a HAL TCP listener. Accepted clients receive separate socket descriptors.
- `getaddrinfo(...)` resolves IPv4 literals or hostnames through
  `hal_net_resolve_ipv4(...)`. `service` must be numeric. Supported hint flags
  are `AI_PASSIVE`, `AI_CANONNAME`, `AI_NUMERICHOST`, `AI_NUMERICSERV` and
  `AI_ADDRCONFIG`; IPv6 remains outside the adapter.
- `setsockopt(...)` accepts `SOL_SOCKET` + `SO_REUSEADDR`/`SO_REUSEPORT`,
  `SO_RCVTIMEO` and `SO_SNDTIMEO`. `getsockopt(...)` reports those values and
  `SO_ERROR`; reading `SO_ERROR` clears the stored adapter error. Timeout
  options are stored with millisecond resolution, so sub-millisecond `timeval`
  values may round up when read back.
- `getsockname(...)` reports the local endpoint known to the adapter. TCP
  clients that did not explicitly `bind()` may report `0.0.0.0:0` because the
  HAL TCP API does not expose the backend-assigned local port.
- `getpeername(...)` reports the connected TCP or UDP peer, including TCP
  sockets returned by `accept()`. It fails with `ENOTCONN` before a peer is
  known.
- Blocking calls use `HAL_NET_TIMEOUT_FOREVER` by default. `SO_RCVTIMEO` affects
  `accept()`, `recv()`/`read()` and `recvfrom()`; `SO_SNDTIMEO` affects
  `connect()` timeout selection. `fcntl(F_SETFL, O_NONBLOCK)` makes
  `accept()`, `connect()`, `recv()`/`read()` and `recvfrom()` use immediate HAL
  polls; `MSG_DONTWAIT` does the same per call for `recv`, `recvfrom`, `send`
  and `sendto`.
- Minimal `select()` supports read/write readiness for HAL socket descriptors.
  `exceptfds` is accepted and cleared; `poll()` remains outside this stage.
- Non-blocking TCP `connect()` is best-effort, not a full POSIX pending-connect
  state machine. The adapter performs one immediate HAL connect attempt. If it
  succeeds, the descriptor becomes writable and `SO_ERROR` is zero. If it does
  not complete immediately, `connect()` returns `-1`/`EINPROGRESS` and stores
  `EINPROGRESS` in `SO_ERROR`, but no background connect remains pending; retry
  `connect()` later or use blocking/timeout-based connect.
- Closing a descriptor from another task while a blocking `connect()`,
  `accept()`, `recv()` or `recvfrom()` is waiting does not provide asynchronous
  cancellation. The adapter releases its fd-table lock while waiting and
  re-validates descriptors after the backend call returns, but callers that need
  cancellable waits should use `O_NONBLOCK` plus `select()` polling.
- Unsupported flags/operations fail with `errno`.

- **shared thematic implementation:** `hal/network/adapters/bsd/hal_bsd_sockets.cpp`
  contains the fd-table adapter, address conversion helpers and `netdb.h`
  resolver support.
- **impl/esp32:** native ESP-IDF lwIP BSD headers and symbols; descriptor and
  option behavior follows the pinned ESP-IDF configuration rather than the
  shared adapter's fixed fd table.
- **impl/.mock tests:** `test_bsd_sockets` covers behavior and errno mapping;
  `test_bsd_sockets_c_compile` verifies simple C TCP/UDP client/server shapes,
  `getaddrinfo()` and `setsockopt()` compile and link against the compatibility
  headers.

---

<a id="hal_wireguard---wireguard-tunnel-wrapper--opt-in---hal_enable_wireguard"></a>

## `hal_wireguard` - WireGuard VPN tunnel  *(opt-in - `HAL_ENABLE_WIREGUARD`)*

Configure a WireGuard tunnel and communicate with its peer through a shared interface backed by WireGuard/lwIP. The API synchronizes calls from multiple tasks.

```c
#include <hal/network/wireguard/hal_wireguard.h>

#define HAL_WIREGUARD_IPV4_OCTETS 4u
#define HAL_WIREGUARD_IP_STR_LEN 16u
#define HAL_WIREGUARD_KEEPALIVE_DEFAULT_S 25u
#define HAL_WIREGUARD_KEEPALIVE_MAX_S 180u

typedef struct {
  uint8_t local_ip[HAL_WIREGUARD_IPV4_OCTETS];
  const char *private_key;
  const char *remote_peer_address;
  const char *remote_peer_public_key;
  uint16_t remote_peer_port;
  const char *preshared_key;
  uint8_t allowed_ip[HAL_WIREGUARD_IPV4_OCTETS];
  uint8_t allowed_mask[HAL_WIREGUARD_IPV4_OCTETS];
  uint16_t keepalive_s;
} hal_wireguard_config_t;

hal_status_t hal_wireguard_config_init(hal_wireguard_config_t *config);
hal_status_t hal_wireguard_begin_config_ex(const hal_wireguard_config_t *config);
bool hal_wireguard_begin_config(const hal_wireguard_config_t *config);

bool hal_wireguard_parse_ipv4(const char *ip_text,
                              uint8_t out_ip[HAL_WIREGUARD_IPV4_OCTETS]);

bool hal_wireguard_begin(const uint8_t local_ip[HAL_WIREGUARD_IPV4_OCTETS],
                         const char *private_key,
                         const char *remote_peer_address,
                         const char *remote_peer_public_key,
                         uint16_t remote_peer_port);

bool hal_wireguard_begin_text(const char *local_ip_text,
                              const char *private_key,
                              const char *remote_peer_address,
                              const char *remote_peer_public_key,
                              uint16_t remote_peer_port);

bool hal_wireguard_begin_advanced(const uint8_t local_ip[HAL_WIREGUARD_IPV4_OCTETS],
                                  const char *private_key,
                                  const char *remote_peer_address,
                                  const char *remote_peer_public_key,
                                  uint16_t remote_peer_port,
                                  const uint8_t allowed_ip[HAL_WIREGUARD_IPV4_OCTETS],
                                  const uint8_t allowed_mask[HAL_WIREGUARD_IPV4_OCTETS]);

bool hal_wireguard_begin_advanced_text(const char *local_ip_text,
                                       const char *private_key,
                                       const char *remote_peer_address,
                                       const char *remote_peer_public_key,
                                       uint16_t remote_peer_port,
                                       const char *allowed_ip_text,
                                       const char *allowed_mask_text);

void hal_wireguard_end(void);
bool hal_wireguard_is_initialized(void);

bool hal_wireguard_peer_up(char *endpoint_ip_out,
                           size_t endpoint_ip_out_size,
                           uint16_t *endpoint_port_out);

bool hal_wireguard_peer_up_quick(void);

bool hal_wireguard_kick_handshake(const uint8_t probe_ip[HAL_WIREGUARD_IPV4_OCTETS],
                                  uint16_t probe_port,
                                  uint32_t min_interval_ms);

bool hal_wireguard_kick_handshake_text(const char *probe_ip_text,
                                       uint16_t probe_port,
                                       uint32_t min_interval_ms);
```

**Behavior notes:**
- Module is available only when `HAL_ENABLE_WIREGUARD` is defined.
- `hal_wireguard_parse_ipv4(...)` validates and parses dotted IPv4 text (`a.b.c.d`) into octets.
- `hal_wireguard_begin(...)` uses full-tunnel mode (`AllowedIPs = 0.0.0.0/0`).
- `hal_wireguard_begin_text(...)` parses dotted local IP text and delegates to `hal_wireguard_begin(...)`.
- `hal_wireguard_begin_advanced(...)` enables split-tunnel mode via explicit AllowedIPs.
- `hal_wireguard_begin_advanced_text(...)` parses local/allowed/mask dotted IPv4 text and delegates to `hal_wireguard_begin_advanced(...)`.
- `hal_wireguard_peer_up(...)` can optionally return current endpoint IP/port.
- `hal_wireguard_peer_up_quick(...)` is a no-argument convenience check equivalent to `hal_wireguard_peer_up(NULL, 0u, NULL)`.
- `hal_wireguard_kick_handshake(...)` triggers non-blocking handshake probe.
- `hal_wireguard_kick_handshake_text(...)` parses dotted probe IP text and delegates to `hal_wireguard_kick_handshake(...)`.
- `hal_wireguard_config_init(...)` resets a `hal_wireguard_config_t` to its
  defaults: full tunnel, no preshared key and a keepalive of 25 s.
- `hal_wireguard_begin_config_ex(...)` starts the tunnel from that
  configuration and is the only start that sets a preshared key or the
  keepalive interval. The `begin*` helpers above start without a preshared
  key and with the 25 s keepalive. A `NULL` configuration, an empty key or
  endpoint, port 0 or a keepalive above 180 s return `HAL_EINVAL` before the
  stack is touched.
- The preshared key is the base64 text of 32 bytes, as in a WireGuard
  configuration file. Text that does not decode to 32 bytes makes the start
  fail with `HAL_EIO` before the interface is added.
- Persistent keepalive: 0 disables it and the maximum is 180 s, because a
  session ends 180 s after its last traffic anyway. With a keepalive the
  tunnel stays up behind NAT and renews its keys on its own; without one the
  session ends after 180 s of silence and the next packet starts a new
  handshake. The rekey thresholds follow the protocol's Keepalive-Timeout
  constant, not the configured interval.
- Starting the tunnel needs a synchronized wall clock. The tunnel accepts a
  handshake initiation from the peer only when its timestamp is newer than
  every initiation accepted before from the same peer key, also before
  `hal_wireguard_end()`, and newer than the clock reading at
  `hal_wireguard_begin()` minus 120 s. That limit does not follow the clock
  later on, and a device reset clears the remembered initiations. The device
  starts its own handshakes, so the tunnel comes up even when the peer's clock
  lags behind.
- The peer endpoint follows the source address of two kinds of packets only:
  authenticated, non-replayed data packets and keep-alives, and the valid
  response to the device's own handshake initiation. A handshake initiation
  from the peer, also one accepted under the rules above, gets its response at
  its source address. It leaves the endpoint as it is and does not cancel a
  handshake the device has already started, so a replayed initiation can
  neither redirect the tunnel nor stall its handshake.
- After 540 s without a new session the tunnel wipes its keys and goes back to
  the configured endpoint.
- Only IPv4 travels through the tunnel. Inner IPv6 packets are dropped on every
  target, also on ESP32, whose lwIP is built with IPv6.

- **shared thematic implementation:** bundled protocol/crypto engine plus a private lwIP-extension
  port used by capability-advertised host-stack backends.
- **impl/rp2040:** HAL-owned lwIP extension; the engine's keys come from
  `jh_secure_random_bytes()`, the Pico SDK generator that on the RP2350 adds
  the hardware TRNG.
- **impl/stm32g474:** shared CYW43/lwIP underlay, hardware RNG entropy, and
  HAL-synchronized NTP time.
- **impl/esp32:** shared WireGuard engine over the native ESP-IDF lwIP underlay,
  with explicit stack locking/netif access, native resolver, secure ESP entropy,
  and synchronized libc time for TAI64N handshakes. The ESP-IDF build of `jh esp` enables
  `CONFIG_ESP_NETIF_BRIDGE_EN`, so `esp_netif` keeps its handle in netif client
  data and leaves `netif->state` to the tunnel interface, and raises lwIP's
  thread stack to 6 KiB for tunnel decryption and handshake responses.
- **impl/.mock:** deterministic stateful test double with captured configuration,
  peer endpoint injection and handshake-trigger observability.

**Thread safety:** a singleton `hal_mutex_t` serializes all public wrapper
calls; the selected backend serializes private lwIP stack access.

**Mock helpers:**
```c
void        hal_mock_wireguard_reset(void);
void        hal_mock_wireguard_set_begin_result(bool result);
void        hal_mock_wireguard_set_peer_up_result(bool result);
void        hal_mock_wireguard_set_kick_result(bool result);
void        hal_mock_wireguard_set_initialized(bool initialized);
void        hal_mock_wireguard_set_peer_endpoint(const uint8_t ip[HAL_WIREGUARD_IPV4_OCTETS], uint16_t port);
uint32_t    hal_mock_wireguard_get_peer_up_quick_call_count(void);
const uint8_t *hal_mock_wireguard_get_last_local_ip(void);
const uint8_t *hal_mock_wireguard_get_last_allowed_ip(void);
const uint8_t *hal_mock_wireguard_get_last_allowed_mask(void);
const char *hal_mock_wireguard_get_last_remote_peer_address(void);
uint16_t    hal_mock_wireguard_get_last_remote_peer_port(void);
const char *hal_mock_wireguard_get_last_preshared_key(void);
uint16_t    hal_mock_wireguard_get_last_keepalive_s(void);
bool        hal_mock_wireguard_was_begin_advanced(void);
const uint8_t *hal_mock_wireguard_get_last_probe_ip(void);
uint16_t    hal_mock_wireguard_get_last_probe_port(void);
uint32_t    hal_mock_wireguard_get_last_probe_min_interval_ms(void);
```

---

<a id="hal_mqtt---mqtt-client--opt-in---hal_enable_mqtt"></a>

## `hal_mqtt` - publishing and receiving MQTT messages  *(opt-in - `HAL_ENABLE_MQTT`)*

Publish MQTT messages and receive subscribed topics through a client based on the bundled PubSubClient library. The API synchronizes concurrent calls. Application callbacks run outside the internal mutex to avoid lock-order deadlocks in user handlers.

```c
#include <hal/network/mqtt/hal_mqtt.h>

typedef void (*hal_mqtt_message_callback_t)(const char *topic,
                                            const uint8_t *payload,
                                            uint16_t length,
                                            void *user);

hal_status_t hal_mqtt_set_server_ex(const char *host, uint16_t port);
hal_status_t hal_mqtt_connect_ex(const char *client_id);
#ifdef HAL_ENABLE_TLS
hal_status_t hal_mqtt_configure_tls_ex(
    const hal_tls_security_config_t *security);
hal_status_t hal_mqtt_disable_tls_ex(void);
#endif

bool hal_mqtt_set_server(const char *host, uint16_t port);
bool hal_mqtt_set_callback(hal_mqtt_message_callback_t callback, void *user);
bool hal_mqtt_set_keepalive(uint16_t keepalive_s);
bool hal_mqtt_set_socket_timeout(uint16_t timeout_s);
bool hal_mqtt_set_buffer_size(uint16_t size);
uint16_t hal_mqtt_get_buffer_size(void);

bool hal_mqtt_connect(const char *client_id);
bool hal_mqtt_connect_auth(const char *client_id, const char *user, const char *pass);
void hal_mqtt_disconnect(void);
bool hal_mqtt_connected(void);
int  hal_mqtt_state(void);

bool hal_mqtt_loop(void);
bool hal_mqtt_publish(const char *topic, const uint8_t *payload, uint16_t payload_len, bool retained);
bool hal_mqtt_publish_str(const char *topic, const char *payload, bool retained);
bool hal_mqtt_subscribe(const char *topic, uint8_t qos);
bool hal_mqtt_unsubscribe(const char *topic);
```

**Behavior notes:**
- Module is available only when `HAL_ENABLE_MQTT` is defined.
- The RP backend uses bundled `PubSubClient` through the HAL TCP client
  adapter.
- STM32G474 uses the same PubSubClient/HAL TCP adapter when its CYW43 gSPI
  backend is configured.
- ESP32-S3 uses the same PubSubClient adapter over its native HAL TCP sockets.
- With `HAL_ENABLE_TLS`, call `hal_mqtt_configure_tls_ex()` before connecting
  to enable MQTTS. The referenced trust anchors and callbacks follow the
  `hal_tls` lifetime rules. Reconfiguration closes the current transport.
  `hal_mqtt_disable_tls_ex()` also disconnects and returns future connections
  to plaintext MQTT.
- MQTTS creates a generation-checked TLS client in bounded-worker mode. The
  MQTT socket timeout supplies both TLS transport and operation deadlines;
  connect polls to completion, then read/write use the TLS client until
  disconnect.
- `hal_mqtt_loop()` must be polled regularly to drive keepalive and receive
  inbound publishes.
- Inbound messages are copied to an internal buffer and delivered from
  `hal_mqtt_loop()` after releasing the internal mutex.

- **impl/rp2040/stm32g474/esp32:** bundled `PubSubClient`
  (`frameworks/PubSubClient`) over `hal_tcp` or the BearSSL `hal_tls` client.
- **impl/.mock:** deterministic stateful test double with injectable connect result,
  loop result and inbound messages.

**Thread safety:** A singleton `hal_mutex_t` serializes all MQTT client calls.
Callbacks are delivered after the internal mutex is released.

**Mock helpers:**
```c
void        hal_mock_mqtt_reset(void);
void        hal_mock_mqtt_set_connect_result(bool result);
void        hal_mock_mqtt_set_loop_result(bool result);
void        hal_mock_mqtt_set_connected(bool connected);
void        hal_mock_mqtt_set_state(int state);
void        hal_mock_mqtt_inject_message(const char *topic, const uint8_t *payload, uint16_t length);
const char *hal_mock_mqtt_get_server_host(void);
uint16_t    hal_mock_mqtt_get_server_port(void);
const char *hal_mock_mqtt_get_last_publish_topic(void);
const uint8_t *hal_mock_mqtt_get_last_publish_payload(void);
uint16_t    hal_mock_mqtt_get_last_publish_len(void);
bool        hal_mock_mqtt_get_last_publish_retained(void);
const char *hal_mock_mqtt_get_last_subscribe_topic(void);
uint8_t     hal_mock_mqtt_get_last_subscribe_qos(void);
const char *hal_mock_mqtt_get_last_unsubscribe_topic(void);
uint16_t    hal_mock_mqtt_get_keepalive(void);
uint16_t    hal_mock_mqtt_get_socket_timeout(void);
```

---

<a id="hal_time---calendar-helpers-and-optional-system-timentp"></a>

## `hal_time` - calendar, system time, and NTP

Calendar calculations and an optional application wall clock, set manually, restored from an RTC, or synchronized through NTP. Device uptime and calendar time are distinct values; their ranges and synchronization rules are described below.

```c
#include <hal/time/hal_time.h>

// Always available; no network dependency.
unsigned long hal_get_seconds(void);
typedef struct {
  uint16_t year;
  uint8_t month;
  uint8_t day;
  uint8_t hour;
  uint8_t minute;
  uint8_t second;
  uint8_t weekday;
  uint16_t utc_offset_minutes;
} hal_time_local_datetime_t;

hal_status_t hal_time_utc_to_cet_cest_ex(
    uint64_t utc_epoch, hal_time_local_datetime_t *out_local);
uint32_t hal_time_from_components(int year, int month, int day,
                                  int hour, int minute, int second);
bool     hal_time_is_daylight_saving_time(int year, int month, int day);
void     hal_time_adjust_cet_cest(int *year, int *month, int *day,
                                  int *hour, int *minute);
bool     hal_time_is_in_range(long now, long start, long end);
void     hal_time_extract_minutes(long time_in_minutes,
                                  int *hours, int *minutes);

// Available with HAL_ENABLE_TIME.
typedef enum {
  HAL_TIME_SOURCE_UNSET = 0,
  HAL_TIME_SOURCE_MANUAL,
  HAL_TIME_SOURCE_RTC,
  HAL_TIME_SOURCE_NTP,
} hal_time_source_t;

typedef enum {
  HAL_TIME_NTP_IDLE = 0,
  HAL_TIME_NTP_IN_PROGRESS,
  HAL_TIME_NTP_SYNCHRONIZED,
  HAL_TIME_NTP_FAILED,
} hal_time_ntp_state_t;

hal_status_t hal_time_set_unix_ex(uint64_t unix_time, uint32_t micros,
                                  hal_time_source_t source);
hal_status_t hal_time_get_status_ex(hal_time_status_t *out_status);
bool     hal_time_set_timezone(const char *tz);     // POSIX TZ string
bool     hal_time_sync_ntp(const char *primary_server, const char *secondary_server);
hal_status_t hal_time_sync_ntp_ex(const char *primary_server,
                                  const char *secondary_server);
uint64_t hal_time_unix(void);                       // seconds since epoch (Y2038-safe)
bool     hal_time_is_synced(uint64_t min_unix);     // valid and time >= min_unix
bool     hal_time_get_local(struct tm *out_tm);
bool     hal_time_format_local(char *out, size_t out_size, const char *format);

// Additionally available with HAL_ENABLE_RTC.
hal_status_t hal_time_attach_rtc_ex(hal_rtc_t rtc, uint32_t policy_flags);
hal_status_t hal_time_detach_rtc_ex(void);
```

`hal_get_seconds()` returns monotonic uptime rounded with
`(hal_millis() + 500) / 1000`. The calendar helpers use the shared
proleptic-Gregorian core. Component
conversion accepts dates from the Unix epoch through the last second
representable by `uint32_t`; its return value is `0` for both an error and the
valid epoch start. The CET/CEST helper uses a date-only policy: daylight saving
starts on the last Sunday in March (inclusive) and ends
on the last Sunday in October (exclusive), with each transition taking effect
at 00:00 because no time-of-day argument is available. Invalid dates are
rejected, and adjustment normalizes day/month/year rollover.

For timestamp conversion, `hal_time_utc_to_cet_cest_ex()` returns local
`year`, `month`, `day`, `hour`, `minute`, `second`, `weekday` (Sunday = 0),
and `utc_offset_minutes` (60 for CET, 120 for CEST). Both transitions occur
at 01:00 UTC on the last Sundays of March and October, following
[Directive 2000/84/EC, Articles 2-3](https://eur-lex.europa.eu/eli/dir/2000/84/oj/eng).
The same rules apply throughout the supported years 1970-65535; historical
timezone changes and leap seconds are not represented.

The function needs neither `HAL_ENABLE_TIME` nor `HAL_ENABLE_RTC`, allocates
no memory, uses integer arithmetic, and does not modify `TZ` or any clock.
It returns `HAL_EINVAL` for a NULL output and `HAL_EOVERFLOW` when UTC or
the resulting local date exceeds year 65535. Errors leave the output
unchanged. Separate outputs allow concurrent calls. Use the returned offset
to distinguish the repeated October hour, and keep timestamps in UTC:

```c
hal_time_local_datetime_t local;
if (hal_time_utc_to_cet_cest_ex(utc_epoch, &local) == HAL_OK) {
  // Render local.hour/local.minute; retain utc_epoch for storage and transport.
}
```

The [serial GPS example](../../../examples/05_serial_gps/README.md) shows
this conversion without enabling the system time service.

`hal_time_is_in_range()` implements the half-open interval `[start, end)`.
`hal_time_extract_minutes()` uses C quotient/remainder semantics and accepts
either output pointer as optional.

**Shared implementation:** `hal/time/hal_time_ntp.cpp` is the single runtime
wall-clock owner. `hal_time_set_unix_ex()` is the common setter used by manual
callers, RTC restore, NTP, and target libc adapters. The clock advances from a
64-bit monotonic-microsecond base, so a wrap of the 32-bit millisecond counter
does not move wall time backwards. RP and STM32G474 `gettimeofday()` and
`settimeofday()` adapters read and update this same state rather than keeping a
second software epoch.

`hal_time_status_t` returns one coherent snapshot: validity, source, Unix
seconds and microseconds, NTP state, the last NTP result and synchronization
epoch, plus RTC attachment/result fields. `HAL_TIME_NTP_IN_PROGRESS` uses
`HAL_EAGAIN`; `HAL_TIME_NTP_FAILED` retains the concrete transport or timeout
error. `HAL_TIME_NTP_IDLE` has no history and reports `HAL_NONE`. This lets an
application distinguish a valid clock restored from RTC from completion of a
new NTP request.

With RTC enabled, attach a caller-owned RTC using
`HAL_TIME_RTC_RESTORE_IF_VALID`, `HAL_TIME_RTC_WRITE_AFTER_NTP`, or both. A
valid RTC seeds only an unset runtime clock. An invalid RTC stays attached and
is initialized by the next validated NTP result. A restore read error likewise
keeps the attachment and is exposed through `last_rtc_status`. The RTC handle
must outlive the attachment; `hal_time_detach_rtc_ex()` waits for any active NTP
persistence write before returning, after which the caller may deinitialize the
RTC.

**Thread safety:** The pure helpers are reentrant. Optional system/NTP APIs use
mutex-protected state snapshots and support concurrent tasks/cores; they must
not be called from an ISR. DNS, UDP, and RTC I/O run without the wall-clock
state mutex, so a network service callback may re-enter a time getter without
deadlocking. Calling any time getter or `hal_time_get_status_ex()` services a
pending request. The optional secondary takes over when the primary does not
answer within 5 seconds or cannot be asked at all, for example because its
name does not resolve.
One caller services the request at a time. A getter that finds the service
busy skips it and returns the last snapshot, while `hal_time_sync_ntp()` waits
for the busy caller to finish.

Treat `hal_time_set_timezone()` and the RTC attach/detach calls as setup. On
hardware targets the timezone change is not synchronized with
`hal_time_get_local()` and `hal_time_format_local()`; set it before other
tasks read local time. RTC attach, detach, and RTC deinit must not overlap.

**Mock helpers:**
```c
void        hal_mock_time_reset(void);
void        hal_mock_time_set_unix(uint64_t unix_time);
void        hal_mock_time_set_local(const struct tm *tm_local);
const char *hal_mock_time_get_timezone(void);
const char *hal_mock_time_get_ntp_primary(void);
const char *hal_mock_time_get_ntp_secondary(void);
```

---


---

*Next: [Utilities](16_utilities.md)*
