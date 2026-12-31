// What the HAL adds to the file service of jhbase: one instance on the server
// of the HAL with the limits from the HAL_HTTP_FILES_* macros. jhbase tests the
// service itself. test_hal_http_files_limits is this file with other limits.
#include "hal/core/hal_array.h"
#include "hal/impl/.mock/hal_mock.h"
#include "hal/network/http/hal_http_files.h"
#include "support/http_server_test_helpers.h"
#include "utils/unity.h"

#include <stdio.h>
#include <string.h>

typedef struct {
  bool used;
  char path[HAL_HTTP_FILES_PATH_MAX];
  uint8_t data[256];
  size_t len;
  uint32_t mtime;
} mem_file_t;

static mem_file_t s_files[4];
static unsigned s_authorize_calls;
static hal_http_file_upload_t s_last_upload;
static size_t s_largest_read;

static mem_file_t *add_file(const char *path, const char *text);

void setUp(void) {
  hal_mock_serial_reset();
  hal_mock_tcp_reset();
  hal_http_server_stop();
  hal_http_server_clear_routes();
  hal_http_files_clear();
  memset(s_files, 0, sizeof(s_files));
  s_authorize_calls = 0u;
  s_last_upload = HAL_HTTP_FILE_UPLOAD_RAW;
  s_largest_read = 0u;
  (void)add_file("/www/" HAL_HTTP_FILES_DEFAULT_INDEX, "<b>x</b>");
}

void tearDown(void) {
  hal_http_server_stop();
  hal_http_server_clear_routes();
  hal_http_files_clear();
}

static mem_file_t *find_file(const char *path) {
  for (size_t i = 0u; i < COUNTOF(s_files); ++i) {
    if (s_files[i].used && strcmp(s_files[i].path, path) == 0) {
      return &s_files[i];
    }
  }
  return NULL;
}

static mem_file_t *add_file(const char *path, const char *text) {
  for (size_t i = 0u; i < COUNTOF(s_files); ++i) {
    if (!s_files[i].used) {
      mem_file_t *file = &s_files[i];
      memset(file, 0, sizeof(*file));
      snprintf(file->path, sizeof(file->path), "%s", path);
      file->len = strlen(text);
      memcpy(file->data, text, file->len);
      file->mtime = 1234u;
      file->used = true;
      return file;
    }
  }
  return NULL;
}

static hal_status_t mem_stat(const char *path, hal_http_file_info_t *out,
                             void *user) {
  (void)user;
  mem_file_t *file = find_file(path);
  if (!file) {
    return HAL_ENOENT;
  }
  memset(out, 0, sizeof(*out));
  out->exists = true;
  out->size = file->len;
  out->mtime = file->mtime;
  return HAL_OK;
}

static hal_status_t mem_read(const char *path, size_t offset, void *buffer,
                             size_t max_len, size_t *out_len, void *user) {
  (void)user;
  mem_file_t *file = find_file(path);
  if (!file || !buffer || !out_len) {
    return HAL_EINVAL;
  }
  if (max_len > s_largest_read) {
    s_largest_read = max_len;
  }
  if (offset >= file->len) {
    *out_len = 0u;
    return HAL_OK;
  }
  size_t len = file->len - offset;
  if (len > max_len) {
    len = max_len;
  }
  memcpy(buffer, file->data + offset, len);
  *out_len = len;
  return HAL_OK;
}

static hal_status_t mem_write(const char *path, size_t offset, const void *data,
                              size_t len, bool final, void *user) {
  (void) final;
  (void)user;
  if (!path || (!data && len > 0u) || offset + len > sizeof(s_files[0].data)) {
    return HAL_EINVAL;
  }
  mem_file_t *file = find_file(path);
  if (!file) {
    file = add_file(path, "");
  }
  if (!file) {
    return HAL_ENOMEM;
  }
  if (len > 0u) {
    memcpy(file->data + offset, data, len);
  }
  file->len = offset + len;
  file->mtime++;
  return HAL_OK;
}

static hal_status_t authorize_upload(const hal_http_request_t *request,
                                     hal_http_file_upload_t upload,
                                     void *user) {
  (void)user;
  TEST_ASSERT_NOT_NULL(request);
  ++s_authorize_calls;
  s_last_upload = upload;
  return HAL_OK;
}

static void mount_files(void) {
  hal_http_files_config_t cfg = {};
  cfg.url_prefix = "/fs";
  cfg.fs_root = "/www";
  cfg.upload_path = "/upload";
  cfg.enable_upload = true;
  cfg.stat = mem_stat;
  cfg.read = mem_read;
  cfg.write = mem_write;
  cfg.authorize_upload = authorize_upload;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_http_files_mount(&cfg));
}

