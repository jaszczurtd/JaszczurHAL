#include "hal/impl/.mock/hal_mock.h"
#include "hal/network/hal_net.h"
#include "hal/network/tls/BearSSL/jh_bearssl_engine.h"
#include "hal/network/tls/BearSSL/jh_bearssl_provider.h"
#include "hal/network/tls/hal_tls.h"
#include "hal/network/tls/jh_tls_timeout_policy.h"
#include "hal/system/hal_sync.h"
#include "support/tls_test_helpers.h"
#include "utils/unity.h"

#include <atomic>
#include <stdint.h>
#include <string.h>
#include <thread>

#include "fixtures/tls_test_ca_der.inc"

static hal_status_t fake_time(void *context, uint64_t *out_unix_seconds) {
  *out_unix_seconds = *static_cast<uint64_t *>(context);
  return HAL_OK;
}

static hal_status_t failing_entropy(void *, void *, size_t) { return HAL_EHW; }

typedef struct {
  hal_tls_client_t client;
  hal_status_t reentrant_status;
  hal_status_t close_status;
  bool close_client;
} callback_context_t;

static hal_status_t reentrant_time(void *context, uint64_t *out_unix_seconds) {
  callback_context_t *callback = static_cast<callback_context_t *>(context);
  hal_tls_state_t state = HAL_TLS_STATE_FAILED;
  callback->reentrant_status =
      hal_tls_client_get_state_ex(callback->client, &state);
  if (callback->close_client) {
    callback->close_status = hal_tls_client_close_ex(callback->client);
  }
  *out_unix_seconds = HAL_TLS_MIN_VALID_UNIX_TIME;
  return HAL_OK;
}

typedef struct {
  hal_tls_client_t client;
  unsigned time_calls;
  unsigned entropy_calls;
  unsigned cancel_checks;
  /* is_cancelled answers true from this check on; 0 never cancels. */
  unsigned cancel_at_check;
  bool cancel_from_time;
  hal_status_t cancel_status;
  /* What the sources return; HAL_NONE stands for HAL_OK. */
  hal_status_t time_status;
  hal_status_t entropy_status;
  unsigned service_calls;
  /* The service callback cancels the client in this call; 0 never does. */
  unsigned cancel_at_service;
  /* The service callback takes stall_ms of the clock in this call. */
  unsigned stall_at_service;
  uint32_t stall_ms;
  /* Leave is_cancelled and service out of the security configuration. */
  bool no_step_callbacks;
} setup_context_t;

static hal_status_t setup_time(void *context, uint64_t *out_unix_seconds) {
  setup_context_t *setup = static_cast<setup_context_t *>(context);
  ++setup->time_calls;
  if (setup->cancel_from_time) {
    setup->cancel_status = hal_tls_client_cancel_ex(setup->client);
  }
  *out_unix_seconds = HAL_TLS_MIN_VALID_UNIX_TIME;
  return setup->time_status != HAL_NONE ? setup->time_status : HAL_OK;
}

static hal_status_t setup_entropy(void *context, void *buffer, size_t length) {
  setup_context_t *setup = static_cast<setup_context_t *>(context);
  ++setup->entropy_calls;
  memset(buffer, 0x5a, length);
  return setup->entropy_status != HAL_NONE ? setup->entropy_status : HAL_OK;
}

static void setup_service(void *context) {
  setup_context_t *setup = static_cast<setup_context_t *>(context);
  ++setup->service_calls;
  if (setup->service_calls == setup->cancel_at_service) {
    setup->cancel_status = hal_tls_client_cancel_ex(setup->client);
  }
  if (setup->service_calls == setup->stall_at_service) {
    hal_mock_advance_millis(setup->stall_ms);
  }
}

static bool setup_is_cancelled(void *context) {
  setup_context_t *setup = static_cast<setup_context_t *>(context);
  ++setup->cancel_checks;
  return setup->cancel_at_check != 0u &&
         setup->cancel_checks >= setup->cancel_at_check;
}

/* A client ready to connect to tls.test:443 with the given limits. */
static hal_tls_client_t open_setup_client(setup_context_t *setup,
                                          hal_tls_execution_model_t model,
                                          uint32_t transport_timeout_ms,
                                          uint32_t operation_timeout_ms) {
  static hal_tls_trust_anchor_t anchor;
  anchor = jh_test_tls_rsa_anchor();
  hal_tls_client_config_t config = {};
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_config_init(&config));
  config.execution_model = model;
  config.transport_timeout_ms = transport_timeout_ms;
  config.operation_timeout_ms = operation_timeout_ms;
  hal_tls_client_t client = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_create_ex(&config, &client));
  setup->client = client;
  hal_tls_security_config_t security =
      jh_test_tls_security_config(&anchor, setup_time, setup_entropy, setup);
  if (!setup->no_step_callbacks) {
    security.is_cancelled = setup_is_cancelled;
    security.service = setup_service;
  }
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tls_client_configure_security_ex(client, &security));
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tls_client_configure_server_ex(client, "tls.test", 443u));
  return client;
}

static void assert_tls_state(hal_tls_client_t client,
                             hal_tls_state_t expected) {
  hal_tls_state_t state = HAL_TLS_STATE_CREATED;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_get_state_ex(client, &state));
  TEST_ASSERT_EQUAL_INT(expected, state);
}

static void assert_last_remote(uint8_t last_octet) {
  hal_net_endpoint_t remote = {};
  TEST_ASSERT_TRUE(hal_mock_tcp_get_remote_endpoint(
      hal_mock_tcp_get_last_opened_socket(), &remote));
  TEST_ASSERT_EQUAL_INT(HAL_NET_AF_INET, remote.family);
  TEST_ASSERT_EQUAL_UINT8(last_octet, remote.addr[3]);
  TEST_ASSERT_EQUAL_UINT16(443u, remote.port);
}

/* Every socket of the pool can be opened: the client left none behind. */
static void assert_no_socket_is_held(void) {
  hal_tcp_socket_t sockets[HAL_TCP_SOCKET_MAX_INSTANCES] = {};
  for (size_t index = 0u; index < HAL_TCP_SOCKET_MAX_INSTANCES; ++index) {
    TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tcp_socket_open_ex(&sockets[index]));
  }
  for (size_t index = 0u; index < HAL_TCP_SOCKET_MAX_INSTANCES; ++index) {
    hal_tcp_socket_close(sockets[index]);
  }
}

void setUp(void) {
  hal_mock_time_reset();
  hal_mock_net_reset();
  hal_mock_tcp_reset();
  hal_mock_set_millis(0u);
  TEST_ASSERT_TRUE(hal_mock_net_add_dns_entry("tls.test", "203.0.113.10"));
}
void tearDown(void) {
  hal_mock_tls_full_reset();
  hal_mock_time_reset();
  hal_mock_net_reset();
  hal_mock_tcp_reset();
}

