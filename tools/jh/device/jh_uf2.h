#ifndef JH_UF2_H
#define JH_UF2_H

#include "hal/core/jh_endian.h"
#include <stdbool.h>
#include <stddef.h>

enum {
  JH_UF2_BLOCK_SIZE = 512,
  JH_UF2_DATA_OFFSET = 32,
  JH_UF2_MAGIC_END_OFFSET = 508,
  JH_UF2_PAYLOAD_MAX = JH_UF2_MAGIC_END_OFFSET - JH_UF2_DATA_OFFSET,
  JH_UF2_RP_PAGE_SIZE = 256,
  JH_UF2_FLAG_FAMILY = 0x2000,
  JH_UF2_FLAG_EXTENSION = 0x8000
};

/* The family of blocks that name absolute flash addresses on RP2350. */
#define JH_UF2_FAMILY_ABSOLUTE UINT32_C(0xe48bff57)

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

/* The block picotool puts in front of an RP2350 image for erratum
 * RP2350-E10: a page of 0xEF in the ABSOLUTE family, tagged to be ignored.
 * The ROM of an RP2350 A2 writes the page where the block points all the
 * same. It is block 0 of 2, apart from the numbering of the image. */
static inline bool jh_uf2_rp2350_e10(const uint8_t *block) {
  if (jh_load_le32(block + 28) != JH_UF2_FAMILY_ABSOLUTE ||
      jh_load_le32(block + 8) != (JH_UF2_FLAG_FAMILY | JH_UF2_FLAG_EXTENSION) ||
      jh_load_le32(block + 16) != JH_UF2_RP_PAGE_SIZE ||
      !jh_uf2_rp2_ignored(block))
    return false;
  for (size_t i = JH_UF2_DATA_OFFSET;
       i < JH_UF2_DATA_OFFSET + JH_UF2_RP_PAGE_SIZE; ++i)
    if (block[i] != 0xef)
      return false;
  return true;
}

#endif
