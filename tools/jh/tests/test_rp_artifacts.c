#include "jh_json_file.h"
#include "jh_process_support.h"
#include "jh_test_support.h"

#include <jb/endian.h>
#include <jb/file.h>
#include <jb/filesystem.h>
#include <stdio.h>
#include <string.h>

enum { PAGE = 256, BLOCK = 512, FLASH = 0x10000000 };
#define RP2040_FAMILY UINT32_C(0xe48bff56)
#define ABSOLUTE_FAMILY UINT32_C(0xe48bff57)
#define RP2350_ARM_FAMILY UINT32_C(0xe48bff59)
#define IGNORE_ADDRESS UINT32_C(0x10ffff00)

static const char *jh, *work;

static bool fixture_path(jb_string_t *path, const char *name) {
  return expect(jb_string_init(path, jb_heap_allocator()) == HAL_OK &&
                    jh_path_join(work, name, path) == HAL_OK,
                "form a path in the temporary artifact directory");
}

static bool write_fixture(const char *name, const void *bytes, size_t length) {
  jb_string_t path = {0};
  bool changed;
  const bool ok =
      fixture_path(&path, name) &&
      expect(jb_file_write_atomic(jb_string_data(&path), bytes, length, false,
                                  &changed) == HAL_OK,
             "write artifact fixture");
  jb_string_destroy(&path);
  return ok;
}

static bool read_fixture(const char *name, jb_file_data_t *image) {
  jb_string_t path = {0};
  const bool ok =
      fixture_path(&path, name) &&
      expect(jb_file_read(jb_string_data(&path), 64u * BLOCK, image) == HAL_OK,
             "read complete artifact output");
  jb_string_destroy(&path);
  return ok;
}

static bool run(const char *const *arguments, uint32_t exit_code,
                const char *message) {
  jh_process_capture_t capture = {0};
  const jb_process_options_t process = {.executable = jh,
                                        .arguments = arguments,
                                        .working_directory = work,
                                        .timeout_ms = 10000,
                                        .output = jh_process_capture,
                                        .context = &capture};
  jb_process_result_t child;
  bool ok =
      expect(jb_string_init(&capture.out, jb_heap_allocator()) == HAL_OK &&
                 jb_string_init(&capture.error, jb_heap_allocator()) == HAL_OK,
             "initialize artifact test process output");
  if (ok) {
    ok = expect(jb_process_run(&process, &child) == HAL_OK && child.exited &&
                    child.exit_code == exit_code,
                arguments[1]);
    if (message)
      ok = expect(strstr(jb_string_data(&capture.error), message) != NULL,
                  message) &&
           ok;
    if (!ok)
      (void)fprintf(stderr, "%s", jb_string_data(&capture.error));
  }
  jb_string_destroy(&capture.out);
  jb_string_destroy(&capture.error);
  return ok;
}

static void make_page(uint8_t *block, uint32_t address, uint32_t family,
                      uint8_t fill, uint32_t number, uint32_t count) {
  memset(block, 0, BLOCK);
  jb_store_le32(block, 0x0a324655);
  jb_store_le32(block + 4, 0x9e5d5157);
  jb_store_le32(block + 8, 0x2000);
  jb_store_le32(block + 12, address);
  jb_store_le32(block + 16, PAGE);
  jb_store_le32(block + 20, number);
  jb_store_le32(block + 24, count);
  jb_store_le32(block + 28, family);
  memset(block + 32, fill, PAGE);
  jb_store_le32(block + 508, 0x0ab16f30);
}

static void make_ignore_page(uint8_t *block) {
  make_page(block, IGNORE_ADDRESS, ABSOLUTE_FAMILY, 0xef, 0, 2);
  jb_store_le32(block + 8, 0xa000);
  jb_store_le32(block + 288, 0x9957e304);
}

static void expect_block(const jb_file_data_t *merged, uint32_t index,
                         uint32_t address, uint32_t family, uint8_t fill,
                         const char *message) {
  const uint8_t *block = merged->data + (size_t)index * BLOCK;
  uint8_t payload[PAGE];
  memset(payload, fill, sizeof payload);
  (void)expect(jb_load_le32(block + 12) == address &&
                   jb_load_le32(block + 20) == index &&
                   jb_load_le32(block + 24) == merged->length / BLOCK &&
                   jb_load_le32(block + 28) == family &&
                   memcmp(block + 32, payload, sizeof payload) == 0,
               message);
}