void test_default_config_is_finite_and_poll_driven(void) {
  hal_tls_client_config_t config = {};
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_config_init(&config));
  TEST_ASSERT_EQUAL_INT(HAL_TLS_EXECUTION_POLL, config.execution_model);
  TEST_ASSERT_GREATER_THAN_UINT32(0u, config.transport_timeout_ms);
  TEST_ASSERT_NOT_EQUAL_UINT32(HAL_NET_TIMEOUT_FOREVER,
                               config.transport_timeout_ms);
  TEST_ASSERT_GREATER_THAN_UINT32(0u, config.operation_timeout_ms);
  TEST_ASSERT_GREATER_THAN_UINT16(0u, config.poll_step_budget);
}

void test_operation_timeout_applies_only_to_transition_states(void) {
  TEST_ASSERT_TRUE(jh_tls_operation_timeout_applies(HAL_TLS_STATE_CONNECTING));
  TEST_ASSERT_TRUE(jh_tls_operation_timeout_applies(HAL_TLS_STATE_CLOSING));
  TEST_ASSERT_FALSE(jh_tls_operation_timeout_applies(HAL_TLS_STATE_CONNECTED));
  TEST_ASSERT_FALSE(jh_tls_operation_timeout_applies(HAL_TLS_STATE_CREATED));
  TEST_ASSERT_FALSE(jh_tls_operation_timeout_applies(HAL_TLS_STATE_CONFIGURED));
  TEST_ASSERT_FALSE(jh_tls_operation_timeout_applies(HAL_TLS_STATE_CLOSED));
  TEST_ASSERT_FALSE(jh_tls_operation_timeout_applies(HAL_TLS_STATE_FAILED));
}

void test_default_time_and_entropy_fail_closed_until_platform_is_ready(void) {
  uint64_t unix_seconds = UINT64_MAX;
  TEST_ASSERT_EQUAL_INT(HAL_ECONFIG, hal_tls_default_time(NULL, &unix_seconds));
  TEST_ASSERT_EQUAL_UINT64(0u, unix_seconds);

  hal_mock_time_set_unix(HAL_TLS_MIN_VALID_UNIX_TIME);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_default_time(NULL, &unix_seconds));
  TEST_ASSERT_EQUAL_UINT64(HAL_TLS_MIN_VALID_UNIX_TIME, unix_seconds);

  uint8_t entropy[16];
  memset(entropy, 0xa5, sizeof(entropy));
  TEST_ASSERT_EQUAL_INT(HAL_EUNSUPPORTED, hal_tls_default_entropy(
                                              NULL, entropy, sizeof(entropy)));
  const uint8_t zeroes[sizeof(entropy)] = {};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(zeroes, entropy, sizeof(entropy));
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_tls_default_entropy(NULL, NULL, 1u));
}

void test_create_rejects_unbounded_or_invalid_configuration(void) {
  hal_tls_client_t client = nullptr;
  hal_tls_client_config_t config = {};
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_config_init(&config));

  config.transport_timeout_ms = HAL_NET_TIMEOUT_FOREVER;
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_tls_client_create_ex(&config, &client));
  config.transport_timeout_ms = 10u;
  config.operation_timeout_ms = 0u;
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_tls_client_create_ex(&config, &client));
  config.operation_timeout_ms = 10u;
  config.poll_step_budget = 0u;
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_tls_client_create_ex(&config, &client));
  TEST_ASSERT_NULL(client);
}

void test_handle_lifecycle_is_generation_checked(void) {
  hal_tls_client_config_t config = {};
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_config_init(&config));
  hal_tls_client_t stale = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_create_ex(&config, &stale));
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(stale));

  hal_tls_client_t current = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_create_ex(&config, &current));
  TEST_ASSERT_NOT_EQUAL(stale, current);
  hal_tls_state_t state = HAL_TLS_STATE_FAILED;
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL, hal_tls_client_get_state_ex(stale, &state));
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_get_state_ex(current, &state));
  TEST_ASSERT_EQUAL_INT(HAL_TLS_STATE_CREATED, state);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(current));
}

void test_server_configuration_retains_no_provider_types_and_is_bounded(void) {
  hal_tls_client_config_t config = {};
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_config_init(&config));
  hal_tls_client_t client = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_create_ex(&config, &client));

  char too_long[HAL_TLS_HOSTNAME_MAX_LENGTH + 2u] = {};
  memset(too_long, 'a', sizeof(too_long) - 1u);
  TEST_ASSERT_EQUAL_INT(HAL_EOVERFLOW, hal_tls_client_configure_server_ex(
                                           client, too_long, 443u));
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tls_client_configure_server_ex(client, "example.com", 443u));

  hal_tls_state_t state = HAL_TLS_STATE_CREATED;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_get_state_ex(client, &state));
  TEST_ASSERT_EQUAL_INT(HAL_TLS_STATE_CONFIGURED, state);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
}

void test_connect_fails_closed_until_security_configuration_exists(void) {
  hal_tls_client_config_t config = {};
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_config_init(&config));
  hal_tls_client_t client = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_create_ex(&config, &client));
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tls_client_configure_server_ex(client, "example.com", 443u));
  TEST_ASSERT_EQUAL_INT(HAL_ECONFIG, hal_tls_client_connect_ex(client));

  hal_status_t last_status = HAL_NONE;
  int32_t provider_error = -1;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_get_last_error_ex(
                                    client, &last_status, &provider_error));
  TEST_ASSERT_EQUAL_INT(HAL_ECONFIG, last_status);
  TEST_ASSERT_EQUAL_INT32(0, provider_error);
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tls_client_get_last_error_ex(client, &last_status, NULL));
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_shutdown_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
}

void test_security_configuration_requires_ca_time_and_entropy(void) {
  hal_tls_client_config_t config = {};
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_config_init(&config));
  hal_tls_client_t client = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_create_ex(&config, &client));

  hal_tls_security_config_t security = {};
  TEST_ASSERT_EQUAL_INT(
      HAL_ECONFIG, hal_tls_client_configure_security_ex(client, &security));
  hal_tls_trust_anchor_t anchor = jh_test_tls_rsa_anchor();
  uint64_t unix_seconds = HAL_TLS_MIN_VALID_UNIX_TIME;
  security.trust_anchors = &anchor;
  security.trust_anchor_count = 1u;
  security.get_time = fake_time;
  security.get_entropy = failing_entropy;
  security.callback_context = &unix_seconds;
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tls_client_configure_security_ex(client, &security));
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tls_client_configure_server_ex(client, "example.com", 443u));
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_EHW, hal_tls_client_poll_ex(client));
  hal_tls_state_t state = HAL_TLS_STATE_CREATED;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_get_state_ex(client, &state));
  TEST_ASSERT_EQUAL_INT(HAL_TLS_STATE_FAILED, state);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));

  /* A clock that reports success with a time before any certificate could
   * be valid is a configuration error too. */
  unix_seconds = HAL_TLS_MIN_VALID_UNIX_TIME - 1u;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_create_ex(&config, &client));
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tls_client_configure_security_ex(client, &security));
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tls_client_configure_server_ex(client, "example.com", 443u));
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_ECONFIG, hal_tls_client_poll_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
}

