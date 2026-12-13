#ifndef JH_UF2_H
#define JH_UF2_H

#include "hal/core/jh_endian.h"
#include <stdbool.h>

enum {
  JH_UF2_BLOCK_SIZE = 512,
  JH_UF2_DATA_OFFSET = 32,
  JH_UF2_MAGIC_END_OFFSET = 508,
  JH_UF2_PAYLOAD_MAX = JH_UF2_MAGIC_END_OFFSET - JH_UF2_DATA_OFFSET,
  JH_UF2_RP_PAGE_SIZE = 256,
  JH_UF2_FLAG_FAMILY = 0x2000,
  JH_UF2_FLAG_EXTENSION = 0x8000
};

static inline bool jh_uf2_has_magic(const uint8_t *block) {
  return jh_load_le32(block) == UINT32_C(0x0a324655) &&
         jh_load_le32(block + 4) == UINT32_C(0x9e5d5157) &&
         jh_load_le32(block + JH_UF2_MAGIC_END_OFFSET) == UINT32_C(0x0ab16f30);
}

/* RP2 places the ignore extension immediately after the 256-byte data page. */
static inline bool jh_uf2_rp2_ignored(const uint8_t *block) {
  return (jh_load_le32(block + 8) & JH_UF2_FLAG_EXTENSION) != 0 &&
         jh_load_le32(block + JH_UF2_DATA_OFFSET + JH_UF2_RP_PAGE_SIZE) ==
             UINT32_C(0x9957e304);
}

#endif
