/* tests/hardware/esp32s3_network: HAL's network stack on an ESP32-S3. The
 * board names its suite, the ports it needs and the address of the host. The
 * host then serves those ports and starts the suite; for the basic one it also
 * probes the servers of the board, before and after a restart and once they
 * stopped. A failed check does not end the run. */
#include "hal/network/hal_tcp.h"
#include "jh_failure.h"
#include "jh_net_peers.h"
#include "jh_net_probes.h"
#include "jh_verify.h"
#include "jh_verify_network.h"
#include <jb/array.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define PREFIX "JH_ESP32_NET "
#define NTP_PORT 10123u
#define NTP_DRIFT_S 5
/* A port that must refuse connections answers at once on this host. */
#define REFUSED_MS 1000u
/* Rounds of the servers before the serial port is read again. */
#define ROUNDS 64u
#define RESET_PULSE_MS 100u

typedef enum { SERVE_TCP, SERVE_TLS, SERVE_UDP } transport_t;

/* A server the suite needs. */
typedef struct {
  const char *port; /* The field of the ready line, or NULL for NTP_PORT. */
  transport_t transport;
  jh_net_role_t role;              /* Of a TCP or TLS server. */
  jh_net_datagram_role_t datagram; /* Of a UDP server. */
  bool tunnel;                     /* On the WireGuard address. */
} server_t;

typedef struct {
  const char *name;
  const char *const *checks; /* All of them must be reported. */
  const server_t *servers;
  size_t check_count, server_count;
  bool probes; /* The host probes the servers of the board. */
} suite_t;

static const char *const basic_checks[] = {
    "wifi_mode",
    "scan",
    "auth_failure",
    "no_network",
    "join",
    "dns",
    "ping",
    "udp_echo",
    "udp_timeout",
    "tcp_echo",
    "tcp_refused",
    "tcp_peer_close",
    "tcp_backpressure",
    "concurrent_sockets",
    "bsd_tcp_echo",
    "bsd_udp_echo",
    "teardown_blocked_udp",
    "teardown_blocked_tcp",
    "teardown_rejoin",
    "stale_handle",
    "rejoin",
    "wifi_off",
    "wifi_on",
    "reinit_join",
    "servers_start",
    "servers_probe",
    "servers_restart",
    "servers_reprobe",
    "servers_stop",
};
static const char *const services_checks[] = {
    "wifi_mode",
    "join",
    "tls_anchors",
    "tls_no_time",
    "wg_no_time",
    "ntp_unreachable",
    "ntp_fallback",
    "libc_time",
    "tls_valid",
    "tls_repeat",
    "tls_wrong_host",
    "tls_wrong_ca",
    "tls_expired",
    "tls_not_yet_valid",
    "tls_entropy_failure",
    "tls_cancel",
    "tls_transport_drop",
    "tls_timeout",
    "https_client",
    "http_client",
    "mqtt",
    "mqtts_configure",
    "mqtts",
    "mqtts_reconnect",
    "mqtts_wrong_host",
    "mqtts_disable",
    "mqtt_after_tls",
    "wg_split_handshake",
    "wg_split_udp",
    "wg_split_tcp",
    "wg_split_mqtt",
    "wg_split_lan",
    "wg_split_end",
    "wg_end_open_tcp",
    "wg_cycles",
    "wg_full_handshake",
    "wg_full_udp",
    "wg_full_tcp",
    "wg_full_end",
    "wg_hostname_handshake",
    "wg_hostname_udp",
    "wg_underlay_loss",
    "wg_rejoin",
    "wg_recovered_handshake",
    "wg_recovered_udp",
    "wg_recovered_end",
    "tcpip_stack",
};
/* seen has a bit for each check. */
JB_STATIC_ASSERT(COUNTOF(basic_checks) <= 64 && COUNTOF(services_checks) <= 64,
                 "at most 64 checks");

