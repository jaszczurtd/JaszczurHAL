#include "hal/core/jh_endian.h"
#include "jh_bootsel.h"
#include "jh_json_file.h"
#include "jh_test_support.h"
#include "jh_test_uf2.h"
#include <stdio.h>
#include <string.h>

static const char *artifact;
static unsigned char image[4 * 512];

static bool save(size_t size) {
  bool changed;
  return expect(jb_file_write_atomic(artifact, image, size, false, &changed) ==
                    HAL_OK,
                "write the UF2 fixture");
}

static void validate(size_t size, const char *error) {
  if (!save(size))
    return;
  jb_file_data_t contents = {0};
  jh_failure_t failure = {0};
  jh_failure_init(&failure);
  const hal_status_t status =
      jh_bootsel_image(artifact, JH_BOOTSEL_MAX_BYTES, &contents, &failure);
  if (error) {
    (void)expect(status == HAL_EPROTO && failure.exit_code == 6 &&
                     strstr(jb_string_data(&failure.message), error) != NULL &&
                     !contents.data,
                 error);
  } else {
    (void)expect(status == HAL_OK && contents.length == size &&
                     !memcmp(contents.data, image, size),
                 "the validated snapshot holds all input bytes");
  }
  jb_file_release(&contents);
  jh_failure_destroy(&failure);
}

static void make_e10(unsigned char *block) {
  make_block(block, 0xa000, 0xe48bff57, 0, 2);
  memset(block + 32, 0xef, 256);
  jh_store_le32(block + 288, 0x9957e304);
}

static void check_firmware(size_t size, const char *target, bool accept) {
  if (!save(size))
    return;
  jb_file_data_t contents = {0};
  jh_failure_t failure = {0};
  jh_failure_init(&failure);
  const hal_status_t status = jh_bootsel_firmware(
      artifact, jh_bootsel_family(target), &contents, &failure);
  (void)expect(accept ? status == HAL_OK && contents.length == size &&
                            !memcmp(contents.data, image, size)
                      : status == HAL_EPROTO && !contents.data,
               target);
  jb_file_release(&contents);
  jh_failure_destroy(&failure);
}

static void firmware_families(void) {
  make_block(image, 0x2000, 0xe48bff56, 0, 1);
  check_firmware(512, "rp2040", true);
  check_firmware(512, "rp2350-arm", false);
  make_e10(image);
  make_block(image + 512, 0x2000, 0xe48bff59, 0, 1);
  check_firmware(1024, "rp2350-arm", true);
  check_firmware(1024, "rp2350-riscv", false);
  make_block(image + 512, 0x2000, 0xe48bff5a, 0, 1);
  check_firmware(1024, "rp2350-riscv", true);
  check_firmware(1024, "rp2350-arm", false);
  make_block(image + 512, 0x2000, 0xe48bff56, 0, 1);
  check_firmware(1024, "rp2040", false);
  make_block(image, 0x2000, 0xe48bff59, 0, 1);
  check_firmware(1024, "rp2350-arm", false);
  make_block(image, 0, 0xe48bff59, 0, 1);
  check_firmware(512, "rp2350-arm", false);
  make_block(image, 0x2000, 0xe48bff5b, 0, 1);
  check_firmware(512, "rp2350-arm", false);
}

static void family_order(void) {
  make_block(image, 0x2000, 0xe48bff57, 0, 2);
  make_block(image + 512, 0x2000, 0xe48bff59, 0, 2);
  make_block(image + 1024, 0x2000, 0xe48bff57, 1, 2);
  make_block(image + 1536, 0x2000, 0xe48bff59, 1, 2);
  validate(sizeof image, "contains 1 before the family changes");

  make_block(image + 512, 0x2000, 0xe48bff57, 1, 2);
  make_block(image + 1024, 0x2000, 0xe48bff59, 0, 2);
  validate(sizeof image, NULL);

  /* The universal Pico examples defer the last RP2040 block until the end. */
  make_block(image, 0x2000, 0xe48bff56, 0, 2);
  make_e10(image + 512);
  make_block(image + 1024, 0x2000, 0xe48bff59, 0, 1);
  make_block(image + 1536, 0x2000, 0xe48bff56, 1, 2);
  validate(sizeof image, NULL);

  make_block(image, 0x2000, 0xe48bff59, 0, 2);
  make_block(image + 1024, 0x2000, 0xe48bff59, 1, 2);
  validate(1536, "RP2350-E10 must precede the RP2350 image");

  make_e10(image);
  make_block(image + 1024, 0x2000, 0xe48bff59, 0, 1);
  validate(1536, "multiple RP2350-E10 blocks");
}

