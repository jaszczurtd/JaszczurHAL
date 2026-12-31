/* The TCP and UDP backends of the RP boards and the STM32 on a fake lwIP. A
 * call that waits gives the processor away with hal_delay_ms(); the tests let
 * another task act there. */
#include "hal/core/hal_array.h"
#include "hal/network/cyw43/jh_cyw43_radio.h"
#include "hal/network/hal_net.h"
#include "hal/network/jh_network_backend.h"
#include "hal/serial/hal_serial.h"
#include "hal/system/hal_board.h"
#include "hal/system/hal_sync.h"
#include "hal/system/hal_system.h"
#include "lwip_fake.h"
#include "utils/unity.h"

namespace {

int s_mutex;
uint32_t s_now_ms;
uint32_t s_lock_ms; /* How long a call waits for each lock. */
void (*s_other_task)(void);
void (*s_after_entry)(void);
size_t s_entries_to_failure; /* The first entry that fails; 0: none. */
size_t s_failing_entries;    /* How many fail then. */
const jh_network_service_ops_t *s_service;
const jh_network_tcp_ops_t *s_tcp;
const jh_network_udp_ops_t *s_udp;
void *s_socket;
const ip4_addr_t s_peer = {};

void run_once(void (**hook)(void)) {
  void (*const act)(void) = *hook;
  *hook = nullptr;
  if (act != nullptr) {
    act();
  }
}

bool next_entry_fails(void) {
  if (s_entries_to_failure > 1u) {
    --s_entries_to_failure;
    return false;
  }
  if (s_entries_to_failure == 0u) {
    return false;
  }
  if (--s_failing_entries == 0u) {
    s_entries_to_failure = 0u;
  }
  return true;
}

void fail_entry(size_t first, size_t count = 1u) {
  s_entries_to_failure = first;
  s_failing_entries = count;
}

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
void hal_mutex_lock(hal_mutex_t) { s_now_ms += s_lock_ms; }
void hal_mutex_unlock(hal_mutex_t) {}
void hal_critical_section_enter(void) {}
void hal_critical_section_exit(void) {}
void hal_derr(const char *, ...) {}
uint32_t hal_millis(void) { return s_now_ms; }
extern "C" void hal_idle(void) {}

void hal_delay_ms(uint32_t ms) {
  s_now_ms += ms;
  run_once(&s_other_task);
}

extern "C" hal_status_t jh_cyw43_radio_enter(jh_cyw43_radio_client_t, bool) {
  return next_entry_fails() ? HAL_EHW : HAL_OK;
}
extern "C" hal_status_t jh_cyw43_radio_leave(void) {
  run_once(&s_after_entry);
  return HAL_OK;
}
hal_status_t hal_board_require_capabilities(hal_board_capabilities_t) {
  return HAL_OK;
}
hal_status_t hal_net_resolve_ipv4_ex(const char *,
                                     uint8_t[HAL_NET_IPV4_ADDR_LEN]) {
  return HAL_EUNSUPPORTED;
}

void setUp(void) {
  lwip_fake_reset();
  s_now_ms = 0u;
  s_lock_ms = 0u;
  s_other_task = nullptr;
  s_after_entry = nullptr;
  s_entries_to_failure = 0u;
  s_service = jh_network_backend_selected()->service;
  s_tcp = jh_network_backend_selected()->tcp;
  s_udp = jh_network_backend_selected()->udp;
  TEST_ASSERT_EQUAL_INT(HAL_OK, s_service->initialize());
  TEST_ASSERT_EQUAL_INT(HAL_OK, s_tcp->socket_open(&s_socket));
}

void tearDown(void) {
  s_entries_to_failure = 0u;
  TEST_ASSERT_EQUAL_INT(HAL_OK, s_service->deinitialize());
  TEST_ASSERT_EQUAL_size_t(0u, lwip_fake_pbuf_count());
}

static void *open_listener(uint16_t port) {
  hal_net_endpoint_t local = endpoint(1u);
  local.port = port;
  void *listener = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_OK, s_tcp->listener_open(&listener));
  TEST_ASSERT_EQUAL_INT(HAL_OK, s_tcp->listener_bind(listener, &local));
  TEST_ASSERT_EQUAL_INT(HAL_OK, s_tcp->listener_listen(listener, 1u));
  return listener;
}

