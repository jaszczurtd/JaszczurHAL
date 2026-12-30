#include "esp_idf_network.h"

#include <string.h>

const esp_event_base_t WIFI_EVENT = "WIFI_EVENT";
const esp_event_base_t IP_EVENT = "IP_EVENT";

std::atomic<unsigned> g_fake_core_waiters{0u};
std::atomic<unsigned> g_fake_event_waiters{0u};
void (*g_fake_wifi_stop_hook)(void) = nullptr;

namespace {

std::mutex s_core;
thread_local bool t_core_held = false;
esp_netif_t s_netif;
esp_event_handler_t s_wifi_handler = nullptr;
esp_event_handler_t s_ip_handler = nullptr;
esp_ping_callbacks_t s_ping_callbacks;

/* esp_netif works inside the lwIP context, like a user of the core lock. */
template <typename Function> esp_err_t in_core(Function function) {
  if (t_core_held) {
    return function();
  }
  fake_core_lock();
  const esp_err_t status = function();
  fake_core_unlock();
  return status;
}

} // namespace

TaskHandle_t xTaskGetCurrentTaskHandle(void) { return &t_core_held; }

EventGroupHandle_t xEventGroupCreateStatic(StaticEventGroup_t *storage) {
  storage->bits = 0u;
  return storage;
}

EventBits_t xEventGroupSetBits(EventGroupHandle_t group, EventBits_t bits) {
  const std::lock_guard<std::mutex> lock(group->mutex);
  group->bits |= bits;
  group->changed.notify_all();
  return group->bits;
}

EventBits_t xEventGroupClearBits(EventGroupHandle_t group, EventBits_t bits) {
  const std::lock_guard<std::mutex> lock(group->mutex);
  const EventBits_t before = group->bits;
  group->bits &= ~bits;
  return before;
}

EventBits_t xEventGroupWaitBits(EventGroupHandle_t group, EventBits_t bits,
                                BaseType_t clear_on_exit, BaseType_t,
                                TickType_t ticks) {
  std::unique_lock<std::mutex> lock(group->mutex);
  const auto set = [&] { return (group->bits & bits) != 0u; };
  ++g_fake_event_waiters;
  if (ticks == portMAX_DELAY) {
    group->changed.wait(lock, set);
  } else {
    (void)group->changed.wait_for(lock, std::chrono::milliseconds(ticks), set);
  }
  --g_fake_event_waiters;
  const EventBits_t result = group->bits;
  if (clear_on_exit != pdFALSE && set()) {
    group->bits &= ~bits;
  }
  return result;
}

SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t *storage) {
  return xEventGroupCreateStatic(storage);
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore) {
  (void)xEventGroupSetBits(semaphore, BIT0);
  return pdTRUE;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore, TickType_t ticks) {
  return (xEventGroupWaitBits(semaphore, BIT0, pdTRUE, pdTRUE, ticks) & BIT0) !=
                 0u
             ? pdTRUE
             : pdFALSE;
}

esp_err_t esp_event_loop_create_default(void) { return ESP_OK; }

esp_err_t
esp_event_handler_instance_register(esp_event_base_t base, int32_t,
                                    esp_event_handler_t handler, void *,
                                    esp_event_handler_instance_t *instance) {
  (base == WIFI_EVENT ? s_wifi_handler : s_ip_handler) = handler;
  *instance = &s_netif;
  return ESP_OK;
}

esp_err_t esp_event_handler_instance_unregister(esp_event_base_t base, int32_t,
                                                esp_event_handler_instance_t) {
  (base == WIFI_EVENT ? s_wifi_handler : s_ip_handler) = nullptr;
  return ESP_OK;
}

void fake_event(esp_event_base_t base, int32_t id, void *data) {
  const esp_event_handler_t handler =
      base == WIFI_EVENT ? s_wifi_handler : s_ip_handler;
  if (handler != nullptr) {
    handler(nullptr, base, id, data);
  }
}