void test_der_ca_is_decoded_into_provider_neutral_anchor(void) {
  hal_tls_trust_anchor_storage_t storage = {};
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tls_trust_anchor_from_der_ex(jh_test_ca_der,
                                               jh_test_ca_der_len, &storage));
  TEST_ASSERT_GREATER_THAN_UINT(0u, storage.anchor.subject_dn_length);
  TEST_ASSERT_EQUAL_INT(HAL_TLS_TRUST_KEY_RSA, storage.anchor.key_type);
  TEST_ASSERT_GREATER_THAN_UINT(0u, storage.anchor.key.rsa.modulus_length);
  TEST_ASSERT_GREATER_THAN_UINT(0u, storage.anchor.key.rsa.exponent_length);

  uint8_t malformed[] = {0x30u, 0x01u, 0x00u};
  TEST_ASSERT_EQUAL_INT(HAL_EAUTH, hal_tls_trust_anchor_from_der_ex(
                                       malformed, sizeof(malformed), &storage));
}

void test_pool_limit_and_release_are_deterministic(void) {
  hal_tls_client_config_t config = {};
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_config_init(&config));
  hal_tls_client_t clients[HAL_TLS_MAX_CLIENTS] = {};
  for (size_t index = 0u; index < HAL_TLS_MAX_CLIENTS; ++index) {
    TEST_ASSERT_EQUAL_INT(HAL_OK,
                          hal_tls_client_create_ex(&config, &clients[index]));
  }
  hal_tls_client_t extra = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_ENOMEM, hal_tls_client_create_ex(&config, &extra));
  for (size_t index = 0u; index < HAL_TLS_MAX_CLIENTS; ++index) {
    TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(clients[index]));
  }
}

void test_security_callback_reentry_returns_busy_without_deadlock(void) {
  hal_tls_client_config_t config = {};
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_config_init(&config));
  hal_tls_client_t client = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_create_ex(&config, &client));
  callback_context_t context = {client, HAL_NONE, HAL_NONE, false};
  hal_tls_trust_anchor_t anchor = jh_test_tls_rsa_anchor();
  hal_tls_security_config_t security = {};
  security.trust_anchors = &anchor;
  security.trust_anchor_count = 1u;
  security.get_time = reentrant_time;
  security.get_entropy = failing_entropy;
  security.callback_context = &context;
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tls_client_configure_security_ex(client, &security));
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tls_client_configure_server_ex(client, "example.com", 443u));

  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_NONE, context.reentrant_status);
  TEST_ASSERT_EQUAL_INT(HAL_EHW, hal_tls_client_poll_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_EBUSY, context.reentrant_status);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
}

void test_security_callback_may_close_client_with_deferred_cleanup(void) {
  hal_tls_client_config_t config = {};
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_config_init(&config));
  hal_tls_client_t client = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_create_ex(&config, &client));
  callback_context_t context = {client, HAL_NONE, HAL_NONE, true};
  hal_tls_trust_anchor_t anchor = jh_test_tls_rsa_anchor();
  hal_tls_security_config_t security = {};
  security.trust_anchors = &anchor;
  security.trust_anchor_count = 1u;
  security.get_time = reentrant_time;
  security.get_entropy = failing_entropy;
  security.callback_context = &context;
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tls_client_configure_security_ex(client, &security));
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tls_client_configure_server_ex(client, "example.com", 443u));

  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_ECANCELED, hal_tls_client_poll_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_EBUSY, context.reentrant_status);
  TEST_ASSERT_EQUAL_INT(HAL_OK, context.close_status);
  hal_tls_state_t state = HAL_TLS_STATE_FAILED;
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL,
                        hal_tls_client_get_state_ex(client, &state));

  hal_tls_client_t replacement = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        hal_tls_client_create_ex(&config, &replacement));
  TEST_ASSERT_NOT_EQUAL(client, replacement);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(replacement));
}

void test_zero_length_io_accepts_null_buffers_without_provider_access(void) {
  hal_tls_client_config_t config = {};
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_config_init(&config));
  hal_tls_client_t client = nullptr;
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_create_ex(&config, &client));
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        hal_mock_tls_mark_connected_for_zero_io(client));

  size_t transferred = 99u;
  TEST_ASSERT_EQUAL_INT(HAL_OK,
                        hal_tls_client_read_ex(client, NULL, 0u, &transferred));
  TEST_ASSERT_EQUAL_size_t(0u, transferred);
  transferred = 99u;
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tls_client_write_ex(client, NULL, 0u, &transferred));
  TEST_ASSERT_EQUAL_size_t(0u, transferred);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
}

