/* The BlueZ link against a peer that speaks the D-Bus interfaces of
 * bluetoothd for one simulated device: discovery, connection, the layout of
 * the Stream service, values, writes and notifications, through libdbus on a
 * direct connection without a bus daemon. Linux with libdbus only. */
#define _POSIX_C_SOURCE 200809L
#include "ble_device.h"
#include "jh_bluez.h"
#include "jh_failure.h"
#include "jh_test_support.h"
#include "jh_verify.h"
#include <dbus/dbus.h>
#include <jb/array.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define ADAPTER "/org/bluez/hci0"
#define DEVICE ADAPTER "/dev_2C_CF_67_00_00_01"
#define TWIN ADAPTER "/dev_2C_CF_67_00_00_00"
#define TWIN_ADDRESS "2C:CF:67:00:00:00"
#define SERVICE DEVICE "/service0010"
#define OTHER_SERVICE DEVICE "/service0020"
#define ADDRESS "2C:CF:67:00:00:01"
#define ALIAS "JH Commands"
#define SERVICE_UUID "b7ce0001-3c13-4fe2-801f-d71bdab1369b"
#define GATT_IFACE "org.bluez.GattCharacteristic1"
#define PROPERTIES_IFACE "org.freedesktop.DBus.Properties"
#define WAIT_MS 5000
#define SHORT_WAIT_MS 200
#define LATE_REPLY_MS 1500
#define WATCHES 4u

/* What the peer shows instead of a device that is known and laid out well. */
typedef enum {
  WORLD_PLAIN,
  WORLD_QUIET,   /* No commands or DATA after authentication. */
  WORLD_HIDDEN,  /* The device appears with the LE discovery. */
  WORLD_REFUSES, /* Connect fails twice before it works. */
  WORLD_FLAGS,   /* RX lacks write-without-response. */
  WORLD_TWO_SERVICES,
  WORLD_SECONDARY,
  WORLD_NO_TX,
  WORLD_EMPTY,        /* No adapter and no device. */
  WORLD_NO_MTU,       /* A BlueZ that shows no MTU. */
  WORLD_OBJECTS_FAIL, /* The objects cannot be read once TX notifies. */
  WORLD_TWIN,         /* Once connected, an earlier device has the alias too. */
  WORLD_DROPPED,      /* The device object goes with its link. */
  WORLD_SLOW_CONNECT,
  WORLD_SLOW_SETUP,
  WORLD_SLOW_DISCONNECT,
  WORLD_SLOW_STATE,
  WORLD_SLOW_TEARDOWN
} world_t;

enum { RX, TX, VERSION, CAPABILITIES, CHARACTERISTICS };

static const struct {
  const char *path, *uuid;
  const char *flags[3];
} characteristics[CHARACTERISTICS] = {
    {SERVICE "/char0011",
     "b7ce0002-3c13-4fe2-801f-d71bdab1369b",
     {"write-without-response", "write", NULL}},
    {SERVICE "/char0013",
     "b7ce0003-3c13-4fe2-801f-d71bdab1369b",
     {"notify", NULL}},
    {SERVICE "/char0016",
     "b7ce0004-3c13-4fe2-801f-d71bdab1369b",
     {"read", NULL}},
    {SERVICE "/char0018",
     "b7ce0005-3c13-4fe2-801f-d71bdab1369b",
     {"read", NULL}},
};

/* ---- The peer, in its own process ---------------------------------------- */

static struct {
  world_t world;
  bool visible, filtered, connected, notifying;
  unsigned refusals, connections;
  device_t device;
  DBusConnection *host;
  DBusWatch *watches[WATCHES];
} peer;

/* A call of libdbus that only fails without memory. */
static void must(dbus_bool_t done) {
  if (!done)
    _exit(3);
}

static uint32_t now_ms(void) {
  struct timespec now;
  (void)clock_gettime(CLOCK_MONOTONIC, &now);
  return (uint32_t)(now.tv_sec * 1000 + now.tv_nsec / 1000000);
}

/* The objects of the peer as a{oa{sa{sv}}}; each has one interface. */
typedef struct {
  DBusMessageIter objects, object, interfaces, interface, properties;
} tree_t;

static void begin_object(tree_t *tree, const char *path,
                         const char *interface) {
  must(dbus_message_iter_open_container(&tree->objects, DBUS_TYPE_DICT_ENTRY,
                                        NULL, &tree->object));
  must(dbus_message_iter_append_basic(&tree->object, DBUS_TYPE_OBJECT_PATH,
                                      &path));
  must(dbus_message_iter_open_container(&tree->object, DBUS_TYPE_ARRAY,
                                        "{sa{sv}}", &tree->interfaces));
  must(dbus_message_iter_open_container(&tree->interfaces, DBUS_TYPE_DICT_ENTRY,
                                        NULL, &tree->interface));
  must(dbus_message_iter_append_basic(&tree->interface, DBUS_TYPE_STRING,
                                      &interface));
  must(dbus_message_iter_open_container(&tree->interface, DBUS_TYPE_ARRAY,
                                        "{sv}", &tree->properties));
}

