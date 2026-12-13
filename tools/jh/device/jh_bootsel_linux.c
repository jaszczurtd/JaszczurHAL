#define _GNU_SOURCE /* statx, O_DIRECTORY and opening a file relative to it */
#include "jh_bootsel_internal.h"
#include "jh_json_file.h"
#include "jh_process_support.h"
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <jb/filesystem.h>
#include <jb/process.h>
#include <jb/utf8.h>
#include <linux/magic.h>
#include <linux/msdos_fs.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <unistd.h>

/* jb_process_run passes one context to the output and cancellation callbacks.
 * The output starts the structure, as jh_process_capture requires. */
typedef struct {
  jh_process_capture_t text;
  const jh_bootsel_control_t *control;
} capture_t;

static bool cancel_process(void *context) {
  const capture_t *capture_state = context;
  return jh_bootsel_check(capture_state->control, NULL) == HAL_ECANCELED;
}

static hal_status_t run_tool(const jh_bootsel_control_t *control,
                             const char *tool, const char *const *arguments,
                             capture_t *output, bool *ok) {
  jh_failure_t failure = {0};
  jb_string_t cwd = {0}, exe = {0};
  *ok = false;
  output->control = control;
  jh_failure_init(&failure);
  (void)jb_string_init(&cwd, jb_heap_allocator());
  (void)jb_string_init(&exe, jb_heap_allocator());
  (void)jb_string_init(&output->text.out, jb_heap_allocator());
  (void)jb_string_init(&output->text.error, jb_heap_allocator());
  hal_status_t status = jh_working_directory(&cwd, &failure);
  if (status == HAL_OK)
    status = jh_process_executable(tool, jb_string_data(&cwd), false, &exe,
                                   &failure);
  if (status == HAL_OK) {
    jb_process_options_t opts = {0};
    opts.executable = jb_string_data(&exe);
    opts.arguments = arguments;
    opts.working_directory = jb_string_data(&cwd);
    opts.canceled = cancel_process;
    opts.output = jh_process_capture;
    opts.context = output;
    jb_process_result_t process;
    status = jh_bootsel_check(control, &opts.timeout_ms);
    if (status == HAL_OK)
      status = jb_process_run(&opts, &process);
    *ok = status == HAL_OK && process.exited && !process.term_signal &&
          !process.exit_code;
  }
  jh_failure_destroy(&failure);
  jb_string_destroy(&cwd);
  jb_string_destroy(&exe);
  /* The adapter also discovers mounted drives when lsblk is unavailable. */
  return status == HAL_ENOENT || status == HAL_EPERM ? HAL_OK : status;
}

static jb_json_span_t string_value(jb_json_tree_view_t view) {
  jb_json_span_t text = {"", 0};
  if (jb_json_tree_text(view, &text) != HAL_OK ||
      jh_json_type(view) != JB_JSON_STRING ||
      (text.length && memchr(text.data, '\0', text.length)))
    return (jb_json_span_t){"", 0};
  return text;
}

static jb_json_span_t first_mount(jb_json_tree_view_t device) {
  jb_json_tree_view_t points = jh_json_field(device, "mountpoints");
  size_t count = 0;
  if (jh_json_type(points) == JB_JSON_ARRAY)
    (void)jb_json_tree_count(points, &count);
  for (size_t i = 0; i < count; ++i) {
    jb_json_tree_view_t point;
    if (jb_json_tree_at(points, i, &point) == HAL_OK) {
      jb_json_span_t text = string_value(point);
      if (text.length)
        return text;
    }
  }
  return string_value(jh_json_field(device, "mountpoint"));
}

