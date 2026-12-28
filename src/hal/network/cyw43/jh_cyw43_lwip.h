#pragma once

#include "hal/core/hal_layout_check.h"

#include "hal/core/hal_status.h"
#include "hal/network/hal_net.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  bool initialized;
  bool netif_present;
  bool link_up;
  bool dhcp_bound;
  int32_t wifi_link_status;
  int32_t tcpip_link_status;
  int32_t last_cyw43_error;
  uint32_t ipv4;
  uint32_t netmask;
  uint32_t gateway;
  uint32_t dns;
  uint32_t generation;
  uint32_t service_calls;
  uint32_t host_wake_services;
  uint32_t lwip_heap_used;
  uint32_t lwip_heap_peak;
  uint32_t lwip_pool_used;
  uint32_t lwip_pool_peak;
  uint32_t lwip_allocation_errors;
} jh_cyw43_lwip_snapshot_t;

/** Run the single NO_SYS lwIP/CYW43 execution context once. */
hal_status_t jh_cyw43_lwip_service(void);

/** Start a station join and return after CYW43 accepts the request. */
hal_status_t jh_cyw43_lwip_join_start(const char *ssid, const char *password,
                                      uint32_t auth_type);

/** Join a station and wait for a DHCP lease while servicing CYW43/lwIP. */
hal_status_t jh_cyw43_lwip_join(const char *ssid, const char *password,
                                uint32_t auth_type, uint32_t timeout_ms);

/**
 * Resolver operations of the CYW43 network backends for lookups that do not
 * wait: they enter the stack through the selected backend and the poll runs
 * the stack once. Arguments and statuses follow jh_network_resolver_ops_t.
 */
hal_status_t jh_cyw43_lwip_resolver_start(const char *hostname,
                                          hal_net_family_t family_hint,
                                          hal_net_endpoint_t *results,
                                          size_t capacity, size_t *out_count,
                                          void **out_request);
hal_status_t jh_cyw43_lwip_resolver_poll(void *request,
                                         hal_net_endpoint_t *results,
                                         size_t capacity, size_t *out_count);
void jh_cyw43_lwip_resolver_cancel(void *request);

/** Resolve one IPv4 address with a bounded asynchronous DNS request. */
hal_status_t jh_cyw43_lwip_resolve_ipv4(const char *hostname,
                                        uint32_t *out_address,
                                        uint32_t timeout_ms);

/** Send one ICMP echo to an IPv4 address in lwIP network byte order. */
hal_status_t jh_cyw43_lwip_ping_ipv4(uint32_t address, uint32_t timeout_ms,
                                     int *out_ttl, uint32_t *out_rtt_ms);

/** Leave the station without destroying the owned netif. */
hal_status_t jh_cyw43_lwip_leave(void);

hal_status_t jh_cyw43_lwip_get_snapshot(jh_cyw43_lwip_snapshot_t *out_snapshot);

#ifdef __cplusplus
}
#endif
