#include "jh_git_url.h"
#include <string.h>

static hal_status_t join_part(jb_string_t *path, size_t root, const char *part,
                              size_t length) {
  if (length == 0 || (length == 1 && part[0] == '.'))
    return HAL_OK;
  const bool parent = length == 2 && memcmp(part, "..", 2) == 0;
  const char *data = jb_string_data(path);
  const size_t size = jb_string_size(path);
  if (parent) {
    if (size == root && root != 0)
      return HAL_OK;
    size_t start = size;
    while (start > root && data[start - 1] != '/')
      --start;
    if (start < size &&
        !(size - start == 2 && memcmp(data + start, "..", 2) == 0))
      return jb_string_resize(path, start > root ? start - 1 : start, '\0');
  }
  hal_status_t status = HAL_OK;
  if (size != 0 && data[size - 1] != '/')
    status = jb_string_append(path, "/", 1);
  return status == HAL_OK ? jb_string_append(path, part, length) : status;
}

static hal_status_t normalize(const jb_string_t *input, jb_string_t *path) {
  const char *cursor = jb_string_data(input);
  size_t root = 0;
  if (cursor[0] == '/')
    root = cursor[1] == '/' && cursor[2] != '/' ? 2 : 1;
  hal_status_t status = jb_string_assign(path, cursor, root);
  cursor += root;
  while (*cursor != '\0' && status == HAL_OK) {
    const size_t length = strcspn(cursor, "/");
    status = join_part(path, root, cursor, length);
    cursor += length;
    if (*cursor == '/')
      ++cursor;
  }
  if (status == HAL_OK && jb_string_size(path) == 0)
    status = jb_string_append(path, ".", 1);
  return status;
}

hal_status_t jh_git_relative_url(const char *repository, const char *url,
                                 jb_string_t *out) {
  if (repository == NULL || url == NULL || out == NULL)
    return HAL_EINVAL;
  if (strncmp(url, "./", 2) != 0 && strncmp(url, "../", 3) != 0)
    return jb_string_assign(out, url, strlen(url));

  /* Keep the scheme and authority, or the Git scp-style host prefix.
   * Relative paths are always normalized with POSIX separators. */
  const char *scheme = strstr(repository, "://");
  const char *path = repository;
  if (scheme != NULL) {
    const char *authority = scheme + 3;
    path = authority + strcspn(authority, "/?#");
  } else {
    const char *colon = strrchr(repository, ':');
    if (colon != NULL)
      path = colon + 1;
  }
  const char *suffix =
      path + (scheme != NULL ? strcspn(path, "?#") : strlen(path));
  size_t length = (size_t)(suffix - path);
  while (length != 0 && path[length - 1] == '/')
    --length;

  jb_string_t joined = {0}, normalized = {0};
  hal_status_t status = jb_string_init(&joined, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&normalized, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_assign(&joined, path, length);
  if (status == HAL_OK && scheme == NULL) {
    char *bytes = jb_string_mutable_data(&joined);
    for (size_t i = 0; i < length; ++i)
      if (bytes[i] == '\\')
        bytes[i] = '/';
  }
  if (status == HAL_OK)
    status = jb_string_append(&joined, "/", 1);
  if (status == HAL_OK)
    status = jb_string_append(&joined, url, strlen(url));
  if (status == HAL_OK)
    status = normalize(&joined, &normalized);
  if (status == HAL_OK)
    status = jb_string_assign(out, repository, (size_t)(path - repository));
  if (status == HAL_OK)
    status = jb_string_append(out, jb_string_data(&normalized),
                              jb_string_size(&normalized));
  if (status == HAL_OK)
    status = jb_string_append(out, suffix, strlen(suffix));
  jb_string_destroy(&normalized);
  jb_string_destroy(&joined);
  return status;
}
