#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L /* link, fsync, O_DIRECTORY, kill */
#endif
#include "jh_process_support.h"
#include "jh_json_digest.h"
#include "jh_json_file.h"
#include "jh_python_repr.h"
#include <jb/filesystem.h>
#include <jb/utf8.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#endif
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>

hal_status_t jh_win_utf8_text(const wchar_t *wide, jb_string_t *out) {
  if (wide == NULL)
    return HAL_OK;
  const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1,
                                        NULL, 0, NULL, NULL);
  hal_status_t status =
      count > 0 ? jb_string_resize(out, (size_t)count - 1, '\0') : HAL_EPROTO;
  if (status == HAL_OK && count > 1 &&
      WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1,
                          jb_string_mutable_data(out), count, NULL,
                          NULL) != count)
    status = HAL_EPROTO;
  return status;
}

/* The NUL-terminated UTF-16 form of a UTF-8 path in *out, released with
 * free() by the caller. */
hal_status_t jh_win_wide_path(const char *path, wchar_t **out) {
  *out = NULL;
  const int count =
      MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
  if (count == 0)
    return HAL_EPROTO;
  wchar_t *wide = malloc((size_t)count * sizeof *wide);
  if (wide == NULL)
    return HAL_ENOMEM;
  if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide,
                          count) != count) {
    free(wide);
    return HAL_EPROTO;
  }
  *out = wide;
  return HAL_OK;
}
#endif

hal_status_t jh_process_path_normcase(const char *path, jb_string_t *out) {
  if (path == NULL || out == NULL)
    return HAL_EINVAL;
#ifdef _WIN32
  wchar_t *wide = NULL;
  hal_status_t status = jh_win_wide_path(path, &wide);
  if (status == HAL_OK) {
    status = HAL_EPROTO;
    for (wchar_t *ch = wide; *ch != L'\0'; ++ch)
      if (*ch == L'/')
        *ch = L'\\';
    /* CPython's ntpath.normcase uses the same invariant Windows mapping. */
    const int mapped = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE,
                                     wide, -1, NULL, 0, NULL, NULL, 0);
    if (mapped > 0) {
      wchar_t *lower = malloc((size_t)mapped * sizeof *lower);
      if (lower == NULL)
        status = HAL_ENOMEM;
      else if (LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, wide, -1,
                             lower, mapped, NULL, NULL, 0) == mapped)
        status = jh_win_utf8_text(lower, out);
      free(lower);
    }
  }
  free(wide);
  return status;
#else
  return jb_string_assign(out, path, strlen(path));
#endif
}

hal_status_t jh_process_capture(void *context, jb_process_stream_t stream,
                                const unsigned char *data, size_t length) {
  jh_process_capture_t *capture = context;
  jb_string_t *text =
      stream == JB_PROCESS_STDERR ? &capture->error : &capture->out;
  const size_t limit = 16u * 1024u * 1024u;
  if (length > limit || jb_string_size(text) > limit - length)
    return HAL_EOVERFLOW;
  return jb_string_append(text, (const char *)data, length);
}

hal_status_t jh_process_environment(const char *name, jb_string_t *out,
                                    bool *found) {
  if (name == NULL || out == NULL || found == NULL)
    return HAL_EINVAL;
#ifdef _WIN32
  const size_t length = strlen(name);
  if (length > (SIZE_MAX / sizeof(wchar_t)) - 1)
    return HAL_EOVERFLOW;
  wchar_t *key = malloc((length + 1) * sizeof *key);
  if (key == NULL)
    return HAL_ENOMEM;
  for (size_t i = 0; i <= length; ++i) {
    if ((unsigned char)name[i] >= 128) {
      free(key);
      return HAL_EINVAL;
    }
    key[i] = (wchar_t)name[i];
  }
  const wchar_t *value = _wgetenv(key);
  *found = value != NULL;
  const hal_status_t status =
      jh_win_utf8_text(value != NULL ? value : L"", out);
  free(key);
  return status;
#else
  const char *value = getenv(name);
  *found = value != NULL;
  return jb_string_assign(out, value != NULL ? value : "",
                          value != NULL ? strlen(value) : 0);
#endif
}

hal_status_t jh_process_user_home(const char *user, jb_string_t *out,
                                  bool *found, jh_failure_t *failure) {
  if (user == NULL || out == NULL || found == NULL || failure == NULL)
    return jh_fail_arguments(failure);
  *found = false;
  hal_status_t status = HAL_OK;
#ifdef _WIN32
  status = jh_process_environment("USERPROFILE", out, found);
  jb_string_t auxiliary = {0}, parent = {0};
  (void)jb_string_init(&auxiliary, jb_heap_allocator());
  (void)jb_string_init(&parent, jb_heap_allocator());
  if (status == HAL_OK && !*found) {
    status = jh_process_environment("HOMEPATH", &auxiliary, found);
    if (status == HAL_OK && *found) {
      bool drive_found = false;
      status = jh_process_environment("HOMEDRIVE", out, &drive_found);
      if (status == HAL_OK)
        status = jb_string_append(out, jb_string_data(&auxiliary),
                                  jb_string_size(&auxiliary));
    }
  }
  if (status == HAL_OK && *found && *user) {
    bool user_found = false;
    status = jh_process_environment("USERNAME", &auxiliary, &user_found);
    const char *name = jb_string_data(out);
    for (const char *p = name; *p; ++p)
      if (*p == '/' || *p == '\\')
        name = p + 1;
    if (!user_found || strcmp(name, jb_string_data(&auxiliary)) != 0)
      *found = false;
    else if (status == HAL_OK) {
      status = jh_path_parent(jb_string_data(out), &parent, failure);
      if (status == HAL_OK)
        status = jh_path_join(jb_string_data(&parent), user, out);
    }
  }
  jb_string_destroy(&parent);
  jb_string_destroy(&auxiliary);
#else
  if (!*user)
    status = jh_process_environment("HOME", out, found);
  if (status == HAL_OK && !*found) {
    const struct passwd *entry = *user ? getpwnam(user) : getpwuid(getuid());
    if (entry != NULL) {
      status = jb_string_assign(out, entry->pw_dir, strlen(entry->pw_dir));
      *found = status == HAL_OK;
    }
  }
#endif
  if (status != HAL_OK && failure->status == HAL_OK)
    status = jh_fail_storage(failure, status);
  return status;
}

