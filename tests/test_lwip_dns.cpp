/* Lookups of jh_lwip_dns.h on the fake DNS client and, when its checkout is
 * there, on the client of ESP-IDF. */
#include "fakes/lwip_dns_client.h"
#include "hal/core/hal_array.h"
#include "hal/network/jh_lwip_dns.h"
#include "utils/unity.h"

#include <initializer_list>
#include <string.h>

void setUp(void) { lwip_dns_client_reset(); }

void tearDown(void) { lwip_dns_client_reset(); }

/* 203.0.113.last, an address of a documentation network. */
static ip4_addr_t ipv4(uint8_t last) {
  ip4_addr_t address;
  IP4_ADDR(&address, 203u, 0u, 113u, last);
  return address;
}

static const ip4_addr_t kAddresses[] = {ipv4(1u), ipv4(2u), ipv4(3u), ipv4(4u),
                                        ipv4(5u)};

/* expected holds the last byte of each address. */
static void assert_addresses(const jh_lwip_dns_answer_t &answer,
                             std::initializer_list<uint8_t> expected,
                             const char *name) {
  hal_net_endpoint_t endpoints[DNS_MAX_HOST_IP] = {};
  size_t count = 0u;
  TEST_ASSERT_EQUAL_INT_MESSAGE(
      HAL_OK, jh_lwip_dns_store(&answer, endpoints, expected.size(), &count),
      name);
  TEST_ASSERT_EQUAL_size_t_MESSAGE(expected.size(), count, name);
  const hal_net_endpoint_t *endpoint = endpoints;
  for (const uint8_t last : expected) {
    const uint8_t address[] = {203u, 0u, 113u, last};
    TEST_ASSERT_EQUAL_INT_MESSAGE(HAL_NET_AF_INET, endpoint->family, name);
    TEST_ASSERT_EQUAL_UINT8_ARRAY_MESSAGE(address, endpoint->addr,
                                          sizeof(address), name);
    ++endpoint;
  }
}

static void *ask(const char *name, hal_net_family_t family) {
  jh_lwip_dns_answer_t answer = {};
  void *request = nullptr;
  TEST_ASSERT_EQUAL_INT_MESSAGE(
      HAL_EAGAIN, jh_lwip_dns_start(name, family, &answer, &request), name);
  TEST_ASSERT_NOT_NULL_MESSAGE(request, name);
  return request;
}

static jh_lwip_dns_answer_t take(void *request) {
  jh_lwip_dns_answer_t answer = {};
  TEST_ASSERT_EQUAL_INT(HAL_OK, jh_lwip_dns_take(request, &answer));
  return answer;
}

static jh_lwip_dns_answer_t look_up(const char *name,
                                    const ip4_addr_t *addresses,
                                    const uint32_t *ttl_s, size_t count) {
  void *request = ask(name, HAL_NET_AF_UNSPEC);
  lwip_dns_client_answer(addresses, ttl_s, count);
  return take(request);
}

static jh_lwip_dns_answer_t look_up_cached(const char *name) {
  jh_lwip_dns_answer_t answer = {};
  void *request = &answer;
  TEST_ASSERT_EQUAL_INT_MESSAGE(
      HAL_OK, jh_lwip_dns_start(name, HAL_NET_AF_UNSPEC, &answer, &request),
      name);
  TEST_ASSERT_NULL_MESSAGE(request, name);
  return answer;
}

static void test_lookup_answers_later_or_from_the_cache(void) {
  jh_lwip_dns_answer_t answer = {};
  void *request = ask("later.test", HAL_NET_AF_UNSPEC);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, jh_lwip_dns_take(request, &answer));
  lwip_dns_client_answer(&kAddresses[1], nullptr, 1u);
  assert_addresses(take(request), {2u}, "later.test");
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, jh_lwip_dns_take(request, &answer));
  /* The caller need not clear the answer first. */
  memset(&answer, 0xA5, sizeof(answer));
  TEST_ASSERT_EQUAL_INT(
      HAL_OK,
      jh_lwip_dns_start("later.test", HAL_NET_AF_UNSPEC, &answer, &request));
  assert_addresses(answer, {2u}, "cached");

  request = ask("unknown.test", HAL_NET_AF_UNSPEC);
  lwip_dns_client_answer(nullptr, nullptr, 0u);
  TEST_ASSERT_EQUAL_INT(HAL_ENOENT, jh_lwip_dns_take(request, &answer));

  size_t count = 0u;
  TEST_ASSERT_EQUAL_INT(HAL_EOVERFLOW,
                        jh_lwip_dns_store(&answer, nullptr, 0u, &count));
  TEST_ASSERT_EQUAL_size_t(1u, count);
}

