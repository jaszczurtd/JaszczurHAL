#if defined(__linux__) && !defined(_DEFAULT_SOURCE)
#define _DEFAULT_SOURCE
#endif

#include "hal/impl/.mock/host_ipv4_interfaces.h"

#include "hal/core/jh_endian.h"
#include "hal/network/hal_net.h"

#if defined(HAL_NETWORK_BACKEND_HOST)
#ifdef _WIN32
#include "hal/network/native_sockets/jh_native_sockets.h"
#include <stdlib.h>
#include <winsock2.h>
#include <ws2tcpip.h>
/* After winsock2.h, which it builds on. */
#include <iphlpapi.h>
#define JH_IFF_POINT_TO_POINT IFF_POINTTOPOINT
#else
#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#define JH_IFF_POINT_TO_POINT IFF_POINTOPOINT
#endif

static uint32_t ipv4_host_order(const struct in_addr *address) {
  return jh_load_be32((const uint8_t *)&address->s_addr);
}

typedef struct {
  hal_net_ipv4_interface_visitor_t address_and_mask;
  hal_net_ipv4_broadcast_visitor_t broadcast;
  void *context;
} ipv4_visitor_t;

hal_status_t
jh_host_ipv4_visit_entry(const jh_host_ipv4_entry_t *entry,
                         hal_net_ipv4_interface_visitor_t interfaces,
                         hal_net_ipv4_broadcast_visitor_t broadcasts,
                         void *context) {
  if (!entry->up || entry->address == 0u) {
    return HAL_OK;
  }
  if (interfaces != NULL) {
    const hal_net_ipv4_interface_t item = {entry->address, entry->netmask,
                                           entry->index};
    return interfaces(&item, context);
  }
  if (!entry->broadcast || entry->loopback || entry->point_to_point ||
      ~entry->netmask <= 1u) {
    return HAL_OK;
  }
  const uint32_t reported = entry->reported_broadcast;
  hal_net_endpoint_t endpoint = {0};
  endpoint.family = HAL_NET_AF_INET;
  endpoint.addr_len = HAL_NET_IPV4_ADDR_LEN;
  jh_store_be32(endpoint.addr, reported != 0u && reported != entry->address
                                   ? reported
                                   : entry->address | ~entry->netmask);
  return broadcasts(&endpoint, context);
}

static hal_status_t visit_address(const ipv4_visitor_t *visitor,
                                  unsigned long flags, uint32_t index,
                                  uint32_t address, uint32_t netmask,
                                  uint32_t broadcast) {
  const jh_host_ipv4_entry_t entry = {
      .address = address,
      .netmask = netmask,
      .index = index,
      .reported_broadcast = broadcast,
      .up = (flags & IFF_UP) != 0u,
      .broadcast = (flags & IFF_BROADCAST) != 0u,
      .loopback = (flags & IFF_LOOPBACK) != 0u,
      .point_to_point = (flags & JH_IFF_POINT_TO_POINT) != 0u};
  return jh_host_ipv4_visit_entry(&entry, visitor->address_and_mask,
                                  visitor->broadcast, visitor->context);
}

#ifdef _WIN32
/* The number of the interface with address, in network order, or 0. */
static uint32_t interface_index(DWORD address) {
  MIB_IPADDRTABLE *table = NULL;
  ULONG size = 0;
  uint32_t index = 0;
  if (GetIpAddrTable(NULL, &size, FALSE) == ERROR_INSUFFICIENT_BUFFER) {
    table = malloc(size);
  }
  if (table != NULL && GetIpAddrTable(table, &size, FALSE) == NO_ERROR) {
    for (DWORD i = 0; i < table->dwNumEntries; ++i) {
      if (table->table[i].dwAddr == address) {
        index = table->table[i].dwIndex;
      }
    }
  }
  free(table);
  return index;
}