static const server_t basic_servers[] = {
    {.port = "udp_echo", .transport = SERVE_UDP, .datagram = JH_NET_UDP_ECHO},
    {.port = "tcp_echo", .role = JH_NET_ECHO},
    {.port = "tcp_sink", .role = JH_NET_HOLD},
    {.port = "tcp_close", .role = JH_NET_CLOSE},
};
static const server_t services_servers[] = {
    {.transport = SERVE_UDP, .datagram = JH_NET_NTP},
    {.port = "tls", .transport = SERVE_TLS, .role = JH_NET_HTTP},
    {.port = "tls_drop", .role = JH_NET_DROP},
    {.port = "tls_silent", .role = JH_NET_HOLD},
    {.port = "http", .role = JH_NET_HTTP},
    {.port = "lan_tcp_echo", .role = JH_NET_ECHO},
    {.port = "mqtt", .role = JH_NET_MQTT},
    {.port = "mqtts", .transport = SERVE_TLS, .role = JH_NET_MQTT},
    {.port = "wg_udp_echo",
     .transport = SERVE_UDP,
     .datagram = JH_NET_UDP_ECHO,
     .tunnel = true},
    {.port = "wg_tcp_echo", .role = JH_NET_ECHO, .tunnel = true},
    {.port = "mqtt", .role = JH_NET_MQTT, .tunnel = true},
};
static const suite_t suites[] = {
    {"basic", basic_checks, basic_servers, COUNTOF(basic_checks),
     COUNTOF(basic_servers), true},
    {"services", services_checks, services_servers, COUNTOF(services_checks),
     COUNTOF(services_servers), false},
};

static const jh_verify_keys_t keys = {.prefix = PREFIX, .empty_values = true};

typedef struct {
  jh_verify_session_t *session;
  const jh_verify_options_t *options;
  jh_verify_result_t *result;
  jh_verify_keyed_t report; /* The last line of the board. */
  const suite_t *suite;     /* NULL before the board names it. */
  hal_net_endpoint_t host;
  jh_test_identity_t identity;
  jh_net_peers_t *peers;
  jh_net_device_t device;
  uint64_t seen;    /* Bit i: suite->checks[i] was reported. */
  bool clock_right; /* The board took the time of the host. */
  bool finished;    /* The result line came. */
  hal_status_t error;
} run_t;

bool jh_verify_network_host(jb_json_span_t text, uint8_t host[4]) {
  hal_net_endpoint_t address;
  if (!jh_net_ipv4(text, 0, &address))
    return false;
  memcpy(host, address.addr, HAL_NET_IPV4_ADDR_LEN);
  return true;
}

void jh_verify_network_name(const uint8_t host[4],
                            char out[JH_VERIFY_NETWORK_NAME_SIZE]) {
  (void)snprintf(out, JH_VERIFY_NETWORK_NAME_SIZE, "%u-%u-%u-%u.sslip.io",
                 host[0], host[1], host[2], host[3]);
}

/* ---- Fields of the last line ------------------------------------------- */

/* The value of name, empty when the line has none. */
static jb_json_span_t field(const run_t *run, const char *name) {
  for (size_t i = 0; i < jb_vector_size(&run->report.items); ++i) {
    const jh_verify_item_t *item = jb_vector_const_at(&run->report.items, i);
    if (jh_span_equal(item->key, jh_span(name)))
      return item->value;
  }
  return jh_span("");
}

static bool field_is(const run_t *run, const char *name, const char *value) {
  return jh_span_equal(field(run, name), jh_span(value));
}

static bool port_field(const run_t *run, const char *name, uint16_t *port) {
  int64_t number = 0;
  if (!jh_verify_int(field(run, name), &number) || number < 1 ||
      number > UINT16_MAX)
    return false;
  *port = (uint16_t)number;
  return true;
}

/* ---- Servers for the board --------------------------------------------- */

/* End the run without a verdict. */
static void stop(run_t *run, hal_status_t status, const char *text) {
  run->error = jh_verify_stop(run->result, status, text);
}