static uint64_t mount_id(int fd) {
#ifdef STATX_MNT_ID
  struct statx info;
  if (statx(fd, "", AT_EMPTY_PATH, STATX_MNT_ID, &info) == 0 &&
      (info.stx_mask & STATX_MNT_ID))
    return info.stx_mnt_id;
#endif
  /* fdinfo has identified the mount of an open descriptor since Linux 3.15.
   * Both interfaces identify the mount, including a bind mount on the same
   * filesystem. A device number alone cannot distinguish such mounts. */
  char path[64], line[128];
  (void)snprintf(path, sizeof path, "/proc/self/fdinfo/%d", fd);
  FILE *fields = fopen(path, "re");
  uint64_t id = 0;
  if (fields) {
    while (fgets(line, sizeof line, fields)) {
      if (sscanf(line, "mnt_id:%" SCNu64, &id) == 1)
        break;
    }
    (void)fclose(fields);
  }
  return id;
}

static void record_identity(jh_bootsel_volume_t *volume) {
  struct stat info;
  if (jb_string_size(&volume->path)) {
    if (stat(jb_string_data(&volume->path), &info) == 0 &&
        S_ISBLK(info.st_mode)) {
      volume->device = (uint64_t)info.st_rdev;
      volume->node = (uint64_t)info.st_ino;
    }
  }
  if (jb_string_size(&volume->mount)) {
    const int root =
        open(jb_string_data(&volume->mount), O_PATH | O_CLOEXEC | O_DIRECTORY);
    if (root >= 0) {
      if (fstat(root, &info) == 0) {
        if (!jb_string_size(&volume->path))
          volume->device = (uint64_t)info.st_dev;
        if ((uint64_t)info.st_dev == volume->device)
          volume->mount_id = mount_id(root);
      }
      (void)close(root);
    }
  }
}

static hal_status_t add_block(jb_vector_t *records,
                              jb_json_tree_view_t device) {
  const jb_json_span_t value = string_value(jh_json_field(device, "label"));
  const jh_bootsel_label_t *label = jh_bootsel_label(value.data, value.length);
  const jb_json_span_t path = string_value(jh_json_field(device, "path"));
  if (!label || !path.length)
    return HAL_OK;
  const jb_json_tree_view_t type = jh_json_field(device, "fstype");
  const jb_json_span_t fs = string_value(type);
  if (jh_json_type(type) != JB_JSON_NULL &&
      !jh_span_equal(fs, jh_span("vfat")) &&
      !jh_span_equal(fs, jh_span("fat")) &&
      !jh_span_equal(fs, jh_span("msdos")))
    return HAL_OK;
  hal_status_t status =
      jh_bootsel_add(records, NULL, NULL, NULL, label->name, NULL);
  if (status == HAL_OK) {
    jh_bootsel_volume_t *v = jb_vector_at(records, jb_vector_size(records) - 1);
    jh_put_span(&v->path, &status, path);
    jh_put_span(&v->filesystem, &status, fs);
    jh_put_span(&v->mount, &status, first_mount(device));
    if (status == HAL_OK)
      record_identity(v);
  }
  return status;
}

static hal_status_t collect_devices(jb_vector_t *records,
                                    jb_json_tree_view_t array) {
  size_t count = 0;
  if (jh_json_type(array) != JB_JSON_ARRAY)
    return HAL_OK;
  hal_status_t status = jb_json_tree_count(array, &count);
  for (size_t i = 0; status == HAL_OK && i < count; ++i) {
    jb_json_tree_view_t device;
    status = jb_json_tree_at(array, i, &device);
    if (status == HAL_OK)
      status = add_block(records, device);
    if (status == HAL_OK)
      status = collect_devices(records, jh_json_field(device, "children"));
  }
  return status;
}

/* Device labels and paths are kernel byte strings. Mark any JSON field
 * containing an unrepresentable byte with an embedded NUL: string_value
 * will reject the field without inventing a path or losing its siblings. */
