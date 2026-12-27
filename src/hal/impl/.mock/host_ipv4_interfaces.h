#ifndef JH_HOST_IPV4_INTERFACES_H
#define JH_HOST_IPV4_INTERFACES_H

#include "hal/core/hal_layout_check.h"

#include "hal/network/hal_net.h"

#if defined(HAL_NETWORK_BACKEND_HOST)
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief One IPv4 address of a host interface, without platform flag values.
 *
 * The host enumeration of POSIX (`getifaddrs()`) and Winsock
 * (`SIO_GET_INTERFACE_LIST`) translates each entry into this form.
 */
typedef struct {
  uint32_t address; /**< Assigned address in host byte order. */
  uint32_t netmask; /**< Subnet mask in host byte order. */
  uint32_t index;   /**< Interface number of the system, or 0. */
  /** Broadcast address the system reports in host byte order, or 0 when it
   * reports none. */
  uint32_t reported_broadcast;
  bool up;             /**< The interface is up. */
  bool broadcast;      /**< The interface supports broadcast. */
  bool loopback;       /**< The interface is a loopback interface. */
  bool point_to_point; /**< The interface is a point-to-point link. */
} jh_host_ipv4_entry_t;

/**
 * @brief Report one interface address to the visitor of the host enumeration.
 *
 * Exactly one of @p interfaces and @p broadcasts is used: the address and
 * mask go to @p interfaces when it is not NULL, otherwise the broadcast
 * address goes to @p broadcasts. That is the address the system reports, or
 * the directed broadcast `address | ~netmask` when the system reports none or
 * the interface's own address, as Linux does for an address added without a
 * broadcast attribute. A down interface or the address 0.0.0.0 is skipped. A
 * loopback or point-to-point interface, an interface without broadcast
 * support and a /31 or /32 prefix have no broadcast address.
 *
 * @param entry Interface address to report.
 * @param interfaces Visitor of hal_net_host_visit_ipv4_interfaces(), or NULL.
 * @param broadcasts Visitor of hal_net_host_visit_ipv4_broadcasts(), used
 *        when @p interfaces is NULL.
 * @param context Visitor context.
 * @return HAL_OK for a skipped entry, otherwise the visitor's status.
 */
hal_status_t
jh_host_ipv4_visit_entry(const jh_host_ipv4_entry_t *entry,
                         hal_net_ipv4_interface_visitor_t interfaces,
                         hal_net_ipv4_broadcast_visitor_t broadcasts,
                         void *context);

#ifdef __cplusplus
}
#endif

#endif /* HAL_NETWORK_BACKEND_HOST */
#endif /* JH_HOST_IPV4_INTERFACES_H */