static void images(void) {
  validate(0, "artifact is empty");
  make_block(image, 0, 0, 1, 2);
  make_block(image + 512, 0, 123, 0, 2);
  validate(1023, "not a multiple of 512");
  validate(512, "declares 2 blocks but contains 1");
  validate(1024,
           NULL); /* Out-of-order untagged blocks; family field ignored. */
  image[508] = 0;
  validate(1024, "block 0 has invalid UF2 magic");
  make_block(image, 0, 0, 1, 2);
  jh_store_le32(image + 16, 477);
  validate(1024, "invalid payload size 477");
  jh_store_le32(image + 16, 0);
  validate(1024, "invalid payload size 0");
  jh_store_le32(image + 16, 476);
  validate(1024, NULL);
  jh_store_le32(image + 20, 2);
  validate(1024, "invalid sequence number 2");
  jh_store_le32(image + 20, 0);
  validate(1024, "block 1 duplicates sequence number 0");
  jh_store_le32(image + 512 + 24, 3);
  validate(1024, "changes its UF2 group block count");
  make_block(image, 0x2000, UINT32_MAX, 0, 1);
  make_block(image + 512, 0, UINT32_MAX, 0, 1);
  validate(1024, NULL); /* Two independent numbering spaces. */
  /* The ROM ends a transfer where the family changes, so one numbering over
   * two families never completes. */
  make_block(image, 0x2000, 0xe48bff56, 1, 2);
  make_block(image + 512, 0x2000, 0xe48bff59, 0, 2);
  validate(1024, "declares 2 blocks but contains 1");
  /* The ROM skips NOT_MAIN_FLASH blocks: one of them programs nothing. */
  make_block(image, 0x2001, 0xe48bff56, 0, 1);
  validate(512, "no programmable UF2 blocks");
  make_block(image, 0x2001, 0xe48bff56, 0, 2);
  make_block(image + 512, 0x2000, 0xe48bff56, 1, 2);
  validate(1024, NULL);
  make_block(image, 0x1000, 256, 0, 1); /* FILE_CONTAINER uses a file offset. */
  validate(512, "no programmable UF2 blocks");
  make_block(image, 0x3000, 0xe48bff56, 0, 2);
  make_block(image + 512, 0x2001, 0xe48bff56, 1, 2);
  validate(1024, "no programmable UF2 blocks");
  make_block(image + 512, 0x2000, 0xe48bff56, 1, 2);
  validate(1024, NULL); /* A numbered container plus a real flash block. */
  make_block(image, 0xa000, 0xe48bff59, 0, 1);
  jh_store_le32(image + 288, 0x9957e304);
  validate(512, "unsupported RP2-ignore block");
  make_e10(image);
  validate(512, "no programmable UF2 blocks");
  make_block(image + 512, 0x2000, 0xe48bff59, 0, 1);
  validate(1024, NULL);
  /* Numbered with the image, it leaves an RP2350 in BOOTSEL after the copy. */
  jh_store_le32(image + 20, 1);
  jh_store_le32(image + 512 + 24, 2);
  validate(1024, "numbers the RP2350-E10 block with the image");
  jh_store_le32(image + 20, 0);
  jh_store_le32(image + 512 + 24, 1);
  image[287] = 0;
  validate(1024, "unsupported RP2-ignore block");
}

