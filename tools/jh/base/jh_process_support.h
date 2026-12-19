#ifndef JH_PROCESS_SUPPORT_H
#define JH_PROCESS_SUPPORT_H

/** @file jh_process_support.h
 * UTF-8 host paths for compiler and device-tool processes. */
#include "jh_failure.h"
#include <jb/file.h>
#include <jb/process.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif
#ifdef _WIN32
/** Convert UTF-8 to a NUL-terminated Win32 path. Free the returned buffer. */
hal_status_t jh_win_wide_path(const char *path, wchar_t **out);
/** Copy NUL-terminated Win32 text into an initialized UTF-8 string. */
hal_status_t jh_win_utf8_text(const wchar_t *wide, jb_string_t *out);
#endif
/** Standard output and error of a helper process, both initialized. */
typedef struct {
  jb_string_t out, error;
} jh_process_capture_t;
/** jb_process_options_t output callback appending each stream to the
 * jh_process_capture_t at the start of context, at most 16 MiB per stream.
 * @return HAL_OK, HAL_EOVERFLOW past the limit or a string error. */
hal_status_t jh_process_capture(void *context, jb_process_stream_t stream,
                                const unsigned char *data, size_t length);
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
#ifdef _WIN32
/** Find a Windows executable or batch launcher in PATH directory order. */
hal_status_t jh_process_windows_command(const char *name, const char *base,
                                        jb_string_t *out,
                                        jh_failure_t *failure);
#endif
/** Check a resolved path before launch. The file must be regular and allow
 * execution on POSIX or be a Win32/Win64 executable on Windows. On failure,
 * record the path and the filesystem or executable-type status. */
hal_status_t jh_process_check_executable(const char *path,
                                         jh_failure_t *failure);
/** Create an owned scratch directory beneath the OS temporary directory.
 * POSIX falls back to /tmp if TMPDIR cannot hold a temporary directory.
 * out must point to NULL. Release with jb_temp_dir_remove. */
hal_status_t jh_process_scratch(jb_temp_dir_t **out, jh_failure_t *failure);
/** Create the absolute path with exactly length bytes of data unless an entry
 * already exists there. The bytes go to the sibling "<path>.<pid>.jh-new"
 * with jb_file_write_atomic_mode and mode 0600, where pid is the process ID.
 * POSIX then links it to path and flushes the parent directory. Windows moves
 * it there without MOVEFILE_REPLACE_EXISTING.
 * Readers never see partial contents, and an entry another process creates
 * meanwhile, a link included, stays.
 * created is true when this call created path and false for an existing
 * entry, which is not an error. The sibling is removed in every case; a
 * failure after creation keeps created true.
 * @return HAL_OK, HAL_EINVAL, or a filesystem or allocation error. */
hal_status_t jh_process_publish_new(const char *path, const void *data,
                                    size_t length, bool *created);
/** Wait milliseconds, polling canceled (NULL: never) before every step of at
 * most 50 ms and once at the end. A signal can shorten a POSIX step.
 * @return HAL_OK, or HAL_ECANCELED once canceled returns true. */
hal_status_t jh_process_wait(uint32_t milliseconds, jb_cancel_fn canceled,
                             void *context);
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
/** Take the build lock file path of directory. A lock another process holds
 * is announced once on progress, then awaited until it is free or canceled
 * says so; *waited tells. On POSIX a lock file replaced meanwhile is
 * released again with HAL_ECONFIG. */
hal_status_t jh_process_lock_build(const char *path, const char *directory,
                                   FILE *progress, jb_cancel_fn canceled,
                                   void *context, bool *waited,
                                   jb_file_lock_t **out);
/** The reason of a failed lock call for its diagnostic: "canceled" for
 * HAL_ECANCELED, a lock file or directory replaced while the call waited for
 * HAL_ECONFIG, the status name otherwise. */