/* The lwIP of ESP-IDF answers with several addresses of one name. */
static void test_lookup_keeps_every_address_of_the_stack(void) {
  const jh_lwip_dns_answer_t answer =
      look_up("many.test", kAddresses, nullptr, 3u);
  assert_addresses(answer, {1u, 2u, 3u}, "answer");
  assert_addresses(look_up_cached("many.test"), {1u, 2u, 3u}, "cached");

  /* Too small a result array reports every address and writes none. */
  hal_net_endpoint_t untouched[2] = {};
  size_t count = 0u;
  TEST_ASSERT_EQUAL_INT(HAL_EOVERFLOW,
                        jh_lwip_dns_store(&answer, untouched, 2u, &count));
  TEST_ASSERT_EQUAL_size_t(3u, count);
  TEST_ASSERT_EQUAL_INT(HAL_NET_AF_UNSPEC, untouched[0].family);
}

/* The callback of ESP-IDF does not say how many addresses it brings. Those of
 * another name can follow them once lwIP reuses an entry of its DNS table. */
static void test_lookup_keeps_no_address_of_another_name(void) {
  for (const char *name : {"1.test", "2.test", "3.test", "4.test"}) {
    assert_addresses(look_up(name, kAddresses, nullptr, 3u), {1u, 2u, 3u},
                     name);
  }
  assert_addresses(look_up("two.test", &kAddresses[3], nullptr, 2u), {4u, 5u},
                   "two.test");
  assert_addresses(look_up("one.test", &kAddresses[4], nullptr, 1u), {5u},
                   "one.test");
  assert_addresses(look_up_cached("two.test"), {4u, 5u}, "cached two.test");
  assert_addresses(look_up_cached("one.test"), {5u}, "cached one.test");
  TEST_ASSERT_EQUAL_size_t(0u, lwip_dns_client_pending_count());
}

/* Lookups of one name for different address types run at the same time, each
 * with its own answer. */
static void test_lookups_of_one_name_keep_their_own_answers(void) {
  static const struct {
    const char *name;
    size_t first[2]; /* place in kAddresses and count */
    size_t second[2];
  } cases[] = {{"fewer.test", {0u, 3u}, {3u, 1u}},
               {"more.test", {0u, 1u}, {0u, 2u}},
               {"other.test", {0u, 1u}, {3u, 2u}}};
  for (const auto &answers : cases) {
    void *requests[] = {ask(answers.name, HAL_NET_AF_UNSPEC),
                        ask(answers.name, HAL_NET_AF_INET)};
    lwip_dns_client_answer(&kAddresses[answers.first[0]], nullptr,
                           answers.first[1]);
    lwip_dns_client_answer(&kAddresses[answers.second[0]], nullptr,
                           answers.second[1]);
    for (size_t index = 0u; index < COUNTOF(requests); ++index) {
      const size_t *expected = index == 0u ? answers.first : answers.second;
      const jh_lwip_dns_answer_t answer = take(requests[index]);
      hal_net_endpoint_t endpoints[DNS_MAX_HOST_IP] = {};
      size_t count = 0u;
      TEST_ASSERT_EQUAL_INT_MESSAGE(
          HAL_OK, jh_lwip_dns_store(&answer, endpoints, expected[1], &count),
          answers.name);
      TEST_ASSERT_EQUAL_size_t_MESSAGE(expected[1], count, answers.name);
      for (size_t place = 0u; place < count; ++place) {
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(expected[0] + place + 1u,
                                        endpoints[place].addr[3], answers.name);
      }
    }
  }
}

