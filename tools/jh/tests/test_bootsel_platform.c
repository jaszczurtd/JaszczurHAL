#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include "jh_bootsel_internal.h"
#include "jh_json_file.h"
#include "jh_test_support.h"
#include <jb/file.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __linux__
#include <errno.h>
#include <fcntl.h>
#include <linux/magic.h>
#include <linux/msdos_fs.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <unistd.h>
#elif defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include "jh_process_support.h"
#include <windows.h>
#endif

static const char payload[] = "validated\0UF2 bytes";

#if defined(__linux__) || defined(_WIN32)
static const char longer[] = "a longer image whose unused tail must be removed";
static unsigned cancel_checks, cancel_at;

static bool cancel_after_open(void *unused) {
  (void)unused;
  return ++cancel_checks >= cancel_at;
}

static const jh_bootsel_control_t late_cancel = {.canceled = cancel_after_open};
#endif

static void reused_volume_identity(void) {
  jb_vector_t old = {0}, live = {0};
  jh_bootsel_volumes_init(&old);
  jh_bootsel_volumes_init(&live);
  jh_bootsel_add(&old, "unit", "drive", "GUID", "RP2350", "FAT");
  jh_bootsel_add(&live, "unit", "drive", "GUID", "RP2350", "FAT");
  jh_bootsel_volume_t *initial = jb_vector_at(&old, 0),
                      *now = jb_vector_at(&live, 0);
#ifdef __linux__
  now->device = 12;
  now->node = 15;
  expect(jh_bootsel_current(&live, initial, "drive") == NULL,
         "weak initial block cannot authorize a new node at the same path");
  initial->device = 12;
  expect(jh_bootsel_current(&live, initial, "drive") == NULL,
         "device number requires original block node");
  initial->node = 15;
  expect(jh_bootsel_current(&live, initial, "drive") == now,
         "same block throughout mount");
  now->node++;
  expect(jh_bootsel_current(&live, initial, "drive") == NULL,
         "reused device number between mount and transfer");
  now->node++;
  expect(jh_bootsel_current(&live, initial, "drive") == NULL,
         "a second replacement cannot acquire the original selection");
  jh_bootsel_add(&old, NULL, "mount", NULL, NULL, NULL);
  jh_bootsel_add(&live, NULL, "mount", NULL, NULL, NULL);
  initial = jb_vector_at(&old, 1);
  now = jb_vector_at(&live, 1);
  initial->device = now->device = 9;
  now->mount_id = 18;
  expect(jh_bootsel_current(&live, initial, "mount") == NULL,
         "mount-only selection requires the original mount identity");
  initial->mount_id = 18;
  expect(jh_bootsel_current(&live, initial, "mount") == now,
         "matching original mount");
  now->mount_id++;
  expect(jh_bootsel_current(&live, initial, "mount") == NULL,
         "reused automount path");
  now->mount_id = initial->mount_id;
  initial->chip = JH_BOOTSEL_CHIP_RP2040;
  now->chip = JH_BOOTSEL_CHIP_RP2350;
  expect(jh_bootsel_current(&live, initial, "mount") == NULL,
         "changed chip makes the final volume incompatible");
#elif defined(_WIN32)
  expect(jh_bootsel_current(&live, initial, "drive") == now,
         "Windows FAT serial zero is a valid identity");
  now->device = 5;
  expect(jh_bootsel_current(&live, initial, "drive") == NULL,
         "zero original serial does not authorize reassigned volume");
#else
  (void)initial;
  (void)now;
#endif
  jh_bootsel_volumes_destroy(&old);
  jh_bootsel_volumes_destroy(&live);
}

#ifdef __linux__
/* Substitute the fictitious block device and selected FAT root. Mount IDs,
 * the automounter directory, process capture, and the final rescan are real. */
static const char fixture_node[] = "/dev/jh-test-simulated-rp2350";
static struct stat block_stat, fat_root;
static bool legacy_mount_ids;
int __wrap_stat(const char *path, struct stat *info) {
  if (block_stat.st_ino && strcmp(path, fixture_node) == 0) {
    *info = block_stat;
    return 0;
  }
  return fstatat(AT_FDCWD, path, info, 0);
}

/* glibc before 2.33 implements stat() via its versioned __xstat symbol. */
int __wrap___xstat(int version, const char *path, struct stat *info) {
  (void)version;
  return __wrap_stat(path, info);
}

static bool is_fixture_fat_root(const struct stat *info) {
  return fat_root.st_ino && fat_root.st_ino == info->st_ino &&
         fat_root.st_dev == info->st_dev;
}