static void stop_at(run_t *run, const hal_net_endpoint_t *local,
                    const char *reason, hal_status_t status) {
  char text[160];
  (void)snprintf(text, sizeof text, "%u.%u.%u.%u:%u %s: %s", local->addr[0],
                 local->addr[1], local->addr[2], local->addr[3], local->port,
                 reason, hal_status_to_string(status));
  stop(run, status, text);
}

/* The TLS servers need the files of jh fixture prepare for this host. */
static bool load_identity(run_t *run) {
  const jh_verify_network_options_t *files = run->options->network;
  char name[JH_VERIFY_NETWORK_NAME_SIZE], text[160];
  jh_verify_network_name(run->host.addr, name);
  const char *reason =
      files->server.length == 0 ? "there is no certificate for the TLS servers"
      : !jh_verify_search(files->server, name, NULL)
          ? "the certificate of the TLS servers is for another address"
      : jh_test_identity_load(&run->identity, files->server, files->ca,
                              files->key) != HAL_OK
          ? "the key of the TLS servers is damaged"
          : NULL;
  if (reason == NULL)
    return true;
  (void)snprintf(
      text, sizeof text,
      "%s; run jh fixture prepare esp32s3_network --host %u.%u.%u.%u "
      "and build the firmware again",
      reason, run->host.addr[0], run->host.addr[1], run->host.addr[2],
      run->host.addr[3]);
  stop(run, HAL_ESTATE, text);
  return false;
}

static bool serve(run_t *run, const server_t *server) {
  hal_net_endpoint_t local = run->host;
  local.port = NTP_PORT;
  if ((server->tunnel && !jh_net_ipv4(field(run, "wg_peer"), 0, &local)) ||
      (server->port != NULL && !port_field(run, server->port, &local.port))) {
    stop(run, HAL_EPROTO, "the ready line names no usable port or address");
    return false;
  }
  const hal_status_t status =
      server->transport == SERVE_UDP
          ? jh_net_peers_datagrams(run->peers, &local, server->datagram)
          : jh_net_peers_listen(run->peers, &local, server->role,
                                server->transport == SERVE_TLS, NULL);
  if (status != HAL_OK)
    stop_at(run, &local,
            server->tunnel ? "is not usable; is the WireGuard interface up?"
                           : "cannot be served",
            status);
  return status == HAL_OK;
}

/* One check of the basic suite needs a port without a server. */
static bool check_refused(run_t *run) {
  hal_net_endpoint_t closed = run->host;
  hal_tcp_socket_t socket = NULL;
  if (!port_field(run, "tcp_closed", &closed.port))
    return true;
  hal_status_t status = hal_tcp_socket_open_ex(&socket);
  if (status == HAL_OK)
    status = hal_tcp_socket_connect_ex(socket, &closed, REFUSED_MS);
  hal_tcp_socket_close(socket);
  if (status == HAL_OK)
    stop_at(run, &closed, "must refuse connections", HAL_EBUSY);
  return status != HAL_OK;
}

static void start_servers(run_t *run, const suite_t *suite) {
  const bool tls = !suite->probes;
  if (!check_refused(run) || (tls && !load_identity(run)))
    return;
  run->error = jh_net_peers_create(tls ? &run->identity : NULL, &run->peers);
  for (size_t i = 0; i < suite->server_count && run->error == HAL_OK; ++i)
    if (!serve(run, &suite->servers[i]))
      return;
  run->suite = suite;
}

/* The board repeats this line until it gets GO; one sent while it still boots
 * is lost. A line cut by its reset names no suite. */
static void take_ready(run_t *run) {
  const suite_t *suite = run->suite;
  for (size_t i = 0; i < COUNTOF(suites) && suite == NULL; ++i)
    if (field_is(run, "suite", suites[i].name))
      suite = &suites[i];
  if (suite == NULL || !jh_net_ipv4(field(run, "host"), 0, &run->host))
    return;
  if (run->suite == NULL)
    start_servers(run, suite);
  if (run->error == HAL_OK)
    run->error = jh_verify_write_repeated(run->session, "GO\r\n");
}