static hal_status_t executable_file_status(const char *path, bool check_access);

static hal_status_t find_executable(const char *name, const char *base,
                                    bool absolute_entries_only,
                                    const char *const *suffixes,
                                    jb_string_t *out, jh_failure_t *failure) {
  if (name == NULL || *name == '\0' || base == NULL || out == NULL ||
      failure == NULL)
    return jh_fail_arguments(failure);
  bool absolute = false;
  hal_status_t status = jb_fs_path_is_absolute(name, &absolute);
  if (status != HAL_OK)
    return jh_fail_storage(failure, status);
  if (absolute || strchr(name, '/') != NULL || strchr(name, '\\') != NULL) {
    status = absolute_entries_only
                 ? jb_string_assign(out, name, strlen(name))
                 : jh_unresolved_path(name, base, out, failure);
    if (status != HAL_OK && failure->status == HAL_OK)
      status = jh_fail_storage(failure, status);
    return status;
  }
  jb_string_t environment = {0}, candidate = {0}, executable = {0},
              directory = {0};
  (void)jb_string_init(&environment, jb_heap_allocator());
  (void)jb_string_init(&candidate, jb_heap_allocator());
  (void)jb_string_init(&executable, jb_heap_allocator());
  (void)jb_string_init(&directory, jb_heap_allocator());
  bool path_set = false;
  status = jh_process_environment("PATH", &environment, &path_set);
#ifdef _WIN32
  const char separator = ';';
  const bool check_path_access = false;
#else
  if (status == HAL_OK && !path_set && !absolute_entries_only)
    status = jh_append(&environment, "/bin:/usr/bin");
  const char separator = ':';
  const bool check_path_access = !absolute_entries_only;
#endif
  jb_json_span_t remaining = jh_string_span(&environment);
  bool found = false;
  while (status == HAL_OK) {
    const char *end = memchr(remaining.data, separator, remaining.length);
    jb_json_span_t entry = {remaining.data, end != NULL
                                                ? (size_t)(end - remaining.data)
                                                : remaining.length};
#ifdef _WIN32
    if (entry.length >= 2 && entry.data[0] == '"' &&
        entry.data[entry.length - 1] == '"') {
      ++entry.data;
      entry.length -= 2;
    }
#endif
    status = jb_string_assign(&candidate, entry.data, entry.length);
    bool use = true;
    if (status == HAL_OK && absolute_entries_only)
      use = entry.length != 0 &&
            jb_fs_path_is_absolute(jb_string_data(&candidate), &absolute) ==
                HAL_OK &&
            absolute;
    if (status == HAL_OK && use)
      status = jh_unresolved_path(jb_string_data(&candidate), base, &directory,
                                  failure);
    for (size_t i = 0; status == HAL_OK && use && suffixes[i] != NULL; ++i) {
      status = jb_string_assign(&executable, name, strlen(name));
      if (status == HAL_OK)
        status = jh_append(&executable, suffixes[i]);
      if (status == HAL_OK)
        status =
            jh_unresolved_path(jb_string_data(&executable),
                               jb_string_data(&directory), &candidate, failure);
      if (status == HAL_OK &&
          executable_file_status(jb_string_data(&candidate),
                                 check_path_access) == HAL_OK) {
        found = true;
        status = jb_string_assign(out, jb_string_data(&candidate),
                                  jb_string_size(&candidate));
        break;
      }
    }
    if (found || end == NULL)
      break;
    const size_t consumed = (size_t)(end - remaining.data) + 1;
    remaining.data += consumed;
    remaining.length -= consumed;
  }
  if (status == HAL_OK && !found)
    status = absolute_entries_only
                 ? jb_string_assign(out, name, strlen(name))
                 : jh_fail(failure, HAL_ENOENT, 3,
                           JH_PARTS(jh_span("executable not found: "),
                                    jh_span(name)));
  if (status != HAL_OK && failure->status == HAL_OK)
    status = jh_fail_storage(failure, status);
  jb_string_destroy(&executable);
  jb_string_destroy(&directory);
  jb_string_destroy(&candidate);
  jb_string_destroy(&environment);
  return status;
}

hal_status_t jh_process_executable(const char *name, const char *base,
                                   bool absolute_entries_only, jb_string_t *out,
                                   jh_failure_t *failure) {
  const char *suffix = "";
#ifdef _WIN32
  const size_t length = name != NULL ? strlen(name) : 0;
  if (length < 4 || _stricmp(name + length - 4, ".exe") != 0)
    suffix = ".exe";
#endif
  const char *const suffixes[] = {suffix, NULL};
  return find_executable(name, base, absolute_entries_only, suffixes, out,
                         failure);
}

