#ifndef JH_NETWORK_TEST_HELPERS_H
#define JH_NETWORK_TEST_HELPERS_H

#include "hal/impl/.mock/hal_mock.h"
#include "hal/network/hal_net.h"
#include "hal/network/jh_net_listener.h"
#include "utils/unity.h"

#include <string.h>

static inline hal_net_endpoint_t make_endpoint(uint8_t a, uint8_t b, uint8_t c,
                                               uint8_t d, uint16_t port) {
  hal_net_endpoint_t endpoint = {};
  endpoint.family = HAL_NET_AF_INET;
  endpoint.addr_len = HAL_NET_IPV4_ADDR_LEN;
  endpoint.addr[0] = a;
  endpoint.addr[1] = b;
  endpoint.addr[2] = c;
  endpoint.addr[3] = d;
  endpoint.port = port;
  return endpoint;
}

#if defined(HAL_ENABLE_TCP)
/** Local endpoint of the mock TCP listener bound to @p port. */
static inline hal_net_endpoint_t mock_listener_endpoint(uint16_t port) {
  hal_net_endpoint_t bound = {};
  hal_tcp_listener_t listener = hal_mock_tcp_listener_find_by_port(port);
  TEST_ASSERT_NOT_NULL(listener);
  TEST_ASSERT_TRUE(hal_mock_tcp_listener_get_local_endpoint(listener, &bound));
  return bound;
}

/**
 * Complete @p request 1 ms before each of the limits and exactly at it.
 * @p connect returns an accepted socket, @p poll runs the server and @p check
 * looks at the outcome.
 */
static inline void complete_request_around_limits(
    const char *request, const jh_net_request_limits_t &limits,
    hal_tcp_socket_t (*connect)(void), void (*poll)(void),
    void (*check)(hal_tcp_socket_t socket, bool late)) {
  /* The last wait stays below the idle limit. */
  const uint32_t step_ms = (limits.request_ms - 200u) / 4u;
  const struct {
    size_t bytes;
    uint32_t step_ms;
    uint32_t left_ms;
  } cases[] = {{0u, 0u, limits.first_byte_ms},
               {1u, 0u, limits.idle_ms},
               {4u, step_ms, limits.request_ms - (4u * step_ms)}};
  TEST_ASSERT_LESS_THAN(limits.idle_ms, cases[2].step_ms + cases[2].left_ms);
  hal_mock_set_millis(UINT32_MAX - 100u);
  for (size_t i = 0u; i < 2u * COUNTOF(cases); ++i) {
    const auto &step = cases[i / 2u];
    const bool late = i % 2u != 0u;
    hal_tcp_socket_t socket = connect();
    for (size_t sent = 0u; sent < step.bytes; ++sent) {
      hal_mock_tcp_inject_rx(socket, (const uint8_t *)request + sent, 1u);
      poll();
      TEST_ASSERT_TRUE(hal_tcp_socket_is_connected(socket));
      hal_mock_advance_millis(step.step_ms);
    }
    hal_mock_advance_millis(late ? step.left_ms : step.left_ms - 1u);
    const char *rest = request + step.bytes;
    hal_mock_tcp_inject_rx(socket, (const uint8_t *)rest,
                           (uint16_t)strlen(rest));
    poll();
    check(socket, late);
  }
}
#endif

#endif