int __wrap_fstat(int fd, struct stat *info) {
  const int status = fstatat(fd, "", info, AT_EMPTY_PATH);
  if (status == 0 && is_fixture_fat_root(info))
    info->st_ino = MSDOS_ROOT_INO;
  return status;
}

int __wrap___fxstat(int version, int fd, struct stat *info) {
  (void)version;
  return __wrap_fstat(fd, info);
}

int __real_fstatfs(int fd, struct statfs *info);
int __wrap_fstatfs(int fd, struct statfs *info) {
  const int status = __real_fstatfs(fd, info);
  struct stat directory;
  if (status == 0 && fstatat(fd, "", &directory, AT_EMPTY_PATH) == 0 &&
      is_fixture_fat_root(&directory))
    info->f_type = MSDOS_SUPER_MAGIC;
  return status;
}

typedef enum { SYNC_NONE, SYNC_FILE, SYNC_ROOT } sync_failure_t;
static sync_failure_t sync_failure;
static unsigned file_syncs, root_syncs;

int __real_fsync(int fd);
int __wrap_fsync(int fd) {
  struct stat info;
  if (fstatat(fd, "", &info, AT_EMPTY_PATH) == 0) {
    const bool directory = S_ISDIR(info.st_mode);
    if (directory)
      ++root_syncs;
    else
      ++file_syncs;
    if (sync_failure == (directory ? SYNC_ROOT : SYNC_FILE)) {
      errno = EIO;
      return -1;
    }
  }
  return __real_fsync(fd);
}
#ifdef STATX_MNT_ID
int __real_statx(int fd, const char *path, int flags, unsigned mask,
                 struct statx *info);
int __wrap_statx(int fd, const char *path, int flags, unsigned mask,
                 struct statx *info) {
  if (legacy_mount_ids && (mask & STATX_MNT_ID)) {
    errno = ENOSYS;
    return -1;
  }
  return __real_statx(fd, path, flags, mask, info);
}
#endif

static void linux_records(void) {
  const char json[] =
      "{\"blockdevices\":[{\"path\":\"/"
      "disk\",\"label\":\"bad\xff\",\"children\":["
      "{\"path\":\"/dev/"
      "invalid\xc3\",\"label\":\"RP2350\",\"fstype\":\"vfat\"},"
      "{\"path\":\"/dev/fixture one\",\"label\":\"RP2350\",\"fstype\":\"vfat\","
      "\"mountpoints\":[null,\"/bad/\x80\",\"/media/ż one\",\"/other\"]},"
      "{\"path\":\"/dev/fixture 2\",\"label\":\"RPI-RP2\",\"fstype\":null},"
      "{\"path\":\"/dev/ext\",\"label\":\"RPI-RP2\",\"fstype\":\"ext4\"},"
      "{\"path\":\"/dev/"
      "wrong-label\",\"label\":\"rpi-rp2\",\"fstype\":\"fat\"},"
      "{\"path\":\"/dev/fixture "
      "3\",\"label\":\"RPI-RP2350\",\"fstype\":\"msdos\","
      "\"mountpoint\":\"/media/legacy\"}]}]}";
  jb_vector_t records = {0};
  jh_bootsel_volumes_init(&records);
  expect(jh_bootsel_linux_blocks(&records, json, sizeof json - 1) == HAL_OK,
         "read nested lsblk JSON");
  if (expect(jb_vector_size(&records) == 3, "filter FAT and ROM labels")) {
    const jh_bootsel_volume_t *first = jb_vector_const_at(&records, 0),
                              *second = jb_vector_const_at(&records, 1),
                              *third = jb_vector_const_at(&records, 2);
    expect_text(jb_string_data(&first->mount), "/media/ż one",
                "first nonempty mount");
    expect_text(jb_string_data(&second->path), "/dev/fixture 2",
                "unmounted partition");
    expect_text(jb_string_data(&second->filesystem), "", "missing filesystem");
    expect_text(jb_string_data(&third->mount), "/media/legacy",
                "legacy mountpoint");
  }
  jh_bootsel_volumes_destroy(&records);
}

static bool helper_started(void *marker) { return access(marker, F_OK) == 0; }

static uint32_t helper_timeout(void *unused) {
  (void)unused;
  return 30;
}

/* No host device is needed. The child sees only this executable on PATH.
 * JH_TEST_LEGACY_LSBLK emulates util-linux before 2.37, which knows only
 * the MOUNTPOINT column. */
