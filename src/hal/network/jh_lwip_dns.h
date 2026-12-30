#pragma once

/**
 * @file jh_lwip_dns.h
 * @brief Hostname lookups of the lwIP backends that do not wait for the answer.
 *
 * The header keeps the pool of pending requests, so exactly one translation
 * unit of a network backend includes it. The jh_lwip_dns_* functions expect
 * the caller inside the lwIP context; the jh_lwip_resolver_* functions get
 * there through a jh_lwip_run_fn of the backend.
 */

#include "hal/core/hal_layout_check.h"

#include "hal/core/hal_status.h"
#include "hal/network/hal_net.h"
#include "hal/network/jh_lwip_status.h"
#include "hal/network/jh_net_address_utils.h"
#include "hal/network/jh_network_backend.h"
#include "hal/system/hal_system.h"

#include <lwip/dns.h>
#include <lwip/ip_addr.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define JH_LWIP_DNS_REQUEST_COUNT 4u

/* Most addresses lwIP hands over for one name. The lwIP of ESP-IDF fills up to
 * DNS_MAX_HOST_IP entries of the caller's array and gives its own array to the
 * callback; upstream lwIP knows one address. */
#ifdef DNS_MAX_HOST_IP
#define JH_LWIP_DNS_ADDRESS_COUNT DNS_MAX_HOST_IP
#else
#define JH_LWIP_DNS_ADDRESS_COUNT 1
#endif

typedef struct {
  ip_addr_t addresses[JH_LWIP_DNS_ADDRESS_COUNT];
} jh_lwip_dns_answer_t;

typedef struct {
  bool occupied;
  bool completed;
  /* The caller gave up. lwIP still holds the callback, so the place is free
   * again only once the answer arrived as well. */
  bool abandoned;
  bool found;
  jh_lwip_dns_answer_t answer;
} jh_lwip_dns_request_t;

static jh_lwip_dns_request_t s_jh_lwip_dns_requests[JH_LWIP_DNS_REQUEST_COUNT];

/* A lookup of lwIP: ERR_OK with the addresses it knows, ERR_INPROGRESS when it
 * asks a server and calls @p found later. */
static inline err_t jh_lwip_dns_query(const char *hostname,
                                      hal_net_family_t family_hint,
                                      jh_lwip_dns_answer_t *out_answer,
                                      dns_found_callback found,
                                      void *argument) {
#if LWIP_IPV4 && LWIP_IPV6
  const u8_t address_type =
      family_hint == HAL_NET_AF_INET
          ? LWIP_DNS_ADDRTYPE_IPV4
          : (family_hint == HAL_NET_AF_INET6 ? LWIP_DNS_ADDRTYPE_IPV6
                                             : LWIP_DNS_ADDRTYPE_IPV4_IPV6);
  return dns_gethostbyname_addrtype(hostname, out_answer->addresses, found,
                                    argument, address_type);
#else
  (void)family_hint;
  return dns_gethostbyname(hostname, out_answer->addresses, found, argument);
#endif
}

#if JH_LWIP_DNS_ADDRESS_COUNT > 1
/* The start of struct dns_table_entry in dns.c of ESP-IDF. A callback gets the
 * addresses and the name inside the entry that was answered; only the entry
 * tells how many addresses it has. The test test_lwip_dns_esp_idf compares this
 * with the SDK. */
typedef struct {
  u32_t ttl[JH_LWIP_DNS_ADDRESS_COUNT];
  ip_addr_t addresses[JH_LWIP_DNS_ADDRESS_COUNT];
  u8_t address_count;
  u16_t txid;
  u8_t state;
  u8_t server_index;
  u8_t timer;
  u8_t retries;
  u8_t sequence;
#if ((LWIP_DNS_SECURE & LWIP_DNS_SECURE_RAND_SRC_PORT) != 0)
  u8_t pcb_index;
#endif
  char name[1];
} jh_lwip_dns_entry_t;
#endif

/* Number of addresses at @p address. Behind them in the DNS table can be those
 * of an earlier name, and another entry can hold a different answer for the
 * same name, so the count comes from the entry itself. The callback of lwIP
 * promises one address, and no more are certain when the distance to @p name
 * shows that the two are not in such an entry: another layout, or a resolver of
 * LWIP_HOOK_DNS_EXTERNAL_RESOLVE, which has no way to tell the number. */
