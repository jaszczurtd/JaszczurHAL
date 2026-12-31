#include <chrono>
#include <functional>
#include <future>
#include <stdio.h>
#include <stdlib.h>
#include <thread>

#include "utils/unity.h"

#include "esp_idf_network.h"
#include "fakes/lwip_dns_client.h"

#include "hal/impl/esp32/jh_esp32_network.h"
#include "hal/impl/esp32/jh_esp32_nvs_runtime.h"
#include "hal/network/hal_wifi.h"
#include "hal/network/jh_network_backend.h"
#include "hal/system/hal_system.h"
#include "hal/system/jh_board_runtime.h"

/* The rest of the HAL below the backend. */
extern "C" {
hal_status_t jh_esp32_nvs_initialize(void) { return HAL_OK; }
hal_status_t jh_board_runtime_set_available(hal_board_capabilities_t) {
  return HAL_OK;
}
hal_status_t jh_board_runtime_set_inactive(hal_board_capabilities_t) {
  return HAL_OK;
}
hal_status_t jh_board_runtime_set_failed(hal_board_capabilities_t) {
  return HAL_OK;
}
hal_status_t jb_net_resolve_check(const char *, hal_net_family_t,
                                  const hal_net_endpoint_t *, size_t,
                                  size_t *out_count) {
  *out_count = 0u;
  return HAL_OK;
}
uint32_t hal_millis(void) {
  return static_cast<uint32_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now().time_since_epoch())
          .count());
}
void hal_delay_ms(uint32_t ms) {
  std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}
}

namespace {

constexpr uint32_t kLongMs = 60000u;

const jh_network_wifi_ops_t *wifi(void) {
  return jh_network_backend_selected()->wifi;
}

const jh_network_resolver_ops_t *resolver(void) {
  return jh_network_backend_selected()->resolver;
}

const jh_network_service_ops_t *service(void) {
  return jh_network_backend_selected()->service;
}

/* A thread the test expects to end. A deadlock cannot be undone, so it ends the
 * program here instead of at the time limit of CTest. */
class Task {
public:
  explicit Task(std::function<hal_status_t()> body)
      : status_(std::async(std::launch::async, std::move(body))) {}

  hal_status_t wait(const char *what) {
    if (status_.wait_for(std::chrono::seconds(5)) !=
        std::future_status::ready) {
      printf("%s:%d:%s:FAIL: %s does not return\n", __FILE__, __LINE__,
             Unity.CurrentTestName, what);
      fflush(stdout);
      _Exit(1);
    }
    return status_.get();
  }

  bool running(void) const {
    return status_.wait_for(std::chrono::seconds(0)) !=
           std::future_status::ready;
  }

private:
  std::future<hal_status_t> status_;
};

void wait_for_waiter(const std::atomic<unsigned> &waiters) {
  for (int step = 0; step < 5000 && waiters.load() == 0u; ++step) {
    hal_delay_ms(1u);
  }
  TEST_ASSERT_NOT_EQUAL_UINT(0u, waiters.load());
}

} // namespace

void setUp(void) {
  g_fake_wifi_stop_hook = nullptr;
  lwip_dns_client_reset();
  TEST_ASSERT_EQUAL_INT(HAL_OK, service()->initialize());
  fake_event(IP_EVENT, IP_EVENT_STA_GOT_IP, nullptr);
}

void tearDown(void) { (void)service()->deinitialize(); }

/* A lookup that waits for lwIP already counts as inside the stack. */
void test_deinitialize_is_refused_while_a_lookup_waits_for_lwip(void) {
  fake_core_lock();
  void *request = nullptr;
  Task lookup([&request] {
    hal_net_endpoint_t endpoint;
    size_t count = 0u;
    return resolver()->resolve_start("example.test", HAL_NET_AF_INET, &endpoint,
                                     1u, &count, &request);
  });
  wait_for_waiter(g_fake_core_waiters);
  Task refused([] { return service()->deinitialize(); });
  const hal_status_t status = refused.wait("a refused deinitialization");
  fake_core_unlock();
  TEST_ASSERT_EQUAL_INT(HAL_EBUSY, status);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, lookup.wait("the lookup"));
  resolver()->resolve_cancel(request);
  TEST_ASSERT_EQUAL_INT(HAL_OK, service()->deinitialize());
}

/* The address goes while the lookup waits for lwIP. */
void test_lookup_does_not_start_without_an_address(void) {
  fake_core_lock();
  void *request = nullptr;
  Task lookup([&request] {
    hal_net_endpoint_t endpoint;
    size_t count = 0u;
    return resolver()->resolve_start("example.test", HAL_NET_AF_INET, &endpoint,
                                     1u, &count, &request);
  });
  wait_for_waiter(g_fake_core_waiters);
  fake_event(IP_EVENT, IP_EVENT_STA_LOST_IP, nullptr);
  fake_core_unlock();
  TEST_ASSERT_EQUAL_INT(HAL_ESTATE, lookup.wait("the lookup"));
  TEST_ASSERT_NULL(request);
  TEST_ASSERT_EQUAL_size_t(0u, lwip_dns_client_pending_count());
  TEST_ASSERT_EQUAL_INT(HAL_OK, service()->deinitialize());
}

#if LWIP_TCPIP_CORE_LOCKING

/* A reader of the DNS address waits for lwIP while it blocks changes of the
 * network. The task inside the stack must still get deeper and out. */