static const char lsblk_script[] =
    "#!/bin/sh\n"
    "[ \"$1\" = --json ] && [ \"$2\" = -o ] || exit 9\n"
    "case \"$3\" in\n"
    "PATH,LABEL,FSTYPE,MOUNTPOINTS) if [ -n \"$JH_TEST_LEGACY_LSBLK\" ]; then "
    "echo 'lsblk: unknown column: MOUNTPOINTS' >&2; exit 1; fi ;;\n"
    "PATH,LABEL,FSTYPE,MOUNTPOINT) [ -n \"$JH_TEST_LEGACY_LSBLK\" ] || exit 9 "
    ";;\n"
    "*) exit 9 ;;\n"
    "esac\n"
    "if [ -n \"$JH_TEST_SLOW_MARKER\" ]; then "
    ": > \"$JH_TEST_SLOW_MARKER\"; exec /bin/sleep 1; fi\n"
    "if [ -n \"$JH_TEST_MOUNTED\" ] && [ -d \"$JH_TEST_MOUNTED\" ]; then "
    "echo '{\"blockdevices\":[]}'; exit 0; fi\n"
    "printf '%s\\n' \"$JH_TEST_LSBLK\"\n";

static bool install_lsblk(const char *directory, jb_string_t *executable) {
  bool changed;
  return jh_path_join(directory, "lsblk", executable) == HAL_OK &&
         jb_file_write_atomic_mode(jb_string_data(executable), lsblk_script,
                                   sizeof lsblk_script - 1, false, 0700,
                                   &changed) == HAL_OK &&
         setenv("PATH", directory, 1) == 0;
}

static bool write_marker(int root, const char *name, const char *text) {
  const int file = openat(root, name, O_WRONLY | O_CREAT | O_TRUNC, 0600);
  if (file < 0)
    return false;
  const size_t size = strlen(text);
  const ssize_t written = write(file, text, size);
  return close(file) == 0 && written == (ssize_t)size;
}

static bool missing_copy(const jh_bootsel_volume_t *v, const char *mount,
                         int root) {
  return jh_bootsel_copy(NULL, v, mount, "checked.uf2", payload,
                         sizeof payload) == HAL_ENOENT &&
         faccessat(root, "checked.uf2", F_OK, 0) != 0;
}

static void linux_mount_info(const jh_bootsel_volume_t *v, const char *mount) {
  const char marker[] = "INFO_UF2.TXT";
  const char valid[] = "UF2 Bootloader v3.0\r\nBoard-ID: RPI-RP2\r\n";
  const int root = open(mount, O_RDONLY | O_DIRECTORY);
  if (!expect(root >= 0, "open a synthetic automount root"))
    return;
  struct stat identity;
  if (expect(fstat(root, &identity) == 0, "simulate FAT on just this mount")) {
    fat_root = identity;
    expect(missing_copy(v, mount, root),
           "mount-only copy requires INFO_UF2.TXT");
    expect(write_marker(root, marker, "XUF2 Bootloader") &&
               missing_copy(v, mount, root),
           "reject a bootloader prefix away from the start of INFO_UF2.TXT");
    expect(write_marker(root, marker, "UF2 Bootloade") &&
               missing_copy(v, mount, root),
           "reject a truncated INFO_UF2.TXT");
    expect(unlinkat(root, marker, 0) == 0 &&
               write_marker(root, "valid-info", valid) &&
               symlinkat("valid-info", root, marker) == 0 &&
               missing_copy(v, mount, root),
           "do not follow an INFO_UF2.TXT symlink");
    expect(unlinkat(root, marker, 0) == 0 &&
               renameat(root, "valid-info", root, marker) == 0 &&
               jh_bootsel_copy(NULL, v, mount, "checked.uf2", payload,
                               sizeof payload) == HAL_OK &&
               faccessat(root, "checked.uf2", F_OK, 0) == 0,
           "accept the ROM marker through the selected FAT root");
  }
  fat_root.st_ino = 0;
  close(root);
}

