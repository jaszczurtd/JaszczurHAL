#include "hal/network/jh_network_backend.h"
#include "hal/network/jh_network_handle_pool.h"
#include "utils/unity.h"

static hal_status_t service_init(void) { return HAL_OK; }
static hal_status_t service_step(void) { return HAL_OK; }

static jh_network_service_ops_t s_service = {
    service_init, nullptr, service_step, nullptr, nullptr,
};

static jh_network_backend_descriptor_t s_backend = {
    JH_NETWORK_BACKEND_ABI_VERSION,
    "test",
    JH_NET_CAP_WIFI_STA | JH_NET_CAP_IPV4,
    JH_NETWORK_EXECUTION_POLL,
    &s_service,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
};

void setUp(void) {}
void tearDown(void) {}

static void test_descriptor_rejects_invalid_abi(void) {
  jh_network_backend_descriptor_t backend = s_backend;
  backend.abi_version++;
  TEST_ASSERT_EQUAL_INT(HAL_ECONFIG, jh_network_backend_validate(&backend, 0u));
}

static void test_descriptor_checks_capability_and_operation_table(void) {
  TEST_ASSERT_EQUAL_INT(HAL_EUNSUPPORTED, jh_network_backend_validate(
                                              &s_backend, JH_NET_CAP_UDP));
  TEST_ASSERT_EQUAL_INT(HAL_ECONFIG, jh_network_backend_validate(
                                         &s_backend, JH_NET_CAP_WIFI_STA));
}

static hal_status_t resolve_stub(const char *, hal_net_family_t,
                                 hal_net_endpoint_t *, size_t, size_t *) {
  return HAL_OK;
}
static hal_status_t resolve_start_stub(const char *, hal_net_family_t,
                                       hal_net_endpoint_t *, size_t, size_t *,
                                       void **) {
  return HAL_OK;
}
static hal_status_t resolve_poll_stub(void *, hal_net_endpoint_t *, size_t,
                                      size_t *) {
  return HAL_OK;
}
static void resolve_cancel_stub(void *) {}
static hal_status_t socket_open_stub(void **) { return HAL_OK; }
static hal_status_t socket_connect_stub(void *, const hal_net_endpoint_t *,
                                        uint32_t) {
  return HAL_OK;
}
static hal_status_t socket_connect_start_stub(void *,
                                              const hal_net_endpoint_t *) {
  return HAL_OK;
}
static hal_status_t socket_status_stub(void *) { return HAL_OK; }
static hal_status_t socket_send_stub(void *, const void *, size_t, size_t *) {
  return HAL_OK;
}
static hal_status_t socket_recv_stub(void *, void *, size_t, uint32_t,
                                     size_t *) {
  return HAL_OK;
}
static void socket_close_stub(void *) {}

static void test_descriptor_requires_stepwise_lookup_and_connection(void) {
  jh_network_resolver_ops_t resolver = {
      resolve_stub,
      resolve_start_stub,
      resolve_poll_stub,
      resolve_cancel_stub,
  };
  jh_network_tcp_ops_t tcp = {};
  tcp.socket_open = socket_open_stub;
  tcp.socket_connect = socket_connect_stub;
  tcp.socket_connect_start = socket_connect_start_stub;
  tcp.socket_connect_poll = socket_status_stub;
  tcp.socket_send = socket_send_stub;
  tcp.socket_recv = socket_recv_stub;
  tcp.socket_close = socket_close_stub;
  jh_network_backend_descriptor_t backend = s_backend;
  backend.capabilities |= JH_NET_CAP_DNS | JH_NET_CAP_TCP_CLIENT;
  backend.resolver = &resolver;
  backend.tcp = &tcp;
  const jh_network_capabilities_t required =
      JH_NET_CAP_DNS | JH_NET_CAP_TCP_CLIENT;
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        jh_network_backend_validate(&backend, required));

  resolver.resolve_start = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_ECONFIG,
                        jh_network_backend_validate(&backend, required));
  resolver.resolve_start = resolve_start_stub;
  resolver.resolve_poll = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_ECONFIG,
                        jh_network_backend_validate(&backend, required));
  resolver.resolve_poll = resolve_poll_stub;
  resolver.resolve_cancel = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_ECONFIG,
                        jh_network_backend_validate(&backend, required));
  resolver.resolve_cancel = resolve_cancel_stub;

  tcp.socket_connect_start = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_ECONFIG,
                        jh_network_backend_validate(&backend, required));
  tcp.socket_connect_start = socket_connect_start_stub;
  tcp.socket_connect_poll = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_ECONFIG,
                        jh_network_backend_validate(&backend, required));
}