static void inventory_order(void) {
  jb_vector_t records = {0}, before = {0};
  jh_bootsel_selection_t selection = {0};
  if (expect(jh_bootsel_volumes_init(&records) == HAL_OK &&
                 jh_bootsel_volumes_init(&before) == HAL_OK &&
                 jh_bootsel_add(&records, "/dev/z", NULL, NULL, "RP2350",
                                "vfat") == HAL_OK &&
                 jh_bootsel_add(&records, NULL, "/a-b", NULL, NULL, NULL) ==
                     HAL_OK &&
                 jh_bootsel_add(&records, "/dev/b", "/a/b", NULL, "RPI-RP2",
                                "FAT") == HAL_OK &&
                 jh_bootsel_add(&before, "/dev/z", NULL, NULL, NULL, NULL) ==
                     HAL_OK &&
                 jh_bootsel_select(&records, NULL, &before, &selection) ==
                     HAL_OK &&
                 jb_vector_size(&selection.candidates) == 2 &&
                 jb_vector_size(&selection.rows) == 2,
             "mounted and mount-only inventory with an excluded unmounted "
             "block")) {
    (void)expect_text(jb_string_data(jh_list_at(&selection.candidates, 0)),
                      "/a/b", "candidate order by path component");
    (void)expect_text(jb_string_data(jh_list_at(&selection.candidates, 1)),
                      "/a-b", "mount-only candidate");
    (void)expect(*(const size_t *)jb_vector_const_at(&selection.rows, 0) == 1,
                 "inventory rows sort by casefolded display text");
  }
  jh_bootsel_selection_destroy(&selection);
  jh_bootsel_volumes_destroy(&before);
  jh_bootsel_volumes_destroy(&records);
}

static void snapshot_mount_only(void) {
  /* A drive the automounter alone reported before the touch has no device
   * path to compare. Its mount excludes every later row at that mount. */
  jb_vector_t records = {0}, before = {0};
  jh_bootsel_selection_t selection = {0};
  if (expect(jh_bootsel_volumes_init(&records) == HAL_OK &&
                 jh_bootsel_volumes_init(&before) == HAL_OK &&
                 jh_bootsel_add(&before, NULL, "/media/u/RPI-RP2", NULL, NULL,
                                NULL) == HAL_OK &&
                 jh_bootsel_add(&before, "/dev/sdx1", "/media/u/RP2350", NULL,
                                "RP2350", "vfat") == HAL_OK &&
                 jh_bootsel_add(&records, NULL, "/media/u/RPI-RP2", NULL, NULL,
                                NULL) == HAL_OK &&
                 jh_bootsel_add(&records, "/dev/sdy1", "/media/u/RPI-RP2", NULL,
                                "RPI-RP2", "vfat") == HAL_OK &&
                 jh_bootsel_add(&records, NULL, "/media/u/RP2350", NULL, NULL,
                                NULL) == HAL_OK &&
                 jh_bootsel_add(&records, NULL, "/media/u/RPI-RP2350", NULL,
                                NULL, NULL) == HAL_OK &&
                 jh_bootsel_select(&records, NULL, &before, &selection) ==
                     HAL_OK,
             "select after a snapshot with mount-only drives") &&
      expect(jb_vector_size(&selection.candidates) == 1 &&
                 jb_vector_size(&selection.rows) == 1,
             "drives known before the touch only by their mount stay "
             "excluded"))
    (void)expect_text(jb_string_data(jh_list_at(&selection.candidates, 0)),
                      "/media/u/RPI-RP2350", "the new mount-only drive");
  jh_bootsel_selection_destroy(&selection);
  jh_bootsel_volumes_destroy(&before);
  jh_bootsel_volumes_destroy(&records);
}

