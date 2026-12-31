// What the HAL adds to the HTTP server of jhbase: its transport over hal_tcp,
// the limits from the HAL_HTTP_SERVER_* macros, the listener and the statuses.
// jhbase tests the server itself. test_hal_http_server_limits is this file with
// small limits of which no two are equal.
#include "hal/impl/.mock/hal_mock.h"
#include "hal/network/http/hal_http_server.h"
#include "support/http_server_test_helpers.h"
#include "support/network_test_helpers.h"
#include "utils/unity.h"

#include <stdio.h>
#include <string.h>

static bool s_seen_handler;
static unsigned s_handler_calls;
static size_t s_seen_header_count;
static char s_seen_path[32];
static char s_seen_query[32];
static char s_seen_body[64];
static char s_seen_content_type[64];
static char s_seen_custom_header[64];
static size_t s_seen_body_len;

void setUp(void) {
  hal_mock_serial_reset();
  hal_mock_tcp_reset();
  hal_mock_set_millis(0u);
  hal_http_server_stop();
  hal_http_server_clear_routes();
  s_seen_handler = false;
  s_handler_calls = 0u;
  s_seen_header_count = 0u;
  s_seen_path[0] = '\0';
  s_seen_query[0] = '\0';
  s_seen_body[0] = '\0';
  s_seen_content_type[0] = '\0';
  s_seen_custom_header[0] = '\0';
  s_seen_body_len = 0u;
}

void tearDown(void) {
  hal_http_server_stop();
  hal_http_server_clear_routes();
}

static hal_status_t hello_handler(const hal_http_request_t *request,
                                  hal_http_response_t *response, void *user) {
  (void)user;
  s_seen_handler = true;
  s_seen_header_count = request->header_count;
  ++s_handler_calls;
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_http_response_set_content_type(response, "text/plain"));
  return hal_http_response_write_str(response, "hello\n");
}

static hal_status_t post_handler(const hal_http_request_t *request,
                                 hal_http_response_t *response, void *user) {
  (void)user;
  s_seen_handler = true;
  strncpy(s_seen_path, request->path, sizeof(s_seen_path) - 1u);
  strncpy(s_seen_query, request->query, sizeof(s_seen_query) - 1u);
  s_seen_body_len = request->body_len;
  strncpy(s_seen_body, request->body, sizeof(s_seen_body) - 1u);
  const char *content_type =
      hal_http_request_get_header(request, "content-type");
  const char *custom = hal_http_request_get_header(request, "X-Unit");
  if (content_type) {
    strncpy(s_seen_content_type, content_type,
            sizeof(s_seen_content_type) - 1u);
  }
  if (custom) {
    strncpy(s_seen_custom_header, custom, sizeof(s_seen_custom_header) - 1u);
  }

  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_http_response_set_status(response, 201u, "Created"));
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_http_response_set_content_type(response, "application/json"));
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_http_response_set_header(response, "X-Reply", "accepted"));
  return hal_http_response_write_str(response, "{\"ok\":true}");
}

static hal_status_t prefix_handler(const hal_http_request_t *request,
                                   hal_http_response_t *response, void *user) {
  (void)user;
  s_seen_handler = true;
  strncpy(s_seen_path, request->path, sizeof(s_seen_path) - 1u);
  return hal_http_response_write_str(response, "prefix");
}

void test_get_route_sends_ok_response(void) {
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        hal_http_server_route(HAL_HTTP_METHOD_GET, "/hello",
                                              hello_handler, NULL));

  hal_tcp_socket_t socket =
      send_http_request(8080u, "GET /hello HTTP/1.1\r\nHost: unit\r\n\r\n");

  TEST_ASSERT_TRUE(s_seen_handler);
  expect_text_answer(socket, "200 OK", 6u, "hello\n");
}