static void test_handle_generation_rejects_stale_ticket(void) {
  jh_network_handle_slot_t slots[2] = {};
  jh_network_handle_pool_t pool = {};
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        jh_network_handle_pool_init(&pool, slots, 2u, 1u));

  int first_backend = 1;
  void *first_handle = nullptr;
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, jh_network_handle_allocate(&pool, &first_backend, &first_handle));
  void *resolved = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_OK, jh_network_handle_resolve(&pool, first_handle,
                                                          &resolved, nullptr));
  TEST_ASSERT_EQUAL_PTR(&first_backend, resolved);
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, jh_network_handle_release(&pool, first_handle, &resolved));

  int second_backend = 2;
  void *second_handle = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_OK, jh_network_handle_allocate(
                                    &pool, &second_backend, &second_handle));
  TEST_ASSERT_NOT_EQUAL(first_handle, second_handle);
  TEST_ASSERT_EQUAL_INT(
      HAL_EINVAL,
      jh_network_handle_resolve(&pool, first_handle, &resolved, nullptr));
  TEST_ASSERT_EQUAL_INT(HAL_OK, jh_network_handle_resolve(&pool, second_handle,
                                                          &resolved, nullptr));
  TEST_ASSERT_EQUAL_PTR(&second_backend, resolved);
}

static void test_handle_kind_rejects_cross_pool_ticket(void) {
  jh_network_handle_slot_t socket_slots[1] = {};
  jh_network_handle_slot_t listener_slots[1] = {};
  jh_network_handle_pool_t socket_pool = {};
  jh_network_handle_pool_t listener_pool = {};
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, jh_network_handle_pool_init(&socket_pool, socket_slots, 1u, 1u));
  TEST_ASSERT_EQUAL_INT(HAL_OK, jh_network_handle_pool_init(
                                    &listener_pool, listener_slots, 1u, 2u));
  int backend = 1;
  void *handle = nullptr;
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, jh_network_handle_allocate(&socket_pool, &backend, &handle));
  void *resolved = nullptr;
  TEST_ASSERT_EQUAL_INT(
      HAL_EINVAL,
      jh_network_handle_resolve(&listener_pool, handle, &resolved, nullptr));
}

static void test_close_defers_backend_release_until_active_lease_ends(void) {
  jh_network_handle_slot_t slots[1] = {};
  jh_network_handle_pool_t pool = {};
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        jh_network_handle_pool_init(&pool, slots, 1u, 1u));
  int backend = 7;
  void *handle = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        jh_network_handle_allocate(&pool, &backend, &handle));

  jh_network_handle_lease_t lease = {};
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        jh_network_handle_acquire(&pool, handle, &lease));
  TEST_ASSERT_EQUAL_PTR(&backend, lease.backend_token);
  void *released = nullptr;
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, jh_network_handle_begin_close(&pool, handle, &released));
  TEST_ASSERT_NULL(released);
  TEST_ASSERT_FALSE(jh_network_handle_lease_is_open(&pool, &lease));
  TEST_ASSERT_EQUAL_INT(
      HAL_EINVAL, jh_network_handle_resolve(&pool, handle, &released, nullptr));

  TEST_ASSERT_EQUAL_INT(
      HAL_OK, jh_network_handle_end_operation(&pool, &lease, &released));
  TEST_ASSERT_EQUAL_PTR(&backend, released);

  int replacement = 8;
  void *replacement_handle = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_OK, jh_network_handle_allocate(
                                    &pool, &replacement, &replacement_handle));
  TEST_ASSERT_NOT_EQUAL(handle, replacement_handle);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_descriptor_rejects_invalid_abi);
  RUN_TEST(test_descriptor_checks_capability_and_operation_table);
  RUN_TEST(test_descriptor_requires_stepwise_lookup_and_connection);
  RUN_TEST(test_handle_generation_rejects_stale_ticket);
  RUN_TEST(test_handle_kind_rejects_cross_pool_ticket);
  RUN_TEST(test_close_defers_backend_release_until_active_lease_ends);
  return UNITY_END();
}
