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