static hal_status_t parse_inventory(const char *json, size_t size,
                                    jb_json_tree_t **tree) {
  if (!json && size)
    return HAL_EINVAL;
  size_t valid = 0;
  if (jb_utf8_validate(json, size, &valid) == HAL_OK)
    return jh_json_loads_text((jb_json_span_t){json, size}, tree);
  jb_string_t clean = {0};
  hal_status_t status = jb_string_init(&clean, jb_heap_allocator());
  while (status == HAL_OK) {
    status = jb_string_append(&clean, json, valid);
    if (status == HAL_OK)
      status = jb_string_append(&clean, "\\u0000", 6);
    json += valid + 1;
    size -= valid + 1;
    if (jb_utf8_validate(json, size, &valid) == HAL_OK)
      break;
  }
  if (status == HAL_OK)
    status = jb_string_append(&clean, json, size);
  if (status == HAL_OK)
    status = jh_json_loads_text(jh_string_span(&clean), tree);
  jb_string_destroy(&clean);
  return status;
}

hal_status_t jh_bootsel_linux_blocks(jb_vector_t *records, const char *json,
                                     size_t size) {
  jb_json_tree_t *tree = NULL;
  hal_status_t status = parse_inventory(json, size, &tree);
  jb_json_tree_view_t root;
  if (status == HAL_OK)
    status = jb_json_tree_root(tree, &root);
  if (status == HAL_OK)
    status = collect_devices(records, jh_json_field(root, "blockdevices"));
  jb_json_tree_destroy(tree);
  return status;
}

/* An automounter may mount a block between the lsblk call and the name scan.
 * The mount root then has the device number of the unmounted block lsblk
 * reported: attach the mount to that record instead of listing it twice. */
static bool adopt_mount(jb_vector_t *records) {
  const size_t last = jb_vector_size(records) - 1;
  jh_bootsel_volume_t *named = jb_vector_at(records, last);
  if (!named->device || !named->mount_id)
    return false;
  for (size_t i = 0; i < last; ++i) {
    jh_bootsel_volume_t *block = jb_vector_at(records, i);
    if (!jb_string_size(&block->path) || jb_string_size(&block->mount) ||
        !block->node || block->device != named->device)
      continue;
    /* Swap the strings: the named record leaves with the empty one. */
    const jb_string_t empty = block->mount;
    block->mount = named->mount;
    named->mount = empty;
    block->mount_id = named->mount_id;
    return true;
  }
  return false;
}

static hal_status_t scan_root(const char *root, jb_vector_t *records) {
  /* There are only three accepted entry names. Checking them by name
   * avoids allocating a directory listing, and follows automounter links. */
  jb_string_t mount = {0};
  (void)jb_string_init(&mount, jb_heap_allocator());
  hal_status_t status = HAL_OK;
  for (size_t i = 0; i < COUNTOF(jh_bootsel_labels) && status == HAL_OK; ++i) {
    status = jh_path_join(root, jh_bootsel_labels[i].name, &mount);
    if (status != HAL_OK)
      break;
    jb_fs_info_t info;
    const hal_status_t inspected =
        jb_fs_status(jb_string_data(&mount), true, &info);
    if (inspected == HAL_ENOMEM || inspected == HAL_EOVERFLOW) {
      status = inspected;
      break;
    }
    if (inspected != HAL_OK || info.kind != JB_FS_DIRECTORY)
      continue;
    bool known = false;
    for (size_t k = 0; !known && k < jb_vector_size(records); ++k) {
      const jh_bootsel_volume_t *v = jb_vector_const_at(records, k);
      known = strcmp(jb_string_data(&v->mount), jb_string_data(&mount)) == 0;
    }
    if (!known) {
      status = jh_bootsel_add(records, NULL, jb_string_data(&mount), NULL, NULL,
                              NULL);
      if (status == HAL_OK) {
        jh_bootsel_volume_t *volume =
            jb_vector_at(records, jb_vector_size(records) - 1);
        volume->chip = jh_bootsel_labels[i].chip;
        record_identity(volume);
        if (adopt_mount(records))
          jh_bootsel_volumes_pop(records);
      }
    }
  }
  jb_string_destroy(&mount);
  return status;
}

