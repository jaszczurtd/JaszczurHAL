#pragma once

#include "err.h"
#include "ip_addr.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The fake follows the lwIP of ESP-IDF: a lookup fills an array of this many
 * addresses, in the call and in the callback, and leaves the unused ones
 * zero. Upstream lwIP has no such option and returns one address. */
#define DNS_MAX_HOST_IP 3

typedef void (*dns_found_callback)(const char *name, const ip_addr_t *ipaddr,
                                   void *callback_arg);

err_t dns_gethostbyname(const char *hostname, ip_addr_t *addr,
                        dns_found_callback found, void *callback_arg);

#ifdef __cplusplus
}
#endif