static void end_object(tree_t *tree) {
  must(dbus_message_iter_close_container(&tree->interface, &tree->properties));
  must(dbus_message_iter_close_container(&tree->interfaces, &tree->interface));
  must(dbus_message_iter_close_container(&tree->object, &tree->interfaces));
  must(dbus_message_iter_close_container(&tree->objects, &tree->object));
}

/* Append the property name with a value of a basic type to properties. */
static void put_basic(DBusMessageIter *properties, const char *name, int type,
                      const void *value) {
  DBusMessageIter entry, variant;
  const char signature[2] = {(char)type, '\0'};
  must(dbus_message_iter_open_container(properties, DBUS_TYPE_DICT_ENTRY, NULL,
                                        &entry));
  must(dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &name));
  must(dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, signature,
                                        &variant));
  must(dbus_message_iter_append_basic(&variant, type, value));
  must(dbus_message_iter_close_container(&entry, &variant));
  must(dbus_message_iter_close_container(properties, &entry));
}

static void put_text(tree_t *tree, const char *name, int type,
                     const char *text) {
  put_basic(&tree->properties, name, type, &text);
}

static void put_flags(tree_t *tree, const char *const *flags) {
  DBusMessageIter entry, variant, list;
  const char *name = "Flags";
  must(dbus_message_iter_open_container(&tree->properties, DBUS_TYPE_DICT_ENTRY,
                                        NULL, &entry));
  must(dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &name));
  must(dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "as",
                                        &variant));
  must(dbus_message_iter_open_container(&variant, DBUS_TYPE_ARRAY, "s", &list));
  for (size_t i = 0; flags[i] != NULL; ++i)
    must(dbus_message_iter_append_basic(&list, DBUS_TYPE_STRING, &flags[i]));
  must(dbus_message_iter_close_container(&variant, &list));
  must(dbus_message_iter_close_container(&entry, &variant));
  must(dbus_message_iter_close_container(&tree->properties, &entry));
}

static void put_service(tree_t *tree, const char *path) {
  const dbus_bool_t primary = peer.world != WORLD_SECONDARY;
  begin_object(tree, path, "org.bluez.GattService1");
  put_text(tree, "UUID", DBUS_TYPE_STRING, SERVICE_UUID);
  put_text(tree, "Device", DBUS_TYPE_OBJECT_PATH, DEVICE);
  put_basic(&tree->properties, "Primary", DBUS_TYPE_BOOLEAN, &primary);
  end_object(tree);
}

static void put_characteristic(tree_t *tree, size_t index) {
  static const char *const only_write[] = {"write", NULL};
  const dbus_uint16_t mtu = 81;
  begin_object(tree, characteristics[index].path, GATT_IFACE);
  put_text(tree, "UUID", DBUS_TYPE_STRING, characteristics[index].uuid);
  put_text(tree, "Service", DBUS_TYPE_OBJECT_PATH, SERVICE);
  put_flags(tree, index == RX && peer.world == WORLD_FLAGS
                      ? only_write
                      : characteristics[index].flags);
  if (peer.world != WORLD_NO_MTU)
    put_basic(&tree->properties, "MTU", DBUS_TYPE_UINT16, &mtu);
  end_object(tree);
}

static DBusMessage *managed_objects(DBusMessage *call) {
  DBusMessage *reply = dbus_message_new_method_return(call);
  DBusMessageIter arguments;
  tree_t tree;
  const dbus_bool_t connected = peer.connected;
  must(reply != NULL);
  dbus_message_iter_init_append(reply, &arguments);
  must(dbus_message_iter_open_container(&arguments, DBUS_TYPE_ARRAY,
                                        "{oa{sa{sv}}}", &tree.objects));
  if (peer.world != WORLD_EMPTY) {
    begin_object(&tree, ADAPTER, "org.bluez.Adapter1");
    end_object(&tree);
  }
  if (peer.world == WORLD_TWIN && peer.connections != 0) {
    begin_object(&tree, TWIN, "org.bluez.Device1");
    put_text(&tree, "Address", DBUS_TYPE_STRING, TWIN_ADDRESS);
    put_text(&tree, "Alias", DBUS_TYPE_STRING, ALIAS);
    end_object(&tree);
  }
  if (peer.visible) {
    begin_object(&tree, DEVICE, "org.bluez.Device1");
    put_text(&tree, "Address", DBUS_TYPE_STRING, ADDRESS);
    put_text(&tree, "Alias", DBUS_TYPE_STRING, ALIAS);
    put_basic(&tree.properties, "Connected", DBUS_TYPE_BOOLEAN, &connected);
    end_object(&tree);
  }
  if (peer.connected) {
    put_service(&tree, SERVICE);
    if (peer.world == WORLD_TWO_SERVICES)
      put_service(&tree, OTHER_SERVICE);
    for (size_t i = 0; i < CHARACTERISTICS; ++i)
      if (i != TX || peer.world != WORLD_NO_TX)
        put_characteristic(&tree, i);
  }
  must(dbus_message_iter_close_container(&arguments, &tree.objects));
  return reply;
}