static void linux_discovery(const char *directory) {
  const char json[] = "{\"blockdevices\":[{\"path\":\"/dev/jh-test-absent\","
                      "\"label\":\"RP2350\",\"fstype\":\"vfat\","
                      "\"mountpoints\":[\"/sample/mount\"]}]}";
  jb_string_t executable = {0}, mount = {0}, marker = {0};
  jb_vector_t records = {0};
  jb_string_init(&executable, jb_heap_allocator());
  jb_string_init(&mount, jb_heap_allocator());
  jb_string_init(&marker, jb_heap_allocator());
  jh_bootsel_volumes_init(&records);
  if (expect(install_lsblk(directory, &executable) &&
                 setenv("USER", "", 1) == 0 &&
                 setenv("JH_TEST_LSBLK", json, 1) == 0,
             "install lsblk fixture") &&
      expect(jh_bootsel_scan(NULL, &records) == HAL_OK &&
                 jb_vector_size(&records) == 1,
             "scan through lsblk with its production argv")) {
    const jh_bootsel_volume_t *v = jb_vector_const_at(&records, 0);
    expect_text(jb_string_data(&v->mount), "/sample/mount",
                "mount reported by lsblk");
    const char legacy[] = "{\"blockdevices\":[{\"path\":\"/dev/jh-old\","
                          "\"label\":\"RPI-RP2\",\"fstype\":\"vfat\","
                          "\"mountpoint\":\"/legacy/mount\"}]}";
    if (expect(setenv("JH_TEST_LEGACY_LSBLK", "1", 1) == 0 &&
                   setenv("JH_TEST_LSBLK", legacy, 1) == 0 &&
                   jh_bootsel_scan(NULL, &records) == HAL_OK &&
                   jb_vector_size(&records) == 1,
               "retry an lsblk without the MOUNTPOINTS column"))
      expect_text(
          jb_string_data(
              &((const jh_bootsel_volume_t *)jb_vector_const_at(&records, 0))
                   ->mount),
          "/legacy/mount", "mount from the MOUNTPOINT column");
    unsetenv("JH_TEST_LEGACY_LSBLK");
    expect(setenv("JH_TEST_LSBLK", json, 1) == 0 &&
               jh_bootsel_scan(NULL, &records) == HAL_OK &&
               jb_vector_size(&records) == 1,
           "current lsblk again");
    v = jb_vector_const_at(&records, 0);
    expect(jh_bootsel_mount(NULL, v, &mount) == HAL_ENOENT,
           "lsblk record without its physical block must not authorize mount");
    expect(setenv("JH_TEST_LSBLK", "{not-json", 1) == 0 &&
               jh_bootsel_mount(NULL, v, &mount) == HAL_ENOENT,
           "refuse stale selected block");
    if (expect(jh_path_join(directory, "helper-started", &marker) == HAL_OK &&
                   setenv("JH_TEST_SLOW_MARKER", jb_string_data(&marker), 1) ==
                       0,
               "install bounded slow process fixture")) {
      jh_bootsel_control_t control = {helper_started, NULL,
                                      jb_string_mutable_data(&marker)};
      expect(jh_bootsel_scan(&control, &records) == HAL_ECANCELED &&
                 access(jb_string_data(&marker), F_OK) == 0,
             "cancel the running lsblk process and keep previous records");
      control.canceled = NULL;
      control.remaining_ms = helper_timeout;
      expect(jh_bootsel_scan(&control, &records) == HAL_ETIMEOUT,
             "enforce discovery deadline inside the running helper");
      unsetenv("JH_TEST_SLOW_MARKER");
    }
    expect(jh_bootsel_scan(NULL, &records) == HAL_OK &&
               jb_vector_size(&records) == 0,
           "malformed lsblk JSON clears the block list");
    expect(unlink(jb_string_data(&executable)) == 0 &&
               jh_bootsel_scan(NULL, &records) == HAL_OK &&
               jb_vector_size(&records) == 0,
           "no lsblk leaves the mount-only inventory");
    expect(jh_path_join(directory, "RPI-RP2", &mount) == HAL_OK &&
               mkdir(jb_string_data(&mount), 0700) == 0 &&
               setenv("USER", directory, 1) == 0 &&
               jh_bootsel_scan(NULL, &records) == HAL_OK &&
               jb_vector_size(&records) == 1,
           "deduplicate the named mount found from both media roots");
    if (jb_vector_size(&records) == 1) {
      v = jb_vector_const_at(&records, 0);
      expect_text(jb_string_data(&v->mount), jb_string_data(&mount),
                  "mount-only path");
      expect(jh_bootsel_mount(NULL, v, &mount) == HAL_OK,
             "already mounted selection");
      expect(jh_bootsel_copy(NULL, v, jb_string_data(&mount), "never.uf2",
                             payload, sizeof payload) == HAL_ENOENT,
             "write refuses a mount-only directory on the host filesystem");
      expect(v->chip == JH_BOOTSEL_CHIP_RP2040 && !jb_string_size(&v->label),
             "infer the chip from the automount name without a block label");
      linux_mount_info(v, jb_string_data(&mount));
    }
  }
  jh_bootsel_volumes_destroy(&records);
  jb_string_destroy(&marker);
  jb_string_destroy(&executable);
  jb_string_destroy(&mount);
}

