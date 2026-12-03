#ifndef JH_PROCESS_SUPPORT_H
#define JH_PROCESS_SUPPORT_H

/** @file jh_process_support.h
 * UTF-8 host paths for compiler and device-tool processes. */
#include "jh_failure.h"
#include <jb/file.h>

#ifdef __cplusplus
extern "C" {
#endif
/** Copy a process environment value as UTF-8. found distinguishes an unset
 * variable from an empty one. name is an ASCII environment key. */
hal_status_t jh_process_environment(const char *name, jb_string_t *out,
                                    bool *found);
/** Apply the host's Python os.path.normcase rules to a UTF-8 path.
 * out must be initialized. POSIX copies the path unchanged. */
hal_status_t jh_process_path_normcase(const char *path, jb_string_t *out);
/** Resolve the home used by Python expanduser. Empty user means the current
 * user; unknown users leave found false. The output uses UTF-8. */
hal_status_t jh_process_user_home(const char *user, jb_string_t *out,
                                  bool *found, jh_failure_t *failure);
/** Find an executable by its absolute/relative path or its name in PATH.
 * base is the absolute working directory. out receives an absolute path
 * without resolving symlinks, preserving executable names used by wrappers;
 * Windows appends .exe to a bare name without that suffix. With
 * absolute_entries_only, preserve explicit paths, search only absolute PATH
 * entries, and retain an unfound bare name for the device runner. Otherwise
 * relative entries use base and missing names return HAL_ENOENT. On POSIX
 * the unrestricted search skips files without execute permission. Inaccessible
 * PATH entries, including symlink loops, are skipped. */
hal_status_t jh_process_executable(const char *name, const char *base,
                                   bool absolute_entries_only, jb_string_t *out,
                                   jh_failure_t *failure);
/** Create an owned scratch directory beneath the OS temporary directory.
 * POSIX falls back to /tmp if TMPDIR cannot hold a temporary directory.
 * out must point to NULL. Release with jb_temp_dir_remove. */
hal_status_t jh_process_scratch(jb_temp_dir_t **out, jh_failure_t *failure);
/** Create the absolute path with exactly length bytes of data unless an entry
 * already exists there. The bytes go to the sibling "<path>.<pid>.jh-new"
 * first (jb_file_write_atomic: private permissions on POSIX), where pid is
 * the process ID. POSIX then links it to path and flushes the parent
 * directory; Windows moves it there without MOVEFILE_REPLACE_EXISTING.
 * Readers never see partial contents, and an entry another process creates
 * meanwhile, a link included, stays.
 * created is true when this call created path and false for an existing
 * entry, which is not an error. The sibling is removed in every case; a
 * failure after creation keeps created true.
 * @return HAL_OK, HAL_EINVAL, or a filesystem or allocation error. */
hal_status_t jh_process_publish_new(const char *path, const void *data,
                                    size_t length, bool *created);
/** Exclusive lock of a directory, held by one process at a time. */
typedef struct jh_process_directory_lock jh_process_directory_lock_t;
/** Wait until no other process holds the lock of the existing directory, then
 * take it. Nothing is created in the directory or elsewhere on disk: POSIX
 * locks the directory itself with flock(), Windows takes a named mutex of all
 * sessions whose name hashes the resolved, case-folded directory path. The
 * system releases the lock of a process that ends without unlocking. Another
 * acquisition by the same process waits as well on POSIX, but not from the
 * same thread on Windows.
 * out must point to NULL and receives the lock on success.
 * @return HAL_OK, HAL_EINVAL, HAL_ENOENT for a missing directory,
 *         HAL_EUNSUPPORTED for a file system without directory locks, or
 *         another system or allocation error. */
hal_status_t jh_process_lock_directory(const char *directory,
                                       jh_process_directory_lock_t **out);
/** Release and null a lock of jh_process_lock_directory; NULL and a NULL
 * lock are allowed. @return HAL_OK or the system error of the release. */
hal_status_t jh_process_unlock_directory(jh_process_directory_lock_t **lock);
#ifdef __cplusplus
}
#endif
#endif