void test_post_route_exposes_query_and_body(void) {
  TEST_ASSERT_EQUAL_INT(
      HAL_OK,
      hal_http_server_route(HAL_HTTP_METHOD_POST, "/api", post_handler, NULL));

  hal_tcp_socket_t socket = send_http_request(
      8081u, "POST /api?mode=test HTTP/1.1\r\nHost: unit\r\n"
             "Content-Type: application/json\r\nX-Unit: yes\r\n"
             "Content-Length: 7\r\n\r\npayload");

  TEST_ASSERT_TRUE(s_seen_handler);
  TEST_ASSERT_EQUAL_STRING("/api", s_seen_path);
  TEST_ASSERT_EQUAL_STRING("mode=test", s_seen_query);
  TEST_ASSERT_EQUAL_UINT(7u, s_seen_body_len);
  TEST_ASSERT_EQUAL_STRING("payload", s_seen_body);
  TEST_ASSERT_EQUAL_STRING("application/json", s_seen_content_type);
  TEST_ASSERT_EQUAL_STRING("yes", s_seen_custom_header);
  assert_response_contains(socket, "HTTP/1.1 201 Created\r\n");
  assert_response_contains(socket, "Content-Type: application/json\r\n");
  assert_response_contains(socket, "X-Reply: accepted\r\n");
  assert_response_contains(socket, "Content-Length: 11\r\n");
  assert_response_contains(socket, "\r\n\r\n{\"ok\":true}");
}

void test_api_rejects_invalid_configuration(void) {
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_http_server_start(0u));
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL,
                        hal_http_server_route(HAL_HTTP_METHOD_UNKNOWN, "/x",
                                              hello_handler, NULL));
  TEST_ASSERT_EQUAL_INT(
      HAL_EINVAL,
      hal_http_server_route(HAL_HTTP_METHOD_GET, "bad", hello_handler, NULL));
  TEST_ASSERT_EQUAL_INT(
      HAL_EINVAL, hal_http_server_route(HAL_HTTP_METHOD_GET, "/x", NULL, NULL));
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL,
                        hal_http_server_route_prefix(HAL_HTTP_METHOD_GET, "bad",
                                                     hello_handler, NULL));
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL,
                        hal_http_response_write_str(NULL, "invalid"));
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL,
                        hal_http_response_set_header(NULL, "X-Test", "yes"));
  TEST_ASSERT_NULL(hal_http_request_get_header(NULL, "Content-Type"));
  TEST_ASSERT_EQUAL_STRING("GET",
                           hal_http_method_to_string(HAL_HTTP_METHOD_GET));
  TEST_ASSERT_EQUAL_STRING("UNKNOWN",
                           hal_http_method_to_string(HAL_HTTP_METHOD_UNKNOWN));
}

void test_prefix_route_matches_nested_path(void) {
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_http_server_route_prefix(HAL_HTTP_METHOD_GET, "/assets",
                                           prefix_handler, NULL));

  hal_tcp_socket_t socket = send_http_request(
      8085u, "GET /assets/app.js HTTP/1.1\r\nHost: unit\r\n\r\n");

  TEST_ASSERT_TRUE(s_seen_handler);
  TEST_ASSERT_EQUAL_STRING("/assets/app.js", s_seen_path);
  assert_response_contains(socket, "HTTP/1.1 200 OK\r\n");
  assert_response_contains(socket, "\r\n\r\nprefix");
}

static void expect_408(hal_tcp_socket_t socket) {
  static const char text[] = "Request Timeout\n";
  expect_text_answer(socket, "408 Request Timeout", strlen(text), text);
}

static void check_hello_or_408(hal_tcp_socket_t socket, bool late) {
  if (late) {
    expect_408(socket);
  } else {
    assert_response_contains(socket, "HTTP/1.1 200 OK\r\n");
  }
  TEST_ASSERT_EQUAL_UINT(late ? 0u : 1u, s_handler_calls);
  s_handler_calls = 0u;
}

/* The bytes that complete a request too late do not run its handler. */
void test_request_completed_after_a_limit_gets_408(void) {
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        hal_http_server_route(HAL_HTTP_METHOD_GET, "/hello",
                                              hello_handler, NULL));
  complete_request_around_limits(
      "GET /hello HTTP/1.1\r\n\r\n",
      {HAL_HTTP_SERVER_FIRST_BYTE_TIMEOUT_MS,
       HAL_HTTP_SERVER_REQUEST_TIMEOUT_MS, HAL_HTTP_SERVER_IDLE_TIMEOUT_MS},
      [] { return accept_http_client(8094u); }, hal_http_server_poll,
      check_hello_or_408);
}

