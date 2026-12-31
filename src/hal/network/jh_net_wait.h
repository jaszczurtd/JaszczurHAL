#pragma once

/**
 * @file jh_net_wait.h
 * @brief Limit of a call that waits in a backend over raw lwIP.
 *
 * @c started is hal_millis() at the start of the call.
 */

#include "hal/core/hal_layout_check.h"

#include "hal/network/hal_net.h"
#include "hal/system/hal_system.h"

#include <stdbool.h>
#include <stdint.h>

/** @brief Check that a call may not wait any longer; with the limit 0 it never
 *         may. */
static inline bool jh_net_wait_is_over(uint32_t started, uint32_t timeout_ms) {
  return timeout_ms != HAL_NET_TIMEOUT_FOREVER &&
         hal_millis_deadline_expired(started, timeout_ms);
}

/**
 * @brief Check that a call may not take anything any more.
 *
 * The clock counts whole milliseconds, so the one in which the limit ends is
 * still in time. A call with the limit 0 looks once and is never late.
 */
static inline bool jh_net_wait_is_late(uint32_t started, uint32_t timeout_ms) {
  return timeout_ms != 0u && timeout_ms != HAL_NET_TIMEOUT_FOREVER &&
         hal_millis_deadline_expired(started, timeout_ms + 1u);
}