void test_poll_connect_only_starts_and_polls_walk_the_setup(void) {
  setup_context_t setup = {};
  hal_tls_client_t client =
      open_setup_client(&setup, HAL_TLS_EXECUTION_POLL, 5000u, 10000u);
  hal_mock_net_set_resolve_pending_polls(2u);
  hal_mock_tcp_set_connect_pending_polls(2u);

  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
  TEST_ASSERT_EQUAL_UINT(0u, setup.time_calls);
  TEST_ASSERT_EQUAL_UINT(0u, hal_mock_net_get_pending_resolve_count());
  TEST_ASSERT_NULL(hal_mock_tcp_get_last_opened_socket());
  assert_tls_state(client, HAL_TLS_STATE_CONNECTING);

  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  TEST_ASSERT_EQUAL_UINT(1u, setup.time_calls);
  TEST_ASSERT_EQUAL_UINT(1u, setup.entropy_calls);
  TEST_ASSERT_EQUAL_UINT(0u, hal_mock_net_get_pending_resolve_count());

  /* The lookup starts and stays pending for two polls. */
  for (unsigned poll = 0u; poll < 3u; ++poll) {
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
    TEST_ASSERT_EQUAL_UINT(1u, hal_mock_net_get_pending_resolve_count());
    TEST_ASSERT_NULL(hal_mock_tcp_get_last_opened_socket());
  }
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  TEST_ASSERT_EQUAL_UINT(0u, hal_mock_net_get_pending_resolve_count());

  /* The connection starts and stays in progress for two polls. */
  for (unsigned poll = 0u; poll < 3u; ++poll) {
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
    TEST_ASSERT_FALSE(
        hal_tcp_socket_is_connected(hal_mock_tcp_get_last_opened_socket()));
  }
  assert_last_remote(10u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  TEST_ASSERT_TRUE(
      hal_tcp_socket_is_connected(hal_mock_tcp_get_last_opened_socket()));
  TEST_ASSERT_EQUAL_UINT16(
      0u, hal_mock_tcp_get_last_tx_len(hal_mock_tcp_get_last_opened_socket()));

  /* The next poll belongs to the handshake: the ClientHello leaves. */
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  TEST_ASSERT_GREATER_THAN_UINT16(
      0u, hal_mock_tcp_get_last_tx_len(hal_mock_tcp_get_last_opened_socket()));
  TEST_ASSERT_EQUAL_UINT(1u, setup.time_calls);
  assert_tls_state(client, HAL_TLS_STATE_CONNECTING);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
  assert_no_socket_is_held();
}

void test_cancel_gives_up_a_pending_lookup(void) {
  setup_context_t setup = {};
  hal_tls_client_t client =
      open_setup_client(&setup, HAL_TLS_EXECUTION_POLL, 5000u, 10000u);
  hal_mock_net_set_resolve_pending_polls(1000u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  TEST_ASSERT_EQUAL_UINT(1u, hal_mock_net_get_pending_resolve_count());

  TEST_ASSERT_EQUAL_INT(HAL_ECANCELED, hal_tls_client_cancel_ex(client));
  TEST_ASSERT_EQUAL_UINT(0u, hal_mock_net_get_pending_resolve_count());
  TEST_ASSERT_EQUAL_UINT(1u, hal_mock_net_get_cancelled_resolve_count());
  TEST_ASSERT_NULL(hal_mock_tcp_get_last_opened_socket());
  assert_tls_state(client, HAL_TLS_STATE_FAILED);
  hal_status_t last_status = HAL_NONE;
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tls_client_get_last_error_ex(client, &last_status, NULL));
  TEST_ASSERT_EQUAL_INT(HAL_ECANCELED, last_status);
  TEST_ASSERT_EQUAL_INT(HAL_ESTATE, hal_tls_client_poll_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
}

void test_cancel_closes_a_connection_in_progress(void) {
  setup_context_t setup = {};
  hal_tls_client_t client =
      open_setup_client(&setup, HAL_TLS_EXECUTION_POLL, 5000u, 10000u);
  hal_mock_tcp_set_connect_pending_polls(1000u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
  for (unsigned poll = 0u; poll < 4u; ++poll) {
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  }
  assert_last_remote(10u);

  TEST_ASSERT_EQUAL_INT(HAL_ECANCELED, hal_tls_client_cancel_ex(client));
  assert_tls_state(client, HAL_TLS_STATE_FAILED);
  assert_no_socket_is_held();
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
}

void test_one_deadline_covers_lookup_and_connection(void) {
  setup_context_t setup = {};
  hal_tls_client_t client =
      open_setup_client(&setup, HAL_TLS_EXECUTION_POLL, 5000u, 1000u);
  hal_mock_net_set_resolve_pending_polls(1000u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
  hal_mock_advance_millis(400u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  hal_mock_advance_millis(599u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  hal_mock_advance_millis(1u);
  TEST_ASSERT_EQUAL_INT(HAL_ETIMEOUT, hal_tls_client_poll_ex(client));
  TEST_ASSERT_EQUAL_UINT(0u, hal_mock_net_get_pending_resolve_count());
  assert_tls_state(client, HAL_TLS_STATE_FAILED);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));

  /* The time before the connection attempt counts against it too: the
   * attempt lasts 100 ms of its 5000 ms when the deadline ends it. */
  hal_mock_net_set_resolve_pending_polls(0u);
  hal_mock_tcp_set_connect_pending_polls(1000u);
  client = open_setup_client(&setup, HAL_TLS_EXECUTION_POLL, 5000u, 1000u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
  hal_mock_advance_millis(900u);
  for (unsigned poll = 0u; poll < 3u; ++poll) {
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  }
  assert_last_remote(10u);
  hal_mock_advance_millis(100u);
  TEST_ASSERT_EQUAL_INT(HAL_ETIMEOUT, hal_tls_client_poll_ex(client));
  assert_no_socket_is_held();
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
}

void test_slow_endpoint_gives_way_to_the_next_address(void) {
  TEST_ASSERT_TRUE(hal_mock_net_add_dns_entry("tls.test", "203.0.113.11"));
  setup_context_t setup = {};
  hal_tls_client_t client =
      open_setup_client(&setup, HAL_TLS_EXECUTION_POLL, 100u, 10000u);
  hal_mock_tcp_set_connect_pending_polls(1000u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
  for (unsigned poll = 0u; poll < 3u; ++poll) {
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  }
  assert_last_remote(10u);
  hal_mock_advance_millis(99u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  assert_last_remote(10u);

  /* The limit of the first attempt passes: its socket closes. */
  hal_mock_advance_millis(1u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  hal_net_endpoint_t closed = {};
  TEST_ASSERT_FALSE(hal_mock_tcp_get_remote_endpoint(
      hal_mock_tcp_get_last_opened_socket(), &closed));

  /* The second attempt gets its own limit: it is still in progress two polls
   * later, although the first one used up 100 ms. */
  hal_mock_tcp_set_connect_pending_polls(2u);
  for (unsigned poll = 0u; poll < 3u; ++poll) {
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
    assert_last_remote(11u);
    TEST_ASSERT_FALSE(
        hal_tcp_socket_is_connected(hal_mock_tcp_get_last_opened_socket()));
  }
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  assert_last_remote(11u);
  TEST_ASSERT_TRUE(
      hal_tcp_socket_is_connected(hal_mock_tcp_get_last_opened_socket()));
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
  assert_no_socket_is_held();
}

void test_all_endpoints_failing_reports_the_last_failure(void) {
  /* An attempt in progress is no result to queue. */
  TEST_ASSERT_FALSE(hal_mock_tcp_queue_connect_status(HAL_EAGAIN));
  TEST_ASSERT_TRUE(hal_mock_net_add_dns_entry("tls.test", "203.0.113.11"));
  TEST_ASSERT_TRUE(hal_mock_tcp_queue_connect_status(HAL_EIO));
  TEST_ASSERT_TRUE(hal_mock_tcp_queue_connect_status(HAL_EPERM));
  setup_context_t setup = {};
  hal_tls_client_t client =
      open_setup_client(&setup, HAL_TLS_EXECUTION_POLL, 5000u, 10000u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
  /* The third poll meets the first failure and moves on; the fourth takes
   * the second queued result, so both addresses were tried. */
  for (unsigned poll = 0u; poll < 3u; ++poll) {
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  }
  TEST_ASSERT_EQUAL_INT(HAL_EPERM, hal_tls_client_poll_ex(client));
  assert_tls_state(client, HAL_TLS_STATE_FAILED);
  assert_no_socket_is_held();
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
}

void test_unknown_host_fails_the_poll_without_a_socket(void) {
  hal_mock_net_reset();
  hal_mock_net_set_resolve_pending_polls(1u);
  setup_context_t setup = {};
  hal_tls_client_t client =
      open_setup_client(&setup, HAL_TLS_EXECUTION_POLL, 5000u, 10000u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
  for (unsigned poll = 0u; poll < 3u; ++poll) {
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  }
  TEST_ASSERT_EQUAL_INT(HAL_ENOENT, hal_tls_client_poll_ex(client));
  TEST_ASSERT_NULL(hal_mock_tcp_get_last_opened_socket());
  assert_tls_state(client, HAL_TLS_STATE_FAILED);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
}

void test_worker_connect_runs_the_setup_to_the_handshake(void) {
  setup_context_t setup = {};
  hal_tls_client_t client = open_setup_client(
      &setup, HAL_TLS_EXECUTION_BOUNDED_WORKER, 5000u, 10000u);
  hal_mock_net_set_resolve_pending_polls(3u);
  hal_mock_tcp_set_connect_pending_polls(2u);

  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
  TEST_ASSERT_EQUAL_UINT(1u, setup.time_calls);
  TEST_ASSERT_EQUAL_UINT(1u, setup.entropy_calls);
  assert_last_remote(10u);
  TEST_ASSERT_GREATER_THAN_UINT16(
      0u, hal_mock_tcp_get_last_tx_len(hal_mock_tcp_get_last_opened_socket()));
  assert_tls_state(client, HAL_TLS_STATE_CONNECTING);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
}

void test_worker_connect_ends_at_the_deadline_and_on_cancel(void) {
  setup_context_t setup = {};
  hal_tls_client_t client =
      open_setup_client(&setup, HAL_TLS_EXECUTION_BOUNDED_WORKER, 5000u, 50u);
  hal_mock_net_set_resolve_pending_polls(100000u);
  TEST_ASSERT_EQUAL_INT(HAL_ETIMEOUT, hal_tls_client_connect_ex(client));
  TEST_ASSERT_EQUAL_UINT(0u, hal_mock_net_get_pending_resolve_count());
  TEST_ASSERT_UINT32_WITHIN(5u, 51u, hal_millis());
  assert_tls_state(client, HAL_TLS_STATE_FAILED);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));

  setup = {};
  setup.cancel_at_check = 10u;
  client = open_setup_client(&setup, HAL_TLS_EXECUTION_BOUNDED_WORKER, 5000u,
                             10000u);
  TEST_ASSERT_EQUAL_INT(HAL_ECANCELED, hal_tls_client_connect_ex(client));
  TEST_ASSERT_EQUAL_UINT(10u, setup.cancel_checks);
  TEST_ASSERT_EQUAL_UINT(0u, hal_mock_net_get_pending_resolve_count());
  TEST_ASSERT_NULL(hal_mock_tcp_get_last_opened_socket());
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
}

void test_cancel_during_a_security_callback_ends_the_setup_when_it_returns(
    void) {
  setup_context_t setup = {};
  setup.cancel_from_time = true;
  setup.cancel_status = HAL_NONE;
  /* The cancel outranks the failure of a source that is asked no more. */
  setup.entropy_status = HAL_EHW;
  hal_tls_client_t client =
      open_setup_client(&setup, HAL_TLS_EXECUTION_POLL, 5000u, 10000u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_ECANCELED, hal_tls_client_poll_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_OK, setup.cancel_status);
  TEST_ASSERT_EQUAL_UINT(0u, setup.entropy_calls);
  TEST_ASSERT_EQUAL_UINT(0u, hal_mock_net_get_pending_resolve_count());
  TEST_ASSERT_NULL(hal_mock_tcp_get_last_opened_socket());
  assert_tls_state(client, HAL_TLS_STATE_FAILED);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
}

/* The second poll calls the service callback before it starts the lookup. */
void test_cancel_or_deadline_in_the_service_callback_starts_no_lookup(void) {
  setup_context_t setup = {};
  setup.cancel_at_service = 2u;
  hal_tls_client_t client =
      open_setup_client(&setup, HAL_TLS_EXECUTION_POLL, 5000u, 10000u);
  hal_mock_net_set_resolve_pending_polls(1000u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_ECANCELED, hal_tls_client_poll_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_OK, setup.cancel_status);
  TEST_ASSERT_EQUAL_UINT(0u, hal_mock_net_get_cancelled_resolve_count());
  assert_tls_state(client, HAL_TLS_STATE_FAILED);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));

  setup = {};
  setup.stall_at_service = 2u;
  setup.stall_ms = 1001u;
  client = open_setup_client(&setup, HAL_TLS_EXECUTION_POLL, 5000u, 1000u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_ETIMEOUT, hal_tls_client_poll_ex(client));
  TEST_ASSERT_EQUAL_UINT(0u, hal_mock_net_get_cancelled_resolve_count());
  TEST_ASSERT_EQUAL_UINT(0u, hal_mock_net_get_pending_resolve_count());
  assert_tls_state(client, HAL_TLS_STATE_FAILED);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
}

/* HAL_EAGAIN from a source must not read as a setup in progress: the client
 * would be failed and still be advanced. */
static void expect_failed_source(hal_tls_execution_model_t model,
                                 hal_status_t time_status,
                                 hal_status_t entropy_status,
                                 hal_status_t expected) {
  setup_context_t setup = {};
  setup.time_status = time_status;
  setup.entropy_status = entropy_status;
  hal_tls_client_t client = open_setup_client(&setup, model, 5000u, 10000u);
  hal_status_t status = hal_tls_client_connect_ex(client);
  if (model == HAL_TLS_EXECUTION_POLL) {
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, status);
    status = hal_tls_client_poll_ex(client);
  }
  TEST_ASSERT_EQUAL_INT(expected, status);
  assert_tls_state(client, HAL_TLS_STATE_FAILED);
  hal_status_t last_status = HAL_NONE;
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tls_client_get_last_error_ex(client, &last_status, NULL));
  TEST_ASSERT_EQUAL_INT(expected, last_status);
  TEST_ASSERT_EQUAL_INT(HAL_ESTATE, hal_tls_client_poll_ex(client));
  TEST_ASSERT_EQUAL_UINT(0u, hal_mock_net_get_pending_resolve_count());
  TEST_ASSERT_NULL(hal_mock_tcp_get_last_opened_socket());
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
}

void test_a_failing_time_or_entropy_source_ends_the_setup(void) {
  const hal_tls_execution_model_t models[] = {HAL_TLS_EXECUTION_POLL,
                                              HAL_TLS_EXECUTION_BOUNDED_WORKER};
  for (const hal_tls_execution_model_t model : models) {
    expect_failed_source(model, HAL_EAGAIN, HAL_NONE, HAL_EIO);
    expect_failed_source(model, HAL_NONE, HAL_EAGAIN, HAL_EIO);
    expect_failed_source(model, HAL_EHW, HAL_NONE, HAL_EHW);
    expect_failed_source(model, HAL_NONE, HAL_EHW, HAL_EHW);
  }
}

void test_tcp_answer_after_the_attempt_limit_is_dropped(void) {
  TEST_ASSERT_TRUE(hal_mock_net_add_dns_entry("tls.test", "203.0.113.11"));
  setup_context_t setup = {};
  hal_tls_client_t client =
      open_setup_client(&setup, HAL_TLS_EXECUTION_POLL, 100u, 1000u);
  hal_mock_tcp_set_connect_pending_polls(1u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
  /* Sources, lookup, start of the attempt, one poll of it. */
  for (unsigned poll = 0u; poll < 4u; ++poll) {
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  }
  assert_last_remote(10u);

  /* The connection would complete now, 50 ms after its limit. */
  hal_mock_advance_millis(150u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  hal_net_endpoint_t closed = {};
  TEST_ASSERT_FALSE(hal_mock_tcp_get_remote_endpoint(
      hal_mock_tcp_get_last_opened_socket(), &closed));
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  assert_last_remote(11u);
  assert_tls_state(client, HAL_TLS_STATE_CONNECTING);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
  assert_no_socket_is_held();
}

/* A task can be held up inside the call that starts or polls the attempt. The
 * connection it brings back is late as well, and no TLS byte may leave on it.
 */
void test_tcp_connection_that_arrives_late_inside_a_step_is_dropped(void) {
  const uint32_t pending_polls[] = {0u, 1u};
  for (const uint32_t polls : pending_polls) {
    setUp();
    TEST_ASSERT_TRUE(hal_mock_net_add_dns_entry("tls.test", "203.0.113.11"));
    setup_context_t setup = {};
    hal_tls_client_t client =
        open_setup_client(&setup, HAL_TLS_EXECUTION_POLL, 100u, 1000u);
    hal_mock_tcp_set_connect_pending_polls(polls);
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
    /* Sources, lookup, and the steps before the one that completes. */
    for (uint32_t poll = 0u; poll < 2u + polls * 2u; ++poll) {
      TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
    }

    hal_mock_tcp_set_connect_step_ms(150u);
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
    hal_mock_tcp_set_connect_step_ms(0u);
    hal_net_endpoint_t closed = {};
    TEST_ASSERT_FALSE(hal_mock_tcp_get_remote_endpoint(
        hal_mock_tcp_get_last_opened_socket(), &closed));

    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
    assert_last_remote(11u);
    assert_tls_state(client, HAL_TLS_STATE_CONNECTING);
    TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
    assert_no_socket_is_held();
  }
}

/* An error names what happened to the attempt, also when it comes late: from
 * the call that starts the attempt or from one that polls it. */
void test_late_tcp_error_keeps_its_status(void) {
  const uint32_t pending_polls[] = {0u, 1u};
  for (const uint32_t polls : pending_polls) {
    setUp();
    setup_context_t setup = {};
    hal_tls_client_t client =
        open_setup_client(&setup, HAL_TLS_EXECUTION_POLL, 100u, 1000u);
    TEST_ASSERT_TRUE(hal_mock_tcp_queue_connect_status(HAL_EIO));
    hal_mock_tcp_set_connect_pending_polls(polls);
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
    /* Sources, lookup, and the steps before the one that fails. */
    for (uint32_t poll = 0u; poll < 2u + polls * 2u; ++poll) {
      TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
    }
    hal_mock_tcp_set_connect_step_ms(150u);
    TEST_ASSERT_EQUAL_INT(HAL_EIO, hal_tls_client_poll_ex(client));
    assert_tls_state(client, HAL_TLS_STATE_FAILED);
    TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
  }
}

/* The limit of the whole operation covers the step that reaches it as well.
 * The step starts at start_ms and takes 2 ms. */
void test_tcp_connection_after_the_operation_limit_is_dropped(void) {
  static const struct {
    uint32_t start_ms;
    uint32_t pending_polls;
    hal_status_t expected;
  } cases[] = {{97u, 0u, HAL_EAGAIN},   {98u, 0u, HAL_ETIMEOUT},
               {99u, 0u, HAL_ETIMEOUT}, {97u, 1u, HAL_EAGAIN},
               {98u, 1u, HAL_ETIMEOUT}, {99u, 1u, HAL_ETIMEOUT}};
  for (const auto &step : cases) {
    setUp();
    setup_context_t setup = {};
    hal_tls_client_t client =
        open_setup_client(&setup, HAL_TLS_EXECUTION_POLL, 1000u, 100u);
    hal_mock_tcp_set_connect_pending_polls(step.pending_polls);
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
    /* Sources, lookup, and the steps before the one that completes. */
    for (uint32_t poll = 0u; poll < 2u + step.pending_polls * 2u; ++poll) {
      TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
    }
    hal_mock_set_millis(step.start_ms);
    hal_mock_tcp_set_connect_step_ms(2u);
    TEST_ASSERT_EQUAL_INT(step.expected, hal_tls_client_poll_ex(client));
    if (step.expected == HAL_EAGAIN) {
      assert_tls_state(client, HAL_TLS_STATE_CONNECTING);
      TEST_ASSERT_TRUE(
          hal_tcp_socket_is_connected(hal_mock_tcp_get_last_opened_socket()));
    } else {
      assert_tls_state(client, HAL_TLS_STATE_FAILED);
      assert_no_socket_is_held();
    }
    TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
  }
}

#if defined(JH_TEST_WRAPPED_TLS_ENGINE)
/* What the next step of the TLS engine returns and how long it takes. */
typedef struct {
  bool scripted;
  uint32_t step_ms;
  hal_status_t status;
  jh_bearssl_event_t event;
  int32_t engine_error;
} engine_step_t;
static engine_step_t s_engine_step;

extern "C" hal_status_t __real_jh_bearssl_engine_poll(
    void *engine, const jh_bearssl_transport_t *transport, uint16_t step_budget,
    jh_bearssl_poll_result_t *out_result);

extern "C" hal_status_t __wrap_jh_bearssl_engine_poll(
    void *engine, const jh_bearssl_transport_t *transport, uint16_t step_budget,
    jh_bearssl_poll_result_t *out_result) {
  if (!s_engine_step.scripted) {
    return __real_jh_bearssl_engine_poll(engine, transport, step_budget,
                                         out_result);
  }
  hal_mock_advance_millis(s_engine_step.step_ms);
  *out_result = {};
  out_result->event = s_engine_step.event;
  out_result->engine_error = s_engine_step.engine_error;
  return s_engine_step.status;
}

/* Poll @p client once at @p start_ms with the given step of the engine. */
static hal_status_t poll_engine_step(hal_tls_client_t client, uint32_t start_ms,
                                     const engine_step_t *step) {
  hal_mock_set_millis(start_ms);
  s_engine_step = *step;
  const hal_status_t status = hal_tls_client_poll_ex(client);
  s_engine_step = {};
  return status;
}

/* A client with a limit of 100 ms whose handshake is under way. */
static hal_tls_client_t open_handshake_client(setup_context_t *setup) {
  setUp();
  hal_tls_client_t client =
      open_setup_client(setup, HAL_TLS_EXECUTION_POLL, 1000u, 100u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
  /* Sources, lookup, connection, session. */
  for (uint32_t poll = 0u; poll < 4u; ++poll) {
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  }
  return client;
}

void test_handshake_that_ends_after_the_limit_is_dropped(void) {
  const engine_step_t done = {true, 2u, HAL_OK,
                              JH_BEARSSL_EVENT_APPLICATION_WRITABLE, 0};
  const engine_step_t goes_on = {true, 2u, HAL_EAGAIN, JH_BEARSSL_EVENT_NONE,
                                 0};
  const engine_step_t refused = {true, 2u, HAL_OK, JH_BEARSSL_EVENT_FAILED,
                                 BR_ERR_X509_NOT_TRUSTED};
  const struct {
    uint32_t start_ms;
    const engine_step_t *step;
    hal_status_t expected;
    hal_tls_state_t state;
  } cases[] = {
      {97u, &done, HAL_OK, HAL_TLS_STATE_CONNECTED},
      {98u, &done, HAL_ETIMEOUT, HAL_TLS_STATE_FAILED},
      {99u, &done, HAL_ETIMEOUT, HAL_TLS_STATE_FAILED},
      {97u, &goes_on, HAL_EAGAIN, HAL_TLS_STATE_CONNECTING},
      {99u, &goes_on, HAL_ETIMEOUT, HAL_TLS_STATE_FAILED},
      /* An error names what happened, also when it comes late. */
      {99u, &refused, HAL_EAUTH, HAL_TLS_STATE_FAILED},
  };
  for (const auto &example : cases) {
    setup_context_t setup = {};
    hal_tls_client_t client = open_handshake_client(&setup);
    TEST_ASSERT_EQUAL_INT(
        example.expected,
        poll_engine_step(client, example.start_ms, example.step));
    assert_tls_state(client, example.state);
    if (example.state == HAL_TLS_STATE_FAILED) {
      assert_no_socket_is_held();
    }
    TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
  }
}

/* A cancel meets a running callback, and the callback returns before the cancel
 * is recorded. Nobody looks for a recorded cancel then, so the call has to
 * cancel the client itself. */
static std::atomic<bool> s_callback_runs{false};
static std::atomic<bool> s_cancel_is_held{false};
static std::atomic<bool> s_operation_ended{false};
static thread_local unsigned s_locks_before_hold = 0u;

extern "C" void __real_hal_mutex_lock(hal_mutex_t mutex);

extern "C" void __wrap_hal_mutex_lock(hal_mutex_t mutex) {
  if (s_locks_before_hold > 0u && --s_locks_before_hold == 0u) {
    s_cancel_is_held = true;
    while (!s_operation_ended.load()) {
      std::this_thread::yield();
    }
  }
  __real_hal_mutex_lock(mutex);
}

static void wait_for_the_cancel(void *) {
  if (!s_callback_runs.load()) {
    s_callback_runs = true;
    while (!s_cancel_is_held.load()) {
      std::this_thread::yield();
    }
  }
}

void test_cancel_that_outlives_the_callback_ends_the_client(void) {
  setup_context_t setup = {};
  hal_tls_trust_anchor_t anchor = jh_test_tls_rsa_anchor();
  hal_tls_client_t client = nullptr;
  hal_tls_client_config_t config = {};
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_config_init(&config));
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_create_ex(&config, &client));
  hal_tls_security_config_t security =
      jh_test_tls_security_config(&anchor, setup_time, setup_entropy, &setup);
  s_callback_runs = true;
  security.service = wait_for_the_cancel;
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tls_client_configure_security_ex(client, &security));
  TEST_ASSERT_EQUAL_INT(
      HAL_OK, hal_tls_client_configure_server_ex(client, "tls.test", 443u));
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
  for (uint32_t poll = 0u; poll < 4u; ++poll) {
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  }

  s_callback_runs = false;
  s_cancel_is_held = false;
  s_operation_ended = false;
  hal_status_t canceled = HAL_NONE;
  std::thread other([&] {
    while (!s_callback_runs.load()) {
      std::this_thread::yield();
    }
    /* The first lock finds the callback running, the second one records. */
    s_locks_before_hold = 2u;
    canceled = hal_tls_client_cancel_ex(client);
  });
  const engine_step_t done = {true, 2u, HAL_OK,
                              JH_BEARSSL_EVENT_APPLICATION_WRITABLE, 0};
  const hal_status_t polled = poll_engine_step(client, 10u, &done);
  s_operation_ended = true;
  other.join();

  TEST_ASSERT_EQUAL_INT(HAL_OK, polled);
  TEST_ASSERT_EQUAL_INT(HAL_ECANCELED, canceled);
  assert_tls_state(client, HAL_TLS_STATE_FAILED);
  assert_no_socket_is_held();
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
}

/* The limit is not for the session between the setup and the close. The close
 * has its own, and one that is finished stays finished. */
void test_session_and_finished_close_outlive_the_limit(void) {
  const engine_step_t ready = {true, 2u, HAL_OK,
                               JH_BEARSSL_EVENT_APPLICATION_WRITABLE, 0};
  const engine_step_t closing = {true, 2u, HAL_EAGAIN, JH_BEARSSL_EVENT_NONE,
                                 0};
  const engine_step_t closed = {true, 2u, HAL_OK, JH_BEARSSL_EVENT_CLOSED, 0};
  const struct {
    const engine_step_t *step;
    hal_status_t expected;
    hal_tls_state_t state;
  } cases[] = {{&closing, HAL_ETIMEOUT, HAL_TLS_STATE_FAILED},
               {&closed, HAL_OK, HAL_TLS_STATE_CLOSED}};
  for (const auto &example : cases) {
    setup_context_t setup = {};
    hal_tls_client_t client = open_handshake_client(&setup);
    TEST_ASSERT_EQUAL_INT(HAL_OK, poll_engine_step(client, 10u, &ready));
    hal_mock_set_millis(1000u);
    size_t written = 1u;
    s_engine_step = ready;
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN,
                          hal_tls_client_write_ex(client, "x", 1u, &written));
    s_engine_step = {};
    TEST_ASSERT_EQUAL_size_t(0u, written);
    assert_tls_state(client, HAL_TLS_STATE_CONNECTED);
    hal_mock_set_millis(2000u);
    TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_shutdown_ex(client));
    TEST_ASSERT_EQUAL_INT(example.expected,
                          poll_engine_step(client, 2099u, example.step));
    assert_tls_state(client, example.state);
    assert_no_socket_is_held();
    TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
  }
}
#endif

/* The mock clock gains a millisecond in every wait of a connecting task. With
 * this limit the task waits for as long as another thread needs, however
 * the two are scheduled. */
static const uint32_t kNeverReachedMs = HAL_NET_TIMEOUT_FOREVER - 1u;

/* While a task sets the connection up, a poll from another task would run
 * the setup a second time, and its callbacks at the same time. The client has
 * no step callbacks, so the other task always finds the client mutex free
 * between two steps of the worker. */
void test_worker_connect_is_the_only_task_that_advances_the_client(void) {
  setup_context_t setup = {};
  setup.no_step_callbacks = true;
  hal_tls_client_t client = open_setup_client(
      &setup, HAL_TLS_EXECUTION_BOUNDED_WORKER, 5000u, kNeverReachedMs);
  hal_mock_net_set_resolve_pending_polls(UINT32_MAX);
  std::atomic<int> connect_status{HAL_NONE};
  std::thread worker(
      [&] { connect_status = hal_tls_client_connect_ex(client); });

  /* HAL_ESTATE: the worker has not started; HAL_EBUSY: it is connecting. */
  hal_status_t first = HAL_ESTATE;
  while (first == HAL_ESTATE) {
    first = hal_tls_client_poll_ex(client);
  }
  unsigned advanced = first == HAL_EBUSY ? 0u : 1u;
  for (unsigned poll = 0u; poll < 2000u; ++poll) {
    advanced += hal_tls_client_poll_ex(client) == HAL_EBUSY ? 0u : 1u;
  }
  /* The lookup is pending by now, so no callback hides the client. */
  const hal_status_t cancel_status = hal_tls_client_cancel_ex(client);
  worker.join();

  TEST_ASSERT_EQUAL_UINT(0u, advanced);
  /* Recorded for the worker, which ends the connection itself. */
  TEST_ASSERT_EQUAL_INT(HAL_OK, cancel_status);
  TEST_ASSERT_EQUAL_INT(HAL_ECANCELED, connect_status.load());
  TEST_ASSERT_EQUAL_UINT(0u, hal_mock_net_get_pending_resolve_count());
  assert_tls_state(client, HAL_TLS_STATE_FAILED);
  TEST_ASSERT_EQUAL_INT(HAL_ESTATE, hal_tls_client_poll_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
}

void test_close_from_another_task_ends_a_worker_connect(void) {
  setup_context_t setup = {};
  setup.no_step_callbacks = true;
  hal_tls_client_t client = open_setup_client(
      &setup, HAL_TLS_EXECUTION_BOUNDED_WORKER, 5000u, kNeverReachedMs);
  hal_mock_net_set_resolve_pending_polls(UINT32_MAX);
  std::atomic<int> connect_status{HAL_NONE};
  std::thread worker(
      [&] { connect_status = hal_tls_client_connect_ex(client); });
  while (hal_tls_client_poll_ex(client) == HAL_ESTATE) {
  }
  const hal_status_t close_status = hal_tls_client_close_ex(client);
  worker.join();

  TEST_ASSERT_EQUAL_INT(HAL_OK, close_status);
  TEST_ASSERT_EQUAL_INT(HAL_ECANCELED, connect_status.load());
  TEST_ASSERT_EQUAL_UINT(0u, hal_mock_net_get_pending_resolve_count());
  hal_tls_state_t state = HAL_TLS_STATE_CREATED;
  TEST_ASSERT_EQUAL_INT(HAL_EINVAL,
                        hal_tls_client_get_state_ex(client, &state));
}

/* Without step callbacks nothing but the step itself checks the deadline. */
void test_setup_deadline_ends_a_client_without_step_callbacks(void) {
  setup_context_t setup = {};
  setup.no_step_callbacks = true;
  hal_tls_client_t client =
      open_setup_client(&setup, HAL_TLS_EXECUTION_POLL, 5000u, 1000u);
  hal_mock_net_set_resolve_pending_polls(1000u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_connect_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  hal_mock_advance_millis(999u);
  TEST_ASSERT_EQUAL_INT(HAL_EAGAIN, hal_tls_client_poll_ex(client));
  hal_mock_advance_millis(1u);
  TEST_ASSERT_EQUAL_INT(HAL_ETIMEOUT, hal_tls_client_poll_ex(client));
  TEST_ASSERT_EQUAL_UINT(0u, hal_mock_net_get_pending_resolve_count());
  assert_tls_state(client, HAL_TLS_STATE_FAILED);
  TEST_ASSERT_EQUAL_INT(HAL_OK, hal_tls_client_close_ex(client));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_default_config_is_finite_and_poll_driven);
  RUN_TEST(test_operation_timeout_applies_only_to_transition_states);
  RUN_TEST(test_default_time_and_entropy_fail_closed_until_platform_is_ready);
  RUN_TEST(test_create_rejects_unbounded_or_invalid_configuration);
  RUN_TEST(test_handle_lifecycle_is_generation_checked);
  RUN_TEST(test_server_configuration_retains_no_provider_types_and_is_bounded);
  RUN_TEST(test_connect_fails_closed_until_security_configuration_exists);
  RUN_TEST(test_security_configuration_requires_ca_time_and_entropy);
  RUN_TEST(test_der_ca_is_decoded_into_provider_neutral_anchor);
  RUN_TEST(test_pool_limit_and_release_are_deterministic);
  RUN_TEST(test_security_callback_reentry_returns_busy_without_deadlock);
  RUN_TEST(test_security_callback_may_close_client_with_deferred_cleanup);
  RUN_TEST(test_zero_length_io_accepts_null_buffers_without_provider_access);
  RUN_TEST(test_poll_connect_only_starts_and_polls_walk_the_setup);
  RUN_TEST(test_cancel_gives_up_a_pending_lookup);
  RUN_TEST(test_cancel_closes_a_connection_in_progress);
  RUN_TEST(test_one_deadline_covers_lookup_and_connection);
  RUN_TEST(test_slow_endpoint_gives_way_to_the_next_address);
  RUN_TEST(test_all_endpoints_failing_reports_the_last_failure);
  RUN_TEST(test_unknown_host_fails_the_poll_without_a_socket);
  RUN_TEST(test_worker_connect_runs_the_setup_to_the_handshake);
  RUN_TEST(test_worker_connect_ends_at_the_deadline_and_on_cancel);
  RUN_TEST(
      test_cancel_during_a_security_callback_ends_the_setup_when_it_returns);
  RUN_TEST(test_cancel_or_deadline_in_the_service_callback_starts_no_lookup);
  RUN_TEST(test_a_failing_time_or_entropy_source_ends_the_setup);
  RUN_TEST(test_tcp_answer_after_the_attempt_limit_is_dropped);
  RUN_TEST(test_tcp_connection_that_arrives_late_inside_a_step_is_dropped);
  RUN_TEST(test_late_tcp_error_keeps_its_status);
  RUN_TEST(test_tcp_connection_after_the_operation_limit_is_dropped);
#if defined(JH_TEST_WRAPPED_TLS_ENGINE)
  RUN_TEST(test_handshake_that_ends_after_the_limit_is_dropped);
  RUN_TEST(test_session_and_finished_close_outlive_the_limit);
  RUN_TEST(test_cancel_that_outlives_the_callback_ends_the_client);
#endif
  RUN_TEST(test_worker_connect_is_the_only_task_that_advances_the_client);
  RUN_TEST(test_close_from_another_task_ends_a_worker_connect);
  RUN_TEST(test_setup_deadline_ends_a_client_without_step_callbacks);
  return UNITY_END();
}