static inline size_t jh_lwip_dns_answer_count(const char *name,
                                              const ip_addr_t *address) {
#if JH_LWIP_DNS_ADDRESS_COUNT > 1
  const size_t offset = offsetof(jh_lwip_dns_entry_t, addresses);
  if ((uintptr_t)name - (uintptr_t)address ==
      offsetof(jh_lwip_dns_entry_t, name) - offset) {
    const void *start = (const char *)address - offset;
    const size_t count = ((const jh_lwip_dns_entry_t *)start)->address_count;
    if (count > 0u && count <= JH_LWIP_DNS_ADDRESS_COUNT) {
      return count;
    }
  }
#else
  (void)name;
  (void)address;
#endif
  return 1u;
}

static inline void jh_lwip_dns_found(const char *name, const ip_addr_t *address,
                                     void *argument) {
  jh_lwip_dns_request_t *request = (jh_lwip_dns_request_t *)argument;
  if (request == NULL || !request->occupied) {
    return;
  }
  request->found = address != NULL;
  const size_t count =
      request->found ? jh_lwip_dns_answer_count(name, address) : 0u;
  for (size_t index = 0u; index < count; ++index) {
    request->answer.addresses[index] = address[index];
  }
  request->completed = true;
}

static inline jh_lwip_dns_request_t *jh_lwip_dns_pending(void *request) {
  for (size_t index = 0u; index < JH_LWIP_DNS_REQUEST_COUNT; ++index) {
    jh_lwip_dns_request_t *candidate = &s_jh_lwip_dns_requests[index];
    if (request == candidate && candidate->occupied && !candidate->abandoned) {
      return candidate;
    }
  }
  return NULL;
}

/**
 * @brief Ask lwIP for @p hostname.
 * @param family_hint HAL_NET_AF_UNSPEC, HAL_NET_AF_INET or HAL_NET_AF_INET6.
 * @return HAL_OK with @p out_answer from the lwIP cache, HAL_EAGAIN with the
 *         pending @p out_request, HAL_EBUSY when every request is in use, or
 *         the mapped lwIP error.
 */
static inline hal_status_t jh_lwip_dns_start(const char *hostname,
                                             hal_net_family_t family_hint,
                                             jh_lwip_dns_answer_t *out_answer,
                                             void **out_request) {
  *out_request = NULL;
  memset(out_answer, 0, sizeof(*out_answer));
  jh_lwip_dns_request_t *request = NULL;
  for (size_t index = 0u; index < JH_LWIP_DNS_REQUEST_COUNT; ++index) {
    const jh_lwip_dns_request_t *candidate = &s_jh_lwip_dns_requests[index];
    if (!candidate->occupied ||
        (candidate->abandoned && candidate->completed)) {
      request = &s_jh_lwip_dns_requests[index];
      break;
    }
  }
  if (request == NULL) {
    return HAL_EBUSY;
  }
  memset(request, 0, sizeof(*request));
  request->occupied = true;

  const err_t status = jh_lwip_dns_query(hostname, family_hint, out_answer,
                                         jh_lwip_dns_found, request);
  if (status == ERR_INPROGRESS) {
    *out_request = request;
    return HAL_EAGAIN;
  }
  memset(request, 0, sizeof(*request));
  return jh_lwip_status_to_hal(status);
}

/**
 * @brief Read a pending request without waiting.
 * @return HAL_EAGAIN while lwIP has no answer. HAL_OK with @p out_answer or
 *         HAL_ENOENT for an unknown name; both release the request.
 */
static inline hal_status_t jh_lwip_dns_take(void *request,
                                            jh_lwip_dns_answer_t *out_answer) {
  jh_lwip_dns_request_t *pending = jh_lwip_dns_pending(request);
  if (pending == NULL) {
    return HAL_EINVAL;
  }
  if (!pending->completed) {
    return HAL_EAGAIN;
  }
  const bool found = pending->found;
  *out_answer = pending->answer;
  memset(pending, 0, sizeof(*pending));
  return found ? HAL_OK : HAL_ENOENT;
}

/** @brief Give up a pending request; its place returns when lwIP answers. */
static inline void jh_lwip_dns_cancel(void *request) {
  jh_lwip_dns_request_t *pending = jh_lwip_dns_pending(request);
  if (pending != NULL) {
    pending->abandoned = true;
  }
}

