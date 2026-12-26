#include "jh_ota_discovery.h"
#include "hal/network/hal_udp.h"
#include "hal/system/hal_system.h"
#include <jb/array.h>
#include <jb/utf8.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool decimal(const char *text, uint32_t limit, uint32_t *value) {
  if (*text == '\0' || (text[0] == '0' && text[1] != '\0'))
    return false;
  uint32_t result = 0;
  for (; *text; ++text) {
    if (*text < '0' || *text > '9')
      return false;
    const uint32_t digit = (uint32_t)(*text - '0');
    if (result > UINT32_MAX / 10u ||
        (result == UINT32_MAX / 10u && digit > UINT32_MAX % 10u))
      return false;
    result = result * 10u + digit;
  }
  if (result > limit)
    return false;
  *value = result;
  return true;
}

static bool hostname_valid(const char *text, size_t length) {
  for (size_t offset = 0; offset < length;) {
    uint32_t scalar;
    size_t width;
    if (jb_utf8_decode(text + offset, length - offset, &scalar, &width) !=
            HAL_OK ||
        scalar < 0x20u || (scalar >= 0x7fu && scalar <= 0x9fu))
      return false;
    offset += width;
  }
  return length != 0;
}

bool jh_ota_discovery_parse(const char *payload, size_t length,
                            jh_ota_discovered_device_t *device) {
  if (length == 0 || length > JH_OTA_DISCOVERY_PAYLOAD_MAX)
    return false;
  if (payload[length - 1] == '\n') {
    --length;
    if (length > 0 && payload[length - 1] == '\r')
      --length;
  }
  static const char prefix[] = "JHOTA 1 ";
  const size_t hostname_start = sizeof prefix - 1u;
  if (length <= hostname_start || memcmp(payload, prefix, hostname_start) != 0)
    return false;

  char line[JH_OTA_DISCOVERY_PAYLOAD_MAX + 1u];
  memcpy(line, payload, length);
  line[length] = '\0';
  /* Firmware emits the hostname verbatim. Read the five space-delimited
   * ASCII fields from the right so spaces inside the hostname survive. */
  const char *fields[5];
  size_t cursor = length;
  for (size_t field = COUNTOF(fields); field > 0; --field) {
    const size_t end = cursor;
    while (cursor > hostname_start && line[cursor - 1u] != ' ') {
      const unsigned char byte = (unsigned char)line[--cursor];
      if (byte < 0x21u || byte > 0x7eu)
        return false;
    }
    if (cursor == hostname_start || cursor == end)
      return false;
    fields[field - 1u] = line + cursor;
    line[--cursor] = '\0';
  }
  const char *hostname = line + hostname_start;
  const size_t hostname_length = cursor - hostname_start;
  uint32_t port, slot, generation, mode;
  if (!decimal(fields[1], UINT16_MAX, &port) || port == 0 ||
      !decimal(fields[2], UINT32_MAX, &slot) || slot == 0 ||
      !decimal(fields[3], UINT32_MAX, &generation) ||
      !decimal(fields[4], 4u, &mode) ||
      !hostname_valid(hostname, hostname_length))
    return false;

  const size_t host_bytes = hostname_length + 1u;
  memcpy(device->names, hostname, host_bytes);
  memcpy(device->names + host_bytes, fields[0], strlen(fields[0]) + 1u);
  device->target_offset = host_bytes;
  device->port = (uint16_t)port;
  device->slot_size = slot;
  device->generation = generation;
  device->boot_mode = (uint8_t)mode;
  return true;
}

static hal_status_t collect_device(jb_vector_t *devices, const char *payload,
                                   size_t size,
                                   const hal_net_endpoint_t *peer) {
  jh_ota_discovered_device_t device = {0};
  if (peer->family != HAL_NET_AF_INET ||
      !jh_ota_discovery_parse(payload, size, &device))
    return HAL_OK;
  (void)snprintf(device.address, sizeof device.address, "%u.%u.%u.%u",
                 (unsigned)peer->addr[0], (unsigned)peer->addr[1],
                 (unsigned)peer->addr[2], (unsigned)peer->addr[3]);
  for (size_t i = 0; i < jb_vector_size(devices); ++i) {
    jh_ota_discovered_device_t *previous = jb_vector_at(devices, i);
    if (previous->port == device.port &&
        strcmp(previous->address, device.address) == 0) {
      *previous = device;
      return HAL_OK;
    }
  }
  return jb_vector_append(devices, &device, 1);
}

static int compare_devices(const void *first, const void *second) {
  const jh_ota_discovered_device_t *left = first, *right = second;
  int result = strcmp(left->names, right->names);
  if (result == 0)
    result = strcmp(left->address, right->address);
  return result != 0 ? result : (int)left->port - (int)right->port;
}

