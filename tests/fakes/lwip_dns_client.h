#pragma once

#include <lwip/ip4_addr.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Drives the DNS client below jh_lwip_dns.h. lwip_dns_fake.cpp is such a client
 * by itself, lwip_dns_esp_idf.cpp runs the one of ESP-IDF, so the same tests
 * tell whether the fake and the HAL still match the SDK. */

/* Forget every answer and end the lookups that still wait. */
void lwip_dns_client_reset(void);

/* Refuse new lookups with ERR_MEM. */
void lwip_dns_client_refuse(bool refuse);

/* Hand new lookups to an external resolver, LWIP_HOOK_DNS_EXTERNAL_RESOLVE of
 * ESP-IDF. Its answers are not in the DNS table. */
void lwip_dns_client_use_external_resolver(bool use);

/* Lookups that wait for an answer. */
size_t lwip_dns_client_pending_count(void);

/* Answer the oldest of them. ttl_s holds the time to live of each address,
 * NULL gives all of them a minute. A count of 0 reports an unknown name. */
void lwip_dns_client_answer(const ip4_addr_t *addresses, const uint32_t *ttl_s,
                            size_t count);

/* One second passes. */
void lwip_dns_client_second(void);