static const char *property_name(DBusMessage *call) {
  const char *interface = "", *name = "";
  if (!dbus_message_get_args(call, NULL, DBUS_TYPE_STRING, &interface,
                             DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID))
    _exit(4);
  return name;
}

static DBusMessage *property(DBusMessage *call) {
  const char *name = property_name(call);
  DBusMessage *reply = dbus_message_new_method_return(call);
  DBusMessageIter arguments, variant;
  must(reply != NULL);
  dbus_message_iter_init_append(reply, &arguments);
  if (strcmp(name, "Address") == 0) {
    const char *address =
        strcmp(dbus_message_get_path(call), TWIN) == 0 ? TWIN_ADDRESS : ADDRESS;
    must(dbus_message_iter_open_container(&arguments, DBUS_TYPE_VARIANT, "s",
                                          &variant));
    must(dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, &address));
  } else {
    if (peer.world == WORLD_SLOW_STATE && strcmp(name, "Connected") == 0) {
      (void)poll(NULL, 0, LATE_REPLY_MS);
      peer.connected = false;
    }
    const dbus_bool_t flag = peer.connected;
    must(dbus_message_iter_open_container(&arguments, DBUS_TYPE_VARIANT, "b",
                                          &variant));
    must(dbus_message_iter_append_basic(&variant, DBUS_TYPE_BOOLEAN, &flag));
  }
  must(dbus_message_iter_close_container(&arguments, &variant));
  return reply;
}

/* The LE filter must come before the discovery, as the verifier sets it. */
static void take_filter(DBusMessage *call) {
  DBusMessageIter arguments, filter, entry, variant;
  const char *key = "", *value = "";
  if (!dbus_message_iter_init(call, &arguments) ||
      dbus_message_iter_get_arg_type(&arguments) != DBUS_TYPE_ARRAY)
    return;
  dbus_message_iter_recurse(&arguments, &filter);
  if (dbus_message_iter_get_arg_type(&filter) != DBUS_TYPE_DICT_ENTRY)
    return;
  dbus_message_iter_recurse(&filter, &entry);
  dbus_message_iter_get_basic(&entry, &key);
  dbus_message_iter_next(&entry);
  dbus_message_iter_recurse(&entry, &variant);
  if (dbus_message_iter_get_arg_type(&variant) == DBUS_TYPE_STRING)
    dbus_message_iter_get_basic(&variant, &value);
  peer.filtered = strcmp(key, "Transport") == 0 && strcmp(value, "le") == 0;
}

static DBusMessage *read_value(DBusMessage *call) {
  static const uint8_t version[] = {1}, capabilities[] = {3, 0};
  const bool is_version =
      strcmp(dbus_message_get_path(call), characteristics[VERSION].path) == 0;
  const uint8_t *bytes = is_version ? version : capabilities;
  DBusMessage *reply = dbus_message_new_method_return(call);
  must(reply != NULL);
  must(dbus_message_append_args(reply, DBUS_TYPE_ARRAY, DBUS_TYPE_BYTE, &bytes,
                                is_version ? 1 : 2, DBUS_TYPE_INVALID));
  return reply;
}

/* WriteValue(ay, a{sv}) with the write type in "type". */
static void write_value(DBusMessage *call) {
  DBusMessageIter arguments, bytes, options, entry, variant;
  const uint8_t *data = NULL;
  const char *type = "";
  int size = 0;
  must(dbus_message_iter_init(call, &arguments));
  dbus_message_iter_recurse(&arguments, &bytes);
  dbus_message_iter_get_fixed_array(&bytes, &data, &size);
  dbus_message_iter_next(&arguments);
  dbus_message_iter_recurse(&arguments, &options);
  if (dbus_message_iter_get_arg_type(&options) == DBUS_TYPE_DICT_ENTRY) {
    dbus_message_iter_recurse(&options, &entry);
    dbus_message_iter_next(&entry);
    dbus_message_iter_recurse(&entry, &variant);
    dbus_message_iter_get_basic(&variant, &type);
  }
  ble_device_write(&peer.device, data, (size_t)size,
                   strcmp(type, "command") == 0);
}