hal_status_t jh_bootsel_host_scan(const jh_bootsel_control_t *control,
                                  jb_vector_t *records) {
  const char *args[] = {"--json", "-o", "PATH,LABEL,FSTYPE,MOUNTPOINTS", NULL};
  capture_t result = {0};
  bool ok;
  hal_status_t status = run_tool(control, "lsblk", args, &result, &ok);
  /* util-linux before 2.37 rejects the MOUNTPOINTS column by name. Its
   * MOUNTPOINT column reports one mountpoint, which first_mount accepts. */
  if (status == HAL_OK && !ok &&
      strstr(jb_string_data(&result.text.error), "MOUNTPOINTS")) {
    jb_string_destroy(&result.text.out);
    jb_string_destroy(&result.text.error);
    args[2] = "PATH,LABEL,FSTYPE,MOUNTPOINT";
    status = run_tool(control, "lsblk", args, &result, &ok);
  }
  if (status == HAL_OK && ok) {
    status = jh_bootsel_linux_blocks(records, jb_string_data(&result.text.out),
                                     jb_string_size(&result.text.out));
    if (status == HAL_EPROTO) {
      fputs("warning: could not read lsblk JSON\n", stderr);
      status = HAL_OK;
    }
  }
  jb_string_destroy(&result.text.out);
  jb_string_destroy(&result.text.error);
  const char *user = getenv("USER");
  if (status == HAL_OK && user && *user) {
    const char *roots[] = {"/media", "/run/media"};
    jb_string_t path = {0};
    (void)jb_string_init(&path, jb_heap_allocator());
    for (size_t i = 0; i < COUNTOF(roots) && status == HAL_OK; ++i) {
      status = jh_path_join(roots[i], user, &path);
      if (status == HAL_EPROTO)
        status = HAL_OK; /* USER cannot name a representable UTF-8 mount. */
      else if (status == HAL_OK)
        status = scan_root(jb_string_data(&path), records);
    }
    jb_string_destroy(&path);
  }
  return status;
}

bool jh_bootsel_linux_same_block(const jh_bootsel_volume_t *block) {
  struct stat info;
  return block->node && stat(jb_string_data(&block->path), &info) == 0 &&
         S_ISBLK(info.st_mode) && (uint64_t)info.st_rdev == block->device &&
         (uint64_t)info.st_ino == block->node;
}

hal_status_t jh_bootsel_host_mount(const jh_bootsel_control_t *control,
                                   const jh_bootsel_volume_t *block) {
  const char *path = jb_string_data(&block->path);
  if (!jh_bootsel_linux_same_block(block))
    return HAL_ENOENT;
  const char *args[] = {"mount", "--no-user-interaction", "-b", path, NULL};
  capture_t result = {0};
  bool ok;
  hal_status_t status = run_tool(control, "udisksctl", args, &result, &ok);
  if (status == HAL_OK && !ok) {
    const char *message =
        jb_string_data(jb_string_size(&result.text.error) ? &result.text.error
                                                          : &result.text.out);
    /* An automounter can win after our scan. The caller rescans and checks
     * the original block identity before using any resulting mountpoint. */
    if (!strstr(message, "org.freedesktop.UDisks2.Error.AlreadyMounted:")) {
      size_t size = strlen(message);
      while (size && (message[size - 1] == '\n' || message[size - 1] == '\r'))
        --size;
      if (size)
        fprintf(stderr, "warning: could not mount %s: %.*s\n", path, (int)size,
                message);
      status = strstr(message, "org.freedesktop.UDisks2.Error.NotAuthorized")
                   ? HAL_EPERM
                   : HAL_ENOENT;
    }
  }
  jb_string_destroy(&result.text.out);
  jb_string_destroy(&result.text.error);
  return status;
}

static hal_status_t io_error(int code) {
  if (code == EPERM || code == EACCES || code == EROFS)
    return HAL_EPERM;
  if (code == ENODEV || code == ENXIO || code == ENOENT || code == ENOTDIR ||
      code == ESTALE)
    return HAL_ENOENT;
  return HAL_EIO;
}