static void destination_names(void) {
  (void)expect(
      jh_bootsel_filename("firmware.uf2") &&
          jh_bootsel_filename("modu\xc5\x82 RP.uf2") &&
          jh_bootsel_filename("COM10.uf2") && !jh_bootsel_filename("") &&
          !jh_bootsel_filename(".") && !jh_bootsel_filename("..") &&
          !jh_bootsel_filename("a:b.uf2") && !jh_bootsel_filename("a/b.uf2") &&
          !jh_bootsel_filename("a\\b.uf2"),
      "portable BOOTSEL destination names");
  /* Long names on FAT: the host driver refuses these characters, invalid
   * UTF-8 and a trailing space, and drops a trailing dot. */
  static const char *const fat[] = {
      "firmware?.uf2", "release*.uf2", "a<b.uf2",   "a>b.uf2", "a\"b.uf2",
      "a|b.uf2",       "a\001b.uf2",   "a\x1f.uf2", "fw.uf2 ", "fw.uf2.",
      "...",           "fw\xff.uf2",   "fw\xc3.uf2"};
  for (size_t i = 0; i < COUNTOF(fat); ++i)
    (void)expect(!jh_bootsel_filename(fat[i]), fat[i]);
  (void)expect(jh_bootsel_filename("fw (1) +a=b,c;d[e]'f.uf2") &&
                   jh_bootsel_filename(" lead.uf2") &&
                   jh_bootsel_filename(".hidden.uf2") &&
                   jh_bootsel_filename("\xf0\x9f\x90\x8a.uf2"),
               "FAT long names keep other printable characters");
#ifdef _WIN32
  (void)expect(
      !jh_bootsel_filename("NUL.uf2") && !jh_bootsel_filename("com1.uf2") &&
          !jh_bootsel_filename("CON .uf2") &&
          !jh_bootsel_filename("LPT\xc2\xb9.uf2") &&
          !jh_bootsel_filename("CONOUT$") && jh_bootsel_filename("CONSOLE.uf2"),
      "Windows refuses reserved DOS device names");
#else
  (void)expect(jh_bootsel_filename("NUL.uf2"),
               "POSIX creates files with DOS device names");
#endif
}

static void snapshot_budget(void) {
  jh_failure_t failure = {0};
  jb_file_data_t contents = {0};
  jh_failure_init(&failure);
  make_block(image, 0, 0, 0, 1);
  if (save(512)) {
    (void)expect(jh_bootsel_image(artifact, 511, &contents, &failure) ==
                         HAL_EPROTO &&
                     strstr(jb_string_data(&failure.message),
                            "511-byte snapshot limit") != NULL &&
                     !contents.data,
                 "reject an oversized snapshot before allocation");
    (void)expect(jh_bootsel_image(artifact, 512, &contents, &failure) ==
                         HAL_OK &&
                     contents.length == 512,
                 "exact snapshot budget");
    jb_file_release(&contents);
  }
  jh_failure_destroy(&failure);
}

enum {
  OLD,
  NEW,
  BOTH,
  NONE,
  FAIL_MOUNT,
  TWO_BLOCKS_ONE_MOUNT,
  DELAYED,
  MOUNT_THEN_COPY
};
static int inventory;
static unsigned scans, touches, mounts, copies;
static uint32_t port_timeout_ms = 1000;
static hal_status_t io_result;
static bool change_on_touch, inject_errors;
static const char *new_label = "RP2350";
static size_t copy_size = 512;

static hal_status_t fake_scan(const jh_bootsel_control_t *control,
                              jb_vector_t *rows) {
  (void)expect(control != NULL && control->canceled,
               "pass cancellation to enumeration");
  ++scans;
  if (inventory == DELAYED)
    (void)expect(control->remaining_ms &&
                     control->remaining_ms(control->user) <= 1000,
                 "bound device helper by discovery deadline");
  hal_status_t st = HAL_OK;
  if (inventory == DELAYED && scans == 1)
    return HAL_OK;
  if (inventory == BOTH || inventory == OLD ||
      inventory == TWO_BLOCKS_ONE_MOUNT)
    st = jh_bootsel_add(rows, "old",
                        scans == 1 && inventory == OLD ? NULL : "old-dir", NULL,
                        "RPI-RP2", "vfat");
  if (st == HAL_OK && inventory != OLD && inventory != NONE)
    st = jh_bootsel_add(
        rows, "new",
        (inventory == FAIL_MOUNT || inventory == MOUNT_THEN_COPY) ? NULL
        : inventory == TWO_BLOCKS_ONE_MOUNT                       ? "old-dir"
                                                                  : "new-dir",
        "GUID-ß", new_label, "fat32");
  return st;
}