/* Send what the device notified as PropertiesChanged signals of TX. */
static void flush_notifications(void) {
  uint8_t frame[JH_BLE_STREAM_FRAME_MAX];
  size_t size = 0;
  while (peer.notifying && peer.connected &&
         ble_device_take(&peer.device, frame, &size)) {
    DBusMessage *signal = dbus_message_new_signal(
        characteristics[TX].path, PROPERTIES_IFACE, "PropertiesChanged");
    DBusMessageIter arguments, changed, entry, variant, value, invalidated;
    const char *interface = GATT_IFACE, *name = "Value";
    const uint8_t *bytes = frame;
    must(signal != NULL);
    dbus_message_iter_init_append(signal, &arguments);
    must(dbus_message_iter_append_basic(&arguments, DBUS_TYPE_STRING,
                                        &interface));
    must(dbus_message_iter_open_container(&arguments, DBUS_TYPE_ARRAY, "{sv}",
                                          &changed));
    must(dbus_message_iter_open_container(&changed, DBUS_TYPE_DICT_ENTRY, NULL,
                                          &entry));
    must(dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &name));
    must(dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "ay",
                                          &variant));
    must(dbus_message_iter_open_container(&variant, DBUS_TYPE_ARRAY, "y",
                                          &value));
    must(dbus_message_iter_append_fixed_array(&value, DBUS_TYPE_BYTE, &bytes,
                                              (int)size));
    must(dbus_message_iter_close_container(&variant, &value));
    must(dbus_message_iter_close_container(&entry, &variant));
    must(dbus_message_iter_close_container(&changed, &entry));
    must(dbus_message_iter_close_container(&arguments, &changed));
    must(dbus_message_iter_open_container(&arguments, DBUS_TYPE_ARRAY, "s",
                                          &invalidated));
    must(dbus_message_iter_close_container(&arguments, &invalidated));
    must(dbus_connection_send(peer.host, signal, NULL));
    dbus_message_unref(signal);
  }
}

/* The reply to a call of an interface of BlueZ. */
static DBusMessage *answer(DBusMessage *call) {
  const char *member = dbus_message_get_member(call);
  if (strcmp(member, "GetManagedObjects") == 0)
    return peer.world == WORLD_OBJECTS_FAIL && peer.notifying
               ? dbus_message_new_error(call, "org.bluez.Error.Failed",
                                        "no objects")
               : managed_objects(call);
  if (strcmp(member, "Get") == 0)
    return peer.visible
               ? property(call)
               : dbus_message_new_error(call, DBUS_ERROR_UNKNOWN_OBJECT,
                                        "no such device");
  if (strcmp(member, "ReadValue") == 0)
    return read_value(call);
  if (strcmp(member, "Connect") == 0 && peer.world == WORLD_REFUSES &&
      peer.refusals++ < 2)
    return dbus_message_new_error(call, "org.bluez.Error.Failed",
                                  "le-connection-abort-by-local");
  if (strcmp(member, "SetDiscoveryFilter") == 0)
    take_filter(call);
  else if (strcmp(member, "StartDiscovery") == 0)
    peer.visible = peer.visible || peer.filtered;
  else if (strcmp(member, "Connect") == 0) {
    peer.connected = true;
    ++peer.connections;
    ble_device_connect(&peer.device);
  } else if (strcmp(member, "Disconnect") == 0) {
    peer.connected = peer.notifying = false;
    peer.visible = peer.world != WORLD_DROPPED;
  } else if (strcmp(member, "StartNotify") == 0)
    peer.notifying = true;
  else if (strcmp(member, "StopNotify") == 0)
    peer.notifying = false;
  else if (strcmp(member, "WriteValue") == 0)
    write_value(call);
  else if (strcmp(member, "StopDiscovery") != 0)
    return dbus_message_new_error(call, DBUS_ERROR_UNKNOWN_METHOD, member);
  return dbus_message_new_method_return(call);
}

/* In the split cases neither call on its own outlasts SHORT_WAIT_MS. */
static void delay_reply(const char *member) {
  const bool connecting = strcmp(member, "Connect") == 0;
  const bool disconnecting = strcmp(member, "Disconnect") == 0;
  if ((peer.world == WORLD_SLOW_CONNECT && connecting) ||
      (peer.world == WORLD_SLOW_DISCONNECT && disconnecting))
    (void)poll(NULL, 0, LATE_REPLY_MS);
  if ((peer.world == WORLD_SLOW_SETUP &&
       (connecting || strcmp(member, "StartNotify") == 0)) ||
      (peer.world == WORLD_SLOW_TEARDOWN &&
       (disconnecting || strcmp(member, "StopNotify") == 0)))
    (void)poll(NULL, 0, SHORT_WAIT_MS * 3 / 4);
}

static DBusHandlerResult on_call(DBusConnection *host, DBusMessage *call,
                                 void *context) {
  (void)context;
  if (dbus_message_get_type(call) != DBUS_MESSAGE_TYPE_METHOD_CALL)
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
  delay_reply(dbus_message_get_member(call));
  peer.device.now = now_ms();
  DBusMessage *reply = answer(call);
  must(reply != NULL);
  if (!dbus_message_get_no_reply(call))
    must(dbus_connection_send(host, reply, NULL));
  dbus_message_unref(reply);
  flush_notifications();
  return DBUS_HANDLER_RESULT_HANDLED;
}

static void on_host(DBusServer *server, DBusConnection *host, void *context) {
  (void)server;
  (void)context;
  peer.host = dbus_connection_ref(host);
  must(dbus_connection_add_filter(host, on_call, NULL, NULL));
}

static dbus_bool_t add_watch(DBusWatch *watch, void *context) {
  (void)context;
  for (size_t i = 0; i < WATCHES; ++i)
    if (peer.watches[i] == NULL) {
      peer.watches[i] = watch;
      return TRUE;
    }
  return FALSE;
}

static void remove_watch(DBusWatch *watch, void *context) {
  (void)context;
  for (size_t i = 0; i < WATCHES; ++i)
    if (peer.watches[i] == watch)
      peer.watches[i] = NULL;
}

