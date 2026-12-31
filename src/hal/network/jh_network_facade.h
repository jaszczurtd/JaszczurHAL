#pragma once

#include "hal/core/hal_config.h"

#ifdef __cplusplus
extern "C" {
#endif

#if defined(HAL_ENABLE_TCP)
void jh_network_facade_tcp_reset_all(void);
#endif
#if defined(HAL_ENABLE_UDP)
void jh_network_facade_udp_reset_all(void);
#endif

/** Close every socket that the public TCP and UDP handles stand for; the
 * handles are invalid then. */
static inline void jh_network_facade_reset_handles(void) {
#if defined(HAL_ENABLE_TCP)
  jh_network_facade_tcp_reset_all();
#endif
#if defined(HAL_ENABLE_UDP)
  jh_network_facade_udp_reset_all();
#endif
}

#ifdef __cplusplus
}
#endif
