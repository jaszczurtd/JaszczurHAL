#include "hal/core/hal_config.h"

#if defined(HAL_ENABLE_WIFI) && (defined(HAL_NETWORK_BACKEND_CYW43) ||         \
                                 defined(HAL_NETWORK_BACKEND_ESP_IDF) ||       \
                                 defined(HAL_NETWORK_BACKEND_HOST))

#include "hal/core/hal_array.h"
#include "hal/network/hal_net.h"
#include "hal/network/jh_net_address_utils.h"
#include "hal/network/jh_net_nonblocking.h"
#include "hal/network/jh_network_backend.h"
#include "hal/network/jh_network_runtime.h"

#include <string.h>

hal_status_t
hal_net_get_capabilities_ex(hal_net_capabilities_t *out_capabilities) {
  if (out_capabilities == nullptr) {
    return HAL_EINVAL;
  }
  *out_capabilities = 0u;
  const hal_status_t hardware_status = jh_network_require_hardware();
  if (hardware_status != HAL_OK) {
    return hardware_status;
  }
  const jh_network_capabilities_t caps =
      jh_network_backend_selected()->capabilities;
  hal_net_capabilities_t public_caps = 0u;
  if ((caps & JH_NET_CAP_IPV4) != 0u) {
    public_caps |= HAL_NET_CAP_IPV4;
  }
  if ((caps & JH_NET_CAP_IPV6) != 0u) {
    public_caps |= HAL_NET_CAP_IPV6;
  }
  if ((public_caps & (HAL_NET_CAP_IPV4 | HAL_NET_CAP_IPV6)) ==
      (HAL_NET_CAP_IPV4 | HAL_NET_CAP_IPV6)) {
    public_caps |= HAL_NET_CAP_DUAL_STACK;
  }
  *out_capabilities = public_caps;
  return HAL_OK;
}

hal_net_capabilities_t hal_net_get_capabilities(void) {
  hal_net_capabilities_t capabilities = 0u;
  (void)hal_net_get_capabilities_ex(&capabilities);
  return capabilities;
}

hal_status_t hal_net_service(void) {
  const hal_status_t runtime_status = jh_network_require_ready();
  if (runtime_status != HAL_OK) {
    return runtime_status;
  }
  const jh_network_backend_descriptor_t *backend =
      jh_network_backend_selected();
  const hal_status_t validation = jh_network_backend_validate(backend, 0u);
  if (validation != HAL_OK) {
    return validation;
  }
  return backend->service->service();
}

static hal_status_t store_literal(const hal_net_endpoint_t *literal,
                                  hal_net_endpoint_t *results, size_t capacity,
                                  size_t *out_count) {
  *out_count = 1u;
  if (capacity < 1u) {
    return HAL_EOVERFLOW;
  }
  results[0] = *literal;
  return HAL_OK;
}

/* Answer an address literal. HAL_EAGAIN: a name, the resolver has to look it
 * up. */
static hal_status_t resolve_literal(const char *host_or_ip,
                                    hal_net_family_t family_hint,
                                    hal_net_endpoint_t *results,
                                    size_t capacity, size_t *out_count) {
  hal_net_endpoint_t literal = {};
  if (jh_net_parse_ipv4_literal(host_or_ip, literal.addr)) {
    if (family_hint == HAL_NET_AF_INET6) {
      return HAL_EUNSUPPORTED;
    }
    literal.family = HAL_NET_AF_INET;
    literal.addr_len = HAL_NET_IPV4_ADDR_LEN;
    return store_literal(&literal, results, capacity, out_count);
  }
  if (strchr(host_or_ip, ':') == nullptr) {
    return HAL_EAGAIN;
  }
#if defined(HAL_NETWORK_BACKEND_ESP_IDF) || defined(HAL_NETWORK_BACKEND_HOST)
  literal = {};
  if (!jh_net_parse_ipv6_literal(host_or_ip, literal.addr, &literal.scope_id,
                                 true)) {
    return HAL_EINVAL;
  }
  if (family_hint == HAL_NET_AF_INET ||
      (jh_network_backend_selected()->capabilities & JH_NET_CAP_IPV6) == 0u) {
    return HAL_EUNSUPPORTED;
  }
  literal.family = HAL_NET_AF_INET6;
  literal.addr_len = HAL_NET_IPV6_ADDR_LEN;
  return store_literal(&literal, results, capacity, out_count);
#else
  return HAL_EUNSUPPORTED;
#endif
}

static hal_status_t resolver_ops(const jh_network_resolver_ops_t **out_ops) {
  const hal_status_t runtime_status = jh_network_require_ready();
  if (runtime_status != HAL_OK) {
    return runtime_status;
  }
  const jh_network_backend_descriptor_t *backend =
      jh_network_backend_selected();
  const hal_status_t validation =
      jh_network_backend_validate(backend, JH_NET_CAP_DNS);
  if (validation == HAL_OK) {
    *out_ops = backend->resolver;
  }
  return validation;
}

