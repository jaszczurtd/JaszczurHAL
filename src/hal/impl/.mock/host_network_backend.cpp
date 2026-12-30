#include "hal/core/hal_target.h"

#if HAL_TARGET_IS_MOCK
#include "hal/core/hal_config.h"

#if defined(HAL_ENABLE_NETWORK_CORE) && defined(HAL_NETWORK_BACKEND_HOST)

#include "hal/core/hal_array.h"
#include "hal/core/hal_mutex_once.h"
#include "hal/network/jh_net_nonblocking.h"
#include "hal/network/jh_network_backend.h"
#include "hal/network/native_sockets/jh_native_socket_platform.h"
#include "hal/network/native_sockets/jh_native_sockets.h"
#include "hal/system/hal_sync.h"

#include "jb/thread.h"

#include <stdint.h>
#include <string.h>

/* Host programs reach the network through the operating system: there is no
 * link to control, so the descriptor offers no WiFi operations and the
 * hal_wifi facade reports HAL_EUNSUPPORTED. */

namespace {

#if defined(JH_NATIVE_SOCKETS_WINSOCK)
hal_mutex_t s_winsock_mutex;
bool s_winsock_started = false;

hal_status_t start_winsock(void) {
  if (jh_hal_mutex_create_once(&s_winsock_mutex) == nullptr) {
    return HAL_ENOMEM;
  }
  hal_mutex_lock(s_winsock_mutex);
  hal_status_t status = HAL_OK;
  if (!s_winsock_started) {
    // Started once for the process lifetime; Windows releases it at exit.
    WSADATA data = {};
    status = WSAStartup(MAKEWORD(2, 2), &data) == 0 ? HAL_OK : HAL_EIO;
    s_winsock_started = status == HAL_OK;
  }
  hal_mutex_unlock(s_winsock_mutex);
  return status;
}
#endif

hal_status_t service_initialize(void) {
  const hal_status_t ready = jh_native_sockets_require_ready();
  return ready == HAL_OK ? jh_native_sockets_initialize() : ready;
}

hal_status_t service_deinitialize(void) {
  return jh_native_sockets_shutdown_all();
}

hal_status_t service_service(void) { return HAL_OK; }

hal_status_t resolver_resolve(const char *hostname,
                              hal_net_family_t family_hint,
                              hal_net_endpoint_t *results, size_t capacity,
                              size_t *out_count) {
  const hal_status_t argument_status = jh_native_sockets_resolve_validate(
      hostname, family_hint, results, capacity, out_count);
  if (argument_status != HAL_OK) {
    return argument_status;
  }
  const hal_status_t ready = jh_native_sockets_require_ready();
  return ready == HAL_OK
             ? jh_native_sockets_resolve_lookup(hostname, family_hint, results,
                                                capacity, out_count)
             : ready;
}

/* Lookups that do not wait. getaddrinfo() returns only with the answer, so a
 * started lookup calls it on a thread of its own and keeps the answer in its
 * place until a poll takes it. */
constexpr size_t kLookupCount = 4u;
/* A DNS name has at most 253 characters. */
constexpr size_t kLookupNameSize = 256u;

enum class LookupState : uint8_t {
  kFree,
  kRunning,
  kDone,
  /* The caller gave up, but getaddrinfo() cannot be interrupted: the place is
   * free again once the thread ends. */
  kAbandoned,
};

struct HostLookup {
  LookupState state;
  hal_net_family_t family;
  hal_status_t status;
  size_t count;
  char hostname[kLookupNameSize];
  hal_net_endpoint_t addresses[JH_NET_RESOLVE_MAX_RESULTS];
};

hal_mutex_t s_lookup_mutex;
HostLookup s_lookups[kLookupCount];

bool lookup_lock(void) {
  if (jh_hal_mutex_try_create_once(&s_lookup_mutex) == nullptr) {
    return false;
  }
  hal_mutex_lock(s_lookup_mutex);
  return true;
}

HostLookup *lookup_from_request(const void *request) {
  for (HostLookup &candidate : s_lookups) {
    if (request == &candidate) {
      return &candidate;
    }
  }
  return nullptr;
}

/* Until the state leaves kRunning and kAbandoned, only this thread touches
 * the answer of the lookup. */
void lookup_worker(void *context) {
  auto *lookup = static_cast<HostLookup *>(context);
  size_t count = 0u;
  const hal_status_t status = jh_native_sockets_resolve_lookup(
      lookup->hostname, lookup->family, lookup->addresses,
      COUNTOF(lookup->addresses), &count);
  hal_mutex_lock(s_lookup_mutex);
  lookup->status = status;
  lookup->count = count;
  lookup->state = lookup->state == LookupState::kAbandoned ? LookupState::kFree
                                                           : LookupState::kDone;
  hal_mutex_unlock(s_lookup_mutex);
}

hal_status_t lookup_claim(const char *hostname, hal_net_family_t family_hint,
                          HostLookup **out_lookup) {
  const size_t length = strlen(hostname);
  if (length >= kLookupNameSize) {
    return HAL_ENOENT;
  }
  if (!lookup_lock()) {
    return HAL_ENOMEM;
  }
  hal_status_t status = HAL_EBUSY;
  for (HostLookup &candidate : s_lookups) {
    if (candidate.state == LookupState::kFree) {
      candidate.state = LookupState::kRunning;
      candidate.family = family_hint;
      memcpy(candidate.hostname, hostname, length + 1u);
      *out_lookup = &candidate;
      status = HAL_OK;
      break;
    }
  }
  hal_mutex_unlock(s_lookup_mutex);
  return status;
}

/* Hand the answer of a finished lookup over and free its place. */
hal_status_t lookup_take_locked(HostLookup *lookup, hal_net_endpoint_t *results,
                                size_t capacity, size_t *out_count) {
  lookup->state = LookupState::kFree;
  *out_count = lookup->count;
  if (lookup->status != HAL_OK) {
    /* HAL_EAGAIN from a poll means a pending request. */
    return lookup->status == HAL_EAGAIN ? HAL_EIO : lookup->status;
  }
  if (lookup->count > capacity) {
    return HAL_EOVERFLOW;
  }
  for (size_t index = 0u; index < lookup->count; ++index) {
    results[index] = lookup->addresses[index];
  }
  return HAL_OK;
}

void resolver_resolve_cancel(void *request) {
  HostLookup *lookup = lookup_from_request(request);
  if (lookup == nullptr || !lookup_lock()) {
    return;
  }
  if (lookup->state == LookupState::kRunning) {
    lookup->state = LookupState::kAbandoned;
  } else if (lookup->state == LookupState::kDone) {
    lookup->state = LookupState::kFree;
  }
  hal_mutex_unlock(s_lookup_mutex);
}

hal_status_t resolver_resolve_start(const char *hostname,
                                    hal_net_family_t family_hint,
                                    hal_net_endpoint_t *results,
                                    size_t capacity, size_t *out_count,
                                    void **out_request) {
  if (out_request == nullptr) {
    return HAL_EINVAL;
  }
  *out_request = nullptr;
  hal_status_t status = jh_native_sockets_resolve_validate(
      hostname, family_hint, results, capacity, out_count);
  if (status == HAL_OK) {
    status = jh_native_sockets_require_ready();
  }
  HostLookup *lookup = nullptr;
  if (status == HAL_OK) {
    status = lookup_claim(hostname, family_hint, &lookup);
  }
  if (status != HAL_OK) {
    return status;
  }
  jb_thread_t thread;
  status = jb_thread_start(&thread, lookup_worker, lookup);
  if (status != HAL_OK) {
    hal_mutex_lock(s_lookup_mutex);
    lookup->state = LookupState::kFree;
    hal_mutex_unlock(s_lookup_mutex);
    /* HAL_EAGAIN from a start means a pending request. */
    return status == HAL_EAGAIN ? HAL_EBUSY : status;
  }
  jb_thread_detach(&thread);
  *out_request = lookup;
  return HAL_EAGAIN;
}

hal_status_t resolver_resolve_poll(void *request, hal_net_endpoint_t *results,
                                   size_t capacity, size_t *out_count) {
  if (out_count != nullptr) {
    *out_count = 0u;
  }
  HostLookup *lookup = lookup_from_request(request);
  if (lookup == nullptr) {
    return HAL_EINVAL;
  }
  if (out_count == nullptr || (capacity > 0u && results == nullptr)) {
    /* Every status but HAL_EAGAIN ends the lookup. */
    resolver_resolve_cancel(request);
    return HAL_EINVAL;
  }
  if (!lookup_lock()) {
    return HAL_ENOMEM;
  }
  hal_status_t status = HAL_EINVAL;
  if (lookup->state == LookupState::kRunning) {
    status = HAL_EAGAIN;
  } else if (lookup->state == LookupState::kDone) {
    status = lookup_take_locked(lookup, results, capacity, out_count);
  }
  hal_mutex_unlock(s_lookup_mutex);
  return status;
}

const jh_network_service_ops_t s_service_ops = {
    service_initialize, service_deinitialize, service_service, nullptr, nullptr,
};

const jh_network_resolver_ops_t s_resolver_ops = {
    resolver_resolve,
    resolver_resolve_start,
    resolver_resolve_poll,
    resolver_resolve_cancel,
};

} // namespace

