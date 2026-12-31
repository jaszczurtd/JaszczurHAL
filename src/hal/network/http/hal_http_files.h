#pragma once

#include "hal/core/hal_layout_check.h"

#include "hal/core/hal_config.h"

#ifdef HAL_ENABLE_HTTP_FILES

#include "hal/core/hal_status.h"
#include "hal/network/http/hal_http_server.h"

#include <jb/http_files.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * @file hal_http_files.h
 * @brief File serving and uploads on top of hal_http_server.
 *
 * One instance of the jhbase file service (jb/http_files.h) with static
 * memory. It does not depend on a concrete filesystem API: an application or
 * backend supplies stat/read/write callbacks, so the same HTTP layer can serve
 * files from LittleFS, FatFs/SD, RAM, flash assets or tests.
 *
 * A file has to fit in the response buffer of the server and an upload in its
 * request buffer. The callbacks run inside hal_http_server_poll() and must not
 * call functions of this module.
 */

/** @brief Directories served at once. */
#ifndef HAL_HTTP_FILES_MAX_MOUNTS
#define HAL_HTTP_FILES_MAX_MOUNTS 2u
#endif

/** @brief Size of a path, URL prefix or index name with its NUL. */
#ifndef HAL_HTTP_FILES_PATH_MAX
#define HAL_HTTP_FILES_PATH_MAX 128u
#endif

/** @brief Buffer size for hal_http_files_make_etag(); 30 is always enough. */
#ifndef HAL_HTTP_FILES_ETAG_MAX
#define HAL_HTTP_FILES_ETAG_MAX 48u
#endif

/** @brief Most bytes requested from one call of the read callback; fewer when
 *         the response has less room left. */
#ifndef HAL_HTTP_FILES_IO_BUFFER_SIZE
#define HAL_HTTP_FILES_IO_BUFFER_SIZE 128u
#endif

/** @brief File served for a directory when the mount names none. */
#ifndef HAL_HTTP_FILES_DEFAULT_INDEX
#define HAL_HTTP_FILES_DEFAULT_INDEX "index.html"
#endif

#if HAL_HTTP_FILES_MAX_MOUNTS < 1
#error "HAL_HTTP_FILES_MAX_MOUNTS must be at least 1"
#endif

#if HAL_HTTP_FILES_PATH_MAX < 8
#error "HAL_HTTP_FILES_PATH_MAX must be at least 8"
#endif

#if HAL_HTTP_FILES_ETAG_MAX < 16
#error "HAL_HTTP_FILES_ETAG_MAX must be at least 16"
#endif

#if HAL_HTTP_FILES_IO_BUFFER_SIZE < 16
#error "HAL_HTTP_FILES_IO_BUFFER_SIZE must be at least 16"
#endif

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief What a stat callback knows about a path; zero on entry.
 *
 * Fields: exists, is_dir (a directory is not served), size in bytes, mtime
 * (changes together with the contents), content_type and etag. A NULL
 * content_type is chosen by the extension and a NULL etag is made from the
 * path, size and mtime. Both strings must stay valid until the answer is sent.
 */
typedef jb_http_file_info_t hal_http_file_info_t;

/** @brief Describe a path: path, information to fill and the pointer of the
 *         mount. Any status but HAL_OK is answered with 404. */
typedef jb_http_file_stat_t hal_http_file_stat_cb_t;

/** @brief Read a part of a file: path, offset, buffer, its size, number of
 *         bytes read and the pointer of the mount. Zero bytes end the file. Any
 *         status but HAL_OK, and more bytes than the size, are answered with
 *         500. */
typedef jb_http_file_read_t hal_http_file_read_cb_t;

/** @brief Store an uploaded file: path, offset, data, its size, whether these
 *         bytes end the file and the pointer of the mount. One call carries the
 *         whole file. Any status but HAL_OK is answered with 500. */
typedef jb_http_file_write_t hal_http_file_write_cb_t;

/** @brief Form of an upload: one of the HAL_HTTP_FILE_UPLOAD_* values. */
typedef jb_http_file_upload_t hal_http_file_upload_t;

/** @brief PUT whose body is the file. */
#define HAL_HTTP_FILE_UPLOAD_RAW JB_HTTP_FILE_UPLOAD_RAW
/** @brief POST of a multipart/form-data form. */
#define HAL_HTTP_FILE_UPLOAD_MULTIPART JB_HTTP_FILE_UPLOAD_MULTIPART

/**
 * @brief Authorize an upload before any request body is parsed or written:
 *        request, form of the upload and the pointer of the mount.
 *
 * Return HAL_OK to allow the operation. Every other status denies it with an
 * HTTP 403 response.
 */
typedef jb_http_file_authorize_t hal_http_file_authorize_cb_t;

/**
 * @brief One served directory; hal_http_files_mount() copies its strings.
 *
 * Fields: url_prefix, a path starting with '/' under which the files appear;
 * fs_root, the directory put before every path, NULL for "/"; index_name, NULL
 * for HAL_HTTP_FILES_DEFAULT_INDEX; upload_path of multipart uploads, NULL for
 * "/upload"; enable_upload; stat and read, both required; write and
 * authorize_upload, both required with enable_upload; user, passed to the
 * callbacks.
 */
typedef jb_http_mount_config_t hal_http_files_config_t;

/**
 * @brief Serve a directory.
 *
 * Registers prefix routes for GET and HEAD and, with uploads, a prefix route
 * for PUT and a route for POST. They replace routes with the same paths, also
 * when the call then fails with HAL_ENOMEM.
 *
 * A multipart form may name the directory of the files behind it in a part
 * called "path". A part ends at the complete boundary of the form, so a file
 * may contain lines starting with "--". The parameters of a part may stand
 * without quotes. A form with damaged part headers gets 400, a NUL in the
 * directory or in a file name gets 500. Files before a damaged part are already
 * stored.
 * @return HAL_OK, HAL_EINVAL for a missing field or for a url_prefix or
 *         upload_path that does not start with '/' or does not fit in
 *         HAL_HTTP_FILES_PATH_MAX, HAL_EOVERFLOW for an fs_root or index_name
 *         that does not fit, HAL_ENOMEM when HAL_HTTP_FILES_MAX_MOUNTS
 *         directories are mounted, or a status of hal_http_server_route().
 */
hal_status_t hal_http_files_mount(const hal_http_files_config_t *config);

/** @brief Forget all mounts and remove their routes. */
void hal_http_files_clear(void);

/** @brief Choose a content type by the file extension, ignoring ASCII case;
 *         application/octet-stream for NULL or an unknown extension. */
const char *hal_http_files_content_type_for_path(const char *path);

/**
 * @brief Make a weak ETag from the path, size and modification time.
 * @param info Description of the file; only size and mtime count.
 * @param out Receives the ETag with its quotes and a NUL.
 * @return HAL_OK, HAL_EINVAL, or HAL_EOVERFLOW when out is too small; out is
 *         then unchanged.
 */
hal_status_t hal_http_files_make_etag(const char *path,
                                      const hal_http_file_info_t *info,
                                      char *out, size_t out_size);

#ifdef __cplusplus
}
#endif

#endif /* HAL_ENABLE_HTTP_FILES */
