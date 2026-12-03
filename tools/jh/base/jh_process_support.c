#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L /* link, fsync, O_DIRECTORY */
#endif
#include "jh_process_support.h"
#include "jh_json_digest.h"
#include "jh_json_file.h"
#include <jb/filesystem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <sys/file.h>
#include <unistd.h>
#endif
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>

static hal_status_t wide_text(const wchar_t *wide, jb_string_t *out) {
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
static hal_status_t wide_path(const char *path, wchar_t **out) {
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
  hal_status_t status = wide_path(path, &wide);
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
        status = wide_text(lower, out);
      free(lower);
    }
  }
  free(wide);
  return status;
#else
  return jb_string_assign(out, path, strlen(path));
#endif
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
  const hal_status_t status = wide_text(value != NULL ? value : L"", out);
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

hal_status_t jh_process_executable(const char *name, const char *base,
                                   bool absolute_entries_only, jb_string_t *out,
                                   jh_failure_t *failure) {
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
  status = jh_append(&executable, name);
  bool path_set = false;
  if (status == HAL_OK)
    status = jh_process_environment("PATH", &environment, &path_set);
#ifdef _WIN32
  const char separator = ';';
  const size_t length = strlen(name);
  if (status == HAL_OK &&
      (length < 4 || _stricmp(name + length - 4, ".exe") != 0))
    status = jh_append(&executable, ".exe");
#else
  if (status == HAL_OK && !path_set && !absolute_entries_only)
    status = jh_append(&environment, "/bin:/usr/bin");
  const char separator = ':';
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
    if (status == HAL_OK && use)
      status =
          jh_unresolved_path(jb_string_data(&executable),
                             jb_string_data(&directory), &candidate, failure);
    jb_fs_info_t info;
    bool executable_file =
        status == HAL_OK && use &&
        jb_fs_status(jb_string_data(&candidate), true, &info) == HAL_OK &&
        info.kind == JB_FS_REGULAR;
#ifndef _WIN32
    if (executable_file && !absolute_entries_only)
      executable_file = access(jb_string_data(&candidate), X_OK) == 0;
#endif
    if (executable_file) {
      found = true;
      status = jb_string_assign(out, jb_string_data(&candidate),
                                jb_string_size(&candidate));
      break;
    }
    if (end == NULL)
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
    status =
        length == 0 || length > capacity ? HAL_EIO : wide_text(wide, &parent);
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
  hal_status_t status = wide_path(from, &source);
  if (status == HAL_OK)
    status = wide_path(path, &destination);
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
    status = jb_file_write_atomic(jb_string_data(&staged), data, length, false,
                                  &changed);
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

hal_status_t jh_process_lock_directory(const char *directory,
                                       jh_process_directory_lock_t **out) {
  if (directory == NULL || *directory == '\0' || out == NULL || *out != NULL)
    return HAL_EINVAL;
  jh_process_directory_lock_t *lock = malloc(sizeof *lock);
  if (lock == NULL)
    return HAL_ENOMEM;
#ifdef _WIN32
  wchar_t name[JH_DIRECTORY_MUTEX_CHARS];
  hal_status_t status = mutex_name(directory, name);
  lock->mutex = NULL;
  while (status == HAL_OK) {
    lock->mutex = CreateMutexW(NULL, FALSE, name);
    if (lock->mutex == NULL) {
      /* A mutex that a process with other rights created, for example of
       * another user, denies access until that process closes it. */
      if (GetLastError() != ERROR_ACCESS_DENIED)
        status = windows_status(GetLastError());
      else
        Sleep(10);
      continue;
    }
    /* An abandoned mutex belonged to a process that ended while holding it. */
    const DWORD waited = WaitForSingleObject(lock->mutex, INFINITE);
    if (waited != WAIT_OBJECT_0 && waited != WAIT_ABANDONED) {
      status = windows_status(GetLastError());
      (void)CloseHandle(lock->mutex);
      lock->mutex = NULL;
    }
    break;
  }
#else
  hal_status_t status = HAL_OK;
  lock->descriptor = open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (lock->descriptor < 0)
    status = errno_status(errno);
  while (status == HAL_OK && flock(lock->descriptor, LOCK_EX) != 0)
    if (errno != EINTR)
      status = errno == EBADF || errno == EINVAL ? HAL_EUNSUPPORTED
                                                 : errno_status(errno);
  if (status != HAL_OK && lock->descriptor >= 0)
    (void)close(lock->descriptor);
#endif
  if (status != HAL_OK) {
    free(lock);
    return status;
  }
  *out = lock;
  return HAL_OK;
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
