/** @file File service of jhbase on the HTTP server of the HAL. */
#include "hal/network/http/hal_http_files.h"

#ifdef HAL_ENABLE_HTTP_FILES

#include "hal/network/http/jh_http_server.h"

#define MAX_PATH_LENGTH (HAL_HTTP_FILES_PATH_MAX - 1u)

static jb_http_files_t *files_instance(void) {
  static jb_http_files_config_t config = {
      .max_mounts = HAL_HTTP_FILES_MAX_MOUNTS,
      .max_path = MAX_PATH_LENGTH,
      .max_read = HAL_HTTP_FILES_IO_BUFFER_SIZE,
  };
  static _Alignas(void *) unsigned char memory[JB_HTTP_FILES_MEMORY_SIZE(
      HAL_HTTP_FILES_MAX_MOUNTS, MAX_PATH_LENGTH)];
  static jb_http_files_t files;
  static bool prepared;
  if (!prepared) {
    config.server = jh_http_server_instance();
    prepared =
        jb_http_files_init(&files, &config, memory, sizeof(memory)) == HAL_OK;
  }
  return prepared ? &files : NULL;
}

hal_status_t hal_http_files_mount(const hal_http_files_config_t *config) {
  if (config == NULL) {
    return HAL_EINVAL;
  }
  hal_http_files_config_t mount = *config;
  if (mount.index_name == NULL) {
    mount.index_name = HAL_HTTP_FILES_DEFAULT_INDEX;
  }
  return jb_http_files_mount(files_instance(), &mount);
}

void hal_http_files_clear(void) { jb_http_files_clear(files_instance()); }

const char *hal_http_files_content_type_for_path(const char *path) {
  return jb_http_files_content_type_for_path(path);
}

hal_status_t hal_http_files_make_etag(const char *path,
                                      const hal_http_file_info_t *info,
                                      char *out, size_t out_size) {
  return jb_http_files_make_etag(path, info, out, out_size);
}

#endif /* HAL_ENABLE_HTTP_FILES */