/* The callback of lwIP promises one address. More of them are certain only in
 * an entry of the DNS table, which an external resolver does not use. */
static void test_lookup_takes_one_address_of_an_external_resolver(void) {
  lwip_dns_client_use_external_resolver(true);
  assert_addresses(look_up("one.test", kAddresses, nullptr, 1u), {1u},
                   "one.test");
  assert_addresses(look_up("two.test", kAddresses, nullptr, 2u), {1u},
                   "two.test");
  void *request = ask("none.test", HAL_NET_AF_UNSPEC);
  lwip_dns_client_answer(nullptr, nullptr, 0u);
  jh_lwip_dns_answer_t answer = {};
  TEST_ASSERT_EQUAL_INT(HAL_ENOENT, jh_lwip_dns_take(request, &answer));
}

/* A server can repeat an address, and ESP-IDF keeps both. */
static void test_lookup_gives_each_address_once(void) {
  const ip4_addr_t repeated[] = {kAddresses[0], kAddresses[0], kAddresses[1]};
  assert_addresses(look_up("same.test", repeated, nullptr, 2u), {1u},
                   "same.test");
  assert_addresses(look_up("many.test", repeated, nullptr, 3u), {1u, 2u},
                   "many.test");
  assert_addresses(look_up_cached("same.test"), {1u}, "cached same.test");
  assert_addresses(look_up_cached("many.test"), {1u, 2u}, "cached many.test");
}

static void assert_zero_address(const jh_lwip_dns_answer_t &answer) {
  hal_net_endpoint_t endpoint = {};
  size_t count = 0u;
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        jh_lwip_dns_store(&answer, &endpoint, 1u, &count));
  TEST_ASSERT_EQUAL_size_t(1u, count);
  const uint8_t zero[HAL_NET_IPV4_ADDR_LEN] = {};
  TEST_ASSERT_EQUAL_INT(HAL_NET_AF_INET, endpoint.family);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(zero, endpoint.addr, sizeof(zero));
}

/* When the time of an address ends, ESP-IDF clears its place and counts one
 * address less, so the cached answer also loses its last address. 0.0.0.0 is
 * an answer only when nothing else is. */
static void test_lookup_skips_addresses_whose_time_ended(void) {
  static const uint32_t first_ends[] = {0u, 60u, 60u};
  assert_addresses(look_up("first.test", kAddresses, first_ends, 3u),
                   {1u, 2u, 3u}, "answer");
  assert_addresses(look_up_cached("first.test"), {2u}, "after the first");

  static const uint32_t last_ends[] = {60u, 60u, 1u};
  assert_addresses(look_up("last.test", kAddresses, last_ends, 3u),
                   {1u, 2u, 3u}, "answer");
  assert_addresses(look_up_cached("last.test"), {1u, 2u, 3u}, "in time");
  lwip_dns_client_second();
  assert_addresses(look_up_cached("last.test"), {1u, 2u}, "after the last");

  /* A second later the count of the first name reaches a cleared place only,
   * and with the next one its entry is gone. */
  assert_zero_address(look_up_cached("first.test"));
  lwip_dns_client_second();
  assert_addresses(look_up("first.test", kAddresses, nullptr, 1u), {1u},
                   "asked again");

  static const uint32_t none_kept[] = {0u, 0u};
  assert_addresses(look_up("transient.test", kAddresses, none_kept, 2u),
                   {1u, 2u}, "not cached");
  assert_addresses(look_up("transient.test", &kAddresses[2], none_kept, 1u),
                   {3u}, "asked again");
}

static void test_lookup_gives_a_zero_address_alone(void) {
  ip4_addr_t blocked[2];
  ip4_addr_set_zero(&blocked[0]);
  blocked[1] = kAddresses[1];
  assert_zero_address(look_up("blocked.test", blocked, nullptr, 1u));
  assert_addresses(look_up("mixed.test", blocked, nullptr, 2u), {2u},
                   "mixed.test");
}