static void toggle_watch(DBusWatch *watch, void *context) {
  (void)watch;
  (void)context;
}

/* Wait for the host on the listening sockets of the server. */
static void accept_host(void) {
  const uint32_t started = now_ms();
  while (peer.host == NULL) {
    struct pollfd sockets[WATCHES];
    DBusWatch *watched[WATCHES];
    nfds_t count = 0;
    for (size_t i = 0; i < WATCHES; ++i)
      if (peer.watches[i] != NULL && dbus_watch_get_enabled(peer.watches[i])) {
        watched[count] = peer.watches[i];
        sockets[count++] =
            (struct pollfd){dbus_watch_get_unix_fd(peer.watches[i]), POLLIN, 0};
      }
    if (now_ms() - started > WAIT_MS || poll(sockets, count, 100) < 0)
      _exit(5);
    for (nfds_t i = 0; i < count; ++i)
      if ((sockets[i].revents & POLLIN) != 0)
        (void)dbus_watch_handle(watched[i], DBUS_WATCH_READABLE);
  }
}

/* The peer: tell its address through out, serve one host, then end. */
static void serve(world_t world, int out) {
  DBusError error;
  dbus_error_init(&error);
  peer.world = world;
  peer.visible = world != WORLD_HIDDEN && world != WORLD_EMPTY;
  ble_device_reset(&peer.device, FAULT_NONE, world != WORLD_QUIET);
  DBusServer *server = dbus_server_listen("unix:tmpdir=/tmp", &error);
  if (server == NULL)
    _exit(6);
  must(dbus_server_set_watch_functions(server, add_watch, remove_watch,
                                       toggle_watch, NULL, NULL));
  dbus_server_set_new_connection_function(server, on_host, NULL, NULL);
  char *address = dbus_server_get_address(server);
  must(address != NULL);
  const ssize_t sent = write(out, address, strlen(address) + 1);
  dbus_free(address);
  if (sent < 0)
    _exit(7);
  (void)close(out);
  accept_host();
  dbus_server_disconnect(server);
  dbus_server_unref(server);
  while (dbus_connection_read_write_dispatch(peer.host, 20)) {
    peer.device.now = now_ms();
    ble_device_tick(&peer.device);
    flush_notifications();
  }
  dbus_connection_remove_filter(peer.host, on_call, NULL);
  dbus_connection_unref(peer.host);
  _exit(0);
}

/* ---- The host -------------------------------------------------------------
 */

/* Simulate the host getting descheduled after libdbus received the reply.
 * Delaying the peer instead would give libdbus a chance to time out first. */
static const char *pause_after_get;
static unsigned blocking_calls;

DBusMessage *__real_dbus_connection_send_with_reply_and_block(
    DBusConnection *bus, DBusMessage *call, int timeout, DBusError *error);
DBusMessage *__wrap_dbus_connection_send_with_reply_and_block(
    DBusConnection *bus, DBusMessage *call, int timeout, DBusError *error) {
  ++blocking_calls;
  DBusMessage *reply = __real_dbus_connection_send_with_reply_and_block(
      bus, call, timeout, error);
  if (reply != NULL && pause_after_get != NULL &&
      dbus_message_is_method_call(call, PROPERTIES_IFACE, "Get") &&
      strcmp(property_name(call), pause_after_get) == 0) {
    pause_after_get = NULL;
    (void)poll(NULL, 0, SHORT_WAIT_MS + 10);
  }
  return reply;
}

typedef struct {
  pid_t process;
  char address[256];
  jh_bluez_t *bluez;
  jb_string_t message;
} world_handle_t;

/* Start a peer and open the BlueZ link to it, for the device with address or
 * without one by its alias. */
static bool start(world_handle_t *handle, world_t world, const char *address) {
  int pipes[2];
  memset(handle, 0, sizeof *handle);
  if (!expect(pipe(pipes) == 0, "pipe of the peer address") ||
      !expect(jb_string_init(&handle->message, jb_heap_allocator()) == HAL_OK,
              "message of the link"))
    return false;
  handle->process = fork();
  if (handle->process == 0) {
    (void)close(pipes[0]);
    serve(world, pipes[1]);
  }
  (void)close(pipes[1]);
  const ssize_t size =
      read(pipes[0], handle->address, sizeof handle->address - 1);
  (void)close(pipes[0]);
  return expect(handle->process > 0 && size > 0, "start of the peer") &&
         expect(jh_bluez_open(handle->address, address, ALIAS, &handle->bluez,
                              &handle->message) == HAL_OK,
                "open the link to the peer");
}

static void finish(world_handle_t *handle) {
  int status = -1;
  jh_bluez_close(handle->bluez);
  jb_string_destroy(&handle->message);
  if (handle->process > 0)
    (void)expect(waitpid(handle->process, &status, 0) == handle->process &&
                     WIFEXITED(status) && WEXITSTATUS(status) == 0,
                 "the peer ends when the host leaves");
}