static void socket_text(hal_tcp_socket_t socket, char *out, size_t out_size) {
  uint16_t len = hal_mock_tcp_get_last_tx_len(socket);
  TEST_ASSERT_LESS_THAN(out_size, len);
  memcpy(out, hal_mock_tcp_get_last_tx_payload(socket), len);
  out[len] = '\0';
}

void test_get_file_serves_body_content_type_and_etag(void) {
  mount_files();

  (void)add_file("/www/a.html", "<b>a</b>");
  hal_tcp_socket_t socket =
      send_http_request(8110u, "GET /fs/a.html HTTP/1.1\r\nHost: unit\r\n\r\n");

  assert_response_contains(socket, "HTTP/1.1 200 OK\r\n");
  assert_response_contains(socket,
                           "Content-Type: text/html; charset=utf-8\r\n");
  assert_response_contains(socket, "ETag: W/\"");
  assert_response_contains(socket, "\r\n\r\n<b>a</b>");

  // A mount without an index name uses the one of the HAL.
  assert_response_contains(
      send_http_request(8110u, "GET /fs/ HTTP/1.1\r\n\r\n"),
      "\r\n\r\n<b>x</b>");
}

void test_if_none_match_returns_not_modified(void) {
  mount_files();
  (void)add_file("/www/a", "<b>a</b>");
  hal_http_file_info_t info = {};
  TEST_ASSERT_EQUAL_INT(HAL_OK, mem_stat("/www/a", &info, NULL));
  char etag[HAL_HTTP_FILES_ETAG_MAX];
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_http_files_make_etag("/www/a", &info, etag, sizeof(etag)));

  char request[256];
  int written = snprintf(request, sizeof(request),
                         "GET /fs/a HTTP/1.1\r\nHost: unit\r\n"
                         "If-None-Match: %s\r\n\r\n",
                         etag);
  TEST_ASSERT_GREATER_THAN(0, written);
  TEST_ASSERT_LESS_THAN((int)sizeof(request), written);

  hal_tcp_socket_t socket = send_http_request(8111u, request);
  char text[768];
  socket_text(socket, text, sizeof(text));
  TEST_ASSERT_NOT_NULL(strstr(text, "HTTP/1.1 304 Not Modified\r\n"));
  TEST_ASSERT_NOT_NULL(strstr(text, "Content-Length: 0\r\n"));
  TEST_ASSERT_NULL(strstr(text, "<b>a</b>"));
}

void test_raw_put_writes_file_under_mounted_root(void) {
  mount_files();
  const char request[] =
      "PUT /fs/raw.txt HTTP/1.1\r\nHost: unit\r\nContent-Length: 8\r\n\r\n"
      "raw body";

  hal_tcp_socket_t socket = send_http_request(8112u, request);

  assert_response_contains(socket, "HTTP/1.1 201 Created\r\n");
  mem_file_t *file = find_file("/www/raw.txt");
  TEST_ASSERT_NOT_NULL(file);
  TEST_ASSERT_EQUAL_UINT(8u, file->len);
  TEST_ASSERT_EQUAL_MEMORY("raw body", file->data, 8u);
  TEST_ASSERT_EQUAL_UINT(1u, s_authorize_calls);
  TEST_ASSERT_EQUAL_INT(HAL_HTTP_FILE_UPLOAD_RAW, s_last_upload);
}

void test_multipart_upload_writes_file_part(void) {
  mount_files();
  const char body[] =
      "--AaB03x\r\n"
      "Content-Disposition: form-data; name=\"path\"\r\n\r\n"
      "logs\r\n"
      "--AaB03x\r\n"
      "Content-Disposition: form-data; name=\"file\"; filename=\"new.txt\"\r\n"
      "Content-Type: text/plain\r\n\r\n"
      "hello upload\r\n"
      "--AaB03x--\r\n";

  char request[512];
  int written =
      snprintf(request, sizeof(request),
               "POST /upload HTTP/1.1\r\nHost: unit\r\n"
               "Content-Type: multipart/form-data; boundary=AaB03x\r\n"
               "Content-Length: %u\r\n\r\n%s",
               (unsigned)strlen(body), body);
  TEST_ASSERT_GREATER_THAN(0, written);
  TEST_ASSERT_LESS_THAN((int)sizeof(request), written);

  hal_tcp_socket_t socket = send_http_request(8113u, request);

  assert_response_contains(socket, "HTTP/1.1 201 Created\r\n");
  mem_file_t *file = find_file("/www/logs/new.txt");
  TEST_ASSERT_NOT_NULL(file);
  TEST_ASSERT_EQUAL_UINT(strlen("hello upload"), file->len);
  TEST_ASSERT_EQUAL_MEMORY("hello upload", file->data, strlen("hello upload"));
  TEST_ASSERT_EQUAL_UINT(1u, s_authorize_calls);
  TEST_ASSERT_EQUAL_INT(HAL_HTTP_FILE_UPLOAD_MULTIPART, s_last_upload);
}

