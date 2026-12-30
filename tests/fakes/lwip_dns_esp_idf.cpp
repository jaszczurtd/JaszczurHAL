/* Runs dns.c of ESP-IDF. The network is in memory: its queries wait here until
 * the test answers them, and no other part of lwIP takes part. */
#include "lwip_dns_client.h"

#include "hal/core/jh_endian.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <lwip/dns.h>
#include <lwip/ip4.h>
#include <lwip/ip6.h>
#include <lwip/pbuf.h>
#include <lwip/prot/dns.h>
#include <lwip/udp.h>
#include <vector>

#include "lwip_hooks.h"

namespace {

struct Query {
  udp_pcb *pcb;
  std::vector<uint8_t> packet;
};

struct External {
  dns_found_callback found;
  void *argument;
};

std::vector<Query> queries;
std::vector<External> external_lookups;
bool refused = false;
bool external = false;

ip_addr_t server_address(void) {
  ip_addr_t address = {};
  IP_ADDR4(&address, 192u, 0u, 2u, 53u);
  return address;
}

void append_answer(std::vector<uint8_t> *packet, const ip4_addr_t *address,
                   uint32_t ttl_s) {
  /* The name of the question at offset 12, type A, class IN, 4 bytes. */
  uint8_t record[] = {0xc0u, SIZEOF_DNS_HDR,
                      0u,    DNS_RRTYPE_A,
                      0u,    DNS_RRCLASS_IN,
                      0u,    0u,
                      0u,    0u,
                      0u,    4u};
  jh_store_be32(&record[6], ttl_s);
  packet->insert(packet->end(), std::begin(record), std::end(record));
  for (const uint8_t byte : {ip4_addr1(address), ip4_addr2(address),
                             ip4_addr3(address), ip4_addr4(address)}) {
    packet->push_back(byte);
  }
}

void deliver(const Query &query) {
  const ip_addr_t server = server_address();
  const u16_t length = static_cast<u16_t>(query.packet.size());
  pbuf *packet = pbuf_alloc(PBUF_RAW, length, PBUF_RAM);
  if (packet == nullptr ||
      pbuf_take(packet, query.packet.data(), length) != ERR_OK) {
    abort();
  }
  query.pcb->recv(query.pcb->recv_arg, query.pcb, packet, &server,
                  DNS_SERVER_PORT);
}

void answer_from_outside(const ip4_addr_t *addresses, size_t count) {
  const External lookup = external_lookups.front();
  external_lookups.erase(external_lookups.begin());
  std::vector<ip_addr_t> outside(count);
  for (size_t index = 0u; index < count; ++index) {
    ip_addr_copy_from_ip4(outside[index], addresses[index]);
  }
  lookup.found("", count > 0u ? outside.data() : nullptr, lookup.argument);
}

} // namespace

extern "C" {

/* The part of UDP that the client uses. */
udp_pcb *udp_new_ip_type(u8_t) { return refused ? nullptr : new udp_pcb{}; }

err_t udp_bind(udp_pcb *, const ip_addr_t *, u16_t) { return ERR_OK; }

void udp_recv(udp_pcb *pcb, udp_recv_fn receive, void *argument) {
  pcb->recv = receive;
  pcb->recv_arg = argument;
}

err_t udp_sendto(udp_pcb *pcb, pbuf *packet, const ip_addr_t *, u16_t) {
  std::vector<uint8_t> bytes(packet->tot_len);
  pbuf_copy_partial(packet, bytes.data(), packet->tot_len, 0u);
  queries.push_back({pcb, bytes});
  return ERR_OK;
}

void udp_remove(udp_pcb *pcb) { delete pcb; }

/* An address text can name an interface, and ip.c hands packets over; neither
 * happens here. */
netif *netif_find(const char *) { return nullptr; }
err_t ip4_input(pbuf *, netif *) { abort(); }
err_t ip6_input(pbuf *, netif *) { abort(); }

int jh_test_external_resolve(const char *, ip_addr_t *,
                             dns_found_callback found, void *argument, u8_t,
                             err_t *status) {
  if (!external) {
    return 0;
  }
  external_lookups.push_back({found, argument});
  *status = ERR_INPROGRESS;
  return 1;
}

} // extern "C"

void lwip_dns_client_reset(void) {
  while (lwip_dns_client_pending_count() > 0u) {
    lwip_dns_client_answer(nullptr, nullptr, 0u);
  }
  dns_clear_cache();
  const ip_addr_t server = server_address();
  dns_setserver(0u, &server);
  refused = false;
  external = false;
}

void lwip_dns_client_refuse(bool refuse) { refused = refuse; }

void lwip_dns_client_use_external_resolver(bool use) { external = use; }

size_t lwip_dns_client_pending_count(void) {
  return queries.size() + external_lookups.size();
}

void lwip_dns_client_answer(const ip4_addr_t *addresses, const uint32_t *ttl_s,
                            size_t count) {
  if (!external_lookups.empty()) {
    answer_from_outside(addresses, count);
    return;
  }
  if (queries.empty()) {
    return;
  }
  Query query = queries.front();
  queries.erase(queries.begin());
  query.packet[offsetof(dns_hdr, flags1)] |= DNS_FLAG1_RESPONSE;
  if (count == 0u) {
    query.packet[offsetof(dns_hdr, flags2)] |= DNS_FLAG2_ERR_NAME;
  }
  jh_store_be16(&query.packet[offsetof(dns_hdr, numanswers)],
                static_cast<uint16_t>(count));
  for (size_t index = 0u; index < count; ++index) {
    append_answer(&query.packet, &addresses[index],
                  ttl_s != nullptr ? ttl_s[index] : 60u);
  }
  deliver(query);
}

void lwip_dns_client_second(void) { dns_tmr(); }
