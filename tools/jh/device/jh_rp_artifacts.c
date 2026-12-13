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

static hal_status_t read_pages(const char *path, bool merging, jb_map_t *pages,
                               jb_file_data_t *image, jh_failure_t *failure) {
  hal_status_t status = jb_file_read(path, JH_BOOTSEL_MAX_BYTES, image);
  if (status != HAL_OK)
    return file_error(failure, status, 3, path, "cannot read UF2 artifact");
  if (image->length % JH_UF2_BLOCK_SIZE != 0)
    return file_error(failure, HAL_EPROTO, 1, path,
                      "UF2 size is not a multiple of 512 bytes");

  size_t order = jb_map_size(pages);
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

    const uf2_page_t page = {block, order};
    status = merging ? jb_map_insert(pages, &address, &page)
                     : jb_map_upsert(pages, &address, &page);
    if (status == HAL_EEXIST) {
      const void *previous = NULL;
      status = jb_map_find_const(pages, &address, &previous);
      if (status == HAL_OK &&
          !same_page(((const uf2_page_t *)previous)->block, block)) {
        (void)snprintf(detail, sizeof detail,
                       "overlapping UF2 block at 0x%08lx",
                       (unsigned long)address);
        return file_error(failure, HAL_EPROTO, 1, path, detail);
      }
    } else
      ++order;
    if (status != HAL_OK)
      return jh_fail_storage(failure, status);
  }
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
  const uf2_page_t *page;
  while ((page = current_page(&iterator, &address)) != NULL) {
    if (!jh_uf2_rp2_ignored(page->block)) {
      if (range.count == 0)
        range.first = address;
      ++range.count;
      range.last = address;
      if ((uint64_t)address + JH_UF2_RP_PAGE_SIZE > end) {
        if (range.outside == 0)
          range.first_outside = address;
        ++range.outside;
      }
    }
    (void)jb_map_next(&iterator);
  }
  return range;
}

static hal_status_t append_sectors(const jb_map_t *pages, uint32_t last,
                                   jb_vector_t *blocks) {
  jb_map_iter_t iterator = {0};
  (void)jb_map_first(pages, &iterator);
  uint32_t address;
  const uf2_page_t *page = current_page(&iterator, &address);
  while (page != NULL) {
    const uint32_t sector = address - address % RP_SECTOR_SIZE;
    const uf2_page_t *model = NULL;
    const uint8_t *originals[PAGES_PER_SECTOR] = {0};
    do {
      originals[(address - sector) / JH_UF2_RP_PAGE_SIZE] = page->block;
      /* Use the first written block from this sector in input order. */
      if (!jh_uf2_rp2_ignored(page->block) &&
          (model == NULL || model->order > page->order))
        model = page;
      (void)jb_map_next(&iterator);
      page = current_page(&iterator, &address);
    } while (page != NULL && address - sector < RP_SECTOR_SIZE);

    for (uint32_t i = 0; i < PAGES_PER_SECTOR; ++i) {
      const uint32_t at = sector + i * JH_UF2_RP_PAGE_SIZE;
      const uint8_t *original = originals[i];
      uint8_t padding[JH_UF2_BLOCK_SIZE];
      if (original == NULL) {
        if (model == NULL || at >= last)
          continue;
        memcpy(padding, model->block, sizeof padding);
        jh_store_le32(padding + 12, at);
        memset(padding + JH_UF2_DATA_OFFSET, 0, JH_UF2_PAYLOAD_MAX);
        original = padding;
      }
      if (jb_vector_size(blocks) >= JH_BOOTSEL_MAX_BYTES / JH_UF2_BLOCK_SIZE)
        return HAL_EOVERFLOW;
      const hal_status_t status = jb_vector_append(blocks, original, 1);
      if (status != HAL_OK)
        return status;
    }
  }
  return HAL_OK;
}

hal_status_t jh_rp_merge_uf2(const char *boot, const char *application,
                             const char *output, jh_failure_t *failure) {
  jb_file_data_t boot_image = {0}, app_image = {0};
  jb_vector_t blocks = {0};
  jb_map_t pages = {0};
  hal_status_t status =
      jb_map_init(&pages, sizeof(uint32_t), sizeof(uf2_page_t), compare_address,
                  NULL, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_vector_init(&blocks, JH_UF2_BLOCK_SIZE, jb_heap_allocator());
  if (status != HAL_OK)
    (void)jh_fail_storage(failure, status);
  if (status == HAL_OK)
    status = read_pages(boot, true, &pages, &boot_image, failure);
  if (status == HAL_OK)
    status = read_pages(application, true, &pages, &app_image, failure);
  if (status == HAL_OK) {
    const uf2_range_t range = written_range(&pages, UINT64_MAX);
    if (range.count == 0)
      status =
          jh_fail_text(failure, HAL_EPROTO, 1, "merged UF2 contains no blocks");
    else {
      status = append_sectors(&pages, range.last, &blocks);
      if (status != HAL_OK)
        (void)jh_fail_storage(failure, status);
    }
  }
  if (status == HAL_OK) {
    const uint32_t count = (uint32_t)jb_vector_size(&blocks);
    for (uint32_t i = 0; i < count; ++i) {
      uint8_t *block = jb_vector_at(&blocks, i);
      jh_store_le32(block + 20, i);
      jh_store_le32(block + 24, count);
    }
    status = write_artifact(output, jb_vector_data(&blocks),
                            (size_t)count * JH_UF2_BLOCK_SIZE, failure);
  }
  jb_vector_destroy(&blocks);
  jb_map_destroy(&pages);
  jb_file_release(&app_image);
  jb_file_release(&boot_image);
  return status;
}

hal_status_t jh_rp_check_uf2_range(const char *file, uint32_t start,
                                   uint64_t end, jh_failure_t *failure) {
  if (start % JH_UF2_RP_PAGE_SIZE != 0 || end <= start)
    return jh_fail_text(failure, HAL_EINVAL, 1, "invalid flash range");
  jb_file_data_t image = {0};
  jb_map_t pages = {0};
  hal_status_t status =
      jb_map_init(&pages, sizeof(uint32_t), sizeof(uf2_page_t), compare_address,
                  NULL, jb_heap_allocator());
  if (status == HAL_OK)
    status = read_pages(file, false, &pages, &image, failure);
  else
    (void)jh_fail_storage(failure, status);
  if (status == HAL_OK) {
    const uf2_range_t range = written_range(&pages, end);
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
    if (*detail)
      status = file_error(failure, HAL_EPROTO, 1, file, detail);
  }
  jb_map_destroy(&pages);
  jb_file_release(&image);
  return status;
}