static void check_route(size_t path_length, hal_status_t expected) {
  char path[HAL_HTTP_SERVER_ROUTE_PATH_MAX + 1u];
  TEST_ASSERT_LESS_THAN(sizeof(path), path_length);
  memset(path, 'a', path_length);
  path[0] = '/';
  path[path_length] = '\0';
  TEST_ASSERT_EQUAL_INT(
      expected,
      hal_http_server_route(HAL_HTTP_METHOD_GET, path, hello_handler, NULL));
}

void test_limits_of_the_routes(void) {
  check_route(HAL_HTTP_SERVER_ROUTE_PATH_MAX, HAL_EOVERFLOW);
  for (size_t i = 0u; i < HAL_HTTP_SERVER_MAX_ROUTES; ++i) {
    check_route(HAL_HTTP_SERVER_ROUTE_PATH_MAX - 1u - i, HAL_OK);
  }
  check_route(1u, HAL_ENOMEM);
  hal_http_server_clear_routes();
  check_route(1u, HAL_OK);
}

static hal_tcp_socket_t send_request_of(size_t length) {
  static const char start[] = "GET /hello HTTP/1.1\r\nX: ";
  static const char end[] = "\r\n\r\n";
  char request[HAL_HTTP_SERVER_REQUEST_BUFFER_SIZE + 1u];
  TEST_ASSERT_LESS_THAN(sizeof(request), length);
  memset(request, 'x', length);
  memcpy(request, start, sizeof(start) - 1u);
  memcpy(request + length - (sizeof(end) - 1u), end, sizeof(end));
  return send_http_request(8097u, request);
}

void test_limits_of_a_request(void) {
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        hal_http_server_route(HAL_HTTP_METHOD_GET, "/hello",
                                              hello_handler, NULL));
  expect_text_answer(send_request_of(HAL_HTTP_SERVER_REQUEST_BUFFER_SIZE - 2u),
                     "200 OK", 6u, "hello\n");
  expect_text_answer(send_request_of(HAL_HTTP_SERVER_REQUEST_BUFFER_SIZE - 1u),
                     "413 Payload Too Large", 18u, "Payload Too Large\n");

  char request[HAL_HTTP_SERVER_REQUEST_BUFFER_SIZE] = "GET /hello HTTP/1.1\r\n";
  for (size_t i = 0u; i <= HAL_HTTP_SERVER_MAX_REQUEST_HEADERS; ++i) {
    strcat(request, "A:1\r\n");
  }
  strcat(request, "\r\n");
  expect_text_answer(send_http_request(8097u, request), "200 OK", 6u,
                     "hello\n");
  TEST_ASSERT_EQUAL_UINT(HAL_HTTP_SERVER_MAX_REQUEST_HEADERS,
                         s_seen_header_count);
}

/* Set the header "A" with a name and a value of these lengths. */
static hal_status_t set_header_of(hal_http_response_t *response,
                                  size_t name_length, size_t value_length) {
  char name[HAL_HTTP_SERVER_RESPONSE_HEADER_NAME_MAX + 1u] = {};
  char value[HAL_HTTP_SERVER_RESPONSE_HEADER_VALUE_MAX + 1u] = {};
  memset(name, 'A', name_length);
  memset(value, 'v', value_length);
  return hal_http_response_set_header(response, name, value);
}

static hal_status_t header_limits_handler(const hal_http_request_t *,
                                          hal_http_response_t *response,
                                          void *) {
  constexpr size_t kName = HAL_HTTP_SERVER_RESPONSE_HEADER_NAME_MAX;
  constexpr size_t kValue = HAL_HTTP_SERVER_RESPONSE_HEADER_VALUE_MAX;
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL,
                        hal_http_response_set_header(response, NULL, "v"));
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL,
                        hal_http_response_set_header(response, "A", NULL));
  TEST_ASSERT_EQUAL_INT(HAL_EOVERFLOW, set_header_of(response, kName, 1u));
  TEST_ASSERT_EQUAL_INT(HAL_EOVERFLOW, set_header_of(response, 1u, kValue));
  for (size_t i = 0u; i < HAL_HTTP_SERVER_MAX_RESPONSE_HEADERS; ++i) {
    TEST_ASSERT_EQUAL_INT(HAL_OK, set_header_of(response, kName - 1u - i, 1u));
  }
  TEST_ASSERT_EQUAL_INT(HAL_ENOMEM, set_header_of(response, 1u, 1u));
  return HAL_OK;
}

/* Fill the head up to its last byte. The head counts the longest possible
 * Content-Length. */
