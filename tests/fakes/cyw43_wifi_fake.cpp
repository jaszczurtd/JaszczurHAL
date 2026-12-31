/* The WiFi half of the CYW43 driver for tests of the sockets above it: the
 * calls link and do nothing. A test provides the entry to the stack itself. */
#include "hal/network/cyw43/jh_cyw43_driver.h"
#include "hal/network/cyw43/jh_cyw43_hostname.h"
#include "hal/network/cyw43/jh_cyw43_lwip.h"
#include "hal/network/cyw43/jh_cyw43_radio.h"
#if HAL_TARGET_IS_RP
#include "hal/impl/rp2040/drivers/rp2040/rp2040_cyw43_platform.h"
#endif

extern "C" {

cyw43_t cyw43_state;

int cyw43_wifi_link_status(cyw43_t *, int) { return CYW43_LINK_DOWN; }
int cyw43_tcpip_link_status(cyw43_t *, int) { return CYW43_LINK_DOWN; }
int cyw43_wifi_get_mac(cyw43_t *, int, uint8_t[6]) { return -CYW43_EIO; }
int cyw43_wifi_get_rssi(cyw43_t *, int32_t *) { return -CYW43_EIO; }
int cyw43_wifi_scan(cyw43_t *, cyw43_wifi_scan_options_t *, void *,
                    int (*)(void *, const cyw43_ev_scan_result_t *)) {
  return -CYW43_EIO;
}

#if HAL_TARGET_IS_RP
hal_status_t jh_rp2040_cyw43_platform_status(int) { return HAL_EIO; }
#endif

hal_status_t jh_cyw43_hostname_apply(struct netif *, const char *) {
  return HAL_EUNSUPPORTED;
}

hal_status_t jh_cyw43_radio_acquire(jh_cyw43_radio_client_t) { return HAL_OK; }
hal_status_t jh_cyw43_radio_release(jh_cyw43_radio_client_t) { return HAL_OK; }
hal_status_t jh_cyw43_radio_service(jh_cyw43_radio_client_t) { return HAL_OK; }

hal_status_t jh_cyw43_lwip_service(void) { return HAL_OK; }
hal_status_t jh_cyw43_lwip_join_start(const char *, const char *, uint32_t) {
  return HAL_EUNSUPPORTED;
}
hal_status_t jh_cyw43_lwip_join(const char *, const char *, uint32_t,
                                uint32_t) {
  return HAL_EUNSUPPORTED;
}
hal_status_t jh_cyw43_lwip_leave(void) { return HAL_OK; }
hal_status_t jh_cyw43_lwip_get_snapshot(jh_cyw43_lwip_snapshot_t *) {
  return HAL_EUNSUPPORTED;
}
hal_status_t jh_cyw43_lwip_resolve_ipv4(const char *, uint32_t *, uint32_t) {
  return HAL_EUNSUPPORTED;
}
hal_status_t jh_cyw43_lwip_resolver_start(const char *, hal_net_family_t,
                                          hal_net_endpoint_t *, size_t,
                                          size_t *, void **) {
  return HAL_EUNSUPPORTED;
}
hal_status_t jh_cyw43_lwip_resolver_poll(void *, hal_net_endpoint_t *, size_t,
                                         size_t *) {
  return HAL_EUNSUPPORTED;
}
void jh_cyw43_lwip_resolver_cancel(void *) {}
hal_status_t jh_cyw43_lwip_ping_ipv4(uint32_t, uint32_t, int *, uint32_t *) {
  return HAL_EUNSUPPORTED;
}

void jh_network_facade_tcp_reset_all(void) {}
void jh_network_facade_udp_reset_all(void) {}
}
