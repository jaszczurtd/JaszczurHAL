#ifndef JH_NET_PROBES_H
#define JH_NET_PROBES_H
/** @file jh_net_probes.h
 * Clients that check the servers of a network fixture: HTTP with files and
 * commands, WebSocket, the net console and IPv6 sockets. C11. */
#include "hal/network/hal_net.h"
#include "hal/network/hal_tcp.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** The probes, in the order they run. */
typedef enum {
  JH_NET_HTTP_GET,
  JH_NET_HTTP_HEAD,
  JH_NET_HTTP_POST,
  JH_NET_HTTP_404,
  JH_NET_HTTP_500,
  JH_NET_HTTP_MALFORMED,
  JH_NET_FILES_GET,
  JH_NET_FILES_NOT_MODIFIED,
  JH_NET_FILES_UPLOAD_DENIED,
  JH_NET_FILES_UPLOAD,
  JH_NET_FILES_TRAVERSAL,
  JH_NET_COMMANDS_HTTP,
  JH_NET_COMMANDS_UNKNOWN,
  JH_NET_COMMANDS_BAD_JSON,
  JH_NET_WS_ECHO,
  JH_NET_WS_COMMAND,
  JH_NET_WS_UNMASKED,
  JH_NET_WS_OVERSIZE,
  JH_NET_WS_POOL,
  JH_NET_CONSOLE_AUTH_FAILURE,
  JH_NET_CONSOLE_COMMAND,
  JH_NET_CONSOLE_BUSY,
  JH_NET_IPV6_UDP,
  JH_NET_IPV6_TCP,
  JH_NET_HTTP_SLOW_CLIENT,
  JH_NET_HTTP_POOL_EXHAUSTION,
  JH_NET_PHASE_ONE, /**< The number of probes above. */
  JH_NET_RESTART_HTTP = JH_NET_PHASE_ONE,
  JH_NET_RESTART_WS,
  JH_NET_STOP_CLOSES_CLIENTS,
  JH_NET_STOP_REFUSES_CLIENTS,
  JH_NET_PROBES /**< The number of probes. */
} jh_net_probe_t;

/** The servers that hold a client while the device stops them. */
typedef enum {
  JH_NET_SERVER_HTTP,
  JH_NET_SERVER_WS,
  JH_NET_SERVER_CONSOLE,
  JH_NET_SERVERS /**< The number of servers. */
} jh_net_server_t;

/** A device under test and what the probes found. */
typedef struct jh_net_device {
  hal_net_endpoint_t servers[JH_NET_SERVERS];
  /** The IPv6 echo servers; HAL_NET_AF_UNSPEC when the address of the device
   * is not known, which fails both probes. */
  hal_net_endpoint_t udp6, tcp6;
  /** Called again and again while a probe waits for the device. */
  void (*wait)(void *context);
  void *context;
  /** HAL_ESTATE before a probe runs, then HAL_OK, HAL_EPROTO for another
   * answer than expected, or the status of the failed connection. */
  hal_status_t results[JH_NET_PROBES];
  hal_tcp_socket_t held[JH_NET_SERVERS];
} jh_net_device_t;

/** Prepare device for probes; the caller then sets its addresses and wait. */
void jh_net_probes_init(jh_net_device_t *device);
const char *jh_net_probe_name(jh_net_probe_t probe);

/** Probe the servers after their first start. Takes about 20 s, as two probes
 * wait for the device to drop idle clients. */
void jh_net_probes_first(jh_net_device_t *device);
/** Probe the servers after a restart, then leave a client connected to each. */
void jh_net_probes_restarted(jh_net_device_t *device);
/** Check that the device ended the clients it had and refuses new ones. */
void jh_net_probes_stopped(jh_net_device_t *device);
/** Close the clients that are still connected. */
void jh_net_probes_close(jh_net_device_t *device);

/** The link-local IPv6 address of the device with mac, with port 0 and as its
 * scope the interface of the host that holds host, the IPv4 address the device
 * talks to. HAL_ENOENT when no interface holds it. */
hal_status_t jh_net_link_local(const uint8_t mac[6], const uint8_t host[4],
                               hal_net_endpoint_t *address);

#ifdef __cplusplus
}
#endif

#endif