const char *jh_process_lock_reason(hal_status_t status);
/** Coordinate builds with cleanup. On POSIX builds can hold shared locks
 * while cleanup requires an exclusive lock. Windows uses the same named
 * mutex for both modes. Set waited and write to progress, when supplied, once
 * the first lock attempt is busy. On POSIX a directory replaced before the
 * lock is taken fails with HAL_ECONFIG. */
hal_status_t jh_process_lock_directory_mode(const char *directory, bool shared,
                                            jb_cancel_fn canceled,
                                            void *context, bool *waited,
                                            FILE *progress,
                                            jh_process_directory_lock_t **out);
/** Release and null a lock of jh_process_lock_directory; NULL and a NULL
 * lock are allowed. @return HAL_OK or the system error of the release. */
hal_status_t jh_process_unlock_directory(jh_process_directory_lock_t **lock);
/** Remove every entry of the existing directory except the one named keep,
 * which stays untouched, so a lock file held there keeps its identity. POSIX
 * moves the other entries by their native names, which need not be UTF-8,
 * into the subdirectory named trash and removes it with jb_fs_remove; a trash
 * left by an interrupted call goes first. Windows lists the entries with
 * jb_fs_list, which refuses a name with an unpaired surrogate (HAL_EPROTO).
 * Links are removed, never followed. keep and trash are distinct nonempty
 * names. @return HAL_OK, HAL_EINVAL, or a filesystem or allocation error; a
 * failure can leave some entries moved into trash. */
hal_status_t jh_process_clear_directory(const char *directory, const char *keep,
                                        const char *trash);

/** tempfile.gettempdir() of Python: the first of TMPDIR, TEMP, TMP (when
 * nonempty), the platform directories (Windows ~\AppData\Local\Temp,
 * %SYSTEMROOT%\Temp, c:\temp, c:\tmp, \temp, \tmp; POSIX /tmp, /var/tmp,
 * /usr/tmp) and the working directory that accepts a new entry, made
 * absolute lexically as os.path.abspath does. "." becomes the working
 * directory, which Python keeps as ".". Python probes with a file and this
 * function with a private directory, removed at once. out must be
 * initialized. HAL_ENOENT when no candidate accepts an entry. */
hal_status_t jh_process_temp_directory(jb_string_t *out, jh_failure_t *failure);
/** The ID of the calling process. */
uint32_t jh_process_id(void);
/** process_start_identity() of the Python adapters, which tells a process
 * from a later one with the same ID: "linux:<boot_id>:<start time>" of
 * /proc/<pid>/stat and /proc/sys/kernel/random/boot_id, or
 * "windows:<creation FILETIME>". out (initialized) is empty for a process
 * that cannot be queried, also when its stat is not valid UTF-8.
 * @return HAL_OK or the status of the string. */
hal_status_t jh_process_start_identity(uint32_t pid, jb_string_t *out);
/** Also distinguish a confirmed exit from a process we cannot inspect.
 * An empty identity alone does not establish that the PID is free. */
hal_status_t jh_process_probe_identity(uint32_t pid, jb_string_t *out,
                                       bool *exited);
/** process_cmdline() of the Python adapters: Linux /proc/<pid>/cmdline with
 * NUL bytes as spaces, stripped and decoded with replacement; Windows the
 * full image name. out (initialized) is empty when unavailable.
 * @return HAL_OK or the status of the string. */
hal_status_t jh_process_command_line(uint32_t pid, jb_string_t *out);
/** Ask a process to release its devices: SIGUSR1 on POSIX. Windows has no
 * such signal and returns HAL_EUNSUPPORTED. @return HAL_OK, HAL_ENOENT for a
 * process that does not exist, HAL_EPERM without permission. */
hal_status_t jh_process_request_release(uint32_t pid);
/** SIGTERM on POSIX, TerminateProcess() with exit code 1 on Windows.
 * @return HAL_OK, HAL_ENOENT for a process that does not exist, HAL_EPERM
 * without permission or another system error. */
hal_status_t jh_process_terminate(uint32_t pid);
#ifdef __cplusplus
}
#endif
#endif