/* The whole verifier of the command router through libdbus. */
static void runs_commands(void) {
  const jh_verify_fixture_t *fixture = &jh_verify_bluetooth_stream_commands;
  struct jh_verify_ble_options ble = fixture->ble;
  const jh_verify_options_t options = {.assembly = "picow",
                                       .assembly_target = {"rp2040", 6},
                                       .assembly_board = {"picow", 5},
                                       .runtime = "baremetal",
                                       .timeout_ms = WAIT_MS,
                                       .ble = &ble};
  world_handle_t world;
  jh_verify_result_t result;
  if (start(&world, WORLD_PLAIN, ADDRESS) &&
      expect(jh_verify_result_init(&result) == HAL_OK, "result")) {
    const hal_status_t status =
        fixture->run_link(jh_bluez_link(world.bluez), &options, &result);
    if (!expect(status == HAL_OK && result.outcome == JH_VERIFY_PASS,
                "the command router passes through BlueZ"))
      (void)fprintf(stderr, "  status %d: %s\n", (int)status,
                    jb_string_data(&result.message));
    jh_verify_result_destroy(&result);
  }
  finish(&world);
}

/* Connect in world, then read what the link knows of the device. */
static void connects(world_t world, const char *address, const char *what) {
  world_handle_t handle;
  if (start(&handle, world, address)) {
    const jh_ble_link_t *link = jh_bluez_link(handle.bluez);
    char found[JH_BLE_ADDRESS_SIZE] = "";
    uint8_t version[4];
    size_t count = 0;
    uint32_t mtu = 0;
    bool connected = false, was_connected = false;
    const hal_status_t status =
        link->connect(link->context, WAIT_MS, &handle.message);
    if (!expect(status == HAL_OK, what)) {
      (void)fprintf(stderr, "  status %d: %s\n", (int)status,
                    jb_string_data(&handle.message));
      finish(&handle);
      return;
    }
    (void)expect(
        link->address(link->context, found, &handle.message) == HAL_OK &&
            strcmp(found, ADDRESS) == 0 &&
            link->mtu(link->context, &mtu, &handle.message) == HAL_OK &&
            mtu == 81 &&
            link->connected(link->context, WAIT_MS, &connected,
                            &handle.message) == HAL_OK &&
            connected,
        "address, MTU and state of the connected device");
    (void)expect(link->read(link->context, JH_BLE_VERSION, version,
                            sizeof version, &count,
                            &handle.message) == HAL_OK &&
                     count == 1 && version[0] == 1,
                 "the version characteristic");
    (void)expect(link->disconnect(link->context, true, WAIT_MS, &was_connected,
                                  &handle.message) == HAL_OK &&
                     was_connected &&
                     link->connected(link->context, WAIT_MS, &connected,
                                     &handle.message) == HAL_OK &&
                     !connected,
                 "disconnect and its state");
  }
  finish(&handle);
}

/* A device whose service differs from the profile, or none at all. */
static void refuses(world_t world, hal_status_t wanted_status,
                    const char *wanted) {
  world_handle_t handle;
  if (start(&handle, world, ADDRESS)) {
    const jh_ble_link_t *link = jh_bluez_link(handle.bluez);
    const hal_status_t status =
        link->connect(link->context, 300, &handle.message);
    if (!expect(status == wanted_status &&
                    strcmp(jb_string_data(&handle.message), wanted) == 0,
                wanted))
      (void)fprintf(stderr, "  status %d: %s\n", (int)status,
                    jb_string_data(&handle.message));
    (void)expect(link->write(link->context, (const uint8_t *)"", 1, false,
                             &handle.message) == HAL_ESTATE &&
                     strcmp(jb_string_data(&handle.message),
                            "the device is not connected") == 0,
                 "no write without a connection");
  }
  finish(&handle);
}

/* What a connected link in world tells about its MTU. */
static void reads_mtu(world_t world, hal_status_t wanted_status,
                      uint32_t wanted, const char *what) {
  world_handle_t handle;
  if (start(&handle, world, ADDRESS)) {
    const jh_ble_link_t *link = jh_bluez_link(handle.bluez);
    uint32_t mtu = 99;
    if (expect(link->connect(link->context, WAIT_MS, &handle.message) == HAL_OK,
               "connect before the MTU")) {
      const hal_status_t status =
          link->mtu(link->context, &mtu, &handle.message);
      if (!expect(status == wanted_status && mtu == wanted &&
                      (status == HAL_OK ||
                       strstr(jb_string_data(&handle.message),
                              "cannot read the objects of BlueZ: ") ==
                           jb_string_data(&handle.message)),
                  what))
        (void)fprintf(stderr, "  status %d, MTU %u: %s\n", (int)status,
                      (unsigned)mtu, jb_string_data(&handle.message));
    }
  }
  finish(&handle);
}

/* A notification the host did not take before it disconnected belongs to no
 * later connection. */