static hal_status_t longest_head_handler(const hal_http_request_t *,
                                         hal_http_response_t *response,
                                         void *) {
  constexpr size_t kLongestValue =
      HAL_HTTP_SERVER_RESPONSE_HEADER_VALUE_MAX - 1u;
  const int base =
      snprintf(NULL, 0u,
               "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n"
               "Content-Length: %u\r\nConnection: close\r\n\r\n",
               (unsigned)(HAL_HTTP_SERVER_RESPONSE_BUFFER_SIZE - 1u));
  size_t left = HAL_HTTP_SERVER_RESPONSE_HEADER_SIZE - 1u - (size_t)base;
  size_t name_length = 1u;
  for (; left > name_length + 4u + kLongestValue; ++name_length) {
    TEST_ASSERT_EQUAL_INT(HAL_OK,
                          set_header_of(response, name_length, kLongestValue));
    left -= name_length + 4u + kLongestValue;
  }
  left -= name_length + 4u;
  TEST_ASSERT_EQUAL_INT(HAL_EOVERFLOW,
                        set_header_of(response, name_length, left + 1u));
  TEST_ASSERT_EQUAL_INT(HAL_OK, set_header_of(response, name_length, left));
  s_seen_handler = true;
  return HAL_OK;
}

void test_limits_of_the_response_headers(void) {
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        hal_http_server_route(HAL_HTTP_METHOD_GET, "/headers",
                                              header_limits_handler, NULL));
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        hal_http_server_route(HAL_HTTP_METHOD_GET, "/head",
                                              longest_head_handler, NULL));
  assert_response_contains(
      send_http_request(8098u, "GET /headers HTTP/1.1\r\n\r\n"),
      "HTTP/1.1 200 OK\r\n");
  (void)send_http_request(8098u, "GET /head HTTP/1.1\r\n\r\n");
  TEST_ASSERT_TRUE(s_seen_handler);
}

/* The last place goes to the client behind a connection that has ended, and
 * the next one finds no place. */
void test_limit_of_the_clients(void) {
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        hal_http_server_route(HAL_HTTP_METHOD_GET, "/hello",
                                              hello_handler, NULL));
  for (size_t i = 1u; i < HAL_HTTP_SERVER_MAX_CLIENTS; ++i) {
    TEST_ASSERT_TRUE(hal_tcp_socket_is_connected(accept_http_client(8099u)));
  }
  hal_tcp_listener_t listener = hal_mock_tcp_listener_find_by_port(8099u);
  const hal_net_endpoint_t remote = make_endpoint(192u, 168u, 1u, 71u, 53001u);
  TEST_ASSERT_TRUE(
      hal_mock_tcp_listener_inject_ended_client(listener, &remote));
  hal_tcp_socket_t last = accept_http_client(8099u);
  TEST_ASSERT_TRUE(hal_tcp_socket_is_connected(last));
  TEST_ASSERT_FALSE(hal_tcp_socket_is_connected(accept_http_client(8099u)));
  inject_http_request(last, "GET /hello HTTP/1.1\r\n\r\n");
  expect_text_answer(last, "200 OK", 6u, "hello\n");
}

static size_t finish_response(hal_tcp_socket_t socket, char *out,
                              size_t capacity, size_t chunk_size) {
  size_t used = 0u;
  while (hal_tcp_socket_is_connected(socket)) {
    TEST_ASSERT_LESS_THAN(capacity - 1u, used);
    TEST_ASSERT_EQUAL_INT(HAL_OK,
                          hal_mock_tcp_set_send_capacity(socket, chunk_size));
    hal_http_server_poll();
    const size_t sent = hal_mock_tcp_get_last_tx_len(socket);
    TEST_ASSERT_GREATER_THAN(0u, sent);
    TEST_ASSERT_LESS_OR_EQUAL(chunk_size, sent);
    TEST_ASSERT_LESS_THAN(capacity - used, sent);
    memcpy(out + used, hal_mock_tcp_get_last_tx_payload(socket), sent);
    used += sent;
  }
  out[used] = '\0';
  return used;
}

