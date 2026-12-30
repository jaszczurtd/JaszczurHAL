#ifndef JH_TESTS_LWIP_ESP_IDF_HOOKS_H
#define JH_TESTS_LWIP_ESP_IDF_HOOKS_H

#include <lwip/dns.h>

#ifdef __cplusplus
extern "C" {
#endif

/* LWIP_HOOK_DNS_EXTERNAL_RESOLVE: 1 when it takes the lookup over. */
int jh_test_external_resolve(const char *name, ip_addr_t *address,
                             dns_found_callback found, void *argument,
                             u8_t address_type, err_t *status);

#ifdef __cplusplus
}
#endif

#endif
