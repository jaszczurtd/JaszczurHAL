#pragma once

/* The parts of ESP-IDF, FreeRTOS and lwIP that esp32_network_backend.cpp needs,
 * on threads of the host. Drivers do nothing and succeed. The core lock of lwIP
 * and the waits are real, so a deadlock of the backend is one here too. CMake
 * writes the headers the backend includes; each of them includes this one. */

#include <esp_err.h>
#include <lwip/err.h>
#include <lwip/ip_addr.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stdint.h>

/* FreeRTOS */

typedef int BaseType_t;
typedef uint32_t TickType_t;
typedef uint32_t EventBits_t;

#define pdFALSE 0
#define pdTRUE 1
#define portMAX_DELAY UINT32_MAX
#define configTICK_RATE_HZ 1000
#define BIT0 1u
#define BIT1 2u
#define BIT2 4u

typedef std::mutex portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED                                           \
  {}
#define portENTER_CRITICAL(mux) (mux)->lock()
#define portEXIT_CRITICAL(mux) (mux)->unlock()

typedef const void *TaskHandle_t;
TaskHandle_t xTaskGetCurrentTaskHandle(void);

struct FakeEventGroup {
  std::mutex mutex;
  std::condition_variable changed;
  EventBits_t bits;
};
typedef FakeEventGroup StaticEventGroup_t;
typedef FakeEventGroup *EventGroupHandle_t;
EventGroupHandle_t xEventGroupCreateStatic(StaticEventGroup_t *storage);
EventBits_t xEventGroupSetBits(EventGroupHandle_t group, EventBits_t bits);
EventBits_t xEventGroupClearBits(EventGroupHandle_t group, EventBits_t bits);
EventBits_t xEventGroupWaitBits(EventGroupHandle_t group, EventBits_t bits,
                                BaseType_t clear_on_exit,
                                BaseType_t wait_for_all, TickType_t ticks);

typedef FakeEventGroup StaticSemaphore_t;
typedef FakeEventGroup *SemaphoreHandle_t;
SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t *storage);
BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore);
BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore, TickType_t ticks);

/* Events */

typedef const char *esp_event_base_t;
typedef void *esp_event_handler_instance_t;
typedef void (*esp_event_handler_t)(void *context, esp_event_base_t base,
                                    int32_t id, void *data);
extern const esp_event_base_t WIFI_EVENT;
extern const esp_event_base_t IP_EVENT;
#define ESP_EVENT_ANY_ID (-1)

enum {
  WIFI_EVENT_SCAN_DONE,
  WIFI_EVENT_STA_START,
  WIFI_EVENT_STA_STOP,
  WIFI_EVENT_STA_CONNECTED,
  WIFI_EVENT_STA_DISCONNECTED
};
enum { IP_EVENT_STA_GOT_IP, IP_EVENT_STA_LOST_IP };
enum {
  WIFI_REASON_MIC_FAILURE,
  WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT,
  WIFI_REASON_GROUP_KEY_UPDATE_TIMEOUT,
  WIFI_REASON_IE_IN_4WAY_DIFFERS,
  WIFI_REASON_802_1X_AUTH_FAILED,
  WIFI_REASON_AUTH_FAIL,
  WIFI_REASON_HANDSHAKE_TIMEOUT,
  WIFI_REASON_NO_AP_FOUND,
  WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY,
  WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD,
  WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD
};
typedef struct {
  uint8_t reason;
} wifi_event_sta_disconnected_t;
typedef struct {
  uint32_t status;
} wifi_event_sta_scan_done_t;

esp_err_t esp_event_loop_create_default(void);
esp_err_t
esp_event_handler_instance_register(esp_event_base_t base, int32_t id,
                                    esp_event_handler_t handler, void *context,
                                    esp_event_handler_instance_t *instance);
esp_err_t
esp_event_handler_instance_unregister(esp_event_base_t base, int32_t id,
                                      esp_event_handler_instance_t instance);

/* esp_netif */

typedef struct {
  int unused;
} esp_netif_t;
typedef esp_netif_t esp_netif_config_t;
typedef struct {
  uint32_t addr;
} esp_ip4_addr_t;
typedef struct {
  esp_ip4_addr_t ip;
} esp_netif_ip_info_t;
typedef struct {
  struct {
    union {
      esp_ip4_addr_t ip4;
    } u_addr;
    uint8_t type;
  } ip;
} esp_netif_dns_info_t;
typedef enum {
  ESP_NETIF_DHCP_INIT,
  ESP_NETIF_DHCP_STARTED
} esp_netif_dhcp_status_t;
typedef esp_err_t (*esp_netif_callback_fn)(void *context);

#define ESP_NETIF_DEFAULT_WIFI_STA()                                           \
  {}
#define ESP_NETIF_DNS_MAIN 0
#define ESP_IPADDR_TYPE_V4 0u
#define esp_ip4_addr1(ip) (static_cast<uint8_t>((ip)->addr))
#define esp_ip4_addr2(ip) (static_cast<uint8_t>((ip)->addr >> 8u))
#define esp_ip4_addr3(ip) (static_cast<uint8_t>((ip)->addr >> 16u))
#define esp_ip4_addr4(ip) (static_cast<uint8_t>((ip)->addr >> 24u))

