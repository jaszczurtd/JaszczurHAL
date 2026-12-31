#pragma once

/**
 * @file jh_native_sockets.h
 * @brief TCP/UDP backend operations over the sockets of jhbase.
 *
 * The ESP-IDF backend (lwIP sockets) and the host backend (POSIX sockets or
 * Winsock) publish these operations in their network backend descriptor. The
 * module gives jb/socket.h one static pool with the lock and clock of the HAL.
 */

#include "hal/core/hal_config.h"

#if defined(HAL_ENABLE_NETWORK_CORE) &&                                        \
    (defined(HAL_NETWORK_BACKEND_ESP_IDF) ||                                   \
     defined(HAL_NETWORK_BACKEND_HOST))

#include "hal/network/jh_network_backend.h"

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Readiness check called before a socket is opened, bound, connected or
 *        accepted.
 *
 * Defined by the backend that links the module. The ESP-IDF backend requires
 * a started station; the host backend starts Winsock on first use.
 * @return HAL_OK when sockets may be created, otherwise the reason.
 */
hal_status_t jh_native_sockets_require_ready(void);

/** @brief Prepare the socket pool; HAL_ENOMEM without memory for its lock. */
hal_status_t jh_native_sockets_initialize(void);

/**
 * @brief End every open socket, used when the network underlay stops.
 *
 * Calls that wait return HAL_ECANCELED. The handles held by callers stay
 * allocated until closed, but every operation on them fails.
 */
hal_status_t jh_native_sockets_shutdown_all(void);

#if defined(HAL_ENABLE_TCP)
/** @brief TCP client and listener operations of the shared socket pool. */
const jh_network_tcp_ops_t *jh_native_sockets_tcp_ops(void);
#if defined(HAL_NETWORK_BACKEND_HOST)
/**
 * @brief Read the local port of a bound host TCP listener.
 * @param listener Backend token of the listener.
 * @param out_port Bound port in host byte order.
 * @return HAL_OK, HAL_EINVAL for a token without a bound socket, or the
 *         status of the failed getsockname().
 */
hal_status_t jh_native_sockets_tcp_listener_port(void *listener,
                                                 uint16_t *out_port);
#endif
#endif

#if defined(HAL_ENABLE_UDP)
/** @brief UDP datagram operations of the shared socket pool. */
const jh_network_udp_ops_t *jh_native_sockets_udp_ops(void);
#if defined(HAL_NETWORK_BACKEND_HOST)
/**
 * @brief Allow or disallow IPv4 broadcasts from a bound host UDP socket.
 * @param socket Backend token of the UDP socket.
 * @param enabled true sets SO_BROADCAST, false clears it.
 * @return HAL_OK, HAL_EINVAL for a token without a bound socket,
 *         HAL_EUNSUPPORTED for an IPv6 socket, or the status of the failed
 *         setsockopt().
 */
hal_status_t jh_native_sockets_udp_set_broadcast(void *socket, bool enabled);
#endif
#endif

#if defined(HAL_NETWORK_BACKEND_HOST)
/**
 * @brief Resolve @p hostname through getaddrinfo() of the host and wait for
 *        the answer.
 *
 * Results carry port 0 and hold each address once, also when the host database
 * lists it several times (duplicate hosts entries, one record per socket type).
 * @param out_count Number of distinct IPv4/IPv6 addresses found, also on
 *        HAL_EOVERFLOW, where nothing is written to @p results.
 * @return HAL_OK, HAL_EOVERFLOW, HAL_ENOENT for an unknown name, HAL_EAGAIN
 *         for a temporary resolver failure, HAL_ENOMEM, HAL_EUNSUPPORTED,
 *         HAL_EINVAL, HAL_EIO or the status of
 *         jh_native_sockets_require_ready().
 */
hal_status_t jh_native_sockets_resolve_lookup(const char *hostname,
                                              hal_net_family_t family_hint,
                                              hal_net_endpoint_t *results,
                                              size_t capacity,
                                              size_t *out_count);
#endif

#ifdef __cplusplus
}
#endif

#endif
