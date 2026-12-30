/* The TCP backend of the RP boards on a fake lwIP. A call that waits gives the
 * processor away with hal_delay_ms(); the tests let another task act there. */
#include "hal/core/hal_array.h"
#include "hal/network/hal_net.h"
#include "hal/network/jh_network_backend.h"
#include "hal/serial/hal_serial.h"
#include "hal/system/hal_sync.h"
#include "hal/system/hal_system.h"
#include "lwip_fake.h"
#include "utils/unity.h"

extern "C" const jh_network_tcp_ops_t *jh_rp2040_cyw43_tcp_ops(void);

namespace {

int s_mutex;
uint32_t s_now_ms;
void (*s_other_task)(void);
const jh_network_tcp_ops_t *s_tcp;
void *s_socket;

hal_net_endpoint_t endpoint(uint8_t host) {
  hal_net_endpoint_t remote = {};
  remote.family = HAL_NET_AF_INET;
  remote.addr_len = HAL_NET_IPV4_ADDR_LEN;
  remote.addr[0] = 192u;
  remote.addr[2] = 2u;
  remote.addr[3] = host;
  remote.port = 80u;
  return remote;
}

void answer_connect(void) {
  TEST_ASSERT_EQUAL_INT(
      ERR_OK, lwip_fake_tcp_connected(lwip_fake_tcp_last_pcb(), ERR_OK));
}

void connect_first(void) {
  const hal_net_endpoint_t remote = endpoint(8u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN,
                        s_tcp->socket_connect_start(s_socket, &remote));
  answer_connect();
  TEST_ASSERT_EQUAL_INT(HAL_OK, s_tcp->socket_connect_poll(s_socket));
}

void replace_connection(void) {
  const hal_net_endpoint_t remote = endpoint(9u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN,
                        s_tcp->socket_connect_start(s_socket, &remote));
  answer_connect();
  TEST_ASSERT_EQUAL_INT(
      ERR_OK, lwip_fake_tcp_receive(lwip_fake_tcp_last_pcb(), "new", 3u));
}

void shut_down(void) { s_tcp->socket_shutdown(s_socket); }

void assert_new_connection_is_untouched(void) {
  char buffer[4] = {};
  size_t received = 0u;
  TEST_ASSERT_TRUE(s_tcp->socket_is_connected(s_socket));
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, s_tcp->socket_recv(s_socket, buffer, 3u, 0u, &received));
  TEST_ASSERT_EQUAL_STRING("new", buffer);
}

} // namespace

hal_mutex_t hal_mutex_create(void) {
  return reinterpret_cast<hal_mutex_t>(&s_mutex);
}
void hal_mutex_destroy(hal_mutex_t) {}
void hal_mutex_lock(hal_mutex_t) {}
void hal_mutex_unlock(hal_mutex_t) {}
void hal_critical_section_enter(void) {}
void hal_critical_section_exit(void) {}
void hal_derr(const char *, ...) {}
uint32_t hal_millis(void) { return s_now_ms; }
extern "C" void hal_idle(void) {}

void hal_delay_ms(uint32_t ms) {
  s_now_ms += ms;
  void (*const act)(void) = s_other_task;
  s_other_task = nullptr;
  if (act != nullptr) {
    act();
  }
}

extern "C" hal_status_t jh_cyw43_provider_stack_enter(bool) { return HAL_OK; }
extern "C" void jh_cyw43_provider_stack_leave(void) {}

void setUp(void) {
  lwip_fake_reset();
  s_now_ms = 0u;
  s_other_task = nullptr;
  s_tcp = jh_rp2040_cyw43_tcp_ops();
  TEST_ASSERT_EQUAL_INT(HAL_OK, s_tcp->socket_open(&s_socket));
}

void tearDown(void) { s_tcp->socket_close(s_socket); }