static hal_tcp_socket_t start_blocked_response(const char *request) {
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        hal_http_server_route(HAL_HTTP_METHOD_GET, "/hello",
                                              hello_handler, NULL));
  hal_tcp_socket_t socket = accept_http_client(8092u);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_mock_tcp_set_send_capacity(socket, 0u));
  inject_http_request(socket, request);
  TEST_ASSERT_TRUE(hal_tcp_socket_is_connected(socket));
  TEST_ASSERT_EQUAL_UINT(0u, hal_mock_tcp_get_last_tx_len(socket));
  return socket;
}

void test_response_resumes_partial_writes_without_repeating_handler(void) {
  hal_tcp_socket_t socket =
      start_blocked_response("GET /hello HTTP/1.1\r\nHost: unit\r\n\r\n");
  for (unsigned i = 0u; i < 3u; ++i) {
    hal_http_server_poll();
    TEST_ASSERT_TRUE(hal_tcp_socket_is_connected(socket));
    TEST_ASSERT_EQUAL_UINT(0u, hal_mock_tcp_get_last_tx_len(socket));
  }
  char response[256];
  finish_response(socket, response, sizeof(response), 3u);
  TEST_ASSERT_EQUAL_STRING("HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n"
                           "Content-Length: 6\r\nConnection: close\r\n\r\n"
                           "hello\n",
                           response);
  TEST_ASSERT_EQUAL_UINT(1u, s_handler_calls);
}

void test_send_failure_and_stop_release_pending_responses(void) {
  hal_tcp_socket_t socket =
      start_blocked_response("GET /hello HTTP/1.1\r\nHost: unit\r\n\r\n");
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_mock_tcp_set_send_status(socket, HAL_EIO));
  hal_http_server_poll();
  TEST_ASSERT_FALSE(hal_tcp_socket_is_connected(socket));

  socket = start_blocked_response("GET /hello HTTP/1.1\r\nHost: unit\r\n\r\n");
  hal_http_server_stop();
  TEST_ASSERT_FALSE(hal_tcp_socket_is_connected(socket));
  socket = send_http_request(8092u, "GET /missing HTTP/1.1\r\n\r\n");
  assert_response_contains(socket, "HTTP/1.1 404 Not Found\r\n");
  TEST_ASSERT_EQUAL_UINT(2u, s_handler_calls);
}

void test_response_total_timeout_applies_despite_send_progress(void) {
  hal_tcp_socket_t socket =
      start_blocked_response("GET /hello HTTP/1.1\r\nHost: unit\r\n\r\n");
  uint32_t elapsed = 0u;
  while (elapsed + HAL_HTTP_SERVER_IDLE_TIMEOUT_MS <
         HAL_HTTP_SERVER_RESPONSE_TIMEOUT_MS) {
    hal_mock_advance_millis(HAL_HTTP_SERVER_IDLE_TIMEOUT_MS - 1u);
    elapsed += HAL_HTTP_SERVER_IDLE_TIMEOUT_MS - 1u;
    TEST_ASSERT_EQUAL_INT(HAL_OK, hal_mock_tcp_set_send_capacity(socket, 1u));
    hal_http_server_poll();
    TEST_ASSERT_TRUE(hal_tcp_socket_is_connected(socket));
  }
  hal_mock_advance_millis(HAL_HTTP_SERVER_RESPONSE_TIMEOUT_MS - elapsed - 1u);
  hal_http_server_poll();
  TEST_ASSERT_TRUE(hal_tcp_socket_is_connected(socket));
  hal_mock_advance_millis(1u);
  hal_http_server_poll();
  TEST_ASSERT_FALSE(hal_tcp_socket_is_connected(socket));
}

static hal_status_t boundary_handler(const hal_http_request_t *,
                                     hal_http_response_t *response, void *) {
  char body[HAL_HTTP_SERVER_RESPONSE_BUFFER_SIZE - 2u];
  memset(body, 'a', sizeof(body));
  TEST_ASSERT_EQUAL_INT(HAL_EOVERFLOW,
                        hal_http_response_write(response, body, SIZE_MAX));
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_http_response_write_str(response, "x"));
  TEST_ASSERT_EQUAL_INT(HAL_EOVERFLOW,
                        hal_http_response_write(response, body, SIZE_MAX));
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_http_response_write(response, NULL, 0u));
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL,
                        hal_http_response_write(response, NULL, 1u));
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        hal_http_response_write(response, body, sizeof(body)));
  TEST_ASSERT_EQUAL_INT(HAL_EOVERFLOW,
                        hal_http_response_write(response, body, 1u));
  return hal_http_response_write(response, NULL, 0u);
}