static void drops_old_notifications(void) {
  world_handle_t handle;
  jh_verify_result_t result;
  jh_ble_stream_t stream;
  if (!expect(jh_verify_result_init(&result) == HAL_OK, "result"))
    return;
  if (start(&handle, WORLD_PLAIN, ADDRESS) &&
      expect(jh_ble_stream_init(&stream, jh_bluez_link(handle.bluez), WAIT_MS,
                                &result) == HAL_OK,
             "stream")) {
    jh_ble_stream_connect(&stream);
    jh_ble_stream_hello_only(&stream);
    jh_ble_stream_disconnect(&stream);
    jh_ble_stream_connect(&stream);
    if (!expect(jh_ble_stream_ok(&stream),
                "a session after a HELLO_ACK that was never taken"))
      (void)fprintf(stderr, "  status %d: %s\n", (int)stream.status,
                    jb_string_data(&result.message));
    jh_ble_stream_close(&stream);
    jh_ble_stream_destroy(&stream);
  }
  finish(&handle);
  jh_verify_result_destroy(&result);
}

/* A device found by its alias is found by its address from then on. */
static void keeps_device(void) {
  world_handle_t handle;
  if (start(&handle, WORLD_TWIN, NULL)) {
    const jh_ble_link_t *link = jh_bluez_link(handle.bluez);
    char found[JH_BLE_ADDRESS_SIZE] = "";
    bool was_connected = false;
    const hal_status_t status =
        link->connect(link->context, WAIT_MS, &handle.message) == HAL_OK &&
                link->disconnect(link->context, true, WAIT_MS, &was_connected,
                                 &handle.message) == HAL_OK
            ? link->connect(link->context, WAIT_MS, &handle.message)
            : HAL_ESTATE;
    if (!expect(status == HAL_OK &&
                    link->address(link->context, found, &handle.message) ==
                        HAL_OK &&
                    strcmp(found, ADDRESS) == 0,
                "the second connection reaches the device of the first one"))
      (void)fprintf(stderr, "  status %d, address %s: %s\n", (int)status, found,
                    jb_string_data(&handle.message));
  }
  finish(&handle);
}

/* BlueZ drops the object of a device that is gone: that is a link that went
 * down. */
static void device_dropped(void) {
  world_handle_t handle;
  if (start(&handle, WORLD_DROPPED, ADDRESS)) {
    const jh_ble_link_t *link = jh_bluez_link(handle.bluez);
    bool connected = true, was_connected = false;
    const hal_status_t status =
        link->connect(link->context, WAIT_MS, &handle.message) == HAL_OK
            ? link->disconnect(link->context, true, WAIT_MS, &was_connected,
                               &handle.message)
            : HAL_ESTATE;
    if (!expect(status == HAL_OK && was_connected &&
                    link->connected(link->context, WAIT_MS, &connected,
                                    &handle.message) == HAL_OK &&
                    !connected,
                "a device whose object is gone is not connected"))
      (void)fprintf(stderr, "  status %d: %s\n", (int)status,
                    jb_string_data(&handle.message));
  }
  finish(&handle);
}

/* The twin appears after the first connection. Only the original device
 * offers the Stream service, so looking up the alias again finds no service. */
static void retries_by_name(void) {
  world_handle_t handle;
  if (start(&handle, WORLD_TWIN, NULL)) {
    const jh_ble_link_t *link = jh_bluez_link(handle.bluez);
    pause_after_get = "Address";
    const hal_status_t status =
        link->connect(link->context, SHORT_WAIT_MS, &handle.message);
    (void)expect(pause_after_get == NULL && status == HAL_ETIMEOUT,
                 "the address arrived at the connection deadline");
    pause_after_get = NULL;
    bool was_connected = false;
    (void)link->disconnect(link->context, true, 0, &was_connected,
                           &handle.message);
    (void)expect(link->connect(link->context, WAIT_MS, &handle.message) ==
                         HAL_EPROTO &&
                     strstr(jb_string_data(&handle.message),
                            "JH BLE Stream service, found 0") != NULL,
                 "a failed connection does not pin the address");
  }
  finish(&handle);
}

static void late_state(bool disconnect) {
  world_handle_t handle;
  jh_verify_result_t result;
  jh_ble_stream_t stream;
  if (!expect(jh_verify_result_init(&result) == HAL_OK, "result"))
    return;
  if (start(&handle, WORLD_QUIET, ADDRESS) &&
      expect(jh_ble_stream_init(&stream, jh_bluez_link(handle.bluez), WAIT_MS,
                                &result) == HAL_OK,
             "stream")) {
    jh_ble_stream_connect(&stream);
    stream.timeout_ms = SHORT_WAIT_MS;
    pause_after_get = "Connected";
    if (disconnect)
      jh_ble_stream_await_disconnect(&stream);
    else {
      jh_ble_payload_t payload;
      jh_ble_stream_receive(&stream, stream.timeout_ms, &payload);
    }
    (void)expect(pause_after_get == NULL && stream.status == HAL_ETIMEOUT,
                 "the wait expires after a successful state read");
    pause_after_get = NULL;
    (void)expect_text(jb_string_data(&result.message),
                      disconnect ? "BLE peripheral did not disconnect"
                                 : "notification type 0x05 timed out",
                      "the wait reports its own timeout");
    jh_ble_stream_close(&stream);
    jh_ble_stream_destroy(&stream);
  }
  finish(&handle);
  jh_verify_result_destroy(&result);
}