static hal_status_t fake_mount(const jh_bootsel_control_t *control,
                               const jh_bootsel_volume_t *row,
                               jb_string_t *path) {
  (void)expect(control != NULL && control->canceled,
               "pass cancellation to mount");
  ++mounts;
  (void)expect_text(jb_string_data(&row->path), "new",
                    "mount the selected block");
  if (inventory == MOUNT_THEN_COPY)
    return jb_string_assign(path, "new-dir", 7);
  return inject_errors ? io_result : HAL_ENOENT;
}

static hal_status_t fake_copy(const jh_bootsel_control_t *control,
                              const jh_bootsel_volume_t *row, const char *mount,
                              const char *name, const void *bytes,
                              size_t size) {
  (void)expect(control != NULL && control->canceled,
               "pass cancellation to final recheck");
  ++copies;
  (void)expect_text(jb_string_data(&row->path), "new",
                    "write the selected block");
  (void)expect_text(mount, "new-dir", "write under the selected mountpoint");
  (void)expect_text(name, "image.uf2", "use the artifact basename");
  (void)expect(size == copy_size && ((const uint8_t *)bytes)[508] == 0x30,
               "copy validated bytes even if source pathname was replaced");
  return inject_errors ? io_result : HAL_OK;
}

static hal_status_t fake_touch(const char *port) {
  ++touches;
  (void)expect_text(port, "COM8", "touch only the requested port");
  (void)expect(scans == 1, "inventory precedes the touch");
  if (change_on_touch) {
    inventory = BOTH; /* The old unmounted device also acquired a mount. */
    image[508] = 0;
    (void)save(512);
  }
  return HAL_OK;
}

static bool cancel_now(void *user) {
  (void)user;
  return true;
}

static void upload(int devices, const char *selected, const char *port,
                   const jh_serial_expectation_t *identity, int code,
                   const char *reason, bool cancel) {
  jh_failure_t failure = {0};
  jb_string_t destination = {0};
  jh_failure_init(&failure);
  (void)jb_string_init(&destination, jb_heap_allocator());
  const jh_serial_source_t source = {JH_SERIAL_WINDOWS, NULL, NULL,
                                     fixture_visit};
  const jh_bootsel_host_t host = {fake_scan, fake_mount, fake_copy, fake_touch,
                                  &source};
  const jh_bootsel_options_t options = {.file = artifact,
                                        .port = port,
                                        .selected_id = selected,
                                        .expected = identity,
                                        .timeout_ms = devices == DELAYED ? 1000
                                                      : port ? port_timeout_ms
                                                             : 0,
                                        .canceled = cancel ? cancel_now : NULL};
  size_t bytes = 0;
  scans = touches = mounts = copies = 0;
  inventory = devices;
  const hal_status_t st =
      jh_bootsel_upload(&host, &options, &destination, &bytes, &failure);
  if (code)
    (void)expect(st != HAL_OK && failure.exit_code == code &&
                     strstr(jb_string_data(&failure.message), reason) != NULL &&
                     bytes == 0,
                 reason);
  else
    (void)expect(st == HAL_OK && bytes == copy_size && copies == 1 &&
                     strstr(jb_string_data(&destination), "image.uf2") != NULL,
                 "one durable transfer");
  jb_string_destroy(&destination);
  jh_failure_destroy(&failure);
}

