#include "lwip_dns_client.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <lwip/dns.h>
#include <vector>

namespace {

/* The layout of struct dns_table_entry in dns.c of ESP-IDF, on which the
 * lookups of the HAL rely. */
struct dns_table_entry {
  u32_t ttl[DNS_MAX_HOST_IP];
  ip_addr_t ipaddr[DNS_MAX_HOST_IP];
  u8_t ipaddr_cnt;
  u16_t txid;
  u8_t state;
  u8_t server_idx;
  u8_t tmr;
  u8_t retries;
  u8_t seqno;
  u8_t pcb_idx;
  char name[256];
};
enum : u8_t { DNS_STATE_UNUSED, DNS_STATE_ASKING, DNS_STATE_DONE };

struct Lookup {
  dns_table_entry *entry; /* nullptr: the external resolver has it */
  dns_found_callback found;
  void *argument;
};

dns_table_entry dns_table[4] = {};
u8_t dns_seqno = 0u;
std::vector<Lookup> pending;
bool refused = false;
bool external = false;

/* A free entry, or the one with the oldest answer. The addresses of its
 * earlier name stay in it. */
dns_table_entry *take_entry(const char *hostname) {
  dns_table_entry *taken = nullptr;
  for (dns_table_entry &entry : dns_table) {
    if (entry.state == DNS_STATE_UNUSED) {
      taken = &entry;
      break;
    }
    if (entry.state == DNS_STATE_DONE &&
        (taken == nullptr ||
         (u8_t)(dns_seqno - entry.seqno) > (u8_t)(dns_seqno - taken->seqno))) {
      taken = &entry;
    }
  }
  if (taken != nullptr) {
    taken->state = DNS_STATE_ASKING;
    taken->seqno = dns_seqno++;
    taken->ipaddr_cnt = 0u;
    snprintf(taken->name, sizeof(taken->name), "%s", hostname);
  }
  return taken;
}

/* An address whose time has ended keeps its place, but the count goes down, so
 * a cached answer loses one from the end as well. */
void drop_expired(dns_table_entry *entry, u32_t elapsed_s) {
  const u8_t count = entry->ipaddr_cnt;
  for (u8_t index = 0u; index < count; ++index) {
    entry->ttl[index] -= std::min(entry->ttl[index], elapsed_s);
    if (entry->ttl[index] == 0u) {
      entry->ipaddr[index] = {};
      --entry->ipaddr_cnt;
    }
  }
  if (entry->ipaddr_cnt == 0u) {
    entry->state = DNS_STATE_UNUSED;
  }
}

void answer_from_outside(const Lookup &lookup, const ip4_addr_t *addresses,
                         size_t count) {
  /* On the heap, so that a read behind the addresses shows up. */
  std::vector<ip_addr_t> outside(count);
  for (size_t index = 0u; index < count; ++index) {
    ip_addr_copy_from_ip4(outside[index], addresses[index]);
  }
  lookup.found("", count > 0u ? outside.data() : nullptr, lookup.argument);
}

} // namespace

err_t dns_gethostbyname(const char *hostname, ip_addr_t *address,
                        dns_found_callback found, void *argument) {
  if (external) {
    pending.push_back({nullptr, found, argument});
    return ERR_INPROGRESS;
  }
  for (const dns_table_entry &entry : dns_table) {
    if (entry.state == DNS_STATE_DONE && strcmp(entry.name, hostname) == 0) {
      std::copy_n(entry.ipaddr, entry.ipaddr_cnt, address);
      return ERR_OK;
    }
  }
  dns_table_entry *entry = refused ? nullptr : take_entry(hostname);
  if (entry == nullptr) {
    return ERR_MEM;
  }
  pending.push_back({entry, found, argument});
  return ERR_INPROGRESS;
}

void lwip_dns_client_reset(void) {
  while (!pending.empty()) {
    lwip_dns_client_answer(nullptr, nullptr, 0u);
  }
  std::fill(std::begin(dns_table), std::end(dns_table), dns_table_entry{});
  dns_seqno = 0u;
  refused = false;
  external = false;
}

void lwip_dns_client_refuse(bool refuse) { refused = refuse; }

void lwip_dns_client_use_external_resolver(bool use) { external = use; }

size_t lwip_dns_client_pending_count(void) { return pending.size(); }

void lwip_dns_client_answer(const ip4_addr_t *addresses, const uint32_t *ttl_s,
                            size_t count) {
  if (pending.empty()) {
    return;
  }
  const Lookup lookup = pending.front();
  pending.erase(pending.begin());
  dns_table_entry *entry = lookup.entry;
  if (entry == nullptr) {
    answer_from_outside(lookup, addresses, count);
    return;
  }
  if (count == 0u) {
    lookup.found(entry->name, nullptr, lookup.argument);
    entry->state = DNS_STATE_UNUSED;
    return;
  }
  entry->ipaddr_cnt = (u8_t)std::min<size_t>(count, DNS_MAX_HOST_IP);
  for (size_t index = 0u; index < entry->ipaddr_cnt; ++index) {
    ip_addr_copy_from_ip4(entry->ipaddr[index], addresses[index]);
    entry->ttl[index] = ttl_s != nullptr ? ttl_s[index] : 60u;
  }
  entry->state = DNS_STATE_DONE;
  lookup.found(entry->name, entry->ipaddr, lookup.argument);
  drop_expired(entry, 0u);
}

void lwip_dns_client_second(void) {
  for (dns_table_entry &entry : dns_table) {
    if (entry.state == DNS_STATE_DONE) {
      drop_expired(&entry, 1u);
    }
  }
}