static void test_lookup_given_up_frees_its_place_when_lwip_answers(void) {
  jh_lwip_dns_answer_t answer = {};
  void *requests[JH_LWIP_DNS_REQUEST_COUNT] = {};
  const char *const names[COUNTOF(requests)] = {"0.test", "1.test", "2.test",
                                                "3.test"};
  for (size_t index = 0u; index < COUNTOF(requests); ++index) {
    requests[index] = ask(names[index], HAL_NET_AF_UNSPEC);
  }
  void *extra = nullptr;
  TEST_ASSERT_EQUAL_INT(
      HAL_EBUSY,
      jh_lwip_dns_start("extra.test", HAL_NET_AF_UNSPEC, &answer, &extra));
  TEST_ASSERT_NULL(extra);

  /* lwIP still holds the callback of a lookup given up, so its place stays
   * taken until the answer arrives. */
  jh_lwip_dns_cancel(requests[0]);
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, jh_lwip_dns_take(requests[0], &answer));
  TEST_ASSERT_EQUAL_INT(
      HAL_EBUSY,
      jh_lwip_dns_start("extra.test", HAL_NET_AF_UNSPEC, &answer, &extra));
  lwip_dns_client_answer(&kAddresses[2], nullptr, 1u);
  extra = ask("extra.test", HAL_NET_AF_UNSPEC);
  TEST_ASSERT_EQUAL_PTR(requests[0], extra);

  /* An answered lookup that nobody read is free as soon as it is given up. */
  lwip_dns_client_answer(&kAddresses[2], nullptr, 1u);
  jh_lwip_dns_cancel(requests[1]);
  void *reused = ask("reused.test", HAL_NET_AF_UNSPEC);
  TEST_ASSERT_EQUAL_PTR(requests[1], reused);

  while (lwip_dns_client_pending_count() > 0u) {
    lwip_dns_client_answer(nullptr, nullptr, 0u);
  }
  void *const unanswered[] = {extra, reused, requests[2], requests[3]};
  for (void *request : unanswered) {
    TEST_ASSERT_EQUAL_INT(HAL_ENOENT, jh_lwip_dns_take(request, &answer));
  }
}

static void test_lookup_refused_by_lwip_takes_no_place(void) {
  jh_lwip_dns_answer_t answer = {};
  void *request = nullptr;
  lwip_dns_client_refuse(true);
  for (size_t attempt = 0u; attempt <= JH_LWIP_DNS_REQUEST_COUNT; ++attempt) {
    TEST_ASSERT_EQUAL_INT(HAL_ENOMEM,
                          jh_lwip_dns_start("refused.test", HAL_NET_AF_UNSPEC,
                                            &answer, &request));
    TEST_ASSERT_NULL(request);
  }
  lwip_dns_client_refuse(false);
  assert_addresses(look_up("accepted.test", kAddresses, nullptr, 1u), {1u},
                   "accepted.test");
}

/* The way of a backend into the lwIP context. */
static hal_status_t s_run_status = HAL_OK;
static size_t s_steps_with_ipv4 = 0u, s_steps = 0u;

static hal_status_t run(bool require_ipv4, jh_lwip_step_fn step,
                        void *context) {
  if (s_run_status != HAL_OK) {
    return s_run_status;
  }
  ++s_steps;
  s_steps_with_ipv4 += require_ipv4 ? 1u : 0u;
  step(context);
  return HAL_OK;
}

static hal_status_t s_service_status = HAL_OK;
static hal_status_t service(void) { return s_service_status; }

static void *resolver_ask(const char *name) {
  hal_net_endpoint_t endpoint = {};
  size_t count = 1u;
  void *request = nullptr;
  TEST_ASSERT_EQUAL_INT(
      HAL_EAGAIN, jh_lwip_resolver_start(run, name, HAL_NET_AF_UNSPEC,
                                         &endpoint, 1u, &count, &request));
  TEST_ASSERT_EQUAL_size_t(0u, count);
  TEST_ASSERT_NOT_NULL(request);
  return request;
}