static void late_success(world_t world, bool disconnect, const char *what) {
  world_handle_t handle;
  jh_verify_result_t result;
  jh_ble_stream_t stream;
  if (!expect(jh_verify_result_init(&result) == HAL_OK, "result"))
    return;
  const uint32_t setup_ms = disconnect ? WAIT_MS : SHORT_WAIT_MS;
  if (start(&handle, world, ADDRESS) &&
      expect(jh_ble_stream_init(&stream, jh_bluez_link(handle.bluez), setup_ms,
                                &result) == HAL_OK,
             "stream")) {
    uint32_t started = now_ms();
    jh_ble_stream_connect(&stream);
    if (disconnect && expect(jh_ble_stream_ok(&stream), "connected")) {
      stream.timeout_ms = SHORT_WAIT_MS;
      started = now_ms();
      if (world == WORLD_SLOW_STATE)
        jh_ble_stream_await_disconnect(&stream);
      else
        jh_ble_stream_disconnect(&stream);
    }
    /* Leave room for scheduling, well short of the peer's late reply. */
    const uint32_t elapsed = now_ms() - started;
    if (!expect(elapsed >= SHORT_WAIT_MS - 10 && elapsed < LATE_REPLY_MS / 2 &&
                    stream.status == HAL_ETIMEOUT &&
                    jb_string_size(&result.message) != 0,
                what))
      (void)fprintf(stderr, "  status %d after %u ms: %s\n", (int)stream.status,
                    (unsigned)elapsed, jb_string_data(&result.message));
    const unsigned calls = blocking_calls;
    jh_ble_stream_close(&stream);
    (void)expect(blocking_calls == calls, "cleanup after timeout never waits");
    if (!disconnect) {
      bool connected = true;
      (void)expect(stream.link->connected(stream.link->context, WAIT_MS,
                                          &connected,
                                          &handle.message) == HAL_OK &&
                       !connected,
                   "cleanup cancels even a late connection");
    }
    jh_ble_stream_destroy(&stream);
  }
  finish(&handle);
  jh_verify_result_destroy(&result);
}

static void unreachable(void) {
  jh_bluez_t *bluez = NULL;
  jb_string_t message = {0};
  if (expect(jb_string_init(&message, jb_heap_allocator()) == HAL_OK,
             "message"))
    (void)expect(jh_bluez_open("unix:abstract=/jh-test-no-such-bus", ADDRESS,
                               ALIAS, &bluez, &message) == HAL_EIO &&
                     strstr(jb_string_data(&message),
                            "cannot reach the D-Bus system bus of BlueZ: ") ==
                         jb_string_data(&message),
                 "a bus that is not there");
  jh_bluez_close(bluez);
  jb_string_destroy(&message);
}

int main(void) {
  runs_commands();
  connects(WORLD_PLAIN, ADDRESS, "a device BlueZ knows, by address");
  connects(WORLD_HIDDEN, NULL, "a device the LE discovery finds, by alias");
  connects(WORLD_REFUSES, ADDRESS, "a connection BlueZ refuses twice");
  refuses(WORLD_FLAGS, HAL_EPROTO,
          "GATT characteristic b7ce0002-3c13-4fe2-801f-d71bdab1369b flags "
          "mismatch: expected=['write', 'write-without-response'], "
          "actual=['write']");
  refuses(WORLD_TWO_SERVICES, HAL_EPROTO,
          "expected exactly one JH BLE Stream service, found 2");
  refuses(WORLD_SECONDARY, HAL_EPROTO, "JH BLE Stream service is not primary");
  refuses(WORLD_NO_TX, HAL_EPROTO,
          "missing GATT characteristics: "
          "['b7ce0003-3c13-4fe2-801f-d71bdab1369b']");
  refuses(WORLD_EMPTY, HAL_ENOENT, "BlueZ exposes no adapter");
  /* The second refusal ends past the 300 ms of the connection. */
  refuses(WORLD_REFUSES, HAL_ETIMEOUT,
          "BLE connection failed: org.bluez.Error.Failed: "
          "le-connection-abort-by-local");
  late_success(WORLD_SLOW_CONNECT, false, "Connect replied too late");
  late_success(WORLD_SLOW_SETUP, false,
               "Connect and StartNotify share a deadline");
  late_success(WORLD_SLOW_DISCONNECT, true, "Disconnect replied too late");
  late_success(WORLD_SLOW_STATE, true,
               "the peripheral reported link loss too late");
  late_success(WORLD_SLOW_TEARDOWN, true,
               "StopNotify and Disconnect share a deadline");
  late_state(false);
  late_state(true);
  retries_by_name();
  reads_mtu(WORLD_NO_MTU, HAL_OK, 0, "a BlueZ without the MTU reads as 0");
  reads_mtu(WORLD_OBJECTS_FAIL, HAL_EIO, 0,
            "an MTU that cannot be read is an error");
  drops_old_notifications();
  keeps_device();
  device_dropped();
  unreachable();
  return expect_exit_status();
}