static void merge_uf2(void) {
  uint8_t boot[4 * BLOCK], application[3 * BLOCK];
  make_ignore_page(boot);
  make_page(boot + BLOCK, FLASH + 0x100u, ABSOLUTE_FAMILY, 0x81, 2, 3);
  make_page(boot + 2 * BLOCK, FLASH, RP2350_ARM_FAMILY, 0x80, 1, 3);
  make_page(boot + 3 * BLOCK, FLASH + 0x2000u, RP2350_ARM_FAMILY, 0x82, 0, 3);
  make_ignore_page(application);
  make_page(application + BLOCK, FLASH + 0x4000u, RP2350_ARM_FAMILY, 0xc0, 0,
            2);
  make_page(application + 2 * BLOCK, FLASH + 0x4100u, RP2350_ARM_FAMILY, 0xc1,
            1, 2);
  const char *const merge[] = {"artifact", "merge-uf2",       "--boot",
                               "boot.uf2", "--application",   "application.uf2",
                               "--output", "application.uf2", NULL};
  if (!write_fixture("boot.uf2", boot, sizeof boot) ||
      !write_fixture("application.uf2", application, sizeof application) ||
      !run(merge, 0, NULL))
    return;

  jb_file_data_t merged = {0};
  if (read_fixture("application.uf2", &merged) &&
      expect(merged.length == 35u * BLOCK,
             "pad two touched sectors, leave the untouched and tail unpadded,"
             " and keep one E10 marker")) {
    expect_block(&merged, 0, FLASH, RP2350_ARM_FAMILY, 0x80,
                 "sort input pages");
    expect_block(&merged, 1, FLASH + 0x100u, ABSOLUTE_FAMILY, 0x81,
                 "retain the original family and payload");
    for (uint32_t i = 2; i < 16; ++i)
      expect_block(&merged, i, FLASH + i * PAGE, ABSOLUTE_FAMILY, 0,
                   "padding uses the first input page of the sector");
    (void)expect(jb_load_le32(merged.data + 2 * BLOCK + 8) == 0x2000 &&
                     jb_load_le32(merged.data + 2 * BLOCK + 288) == 0,
                 "padding keeps flash flags and clears extension bytes");
    expect_block(&merged, 16, FLASH + 0x2000u, RP2350_ARM_FAMILY, 0x82,
                 "do not pad the untouched sector");
    for (uint32_t i = 1; i < 16; ++i)
      expect_block(&merged, 16 + i, FLASH + 0x2000u + i * PAGE,
                   RP2350_ARM_FAMILY, 0, "complete a partial sector");
    expect_block(&merged, 32, FLASH + 0x4000u, RP2350_ARM_FAMILY, 0xc0,
                 "application starts at the linked address");
    expect_block(&merged, 33, FLASH + 0x4100u, RP2350_ARM_FAMILY, 0xc1,
                 "last flash page ends padding");
    expect_block(&merged, 34, IGNORE_ADDRESS, ABSOLUTE_FAMILY, 0xef,
                 "E10 is preserved at its absolute address");
    (void)expect(jb_load_le32(merged.data + 34 * BLOCK + 288) == 0x9957e304,
                 "E10 block keeps its ignore extension");
    (void)run((const char *const[]){"bootsel", "validate", "--file",
                                    "application.uf2", NULL},
              0, NULL);
    jb_store_le32(merged.data + BLOCK + 20, 0);
    (void)write_fixture("bad-sequence.uf2", merged.data, merged.length);
    jb_store_le32(merged.data + BLOCK + 20, 1);
    (void)run((const char *const[]){"bootsel", "validate", "--file",
                                    "bad-sequence.uf2", NULL},
              6, "duplicates global sequence number 0");
    make_page(boot, FLASH + 0x4000u, RP2350_ARM_FAMILY, 0x11, 0, 1);
    (void)write_fixture("boot.uf2", boot, BLOCK);
    (void)run(merge, 1, "overlapping UF2 block at 0x10004000");
    jb_file_data_t retained = {0};
    if (read_fixture("application.uf2", &retained))
      (void)expect(retained.length == merged.length &&
                       memcmp(merged.data, retained.data, merged.length) == 0,
                   "failed merge leaves the previous application intact");
    jb_file_release(&retained);
  }
  jb_file_release(&merged);
}