static void transfers(void) {
  make_block(image, 0x2000, 0xe48bff59, 0, 2);
  (void)save(512);
  upload(NEW, NULL, "COM8", NULL, 6, "declares", false);
  (void)expect(scans == 0 && touches == 0 && copies == 0,
               "validate before all device operations");
  make_block(image, 0x1000, 256, 0, 1);
  (void)save(512);
  upload(NEW, NULL, "COM8", NULL, 6, "no programmable UF2 blocks", false);
  (void)expect(scans == 0 && touches == 0 && copies == 0,
               "a file container alone cannot trigger the 1200 bps reset");
  make_block(image, 0x2000, 0xe48bff59, 0, 1);
  (void)save(512);
  port_timeout_ms = 0;
  upload(NEW, NULL, "COM8", NULL, 2, "requires a positive timeout", false);
  (void)expect(scans == 0 && touches == 0,
               "a touch without a discovery deadline is refused first");
  port_timeout_ms = 1000;
#ifndef _WIN32
  /* Windows has no such files: the colon names an alternate data stream and
   * the other characters cannot be part of a name. */
  static const char *const unusable[] = {":x.uf2", "?.uf2", "*.uf2"};
  const char *valid = artifact;
  jb_string_t name = {0};
  for (size_t i = 0; i < COUNTOF(unusable); ++i) {
    if (expect(jb_string_init(&name, jb_heap_allocator()) == HAL_OK &&
                   jb_string_assign(&name, valid, strlen(valid)) == HAL_OK &&
                   jh_append(&name, unusable[i]) == HAL_OK,
               "name an artifact the drive cannot hold")) {
      artifact = jb_string_data(&name);
      if (save(512))
        upload(NEW, NULL, "COM8", NULL, 6,
               "cannot be created on a BOOTSEL drive", false);
      (void)expect(scans == 0 && touches == 0,
                   "check the destination name before the touch");
      (void)remove(artifact);
      artifact = valid;
    }
    jb_string_destroy(&name);
  }
#endif
  upload(MOUNT_THEN_COPY, NULL, NULL, NULL, 0, NULL, false);
  (void)expect(mounts == 1 && copies == 1,
               "transfer on a newly mounted volume");
  upload(DELAYED, NULL, NULL, NULL, 0, NULL, false);
  (void)expect(scans == 2 && copies == 1,
               "retry enumeration until one device appears");
  upload(NONE, NULL, NULL, NULL, 4, "BOOTSEL drive not found", false);
  upload(BOTH, NULL, NULL, NULL, 4, "multiple BOOTSEL drives", false);
  (void)expect(mounts == 0 && copies == 0,
               "ambiguous drives get no side effects");
  upload(TWO_BLOCKS_ONE_MOUNT, NULL, NULL, NULL, 4, "refusing to guess", false);
  upload(FAIL_MOUNT, NULL, NULL, NULL, 4, "could not be mounted", false);
  (void)expect(mounts == 1 && copies == 0, "mount before writing");
  upload(BOTH, " missing ", NULL, NULL, 4, "BOOTSEL drive not found", false);
  upload(BOTH, " GUID-SS\\ ", NULL, NULL, 0, NULL, false);
  upload(BOTH, " NEW-DIR/ ", NULL, NULL, 0, NULL, false);
  upload(BOTH, " new ", NULL, NULL, 0, NULL, false);
  port_timeout_ms = 150; /* Keep the discovery that finds nothing short. */
  upload(OLD, NULL, "COM8", NULL, 4, "BOOTSEL drive not found", false);
  (void)expect(scans >= 2 && touches == 1 && copies == 0,
               "preexisting block stays excluded when it gains a mount");
  port_timeout_ms = 1000;
  upload(NEW, NULL, "COM8", NULL, 130, "canceled", true);
  (void)expect(touches == 0 && copies == 0, "cancel before touch");
  inject_errors = true;
  io_result = HAL_EPERM;
  upload(FAIL_MOUNT, "new", "COM8", NULL, 4,
         "permission denied mounting BOOTSEL drive", false);
  (void)expect(touches == 1 && mounts == 1 && copies == 0,
               "a polkit denial ends discovery before the port timeout");
  upload(NEW, NULL, NULL, NULL, 6, "read-only or access was denied", false);
  io_result = HAL_ENOENT;
  upload(NEW, NULL, NULL, NULL, 6, "disappeared during UF2 copy", false);
  io_result = HAL_EIO;
  upload(NEW, NULL, NULL, NULL, 6, "UF2 copy failed", false);
  io_result = HAL_ECANCELED;
  upload(NEW, NULL, NULL, NULL, 130, "UF2 upload canceled", false);
  io_result = HAL_ETIMEOUT;
  upload(NEW, NULL, NULL, NULL, 4, "timed out waiting", false);
  inject_errors = false;
  jh_serial_expectation_t identity = {0};
  (void)jh_serial_expectation_init(&identity);
  (void)jb_string_assign(&identity.product, "Fixture", 7);
  jb_serial_port_info_t hardware = {.device = "COM8",
                                    .bus_description = "Unrelated"};
  fixture_ports(&hardware, 1);
  upload(OLD, NULL, "COM8", &identity, 4, "unavailable or unverified", false);
  (void)expect(scans == 1 && touches == 0 && copies == 0,
               "changed identity stops before touch");
  fixture_ports(NULL, 0);
  upload(OLD, NULL, "COM8", &identity, 4, "unavailable or unverified", false);
  (void)expect(touches == 0, "disappeared serial port stops before touch");
  hardware.bus_description = "Fixture";
  fixture_ports(&hardware, 1);
  change_on_touch = true;
  upload(OLD, NULL, "COM8", &identity, 0, NULL, false);
  (void)expect(scans == 2 && touches == 1 && copies == 1,
               "touch then transfer to the new device");
  change_on_touch = false;
  jh_serial_expectation_destroy(&identity);
  fixture_ports(NULL, 0);
}

