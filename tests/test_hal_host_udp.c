#include "hal/core/jh_endian.h"
#include "hal/impl/.mock/host_ipv4_interfaces.h"
#include "hal/network/hal_udp.h"
#include "utils/unity.h"

static hal_status_t check_interface(const hal_net_ipv4_interface_t *entry,
                                    void *context) {
  bool *found_loopback = context;
  TEST_ASSERT_NOT_EQUAL_UINT32(0u, entry->address);
  const uint32_t host_bits = ~entry->netmask;
  TEST_ASSERT_EQUAL_UINT32(0u, host_bits & (host_bits + 1u));
  if (entry->address == UINT32_C(0x7f000001)) {
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, entry->netmask);
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, entry->index);
    *found_loopback = true;
  }
  return HAL_OK;
}

static hal_status_t
stop_at_first_interface(const hal_net_ipv4_interface_t *entry, void *context) {
  (void)entry;
  size_t *count = context;
  ++*count;
  return HAL_ECANCELED;
}

void test_host_ipv4_interfaces(void) {
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL,
                        hal_net_host_visit_ipv4_interfaces(NULL, NULL));
  bool found_loopback = false;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_net_host_visit_ipv4_interfaces(
                                    check_interface, &found_loopback));
  TEST_ASSERT_TRUE(found_loopback);
  size_t count = 0u;
  TEST_ASSERT_EQUAL_INT(HAL_ECANCELED, hal_net_host_visit_ipv4_interfaces(
                                           stop_at_first_interface, &count));
  TEST_ASSERT_EQUAL_UINT(1u, count);
}

typedef struct {
  uint32_t broadcast;
  size_t broadcasts;
  size_t interfaces;
} entry_visits_t;

static hal_status_t record_entry_broadcast(const hal_net_endpoint_t *address,
                                           void *context) {
  entry_visits_t *visits = context;
  TEST_ASSERT_EQUAL_INT(HAL_NET_AF_INET, address->family);
  TEST_ASSERT_EQUAL_UINT(HAL_NET_IPV4_ADDR_LEN, address->addr_len);
  TEST_ASSERT_EQUAL_UINT16(0u, address->port);
  visits->broadcast = jh_load_be32(address->addr);
  ++visits->broadcasts;
  return HAL_OK;
}

static hal_status_t record_entry_interface(const hal_net_ipv4_interface_t *item,
                                           void *context) {
  (void)item;
  entry_visits_t *visits = context;
  ++visits->interfaces;
  return HAL_OK;
}

/* Broadcast address of one entry, or 0 when the entry has none. */
static uint32_t entry_broadcast(jh_host_ipv4_entry_t entry) {
  entry_visits_t visits = {0};
  TEST_ASSERT_EQUAL_INT(
      HAL_OK,
      jh_host_ipv4_visit_entry(&entry, NULL, record_entry_broadcast, &visits));
  TEST_ASSERT_TRUE(visits.broadcasts <= 1u);
  return visits.broadcasts ? visits.broadcast : 0u;
}

static size_t entry_interfaces(jh_host_ipv4_entry_t entry) {
  entry_visits_t visits = {0};
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, jh_host_ipv4_visit_entry(&entry, record_entry_interface,
                                       record_entry_broadcast, &visits));
  TEST_ASSERT_EQUAL_UINT(0u, visits.broadcasts);
  return visits.interfaces;
}

void test_host_ipv4_entry_broadcast_address(void) {
  const jh_host_ipv4_entry_t lan = {.address = UINT32_C(0x0a090001),
                                    .netmask = UINT32_C(0xffffff00),
                                    .up = true,
                                    .broadcast = true};
  /* A broadcast address the system reports is used. */
  jh_host_ipv4_entry_t entry = lan;
  entry.reported_broadcast = UINT32_C(0x0a0900fe);
  TEST_ASSERT_EQUAL_HEX32(UINT32_C(0x0a0900fe), entry_broadcast(entry));
  /* The directed broadcast comes from the address and mask when the system
   * reports none or the interface's own address. */
  TEST_ASSERT_EQUAL_HEX32(UINT32_C(0x0a0900ff), entry_broadcast(lan));
  entry.reported_broadcast = lan.address;
  TEST_ASSERT_EQUAL_HEX32(UINT32_C(0x0a0900ff), entry_broadcast(entry));
  entry = lan;
  entry.address = UINT32_C(0xc0a8014d);
  entry.netmask = UINT32_C(0xffff0000);
  TEST_ASSERT_EQUAL_HEX32(UINT32_C(0xc0a8ffff), entry_broadcast(entry));
  entry = lan;
  entry.netmask = UINT32_C(0xfffffffc);
  TEST_ASSERT_EQUAL_HEX32(UINT32_C(0x0a090003), entry_broadcast(entry));

  /* Entries without a broadcast address, even with a reported one. */
  entry = lan;
  entry.reported_broadcast = UINT32_C(0x0a0900fe);
  entry.netmask = UINT32_C(0xfffffffe);
  TEST_ASSERT_EQUAL_HEX32(0u, entry_broadcast(entry));
  entry.netmask = UINT32_C(0xffffffff);
  TEST_ASSERT_EQUAL_HEX32(0u, entry_broadcast(entry));
  entry = lan;
  entry.reported_broadcast = UINT32_C(0x0a0900fe);
  entry.loopback = true;
  TEST_ASSERT_EQUAL_HEX32(0u, entry_broadcast(entry));
  entry = lan;
  entry.reported_broadcast = UINT32_C(0x0a0900fe);
  entry.point_to_point = true;
  TEST_ASSERT_EQUAL_HEX32(0u, entry_broadcast(entry));
  TEST_ASSERT_EQUAL_UINT(1u, entry_interfaces(entry));
  entry = lan;
  entry.reported_broadcast = UINT32_C(0x0a0900fe);
  entry.broadcast = false;
  TEST_ASSERT_EQUAL_HEX32(0u, entry_broadcast(entry));
  TEST_ASSERT_EQUAL_UINT(1u, entry_interfaces(entry));

  /* Down interfaces and unassigned addresses are not reported at all. */
  entry = lan;
  entry.up = false;
  TEST_ASSERT_EQUAL_HEX32(0u, entry_broadcast(entry));
  TEST_ASSERT_EQUAL_UINT(0u, entry_interfaces(entry));
  entry = lan;
  entry.address = 0u;
  TEST_ASSERT_EQUAL_HEX32(0u, entry_broadcast(entry));
  TEST_ASSERT_EQUAL_UINT(0u, entry_interfaces(entry));
}