/* ---- Probes of the servers of the board -------------------------------- */

/* The six bytes of "aa:bb:cc:dd:ee:ff". */
static bool parse_mac(jb_json_span_t text, uint8_t mac[6]) {
  if (text.length != 17)
    return false;
  for (size_t i = 0; i < 6; ++i) {
    const char *byte = text.data + 3 * i;
    const int high = jh_hex_digit(byte[0]), low = jh_hex_digit(byte[1]);
    if (high < 0 || low < 0 || (i != 5 && byte[2] != ':'))
      return false;
    mac[i] = (uint8_t)(high << 4 | low);
  }
  return true;
}

/* Where the line says the servers of the board are. Without an IPv6 address
 * its probes fail, and the others run. */
static bool read_servers(run_t *run) {
  jh_net_device_t *device = &run->device;
  uint8_t mac[6];
  uint16_t http = 0, ws = 0, console = 0, udp6 = 0, tcp6 = 0;
  hal_net_endpoint_t board, address;
  if (!jh_net_ipv4(field(run, "ip"), 0, &board) ||
      !parse_mac(field(run, "mac"), mac) || !port_field(run, "http", &http) ||
      !port_field(run, "ws", &ws) || !port_field(run, "console", &console) ||
      !port_field(run, "ipv6_udp", &udp6) ||
      !port_field(run, "ipv6_tcp", &tcp6))
    return false;
  const uint16_t ports[JH_NET_SERVERS] = {http, ws, console};
  for (size_t i = 0; i < COUNTOF(ports); ++i) {
    device->servers[i] = board;
    device->servers[i].port = ports[i];
  }
  const jh_verify_network_options_t *network = run->options->network;
  if (network->locate != NULL)
    network->locate(network->context, mac, device);
  else if (jh_net_link_local(mac, run->host.addr, &address) == HAL_OK)
    device->udp6 = device->tcp6 = address;
  device->udp6.port = udp6;
  device->tcp6.port = tcp6;
  return true;
}

static void take_serve(run_t *run) {
  if (!read_servers(run)) {
    stop(run, HAL_EPROTO, "the serve line names no usable servers");
    return;
  }
  const bool first = field_is(run, "phase", "1");
  if (first)
    jh_net_probes_first(&run->device);
  else
    jh_net_probes_restarted(&run->device);
  const char *command = first ? "RESTART\r\n" : "STOP\r\n";
  run->error = jh_verify_write(run->session, command, strlen(command));
}

static void take_stopped(run_t *run) {
  jh_net_probes_stopped(&run->device);
  run->error = jh_verify_write(run->session, "DONE\r\n", strlen("DONE\r\n"));
}

/* ---- Checks of the board ----------------------------------------------- */

static bool clock_is_right(const run_t *run) {
  struct timespec now;
  int64_t reported = 0;
  if (!jh_verify_int(field(run, "unix"), &reported) ||
      timespec_get(&now, TIME_UTC) != TIME_UTC)
    return false;
  const int64_t host = (int64_t)now.tv_sec;
  return reported >= host - NTP_DRIFT_S && reported <= host + NTP_DRIFT_S;
}

static void take_check(run_t *run, jb_json_span_t name, jb_json_span_t line) {
  for (size_t i = 0; i < run->suite->check_count; ++i)
    if (jh_span_equal(name, jh_span(run->suite->checks[i])))
      run->seen |= UINT64_C(1) << i;
  if (jh_span_equal(name, jh_span("ntp_fallback")))
    run->clock_right = clock_is_right(run);
  if (field_is(run, "pass", "1"))
    return;
  jh_verify_problem(run->result, &run->error);
  jh_put_span(&run->result->message, &run->error, line);
}

