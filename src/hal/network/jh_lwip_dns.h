#pragma once

/**
 * @file jh_lwip_dns.h
 * @brief Hostname lookups of the lwIP backends that do not wait for the answer.
 *
 * The header keeps the pool of pending requests, so exactly one translation
 * unit of a network backend includes it. The jh_lwip_dns_* functions expect
 * the caller inside the lwIP context; the jh_lwip_resolver_* functions enter
 * it through the selected backend and match jh_network_resolver_ops_t.
 */

#include "hal/core/hal_layout_check.h"

#include "hal/core/hal_status.h"
#include "hal/network/hal_net.h"
#include "hal/network/jh_lwip_status.h"
#include "hal/network/jh_network_backend.h"
#include "hal/system/hal_system.h"

#include <lwip/dns.h>
#include <lwip/ip_addr.h>

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define JH_LWIP_DNS_REQUEST_COUNT 4u

/* Addresses lwIP hands over for one name. The lwIP of ESP-IDF fills an array
 * of DNS_MAX_HOST_IP entries, in the call and in the callback alike, and
 * leaves the unused ones zero; upstream lwIP knows one address. */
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

static inline void jh_lwip_dns_found(const char *name, const ip_addr_t *address,
                                     void *argument) {
  (void)name;
  jh_lwip_dns_request_t *request = (jh_lwip_dns_request_t *)argument;
  if (request == NULL || !request->occupied) {
    return;
  }
  request->found = address != NULL;
  if (request->found) {
    for (size_t index = 0u; index < JH_LWIP_DNS_ADDRESS_COUNT; ++index) {
      request->answer.addresses[index] = address[index];
    }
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

#if LWIP_IPV4 && LWIP_IPV6
  const u8_t address_type =
      family_hint == HAL_NET_AF_INET
          ? LWIP_DNS_ADDRTYPE_IPV4
          : (family_hint == HAL_NET_AF_INET6 ? LWIP_DNS_ADDRTYPE_IPV6
                                             : LWIP_DNS_ADDRTYPE_IPV4_IPV6);
  const err_t status =
      dns_gethostbyname_addrtype(hostname, out_answer->addresses,
                                 jh_lwip_dns_found, request, address_type);
#else
  (void)family_hint;
  const err_t status = dns_gethostbyname(hostname, out_answer->addresses,
                                         jh_lwip_dns_found, request);
#endif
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

/* The first place always holds an answer, also 0.0.0.0. ESP-IDF fills the
 * places behind it in order and leaves the unused ones zero. */
static inline size_t
jh_lwip_dns_answer_count(const jh_lwip_dns_answer_t *answer) {
  size_t count = 1u;
  while (count < JH_LWIP_DNS_ADDRESS_COUNT &&
         !ip_addr_isany(&answer->addresses[count])) {
    ++count;
  }
  return count;
}

/**
 * @brief Hand every address of @p answer over.
 * @return HAL_OK, or HAL_EOVERFLOW with the number of addresses in
 *         @p out_count when @p capacity is smaller; nothing is written then.
 */
static inline hal_status_t jh_lwip_dns_store(const jh_lwip_dns_answer_t *answer,
                                             hal_net_endpoint_t *results,
                                             size_t capacity,
                                             size_t *out_count) {
  const size_t count = jh_lwip_dns_answer_count(answer);
  *out_count = count;
  if (capacity < count) {
    return HAL_EOVERFLOW;
  }
  for (size_t index = 0u; index < count; ++index) {
    jh_lwip_dns_endpoint(&answer->addresses[index], &results[index]);
  }
  return HAL_OK;
}

#ifdef HAL_ENABLE_NETWORK_CORE
static inline const jh_network_service_ops_t *jh_lwip_resolver_context(void) {
  return jh_network_backend_selected()->service;
}

static inline hal_status_t
jh_lwip_resolver_start(const char *hostname, hal_net_family_t family_hint,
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
  hal_status_t status = jh_lwip_resolver_context()->stack_enter(true);
  if (status != HAL_OK) {
    return status;
  }
  jh_lwip_dns_answer_t answer;
  status = jh_lwip_dns_start(hostname, family_hint, &answer, out_request);
  jh_lwip_resolver_context()->stack_leave();
  return status == HAL_OK
             ? jh_lwip_dns_store(&answer, results, capacity, out_count)
             : status;
}

/**
 * @param service Runs the stack once before the request is read; NULL where
 *        the stack has its own task.
 */
static inline hal_status_t
jh_lwip_resolver_poll(void *request, hal_net_endpoint_t *results,
                      size_t capacity, size_t *out_count,
                      hal_status_t (*service)(void)) {
  if (out_count != NULL) {
    *out_count = 0u;
  }
  if (out_count == NULL || (capacity > 0u && results == NULL)) {
    return HAL_EINVAL;
  }
  hal_status_t status = jh_lwip_resolver_context()->stack_enter(false);
  if (status != HAL_OK) {
    /* The stack is gone, so nothing races with the request. */
    jh_lwip_dns_cancel(request);
    return status;
  }
  jh_lwip_dns_answer_t answer;
  memset(&answer, 0, sizeof(answer));
  status = service != NULL ? service() : HAL_OK;
  if (status == HAL_OK) {
    status = jh_lwip_dns_take(request, &answer);
  } else {
    jh_lwip_dns_cancel(request);
  }
  jh_lwip_resolver_context()->stack_leave();
  return status == HAL_OK
             ? jh_lwip_dns_store(&answer, results, capacity, out_count)
             : status;
}

static inline void jh_lwip_resolver_cancel(void *request) {
  const bool entered = jh_lwip_resolver_context()->stack_enter(false) == HAL_OK;
  jh_lwip_dns_cancel(request);
  if (entered) {
    jh_lwip_resolver_context()->stack_leave();
  }
}

/**
 * @brief resolve of a backend whose only lookup is the one above.
 *
 * Starts the lookup and polls it every millisecond. lwIP ends a lookup itself
 * once its retries run out; @p timeout_ms only bounds a stack that never
 * answers, and such a lookup is given up with HAL_ETIMEOUT.
 */
static inline hal_status_t
jh_lwip_resolver_resolve(const char *hostname, hal_net_family_t family_hint,
                         hal_net_endpoint_t *results, size_t capacity,
                         size_t *out_count, hal_status_t (*service)(void),
                         uint32_t timeout_ms) {
  void *request = NULL;
  hal_status_t status = jh_lwip_resolver_start(hostname, family_hint, results,
                                               capacity, out_count, &request);
  const uint32_t started = hal_millis();
  while (status == HAL_EAGAIN &&
         !hal_millis_deadline_expired(started, timeout_ms)) {
    hal_delay_ms(1u);
    status =
        jh_lwip_resolver_poll(request, results, capacity, out_count, service);
  }
  if (status == HAL_EAGAIN) {
    jh_lwip_resolver_cancel(request);
    status = HAL_ETIMEOUT;
  }
  return status;
}
#endif /* HAL_ENABLE_NETWORK_CORE */

#ifdef __cplusplus
}
#endif
