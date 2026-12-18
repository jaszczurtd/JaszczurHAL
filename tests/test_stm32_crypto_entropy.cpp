#include "hal/core/hal_array.h"
#include "hal/core/hal_config.h"
#include "hal/security/jh_secure_random.h"
#include <stdint.h>
#include <string.h>
/* Without hardware, the provider must clear only the requested bytes. */
#if !defined(HAL_ENABLE_CRYPTO) || defined(HAL_ENABLE_TLS) ||                  \
    defined(HAL_ENABLE_WIREGUARD) || defined(HAL_ENABLE_BLE_STREAM)
#error "Probe requires CRYPTO without TLS, WireGuard or BLE Stream"
#endif

int main() {
  uint8_t bytes[17];
  memset(bytes, 0xa5, sizeof(bytes));
  if (jh_secure_random_bytes(nullptr, sizeof(bytes)) != HAL_EINVAL ||
      jh_secure_random_bytes(bytes, 0u) != HAL_EINVAL || bytes[0] != 0xa5) {
    return 1;
  }
  const size_t lengths[] = {1u, 7u, sizeof(bytes)};
  for (size_t n = 0u; n < COUNTOF(lengths); ++n) {
    memset(bytes, 0xa5, sizeof(bytes));
    if (jh_secure_random_bytes(bytes, lengths[n]) != HAL_EUNSUPPORTED) {
      return 2;
    }
    for (size_t i = 0u; i < sizeof(bytes); ++i) {
      if (bytes[i] != (i < lengths[n] ? 0u : 0xa5u)) {
        return 3;
      }
    }
  }
  return 0;
}