static void test_resolver_reaches_lwip_through_the_backend(void) {
  hal_net_endpoint_t endpoints[2] = {};
  size_t count = 1u;
  s_steps = s_steps_with_ipv4 = 0u;
  void *request = resolver_ask("name.test");
  TEST_ASSERT_EQUAL_size_t(1u, s_steps_with_ipv4);
  TEST_ASSERT_EQUAL_INT(
      HAL_EAGAIN,
      jh_lwip_resolver_poll(run, request, endpoints, 2u, &count, nullptr));
  lwip_dns_client_answer(kAddresses, nullptr, 2u);
  TEST_ASSERT_EQUAL_INT(HAL_OK, jh_lwip_resolver_poll(run, request, endpoints,
                                                      2u, &count, service));
  TEST_ASSERT_EQUAL_size_t(2u, count);
  TEST_ASSERT_EQUAL_UINT8(2u, endpoints[1].addr[3]);
  TEST_ASSERT_EQUAL_size_t(3u, s_steps);
  TEST_ASSERT_EQUAL_size_t(1u, s_steps_with_ipv4);
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, jh_lwip_resolver_start(run, "name.test", HAL_NET_AF_UNSPEC,
                                     endpoints, 2u, &count, &request));
  TEST_ASSERT_NULL(request);
  TEST_ASSERT_EQUAL_size_t(2u, count);
}

/* A backend without its stack asks lwIP nothing, and a lookup given up that way
 * returns its place with the answer. */
static void test_resolver_without_the_stack_gives_the_lookup_up(void) {
  hal_net_endpoint_t endpoint = {};
  size_t count = 1u;
  void *request = &count;
  s_run_status = HAL_EUNINIT;
  TEST_ASSERT_EQUAL_INT(
      HAL_EUNINIT, jh_lwip_resolver_start(run, "off.test", HAL_NET_AF_UNSPEC,
                                          &endpoint, 1u, &count, &request));
  TEST_ASSERT_NULL(request);
  TEST_ASSERT_EQUAL_size_t(0u, count);
  TEST_ASSERT_EQUAL_size_t(0u, lwip_dns_client_pending_count());

  void *requests[JH_LWIP_DNS_REQUEST_COUNT - 1u] = {};
  s_run_status = HAL_OK;
  const char *const names[COUNTOF(requests)] = {"poll.test", "service.test",
                                                "cancel.test"};
  for (size_t index = 0u; index < COUNTOF(requests); ++index) {
    requests[index] = resolver_ask(names[index]);
  }
  s_service_status = HAL_EIO;
  TEST_ASSERT_EQUAL_INT(
      HAL_EIO,
      jh_lwip_resolver_poll(run, requests[1], &endpoint, 1u, &count, service));
  s_service_status = HAL_OK;
  s_run_status = HAL_EUNINIT;
  TEST_ASSERT_EQUAL_INT(
      HAL_EUNINIT,
      jh_lwip_resolver_poll(run, requests[0], &endpoint, 1u, &count, nullptr));
  jh_lwip_resolver_cancel(run, requests[2]);
  s_run_status = HAL_OK;
  for (void *given_up : requests) {
    TEST_ASSERT_EQUAL_INT(
        HAL_EINVAL,
        jh_lwip_resolver_poll(run, given_up, &endpoint, 1u, &count, nullptr));
    lwip_dns_client_answer(kAddresses, nullptr, 1u);
  }
  for (const char *name : {"4.test", "5.test", "6.test", "7.test"}) {
    jh_lwip_resolver_cancel(run, resolver_ask(name));
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_lookup_answers_later_or_from_the_cache);
  RUN_TEST(test_lookup_keeps_every_address_of_the_stack);
  RUN_TEST(test_lookup_keeps_no_address_of_another_name);
  RUN_TEST(test_lookups_of_one_name_keep_their_own_answers);
  RUN_TEST(test_lookup_takes_one_address_of_an_external_resolver);
  RUN_TEST(test_lookup_gives_each_address_once);
  RUN_TEST(test_lookup_skips_addresses_whose_time_ended);
  RUN_TEST(test_lookup_gives_a_zero_address_alone);
  RUN_TEST(test_lookup_given_up_frees_its_place_when_lwip_answers);
  RUN_TEST(test_lookup_refused_by_lwip_takes_no_place);
  RUN_TEST(test_resolver_reaches_lwip_through_the_backend);
  RUN_TEST(test_resolver_without_the_stack_gives_the_lookup_up);
  return UNITY_END();
}