static void *open_udp_socket(uint16_t port) {
  hal_net_endpoint_t local = endpoint(1u);
  local.port = port;
  void *socket = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_OK, s_udp->socket_open(&socket));
  TEST_ASSERT_EQUAL_INT(HAL_OK, s_udp->socket_bind(socket, &local));
  return socket;
}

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

/* It can no longer look, but the connection is not its own either. */
static void test_replaced_connect_without_the_stack_ends_nothing(void) {
  const hal_net_endpoint_t remote = endpoint(8u);
  s_other_task = replace_connection;
  fail_entry(4u); /* Its start, a look and the other start. */
  TEST_ASSERT_EQUAL_INT(HAL_EHW, s_tcp->socket_connect(s_socket, &remote, 50u));
  assert_new_connection_is_untouched();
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
 * then. The entry that finds it ends it too: another one could fail. */
static void test_connection_after_the_limit_is_ended(void) {
  const hal_net_endpoint_t remote = endpoint(8u);
  s_other_task = answer_late;
  fail_entry(4u); /* The start, a look before and one after. */
  TEST_ASSERT_EQUAL_INT(HAL_ETIMEOUT,
                        s_tcp->socket_connect(s_socket, &remote, 50u));
  TEST_ASSERT_EQUAL_size_t(1u, s_entries_to_failure);
  TEST_ASSERT_TRUE(lwip_fake_tcp_last_pcb()->closed);
  s_entries_to_failure = 0u;
  TEST_ASSERT_FALSE(s_tcp->socket_is_connected(s_socket));
  TEST_ASSERT_FALSE(s_tcp->socket_can_send(s_socket));

  s_other_task = answer_late;
  TEST_ASSERT_EQUAL_INT(HAL_OK, s_tcp->socket_connect(s_socket, &remote,
                                                      HAL_NET_TIMEOUT_FOREVER));
}

static void test_connect_counts_the_time_of_its_start(void) {
  const hal_net_endpoint_t remote = endpoint(8u);
  s_after_entry = answer_late;
  TEST_ASSERT_EQUAL_INT(HAL_ETIMEOUT,
                        s_tcp->socket_connect(s_socket, &remote, 50u));
  TEST_ASSERT_FALSE(s_tcp->socket_is_connected(s_socket));

  s_after_entry = answer_late;
  TEST_ASSERT_EQUAL_INT(HAL_OK, s_tcp->socket_connect(s_socket, &remote, 100u));
  TEST_ASSERT_TRUE(s_tcp->socket_is_connected(s_socket));
}

/* The calls below end a connection but cannot enter the stack for it. */
static void connect_without_the_stack(void) {
  const hal_net_endpoint_t remote = endpoint(9u);
  fail_entry(1u);
  TEST_ASSERT_EQUAL_INT(HAL_EHW, s_tcp->socket_connect(s_socket, &remote, 50u));
}

static void connect_without_a_start(void) {
  connect_first();
  connect_without_the_stack();
}

static void connect_without_a_look(void) {
  const hal_net_endpoint_t remote = endpoint(9u);
  fail_entry(2u);
  TEST_ASSERT_EQUAL_INT(HAL_EHW, s_tcp->socket_connect(s_socket, &remote, 50u));
  answer_connect();
}

static void poll_without_the_stack(void) {
  const hal_net_endpoint_t remote = endpoint(9u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN,
                        s_tcp->socket_connect_start(s_socket, &remote));
  fail_entry(1u);
  TEST_ASSERT_EQUAL_INT(HAL_EHW, s_tcp->socket_connect_poll(s_socket));
  answer_connect();
}

static void shut_down_without_the_stack(void) {
  connect_first();
  fail_entry(1u);
  s_tcp->socket_shutdown(s_socket);
}

static void close_without_the_stack(void) {
  connect_first();
  fail_entry(1u);
  s_tcp->socket_close(s_socket);
}

/* The next socket gets the same slot. */
static void reopen_after_a_close_without_the_stack(void) {
  close_without_the_stack();
  void *const closed = s_socket;
  TEST_ASSERT_EQUAL_INT(HAL_OK, s_tcp->socket_open(&s_socket));
  TEST_ASSERT_EQUAL_PTR(closed, s_socket);
}

static void (*const s_ends_without_the_stack[])(void) = {
    connect_without_a_start,
    connect_without_a_look,
    poll_without_the_stack,
    shut_down_without_the_stack,
    reopen_after_a_close_without_the_stack,
};

static bool finds_a_peer(void) { return s_tcp->socket_is_connected(s_socket); }
static bool finds_room(void) { return s_tcp->socket_can_send(s_socket); }
static bool finds_data(void) { return s_tcp->socket_can_recv(s_socket); }
static bool finds_an_answer(void) {
  return s_tcp->socket_connect_poll(s_socket) == HAL_OK;
}
static bool sends(void) {
  size_t sent = 0u;
  return s_tcp->socket_send(s_socket, "A", 1u, &sent) == HAL_OK || sent != 0u;
}
static bool receives(void) {
  char byte = '\0';
  size_t received = 0u;
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        s_tcp->socket_recv(s_socket, &byte, 1u, 0u, &received));
  return received != 0u;
}

