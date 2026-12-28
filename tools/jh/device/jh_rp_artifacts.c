#include "jh_rp_artifacts.h"

#include "jh_bootsel.h"
#include "jh_rp_ota_target.h"
#include "jh_uf2.h"

#include <jb/map.h>
#include <jb/sha256.h>
#include <stdio.h>
#include <string.h>

enum {
  RP_SECTOR_SIZE = 4096,
  PAGES_PER_SECTOR = RP_SECTOR_SIZE / JH_UF2_RP_PAGE_SIZE,
  RP_APPLICATION_MAX = 32 * 1024 * 1024
};

typedef struct {
  const uint8_t *block;
  size_t order;
} uf2_page_t;

typedef struct {
  jb_map_t data;
  /* The A2 workaround may target the same address as a firmware page. */
  const uint8_t *e10;
} uf2_pages_t;

typedef struct {
  uint32_t first, last, first_outside;
  size_t count, outside;
} uf2_range_t;

static hal_status_t file_error(jh_failure_t *failure, hal_status_t status,
                               int exit_code, const char *path,
                               const char *detail) {
  return jh_fail(failure, status, exit_code,
                 JH_PARTS(jh_span(path), jh_span(": "), jh_span(detail)));
}

static hal_status_t write_artifact(const char *path, const uint8_t *bytes,
                                   size_t size, jh_failure_t *failure) {
  bool changed;
  const hal_status_t status =
      jb_file_write_atomic(path, bytes, size, false, &changed);
  return status == HAL_OK ? status
                          : file_error(failure, status, 3, path,
                                       "cannot write firmware artifact");
}