static void test_replaced_connect_is_canceled(void) {
  const uint32_t limits[] = {50u, HAL_NET_TIMEOUT_FOREVER};
  for (size_t index = 0u; index < COUNTOF(limits); ++index) {
    s_other_task = replace_connection;
    const hal_net_endpoint_t remote = endpoint(8u);
    TEST_ASSERT_EQUAL_INT(
        HAL_ECANCELED, s_tcp->socket_connect(s_socket, &remote, limits[index]));
    assert_new_connection_is_untouched();
  }
}

static void test_connect_ends_with_its_own_outcome(void) {
  const hal_net_endpoint_t remote = endpoint(8u);
  s_other_task = answer_connect;
  TEST_ASSERT_EQUAL_INT(HAL_OK, s_tcp->socket_connect(s_socket, &remote, 50u));
  TEST_ASSERT_TRUE(s_tcp->socket_is_connected(s_socket));

  TEST_ASSERT_EQUAL_INT(HAL_ETIMEOUT,
                        s_tcp->socket_connect(s_socket, &remote, 50u));
  TEST_ASSERT_FALSE(s_tcp->socket_is_connected(s_socket));

  s_other_task = shut_down;
  TEST_ASSERT_EQUAL_INT(HAL_ECANCELED,
                        s_tcp->socket_connect(s_socket, &remote, 50u));
}

static void answer_late(void) {
  s_now_ms += 84u;
  answer_connect();
}

/* The call has been held longer than its limit and finds the connection only
 * then. */
static void test_connection_after_the_limit_is_ended(void) {
  const hal_net_endpoint_t remote = endpoint(8u);
  s_other_task = answer_late;
  TEST_ASSERT_EQUAL_INT(HAL_ETIMEOUT,
                        s_tcp->socket_connect(s_socket, &remote, 50u));
  TEST_ASSERT_FALSE(s_tcp->socket_is_connected(s_socket));
  TEST_ASSERT_FALSE(s_tcp->socket_can_send(s_socket));

  s_other_task = answer_late;
  TEST_ASSERT_EQUAL_INT(HAL_OK, s_tcp->socket_connect(s_socket, &remote,
                                                      HAL_NET_TIMEOUT_FOREVER));
}

static void test_receive_stays_with_its_connection(void) {
  connect_first();
  s_other_task = replace_connection;
  char buffer[4] = {};
  size_t received = 1u;
  TEST_ASSERT_EQUAL_INT(
      HAL_ECANCELED, s_tcp->socket_recv(s_socket, buffer, 3u, 50u, &received));
  TEST_ASSERT_EQUAL_size_t(0u, received);
  assert_new_connection_is_untouched();

  s_other_task = shut_down;
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, s_tcp->socket_recv(s_socket, buffer, 3u, 50u, &received));
  TEST_ASSERT_EQUAL_size_t(0u, received);
}

static void test_answer_and_end_before_the_first_poll(void) {
  const hal_net_endpoint_t remote = endpoint(8u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN,
                        s_tcp->socket_connect_start(s_socket, &remote));
  answer_connect();
  tcp_pcb *pcb = lwip_fake_tcp_last_pcb();
  TEST_ASSERT_EQUAL_INT(ERR_OK, lwip_fake_tcp_receive(pcb, "bye", 3u));
  TEST_ASSERT_EQUAL_INT(ERR_OK, lwip_fake_tcp_fin(pcb));
  TEST_ASSERT_EQUAL_INT(HAL_OK, s_tcp->socket_connect_poll(s_socket));

  char buffer[4] = {};
  size_t received = 0u;
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, s_tcp->socket_recv(s_socket, buffer, 3u, 50u, &received));
  TEST_ASSERT_EQUAL_STRING("bye", buffer);
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, s_tcp->socket_recv(s_socket, buffer, 3u, 50u, &received));
  TEST_ASSERT_EQUAL_size_t(0u, received);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_replaced_connect_is_canceled);
  RUN_TEST(test_connect_ends_with_its_own_outcome);
  RUN_TEST(test_connection_after_the_limit_is_ended);
  RUN_TEST(test_receive_stays_with_its_connection);
  RUN_TEST(test_answer_and_end_before_the_first_poll);
  return UNITY_END();
}