static bool (*const s_uses[])(void) = {
    finds_a_peer, finds_room, finds_data, finds_an_answer, sends, receives,
};

static void test_connection_left_to_the_stack_is_not_used(void) {
  for (size_t end = 0u; end < COUNTOF(s_ends_without_the_stack); ++end) {
    for (size_t use = 0u; use < COUNTOF(s_uses); ++use) {
      s_ends_without_the_stack[end]();
      tcp_pcb *left = lwip_fake_tcp_last_pcb();
      TEST_ASSERT_EQUAL_INT(ERR_OK, lwip_fake_tcp_receive(left, "old", 3u));
      TEST_ASSERT_FALSE(left->closed);
      TEST_ASSERT_FALSE(s_uses[use]());
      TEST_ASSERT_TRUE(left->closed);
    }
    s_ends_without_the_stack[end]();
    tcp_pcb *left = lwip_fake_tcp_last_pcb();
    TEST_ASSERT_EQUAL_INT(ERR_OK, lwip_fake_tcp_receive(left, "old", 3u));
    replace_connection();
    TEST_ASSERT_TRUE(left->closed);
    assert_new_connection_is_untouched();
  }
}

static void test_accept_does_not_use_a_connection_left_to_the_stack(void) {
  void *const listener = open_listener(80u);
  tcp_pcb *listening = lwip_fake_tcp_last_pcb();
  close_without_the_stack();
  tcp_pcb *left = lwip_fake_tcp_last_pcb();
  TEST_ASSERT_EQUAL_INT(ERR_OK, lwip_fake_tcp_receive(left, "old", 3u));

  tcp_pcb *client = nullptr;
  TEST_ASSERT_EQUAL_INT(
      ERR_OK, lwip_fake_tcp_incoming(listening, &s_peer, 5000u, &client));
  TEST_ASSERT_EQUAL_INT(ERR_OK, lwip_fake_tcp_receive(client, "new", 3u));

  void *const closed = s_socket;
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, s_tcp->listener_accept(listener, nullptr, 0u, &s_socket));
  TEST_ASSERT_EQUAL_PTR(closed, s_socket);
  TEST_ASSERT_TRUE(left->closed);
  assert_new_connection_is_untouched();
}

/* A listener that lwIP still holds could take connections of its old port for
 * the next one in the slot. */
static void test_listener_takes_nothing_from_the_one_before_it(void) {
  void *const closed = open_listener(80u);
  tcp_pcb *left = lwip_fake_tcp_last_pcb();
  tcp_pcb *client = nullptr;
  TEST_ASSERT_EQUAL_INT(ERR_OK,
                        lwip_fake_tcp_incoming(left, &s_peer, 5000u, &client));
  fail_entry(1u);
  s_tcp->listener_close(closed);
  TEST_ASSERT_FALSE(left->closed);

  void *const listener = open_listener(81u);
  TEST_ASSERT_EQUAL_PTR(closed, listener);
  TEST_ASSERT_TRUE(left->closed);
  TEST_ASSERT_TRUE(client->aborted);
  TEST_ASSERT_FALSE(s_tcp->listener_can_accept(listener));
  TEST_ASSERT_EQUAL_INT(ERR_OK,
                        lwip_fake_tcp_incoming(lwip_fake_tcp_last_pcb(),
                                               &s_peer, 5000u, nullptr));
  TEST_ASSERT_TRUE(s_tcp->listener_can_accept(listener));
}