static void transfers_by_family(void) {
  static const struct {
    uint32_t flags, family;
    const char *label, *error;
  } cases[] = {
      {0x2000, 0xe48bff56, "RP2350", "no programmable RP2350 blocks"},
      {0x2000, 0xe48bff5a, "RPI-RP2", "no programmable RP2040 blocks"},
      {0x2000, 0xe48bff56, "RPI-RP2", NULL},
      {0x2000, 0xe48bff59, "RP2350", NULL},
      {0x2000, 0xe48bff5a, "RP2350", NULL},
      {0x2000, 0xe48bff5b, "RPI-RP2350", NULL},
      {0x2000, 0xe48bff57, "RP2350", NULL},
      {0x2000, 0xe48bff58, "RP2350", NULL},
      {0x2000, 0x1c5f21b0, "RPI-RP2", "no programmable RP2040 blocks"},
      {0x2000, 0x1c5f21b0, "RP2350", NULL},
      {0, 0xe48bff56, "RPI-RP2", "no programmable RP2040 blocks"},
      {0, 0xe48bff59, "RP2350", "no programmable RP2350 blocks"},
  };
  for (size_t i = 0; i < COUNTOF(cases); ++i) {
    new_label = cases[i].label;
    make_block(image, cases[i].flags, cases[i].family, 0, 1);
    if (!save(512))
      break;
    upload(NEW, NULL, NULL, NULL, cases[i].error ? 4 : 0, cases[i].error,
           false);
    if (cases[i].error)
      expect(copies == 0, "incompatible mounted volume receives no bytes");
  }
  new_label = "RP2350";
  make_block(image, 0x2000, 0xe48bff56, 0, 1);
  if (save(512)) {
    upload(FAIL_MOUNT, NULL, NULL, NULL, 4, "no programmable RP2350 blocks",
           false);
    expect(mounts == 0 && copies == 0,
           "incompatible unmounted volume is refused before mounting");
  }
  make_block(image, 0x2000, 0xe48bff59, 0, 1);
  jh_store_le32(image + 16, 255);
  if (save(512))
    upload(NEW, NULL, NULL, NULL, 4, "no programmable RP2350 blocks", false);
  make_block(image, 0x2000, 0xe48bff56, 0, 1);
  make_block(image + 512, 0xa000, 0xe48bff59, 0, 1);
  jh_store_le32(image + 512 + 288, 0x9957e304);
  if (save(1024)) {
    upload(NEW, NULL, "COM8", NULL, 6, "unsupported RP2-ignore block", false);
    expect(scans == 0 && touches == 0 && copies == 0,
           "unsupported RP2-ignore blocks are rejected before the reset");
  }
  make_e10(image + 512);
  if (save(1024)) {
    upload(NEW, NULL, NULL, NULL, 4, "no programmable RP2350 blocks", false);
    expect(copies == 0, "an ignored block does not match the volume's chip");
  }
  make_block(image + 512, 0x2000, 0xe48bff59, 0, 1);
  if (save(1024)) {
    copy_size = 1024;
    upload(NEW, NULL, NULL, NULL, 0, NULL, false);
    copy_size = 512;
  }
}