/* udisksctl races the desktop automounter. lsblk then drops its record but
 * the mount remains visible on the same device, even with no statx support. */
static void linux_concurrent_mount(const char *directory) {
  const char script[] =
      "#!/bin/sh\n"
      "[ \"$#\" = 4 ] && [ \"$1\" = mount ] && "
      "[ \"$2\" = --no-user-interaction ] && [ \"$3\" = -b ] && "
      "[ \"$4\" = \"$JH_TEST_NODE\" ] || exit 9\n"
      "if [ -n \"$JH_TEST_DENIED\" ]; then "
      "printf "
      "'GDBus.Error:org.freedesktop.UDisks2.Error.NotAuthorizedCanObtain: "
      "Not authorized\\r\\n' >&2; exit 1; fi\n"
      "/bin/mkdir \"$JH_TEST_MOUNTED\" || exit 9\n"
      "echo 'Error mounting: "
      "GDBus.Error:org.freedesktop.UDisks2.Error.AlreadyMounted: mounted' >&2\n"
      "exit 1\n";
  char json[256];
  snprintf(json, sizeof json,
           "{\"blockdevices\":[{\"path\":\"%s\",\"label\":\"RP2350\","
           "\"fstype\":\"vfat\",\"mountpoints\":[null]}]}",
           fixture_node);
  jb_string_t executable = {0}, root = {0}, path = {0}, resolved = {0};
  jb_vector_t records = {0}, live = {0};
  jb_string_init(&executable, jb_heap_allocator());
  jb_string_init(&root, jb_heap_allocator());
  jb_string_init(&path, jb_heap_allocator());
  jb_string_init(&resolved, jb_heap_allocator());
  jh_bootsel_volumes_init(&records);
  jh_bootsel_volumes_init(&live);
  struct stat backing;
  bool changed;
  legacy_mount_ids = true;
  if (!expect(stat(directory, &backing) == 0 &&
                  install_lsblk(directory, &executable) &&
                  jh_path_join(directory, "udisksctl", &executable) == HAL_OK &&
                  jb_file_write_atomic_mode(jb_string_data(&executable), script,
                                            sizeof script - 1, false, 0700,
                                            &changed) == HAL_OK &&
                  jh_path_join(directory, "automount", &root) == HAL_OK &&
                  mkdir(jb_string_data(&root), 0700) == 0 &&
                  jh_path_join(jb_string_data(&root), "RP2350", &path) ==
                      HAL_OK &&
                  setenv("USER", jb_string_data(&root), 1) == 0 &&
                  setenv("JH_TEST_MOUNTED", jb_string_data(&path), 1) == 0 &&
                  setenv("JH_TEST_NODE", fixture_node, 1) == 0 &&
                  setenv("JH_TEST_LSBLK", json, 1) == 0,
              "install mount race fixture"))
    goto out;
  block_stat.st_ino = 111;
  block_stat.st_mode = S_IFBLK | 0600;
  block_stat.st_rdev = backing.st_dev;
  if (!expect(jh_bootsel_scan(NULL, &records) == HAL_OK &&
                  jb_vector_size(&records) == 1,
              "find unmounted block"))
    goto out;
  const jh_bootsel_volume_t *block = jb_vector_const_at(&records, 0);
  FILE *warning = tmpfile();
  int original = dup(STDERR_FILENO);
  if (expect(warning && original >= 0, "capture mount refusal")) {
    if (expect(dup2(fileno(warning), STDERR_FILENO) >= 0, "redirect stderr")) {
      setenv("JH_TEST_DENIED", "1", 1);
      hal_status_t refused = jh_bootsel_mount(NULL, block, &resolved);
      unsetenv("JH_TEST_DENIED");
      fflush(stderr);
      dup2(original, STDERR_FILENO);
      char message[256] = {0}, expected[256];
      rewind(warning);
      size_t length = fread(message, 1, sizeof message - 1, warning);
      message[length] = '\0';
      snprintf(expected, sizeof expected,
               "warning: could not mount %s: "
               "GDBus.Error:org.freedesktop.UDisks2.Error."
               "NotAuthorizedCanObtain: Not authorized\n",
               fixture_node);
      expect(refused == HAL_EPERM && strcmp(message, expected) == 0,
             "immediate noninteractive refusal with one newline");
    }
  }
  if (original >= 0)
    close(original);
  if (warning)
    fclose(warning);
  if (!expect(jh_bootsel_mount(NULL, block, &resolved) == HAL_OK &&
                  strcmp(jb_string_data(&resolved), jb_string_data(&path)) == 0,
              "AlreadyMounted without a serial port rescans the mount-only "
              "volume") ||
      !expect(jh_bootsel_scan(NULL, &live) == HAL_OK &&
                  jb_vector_size(&live) == 1,
              "find single mount after lsblk loses its entry"))
    goto out;
  jh_bootsel_volume_t *mounted = jb_vector_at(&live, 0);
  expect(!jb_string_size(&mounted->path) && mounted->mount_id != 0 &&
             jh_bootsel_current(&live, block, jb_string_data(&path)) == mounted,
         "block to mount-only requires the same device node and live mount ID");
  const int pinned = open(jb_string_data(&path), O_RDONLY | O_DIRECTORY);
  if (expect(pinned >= 0, "open the identified fixture directory")) {
#ifdef STATX_MNT_ID
    struct statx ref;
    if (__real_statx(pinned, "", AT_EMPTY_PATH, STATX_MNT_ID, &ref) == 0 &&
        (ref.stx_mask & STATX_MNT_ID))
      expect(mounted->mount_id == ref.stx_mnt_id,
             "fdinfo returns the same kernel mount ID as statx");
#endif
    expect(jh_bootsel_linux_write_at(NULL, pinned, mounted->device,
                                     mounted->mount_id, "fdinfo.uf2", payload,
                                     sizeof payload) == HAL_OK &&
               jh_bootsel_linux_write_at(NULL, pinned, mounted->device,
                                         mounted->mount_id + 1, "fdinfo.uf2",
                                         "BAD", 3) == HAL_EPERM,
           "fdinfo validates the opened output file and rejects a different "
           "mount ID");
    close(pinned);
  }
  mounted->device++;
  expect(!jh_bootsel_current(&live, block, NULL), "different mount device");
  mounted->device--;
  block_stat.st_ino++;
  expect(!jh_bootsel_current(&live, block, NULL), "replaced block node");
  block_stat.st_ino--;
  mounted->mount_id = 0;
  expect(!jh_bootsel_current(&live, block, NULL),
         "unidentified mount-only candidate");
  /* lsblk reports the same unmounted block again; discovery merges the
   * automount with it without replacing the initial device-node identity. */
  unsetenv("JH_TEST_MOUNTED");
  if (expect(jh_bootsel_scan(NULL, &live) == HAL_OK &&
                 jb_vector_size(&live) == 1,
             "merge automount with block inventory")) {
    mounted = jb_vector_at(&live, 0);
    expect(strcmp(jb_string_data(&mounted->path), fixture_node) == 0 &&
               strcmp(jb_string_data(&mounted->mount), jb_string_data(&path)) ==
                   0 &&
               mounted->node == block->node && mounted->mount_id != 0,
           "retain the original node and the automounted descriptor's ID");
    expect(jh_bootsel_copy(NULL, block, jb_string_data(&path), "never.uf2",
                           payload, sizeof payload) == HAL_ENOENT,
           "an adopted host directory still requires a genuine FAT root");
  }
out:
  block_stat.st_ino = 0;
  legacy_mount_ids = false;
  unsetenv("JH_TEST_MOUNTED");
  unsetenv("JH_TEST_NODE");
  jh_bootsel_volumes_destroy(&live);
  jh_bootsel_volumes_destroy(&records);
  jb_string_destroy(&resolved);
  jb_string_destroy(&path);
  jb_string_destroy(&root);
  jb_string_destroy(&executable);
}