static void test_udp_socket_takes_nothing_from_the_one_before_it(void) {
  void *const closed = open_udp_socket(5000u);
  udp_pcb *left = lwip_fake_udp_last_pcb();
  lwip_fake_udp_receive(left, "old", 3u, &s_peer, 7u);
  fail_entry(1u);
  s_udp->socket_close(closed);
  TEST_ASSERT_FALSE(left->removed);

  void *const socket = open_udp_socket(5001u);
  TEST_ASSERT_EQUAL_PTR(closed, socket);
  TEST_ASSERT_TRUE(left->removed);
  lwip_fake_udp_receive(left, "old", 3u, &s_peer, 7u);
  TEST_ASSERT_FALSE(s_udp->socket_can_recv(socket));
  lwip_fake_udp_receive(lwip_fake_udp_last_pcb(), "new", 3u, &s_peer, 7u);
  TEST_ASSERT_TRUE(s_udp->socket_can_recv(socket));
}

/* One of each kind that a close without the stack has left to lwIP. */
struct left_t {
  tcp_pcb *connection;
  tcp_pcb *listener;
  udp_pcb *datagrams;
};

static left_t leave_one_of_each(void) {
  left_t left = {};
  void *const kept = s_socket;
  TEST_ASSERT_EQUAL_INT(HAL_OK, s_tcp->socket_open(&s_socket));
  connect_first();
  left.connection = lwip_fake_tcp_last_pcb();
  void *const listener = open_listener(81u);
  left.listener = lwip_fake_tcp_last_pcb();
  void *const datagrams = open_udp_socket(5001u);
  left.datagrams = lwip_fake_udp_last_pcb();

  fail_entry(1u);
  s_tcp->socket_close(s_socket);
  fail_entry(1u);
  s_tcp->listener_close(listener);
  fail_entry(1u);
  s_udp->socket_close(datagrams);
  s_socket = kept;
  TEST_ASSERT_FALSE(left.connection->closed);
  TEST_ASSERT_FALSE(left.listener->closed);
  TEST_ASSERT_FALSE(left.datagrams->removed);
  return left;
}

static void *s_listener;
static void *s_datagrams;
static size_t s_moved;

static void (*const s_tcp_calls[])(void) = {
    [] { (void)s_tcp->socket_is_connected(s_socket); },
    [] { (void)s_tcp->listener_listen(s_listener, 1u); },
    [] { (void)s_tcp->listener_can_accept(s_listener); },
    [] {
      void *client = nullptr;
      (void)s_tcp->listener_accept(s_listener, nullptr, 0u, &client);
    },
};

static void (*const s_udp_calls[])(void) = {
    [] {
      const hal_net_endpoint_t local = endpoint(1u);
      (void)s_udp->socket_bind(s_datagrams, &local);
    },
    [] {
      const hal_net_endpoint_t remote = endpoint(9u);
      (void)s_udp->socket_sendto(s_datagrams, "A", 1u, &remote, &s_moved);
    },
    [] {
      char byte = '\0';
      (void)s_udp->socket_recvfrom(s_datagrams, &byte, 1u, nullptr, 0u,
                                   &s_moved);
    },
    [] { (void)s_udp->socket_can_recv(s_datagrams); },
};

/* The call that comes next need not use the slot of what was left. */
static void test_next_call_closes_what_was_left(void) {
  s_listener = open_listener(80u);
  s_datagrams = open_udp_socket(5000u);
  for (size_t call = 0u; call < COUNTOF(s_tcp_calls); ++call) {
    const left_t left = leave_one_of_each();
    s_tcp_calls[call]();
    TEST_ASSERT_TRUE(left.connection->closed);
    TEST_ASSERT_TRUE(left.listener->closed);
  }
  for (size_t call = 0u; call < COUNTOF(s_udp_calls); ++call) {
    const left_t left = leave_one_of_each();
    s_udp_calls[call]();
    TEST_ASSERT_TRUE(left.datagrams->removed);
  }
}

