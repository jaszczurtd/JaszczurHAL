#pragma once

/**
 * @file jh_net_nonblocking.h
 * @brief Hostname lookup and TCP connection in bounded steps.
 *
 * Internal counterpart of hal_net_resolve_ex() and
 * hal_tcp_socket_connect_ex() for callers that cannot wait: every function
 * returns after one bounded step and the caller repeats the poll. The
 * selected network backend supplies the steps; the mock implements them
 * itself.
 */

#include "hal/core/hal_layout_check.h"

#include "hal/core/hal_config.h"
#include "hal/core/hal_status.h"
#include "hal/network/hal_net.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Most addresses, IPv4 and IPv6 together, that a lookup in steps, hal_tls and
 * hal_net_resolve_ipv4_ex() take for one name. */
#if defined(HAL_NETWORK_BACKEND_HOST)
#define JH_NET_RESOLVE_MAX_RESULTS 16u
#else
#define JH_NET_RESOLVE_MAX_RESULTS 8u
#endif

/**
 * @brief Start a lookup of @p host_or_ip.
 *
 * Arguments follow hal_net_resolve_ex(). Address literals and answers the
 * backend already holds complete at once.
 *
 * @param out_request Set to the pending request on HAL_EAGAIN, otherwise to
 *        NULL.
 * @return HAL_OK when @p results and @p out_count are filled, HAL_EAGAIN when
 *         the lookup is pending, HAL_EBUSY or, from lwIP, HAL_ENOMEM when no
 *         further lookup fits, or the error of hal_net_resolve_ex().
 */
hal_status_t jh_net_resolve_start(const char *host_or_ip,
                                  hal_net_family_t family_hint,
                                  hal_net_endpoint_t *results, size_t capacity,
                                  size_t *out_count, void **out_request);

/**
 * @brief Advance a pending lookup by one step.
 *
 * @return HAL_EAGAIN while the lookup is pending. Every other status ends the
 *         lookup and releases @p request: HAL_OK with the results, or the
 *         error of hal_net_resolve_ex().
 */
hal_status_t jh_net_resolve_poll(void *request, hal_net_endpoint_t *results,
                                 size_t capacity, size_t *out_count);

/** @brief Give up a pending lookup; NULL is ignored. */
void jh_net_resolve_cancel(void *request);

#ifdef HAL_ENABLE_TCP
#include "hal/network/hal_tcp.h"

/**
 * @brief Start connecting @p socket to @p remote.
 *
 * Closing the socket gives up an attempt in progress. One task owns the socket
 * until the attempt ends: a poll reports whatever attempt the socket holds.
 *
 * @return HAL_OK when connected, HAL_EAGAIN while in progress, or the error of
 *         hal_tcp_socket_connect_ex() without its timeout.
 */
hal_status_t jh_tcp_socket_connect_start(hal_tcp_socket_t socket,
                                         const hal_net_endpoint_t *remote);

/**
 * @brief Advance a connection in progress by one step.
 * @return HAL_OK when connected, HAL_EAGAIN while in progress, or the reason
 *         of the failure. The caller owns the time limit.
 */
hal_status_t jh_tcp_socket_connect_poll(hal_tcp_socket_t socket);
#endif

#ifdef __cplusplus
}
#endif