void test_body_boundary_and_size_overflow_preserve_accepted_bytes(void) {
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        hal_http_server_route(HAL_HTTP_METHOD_GET, "/boundary",
                                              boundary_handler, NULL));
  hal_tcp_socket_t socket =
      start_blocked_response("GET /boundary HTTP/1.1\r\n\r\n");
  char response[HAL_HTTP_SERVER_RESPONSE_HEADER_SIZE +
                HAL_HTTP_SERVER_RESPONSE_BUFFER_SIZE];
  finish_response(socket, response, sizeof(response), 127u);
  const char *body = strstr(response, "\r\n\r\n");
  TEST_ASSERT_NOT_NULL(body);
  body += 4u;
  TEST_ASSERT_EQUAL_size_t(HAL_HTTP_SERVER_RESPONSE_BUFFER_SIZE - 1u,
                           strlen(body));
  TEST_ASSERT_EQUAL_CHAR('x', body[0]);
  for (size_t i = 1u; i < HAL_HTTP_SERVER_RESPONSE_BUFFER_SIZE - 1u; ++i) {
    TEST_ASSERT_EQUAL_CHAR('a', body[i]);
  }
}

void test_start_ex_binds_the_requested_address(void) {
  hal_net_endpoint_t local = make_endpoint(127u, 0u, 0u, 1u, 8190u);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_http_server_start_ex(&local));
  hal_net_endpoint_t bound = mock_listener_endpoint(8190u);
  TEST_ASSERT_EQUAL_INT(HAL_NET_AF_INET, bound.family);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(local.addr, bound.addr, HAL_NET_IPV4_ADDR_LEN);
  TEST_ASSERT_EQUAL_UINT8(HAL_HTTP_SERVER_DEFAULT_BACKLOG,
                          hal_mock_tcp_listener_get_backlog(
                              hal_mock_tcp_listener_find_by_port(8190u)));

  // A running server keeps its listener.
  hal_net_endpoint_t other = make_endpoint(127u, 0u, 0u, 1u, 8191u);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_http_server_start_ex(&other));
  TEST_ASSERT_NULL(hal_mock_tcp_listener_find_by_port(8191u));
  hal_http_server_stop();

  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_http_server_start(8192u));
  bound = mock_listener_endpoint(8192u);
  const uint8_t any[HAL_NET_IPV4_ADDR_LEN] = {0u, 0u, 0u, 0u};
  TEST_ASSERT_EQUAL_INT(HAL_NET_AF_INET, bound.family);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(any, bound.addr, HAL_NET_IPV4_ADDR_LEN);
}

void test_start_ex_rejects_invalid_endpoints(void) {
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_http_server_start_ex(NULL));
  hal_net_endpoint_t local = make_endpoint(127u, 0u, 0u, 1u, 0u);
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_http_server_start_ex(&local));
  local = make_endpoint(127u, 0u, 0u, 1u, 8193u);
  local.addr_len = HAL_NET_IPV6_ADDR_LEN;
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_http_server_start_ex(&local));
  local = make_endpoint(127u, 0u, 0u, 1u, 8193u);
  local.family = HAL_NET_AF_UNSPEC;
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_http_server_start_ex(&local));
  TEST_ASSERT_FALSE(hal_http_server_is_running());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_get_route_sends_ok_response);
  RUN_TEST(test_post_route_exposes_query_and_body);
  RUN_TEST(test_prefix_route_matches_nested_path);
  RUN_TEST(test_api_rejects_invalid_configuration);
  RUN_TEST(test_start_ex_binds_the_requested_address);
  RUN_TEST(test_start_ex_rejects_invalid_endpoints);
  RUN_TEST(test_limits_of_the_routes);
  RUN_TEST(test_limits_of_a_request);
  RUN_TEST(test_limits_of_the_response_headers);
  RUN_TEST(test_body_boundary_and_size_overflow_preserve_accepted_bytes);
  RUN_TEST(test_limit_of_the_clients);
  RUN_TEST(test_request_completed_after_a_limit_gets_408);
  RUN_TEST(test_response_total_timeout_applies_despite_send_progress);
  RUN_TEST(test_response_resumes_partial_writes_without_repeating_handler);
  RUN_TEST(test_send_failure_and_stop_release_pending_responses);
  return UNITY_END();
}