esp_err_t esp_netif_init(void);
esp_netif_t *esp_netif_new(const esp_netif_config_t *config);
void esp_netif_destroy(esp_netif_t *netif);
esp_err_t esp_netif_attach_wifi_station(esp_netif_t *netif);
esp_err_t esp_netif_get_ip_info(esp_netif_t *netif, esp_netif_ip_info_t *info);
esp_err_t esp_netif_get_dns_info(esp_netif_t *netif, int type,
                                 esp_netif_dns_info_t *info);
esp_err_t esp_netif_set_hostname(esp_netif_t *netif, const char *hostname);
esp_err_t esp_netif_dhcpc_get_status(esp_netif_t *netif,
                                     esp_netif_dhcp_status_t *status);
void *esp_netif_get_netif_impl(esp_netif_t *netif);
esp_err_t esp_netif_tcpip_exec(esp_netif_callback_fn function, void *context);

/* WiFi driver */

#define ESP_ERR_WIFI_NOT_INIT 0x3001
#define ESP_ERR_WIFI_NOT_STARTED 0x3002
#define ESP_ERR_WIFI_STATE 0x3006
#define ESP_ERR_WIFI_NOT_CONNECT 0x300f

typedef struct {
  int unused;
} wifi_init_config_t;
typedef wifi_init_config_t wifi_scan_config_t;
#define WIFI_INIT_CONFIG_DEFAULT()                                             \
  {}
typedef enum {
  WIFI_AUTH_OPEN,
  WIFI_AUTH_WPA_PSK,
  WIFI_AUTH_WPA2_PSK,
  WIFI_AUTH_WPA_WPA2_PSK,
  WIFI_AUTH_WPA2_WPA3_PSK,
  WIFI_AUTH_WPA3_PSK
} wifi_auth_mode_t;
typedef struct {
  struct {
    uint8_t ssid[32];
    uint8_t password[64];
    struct {
      wifi_auth_mode_t authmode;
    } threshold;
  } sta;
} wifi_config_t;
typedef struct {
  uint8_t bssid[6];
  uint8_t ssid[33];
  uint8_t primary;
  int8_t rssi;
  wifi_auth_mode_t authmode;
} wifi_ap_record_t;
enum { WIFI_STORAGE_FLASH, WIFI_MODE_STA, WIFI_IF_STA };

esp_err_t esp_wifi_init(const wifi_init_config_t *config);
esp_err_t esp_wifi_deinit(void);
esp_err_t esp_wifi_start(void);
esp_err_t esp_wifi_stop(void);
esp_err_t esp_wifi_connect(void);
esp_err_t esp_wifi_disconnect(void);
esp_err_t esp_wifi_set_storage(int storage);
esp_err_t esp_wifi_set_mode(int mode);
esp_err_t esp_wifi_set_config(int interface, wifi_config_t *config);
esp_err_t esp_wifi_get_mac(int interface, uint8_t *mac);
esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t *info);
esp_err_t esp_wifi_scan_start(const wifi_scan_config_t *config, bool block);
esp_err_t esp_wifi_scan_stop(void);
esp_err_t esp_wifi_clear_ap_list(void);
esp_err_t esp_wifi_scan_get_ap_num(uint16_t *count);
esp_err_t esp_wifi_scan_get_ap_records(uint16_t *count,
                                       wifi_ap_record_t *records);
esp_err_t esp_wifi_set_default_wifi_sta_handlers(void);
esp_err_t esp_wifi_clear_default_wifi_driver_and_handlers(void *netif);

/* lwIP */

struct netif;
err_t netifapi_dhcp_renew(struct netif *netif);
void fake_core_lock(void);
void fake_core_unlock(void);
#define LOCK_TCPIP_CORE() fake_core_lock()
#define UNLOCK_TCPIP_CORE() fake_core_unlock()

/* Ping */

typedef struct FakePing *esp_ping_handle_t;
typedef struct {
  uint32_t count;
  uint32_t interval_ms;
  uint32_t timeout_ms;
  ip_addr_t target_addr;
} esp_ping_config_t;
typedef struct {
  void *cb_args;
  void (*on_ping_success)(esp_ping_handle_t ping, void *context);
  void (*on_ping_timeout)(esp_ping_handle_t ping, void *context);
  void (*on_ping_end)(esp_ping_handle_t ping, void *context);
} esp_ping_callbacks_t;
#define ESP_PING_DEFAULT_CONFIG()                                              \
  {}
#define ESP_PING_PROF_TTL 0
esp_err_t esp_ping_new_session(const esp_ping_config_t *config,
                               const esp_ping_callbacks_t *callbacks,
                               esp_ping_handle_t *ping);
esp_err_t esp_ping_start(esp_ping_handle_t ping);
esp_err_t esp_ping_stop(esp_ping_handle_t ping);
esp_err_t esp_ping_delete_session(esp_ping_handle_t ping);
esp_err_t esp_ping_get_profile(esp_ping_handle_t ping, int profile, void *data,
                               uint32_t size);

/* Control of the fake */

/* Threads that wait for the core lock, and for bits of an event group. */
extern std::atomic<unsigned> g_fake_core_waiters;
extern std::atomic<unsigned> g_fake_event_waiters;
/* Runs inside esp_wifi_stop(), in the middle of a deinitialization. */
extern void (*g_fake_wifi_stop_hook)(void);
/* Deliver an event to the handlers of the backend. */
void fake_event(esp_event_base_t base, int32_t id, void *data);