static void linux_copy(const char *directory) {
  struct stat info;
  int root = open(directory, O_RDONLY | O_DIRECTORY);
  if (!expect(root >= 0, "open test directory"))
    return;
  if (!expect(fstat(root, &info) == 0, "read test directory identity")) {
    close(root);
    return;
  }
  /* A stale mount path may be an ordinary writable directory. */
  jb_vector_t records = {0};
  jh_bootsel_volumes_init(&records);
  jh_bootsel_add(&records, NULL, directory, NULL, NULL, NULL);
  jh_bootsel_volume_t *mount_only = jb_vector_at(&records, 0);
  mount_only->device = (uint64_t)info.st_dev;
  expect(jh_bootsel_host_write(NULL, mount_only, "absent.uf2", payload,
                               sizeof payload) == HAL_ENOENT &&
             faccessat(root, "absent.uf2", F_OK, 0) != 0,
         "host filesystem rejected before file creation");
  jh_bootsel_volumes_destroy(&records);
  expect(jh_bootsel_linux_write_at(NULL, root, (uint64_t)info.st_dev, 0,
                                   "image.uf2", longer,
                                   sizeof longer) == HAL_OK,
         "create a longer existing UF2");
  file_syncs = root_syncs = 0;
  expect(jh_bootsel_linux_write_at(NULL, root, (uint64_t)info.st_dev, 0,
                                   "image.uf2", payload,
                                   sizeof payload) == HAL_OK &&
             file_syncs == 1 && root_syncs == 1,
         "write and flush validated image");
  static const struct {
    sync_failure_t failure;
    unsigned root_calls;
    const char *message;
  } sync_errors[] = {
      {SYNC_FILE, 0, "a file fsync failure prevents transfer success"},
      {SYNC_ROOT, 1, "a directory fsync failure prevents transfer success"}};
  for (size_t i = 0; i < COUNTOF(sync_errors); ++i) {
    file_syncs = root_syncs = 0;
    sync_failure = sync_errors[i].failure;
    expect(jh_bootsel_linux_write_at(NULL, root, (uint64_t)info.st_dev, 0,
                                     "sync.uf2", payload,
                                     sizeof payload) == HAL_EIO &&
               file_syncs == 1 && root_syncs == sync_errors[i].root_calls,
           sync_errors[i].message);
  }
  sync_failure = SYNC_NONE;
  struct stat kept;
  for (cancel_at = 2; cancel_at <= 3; ++cancel_at) {
    cancel_checks = 0;
    expect(jh_bootsel_linux_write_at(&late_cancel, root, (uint64_t)info.st_dev,
                                     0, "image.uf2", "BAD",
                                     3) == HAL_ECANCELED &&
               fstatat(root, "image.uf2", &kept, 0) == 0 &&
               kept.st_size == (off_t)sizeof payload,
           "cancellation before the first block keeps an existing file");
  }
  /* A cancellation after one write leaves the transferred prefix without
   * the previous image's tail. */
  static const char two_chunks[65537] = {0};
  expect(jh_bootsel_linux_write_at(NULL, root, (uint64_t)info.st_dev, 0,
                                   "partial.uf2", two_chunks,
                                   sizeof two_chunks) == HAL_OK,
         "create two chunks for a replacement");
  cancel_at = 4;
  cancel_checks = 0;
  expect(jh_bootsel_linux_write_at(&late_cancel, root, (uint64_t)info.st_dev, 0,
                                   "partial.uf2", two_chunks,
                                   sizeof two_chunks) == HAL_ECANCELED &&
             fstatat(root, "partial.uf2", &kept, 0) == 0 &&
             kept.st_size == 65536,
         "a partial replacement retains only written bytes");
  expect(jh_bootsel_linux_write_at(NULL, root, (uint64_t)info.st_dev + 1, 0,
                                   "image.uf2", "BAD", 3) == HAL_EPERM,
         "refuse changed file device before truncation");
  expect(symlinkat("image.uf2", root, "link.uf2") == 0, "make local link");
  expect(jh_bootsel_linux_write_at(NULL, root, (uint64_t)info.st_dev, 0,
                                   "link.uf2", "BAD", 3) != HAL_OK,
         "do not follow a destination link");
  if (expect(mkdirat(root, "drive", 0700) == 0, "create stand-in mountpoint")) {
    int pinned = openat(root, "drive", O_RDONLY | O_DIRECTORY);
    if (expect(pinned >= 0, "hold original mount directory")) {
      expect(renameat(root, "drive", root, "detached") == 0 &&
                 mkdirat(root, "drive", 0700) == 0 &&
                 jh_bootsel_linux_write_at(NULL, pinned, (uint64_t)info.st_dev,
                                           0, "image.uf2", payload,
                                           sizeof payload) == HAL_OK &&
                 faccessat(root, "detached/image.uf2", F_OK, 0) == 0 &&
                 faccessat(root, "drive/image.uf2", F_OK, 0) != 0,
             "replacing mount path after open cannot redirect the transfer");
      close(pinned);
    }
  }
  close(root);
}