#ifdef _WIN32
hal_status_t jh_process_windows_command(const char *name, const char *base,
                                        jb_string_t *out,
                                        jh_failure_t *failure) {
  const char *const suffixes[] = {".exe", ".cmd", ".bat", ".com", NULL};
  const char *const exact[] = {"", NULL};
  const char *suffix = name != NULL ? strrchr(name, '.') : NULL;
  for (size_t i = 0; suffix != NULL && suffixes[i] != NULL; ++i)
    if (_stricmp(suffix, suffixes[i]) == 0)
      return find_executable(name, base, false, exact, out, failure);
  return find_executable(name, base, false, suffixes, out, failure);
}
#endif

hal_status_t jh_process_scratch(jb_temp_dir_t **out, jh_failure_t *failure) {
  if (out == NULL || *out != NULL || failure == NULL)
    return jh_fail_arguments(failure);
  jb_string_t parent = {0};
  (void)jb_string_init(&parent, jb_heap_allocator());
  hal_status_t status = HAL_OK;
#ifdef _WIN32
  const DWORD capacity = GetTempPathW(0, NULL);
  wchar_t *wide =
      capacity != 0 ? calloc((size_t)capacity + 1, sizeof *wide) : NULL;
  if (wide == NULL)
    status = capacity == 0 ? HAL_EIO : HAL_ENOMEM;
  if (status == HAL_OK) {
    const DWORD length = GetTempPathW(capacity + 1, wide);
    status = length == 0 || length > capacity ? HAL_EIO
                                              : jh_win_utf8_text(wide, &parent);
  }
  free(wide);
#else
  const char *tmp = getenv("TMPDIR");
  status = jh_working_directory(&parent, failure);
  if (status == HAL_OK)
    status = jh_absolute_path(tmp != NULL && *tmp != '\0' ? tmp : "/tmp",
                              jb_string_data(&parent), &parent, failure);
#endif
  if (status == HAL_OK)
    status = jb_temp_dir_create(jb_string_data(&parent), out);
#ifndef _WIN32
  if (status != HAL_OK && status != HAL_ENOMEM && status != HAL_EOVERFLOW &&
      failure->status == HAL_OK && tmp != NULL && *tmp != '\0' &&
      strcmp(tmp, "/tmp") != 0) {
    status = jb_string_assign(&parent, "/tmp", 4);
    if (status == HAL_OK)
      status = jb_temp_dir_create(jb_string_data(&parent), out);
  }
#endif
  if (status != HAL_OK && failure->status == HAL_OK)
    status = jh_fail(failure, status, status == HAL_EOVERFLOW ? 4 : 3,
                     JH_PARTS(jh_string_span(&parent),
                              jh_span(": cannot create scratch directory: "),
                              jh_span(hal_status_to_string(status))));
  jb_string_destroy(&parent);
  return status;
}

#ifdef _WIN32
static hal_status_t windows_status(DWORD error) {
  switch (error) {
  case ERROR_FILE_NOT_FOUND:
  case ERROR_PATH_NOT_FOUND:
    return HAL_ENOENT;
  case ERROR_ACCESS_DENIED:
  case ERROR_WRITE_PROTECT:
    return HAL_EPERM;
  case ERROR_SHARING_VIOLATION:
  case ERROR_LOCK_VIOLATION:
    return HAL_EBUSY;
  case ERROR_NOT_ENOUGH_MEMORY:
  case ERROR_OUTOFMEMORY:
    return HAL_ENOMEM;
  case ERROR_NOT_SAME_DEVICE:
  case ERROR_NOT_SUPPORTED:
    return HAL_EUNSUPPORTED;
  default:
    return HAL_EIO;
  }
}

/* Move from to path unless an entry exists there. */
static hal_status_t publish_entry(const char *from, const char *path,
                                  bool *created) {
  wchar_t *source = NULL, *destination = NULL;
  hal_status_t status = jh_win_wide_path(from, &source);
  if (status == HAL_OK)
    status = jh_win_wide_path(path, &destination);
  if (status == HAL_OK) {
    if (MoveFileExW(source, destination, MOVEFILE_WRITE_THROUGH))
      *created = true;
    else {
      const DWORD error = GetLastError();
      if (error != ERROR_ALREADY_EXISTS && error != ERROR_FILE_EXISTS)
        status = windows_status(error);
    }
  }
  free(destination);
  free(source);
  return status;
}
#else
static hal_status_t errno_status(int error) {
  switch (error) {
  case ENOENT:
  case ENOTDIR:
    return HAL_ENOENT;
  case EACCES:
  case EPERM:
  case EROFS:
    return HAL_EPERM;
  case ENOMEM:
    return HAL_ENOMEM;
  case ENAMETOOLONG:
    return HAL_EOVERFLOW;
  case EXDEV:
  case EMLINK:
  case ENOLCK:
  case ENOTSUP:
#if EOPNOTSUPP != ENOTSUP
  case EOPNOTSUPP:
#endif
    return HAL_EUNSUPPORTED;
  default:
    return HAL_EIO;
  }
}

/* Link from to path unless an entry exists there; flush the new entry of a
 * created path, as jb_file_write_atomic flushes its parent directory. */