static inline void jh_lwip_dns_endpoint(const ip_addr_t *address,
                                        hal_net_endpoint_t *out_endpoint) {
  hal_net_endpoint_t endpoint;
  memset(&endpoint, 0, sizeof(endpoint));
#if LWIP_IPV6
  if (IP_IS_V6(address)) {
    endpoint.family = HAL_NET_AF_INET6;
    endpoint.addr_len = HAL_NET_IPV6_ADDR_LEN;
    memcpy(endpoint.addr, ip_2_ip6(address)->addr, HAL_NET_IPV6_ADDR_LEN);
  } else
#endif
  {
    endpoint.family = HAL_NET_AF_INET;
    endpoint.addr_len = HAL_NET_IPV4_ADDR_LEN;
    endpoint.addr[0] = ip4_addr1(ip_2_ip4(address));
    endpoint.addr[1] = ip4_addr2(ip_2_ip4(address));
    endpoint.addr[2] = ip4_addr3(ip_2_ip4(address));
    endpoint.addr[3] = ip4_addr4(ip_2_ip4(address));
  }
  *out_endpoint = endpoint;
}

static inline bool jh_lwip_dns_is_new(const hal_net_endpoint_t *found,
                                      size_t count,
                                      const hal_net_endpoint_t *candidate) {
  for (size_t index = 0u; index < count; ++index) {
    if (jh_net_same_address(&found[index], candidate)) {
      return false;
    }
  }
  return true;
}

/* Collect the addresses of @p answer, each once. A place is zero when it is
 * unused or, in ESP-IDF, when the time to live of its address ended; 0.0.0.0
 * is an answer only when nothing else is. ESP-IDF hands over fewer places of
 * its cache with every address that ends. For a name whose addresses end at
 * different times, the ones left can so miss the last of them, or for a few
 * seconds all of them. */
static inline size_t
jh_lwip_dns_collect(const jh_lwip_dns_answer_t *answer,
                    hal_net_endpoint_t found[JH_LWIP_DNS_ADDRESS_COUNT]) {
  size_t count = 0u;
  for (size_t index = 0u; index < JH_LWIP_DNS_ADDRESS_COUNT; ++index) {
    if (ip_addr_isany(&answer->addresses[index])) {
      continue;
    }
    hal_net_endpoint_t candidate;
    jh_lwip_dns_endpoint(&answer->addresses[index], &candidate);
    if (jh_lwip_dns_is_new(found, count, &candidate)) {
      found[count++] = candidate;
    }
  }
  if (count == 0u) {
    jh_lwip_dns_endpoint(&answer->addresses[0], &found[count++]);
  }
  return count;
}

/**
 * @brief Hand every address of @p answer over, each once.
 * @return HAL_OK, or HAL_EOVERFLOW with the number of addresses in
 *         @p out_count when @p capacity is smaller; nothing is written then.
 */
static inline hal_status_t jh_lwip_dns_store(const jh_lwip_dns_answer_t *answer,
                                             hal_net_endpoint_t *results,
                                             size_t capacity,
                                             size_t *out_count) {
  hal_net_endpoint_t found[JH_LWIP_DNS_ADDRESS_COUNT];
  const size_t count = jh_lwip_dns_collect(answer, found);
  *out_count = count;
  if (capacity < count) {
    return HAL_EOVERFLOW;
  }
  for (size_t index = 0u; index < count; ++index) {
    results[index] = found[index];
  }
  return HAL_OK;
}

#ifdef HAL_ENABLE_NETWORK_CORE
/** @brief A part of a lookup that belongs inside the lwIP context. */
typedef void (*jh_lwip_step_fn)(void *context);

/**
 * @brief Run @p step to its end inside the lwIP context.
 * @param require_ipv4 Refuse the step while the interface has no address.
 * @return HAL_OK, or why the context is not available; @p step did not run
 *         then.
 */
typedef hal_status_t (*jh_lwip_run_fn)(bool require_ipv4, jh_lwip_step_fn step,
                                       void *context);

/** @brief jh_lwip_run_fn of a backend whose context every task can enter. */
static inline hal_status_t
jh_lwip_enter_and_run(bool require_ipv4, jh_lwip_step_fn step, void *context) {
  const jh_network_service_ops_t *service =
      jh_network_backend_selected()->service;
  const hal_status_t status = service->stack_enter(require_ipv4);
  if (status == HAL_OK) {
    step(context);
    service->stack_leave();
  }
  return status;
}

typedef struct {
  const char *hostname;
  hal_net_family_t family_hint;
  hal_status_t (*service)(void);
  void *request;
  jh_lwip_dns_answer_t answer;
  hal_status_t status;
} jh_lwip_lookup_t;