static void test_network_off_closes_what_was_left(void) {
  const left_t left = leave_one_of_each();
  TEST_ASSERT_EQUAL_INT(HAL_OK, s_service->deinitialize());
  TEST_ASSERT_TRUE(left.connection->closed);
  TEST_ASSERT_TRUE(left.listener->closed);
  TEST_ASSERT_TRUE(left.datagrams->removed);
}

static void test_network_off_without_the_stack_changes_nothing(void) {
  connect_first();
  void *const listener = open_listener(80u);
  tcp_pcb *listening = lwip_fake_tcp_last_pcb();
  void *const datagrams = open_udp_socket(5000u);
  fail_entry(1u);
  TEST_ASSERT_EQUAL_INT(HAL_EHW, s_service->deinitialize());
  TEST_ASSERT_TRUE(s_tcp->socket_is_connected(s_socket));
  TEST_ASSERT_EQUAL_INT(
      ERR_OK, lwip_fake_tcp_incoming(listening, &s_peer, 5000u, nullptr));
  TEST_ASSERT_TRUE(s_tcp->listener_can_accept(listener));
  lwip_fake_udp_receive(lwip_fake_udp_last_pcb(), "new", 3u, &s_peer, 7u);
  TEST_ASSERT_TRUE(s_udp->socket_can_recv(datagrams));
}

/* Nothing runs the stack once the network is off, so no later call closes what
 * a successful one has left. A failed one can be repeated. */
static void check_network_off(size_t first_failure, size_t failures) {
  TEST_ASSERT_EQUAL_INT(HAL_OK, s_service->initialize());
  TEST_ASSERT_EQUAL_INT(HAL_OK, s_tcp->socket_open(&s_socket));
  connect_first();
  tcp_pcb *connection = lwip_fake_tcp_last_pcb();
  TEST_ASSERT_EQUAL_INT(ERR_OK, lwip_fake_tcp_receive(connection, "old", 3u));
  (void)open_listener(80u);
  tcp_pcb *listener = lwip_fake_tcp_last_pcb();
  tcp_pcb *client = nullptr;
  TEST_ASSERT_EQUAL_INT(
      ERR_OK, lwip_fake_tcp_incoming(listener, &s_peer, 5000u, &client));
  TEST_ASSERT_EQUAL_INT(ERR_OK, lwip_fake_tcp_receive(client, "old", 3u));
  (void)open_udp_socket(5000u);
  udp_pcb *datagrams = lwip_fake_udp_last_pcb();
  lwip_fake_udp_receive(datagrams, "old", 3u, &s_peer, 7u);

  fail_entry(first_failure, failures);
  if (s_service->deinitialize() != HAL_OK) {
    s_entries_to_failure = 0u;
    TEST_ASSERT_EQUAL_INT(HAL_OK, s_service->deinitialize());
  }
  s_entries_to_failure = 0u;
  TEST_ASSERT_TRUE(connection->closed);
  TEST_ASSERT_TRUE(listener->closed);
  TEST_ASSERT_TRUE(client->aborted);
  TEST_ASSERT_TRUE(datagrams->removed);
  TEST_ASSERT_EQUAL_size_t(0u, lwip_fake_pbuf_count());
}