static void range_case(const uint8_t *image, size_t length, const char *start,
                       const char *end, uint32_t exit_code, const char *error) {
  if (write_fixture("range.uf2", image, length))
    (void)run((const char *const[]){"artifact", "check-uf2-range", "--file",
                                    "range.uf2", "--start", start, "--end", end,
                                    NULL},
              exit_code, error);
}

static void check_range(void) {
  uint8_t image[3 * BLOCK];
  const char *start = "0x10004000", *end = "0x10006000";
  make_ignore_page(image);
  make_page(image + BLOCK, FLASH + 0x5f00u, RP2350_ARM_FAMILY, 1, 1, 2);
  make_page(image + 2 * BLOCK, FLASH + 0x4000u, RP2350_ARM_FAMILY, 2, 0, 2);
  range_case(image, sizeof image, start, end, 0, NULL);
  range_case(image, sizeof image, start, "0x10005fff", 1,
             "past the region end");
  range_case(image, sizeof image, "0x10004001", end, 1, "invalid flash range");
  range_case(image, BLOCK, start, end, 1, "no flash pages");
  range_case(image, BLOCK - 1, start, end, 1, "not a multiple of 512");
  make_page(image, FLASH, RP2040_FAMILY, 3, 0, 1);
  range_case(image, BLOCK, start, end, 1, "expected 0x10004000");
  jb_store_le32(image + 12, FLASH + 0x4001u);
  range_case(image, BLOCK, start, end, 1, "unaligned UF2 address");
  jb_store_le32(image + 12, FLASH + 0x4000u);
  range_case(image, BLOCK, start, end, 0, NULL);
  jb_store_le32(image + 16, PAGE - 1);
  range_case(image, BLOCK, start, end, 1, "unsupported UF2 payload size");
  jb_store_le32(image + 508, 0);
  range_case(image, BLOCK, start, end, 1, "invalid UF2 block");
}

static void package_ota(void) {
  /* The expected digest is SHA-256("abc"). CRC32 covers the first 156 bytes
   * of the header, including the three UTF-8 bytes of the version text. */
  static const uint8_t expected[163] = {
      'J',         'H',         'O',      'T',
      'A',         '1',         13,       10,
      1,           0,           160,      0,
      2,           [17] = 0x40, [20] = 3, [24] = 123,
      [32] = 0xba, 0x78,        0x16,     0xbf,
      0x8f,        0x01,        0xcf,     0xea,
      0x41,        0x41,        0x40,     0xde,
      0x5d,        0xae,        0x22,     0x23,
      0xb0,        0x03,        0x61,     0xa3,
      0x96,        0x17,        0x7a,     0x9c,
      0xb4,        0x10,        0xff,     0x61,
      0xf2,        0x00,        0x15,     0xad,
      [64] = 'v',  0xc5,        0xbc,     [156] = 0x4b,
      0xe3,        0x87,        0xe5,     'a',
      'b',         'c'};
  const char *package[] = {
      "artifact",        "package-ota",  "--file",
      "application.bin", "--output",     "application.ota",
      "--target",        "rp2350-arm",   "--program-offset",
      "0x4000",          "--generation", "123",
      "--image-version", "vż",           NULL};
  if (!write_fixture("application.bin", "abc", 3) || !run(package, 0, NULL))
    return;
  jb_file_data_t result = {0};
  if (read_fixture("application.ota", &result))
    (void)expect(result.length == sizeof expected &&
                     memcmp(result.data, expected, sizeof expected) == 0,
                 "unsigned OTA container matches wire header and payload");
  jb_file_release(&result);
  package[13] = "123456789012345678901234567890ż";
  (void)run(package, 2, "shorter than 32 UTF-8 bytes");
  package[13] = "x";
  (void)write_fixture("application.bin", NULL, 0);
  (void)run(package, 2, "OTA payload is empty");
}

int main(int argc, char **argv) {
  jb_temp_dir_t *temporary = NULL;
  if (argc != 3 || jb_temp_dir_create(argv[1], &temporary) != HAL_OK)
    return 2;
  work = jb_temp_dir_path(temporary);
  jh = argv[2];
  merge_uf2();
  check_range();
  package_ota();
  (void)expect(jb_temp_dir_remove(&temporary) == HAL_OK,
               "remove the temporary artifact directory");
  return expect_exit_status();
}
