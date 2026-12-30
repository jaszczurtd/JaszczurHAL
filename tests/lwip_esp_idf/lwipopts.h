#ifndef JH_TESTS_LWIP_ESP_IDF_LWIPOPTS_H
#define JH_TESTS_LWIP_ESP_IDF_LWIPOPTS_H

/* The DNS client of ESP-IDF on the host. What shapes its table follows
 * components/lwip/port/include/lwipopts.h of the SDK; three addresses per name
 * stand for a CONFIG_LWIP_DNS_MAX_HOST_IP above 1. */
#define ESP_LWIP 1
#define ESP_DNS 1
#define LWIP_DNS 1
#define DNS_MAX_HOST_IP 3
#define DNS_MAX_SERVERS 3
#define LWIP_IPV4 1
#define LWIP_IPV6 1
#define LWIP_HOOK_FILENAME "lwip_hooks.h"
#define LWIP_HOOK_DNS_EXTERNAL_RESOLVE jh_test_external_resolve

#define NO_SYS 1
#define SYS_LIGHTWEIGHT_PROT 0
#define MEM_ALIGNMENT 8
#define MEM_LIBC_MALLOC 1
#define MEMP_MEM_MALLOC 1
#define LWIP_UDP 1
#define LWIP_TCP 0
#define LWIP_RAW 0
#define LWIP_ICMP 0
#define LWIP_ICMP6 0
#define LWIP_IPV6_MLD 0
#define LWIP_IPV6_REASS 0
#define LWIP_IPV6_FRAG 0
#define IP_REASSEMBLY 0
#define IP_FRAG 0
#define LWIP_ARP 0
#define LWIP_ETHERNET 0
#define LWIP_NETCONN 0
#define LWIP_SOCKET 0
#define LWIP_STATS 0

#endif