static void test_network_off_leaves_no_socket_behind(void) {
  for (size_t first = 1u; first <= 4u; ++first) {
    for (size_t failures = 1u; failures <= 3u; ++failures) {
      check_network_off(first, failures);
    }
  }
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

static void connect_past_its_limit(void) {
  const hal_net_endpoint_t remote = endpoint(9u);
  TEST_ASSERT_EQUAL_INT(HAL_ETIMEOUT,
                        s_tcp->socket_connect(s_socket, &remote, 50u));
}

static void connect_without_memory(void) {
  const hal_net_endpoint_t remote = endpoint(9u);
  lwip_fake_tcp_fail_next_new();
  TEST_ASSERT_EQUAL_INT(HAL_ENOMEM,
                        s_tcp->socket_connect(s_socket, &remote, 50u));
}

/* Another connect has ended the connection, whatever becomes of that one. */
static void test_failed_connect_cancels_a_receive_of_the_one_before(void) {
  static void (*const connects[])(void) = {
      connect_past_its_limit,
      connect_without_memory,
      connect_without_the_stack,
  };
  const uint32_t limits[] = {20u, HAL_NET_TIMEOUT_FOREVER};
  for (size_t index = 0u; index < COUNTOF(connects) * COUNTOF(limits);
       ++index) {
    connect_first();
    s_other_task = connects[index / COUNTOF(limits)];
    char byte = '\0';
    size_t received = 1u;
    TEST_ASSERT_EQUAL_INT(HAL_ECANCELED,
                          s_tcp->socket_recv(s_socket, &byte, 1u,
                                             limits[index % COUNTOF(limits)],
                                             &received));
    TEST_ASSERT_EQUAL_size_t(0u, received);
    TEST_ASSERT_FALSE(s_tcp->socket_is_connected(s_socket));
  }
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

/* A peer that has ended only its own side still gets an answer. After a lost
 * connection the sender does not retry, and the receiver learns about it. */
static void test_ended_connection_is_reported_to_sender_and_receiver(void) {
  for (int lost = 0; lost < 2; ++lost) {
    connect_first();
    tcp_pcb *pcb = lwip_fake_tcp_last_pcb();
    TEST_ASSERT_EQUAL_INT(ERR_OK, lwip_fake_tcp_receive(pcb, "bye", 3u));
    if (lost) {
      lwip_fake_tcp_error(pcb, ERR_RST);
    } else {
      TEST_ASSERT_EQUAL_INT(ERR_OK, lwip_fake_tcp_fin(pcb));
    }
    const hal_status_t send_status = lost ? HAL_ESTATE : HAL_OK;
    const size_t taken = lost ? 0u : 1u;

    char buffer[4] = {};
    size_t moved = 0u;
    TEST_ASSERT_EQUAL_INT(send_status,
                          s_tcp->socket_send(s_socket, "A", 1u, &moved));
    TEST_ASSERT_EQUAL_size_t(taken, moved);
    TEST_ASSERT_EQUAL_INT(
        HAL_OK, s_tcp->socket_recv(s_socket, buffer, 3u, 50u, &moved));
    TEST_ASSERT_EQUAL_STRING("bye", buffer);
    TEST_ASSERT_EQUAL_INT(
        lost ? HAL_EIO : HAL_OK,
        s_tcp->socket_recv(s_socket, buffer, 3u, 50u, &moved));
    TEST_ASSERT_EQUAL_size_t(0u, moved);
    TEST_ASSERT_FALSE(s_tcp->socket_is_connected(s_socket));
    TEST_ASSERT_EQUAL(!lost, s_tcp->socket_can_send(s_socket));
    TEST_ASSERT_EQUAL_INT(send_status,
                          s_tcp->socket_send(s_socket, "B", 1u, &moved));
    TEST_ASSERT_EQUAL_size_t(taken, moved);
  }
}

static tcp_pcb *s_connection_pcb;
static tcp_pcb *s_listener_pcb;
static udp_pcb *s_datagrams_pcb;

static void open_one_of_each(void) {
  connect_first();
  s_connection_pcb = lwip_fake_tcp_last_pcb();
  s_listener = open_listener(80u);
  s_listener_pcb = lwip_fake_tcp_last_pcb();
  s_datagrams = open_udp_socket(5000u);
  s_datagrams_pcb = lwip_fake_udp_last_pcb();
}

static bool takes_a_byte(uint32_t limit_ms) {
  char byte = '\0';
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, s_tcp->socket_recv(s_socket, &byte, 1u, limit_ms, &s_moved));
  return s_moved != 0u;
}

static bool takes_a_datagram(uint32_t limit_ms) {
  char byte = '\0';
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        s_udp->socket_recvfrom(s_datagrams, &byte, 1u, nullptr,
                                               limit_ms, &s_moved));
  return s_moved != 0u;
}

static bool takes_a_client(uint32_t limit_ms) {
  void *client = nullptr;
  const hal_status_t status =
      s_tcp->listener_accept(s_listener, nullptr, limit_ms, &client);
  TEST_ASSERT_EQUAL_INT(client == nullptr ? HAL_EAGAIN : HAL_OK, status);
  s_tcp->socket_close(client);
  return client != nullptr;
}