esp_err_t esp_netif_init(void) { return ESP_OK; }
esp_netif_t *esp_netif_new(const esp_netif_config_t *) { return &s_netif; }
void esp_netif_destroy(esp_netif_t *) {
  (void)in_core([] { return ESP_OK; });
}
esp_err_t esp_netif_attach_wifi_station(esp_netif_t *) { return ESP_OK; }
esp_err_t esp_netif_get_ip_info(esp_netif_t *, esp_netif_ip_info_t *info) {
  info->ip.addr = 0x0100a8c0u;
  return ESP_OK;
}
esp_err_t esp_netif_get_dns_info(esp_netif_t *, int,
                                 esp_netif_dns_info_t *info) {
  return in_core([info] {
    info->ip.type = ESP_IPADDR_TYPE_V4;
    info->ip.u_addr.ip4.addr = 0x0100a8c0u;
    return ESP_OK;
  });
}
esp_err_t esp_netif_set_hostname(esp_netif_t *, const char *) { return ESP_OK; }
esp_err_t esp_netif_dhcpc_get_status(esp_netif_t *,
                                     esp_netif_dhcp_status_t *status) {
  *status = ESP_NETIF_DHCP_INIT;
  return ESP_OK;
}
void *esp_netif_get_netif_impl(esp_netif_t *netif) { return netif; }
esp_err_t esp_netif_tcpip_exec(esp_netif_callback_fn function, void *context) {
  return in_core([=] { return function(context); });
}

esp_err_t esp_wifi_init(const wifi_init_config_t *) { return ESP_OK; }
esp_err_t esp_wifi_deinit(void) { return ESP_OK; }
esp_err_t esp_wifi_start(void) { return ESP_OK; }
esp_err_t esp_wifi_stop(void) {
  if (g_fake_wifi_stop_hook != nullptr) {
    g_fake_wifi_stop_hook();
  }
  return ESP_OK;
}
esp_err_t esp_wifi_connect(void) { return ESP_OK; }
esp_err_t esp_wifi_disconnect(void) { return ESP_OK; }
esp_err_t esp_wifi_set_storage(int) { return ESP_OK; }
esp_err_t esp_wifi_set_mode(int) { return ESP_OK; }
esp_err_t esp_wifi_set_config(int, wifi_config_t *) { return ESP_OK; }
esp_err_t esp_wifi_get_mac(int, uint8_t *) { return ESP_OK; }
esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t *) { return ESP_OK; }
esp_err_t esp_wifi_scan_start(const wifi_scan_config_t *, bool) {
  return ESP_OK;
}
esp_err_t esp_wifi_scan_stop(void) { return ESP_OK; }
esp_err_t esp_wifi_clear_ap_list(void) { return ESP_OK; }
esp_err_t esp_wifi_scan_get_ap_num(uint16_t *count) {
  *count = 0u;
  return ESP_OK;
}
esp_err_t esp_wifi_scan_get_ap_records(uint16_t *, wifi_ap_record_t *) {
  return ESP_OK;
}
esp_err_t esp_wifi_set_default_wifi_sta_handlers(void) { return ESP_OK; }
esp_err_t esp_wifi_clear_default_wifi_driver_and_handlers(void *) {
  return ESP_OK;
}

err_t netifapi_dhcp_renew(struct netif *) { return ERR_OK; }

void fake_core_lock(void) {
  ++g_fake_core_waiters;
  s_core.lock();
  --g_fake_core_waiters;
  t_core_held = true;
}

void fake_core_unlock(void) {
  t_core_held = false;
  s_core.unlock();
}

/* The session needs the lwIP context for its socket, like the ping task. */
esp_err_t esp_ping_new_session(const esp_ping_config_t *,
                               const esp_ping_callbacks_t *callbacks,
                               esp_ping_handle_t *ping) {
  s_ping_callbacks = *callbacks;
  *ping = nullptr;
  return ESP_OK;
}
esp_err_t esp_ping_start(esp_ping_handle_t ping) {
  return in_core([ping] {
    s_ping_callbacks.on_ping_success(ping, s_ping_callbacks.cb_args);
    s_ping_callbacks.on_ping_end(ping, s_ping_callbacks.cb_args);
    return ESP_OK;
  });
}
esp_err_t esp_ping_stop(esp_ping_handle_t) { return ESP_OK; }
esp_err_t esp_ping_delete_session(esp_ping_handle_t) { return ESP_OK; }
esp_err_t esp_ping_get_profile(esp_ping_handle_t, int, void *data,
                               uint32_t size) {
  memset(data, 0, size);
  return ESP_OK;
}