static hal_status_t publish_entry(const char *from, const char *path,
                                  bool *created) {
  if (link(from, path) != 0)
    return errno == EEXIST ? HAL_OK : errno_status(errno);
  *created = true;
  jb_string_t parent = {0};
  jh_failure_t failure;
  jh_failure_init(&failure);
  hal_status_t status = jb_string_init(&parent, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_path_parent(path, &parent, &failure);
  if (status == HAL_OK) {
    const int directory =
        open(jb_string_data(&parent), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (directory < 0)
      status = errno_status(errno);
    else {
      if (fsync(directory) != 0)
        status = errno_status(errno);
      if (close(directory) != 0 && status == HAL_OK)
        status = errno_status(errno);
    }
  }
  jb_string_destroy(&parent);
  jh_failure_destroy(&failure);
  return status;
}
#endif

static hal_status_t executable_file_status(const char *path,
                                           bool check_access) {
  jb_fs_info_t info;
  const hal_status_t status = jb_fs_status(path, true, &info);
  if (status != HAL_OK)
    return status;
  if (info.kind != JB_FS_REGULAR)
    return HAL_ETYPE;
  if (!check_access)
    return HAL_OK;
#ifdef _WIN32
  wchar_t *wide = NULL;
  hal_status_t executable = jh_win_wide_path(path, &wide);
  if (executable == HAL_OK) {
    DWORD type;
    if (GetBinaryTypeW(wide, &type)) {
      if (type != SCS_32BIT_BINARY && type != SCS_64BIT_BINARY)
        executable = HAL_ETYPE;
    } else {
      const DWORD error = GetLastError();
      executable =
          error == ERROR_BAD_EXE_FORMAT ? HAL_ETYPE : windows_status(error);
    }
  }
  free(wide);
  return executable;
#else
  return access(path, X_OK) == 0 ? HAL_OK : errno_status(errno);
#endif
}

hal_status_t jh_process_check_executable(const char *path,
                                         jh_failure_t *failure) {
  if (path == NULL || *path == '\0' || failure == NULL)
    return jh_fail_arguments(failure);
  const hal_status_t status = executable_file_status(path, true);
  if (status == HAL_OK)
    return HAL_OK;
  const char *message =
      status == HAL_ENOENT ? "executable not found: " : "cannot execute file: ";
  return jh_fail(failure, status, 3, JH_PARTS(jh_span(message), jh_span(path)));
}

hal_status_t jh_process_publish_new(const char *path, const void *data,
                                    size_t length, bool *created) {
  if (path == NULL || *path == '\0' || (data == NULL && length != 0) ||
      created == NULL)
    return HAL_EINVAL;
  *created = false;
#ifdef _WIN32
  const unsigned long process = GetCurrentProcessId();
#else
  const unsigned long process = (unsigned long)getpid();
#endif
  char suffix[40];
  (void)snprintf(suffix, sizeof suffix, ".%lu.jh-new", process);
  jb_string_t staged = {0};
  hal_status_t status = jb_string_init(&staged, jb_heap_allocator());
  jh_put(&staged, &status, path);
  jh_put(&staged, &status, suffix);
  bool changed = false;
  if (status == HAL_OK)
    status = jb_file_write_atomic_mode(jb_string_data(&staged), data, length,
                                       false, 0600, &changed);
  if (status == HAL_OK) {
    status = publish_entry(jb_string_data(&staged), path, created);
    /* A link leaves the staged name; a move consumed it. */
    const hal_status_t removed = jb_fs_remove(jb_string_data(&staged), false);
    if (status == HAL_OK && removed != HAL_OK && removed != HAL_ENOENT)
      status = removed;
  }
  jb_string_destroy(&staged);
  return status;
}

struct jh_process_directory_lock {
#ifdef _WIN32
  HANDLE mutex;
#else
  int descriptor;
#endif
};

#ifdef _WIN32
#define JH_DIRECTORY_MUTEX "Global\\jh-directory-"
/* The prefix, 64 hex digits and the terminator. */
#define JH_DIRECTORY_MUTEX_CHARS (sizeof JH_DIRECTORY_MUTEX + 64u)

/* JH_DIRECTORY_MUTEX and the SHA-256 of the resolved, case-folded directory,
 * so every spelling of one directory names the same mutex in every session. */
static hal_status_t mutex_name(const char *directory,
                               wchar_t name[JH_DIRECTORY_MUTEX_CHARS]) {
  jb_string_t resolved = {0}, folded = {0};
  hal_status_t status = jb_string_init(&resolved, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&folded, jb_heap_allocator());
  jb_fs_info_t info = {0};
  if (status == HAL_OK)
    status = jb_fs_status(directory, true, &info);
  if (status == HAL_OK && info.kind != JB_FS_DIRECTORY)
    status = HAL_ENOENT;
  if (status == HAL_OK)
    status = jh_resolved_path(directory, &resolved);
  if (status == HAL_OK)
    status = jh_process_path_normcase(jb_string_data(&resolved), &folded);
  if (status == HAL_OK) {
    char digest[65];
    jh_sha256_data_hex(jb_string_data(&folded), jb_string_size(&folded),
                       digest);
    size_t length = 0;
    for (const char *ch = JH_DIRECTORY_MUTEX; *ch != '\0'; ++ch)
      name[length++] = (wchar_t)*ch;
    for (const char *ch = digest; *ch != '\0'; ++ch)
      name[length++] = (wchar_t)*ch;
    name[length] = L'\0';
  }
  jb_string_destroy(&folded);
  jb_string_destroy(&resolved);
  return status;
}
#endif

hal_status_t jh_process_wait(uint32_t milliseconds, jb_cancel_fn canceled,
                             void *context) {
  while (milliseconds > 0u) {
    if (canceled != NULL && canceled(context))
      return HAL_ECANCELED;
    const uint32_t step = milliseconds < 50u ? milliseconds : 50u;
#ifdef _WIN32
    Sleep(step);
#else
    const struct timespec delay = {0, (long)step * 1000000L};
    (void)nanosleep(&delay, NULL);
#endif
    milliseconds -= step;
  }
  return canceled != NULL && canceled(context) ? HAL_ECANCELED : HAL_OK;
}

static void project_lock_waiting(const char *directory, FILE *progress,
                                 bool *waiting) {
  if (!*waiting && progress != NULL) {
    fprintf(progress, "waiting for project lock %s\n", directory);
    fflush(progress);
  }
  *waiting = true;
}

hal_status_t jh_process_lock_build(const char *path, const char *directory,
                                   FILE *progress, jb_cancel_fn canceled,
                                   void *context, bool *waited,
                                   jb_file_lock_t **out) {
  hal_status_t status = jb_file_lock_acquire(path, 0, canceled, context, out);
  *waited = status == HAL_EBUSY;
  if (!*waited)
    return status;
#ifndef _WIN32
  struct stat before, after;
  if (lstat(path, &before) != 0)
    return errno_status(errno);
#endif
  fprintf(progress, "waiting for another build of %s (%s)\n", directory, path);
  fflush(progress);
  status = jb_file_lock_acquire(path, UINT32_MAX, canceled, context, out);
#ifndef _WIN32
  if (status == HAL_OK &&
      (lstat(path, &after) != 0 || !S_ISREG(after.st_mode) ||
       before.st_dev != after.st_dev || before.st_ino != after.st_ino)) {
    (void)jb_file_lock_release(out);
    status = HAL_ECONFIG;
  }
#endif
  return status;
}

const char *jh_process_lock_reason(hal_status_t status) {
  return status == HAL_ECONFIG     ? "replaced while waiting for its lock"
         : status == HAL_ECANCELED ? "canceled"
                                   : hal_status_to_string(status);
}

hal_status_t jh_process_lock_directory_mode(const char *directory, bool shared,
                                            jb_cancel_fn canceled,
                                            void *context, bool *waited,
                                            FILE *progress,
                                            jh_process_directory_lock_t **out) {
  if (directory == NULL || *directory == '\0' || out == NULL || *out != NULL)
    return HAL_EINVAL;
  if (waited)
    *waited = false;
  bool waiting = false;
  jh_process_directory_lock_t *lock = malloc(sizeof *lock);
  if (lock == NULL)
    return HAL_ENOMEM;
#ifdef _WIN32
  (void)shared;
  wchar_t name[JH_DIRECTORY_MUTEX_CHARS];
  hal_status_t status = mutex_name(directory, name);
  lock->mutex = NULL;
  while (status == HAL_OK && lock->mutex == NULL) {
    if (canceled && canceled(context)) {
      status = HAL_ECANCELED;
      break;
    }
    lock->mutex = CreateMutexW(NULL, FALSE, name);
    if (lock->mutex == NULL) {
      /* A mutex that a process with other rights created, for example of
       * another user, denies access until that process closes it. */
      if (GetLastError() != ERROR_ACCESS_DENIED)
        status = windows_status(GetLastError());
      else {
        project_lock_waiting(directory, progress, &waiting);
        Sleep(10);
      }
    }
  }
  DWORD acquired =
      status == HAL_OK ? WaitForSingleObject(lock->mutex, 0) : WAIT_FAILED;
  while (status == HAL_OK && acquired == WAIT_TIMEOUT) {
    project_lock_waiting(directory, progress, &waiting);
    if (canceled && canceled(context)) {
      status = HAL_ECANCELED;
      break;
    }
    acquired = WaitForSingleObject(lock->mutex, canceled ? 50 : INFINITE);
  }
  if (status == HAL_OK && acquired != WAIT_OBJECT_0 &&
      acquired != WAIT_ABANDONED)
    status = windows_status(GetLastError());
  if (status != HAL_OK && lock->mutex != NULL)
    (void)CloseHandle(lock->mutex);
#else
  hal_status_t status = HAL_OK;
  lock->descriptor = open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (lock->descriptor < 0)
    status = errno_status(errno);
  const int mode = shared ? LOCK_SH : LOCK_EX;
  while (status == HAL_OK && flock(lock->descriptor, mode | LOCK_NB) != 0) {
    const int error = errno;
    if (canceled && canceled(context))
      status = HAL_ECANCELED;
    else if (error == EWOULDBLOCK) {
      project_lock_waiting(directory, progress, &waiting);
      const struct timespec delay = {0, 50000000};
      (void)nanosleep(&delay, NULL);
    } else if (error != EINTR) {
      status = error == EBADF || error == EINVAL ? HAL_EUNSUPPORTED
                                                 : errno_status(error);
    }
  }
  if (status == HAL_OK) {
    struct stat locked, current;
    if (fstat(lock->descriptor, &locked) != 0 || stat(directory, &current) != 0)
      status = errno_status(errno);
    else if (locked.st_dev != current.st_dev || locked.st_ino != current.st_ino)
      status = HAL_ECONFIG;
  }
  if (status != HAL_OK && lock->descriptor >= 0)
    (void)close(lock->descriptor);
#endif
  if (waited)
    *waited = waiting;
  if (status != HAL_OK) {
    free(lock);
    return status;
  }
  *out = lock;
  return HAL_OK;
}

hal_status_t jh_process_lock_directory(const char *directory,
                                       jh_process_directory_lock_t **out) {
  return jh_process_lock_directory_mode(directory, false, NULL, NULL, NULL,
                                        NULL, out);
}

hal_status_t jh_process_unlock_directory(jh_process_directory_lock_t **lock) {
  if (lock == NULL || *lock == NULL)
    return HAL_OK;
  hal_status_t status = HAL_OK;
#ifdef _WIN32
  if (!ReleaseMutex((*lock)->mutex))
    status = windows_status(GetLastError());
  if (!CloseHandle((*lock)->mutex) && status == HAL_OK)
    status = windows_status(GetLastError());
#else
  /* Closing the only descriptor releases the lock. */
  if (close((*lock)->descriptor) != 0)
    status = errno_status(errno);
#endif
  free(*lock);
  *lock = NULL;
  return status;
}

#ifdef _WIN32
typedef struct {
  const char *directory, *keep;
} clear_request_t;

static hal_status_t clear_entry(void *context, const char *name,
                                const jb_fs_info_t *info) {
  (void)info;
  const clear_request_t *request = context;
  if (strcmp(name, request->keep) == 0)
    return HAL_OK;
  jb_string_t path = {0};
  hal_status_t status = jb_string_init(&path, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_path_join(request->directory, name, &path);
  if (status == HAL_OK)
    status = jb_fs_remove(jb_string_data(&path), true);
  jb_string_destroy(&path);
  return status;
}
#else
/* Move the entries other than keep and trash into the trash directory by
 * their native names. While entries leave the directory, readdir may skip a
 * remaining entry or list one already gone: passes repeat until one moves
 * nothing, and an entry gone before its move is skipped. */
static hal_status_t move_entries(const char *directory, const char *keep,
                                 const char *trash, const char *trash_path) {
  DIR *listing = opendir(directory);
  if (listing == NULL)
    return errno_status(errno);
  const int destination =
      open(trash_path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  hal_status_t status = destination < 0 ? errno_status(errno) : HAL_OK;
  for (bool moved = true; status == HAL_OK && moved;) {
    moved = false;
    rewinddir(listing);
    for (;;) {
      errno = 0;
      const struct dirent *entry = readdir(listing);
      if (entry == NULL) {
        if (errno != 0)
          status = errno_status(errno);
        break;
      }
      const char *name = entry->d_name;
      if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0 ||
          strcmp(name, keep) == 0 || strcmp(name, trash) == 0)
        continue;
      if (renameat(dirfd(listing), name, destination, name) != 0) {
        if (errno == ENOENT)
          continue;
        status = errno_status(errno);
        break;
      }
      moved = true;
    }
  }
  if (destination >= 0 && close(destination) != 0 && status == HAL_OK)
    status = errno_status(errno);
  if (closedir(listing) != 0 && status == HAL_OK)
    status = errno_status(errno);
  return status;
}
#endif

hal_status_t jh_process_clear_directory(const char *directory, const char *keep,
                                        const char *trash) {
  if (directory == NULL || keep == NULL || trash == NULL || *keep == '\0' ||
      *trash == '\0' || strcmp(keep, trash) == 0)
    return HAL_EINVAL;
#ifdef _WIN32
  const clear_request_t request = {directory, keep};
  return jb_fs_list(directory, clear_entry, (void *)&request);
#else
  jb_string_t path = {0};
  hal_status_t status = jb_string_init(&path, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_path_join(directory, trash, &path);
  if (status == HAL_OK) {
    /* A trash directory left by an interrupted call goes first. */
    status = jb_fs_remove(jb_string_data(&path), true);
    if (status == HAL_ENOENT)
      status = HAL_OK;
  }
  if (status == HAL_OK)
    status = jb_fs_mkdir(jb_string_data(&path), false);
  if (status == HAL_OK)
    status = move_entries(directory, keep, trash, jb_string_data(&path));
  if (status == HAL_OK)
    status = jb_fs_remove(jb_string_data(&path), true);
  jb_string_destroy(&path);
  return status;
#endif
}

/* One entry of tempfile._candidate_tempdir_list() in out, made absolute
 * against cwd (NULL keeps it), and whether it accepts a new entry. Python
 * keeps "." relative; the working directory is the same directory, and
 * jb_temp_dir_create takes absolute paths only. */
static hal_status_t temp_candidate(const char *candidate, const char *cwd,
                                   jb_string_t *out, bool *usable) {
  *usable = false;
  jh_failure_t failure;
  jh_failure_init(&failure);
  hal_status_t status =
      cwd == NULL ? jb_string_assign(out, candidate, strlen(candidate))
                  : jh_absolute_path(candidate, cwd, out, &failure);
  jh_failure_destroy(&failure);
  if (status != HAL_OK)
    return status == HAL_ENOMEM ? status : HAL_OK;
  /* normpath() drops trailing separators, but not those of a root. */
  const char *data = jb_string_data(out);
  size_t length = jb_string_size(out);
#ifdef _WIN32
  while (length > 1 && (data[length - 1] == '/' || data[length - 1] == '\\') &&
         data[length - 2] != ':')
    --length;
#else
  while (length > 1 && data[length - 1] == '/')
    --length;
#endif
  status = jb_string_resize(out, length, '\0');
  if (status != HAL_OK)
    return status;
  jb_temp_dir_t *probe = NULL;
  if (jb_temp_dir_create(jb_string_data(out), &probe) == HAL_OK) {
    *usable = true;
    (void)jb_temp_dir_remove(&probe);
  }
  return HAL_OK;
}

hal_status_t jh_process_temp_directory(jb_string_t *out,
                                       jh_failure_t *failure) {
  if (out == NULL || failure == NULL)
    return jh_fail_arguments(failure);
  jb_vector_t candidates = {0};
  jb_string_t value = {0}, cwd = {0};
  bool found = false, has_cwd = false;
  hal_status_t status = jh_list_init(&candidates);
  if (status == HAL_OK)
    status = jb_string_init(&value, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&cwd, jb_heap_allocator());
  static const char *const names[] = {"TMPDIR", "TEMP", "TMP"};
  for (size_t i = 0; status == HAL_OK && i < COUNTOF(names); ++i) {
    status = jh_process_environment(names[i], &value, &found);
    if (status == HAL_OK && found && jb_string_size(&value) != 0)
      status = jh_list_push(&candidates, jh_string_span(&value));
  }
#ifdef _WIN32
  if (status == HAL_OK) {
    jh_failure_t home_failure;
    jh_failure_init(&home_failure);
    status = jh_process_user_home("", &value, &found, &home_failure);
    jh_failure_destroy(&home_failure);
    if (status == HAL_OK && !found)
      status = jb_string_assign(&value, "~", 1);
    if (status == HAL_OK)
      status = jh_append(&value, "\\AppData\\Local\\Temp");
    if (status == HAL_OK)
      status = jh_list_push(&candidates, jh_string_span(&value));
  }
  if (status == HAL_OK)
    status = jh_process_environment("SYSTEMROOT", &value, &found);
  if (status == HAL_OK && !found)
    status = jb_string_assign(&value, "%SYSTEMROOT%", 12);
  if (status == HAL_OK)
    status = jh_append(&value, "\\Temp");
  if (status == HAL_OK)
    status = jh_list_push(&candidates, jh_string_span(&value));
  static const char *const platform[] = {"c:\\temp", "c:\\tmp", "\\temp",
                                         "\\tmp"};
#else
  static const char *const platform[] = {"/tmp", "/var/tmp", "/usr/tmp"};
#endif
  for (size_t i = 0; status == HAL_OK && i < COUNTOF(platform); ++i)
    status = jh_list_push(&candidates, jh_span(platform[i]));
  if (status == HAL_OK) {
    jh_failure_t cwd_failure;
    jh_failure_init(&cwd_failure);
    has_cwd = jh_working_directory(&cwd, &cwd_failure) == HAL_OK;
    jh_failure_destroy(&cwd_failure);
    status = jh_list_push(&candidates,
                          has_cwd ? jh_string_span(&cwd) : jh_span("."));
  }
  bool usable = false;
  for (size_t i = 0;
       status == HAL_OK && !usable && i < jb_vector_size(&candidates); ++i)
    status =
        temp_candidate(jb_string_data(jh_list_at(&candidates, i)),
                       has_cwd ? jb_string_data(&cwd) : NULL, out, &usable);
  if (status == HAL_OK && !usable)
    status = jh_fail(failure, HAL_ENOENT, 3,
                     JH_PARTS(jh_span("no usable temporary directory found")));
  else if (status != HAL_OK)
    status = jh_fail_storage(failure, status);
  jh_list_destroy(&candidates);
  jb_string_destroy(&value);
  jb_string_destroy(&cwd);
  return status;
}

uint32_t jh_process_id(void) {
#ifdef _WIN32
  return (uint32_t)GetCurrentProcessId();
#else
  return (uint32_t)getpid();
#endif
}

#ifndef _WIN32
/* The bytes of a /proc file up to limit, or none when it cannot be read. */
static bool proc_read(uint32_t pid, const char *name, size_t limit,
                      jb_file_data_t *data) {
  char path[64];
  (void)snprintf(path, sizeof path, "/proc/%lu/%s", (unsigned long)pid, name);
  return pid != 0 && jb_file_read(path, limit, data) == HAL_OK;
}

static bool ascii_space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
#endif

hal_status_t jh_process_start_identity(uint32_t pid, jb_string_t *out) {
  bool exited;
  return jh_process_probe_identity(pid, out, &exited);
}

hal_status_t jh_process_probe_identity(uint32_t pid, jb_string_t *out,
                                       bool *exited) {
  if (out == NULL || exited == NULL)
    return HAL_EINVAL;
  jb_string_clear(out);
  *exited = false;
#ifdef _WIN32
  HANDLE process =
      pid != 0 ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)
               : NULL;
  if (process == NULL) {
    *exited = pid == 0 || GetLastError() == ERROR_INVALID_PARAMETER;
    return HAL_OK;
  }
  FILETIME creation, exit_time, kernel, user;
  const BOOL timed =
      GetProcessTimes(process, &creation, &exit_time, &kernel, &user);
  DWORD code;
  *exited = GetExitCodeProcess(process, &code) && code != STILL_ACTIVE;
  CloseHandle(process);
  if (!timed || *exited)
    return HAL_OK;
  char text[48];
  (void)snprintf(text, sizeof text, "windows:%llu",
                 ((unsigned long long)creation.dwHighDateTime << 32) |
                     creation.dwLowDateTime);
  return jb_string_assign(out, text, strlen(text));
#else
  jb_file_data_t stat = {0};
  if (!proc_read(pid, "stat", 1024u * 1024u, &stat)) {
    *exited = pid == 0 || pid > INT32_MAX ||
              (kill((pid_t)pid, 0) < 0 && errno == ESRCH);
    return HAL_OK;
  }
  const char *text = (const char *)stat.data;
  size_t length = stat.length, close = length, error = 0;
  /* read_text() fails on bytes that are not UTF-8: no identity. */
  if (jb_utf8_validate(text, length, &error) == HAL_OK)
    for (size_t i = length; i-- > 0;)
      if (text[i] == ')') {
        close = i;
        break;
      }
  /* Field 22, the start time: the 20th after "<pid> (<comm>) ". */
  jb_json_span_t field = {NULL, 0};
  size_t index = 0;
  for (size_t i = close + 2;
       close < length && i < length && field.data == NULL;) {
    while (i < length && ascii_space(text[i]))
      ++i;
    const size_t start = i;
    while (i < length && !ascii_space(text[i]))
      ++i;
    if (i > start && index++ == 19)
      field = (jb_json_span_t){text + start, i - start};
  }
  hal_status_t status = HAL_OK;
  /* A zombie still has a stat file until its parent reaps it. */
  *exited =
      close + 2 < length && (text[close + 2] == 'Z' || text[close + 2] == 'X');
  if (field.data != NULL && !*exited) {
    jb_file_data_t boot = {0};
    jb_string_t decoded = {0};
    jb_json_span_t boot_id = {"", 0};
    status = jb_string_init(&decoded, jb_heap_allocator());
    if (status == HAL_OK &&
        jb_file_read("/proc/sys/kernel/random/boot_id", 4096u, &boot) == HAL_OK)
      status = jh_python_decode(
          (jb_json_span_t){(const char *)boot.data, boot.length}, true,
          &decoded);
    if (status == HAL_OK &&
        !jh_python_strip(jh_string_span(&decoded), &boot_id))
      boot_id = (jb_json_span_t){"", 0};
    jh_put(out, &status, "linux:");
    jh_put_span(out, &status, boot_id);
    jh_put(out, &status, ":");
    jh_put_span(out, &status, field);
    if (status != HAL_OK)
      jb_string_clear(out);
    jb_string_destroy(&decoded);
    jb_file_release(&boot);
  }
  jb_file_release(&stat);
  return status;
#endif
}

hal_status_t jh_process_command_line(uint32_t pid, jb_string_t *out) {
  if (out == NULL)
    return HAL_EINVAL;
  jb_string_clear(out);
#ifdef _WIN32
  HANDLE process =
      pid != 0 ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)
               : NULL;
  if (process == NULL)
    return HAL_OK;
  DWORD capacity = 32768;
  wchar_t *name = malloc(capacity * sizeof *name);
  hal_status_t status = name == NULL ? HAL_ENOMEM : HAL_OK;
  if (status == HAL_OK &&
      QueryFullProcessImageNameW(process, 0, name, &capacity)) {
    status = jh_win_utf8_text(name, out);
    if (status == HAL_EPROTO) {
      jb_string_clear(out);
      status = HAL_OK;
    }
  }
  free(name);
  CloseHandle(process);
  return status;
#else
  jb_file_data_t data = {0};
  /* execve() takes at most 6 MiB of arguments and environment together. */
  if (!proc_read(pid, "cmdline", 8u * 1024u * 1024u, &data))
    return HAL_OK;
  char *bytes = (char *)data.data;
  size_t start = 0, end = data.length;
  for (size_t i = 0; i < data.length; ++i)
    if (bytes[i] == '\0')
      bytes[i] = ' ';
  while (start < end && ascii_space(bytes[start]))
    ++start;
  while (end > start && ascii_space(bytes[end - 1]))
    --end;
  /* /proc can return an empty cmdline during exec or after exit. Its
   * buffer may be null and the output is already empty. */
  hal_status_t status = HAL_OK;
  if (start < end)
    status = jh_python_decode((jb_json_span_t){bytes + start, end - start},
                              false, out);
  jb_file_release(&data);
  return status;
#endif
}

#ifndef _WIN32
static hal_status_t signal_process(uint32_t pid, int number) {
  /* kill() of 0 or a negative ID would reach a process group. */
  if (pid == 0 || pid > (uint32_t)INT32_MAX)
    return HAL_ENOENT;
  if (kill((pid_t)pid, number) == 0)
    return HAL_OK;
  return errno == ESRCH ? HAL_ENOENT : errno == EPERM ? HAL_EPERM : HAL_EIO;
}
#endif

hal_status_t jh_process_request_release(uint32_t pid) {
#ifdef _WIN32
  (void)pid;
  return HAL_EUNSUPPORTED;
#else
  return signal_process(pid, SIGUSR1);
#endif
}

hal_status_t jh_process_terminate(uint32_t pid) {
#ifdef _WIN32
  if (pid == 0)
    return HAL_ENOENT;
  HANDLE process = OpenProcess(
      PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (process == NULL)
    return GetLastError() == ERROR_ACCESS_DENIED ? HAL_EPERM : HAL_ENOENT;
  hal_status_t status = HAL_OK;
  if (!TerminateProcess(process, 1))
    status = GetLastError() == ERROR_ACCESS_DENIED ? HAL_EPERM : HAL_EIO;
  CloseHandle(process);
  return status;
#else
  return signal_process(pid, SIGTERM);
#endif
}