/* The last line of the suite. The checks before it name what failed. */
static bool take_result(run_t *run) {
  static const char *const counts[] = {"passed", "failed"};
  const uint32_t soak_s = run->options->network->soak_s;
  char command[24];
  run->finished = true;
  if (!field_is(run, "pass", "1")) {
    jh_verify_problem(run->result, &run->error);
    jh_put(&run->result->message, &run->error, "the board reports a failure");
  }
  for (size_t i = 0; i < COUNTOF(counts) && run->error == HAL_OK; ++i) {
    int64_t number = 0;
    if (jh_verify_int(field(run, counts[i]), &number))
      run->error = jh_verify_add_number(run->result, counts[i], number);
  }
  if (soak_s == 0 || run->error != HAL_OK)
    return true;
  (void)snprintf(command, sizeof command, "SOAK %lu\r\n",
                 (unsigned long)soak_s);
  run->error = jh_verify_write(run->session, command, strlen(command));
  return false;
}

/* A line with a check, whose name is an order for some. True ends the run. */
static bool take_named(run_t *run, jb_json_span_t line) {
  const jb_json_span_t name = field(run, "check");
  if (jh_span_equal(name, jh_span("serve")))
    take_serve(run);
  else if (jh_span_equal(name, jh_span("stopped")))
    take_stopped(run);
  else if (jh_span_equal(name, jh_span("result")))
    return take_result(run);
  else if (name.length != 0)
    take_check(run, name, line);
  return run->finished && jh_span_equal(name, jh_span("soak"));
}

static hal_status_t take(void *context, const jb_string_t *line, bool *done) {
  run_t *run = context;
  const jb_json_span_t text = jh_verify_trim(line);
  bool matched = false;
  size_t at = 0;
  run->error = jh_verify_keyed_parse(&keys, text, &run->report, &matched);
  if (run->error == HAL_OK && run->options->prompt != NULL)
    run->options->prompt(jb_string_data(&run->report.text));
  if (run->seen != 0 && jh_verify_search(text, "rst:", &at) && at == 0) {
    *done = true;
    jh_verify_problem(run->result, &run->error);
    jh_put(&run->result->message, &run->error,
           "the board reset during the suite: ");
    jh_put_span(&run->result->message, &run->error, text);
    return run->error;
  }
  if (run->error != HAL_OK || !matched)
    return run->error;
  if (field(run, "ready").length != 0)
    take_ready(run);
  else if (run->suite != NULL)
    *done = take_named(run, text);
  return run->error;
}

/* Serve the board while it is quiet, and while a probe waits for it. */
static void serve_board(void *context) {
  run_t *run = context;
  const jh_verify_network_options_t *network = run->options->network;
  if (network->poll != NULL)
    network->poll(network->context);
  for (size_t i = 0;
       run->peers != NULL && i < ROUNDS && jh_net_peers_poll(run->peers); ++i)
    ;
}

static hal_status_t idle(jh_verify_session_t *session, void *context) {
  (void)session;
  serve_board(context);
  return HAL_OK;
}

/* ---- Verdict ----------------------------------------------------------- */

static void judge_checks(run_t *run) {
  jh_verify_result_t *result = run->result;
  size_t missing = 0;
  for (size_t i = 0; i < run->suite->check_count; ++i) {
    if (((run->seen >> i) & 1u) != 0)
      continue;
    if (missing++ == 0) {
      jh_verify_problem(result, &run->error);
      jh_put(&result->message, &run->error, "missing checks: ");
    } else
      jh_put(&result->message, &run->error, ", ");
    jh_put(&result->message, &run->error, run->suite->checks[i]);
  }
}

static void judge_probes(run_t *run) {
  jh_verify_result_t *result = run->result;
  size_t failed = 0;
  for (size_t i = 0; i < JH_NET_PROBES; ++i) {
    const hal_status_t status = run->device.results[i];
    if (status == HAL_OK)
      continue;
    if (failed++ == 0) {
      jh_verify_problem(result, &run->error);
      jh_put(&result->message, &run->error, "failed probes of the host: ");
    } else
      jh_put(&result->message, &run->error, ", ");
    jh_put(&result->message, &run->error, jh_net_probe_name((jh_net_probe_t)i));
    jh_put(&result->message, &run->error, " (");
    jh_put(&result->message, &run->error,
           status == HAL_ESTATE ? "not run" : hal_status_to_string(status));
    jh_put(&result->message, &run->error, ")");
  }
}