static hal_status_t check_broadcast_address(const hal_net_endpoint_t *address,
                                            void *context) {
  size_t *count = context;
  TEST_ASSERT_EQUAL_INT(HAL_NET_AF_INET, address->family);
  TEST_ASSERT_EQUAL_UINT(HAL_NET_IPV4_ADDR_LEN, address->addr_len);
  TEST_ASSERT_EQUAL_UINT16(0u, address->port);
  TEST_ASSERT_NOT_EQUAL_UINT8(127u, address->addr[0]);
  ++*count;
  return HAL_ECANCELED;
}

void check_host_udp_broadcast(hal_udp_socket_t socket,
                              const hal_net_endpoint_t *destination) {
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_udp_socket_set_broadcast_ex(socket, true));
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_udp_socket_set_broadcast_ex(socket, false));
#if defined(__linux__)
  /* Linux routes this directed broadcast through loopback. */
  hal_net_endpoint_t broadcast = *destination;
  broadcast.addr[1] = broadcast.addr[2] = broadcast.addr[3] = 255u;
  size_t sent = 0u;
  TEST_ASSERT_EQUAL_INT(HAL_EIO, hal_udp_socket_sendto_ex(socket, "probe", 5u,
                                                          &broadcast, &sent));
  TEST_ASSERT_EQUAL_UINT(0u, sent);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_udp_socket_set_broadcast_ex(socket, true));
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_udp_socket_sendto_ex(socket, "probe", 5u, &broadcast, &sent));
  TEST_ASSERT_EQUAL_UINT(5u, sent);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_udp_socket_set_broadcast_ex(socket, false));
  TEST_ASSERT_EQUAL_INT(HAL_EIO, hal_udp_socket_sendto_ex(socket, "probe", 5u,
                                                          &broadcast, &sent));
  TEST_ASSERT_EQUAL_UINT(0u, sent);
#else
  (void)destination;
#endif

  TEST_ASSERT_EQUAL_INT(HAL_EINVAL,
                        hal_net_host_visit_ipv4_broadcasts(NULL, NULL));
  size_t count = 0u;
  const hal_status_t status =
      hal_net_host_visit_ipv4_broadcasts(check_broadcast_address, &count);
  TEST_ASSERT_EQUAL_INT(count == 0u ? HAL_OK : HAL_ECANCELED, status);
  TEST_ASSERT_TRUE(count <= 1u);
}

void check_host_udp_unreachable_peer(hal_udp_socket_t socket,
                                     const hal_net_endpoint_t *closed) {
  /* Winsock reports the ICMP port unreachable of an earlier datagram as
   * WSAECONNRESET on the next receive of an unconnected socket; for a UDP
   * receiver it is no error, so the wait ends by its timeout everywhere. */
  size_t sent = 0u;
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_udp_socket_sendto_ex(socket, "probe", 5u, closed, &sent));
  TEST_ASSERT_EQUAL_UINT(5u, sent);
  char buffer[8];
  hal_net_endpoint_t sender = {0};
  size_t received = 1u;
  TEST_ASSERT_EQUAL_INT(
      HAL_ETIMEOUT, hal_udp_socket_recvfrom_ex(socket, buffer, sizeof buffer,
                                               &sender, 200u, &received));
  TEST_ASSERT_EQUAL_UINT(0u, received);
  TEST_ASSERT_TRUE(hal_udp_socket_can_send(socket));
}

void check_host_udp_failed_bind(hal_udp_socket_t socket,
                                const hal_net_endpoint_t *destination) {
  TEST_ASSERT_EQUAL_INT(HAL_EBUSY, hal_udp_socket_bind_ex(socket, destination));
  size_t sent = 1u;
  TEST_ASSERT_EQUAL_INT(
      HAL_EINVAL,
      hal_udp_socket_sendto_ex(socket, "probe", 5u, destination, &sent));
  TEST_ASSERT_EQUAL_UINT(0u, sent);
  TEST_ASSERT_FALSE(hal_udp_socket_can_send(socket));
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL,
                        hal_udp_socket_set_broadcast_ex(socket, true));
}
