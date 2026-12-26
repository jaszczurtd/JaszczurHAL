#include "hal/network/hal_udp.h"
#include "jh_json_file.h"
#include "jh_ota_discovery.h"
#include "jh_process_support.h"
#include <jb/array.h>
#include <jb/filesystem.h>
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
  uint16_t forbidden_client_port;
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
  if (server->forbidden_client_port)
    expect(client.port != server->forbidden_client_port,
           "listenPort zero must select an ephemeral port");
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

typedef struct {
  jh_process_capture_t capture;
  struct responder *server;
} cli_discovery_t;

static bool answer_cli(void *context) {
  cli_discovery_t *fixture = context;
  return answer_query(fixture->server);
}

static void check_editor_cli(const char *jh, const char *root,
                             const char *project, const char *manifest,
                             struct responder *server, uint16_t server_port,
                             bool override_host) {
  /* The fixture only sends traffic to 127/8. A wrong choice of destination
   * gives an empty result, even if discovery itself reports success. */
  char model[512];
  const int count = snprintf(
      model, sizeof model,
      "{\"project\":\"OTA fixture\",\"module\":\"app\","
      "\"target\":\"rp2040\",\"board\":\"pico\","
      "\"ota\":{\"broadcast\":\"127.0.0.3\",\"host\":\"%s\","
      "\"port\":%u,\"listenPort\":0}}\n",
      override_host ? "127.0.0.2" : "127.0.0.1", (unsigned)server_port);
  bool changed = false;
  if (count < 0 || (size_t)count >= sizeof model ||
      jb_file_write_atomic(manifest, model, (size_t)count, false, &changed) !=
          HAL_OK) {
    expect(false, "write the IDE OTA fixture manifest");
    return;
  }
  const char *const args[] = {"ide",       "ota-discover",
                              "--root",    root,
                              "--project", project,
                              "--json",    override_host ? "--host" : NULL,
                              "127.0.0.1", NULL};
  cli_discovery_t fixture = {.server = server};
  server->queries = 0;
  server->forbidden_client_port = JH_OTA_DISCOVERY_PORT;
  hal_status_t ready =
      jb_string_init(&fixture.capture.out, jb_heap_allocator());
  if (ready == HAL_OK)
    ready = jb_string_init(&fixture.capture.error, jb_heap_allocator());
  if (ready == HAL_OK) {
    const jb_process_options_t process = {.executable = jh,
                                          .arguments = args,
                                          .working_directory = project,
                                          .timeout_ms = 5000,
                                          .output = jh_process_capture,
                                          .canceled = answer_cli,
                                          .context = &fixture};
    jb_process_result_t child;
    const bool success = jb_process_run(&process, &child) == HAL_OK &&
                         child.exited && child.exit_code == 0;
    const char *json = jb_string_data(&fixture.capture.out);
    expect(success, jb_string_data(&fixture.capture.error));
    expect(server->queries >= 2 && json[0] == '[' &&
               strstr(json, "\"hostname\":\"alpha \xc5\xbcuraw\"") &&
               strstr(json, "\"hostname\":\"zeta\"") &&
               strstr(json, "\"generation\":2"),
           "IDE OTA discovery emits the bare array and resolves the host and "
           "port");
  } else
    expect(false, "initialize captured IDE OTA discovery output");
  jb_string_destroy(&fixture.capture.out);
  jb_string_destroy(&fixture.capture.error);
}

static void test_editor_cli(const char *jh, const char *root, const char *work,
                            struct responder *server, uint16_t server_port) {
  jb_string_t project = {0}, vscode = {0}, manifest = {0};
  hal_status_t ready = jb_string_init(&project, jb_heap_allocator());
  if (ready == HAL_OK)
    ready = jb_string_init(&vscode, jb_heap_allocator());
  if (ready == HAL_OK)
    ready = jb_string_init(&manifest, jb_heap_allocator());
  jh_put(&project, &ready, work);
  jh_put(&project, &ready, "/IDE OTA discovery");
  jh_put_span(&vscode, &ready, jh_string_span(&project));
  jh_put(&vscode, &ready, "/.vscode");
  jh_put_span(&manifest, &ready, jh_string_span(&vscode));
  jh_put(&manifest, &ready, "/jaszczurhal.project.json");
  if (ready == HAL_OK)
    ready = jb_fs_mkdir(jb_string_data(&vscode), true);
  if (ready == HAL_OK) {
    check_editor_cli(jh, root, jb_string_data(&project),
                     jb_string_data(&manifest), server, server_port, false);
    check_editor_cli(jh, root, jb_string_data(&project),
                     jb_string_data(&manifest), server, server_port, true);
  } else
    expect(false, "prepare a project directory for IDE OTA discovery");
  jb_string_destroy(&manifest);
  jb_string_destroy(&vscode);
  jb_string_destroy(&project);
}

/* A caller that waits for a device goes on with its first answer. */
static void test_first_answer(jh_ota_discovery_options_t options,
                              struct responder *server) {
  jb_vector_t devices = {0};
  const char *operation = "discovery";
  options.timeout_ms = 60000u;
  options.first = true;
  server->queries = 0;
  if (jb_vector_init(&devices, sizeof(jh_ota_discovered_device_t),
                     jb_heap_allocator()) == HAL_OK)
    expect(jh_ota_discover(&options, &devices, &operation) == HAL_OK &&
               jb_vector_size(&devices) == 1u,
           "return with the first answer");
  jb_vector_destroy(&devices);
}

static void test_discover(const char *jh, const char *root, const char *work) {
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
    test_first_answer(options, &server);
    test_editor_cli(jh, root, work, &server, endpoint.port);
  }
  hal_udp_socket_close(server.socket);
}

int main(int argc, char **argv) {
  if (argc != 4)
    return 2;
  test_parser();
  test_discover(argv[1], argv[2], argv[3]);
  return failures != 0;
}
