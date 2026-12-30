#pragma once

#include "arch.h"
#include "err.h"
#include "ip_addr.h"
#include "opt.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The fake follows the lwIP of ESP-IDF: the call and the callback hand over up
 * to this many addresses. The callback gets the array of the DNS table without
 * the number of addresses in it; those of an earlier name follow them.
 * Upstream lwIP has no such option and returns one address. */
#define DNS_MAX_HOST_IP 3

#define LWIP_DNS_SECURE_RAND_SRC_PORT 4
#define LWIP_DNS_SECURE LWIP_DNS_SECURE_RAND_SRC_PORT

typedef void (*dns_found_callback)(const char *name, const ip_addr_t *ipaddr,
                                   void *callback_arg);

err_t dns_gethostbyname(const char *hostname, ip_addr_t *addr,
                        dns_found_callback found, void *callback_arg);

#ifdef __cplusplus
}
#endif