static char pulses[12];
static size_t pulse_count;
static unsigned open_fails, lines_fail;

static void pulse(char op) {
  if (pulse_count < sizeof pulses - 1) {
    pulses[pulse_count++] = op;
    pulses[pulse_count] = '\0';
  }
}
static hal_status_t opened(const char *name, uint32_t baud,
                           jb_serial_t **port) {
  pulse('O');
  (void)expect(!strcmp(name, "COM17") && baud == 1200, "set 1200 baud");
  *port = NULL; /* The fixture never dereferences this opaque token. */
  return open_fails ? HAL_EIO : HAL_OK;
}
static hal_status_t lines(jb_serial_t *port, bool dtr, bool rts) {
  (void)port;
  (void)expect(rts, "leave pyserial's RTS active");
  pulse(dtr ? '+' : '-');
  return lines_fail && !dtr ? io_result : HAL_OK;
}
static void closed(jb_serial_t *port) {
  (void)port;
  pulse('C');
}
static void slept(uint32_t ms) {
  (void)expect(ms == 50, "50 ms at each DTR level");
  pulse('.');
}

static void pulse_check(bool windows, bool fail_open, bool fail_line,
                        hal_status_t result, const char *sequence) {
  const jh_bootsel_line_ops_t ops = {opened, lines, closed, slept};
  pulses[0] = '\0';
  pulse_count = 0;
  open_fails = fail_open;
  lines_fail = fail_line;
  (void)expect(jh_bootsel_touch(&ops, "COM17", windows) == result,
               "disconnect semantics");
  (void)expect_text(pulses, sequence, "DTR sequence and close");
}

static void touch(void) {
  pulse_check(false, false, false, HAL_OK, "O+.-.C");
  pulse_check(false, true, false, HAL_EIO, "O");
  pulse_check(true, true, false, HAL_EIO, "O");
  io_result = HAL_EIO;
  pulse_check(false, false, true, HAL_OK, "O+.-C");
  io_result = HAL_ENOENT;
  pulse_check(false, false, true, HAL_OK, "O+.-C");
  io_result = HAL_EPERM;
  pulse_check(false, false, true, HAL_EPERM, "O+.-C");
  pulse_check(true, false, true, HAL_OK, "O+.-C");
}

int main(int argc, char **argv) {
  jb_temp_dir_t *dir = NULL;
  jb_string_t path = {0};
  if (argc != 2 || jb_temp_dir_create(argv[1], &dir) != HAL_OK)
    return 2;
  if (expect(jb_string_init(&path, jb_heap_allocator()) == HAL_OK &&
                 jh_path_join(jb_temp_dir_path(dir), "image.uf2", &path) ==
                     HAL_OK,
             "create artifact path")) {
    artifact = jb_string_data(&path);
    images();
    firmware_families();
    family_order();
    transfers();
    transfers_by_family();
    touch();
    inventory_order();
    snapshot_mount_only();
    destination_names();
    snapshot_budget();
  }
  jb_string_destroy(&path);
  (void)expect(jb_temp_dir_remove(&dir) == HAL_OK,
               "remove temporary artifacts");
  return expect_exit_status();
}