static bool bootloader_info(int root) {
  const char prefix[] = "UF2 Bootloader";
  char text[sizeof prefix - 1];
  int file = openat(root, "INFO_UF2.TXT",
                    O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
  if (file < 0)
    return false;
  ssize_t count;
  do {
    count = read(file, text, sizeof text);
  } while (count < 0 && errno == EINTR);
  (void)close(file);
  return count == (ssize_t)sizeof text &&
         memcmp(text, prefix, sizeof text) == 0;
}

static bool selected_root(const jh_bootsel_volume_t *v, int root) {
  struct stat info;
  struct statfs fs;
  if (!v->device || !v->mount_id || fstat(root, &info) != 0 ||
      fstatfs(root, &fs) != 0 || fs.f_type != MSDOS_SUPER_MAGIC ||
      info.st_ino != MSDOS_ROOT_INO || (uint64_t)info.st_dev != v->device ||
      mount_id(root) != v->mount_id)
    return false;
  /* A mount-only record reported by the automounter has no block label.
   * Check the ROM marker through the directory we will actually write to. */
  return jb_string_size(&v->path) ? v->node != 0 : bootloader_info(root);
}

/* The mount identity was verified on the opened directory by the caller.
 * Keep using its descriptor throughout the write, including the final flush. */
hal_status_t jh_bootsel_linux_write_at(const jh_bootsel_control_t *control,
                                       int root, uint64_t device, uint64_t id,
                                       const char *filename, const void *bytes,
                                       size_t size) {
  uint32_t timeout;
  hal_status_t ready = jh_bootsel_check(control, &timeout);
  if (ready != HAL_OK)
    return ready;
  int fd =
      openat(root, filename,
             O_WRONLY | O_CLOEXEC | O_NOFOLLOW | O_CREAT | O_NONBLOCK, 0666);
  hal_status_t status = fd < 0 ? io_error(errno) : HAL_OK;
  if (fd >= 0) {
    struct stat file;
    if (fstat(fd, &file) < 0)
      status = io_error(errno);
    else if (!S_ISREG(file.st_mode) || (uint64_t)file.st_dev != device ||
             (id && mount_id(fd) != id))
      status = HAL_EPERM;
    else
      status = jh_bootsel_check(control, &timeout);
    size_t offset = 0;
    while (status == HAL_OK && offset < size) {
      status = jh_bootsel_check(control, NULL);
      if (status != HAL_OK)
        break;
      size_t remain = size - offset;
      ssize_t wrote = write(fd, (const char *)bytes + offset,
                            remain > 65536 ? 65536 : remain);
      if (wrote > 0)
        offset += (size_t)wrote;
      else if (wrote == 0 || errno != EINTR)
        status = wrote == 0 ? HAL_EIO : io_error(errno);
    }
    /* A cancellation before the first byte preserves the original. After a
     * write, the file ends at the bytes transferred, even on a short copy. */
    if ((status == HAL_OK || offset != 0) && (uintmax_t)file.st_size > offset &&
        ftruncate(fd, (off_t)offset) < 0 && status == HAL_OK)
      status = io_error(errno);
    if (status == HAL_OK && fsync(fd) < 0)
      status = io_error(errno);
    if (close(fd) < 0 && status == HAL_OK)
      status = io_error(errno);
    if (status == HAL_OK && fsync(root) < 0)
      status = io_error(errno);
  }
  return status;
}

hal_status_t jh_bootsel_host_write(const jh_bootsel_control_t *control,
                                   const jh_bootsel_volume_t *v,
                                   const char *filename, const void *bytes,
                                   size_t size) {
  int root =
      open(jb_string_data(&v->mount), O_RDONLY | O_CLOEXEC | O_DIRECTORY);
  if (root < 0)
    return io_error(errno);
  hal_status_t status = HAL_ENOENT;
  if (selected_root(v, root)) {
    /* Keep this directory open: unplugging or reusing its path can never
     * redirect a subsequent open to the underlying host filesystem. */
    status = jh_bootsel_linux_write_at(control, root, v->device, v->mount_id,
                                       filename, bytes, size);
  }
  (void)close(root);
  return status;
}