void test_api_rejects_invalid_configuration(void) {
  hal_http_files_config_t cfg = {};
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_http_files_mount(NULL));
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_http_files_mount(&cfg));
  cfg.url_prefix = "/fs";
  cfg.stat = mem_stat;
  cfg.read = mem_read;
  cfg.enable_upload = true;
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_http_files_mount(&cfg));
  cfg.write = mem_write;
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_http_files_mount(&cfg));
  TEST_ASSERT_EQUAL_STRING("application/json",
                           hal_http_files_content_type_for_path("x.json"));
  TEST_ASSERT_EQUAL_STRING("application/octet-stream",
                           hal_http_files_content_type_for_path("x.unknown"));
}

/* Ask for a file whose path below the root has this length. */
static hal_tcp_socket_t get_path_of(size_t length) {
  static const char start[] = "GET /fs/";
  static const char end[] = " HTTP/1.1\r\n\r\n";
  char request[COUNTOF(start) + HAL_HTTP_FILES_PATH_MAX + COUNTOF(end)] = {};
  const size_t name_length = length - strlen("/www/");
  strcpy(request, start);
  memset(request + strlen(start), 'n', name_length);
  strcat(request, end);
  return send_http_request(8120u, request);
}

void test_limits_of_the_paths_and_reads(void) {
  mount_files();
  char path[HAL_HTTP_FILES_PATH_MAX] = "/www/";
  memset(path + 5, 'n', sizeof(path) - 6u);
  char text[HAL_HTTP_FILES_IO_BUFFER_SIZE + 2u] = {};
  memset(text, 'd', sizeof(text) - 1u);
  TEST_ASSERT_NOT_NULL(add_file(path, text));
  assert_response_contains(get_path_of(HAL_HTTP_FILES_PATH_MAX - 1u), text);
  TEST_ASSERT_EQUAL_UINT(HAL_HTTP_FILES_IO_BUFFER_SIZE, s_largest_read);
  assert_response_contains(get_path_of(HAL_HTTP_FILES_PATH_MAX),
                           "HTTP/1.1 403 Forbidden\r\n");
}

static hal_status_t mount_at(unsigned number) {
  char prefix[8];
  snprintf(prefix, sizeof(prefix), "/m%u", number);
  hal_http_files_config_t cfg = {};
  cfg.url_prefix = prefix;
  cfg.fs_root = "/www";
  cfg.stat = mem_stat;
  cfg.read = mem_read;
  return hal_http_files_mount(&cfg);
}

void test_limit_of_the_mounts_and_clear(void) {
  static const char request[] = "GET /m0/ HTTP/1.1\r\n\r\n";
  for (unsigned i = 0u; i < HAL_HTTP_FILES_MAX_MOUNTS; ++i) {
    TEST_ASSERT_EQUAL_INT(HAL_OK, mount_at(i));
  }
  TEST_ASSERT_EQUAL_INT(HAL_ENOMEM, mount_at(HAL_HTTP_FILES_MAX_MOUNTS));
  assert_response_contains(send_http_request(8121u, request),
                           "HTTP/1.1 200 OK\r\n");
  hal_http_files_clear();
  assert_response_contains(send_http_request(8121u, request),
                           "HTTP/1.1 404 Not Found\r\n");
  TEST_ASSERT_EQUAL_INT(HAL_OK, mount_at(0u));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_get_file_serves_body_content_type_and_etag);
  RUN_TEST(test_if_none_match_returns_not_modified);
  RUN_TEST(test_raw_put_writes_file_under_mounted_root);
  RUN_TEST(test_multipart_upload_writes_file_part);
  RUN_TEST(test_api_rejects_invalid_configuration);
  RUN_TEST(test_limits_of_the_paths_and_reads);
  RUN_TEST(test_limit_of_the_mounts_and_clear);
  return UNITY_END();
}