hal_status_t jh_rp_package_ota(const char *binary, const char *output,
                               const char *target, uint32_t program_offset,
                               uint32_t generation, const char *version,
                               jh_failure_t *failure) {
  jh_ota_image_manifest_t manifest = {.target = jh_rp_ota_target(target),
                                      .program_offset = program_offset,
                                      .generation = generation};
  if (manifest.target == JH_OTA_TARGET_UNKNOWN)
    return jh_fail_text(failure, HAL_EINVAL, 2, "unsupported RP OTA target");
  const size_t version_size = strlen(version);
  if (version_size >= sizeof manifest.version)
    return jh_fail_text(failure, HAL_EINVAL, 2,
                        "OTA version must be shorter than 32 UTF-8 bytes");
  jb_file_data_t image = {0};
  hal_status_t status = jb_file_read(binary, RP_APPLICATION_MAX, &image);
  if (status != HAL_OK)
    return file_error(failure, status, 3, binary, "cannot read OTA payload");
  if (image.length == 0) {
    jb_file_release(&image);
    return file_error(failure, HAL_EINVAL, 2, binary, "OTA payload is empty");
  }
  manifest.payload_size = (uint32_t)image.length;
  memcpy(manifest.version, version, version_size);
  jb_sha256_context_t digest;
  jb_sha256_init(&digest);
  jb_sha256_update(&digest, image.data, image.length);
  jb_sha256_final(&digest, manifest.sha256);

  jb_vector_t bytes = {0};
  const size_t size = JH_OTA_IMAGE_HEADER_SIZE + image.length;
  status = jb_vector_init(&bytes, 1, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_vector_resize(&bytes, size);
  if (status == HAL_OK)
    status = jh_ota_image_manifest_encode(&manifest, jb_vector_data(&bytes));
  if (status == HAL_OK) {
    uint8_t *container = jb_vector_data(&bytes);
    memcpy(container + JH_OTA_IMAGE_HEADER_SIZE, image.data, image.length);
    status = write_artifact(output, container, size, failure);
  } else
    status = jh_fail_storage(failure, status);
  jb_vector_destroy(&bytes);
  jb_file_release(&image);
  return status;
}

static int compare_address(const void *left, const void *right, void *context) {
  (void)context;
  const uint32_t a = *(const uint32_t *)left, b = *(const uint32_t *)right;
  return (a > b) - (a < b);
}

static bool same_page(const uint8_t *a, const uint8_t *b) {
  /* The sequence and block count depend on the input file, not its pages. */
  return memcmp(a, b, 20) == 0 &&
         memcmp(a + 28, b + 28, JH_UF2_BLOCK_SIZE - 28) == 0;
}

static hal_status_t record_page(jb_map_t *pages, const uint8_t *block,
                                bool merging, const char *path,
                                jh_failure_t *failure) {
  const uint32_t address = jh_load_le32(block + 12);
  const uf2_page_t page = {block, jb_map_size(pages)};
  hal_status_t status = merging ? jb_map_insert(pages, &address, &page)
                                : jb_map_upsert(pages, &address, &page);
  if (status == HAL_EEXIST) {
    const void *previous = NULL;
    status = jb_map_find_const(pages, &address, &previous);
    if (status == HAL_OK &&
        !same_page(((const uf2_page_t *)previous)->block, block)) {
      char detail[64];
      (void)snprintf(detail, sizeof detail, "overlapping UF2 block at 0x%08lx",
                     (unsigned long)address);
      return file_error(failure, HAL_EPROTO, 1, path, detail);
    }
  }
  return status == HAL_OK ? status : jh_fail_storage(failure, status);
}

static hal_status_t read_pages(const char *path, bool merging,
                               uf2_pages_t *pages, jb_file_data_t *image,
                               jh_failure_t *failure) {
  hal_status_t status = jb_file_read(path, JH_BOOTSEL_MAX_BYTES, image);
  if (status != HAL_OK)
    return file_error(failure, status, 3, path, "cannot read UF2 artifact");
  if (image->length % JH_UF2_BLOCK_SIZE != 0)
    return file_error(failure, HAL_EPROTO, 1, path,
                      "UF2 size is not a multiple of 512 bytes");

  const uint8_t *e10 = NULL;
  for (size_t offset = 0; offset < image->length; offset += JH_UF2_BLOCK_SIZE) {
    const uint8_t *block = image->data + offset;
    if (!jh_uf2_has_magic(block))
      return file_error(failure, HAL_EPROTO, 1, path, "invalid UF2 block");
    const uint32_t address = jh_load_le32(block + 12);
    const uint32_t size = jh_load_le32(block + 16);
    char detail[112];
    if (address % JH_UF2_RP_PAGE_SIZE != 0) {
      (void)snprintf(detail, sizeof detail, "unaligned UF2 address 0x%08lx",
                     (unsigned long)address);
      return file_error(failure, HAL_EPROTO, 1, path, detail);
    }
    if (size != JH_UF2_RP_PAGE_SIZE) {
      (void)snprintf(detail, sizeof detail,
                     "unsupported UF2 payload size %lu at 0x%08lx",
                     (unsigned long)size, (unsigned long)address);
      return file_error(failure, HAL_EPROTO, 1, path, detail);
    }

    if (jh_uf2_rp2_ignored(block)) {
      if (!jh_uf2_rp2350_e10(block))
        return file_error(failure, HAL_EPROTO, 1, path,
                          "unsupported RP2-ignore block in UF2 input");
      if (e10 != NULL)
        return file_error(failure, HAL_EPROTO, 1, path,
                          "multiple RP2350-E10 blocks");
      e10 = block;
      continue;
    }
    status = record_page(&pages->data, block, merging, path, failure);
    if (status != HAL_OK)
      return status;
  }
  /* Each input may have one E10 block. Prefer the bootloader's when merging. */
  if (pages->e10 == NULL)
    pages->e10 = e10;
  return HAL_OK;
}

static const uf2_page_t *current_page(const jb_map_iter_t *iterator,
                                      uint32_t *address) {
  const void *key, *value;
  if (jb_map_iter_get(iterator, &key, &value) != HAL_OK)
    return NULL;
  *address = *(const uint32_t *)key;
  return value;
}

static uf2_range_t written_range(const jb_map_t *pages, uint64_t end) {
  uf2_range_t range = {0};
  jb_map_iter_t iterator = {0};
  (void)jb_map_first(pages, &iterator);
  uint32_t address;
  while (current_page(&iterator, &address) != NULL) {
    if (range.count == 0)
      range.first = address;
    ++range.count;
    range.last = address;
    if ((uint64_t)address + JH_UF2_RP_PAGE_SIZE > end) {
      if (range.outside == 0)
        range.first_outside = address;
      ++range.outside;
    }
    (void)jb_map_next(&iterator);
  }
  return range;
}

static hal_status_t append_block(jb_vector_t *blocks, const uint8_t *block) {
  if (jb_vector_size(blocks) >= JH_BOOTSEL_MAX_BYTES / JH_UF2_BLOCK_SIZE)
    return HAL_EOVERFLOW;
  return jb_vector_append(blocks, block, 1);
}

/* The ROM ends a transfer where the family changes. */
static hal_status_t check_one_family(const jb_map_t *pages,
                                     jh_failure_t *failure) {
  jb_map_iter_t iterator = {0};
  (void)jb_map_first(pages, &iterator);
  uint32_t address, family = 0, flag = 0;
  bool first = true;
  const uf2_page_t *page;
  while ((page = current_page(&iterator, &address)) != NULL) {
    const uint32_t tagged = jh_load_le32(page->block + 8) & JH_UF2_FLAG_FAMILY;
    const uint32_t id = tagged ? jh_load_le32(page->block + 28) : 0u;
    (void)jb_map_next(&iterator);
    if (!first && (tagged != flag || id != family)) {
      char detail[112];
      (void)snprintf(detail, sizeof detail,
                     "the UF2 inputs mix families: 0x%08lx, then 0x%08lx at "
                     "0x%08lx",
                     (unsigned long)family, (unsigned long)id,
                     (unsigned long)address);
      return jh_fail_text(failure, HAL_EPROTO, 1, detail);
    }
    first = false;
    flag = tagged;
    family = id;
  }
  return HAL_OK;
}

/* The pages of one flash sector. */
typedef struct {
  uint32_t address;
  /* The first written block of the sector in input order, the pattern of its
   * padding; NULL without one. */
  const uf2_page_t *model;
  const uint8_t *blocks[PAGES_PER_SECTOR]; /* NULL where no input writes. */
} sector_t;

/* Take the pages of the sector of page, at *address: the page after them. */
static const uf2_page_t *take_sector(jb_map_iter_t *iterator,
                                     const uf2_page_t *page, uint32_t *address,
                                     sector_t *sector) {
  *sector = (sector_t){.address = *address - *address % RP_SECTOR_SIZE};
  do {
    const uint32_t slot = (*address - sector->address) / JH_UF2_RP_PAGE_SIZE;
    sector->blocks[slot] = page->block;
    if (sector->model == NULL || sector->model->order > page->order)
      sector->model = page;
    (void)jb_map_next(iterator);
    page = current_page(iterator, address);
  } while (page != NULL && *address - sector->address < RP_SECTOR_SIZE);
  return page;
}

/* The blocks of sector in address order, with padding for its pages below
 * last that no input writes. */
static hal_status_t append_sector(const sector_t *sector, uint32_t last,
                                  uint32_t e10_address, jb_vector_t *blocks) {
  hal_status_t status = HAL_OK;
  for (uint32_t i = 0; status == HAL_OK && i < PAGES_PER_SECTOR; ++i) {
    const uint32_t at = sector->address + i * JH_UF2_RP_PAGE_SIZE;
    uint8_t padding[JH_UF2_BLOCK_SIZE];
    if (sector->blocks[i] != NULL) {
      status = append_block(blocks, sector->blocks[i]);
    } else if (at < last && at != e10_address) {
      memcpy(padding, sector->model->block, sizeof padding);
      jh_store_le32(padding + 12, at);
      memset(padding + JH_UF2_DATA_OFFSET, 0, JH_UF2_PAYLOAD_MAX);
      status = append_block(blocks, padding);
    }
  }
  return status;
}

static hal_status_t append_sectors(const uf2_pages_t *pages, uf2_range_t range,
                                   jb_vector_t *blocks) {
  jb_map_iter_t iterator = {0};
  (void)jb_map_first(&pages->data, &iterator);
  uint32_t address;
  uint32_t e10_address = UINT32_MAX;
  hal_status_t status = HAL_OK;
  if (pages->e10 != NULL) {
    status = append_block(blocks, pages->e10);
    if (status != HAL_OK)
      return status;
    /* A2 erases the entire sector. Move an old flash-tail workaround
     * into the sector the first image page will erase anyway. */
    e10_address = jh_load_le32(pages->e10 + 12);
    if (e10_address / RP_SECTOR_SIZE != range.first / RP_SECTOR_SIZE) {
      e10_address = range.first;
      uint8_t *first = jb_vector_at(blocks, 0);
      jh_store_le32(first + 12, e10_address);
    }
  }
  const uf2_page_t *page = current_page(&iterator, &address);
  while (status == HAL_OK && page != NULL) {
    sector_t sector;
    page = take_sector(&iterator, page, &address, &sector);
    status = append_sector(&sector, range.last, e10_address, blocks);
  }
  return status;
}

hal_status_t jh_rp_merge_uf2(const char *boot, const char *application,
                             const char *output, jh_failure_t *failure) {
  jb_file_data_t boot_image = {0}, app_image = {0};
  jb_vector_t blocks = {0};
  uf2_pages_t pages = {0};
  hal_status_t status =
      jb_map_init(&pages.data, sizeof(uint32_t), sizeof(uf2_page_t),
                  compare_address, NULL, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_vector_init(&blocks, JH_UF2_BLOCK_SIZE, jb_heap_allocator());
  if (status != HAL_OK)
    (void)jh_fail_storage(failure, status);
  if (status == HAL_OK)
    status = read_pages(boot, true, &pages, &boot_image, failure);
  if (status == HAL_OK)
    status = read_pages(application, true, &pages, &app_image, failure);
  if (status == HAL_OK)
    status = check_one_family(&pages.data, failure);
  if (status == HAL_OK) {
    const uf2_range_t range = written_range(&pages.data, UINT64_MAX);
    if (range.count == 0)
      status =
          jh_fail_text(failure, HAL_EPROTO, 1, "merged UF2 contains no blocks");
    else {
      status = append_sectors(&pages, range, &blocks);
      if (status != HAL_OK)
        (void)jh_fail_storage(failure, status);
    }
  }
  if (status == HAL_OK) {
    const uint32_t count = (uint32_t)jb_vector_size(&blocks);
    const uint32_t ignored = pages.e10 != NULL ? 1u : 0u;
    /* Numbered with the image, an E10 block keeps the RP2350 ROM from
     * restarting the board after the copy. picotool writes it as 0 of 2. */
    for (uint32_t i = 0; i < count; ++i) {
      uint8_t *block = jb_vector_at(&blocks, i);
      jh_store_le32(block + 20, i < ignored ? 0u : i - ignored);
      jh_store_le32(block + 24, i < ignored ? 2u : count - ignored);
    }
    status = write_artifact(output, jb_vector_data(&blocks),
                            (size_t)count * JH_UF2_BLOCK_SIZE, failure);
  }
  jb_vector_destroy(&blocks);
  jb_map_destroy(&pages.data);
  jb_file_release(&app_image);
  jb_file_release(&boot_image);
  return status;
}

hal_status_t jh_rp_check_uf2_range(const char *file, uint32_t start,
                                   uint64_t end, jh_failure_t *failure) {
  if (start % JH_UF2_RP_PAGE_SIZE != 0 || end <= start)
    return jh_fail_text(failure, HAL_EINVAL, 1, "invalid flash range");
  jb_file_data_t image = {0};
  uf2_pages_t pages = {0};
  hal_status_t status =
      jb_map_init(&pages.data, sizeof(uint32_t), sizeof(uf2_page_t),
                  compare_address, NULL, jb_heap_allocator());
  if (status == HAL_OK)
    status = read_pages(file, false, &pages, &image, failure);
  else
    (void)jh_fail_storage(failure, status);
  if (status == HAL_OK) {
    const uf2_range_t range = written_range(&pages.data, end);
    char detail[136] = "";
    if (range.count == 0)
      (void)snprintf(detail, sizeof detail, "no flash pages");
    else if (range.first != start)
      (void)snprintf(detail, sizeof detail,
                     "image starts at 0x%08lx, expected 0x%08lx",
                     (unsigned long)range.first, (unsigned long)start);
    else if (range.outside != 0)
      (void)snprintf(
          detail, sizeof detail,
          "%zu page(s) from 0x%08lx are past the region end 0x%08llx",
          range.outside, (unsigned long)range.first_outside,
          (unsigned long long)end);
    else if (pages.e10 != NULL) {
      const uint32_t address = jh_load_le32(pages.e10 + 12);
      if (address < start || (uint64_t)address + JH_UF2_RP_PAGE_SIZE > end)
        (void)snprintf(detail, sizeof detail,
                       "RP2350-E10 page at 0x%08lx outside the flash region "
                       "would erase a sector on A2",
                       (unsigned long)address);
    }
    if (*detail)
      status = file_error(failure, HAL_EPROTO, 1, file, detail);
  }
  jb_map_destroy(&pages.data);
  jb_file_release(&image);
  return status;
}
