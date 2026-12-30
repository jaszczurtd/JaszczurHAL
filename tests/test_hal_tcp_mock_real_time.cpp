/* The TCP mock with the clock of the host: a step of a connection takes real
 * time, and nothing asks for the simulated clock, which is absent here. */
#include "hal/impl/.mock/hal_mock.h"
#include "hal/network/hal_tcp.h"
#include "hal/network/jh_net_nonblocking.h"
#include "hal/system/hal_system.h"
#include "utils/unity.h"

#define STEP_MS 50u
/* The system timer of a PC may wake a thread up to one tick early. */
#define TICK_MS 16u

void setUp(void) { hal_mock_tcp_reset(); }
void tearDown(void) {}

static void test_connect_steps_take_real_time(void) {
  hal_net_endpoint_t remote = {};
  remote.family = HAL_NET_AF_INET;
  remote.addr_len = HAL_NET_IPV4_ADDR_LEN;
  remote.addr[0] = 127u;
  remote.addr[3] = 1u;
  remote.port = 443u;
  hal_tcp_socket_t socket = NULL;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tcp_socket_open_ex(&socket));
  hal_mock_tcp_set_connect_pending_polls(1u);
  hal_mock_tcp_set_connect_step_ms(STEP_MS);
  const uint32_t started = hal_millis();
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN,
                        jh_tcp_socket_connect_start(socket, &remote));
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, jh_tcp_socket_connect_poll(socket));
  TEST_ASSERT_EQUAL_INT(HAL_OK, jh_tcp_socket_connect_poll(socket));
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(3u * (STEP_MS - TICK_MS),
                                      hal_millis() - started);
  hal_tcp_socket_close(socket);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_connect_steps_take_real_time);
  return UNITY_END();
}
