#ifndef JH_NET_PEERS_H
#define JH_NET_PEERS_H
/** @file jh_net_peers.h
 * The servers a network fixture talks to on the host: TCP and UDP echo, an
 * HTTP page, an MQTT broker and an NTP server, in the clear or behind TLS, and
 * servers that misbehave on purpose. All of them run on the thread that calls
 * jh_net_peers_poll, over the sockets of hal_tcp and hal_udp. C11. */
#include "hal/network/hal_net.h"
#include "jh_test_certificate.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** The body of the HTTP page. */
#define JH_NET_PAGE_BODY "JH-ESP-TLS-OK"

/** What a TCP server does with a connection. */
typedef enum {
  JH_NET_ECHO,  /**< Sends back what it receives. */
  JH_NET_HOLD,  /**< Keeps it open and never reads. */
  JH_NET_CLOSE, /**< Closes it at once. */
  JH_NET_DROP,  /**< Closes it when the first bytes arrive. */
  JH_NET_HTTP,  /**< Answers one request with JH_NET_PAGE_BODY. */
  JH_NET_MQTT   /**< MQTT 3.1.1: sends each QoS 0 publish back. */
} jh_net_role_t;

/** What a UDP server answers a datagram with. */
typedef enum {
  JH_NET_UDP_ECHO, /**< The same bytes. */
  JH_NET_NTP       /**< The host time, to an NTP client. */
} jh_net_datagram_role_t;

typedef struct jh_net_peers jh_net_peers_t;

/** Create a set of servers. identity, borrowed, is what the TLS ones present;
 * NULL when there are none. */
hal_status_t jh_net_peers_create(const jh_test_identity_t *identity,
                                 jh_net_peers_t **out);
/** Close every server and connection. NULL is accepted. */
void jh_net_peers_destroy(jh_net_peers_t *peers);

/** Listen on local, behind TLS when tls is set. *port, when port is not NULL,
 * receives the port, which the system chooses for port 0. */
hal_status_t jh_net_peers_listen(jh_net_peers_t *peers,
                                 const hal_net_endpoint_t *local,
                                 jh_net_role_t role, bool tls, uint16_t *port);
hal_status_t jh_net_peers_datagrams(jh_net_peers_t *peers,
                                    const hal_net_endpoint_t *local,
                                    jh_net_datagram_role_t role);

/** Accept, receive, answer and send what is possible without waiting. True
 * when anything happened, so more may follow. */
bool jh_net_peers_poll(jh_net_peers_t *peers);

/** host as an IPv4 endpoint; false for another text. */
bool jh_net_ipv4(jb_json_span_t host, uint16_t port, hal_net_endpoint_t *out);

#ifdef __cplusplus
}
#endif

#endif
