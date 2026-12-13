#include "hal/network/hal_udp.h"
#include "jh_ota_discovery.h"
#include <jb/array.h>
#include <stdio.h>
#include <string.h>

static unsigned failures;
static const char named_device[] = "alpha \xc5\xbc"
                                   "uraw";

static void expect(bool condition, const char *description) {
  if (!condition) {
    fprintf(stderr, "FAIL: %s\n", description);
    ++failures;
  }
}

static void test_parser(void) {
  const char *valid = "JHOTA 1 pico-w rp2040 65535 4294967295 0 4\r\n";
  jh_ota_discovered_device_t parsed = {0};
  expect(jh_ota_discovery_parse(valid, strlen(valid), &parsed),
         "parse the exact response format and field limits");
  expect(strcmp(parsed.names, "pico-w") == 0 &&
             strcmp(parsed.names + parsed.target_offset, "rp2040") == 0 &&
             parsed.port == 65535u && parsed.slot_size == UINT32_MAX &&
             parsed.generation == 0 && parsed.boot_mode == 4,
         "preserve response fields");

  static const char spaced[] = "JHOTA 1 sala  \xc5\xbc"
                               "urawia rp2040 8266 1024 5 1";
  expect(jh_ota_discovery_parse(spaced, sizeof spaced - 1, &parsed) &&
             strcmp(parsed.names, "sala  \xc5\xbc"
                                  "urawia") == 0 &&
             strcmp(parsed.names + parsed.target_offset, "rp2040") == 0 &&
             parsed.slot_size == 1024u,
         "preserve UTF-8 and repeated spaces inside the hostname");

  static const char prefix[] = "JHOTA 1 ";
  static const char suffix[] = " rp2040 8266 1024 5 1";
  char largest[JH_OTA_DISCOVERY_PAYLOAD_MAX + 1u];
  const size_t name_length =
      sizeof largest - sizeof prefix - sizeof suffix + 1u;
  memcpy(largest, prefix, sizeof prefix - 1u);
  memset(largest + sizeof prefix - 1u, 'n', name_length);
  memcpy(largest + sizeof prefix - 1u + name_length, suffix, sizeof suffix);
  expect(jh_ota_discovery_parse(largest, sizeof largest - 1u, &parsed) &&
             parsed.target_offset == name_length + 1u,
         "parse a reply at the exact datagram limit");
  largest[sizeof largest - 1u] = '\n';
  expect(!jh_ota_discovery_parse(largest, sizeof largest, &parsed),
         "reject a reply above the datagram limit");

  static const char *const invalid[] = {
      "JHOTA DISCOVER 1", /* The host's own broadcast query. */
      " JHOTA 1 node rp2040 8266 1024 5 1",
      "JHOTA 2 node rp2040 8266 1024 5 1",
      "JHOTA  1 node rp2040 8266 1024 5 1",
      "JHOTA 1  rp2040 8266 1024 5 1",
      "JHOTA 1 node rp2040 8266  1024 5 1",
      "JHOTA 1 node rp2040 8266 1024 5",
      "JHOTA 1 node rp2040 08266 1024 5 1",
      "JHOTA 1 node rp2040 65536 1024 5 1",
      "JHOTA 1 node rp2040 0 1024 5 1",
      "JHOTA 1 node rp2040 8266 0 5 1",
      "JHOTA 1 node rp2040 8266 1024 -1 1",
      "JHOTA 1 node rp2040 8266 1024 4294967296 1",
      "JHOTA 1 node rp2040 8266 1024 5 5",
      "JHOTA 1 node rp2040 8266 1024 5 1\r",
      "JHOTA 1 no\033de rp2040 8266 1024 5 1",
      ("JHOTA 1 no\xc2\x85"
       "de rp2040 8266 1024 5 1"),
      ("JHOTA 1 no\xc5"
       "de rp2040 8266 1024 5 1"),
      "JHOTA 1 node rp\xc5\xbc 8266 1024 5 1",
      "JHOTA 1 node rp2040 8266 1024 5 1 "};
  for (size_t i = 0; i < COUNTOF(invalid); ++i)
    expect(!jh_ota_discovery_parse(invalid[i], strlen(invalid[i]), &parsed),
           invalid[i]);

  const char embedded_null[] = "JHOTA 1 n\0de rp2040 8266 1024 5 1";
  expect(
      !jh_ota_discovery_parse(embedded_null, sizeof embedded_null - 1, &parsed),
      "reject an embedded NUL");
}