/* The calls that wait, and what they wait for. */
static const struct {
  void (*arrives)(void);
  bool (*takes)(uint32_t limit_ms);
} s_waits[] = {
    {[] {
       TEST_ASSERT_EQUAL_INT(ERR_OK,
                             lwip_fake_tcp_receive(s_connection_pcb, "A", 1u));
     },
     takes_a_byte},
    {[] { lwip_fake_udp_receive(s_datagrams_pcb, "A", 1u, &s_peer, 7u); },
     takes_a_datagram},
    {[] {
       TEST_ASSERT_EQUAL_INT(
           ERR_OK,
           lwip_fake_tcp_incoming(s_listener_pcb, &s_peer, 5000u, nullptr));
     },
     takes_a_client},
};

/* Another task holds the call back while something arrives for it. */
static size_t s_wait;
static uint32_t s_held_ms;

static void arrive_while_held(void) {
  s_now_ms += s_held_ms;
  s_waits[s_wait].arrives();
}

static void hold_twice(void) {
  s_now_ms += s_held_ms;
  s_other_task = arrive_while_held;
}

/* The clock shows whole milliseconds, so the limit itself is still in time. */
static void test_late_call_leaves_what_it_finds_to_the_next_one(void) {
  open_one_of_each();
  for (s_wait = 0u; s_wait < COUNTOF(s_waits); ++s_wait) {
    s_held_ms = 29u; /* One more passes in the wait. */
    s_other_task = arrive_while_held;
    TEST_ASSERT_TRUE(s_waits[s_wait].takes(30u));

    s_held_ms = 30u;
    s_other_task = arrive_while_held;
    TEST_ASSERT_FALSE(s_waits[s_wait].takes(30u));
    TEST_ASSERT_TRUE(s_waits[s_wait].takes(0u));
  }
}

static void test_call_without_a_limit_waits_on(void) {
  open_one_of_each();
  s_held_ms = 100000u;
  for (s_wait = 0u; s_wait < COUNTOF(s_waits); ++s_wait) {
    s_other_task = hold_twice;
    TEST_ASSERT_TRUE(s_waits[s_wait].takes(HAL_NET_TIMEOUT_FOREVER));
  }
}

/* Otherwise a poll would find nothing for as long as others keep the lock. */
static void test_poll_looks_once_after_a_wait_for_the_lock(void) {
  open_one_of_each();
  s_lock_ms = 5u;
  for (s_wait = 0u; s_wait < COUNTOF(s_waits); ++s_wait) {
    s_waits[s_wait].arrives();
    TEST_ASSERT_TRUE(s_waits[s_wait].takes(0u));
  }
}

static void test_send_without_room_can_be_repeated(void) {
  connect_first();
  lwip_fake_tcp_last_pcb()->send_buffer = 0u;
  size_t sent = 1u;
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN,
                        s_tcp->socket_send(s_socket, "A", 1u, &sent));
  TEST_ASSERT_EQUAL_size_t(0u, sent);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_replaced_connect_is_canceled);
  RUN_TEST(test_replaced_connect_without_the_stack_ends_nothing);
  RUN_TEST(test_connect_ends_with_its_own_outcome);
  RUN_TEST(test_connection_after_the_limit_is_ended);
  RUN_TEST(test_connect_counts_the_time_of_its_start);
  RUN_TEST(test_connection_left_to_the_stack_is_not_used);
  RUN_TEST(test_accept_does_not_use_a_connection_left_to_the_stack);
  RUN_TEST(test_listener_takes_nothing_from_the_one_before_it);
  RUN_TEST(test_udp_socket_takes_nothing_from_the_one_before_it);
  RUN_TEST(test_next_call_closes_what_was_left);
  RUN_TEST(test_network_off_closes_what_was_left);
  RUN_TEST(test_network_off_without_the_stack_changes_nothing);
  RUN_TEST(test_network_off_leaves_no_socket_behind);
  RUN_TEST(test_receive_stays_with_its_connection);
  RUN_TEST(test_failed_connect_cancels_a_receive_of_the_one_before);
  RUN_TEST(test_answer_and_end_before_the_first_poll);
  RUN_TEST(test_ended_connection_is_reported_to_sender_and_receiver);
  RUN_TEST(test_late_call_leaves_what_it_finds_to_the_next_one);
  RUN_TEST(test_call_without_a_limit_waits_on);
  RUN_TEST(test_poll_looks_once_after_a_wait_for_the_lock);
  RUN_TEST(test_send_without_room_can_be_repeated);
  return UNITY_END();
}