void test_stack_user_does_not_wait_for_a_task_that_waits_for_lwip(void) {
  Task user([] {
    hal_status_t status = service()->stack_enter(true);
    Task reader([] {
      hal_net_endpoint_t address;
      return wifi()->get_dns_address(&address);
    });
    wait_for_waiter(g_fake_core_waiters);
    if (status == HAL_OK) {
      status = service()->stack_enter(false);
      service()->stack_leave();
      service()->stack_leave();
    }
    return status == HAL_OK ? reader.wait("the DNS address") : status;
  });
  TEST_ASSERT_EQUAL_INT(HAL_OK, user.wait("the stack user"));
}

void test_stack_user_does_not_wait_for_a_ping(void) {
  Task user([] {
    const hal_status_t status = service()->stack_enter(true);
    Task ping([] {
      hal_net_endpoint_t remote = {};
      remote.family = HAL_NET_AF_INET;
      remote.addr_len = HAL_NET_IPV4_ADDR_LEN;
      int result = -1;
      return wifi()->ping(&remote, kLongMs, &result);
    });
    wait_for_waiter(g_fake_core_waiters);
    service()->stack_leave();
    return status == HAL_OK ? ping.wait("the ping") : status;
  });
  TEST_ASSERT_EQUAL_INT(HAL_OK, user.wait("the stack user"));
}

void test_deinitialize_waits_until_the_stack_is_free(void) {
  TEST_ASSERT_EQUAL_INT(HAL_OK, service()->stack_enter(true));
  Task refused([] { return service()->deinitialize(); });
  TEST_ASSERT_EQUAL_INT(HAL_EBUSY, refused.wait("a refused deinitialization"));
  TEST_ASSERT_EQUAL_INT(HAL_OK, service()->stack_enter(true));
  service()->stack_leave();
  service()->stack_leave();
  TEST_ASSERT_EQUAL_INT(HAL_OK, service()->deinitialize());
  TEST_ASSERT_EQUAL_INT(HAL_EUNINIT, service()->stack_enter(false));
}

static hal_status_t s_enter_while_stopping = HAL_NONE;

void test_stack_refuses_an_entry_during_a_deinitialization(void) {
  g_fake_wifi_stop_hook = [] {
    Task entry([] {
      const hal_status_t status = service()->stack_enter(false);
      if (status == HAL_OK) {
        service()->stack_leave();
      }
      return status;
    });
    s_enter_while_stopping = entry.wait("an entry during the stop");
  };
  TEST_ASSERT_EQUAL_INT(HAL_OK, service()->deinitialize());
  TEST_ASSERT_EQUAL_INT(HAL_EUNINIT, s_enter_while_stopping);
}

#else

void test_stack_context_needs_core_locking(void) {
  TEST_ASSERT_EQUAL_INT(HAL_EUNSUPPORTED, service()->stack_enter(true));
}

#endif

/* A scan blocks changes of the network until it ends. A lookup is none. */
void test_lookup_in_steps_does_not_wait_for_a_scan(void) {
  Task scan([] {
    int count = 0;
    return wifi()->scan(kLongMs, &count);
  });
  wait_for_waiter(g_fake_event_waiters);
  hal_net_endpoint_t endpoint = {};
  Task lookup([&endpoint] {
    size_t count = 0u;
    void *request = nullptr;
    hal_status_t status = resolver()->resolve_start(
        "example.test", HAL_NET_AF_INET, &endpoint, 1u, &count, &request);
    if (status != HAL_EAGAIN) {
      return HAL_ESTATE;
    }
    status = resolver()->resolve_poll(request, &endpoint, 1u, &count);
    if (status != HAL_EAGAIN) {
      return HAL_ESTATE;
    }
    ip4_addr_t answer;
    IP4_ADDR(&answer, 192u, 0u, 2u, 7u);
    lwip_dns_client_answer(&answer, nullptr, 1u);
    status = resolver()->resolve_poll(request, &endpoint, 1u, &count);
    (void)resolver()->resolve_start("other.test", HAL_NET_AF_INET, &endpoint,
                                    1u, &count, &request);
    resolver()->resolve_cancel(request);
    return status;
  });
  TEST_ASSERT_EQUAL_INT(HAL_OK, lookup.wait("the lookup"));
  TEST_ASSERT_TRUE(scan.running());
  wifi_event_sta_scan_done_t done = {0u};
  fake_event(WIFI_EVENT, WIFI_EVENT_SCAN_DONE, &done);
  TEST_ASSERT_EQUAL_INT(HAL_OK, scan.wait("the scan"));
  TEST_ASSERT_EQUAL_UINT8(192u, endpoint.addr[0]);
  TEST_ASSERT_EQUAL_UINT8(7u, endpoint.addr[3]);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_deinitialize_is_refused_while_a_lookup_waits_for_lwip);
  RUN_TEST(test_lookup_does_not_start_without_an_address);
#if LWIP_TCPIP_CORE_LOCKING
  RUN_TEST(test_stack_user_does_not_wait_for_a_task_that_waits_for_lwip);
  RUN_TEST(test_stack_user_does_not_wait_for_a_ping);
  RUN_TEST(test_deinitialize_waits_until_the_stack_is_free);
  RUN_TEST(test_stack_refuses_an_entry_during_a_deinitialization);
#else
  RUN_TEST(test_stack_context_needs_core_locking);
#endif
  RUN_TEST(test_lookup_in_steps_does_not_wait_for_a_scan);
  return UNITY_END();
}