struct responder {
  hal_udp_socket_t socket;
  unsigned queries;
};

/* The poll callback runs between receives. The responder deliberately ignores
 * the first request and sends two devices plus one update for the same key. */
static bool answer_query(void *user) {
  struct responder *server = user;
  static const char query[] = "JHOTA DISCOVER 1";
  char request[sizeof query];
  size_t bytes = 0;
  hal_net_endpoint_t client;
  hal_status_t status = hal_udp_socket_recvfrom_ex(
      server->socket, request, sizeof request, &client, 0, &bytes);
  if (status == HAL_EAGAIN || status == HAL_ETIMEOUT)
    return false;
  expect(status == HAL_OK, "read a loopback discovery query");
  if (status != HAL_OK)
    return true;
  expect(bytes == sizeof query - 1 && memcmp(request, query, bytes) == 0,
         "send the firmware's discovery request verbatim");
  if (++server->queries != 2u)
    return false;

  char oversized[JH_OTA_DISCOVERY_PAYLOAD_MAX + 32u];
  memset(oversized, 'x', sizeof oversized);
  expect(hal_udp_socket_sendto_ex(server->socket, oversized, sizeof oversized,
                                  &client, &bytes) == HAL_OK,
         "send an oversized datagram before the valid answers");
  static const char *const responses[] = {
      "JHOTA 1 zeta rp2040 8266 1024 1 1",
      ("JHOTA 1 alpha \xc5\xbc"
       "uraw esp32s3 8267 2048 4 0\n"),
      "JHOTA 1 zeta rp2040 8266 1024 2 0\r\n"};
  for (size_t i = 0; i < COUNTOF(responses); ++i)
    expect(hal_udp_socket_sendto_ex(server->socket, responses[i],
                                    strlen(responses[i]), &client,
                                    &bytes) == HAL_OK,
           "send a fixture reply");
  return false;
}

static void test_discover(void) {
  struct responder server = {0};
  const hal_status_t opened = hal_udp_socket_open_ex(&server.socket);
  expect(opened == HAL_OK, "open the fixture socket");
  if (opened != HAL_OK)
    return;
  hal_net_endpoint_t endpoint = {.family = HAL_NET_AF_INET,
                                 .addr = {127, 0, 0, 1},
                                 .addr_len = HAL_NET_IPV4_ADDR_LEN,
                                 .port = 47800};
  hal_status_t bound = HAL_EBUSY;
  for (; endpoint.port < 47832u; ++endpoint.port) {
    bound = hal_udp_socket_bind_ex(server.socket, &endpoint);
    if (bound == HAL_OK)
      break;
  }
  expect(bound == HAL_OK, "bind a fixture port");
  if (bound == HAL_OK) {
    const jh_ota_discovery_options_t options = {
        .host = "127.0.0.1",
        .timeout_ms = 650u,
        .port = endpoint.port,
        /* The responder already owns this port. Discovery must fall back. */
        .listen_port = endpoint.port,
        .canceled = answer_query,
        .user = &server};
    jb_vector_t devices = {0};
    const hal_status_t ready = jb_vector_init(
        &devices, sizeof(jh_ota_discovered_device_t), jb_heap_allocator());
    expect(ready == HAL_OK, "initialize discovery results");
    if (ready == HAL_OK) {
      const char *operation = "discovery";
      const hal_status_t discovered =
          jh_ota_discover(&options, &devices, &operation);
      expect(discovered == HAL_OK, operation);
      expect(server.queries >= 2u, "retry the discovery request");
      expect(jb_vector_size(&devices) == 2u,
             "deduplicate by reply address and advertised port");
      if (jb_vector_size(&devices) == 2u) {
        const jh_ota_discovered_device_t *first =
            jb_vector_const_at(&devices, 0);
        const jh_ota_discovered_device_t *last =
            jb_vector_const_at(&devices, 1);
        expect(strcmp(first->names, named_device) == 0 &&
                   first->port == 8267u && strcmp(last->names, "zeta") == 0 &&
                   last->generation == 2u &&
                   strcmp(last->address, "127.0.0.1") == 0,
               "sort replies and keep the latest reply for each device");
      }
      jb_vector_destroy(&devices);
    }
  }
  hal_udp_socket_close(server.socket);
}

int main(void) {
  test_parser();
  test_discover();
  return failures != 0;
}