static inline void jh_lwip_lookup_start(void *context) {
  jh_lwip_lookup_t *lookup = (jh_lwip_lookup_t *)context;
  lookup->status = jh_lwip_dns_start(lookup->hostname, lookup->family_hint,
                                     &lookup->answer, &lookup->request);
}

static inline void jh_lwip_lookup_poll(void *context) {
  jh_lwip_lookup_t *lookup = (jh_lwip_lookup_t *)context;
  lookup->status = lookup->service != NULL ? lookup->service() : HAL_OK;
  if (lookup->status == HAL_OK) {
    lookup->status = jh_lwip_dns_take(lookup->request, &lookup->answer);
  } else {
    jh_lwip_dns_cancel(lookup->request);
  }
}

static inline hal_status_t
jh_lwip_resolver_start(jh_lwip_run_fn run, const char *hostname,
                       hal_net_family_t family_hint,
                       hal_net_endpoint_t *results, size_t capacity,
                       size_t *out_count, void **out_request) {
  if (out_count != NULL) {
    *out_count = 0u;
  }
  if (out_request != NULL) {
    *out_request = NULL;
  }
  if (hostname == NULL || hostname[0] == '\0' || out_count == NULL ||
      out_request == NULL || (capacity > 0u && results == NULL)) {
    return HAL_EINVAL;
  }
#if !LWIP_IPV6
  if (family_hint == HAL_NET_AF_INET6) {
    return HAL_EUNSUPPORTED;
  }
#endif
  jh_lwip_lookup_t lookup;
  memset(&lookup, 0, sizeof(lookup));
  lookup.hostname = hostname;
  lookup.family_hint = family_hint;
  const hal_status_t entered = run(true, jh_lwip_lookup_start, &lookup);
  if (entered != HAL_OK) {
    return entered;
  }
  *out_request = lookup.request;
  return lookup.status == HAL_OK
             ? jh_lwip_dns_store(&lookup.answer, results, capacity, out_count)
             : lookup.status;
}

/**
 * @param service Runs the stack once before the request is read; NULL where
 *        the stack has its own task.
 */
static inline hal_status_t
jh_lwip_resolver_poll(jh_lwip_run_fn run, void *request,
                      hal_net_endpoint_t *results, size_t capacity,
                      size_t *out_count, hal_status_t (*service)(void)) {
  if (out_count != NULL) {
    *out_count = 0u;
  }
  if (out_count == NULL || (capacity > 0u && results == NULL)) {
    return HAL_EINVAL;
  }
  jh_lwip_lookup_t lookup;
  memset(&lookup, 0, sizeof(lookup));
  lookup.request = request;
  lookup.service = service;
  const hal_status_t entered = run(false, jh_lwip_lookup_poll, &lookup);
  if (entered != HAL_OK) {
    /* The stack is gone, so nothing races with the request. */
    jh_lwip_dns_cancel(request);
    return entered;
  }
  return lookup.status == HAL_OK
             ? jh_lwip_dns_store(&lookup.answer, results, capacity, out_count)
             : lookup.status;
}

static inline void jh_lwip_resolver_cancel(jh_lwip_run_fn run, void *request) {
  if (run(false, jh_lwip_dns_cancel, request) != HAL_OK) {
    jh_lwip_dns_cancel(request);
  }
}

/**
 * @brief resolve of a backend whose only lookup is the one above.
 *
 * Starts the lookup and polls it every millisecond. lwIP ends a lookup itself
 * once its retries run out; @p timeout_ms only bounds a stack that never
 * answers, and such a lookup is given up with HAL_ETIMEOUT.
 */
static inline hal_status_t jh_lwip_resolver_resolve(
    jh_lwip_run_fn run, const char *hostname, hal_net_family_t family_hint,
    hal_net_endpoint_t *results, size_t capacity, size_t *out_count,
    hal_status_t (*service)(void), uint32_t timeout_ms) {
  void *request = NULL;
  hal_status_t status = jh_lwip_resolver_start(
      run, hostname, family_hint, results, capacity, out_count, &request);
  const uint32_t started = hal_millis();
  while (status == HAL_EAGAIN &&
         !hal_millis_deadline_expired(started, timeout_ms)) {
    hal_delay_ms(1u);
    status = jh_lwip_resolver_poll(run, request, results, capacity, out_count,
                                   service);
  }
  if (status == HAL_EAGAIN) {
    jh_lwip_resolver_cancel(run, request);
    status = HAL_ETIMEOUT;
  }
  return status;
}
#endif /* HAL_ENABLE_NETWORK_CORE */

#ifdef __cplusplus
}
#endif