static hal_status_t visit_interfaces(SOCKET socket,
                                     const ipv4_visitor_t *visitor) {
  INTERFACE_INFO *list = NULL;
  DWORD capacity = (DWORD)(16u * sizeof(*list));
  DWORD bytes = 0;
  hal_status_t status = HAL_OK;
  for (;;) {
    INTERFACE_INFO *grown = realloc(list, capacity);
    if (grown == NULL) {
      status = HAL_ENOMEM;
      break;
    }
    list = grown;
    if (WSAIoctl(socket, SIO_GET_INTERFACE_LIST, NULL, 0, list, capacity,
                 &bytes, NULL, NULL) == 0) {
      break;
    }
    const int error = WSAGetLastError();
    if (error != WSAEFAULT || capacity > UINT32_MAX / 2u) {
      status = error == WSAENOBUFS ? HAL_ENOMEM : HAL_EIO;
      break;
    }
    capacity *= 2u;
  }
  for (size_t i = 0; status == HAL_OK && i < bytes / sizeof(*list); ++i) {
    const INTERFACE_INFO *item = &list[i];
    if (item->iiAddress.AddressIn.sin_family != AF_INET ||
        item->iiNetmask.AddressIn.sin_family != AF_INET) {
      continue;
    }
    const uint32_t address =
        ipv4_host_order(&item->iiAddress.AddressIn.sin_addr);
    const uint32_t netmask =
        ipv4_host_order(&item->iiNetmask.AddressIn.sin_addr);
    /* iiBroadcastAddress usually holds 255.255.255.255, so the mask gives
     * the directed broadcast. */
    status = visit_address(
        visitor, item->iiFlags,
        interface_index(item->iiAddress.AddressIn.sin_addr.s_addr), address,
        netmask, 0u);
  }
  free(list);
  return status;
}
#endif

static hal_status_t visit_ipv4(const ipv4_visitor_t *visitor) {
#ifdef _WIN32
  const hal_status_t ready = jh_native_sockets_require_ready();
  if (ready != HAL_OK) {
    return ready;
  }
  const SOCKET socket = WSASocketW(AF_INET, SOCK_DGRAM, IPPROTO_UDP, NULL, 0,
                                   WSA_FLAG_NO_HANDLE_INHERIT);
  if (socket == INVALID_SOCKET) {
    return WSAGetLastError() == WSAENOBUFS ? HAL_ENOMEM : HAL_EIO;
  }
  const hal_status_t status = visit_interfaces(socket, visitor);
  (void)closesocket(socket);
  return status;
#else
  struct ifaddrs *list = NULL;
  if (getifaddrs(&list) != 0) {
    return errno == ENOMEM ? HAL_ENOMEM : HAL_EIO;
  }
  hal_status_t status = HAL_OK;
  for (const struct ifaddrs *item = list; item != NULL && status == HAL_OK;
       item = item->ifa_next) {
    if (item->ifa_addr == NULL || item->ifa_addr->sa_family != AF_INET ||
        item->ifa_netmask == NULL || item->ifa_netmask->sa_family != AF_INET) {
      continue;
    }
    const struct sockaddr_in *address =
        (const struct sockaddr_in *)item->ifa_addr;
    const struct sockaddr_in *netmask =
        (const struct sockaddr_in *)item->ifa_netmask;
    uint32_t broadcast = 0u;
    if ((item->ifa_flags & IFF_BROADCAST) != 0u &&
        item->ifa_broadaddr != NULL &&
        item->ifa_broadaddr->sa_family == AF_INET) {
      broadcast = ipv4_host_order(
          &((const struct sockaddr_in *)item->ifa_broadaddr)->sin_addr);
    }
    status =
        visit_address(visitor, item->ifa_flags, if_nametoindex(item->ifa_name),
                      ipv4_host_order(&address->sin_addr),
                      ipv4_host_order(&netmask->sin_addr), broadcast);
  }
  freeifaddrs(list);
  return status;
#endif
}

hal_status_t
hal_net_host_visit_ipv4_interfaces(hal_net_ipv4_interface_visitor_t visitor,
                                   void *context) {
  if (visitor == NULL) {
    return HAL_EINVAL;
  }
  const ipv4_visitor_t callbacks = {visitor, NULL, context};
  return visit_ipv4(&callbacks);
}

hal_status_t
hal_net_host_visit_ipv4_broadcasts(hal_net_ipv4_broadcast_visitor_t visitor,
                                   void *context) {
  if (visitor == NULL) {
    return HAL_EINVAL;
  }
  const ipv4_visitor_t callbacks = {NULL, visitor, context};
  return visit_ipv4(&callbacks);
}
#endif