static hal_status_t send_query(hal_udp_socket_t socket,
                               const hal_net_endpoint_t *destination) {
  static const char query[] = "JHOTA DISCOVER 1";
  size_t sent = 0;
  const hal_status_t status = hal_udp_socket_sendto_ex(
      socket, query, sizeof query - 1u, destination, &sent);
  return status == HAL_OK && sent != sizeof query - 1u ? HAL_EIO : status;
}

struct broadcast {
  hal_udp_socket_t socket;
  uint16_t port;
  bool sent;
};

static hal_status_t send_broadcast(const hal_net_endpoint_t *address,
                                   void *user) {
  struct broadcast *request = user;
  hal_net_endpoint_t destination = *address;
  destination.port = request->port;
  if (send_query(request->socket, &destination) == HAL_OK)
    request->sent = true;
  return HAL_OK; /* An unroutable interface must not hide the others. */
}

static hal_status_t query_devices(hal_udp_socket_t socket, bool broadcast,
                                  const hal_net_endpoint_t *destination) {
  if (broadcast) {
    struct broadcast request = {socket, destination->port, false};
    hal_status_t status =
        hal_net_host_visit_ipv4_broadcasts(send_broadcast, &request);
    if (status != HAL_OK || request.sent)
      return status;
  }
  return send_query(socket, destination);
}

static hal_status_t
listen_for_devices(hal_udp_socket_t socket,
                   const jh_ota_discovery_options_t *options,
                   const hal_net_endpoint_t *destination, jb_vector_t *devices,
                   const char **operation) {
  const uint32_t start = hal_millis();
  const uint32_t retry_interval = 250u;
  uint32_t next_query = 0;
  for (;;) {
    if (options->canceled && options->canceled(options->user)) {
      *operation = "OTA discovery canceled";
      return HAL_ECANCELED;
    }
    const uint32_t now = hal_millis();
    if (hal_elapsed_u32(now, start, options->timeout_ms))
      return HAL_OK;
    const uint32_t elapsed = now - start;
    if (elapsed >= next_query) {
      *operation = "cannot send OTA discovery request";
      const hal_status_t status =
          query_devices(socket, options->host == NULL, destination);
      if (status != HAL_OK)
        return status;
      next_query = elapsed + retry_interval;
    }
    uint32_t wait = options->timeout_ms - elapsed;
    if (wait > next_query - elapsed)
      wait = next_query - elapsed;
    if (wait > 100u)
      wait = 100u;
    char payload[JH_OTA_DISCOVERY_PAYLOAD_MAX + 1u];
    size_t received = 0;
    hal_net_endpoint_t peer;
    *operation = "cannot receive OTA discovery reply";
    const hal_status_t status = hal_udp_socket_recvfrom_ex(
        socket, payload, sizeof payload, &peer, wait, &received);
    if (status == HAL_ETIMEOUT || status == HAL_EAGAIN)
      continue;
    if (status != HAL_OK)
      return status;
    *operation = "cannot store OTA discovery reply";
    const hal_status_t collected =
        collect_device(devices, payload, received, &peer);
    if (collected != HAL_OK || (options->first && jb_vector_size(devices) != 0))
      return collected;
  }
}

hal_status_t jh_ota_discover(const jh_ota_discovery_options_t *options,
                             jb_vector_t *devices, const char **operation) {
  hal_net_endpoint_t destination = {.family = HAL_NET_AF_INET,
                                    .addr = {255u, 255u, 255u, 255u},
                                    .addr_len = HAL_NET_IPV4_ADDR_LEN,
                                    .port = options->port};
  if (options->host) {
    *operation = "cannot resolve OTA discovery host";
    const hal_status_t status =
        hal_net_resolve_ipv4_ex(options->host, destination.addr);
    if (status != HAL_OK)
      return status;
  }
  hal_udp_socket_t socket = NULL;
  *operation = "cannot open OTA discovery socket";
  hal_status_t status = hal_udp_socket_open_ex(&socket);
  if (status != HAL_OK)
    return status;

  hal_net_endpoint_t local = {.family = HAL_NET_AF_INET,
                              .addr_len = HAL_NET_IPV4_ADDR_LEN,
                              .port = options->listen_port};
  *operation = "cannot bind OTA discovery socket";
  status = hal_udp_socket_bind_ex(socket, &local);
  if (local.port && (status == HAL_EBUSY || status == HAL_EPERM)) {
    local.port = 0;
    status = hal_udp_socket_bind_ex(socket, &local);
  }
  if (status == HAL_OK) {
    *operation = "cannot enable OTA discovery broadcast";
    status = hal_udp_socket_set_broadcast_ex(socket, true);
  }
  if (status == HAL_OK)
    status =
        listen_for_devices(socket, options, &destination, devices, operation);
  hal_udp_socket_close(socket);
  if (status == HAL_OK && jb_vector_size(devices) > 1u)
    qsort(jb_vector_data(devices), jb_vector_size(devices),
          sizeof(jh_ota_discovered_device_t), compare_devices);
  return status;
}