#elif defined(_WIN32)
static void windows_copy(const char *directory) {
  jb_string_t prefix = {0};
  jb_string_init(&prefix, jb_heap_allocator());
  (void)jh_append(&prefix, directory);
  (void)jh_append(&prefix, "\\");
  wchar_t *wide = NULL, root[MAX_PATH + 1];
  DWORD serial = 0;
  bool have_serial =
      jh_win_wide_path(directory, &wide) == HAL_OK &&
      GetVolumePathNameW(wide, root, COUNTOF(root)) &&
      GetVolumeInformationW(root, NULL, 0, &serial, NULL, NULL, NULL, 0);
  free(wide);
  if (!expect(have_serial, "read scratch volume serial number")) {
    jb_string_destroy(&prefix);
    return;
  }
  jb_vector_t records = {0};
  jh_bootsel_volumes_init(&records);
  jh_bootsel_windows_record(&records, "bad", "D:\\", "RPI-RP2", "NTFS", serial);
  jh_bootsel_windows_record(&records, "bad", "E:\\", "OTHER", "FAT32", serial);
  jh_bootsel_windows_record(&records, "", "F:\\", "RP2350", "fat", serial);
  jh_bootsel_windows_record(&records, jb_string_data(&prefix), "G:\\",
                            "RPI-RP2350", "fat32", serial);
  if (expect(jb_vector_size(&records) == 1,
             "filter Windows drives by GUID/label/FAT")) {
    jh_bootsel_volume_t *v = jb_vector_at(&records, 0);
    expect_text(jb_string_data(&v->filesystem), "FAT32",
                "normalize FAT filesystem name");
    expect(jh_bootsel_host_write(NULL, v, "NUL.uf2", payload, sizeof payload) ==
               HAL_EINVAL,
           "reject reserved DOS device name");
    expect(jh_bootsel_host_write(NULL, v, "image.uf2", longer, sizeof longer) ==
               HAL_OK,
           "create a longer existing UF2");
    expect(jh_bootsel_host_write(NULL, v, "image.uf2", payload,
                                 sizeof payload) == HAL_OK,
           "write and flush validated bytes");
    /* main() then reads the original bytes: no truncation, no deletion. */
    for (cancel_at = 2; cancel_at <= 3; ++cancel_at) {
      cancel_checks = 0;
      expect(jh_bootsel_host_write(&late_cancel, v, "image.uf2", "BAD", 3) ==
                 HAL_ECANCELED,
             "cancellation before the first block keeps an existing file");
    }
    v->device ^= 1;
    expect(jh_bootsel_host_write(NULL, v, "image.uf2", "BAD", 3) == HAL_ENOENT,
           "refuse different volume serial before truncation");
  }
  jb_string_destroy(&prefix);
  jh_bootsel_volumes_destroy(&records);
}
#endif