static void judge(run_t *run) {
  if (run->error == HAL_OK)
    run->error =
        jh_verify_add_text(run->result, "suite", jh_span(run->suite->name));
  judge_checks(run);
  if (run->suite->probes)
    judge_probes(run);
  else if (!run->clock_right) {
    jh_verify_problem(run->result, &run->error);
    jh_put(&run->result->message, &run->error,
           "the board did not take the time of the host");
  }
}

/* After the problems so far. */
static void explain_timeout(run_t *run) {
  jb_string_t *message = &run->result->message;
  hal_status_t status = HAL_OK;
  if (jb_string_size(message) != 0)
    jh_put(message, &status, "; ");
  jh_put(message, &status,
         run->suite == NULL ? "no ready line from the board"
         : run->finished    ? "the soak run did not end in time"
                            : "the suite did not end in time");
  if (status != HAL_OK)
    run->error = status;
}

static uint32_t time_limit(const jh_verify_options_t *options) {
  const uint64_t limit =
      options->timeout_ms + UINT64_C(1000) * options->network->soak_s;
  return limit < JH_VERIFY_TIMEOUT_MAX ? (uint32_t)limit
                                       : JH_VERIFY_TIMEOUT_MAX;
}

/* The board runs its suite once after a start. DTR low with RTS high resets
 * an ESP32-S3 on its USB Serial/JTAG port, which stays connected. A port
 * without these lines leaves the board as it is. */
static hal_status_t restart_board(jh_verify_session_t *session) {
  hal_status_t status = jh_verify_set_lines(session, false, true);
  if (status == HAL_OK) {
    jh_verify_sleep(session, RESET_PULSE_MS);
    status = jh_verify_set_lines(session, false, false);
  }
  return status == HAL_EUNSUPPORTED ? HAL_OK : status;
}

static hal_status_t run_network(jh_verify_session_t *session,
                                const jh_verify_options_t *options,
                                jh_verify_result_t *result) {
  run_t run = {.session = session, .options = options, .result = result};
  const jh_verify_watch_t watch = {
      .take = take, .context = &run, .idle = idle, .idle_context = &run};
  jb_string_t line = {0};
  const uint32_t started = jh_verify_now(session);
  jh_net_probes_init(&run.device);
  run.device.wait = serve_board;
  run.device.context = &run;
  session->read_step_ms = 1;
  run.error = jh_verify_keyed_init(&run.report);
  if (run.error == HAL_OK)
    run.error = jb_string_init(&line, jb_heap_allocator());
  if (run.error == HAL_OK)
    run.error = restart_board(session);
  if (run.error == HAL_OK)
    run.error =
        jh_verify_watch(session, started, time_limit(options), &watch, &line);
  if (run.error == HAL_OK && run.finished)
    judge(&run);
  else if (run.error == HAL_ETIMEOUT)
    explain_timeout(&run);
  jh_net_probes_close(&run.device);
  jh_net_peers_destroy(run.peers);
  jb_string_destroy(&line);
  jh_verify_keyed_destroy(&run.report);
  return run.error;
}

const jh_verify_fixture_t jh_verify_esp32s3_network = {
    .name = "esp32s3_network",
    .accepted = JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_ROOT |
                JH_VERIFY_OPT_TIMEOUT | JH_VERIFY_OPT_SOAK,
    .required = JH_VERIFY_OPT_PORT | JH_VERIFY_OPT_ROOT,
    .timeout_ms = 600000,
    .baud = 115200,
    .keep_lines_low = true,
    .wait_for_port = true,
    .run = run_network,
};