extern "C" hal_status_t jh_native_sockets_require_ready(void) {
#if defined(JH_NATIVE_SOCKETS_WINSOCK)
  return start_winsock();
#else
  return HAL_OK;
#endif
}

extern "C" const jh_network_backend_descriptor_t *
jh_network_backend_selected(void) {
  static const jh_network_backend_descriptor_t backend = {
      JH_NETWORK_BACKEND_ABI_VERSION,
      "host-sockets",
      JH_NET_CAP_DNS |
#if defined(HAL_ENABLE_TCP)
          JH_NET_CAP_TCP_CLIENT | JH_NET_CAP_TCP_LISTENER |
#endif
#if defined(HAL_ENABLE_UDP)
          JH_NET_CAP_UDP |
#endif
          JH_NET_CAP_IPV4 | JH_NET_CAP_IPV6,
      JH_NETWORK_EXECUTION_POLL,
      &s_service_ops,
      nullptr,
      &s_resolver_ops,
#if defined(HAL_ENABLE_TCP)
      jh_native_sockets_tcp_ops(),
#else
      nullptr,
#endif
#if defined(HAL_ENABLE_UDP)
      jh_native_sockets_udp_ops(),
#else
      nullptr,
#endif
  };
  return &backend;
}

#endif // HAL_ENABLE_NETWORK_CORE && HAL_NETWORK_BACKEND_HOST
#endif // HAL_TARGET_IS_MOCK