int main(int argc, char **argv) {
  if (argc != 2)
    return 2;
  jb_temp_dir_t *scratch = NULL;
  if (!expect(jb_temp_dir_create(argv[1], &scratch) == HAL_OK,
              "private scratch directory"))
    return expect_exit_status();
  const char *dir = jb_temp_dir_path(scratch);
  reused_volume_identity();
  jb_vector_t list = {0};
  jh_bootsel_volumes_init(&list);
  jh_bootsel_add(&list, "fixture", dir, NULL, "RP2350", "fat");
  const jh_bootsel_volume_t *v = jb_vector_const_at(&list, 0);
  expect(jh_bootsel_copy(NULL, v, dir, "../unsafe.uf2", payload,
                         sizeof payload) == HAL_EINVAL &&
             jh_bootsel_copy(NULL, v, dir, "file.uf2:stream", payload,
                             sizeof payload) == HAL_EINVAL,
         "refuse path traversal and alternate data streams");
  jh_bootsel_volumes_destroy(&list);
#ifdef __linux__
  linux_records();
  linux_copy(dir);
  linux_discovery(dir);
  linux_concurrent_mount(dir);
#elif defined(_WIN32)
  windows_copy(dir);
#endif
#if defined(__linux__) || defined(_WIN32)
  jb_string_t path = {0};
  jb_string_init(&path, jb_heap_allocator());
  jb_file_data_t contents = {0};
  expect(jh_path_join(dir, "image.uf2", &path) == HAL_OK &&
             jb_file_read(jb_string_data(&path), 64, &contents) == HAL_OK &&
             contents.length == sizeof payload &&
             memcmp(contents.data, payload, sizeof payload) == 0,
         "durable file retains exactly the validated bytes");
  jb_file_release(&contents);
  jb_string_destroy(&path);
#endif
  expect(jb_temp_dir_remove(&scratch) == HAL_OK, "remove scratch directory");
  return expect_exit_status();
}
