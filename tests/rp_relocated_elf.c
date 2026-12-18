/* A relocated RP2350 ELF. Code starts after the boot image and the second
 * core's stack is in scratch RAM, outside RP2040 SRAM. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static void word(uint8_t *p, uint32_t value) {
  for (unsigned i = 0; i < 4; ++i)
    p[i] = (uint8_t)(value >> (8 * i));
}

int main(int argc, char **argv) {
  if (argc != 3)
    return 1;
  uint8_t bytes[512] = {127, 'E', 'L', 'F', 1, 1, 1};
  const uint32_t fields[] = {2u | ((uint32_t)atoi(argv[2]) << 16),
                             1,
                             0x10004001,
                             52,
                             0,
                             0,
                             52 | (32u << 16),
                             2 | (40u << 16),
                             0,
                             1,
                             256,
                             0x10004000,
                             0x10004000,
                             256,
                             256,
                             5,
                             256,
                             1,
                             0,
                             0x20080000,
                             0x20080000,
                             0,
                             2048,
                             6,
                             256};
  for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i)
    word(bytes + 16 + i * 4, fields[i]);
  for (size_t i = 0; i < 256; ++i)
    bytes[256 + i] = (uint8_t)i;
  FILE *out = fopen(argv[1], "wb");
  if (!out)
    return 1;
  size_t written = fwrite(bytes, 1, sizeof(bytes), out);
  return fclose(out) || written != sizeof(bytes);
}
