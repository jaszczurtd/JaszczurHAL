#ifndef JH_TEST_UF2_H
#define JH_TEST_UF2_H

#include <jb/endian.h>
#include <jb/file.h>
#include <string.h>

static inline void make_block(unsigned char *block, uint32_t flags,
                              uint32_t family, uint32_t number,
                              uint32_t declared) {
  memset(block, 0, 512);
  jb_store_le32(block, 0x0a324655);
  jb_store_le32(block + 4, 0x9e5d5157);
  jb_store_le32(block + 8, flags);
  jb_store_le32(block + 16, 256);
  jb_store_le32(block + 20, number);
  jb_store_le32(block + 24, declared);
  jb_store_le32(block + 28, family);
  jb_store_le32(block + 508, 0x0ab16f30);
}

static inline bool write_test_uf2(const char *path, uint32_t family,
                                  const char *label) {
  unsigned char page[512];
  bool changed;
  if (strlen(label) >= 256)
    return false;
  make_block(page, 0x2000, family, 0, 1);
  memcpy(page + 32, label, strlen(label));
  return jb_file_write_atomic(path, page, sizeof page, false, &changed) ==
         HAL_OK;
}

#endif