/* Everything a lookup does before it asks the resolver. Sets @p out_ops only
 * for a name that the resolver has to look up; otherwise the returned status
 * ends the lookup. */
static hal_status_t resolve_prepare(const char *host_or_ip,
                                    hal_net_family_t family_hint,
                                    hal_net_endpoint_t *results,
                                    size_t capacity, size_t *out_count,
                                    const jh_network_resolver_ops_t **out_ops) {
  if (out_count != nullptr) {
    *out_count = 0u;
  }
  if (host_or_ip == nullptr || host_or_ip[0] == '\0' || out_count == nullptr ||
      (capacity > 0u && results == nullptr)) {
    return HAL_EINVAL;
  }
  if (family_hint != HAL_NET_AF_UNSPEC && family_hint != HAL_NET_AF_INET &&
      family_hint != HAL_NET_AF_INET6) {
    return HAL_EINVAL;
  }
  const hal_status_t status =
      resolve_literal(host_or_ip, family_hint, results, capacity, out_count);
  return status == HAL_EAGAIN ? resolver_ops(out_ops) : status;
}

hal_status_t hal_net_resolve_ex(const char *host_or_ip,
                                hal_net_family_t family_hint,
                                hal_net_endpoint_t *results, size_t capacity,
                                size_t *out_count) {
  const jh_network_resolver_ops_t *ops = nullptr;
  const hal_status_t status = resolve_prepare(host_or_ip, family_hint, results,
                                              capacity, out_count, &ops);
  return ops != nullptr ? ops->resolve(host_or_ip, family_hint, results,
                                       capacity, out_count)
                        : status;
}

hal_status_t jh_net_resolve_start(const char *host_or_ip,
                                  hal_net_family_t family_hint,
                                  hal_net_endpoint_t *results, size_t capacity,
                                  size_t *out_count, void **out_request) {
  if (out_request == nullptr) {
    return HAL_EINVAL;
  }
  *out_request = nullptr;
  const jh_network_resolver_ops_t *ops = nullptr;
  const hal_status_t status = resolve_prepare(host_or_ip, family_hint, results,
                                              capacity, out_count, &ops);
  if (ops == nullptr) {
    return status;
  }
  const hal_status_t started = ops->resolve_start(
      host_or_ip, family_hint, results, capacity, out_count, out_request);
  /* A pending lookup without a request could never be polled or given up. */
  return started == HAL_EAGAIN && *out_request == nullptr ? HAL_EIO : started;
}

void jh_net_resolve_cancel(void *request) {
  /* No readiness check: a lookup must be given up also after the network
   * went away, or its request would stay taken. */
  const jh_network_backend_descriptor_t *backend =
      jh_network_backend_selected();
  if (request != nullptr && backend != nullptr &&
      backend->resolver != nullptr &&
      backend->resolver->resolve_cancel != nullptr) {
    backend->resolver->resolve_cancel(request);
  }
}

hal_status_t jh_net_resolve_poll(void *request, hal_net_endpoint_t *results,
                                 size_t capacity, size_t *out_count) {
  if (out_count != nullptr) {
    *out_count = 0u;
  }
  const jh_network_resolver_ops_t *ops = nullptr;
  const hal_status_t status = request == nullptr || out_count == nullptr ||
                                      (capacity > 0u && results == nullptr)
                                  ? HAL_EINVAL
                                  : resolver_ops(&ops);
  if (status != HAL_OK) {
    /* Every status but HAL_EAGAIN ends the lookup. */
    jh_net_resolve_cancel(request);
    return status;
  }
  return ops->resolve_poll(request, results, capacity, out_count);
}

hal_status_t hal_net_resolve_ipv4_ex(const char *host_or_ip,
                                     uint8_t out_addr[HAL_NET_IPV4_ADDR_LEN]) {
  if (out_addr == nullptr) {
    return HAL_EINVAL;
  }
  memset(out_addr, 0, HAL_NET_IPV4_ADDR_LEN);
  hal_net_endpoint_t results[JH_NET_RESOLVE_MAX_RESULTS] = {};
  size_t count = 0u;
  const hal_status_t status = hal_net_resolve_ex(
      host_or_ip, HAL_NET_AF_INET, results, COUNTOF(results), &count);
  if (status == HAL_OK && count > 0u) {
    memcpy(out_addr, results[0].addr, HAL_NET_IPV4_ADDR_LEN);
  }
  return status;
}

bool hal_net_resolve_ipv4(const char *host_or_ip,
                          uint8_t out_addr[HAL_NET_IPV4_ADDR_LEN]) {
  return hal_status_to_bool(hal_net_resolve_ipv4_ex(host_or_ip, out_addr));
}

#endif
