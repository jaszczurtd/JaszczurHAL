#pragma once

/**
 * @file jh_http_server.h
 * @brief The jhbase server behind hal_http_server_*, for services that add
 *        their own routes to it.
 */

#include "hal/network/http/hal_http_server.h"

#ifdef HAL_ENABLE_HTTP_SERVER

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Return the server; the first call prepares it. */
jb_http_server_t *jh_http_server_instance(void);

#ifdef __cplusplus
}
#endif

#endif /* HAL_ENABLE_HTTP_SERVER */
