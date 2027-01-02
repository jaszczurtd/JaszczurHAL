#pragma once

#include <jb/transport.h>

/** Shared by the HTTP and WebSocket servers. The context points to the
 * listener handle owned by the corresponding server. */
extern const jb_transport_t jh_tcp_transport;
