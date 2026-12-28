/* BlueZ over D-Bus: the objects of bluetoothd give the device, its Stream
 * service and characteristics; a notification of TX arrives as a
 * PropertiesChanged signal of its Value. */
#include "jh_bluez.h"

#include "hal/system/hal_system.h"
#include "jh_failure.h"
#include "jh_python_repr.h"
#include <dbus/dbus.h>
#include <jb/array.h>
#include <jb/vector.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BLUEZ "org.bluez"
#define ADAPTER_IFACE "org.bluez.Adapter1"
#define DEVICE_IFACE "org.bluez.Device1"
#define SERVICE_IFACE "org.bluez.GattService1"
#define GATT_IFACE "org.bluez.GattCharacteristic1"
#define PROPERTIES_IFACE "org.freedesktop.DBus.Properties"
#define OBJECTS_IFACE "org.freedesktop.DBus.ObjectManager"
#define SERVICE_UUID "b7ce0001-3c13-4fe2-801f-d71bdab1369b"
#define POLL_MS 20u
#define CONNECT_RETRY_MS 200u
#define FLAGS_MAX 16u

enum { RX, TX, VERSION, CAPABILITIES, CHARACTERISTICS };

/* The characteristics of the profile and the flags BlueZ must show. */
static const struct {
  const char *uuid;
  const char *flags[3]; /* Sorted, NULL-terminated. */
} profile[CHARACTERISTICS] = {
    {"b7ce0002-3c13-4fe2-801f-d71bdab1369b",
     {"write", "write-without-response", NULL}},
    {"b7ce0003-3c13-4fe2-801f-d71bdab1369b", {"notify", NULL}},
    {"b7ce0004-3c13-4fe2-801f-d71bdab1369b", {"read", NULL}},
    {"b7ce0005-3c13-4fe2-801f-d71bdab1369b", {"read", NULL}},
};

typedef struct {
  uint16_t size;
  uint8_t data[JH_BLE_VALUE_MAX];
} notification_t;

struct jh_bluez {
  DBusConnection *bus;
  bool peer; /* A direct connection of a test, without a bus daemon. */
  jh_ble_link_t link;
  char address[JH_BLE_ADDRESS_SIZE]; /* Upper case, or "" to go by name. */
  jb_string_t name;
  jb_string_t device, service; /* Object paths. */
  jb_string_t paths[CHARACTERISTICS];
  jb_string_t match;   /* The rule of the TX signals, while it is set. */
  jb_vector_t queue;   /* notification_t not taken yet. */
  hal_status_t queued; /* Of the last notification kept. */
  bool timed;
  uint32_t started_ms, timeout_ms;
};

static hal_status_t assign(jb_string_t *out, const char *text) {
  return jb_string_assign(out, text, strlen(text));
}

/* Leave the reason of a failed call in message: "<name>: <text>". */
static hal_status_t explain(jb_string_t *message, hal_status_t status,
                            const char *what, const DBusError *error) {
  hal_status_t wrote = assign(message, what);
  if (error != NULL && dbus_error_is_set(error)) {
    jh_put(message, &wrote, ": ");
    jh_put(message, &wrote, error->name);
    jh_put(message, &wrote, ": ");
    jh_put(message, &wrote, error->message);
  }
  return wrote == HAL_OK ? status : wrote;
}

static DBusMessage *new_call(const char *path, const char *interface,
                             const char *member) {
  return dbus_message_new_method_call(BLUEZ, path, interface, member);
}

static void begin_wait(jh_bluez_t *bluez, uint32_t timeout_ms) {
  bluez->started_ms = hal_millis();
  bluez->timeout_ms = timeout_ms;
  bluez->timed = true;
}

static int remaining_ms(const jh_bluez_t *bluez) {
  if (!bluez->timed)
    return DBUS_TIMEOUT_USE_DEFAULT;
  const uint32_t now = hal_millis();
  if (hal_elapsed_u32(now, bluez->started_ms, bluez->timeout_ms))
    return 0;
  const uint32_t left = bluez->timeout_ms - (now - bluez->started_ms);
  return left >= DBUS_TIMEOUT_INFINITE ? DBUS_TIMEOUT_INFINITE - 1 : (int)left;
}

static bool wait_again(const jh_bluez_t *bluez, uint32_t delay_ms) {
  const uint32_t left = (uint32_t)remaining_ms(bluez);
  if (left != 0)
    hal_delay_ms(left < delay_ms ? left : delay_ms);
  return remaining_ms(bluez) != 0;
}

static hal_status_t check_deadline(jh_bluez_t *bluez, hal_status_t status,
                                   jb_string_t *message, const char *reason) {
  if ((status == HAL_OK || status == HAL_EIO) && remaining_ms(bluez) == 0)
    return explain(message, HAL_ETIMEOUT, reason, NULL);
  return status;
}

/* Send request, which this releases, and wait for its reply. NULL with the
 * error in error, or without one when memory ran out. */
static DBusMessage *send_for(jh_bluez_t *bluez, DBusMessage *request, int left,
                             DBusError *error) {
  dbus_error_init(error);
  if (request == NULL)
    return NULL;
  DBusMessage *reply = NULL;
  if (left != 0)
    reply = dbus_connection_send_with_reply_and_block(bluez->bus, request, left,
                                                      error);
  else
    dbus_set_error_const(error, DBUS_ERROR_TIMEOUT, "BLE operation timed out");
  dbus_message_unref(request);
  return reply;
}

static DBusMessage *send(jh_bluez_t *bluez, DBusMessage *request,
                         DBusError *error) {
  return send_for(bluez, request, remaining_ms(bluez), error);
}

/* Still send cleanup requests when there is no time to wait for a reply.
 * The next operation on the same connection follows them in bus order. */
static hal_status_t call(jh_bluez_t *bluez, DBusMessage *request, bool cleanup,
                         DBusError *error) {
  const int left = remaining_ms(bluez);
  if (cleanup && request != NULL && left == 0) {
    dbus_error_init(error);
    dbus_message_set_no_reply(request, TRUE);
    const dbus_bool_t sent = dbus_connection_send(bluez->bus, request, NULL);
    dbus_message_unref(request);
    (void)dbus_connection_read_write(bluez->bus, 0);
    return sent ? HAL_OK : HAL_ENOMEM;
  }
  DBusMessage *reply = send_for(bluez, request, left, error);
  if (reply == NULL)
    return dbus_error_is_set(error) ? HAL_EIO : HAL_ENOMEM;
  dbus_message_unref(reply);
  return HAL_OK;
}

/* The value of property name in props, an a{sv}; false when it is absent. */
static bool find_property(DBusMessageIter props, const char *name,
                          DBusMessageIter *value) {
  for (; dbus_message_iter_get_arg_type(&props) == DBUS_TYPE_DICT_ENTRY;
       dbus_message_iter_next(&props)) {
    DBusMessageIter entry;
    const char *key = "";
    dbus_message_iter_recurse(&props, &entry);
    dbus_message_iter_get_basic(&entry, &key);
    if (strcmp(key, name) == 0 && dbus_message_iter_next(&entry) &&
        dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_VARIANT) {
      dbus_message_iter_recurse(&entry, value);
      return true;
    }
  }
  return false;
}

/* A string or object path property, "" when absent. The text belongs to the
 * message props came from. */
static const char *text_property(DBusMessageIter props, const char *name) {
  DBusMessageIter value;
  const char *text = "";
  if (find_property(props, name, &value)) {
    const int type = dbus_message_iter_get_arg_type(&value);
    if (type == DBUS_TYPE_STRING || type == DBUS_TYPE_OBJECT_PATH)
      dbus_message_iter_get_basic(&value, &text);
  }
  return text;
}

static bool flag_property(DBusMessageIter props, const char *name) {
  DBusMessageIter value;
  dbus_bool_t flag = FALSE;
  if (find_property(props, name, &value) &&
      dbus_message_iter_get_arg_type(&value) == DBUS_TYPE_BOOLEAN)
    dbus_message_iter_get_basic(&value, &flag);
  return flag != FALSE;
}

/* Called with each interface of each object of BlueZ; false ends the scan. */
typedef bool (*visit_fn)(void *context, const char *path, const char *interface,
                         DBusMessageIter props);

static void visit_object(DBusMessageIter object, visit_fn visit, void *context,
                         bool *more) {
  DBusMessageIter interfaces;
  const char *path = "";
  dbus_message_iter_get_basic(&object, &path);
  dbus_message_iter_next(&object);
  dbus_message_iter_recurse(&object, &interfaces);
  for (; *more &&
         dbus_message_iter_get_arg_type(&interfaces) == DBUS_TYPE_DICT_ENTRY;
       dbus_message_iter_next(&interfaces)) {
    DBusMessageIter entry, props;
    const char *interface = "";
    dbus_message_iter_recurse(&interfaces, &entry);
    dbus_message_iter_get_basic(&entry, &interface);
    dbus_message_iter_next(&entry);
    dbus_message_iter_recurse(&entry, &props);
    *more = visit(context, path, interface, props);
  }
}

/* Read the objects of BlueZ and give every interface to visit. */
static hal_status_t scan(jh_bluez_t *bluez, visit_fn visit, void *context,
                         jb_string_t *message) {
  DBusError error;
  DBusMessageIter reply_iter, objects;
  DBusMessage *reply =
      send(bluez, new_call("/", OBJECTS_IFACE, "GetManagedObjects"), &error);
  if (reply == NULL) {
    const hal_status_t status =
        dbus_error_is_set(&error)
            ? explain(message, HAL_EIO, "cannot read the objects of BlueZ",
                      &error)
            : HAL_ENOMEM;
    dbus_error_free(&error);
    return status;
  }
  if (!dbus_message_has_signature(reply, "a{oa{sa{sv}}}")) {
    dbus_message_unref(reply);
    return explain(message, HAL_EIO, "BlueZ sent objects of another form",
                   NULL);
  }
  bool more = true;
  dbus_message_iter_init(reply, &reply_iter);
  dbus_message_iter_recurse(&reply_iter, &objects);
  for (;
       more && dbus_message_iter_get_arg_type(&objects) == DBUS_TYPE_DICT_ENTRY;
       dbus_message_iter_next(&objects)) {
    DBusMessageIter object;
    dbus_message_iter_recurse(&objects, &object);
    visit_object(object, visit, context, &more);
  }
  dbus_message_unref(reply);
  return HAL_OK;
}

/* What a scan for the peripheral finds. */
typedef struct {
  jh_bluez_t *bluez;
  jb_string_t adapter; /* The first adapter. */
  bool found;
  hal_status_t status;
} search_t;

static bool same_address(const char *left, const char *right) {
  size_t i = 0;
  for (; left[i] != '\0' && right[i] != '\0'; ++i) {
    const char a = left[i], b = right[i];
    if ((jh_ascii_is_lower(a) ? a - 'a' + 'A' : a) !=
        (jh_ascii_is_lower(b) ? b - 'a' + 'A' : b))
      return false;
  }
  return left[i] == right[i];
}

static bool visit_device(void *context, const char *path, const char *interface,
                         DBusMessageIter props) {
  search_t *search = context;
  jh_bluez_t *bluez = search->bluez;
  if (strcmp(interface, ADAPTER_IFACE) == 0 &&
      jb_string_size(&search->adapter) == 0)
    search->status = assign(&search->adapter, path);
  if (strcmp(interface, DEVICE_IFACE) != 0)
    return search->status == HAL_OK;
  const char *alias = text_property(props, "Alias");
  if (alias[0] == '\0')
    alias = text_property(props, "Name");
  if (bluez->address[0] != '\0'
          ? same_address(text_property(props, "Address"), bluez->address)
          : strcmp(alias, jb_string_data(&bluez->name)) == 0) {
    search->found = true;
    search->status = assign(&bluez->device, path);
  }
  return !search->found && search->status == HAL_OK;
}

static hal_status_t locate(search_t *search, jb_string_t *message) {
  const hal_status_t status =
      scan(search->bluez, visit_device, search, message);
  return status != HAL_OK ? status : search->status;
}

static hal_status_t set_le_filter(jh_bluez_t *bluez, const char *adapter,
                                  jb_string_t *message) {
  DBusError error;
  DBusMessage *request = new_call(adapter, ADAPTER_IFACE, "SetDiscoveryFilter");
  DBusMessageIter arguments, filter, entry, value;
  const char *key = "Transport", *transport = "le";
  hal_status_t status = HAL_OK;
  if (request == NULL)
    return HAL_ENOMEM;
  dbus_message_iter_init_append(request, &arguments);
  if (!dbus_message_iter_open_container(&arguments, DBUS_TYPE_ARRAY, "{sv}",
                                        &filter) ||
      !dbus_message_iter_open_container(&filter, DBUS_TYPE_DICT_ENTRY, NULL,
                                        &entry) ||
      !dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key) ||
      !dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s",
                                        &value) ||
      !dbus_message_iter_append_basic(&value, DBUS_TYPE_STRING, &transport) ||
      !dbus_message_iter_close_container(&entry, &value) ||
      !dbus_message_iter_close_container(&filter, &entry) ||
      !dbus_message_iter_close_container(&arguments, &filter)) {
    dbus_message_unref(request);
    return HAL_ENOMEM;
  }
  DBusMessage *reply = send(bluez, request, &error);
  if (reply != NULL)
    dbus_message_unref(reply);
  else
    status = dbus_error_is_set(&error)
                 ? explain(message, HAL_EIO, "cannot set the discovery filter",
                           &error)
                 : HAL_ENOMEM;
  dbus_error_free(&error);
  return status;
}

static hal_status_t discover(jh_bluez_t *bluez, const char *adapter, bool start,
                             jb_string_t *message) {
  DBusError error;
  hal_status_t status = start ? set_le_filter(bluez, adapter, message) : HAL_OK;
  if (status != HAL_OK)
    return status;
  status = call(bluez,
                new_call(adapter, ADAPTER_IFACE,
                         start ? "StartDiscovery" : "StopDiscovery"),
                !start, &error);
  if (status == HAL_EIO)
    status = explain(message, status,
                     start ? "cannot start the discovery"
                           : "cannot stop the discovery",
                     &error);
  dbus_error_free(&error);
  return status;
}

/* The object of the peripheral: one BlueZ knows, or one it discovers. */
static hal_status_t find_device(jh_bluez_t *bluez, jb_string_t *message) {
  search_t search = {.bluez = bluez, .status = HAL_OK};
  hal_status_t status = jb_string_init(&search.adapter, jb_heap_allocator());
  if (status == HAL_OK)
    status = locate(&search, message);
  if (status == HAL_OK && !search.found) {
    if (jb_string_size(&search.adapter) == 0)
      status = explain(message, HAL_ENOENT, "BlueZ exposes no adapter", NULL);
    else
      status = discover(bluez, jb_string_data(&search.adapter), true, message);
    while (status == HAL_OK && !search.found) {
      status = locate(&search, message);
      if (status == HAL_OK && !search.found && !wait_again(bluez, POLL_MS))
        status = explain(message, HAL_ETIMEOUT,
                         "BLE peripheral discovery timed out", NULL);
    }
    if (jb_string_size(&search.adapter) != 0 && status != HAL_ENOENT) {
      jb_string_t ignored = {0};
      if (jb_string_init(&ignored, jb_heap_allocator()) == HAL_OK)
        (void)discover(bluez, jb_string_data(&search.adapter), false, &ignored);
      jb_string_destroy(&ignored);
    }
  }
  jb_string_destroy(&search.adapter);
  return status;
}

/* Properties.Get of interface at path: the reply and the value in it. */
static DBusMessage *get_property(jh_bluez_t *bluez, const char *path,
                                 const char *interface, const char *name,
                                 DBusMessageIter *value, DBusError *error) {
  DBusMessage *request = new_call(path, PROPERTIES_IFACE, "Get");
  DBusMessageIter reply_iter;
  if (request != NULL &&
      !dbus_message_append_args(request, DBUS_TYPE_STRING, &interface,
                                DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID)) {
    dbus_message_unref(request);
    request = NULL;
  }
  DBusMessage *reply = send(bluez, request, error);
  if (reply == NULL)
    return NULL;
  if (!dbus_message_iter_init(reply, &reply_iter) ||
      dbus_message_iter_get_arg_type(&reply_iter) != DBUS_TYPE_VARIANT) {
    dbus_message_unref(reply);
    dbus_set_error_const(error, DBUS_ERROR_INVALID_ARGS,
                         "the property is no variant");
    return NULL;
  }
  dbus_message_iter_recurse(&reply_iter, value);
  return reply;
}

/* HAL_ENOENT for a device whose object BlueZ dropped. */
static hal_status_t device_flag(jh_bluez_t *bluez, const char *name, bool *flag,
                                jb_string_t *message) {
  DBusError error;
  DBusMessageIter value;
  dbus_bool_t got = FALSE;
  *flag = false;
  if (jb_string_size(&bluez->device) == 0)
    return HAL_OK;
  DBusMessage *reply = get_property(bluez, jb_string_data(&bluez->device),
                                    DEVICE_IFACE, name, &value, &error);
  if (reply == NULL) {
    hal_status_t status = HAL_ENOMEM;
    if (dbus_error_is_set(&error))
      status = explain(message,
                       dbus_error_has_name(&error, DBUS_ERROR_UNKNOWN_OBJECT)
                           ? HAL_ENOENT
                           : HAL_EIO,
                       "cannot read the state of the device", &error);
    dbus_error_free(&error);
    return status;
  }
  if (dbus_message_iter_get_arg_type(&value) == DBUS_TYPE_BOOLEAN)
    dbus_message_iter_get_basic(&value, &got);
  dbus_message_unref(reply);
  *flag = got != FALSE;
  return HAL_OK;
}

/* BlueZ drops the object of a device that is gone for good: such a device is
 * not connected. */
static hal_status_t read_connected(jh_bluez_t *bluez, bool *connected,
                                   jb_string_t *message) {
  const hal_status_t status =
      device_flag(bluez, "Connected", connected, message);
  if (status != HAL_ENOENT)
    return status;
  jb_string_clear(message);
  return HAL_OK;
}

static hal_status_t link_connected(void *context, uint32_t timeout_ms,
                                   bool *connected, jb_string_t *message) {
  jh_bluez_t *bluez = context;
  begin_wait(bluez, timeout_ms);
  hal_status_t status = read_connected(bluez, connected, message);
  /* A received state belongs to the caller, which owns the outer wait. */
  if (status != HAL_OK)
    status = check_deadline(bluez, status, message, "BLE state read timed out");
  bluez->timed = false;
  return status;
}

/* Device1.Connect until the link is up; BlueZ refuses while it still
 * discovers the device or closes the last link. */
static hal_status_t connect_device(jh_bluez_t *bluez, jb_string_t *message) {
  for (;;) {
    DBusError error;
    bool connected = false;
    jb_string_clear(message);
    hal_status_t status =
        call(bluez,
             new_call(jb_string_data(&bluez->device), DEVICE_IFACE, "Connect"),
             false, &error);
    if (status == HAL_EIO && strstr(error.name, "AlreadyConnected") != NULL)
      status = HAL_OK;
    if (status == HAL_EIO &&
        read_connected(bluez, &connected, message) == HAL_OK && connected)
      status = HAL_OK;
    if (status == HAL_EIO && !wait_again(bluez, CONNECT_RETRY_MS))
      status = explain(message, HAL_ETIMEOUT, "BLE connection failed", &error);
    dbus_error_free(&error);
    if (status != HAL_EIO)
      return status;
  }
}

static hal_status_t await_services(jh_bluez_t *bluez, jb_string_t *message) {
  for (;;) {
    bool resolved = false;
    const hal_status_t status =
        device_flag(bluez, "ServicesResolved", &resolved, message);
    if (status != HAL_OK || resolved)
      return status;
    if (!wait_again(bluez, POLL_MS))
      return explain(message, HAL_ETIMEOUT, "GATT services were not resolved",
                     NULL);
  }
}

static bool below_device(const jh_bluez_t *bluez, const char *path) {
  return strncmp(path, jb_string_data(&bluez->device),
                 jb_string_size(&bluez->device)) == 0;
}

/* What a scan for the Stream service or its characteristics finds. The first
 * problem of the layout stays in message. */
typedef struct {
  jh_bluez_t *bluez;
  jb_string_t *message;
  size_t services;
  hal_status_t status; /* HAL_EPROTO for a layout that differs. */
} layout_t;

/* Keep "<text><detail><tail>" as the first problem of the layout. */
static void differs(layout_t *layout, const char *text, const char *detail,
                    const char *tail) {
  if (layout->status != HAL_OK)
    return;
  hal_status_t wrote = assign(layout->message, text);
  jh_put(layout->message, &wrote, detail);
  jh_put(layout->message, &wrote, tail);
  layout->status = wrote == HAL_OK ? HAL_EPROTO : wrote;
}

static bool visit_service(void *context, const char *path,
                          const char *interface, DBusMessageIter props) {
  layout_t *layout = context;
  jh_bluez_t *bluez = layout->bluez;
  if (strcmp(interface, SERVICE_IFACE) != 0 || !below_device(bluez, path) ||
      !same_address(text_property(props, "UUID"), SERVICE_UUID))
    return true;
  if (layout->services++ == 0) {
    if (strcmp(text_property(props, "Device"),
               jb_string_data(&bluez->device)) != 0)
      differs(layout, "JH BLE Stream service belongs to another device", "",
              "");
    else if (!flag_property(props, "Primary"))
      differs(layout, "JH BLE Stream service is not primary", "", "");
    else
      layout->status = assign(&bluez->service, path);
  }
  return true;
}

static int compare_text(const void *left, const void *right) {
  return strcmp(*(const char *const *)left, *(const char *const *)right);
}

/* Append texts as a Python list of str. */
static void put_list(jb_string_t *out, hal_status_t *status,
                     const char *const *texts, size_t count) {
  jh_put(out, status, "[");
  for (size_t i = 0; i < count; ++i) {
    jh_put(out, status, i != 0 ? ", " : "");
    if (*status == HAL_OK)
      *status = jh_python_repr_append(out, jh_span(texts[i]));
  }
  jh_put(out, status, "]");
}

/* The flags of a characteristic must be exactly those of the profile. */
static void check_flags(layout_t *layout, size_t index, DBusMessageIter props) {
  const char *actual[FLAGS_MAX];
  size_t count = 0, expected = 0;
  DBusMessageIter value, flags;
  if (find_property(props, "Flags", &value) &&
      dbus_message_iter_get_arg_type(&value) == DBUS_TYPE_ARRAY) {
    dbus_message_iter_recurse(&value, &flags);
    for (; count < FLAGS_MAX &&
           dbus_message_iter_get_arg_type(&flags) == DBUS_TYPE_STRING;
         dbus_message_iter_next(&flags))
      dbus_message_iter_get_basic(&flags, &actual[count++]);
  }
  qsort(actual, count, sizeof actual[0], compare_text);
  while (profile[index].flags[expected] != NULL)
    ++expected;
  bool same = count == expected;
  for (size_t i = 0; same && i < count; ++i)
    same = strcmp(actual[i], profile[index].flags[i]) == 0;
  if (same || layout->status != HAL_OK)
    return;
  hal_status_t wrote = assign(layout->message, "GATT characteristic ");
  jh_put(layout->message, &wrote, profile[index].uuid);
  jh_put(layout->message, &wrote, " flags mismatch: expected=");
  put_list(layout->message, &wrote, profile[index].flags, expected);
  jh_put(layout->message, &wrote, ", actual=");
  put_list(layout->message, &wrote, actual, count);
  layout->status = wrote == HAL_OK ? HAL_EPROTO : wrote;
}

static bool visit_characteristic(void *context, const char *path,
                                 const char *interface, DBusMessageIter props) {
  layout_t *layout = context;
  jh_bluez_t *bluez = layout->bluez;
  if (strcmp(interface, GATT_IFACE) != 0 || !below_device(bluez, path))
    return true;
  const char *uuid = text_property(props, "UUID");
  for (size_t i = 0; i < CHARACTERISTICS; ++i) {
    if (!same_address(uuid, profile[i].uuid))
      continue;
    if (jb_string_size(&bluez->paths[i]) != 0)
      differs(layout, "duplicate GATT characteristic: ", profile[i].uuid, "");
    else if (strcmp(text_property(props, "Service"),
                    jb_string_data(&bluez->service)) != 0)
      differs(layout, "GATT characteristic ", profile[i].uuid,
              " belongs to another service");
    else {
      check_flags(layout, i, props);
      if (layout->status == HAL_OK)
        layout->status = assign(&bluez->paths[i], path);
    }
  }
  return layout->status == HAL_OK;
}

/* Find the Stream service of the device and its four characteristics. */
static hal_status_t read_layout(jh_bluez_t *bluez, jb_string_t *message) {
  layout_t layout = {.bluez = bluez, .message = message, .status = HAL_OK};
  hal_status_t status = scan(bluez, visit_service, &layout, message);
  if (status == HAL_OK && layout.status == HAL_OK && layout.services != 1) {
    char count[24];
    (void)snprintf(count, sizeof count, "%zu", layout.services);
    differs(&layout, "expected exactly one JH BLE Stream service, found ",
            count, "");
  }
  if (status == HAL_OK && layout.status == HAL_OK)
    status = scan(bluez, visit_characteristic, &layout, message);
  if (status != HAL_OK || layout.status != HAL_OK)
    return status != HAL_OK ? status : layout.status;
  const char *missing[CHARACTERISTICS];
  size_t count = 0;
  for (size_t i = 0; i < CHARACTERISTICS; ++i)
    if (jb_string_size(&bluez->paths[i]) == 0)
      missing[count++] = profile[i].uuid;
  if (count == 0)
    return HAL_OK;
  hal_status_t wrote = assign(message, "missing GATT characteristics: ");
  put_list(message, &wrote, missing, count);
  return wrote == HAL_OK ? HAL_EPROTO : wrote;
}

static size_t copy_bytes(DBusMessageIter value, uint8_t *data, size_t size) {
  DBusMessageIter bytes;
  const uint8_t *fixed = NULL;
  int count = 0;
  if (dbus_message_iter_get_arg_type(&value) != DBUS_TYPE_ARRAY ||
      dbus_message_iter_get_element_type(&value) != DBUS_TYPE_BYTE)
    return 0;
  dbus_message_iter_recurse(&value, &bytes);
  dbus_message_iter_get_fixed_array(&bytes, &fixed, &count);
  const size_t length = (size_t)count < size ? (size_t)count : size;
  if (length != 0)
    memcpy(data, fixed, length);
  return length;
}

/* Keep the Value of a PropertiesChanged signal of TX. */
static DBusHandlerResult on_message(DBusConnection *bus, DBusMessage *message,
                                    void *context) {
  jh_bluez_t *bluez = context;
  DBusMessageIter arguments, changed, value;
  const char *interface = "";
  (void)bus;
  if (!dbus_message_is_signal(message, PROPERTIES_IFACE, "PropertiesChanged") ||
      jb_string_size(&bluez->paths[TX]) == 0 ||
      !dbus_message_has_path(message, jb_string_data(&bluez->paths[TX])) ||
      !dbus_message_has_signature(message, "sa{sv}as") ||
      !dbus_message_iter_init(message, &arguments))
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
  dbus_message_iter_get_basic(&arguments, &interface);
  dbus_message_iter_next(&arguments);
  dbus_message_iter_recurse(&arguments, &changed);
  if (strcmp(interface, GATT_IFACE) == 0 &&
      find_property(changed, "Value", &value)) {
    notification_t notification;
    notification.size = (uint16_t)copy_bytes(value, notification.data,
                                             sizeof notification.data);
    const hal_status_t status =
        jb_vector_append(&bluez->queue, &notification, 1);
    if (status != HAL_OK)
      bluez->queued = status;
  }
  return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

/* Hand the messages libdbus holds to on_message. */
static void dispatch(jh_bluez_t *bluez) {
  while (remaining_ms(bluez) != 0 &&
         dbus_connection_get_dispatch_status(bluez->bus) ==
             DBUS_DISPATCH_DATA_REMAINS)
    (void)dbus_connection_dispatch(bluez->bus);
}

/* dbus_bus_add_match and dbus_bus_remove_match do not take a timeout. */
static DBusMessage *match_call(const char *rule, bool on) {
  DBusMessage *request = dbus_message_new_method_call(
      DBUS_SERVICE_DBUS, DBUS_PATH_DBUS, DBUS_INTERFACE_DBUS,
      on ? "AddMatch" : "RemoveMatch");
  if (request != NULL && !dbus_message_append_args(request, DBUS_TYPE_STRING,
                                                   &rule, DBUS_TYPE_INVALID)) {
    dbus_message_unref(request);
    return NULL;
  }
  return request;
}

/* Subscribe to the signals of TX, or end the subscription. A direct
 * connection of a test delivers every signal of its peer. */
static hal_status_t set_match(jh_bluez_t *bluez, bool on,
                              jb_string_t *message) {
  DBusError error;
  hal_status_t status = HAL_OK;
  if (bluez->peer || (!on && jb_string_size(&bluez->match) == 0))
    return HAL_OK;
  if (on) {
    status = assign(&bluez->match, "type='signal',sender='" BLUEZ
                                   "',interface='" PROPERTIES_IFACE
                                   "',member='PropertiesChanged',path='");
    jh_put(&bluez->match, &status, jb_string_data(&bluez->paths[TX]));
    jh_put(&bluez->match, &status, "'");
    if (status != HAL_OK)
      return status;
  }
  status =
      call(bluez, match_call(jb_string_data(&bluez->match), on), !on, &error);
  if (dbus_error_is_set(&error))
    status =
        explain(message, HAL_EIO, "cannot follow the notifications", &error);
  dbus_error_free(&error);
  if (!on || (status != HAL_OK && remaining_ms(bluez) != 0))
    jb_string_clear(&bluez->match);
  return status;
}

static hal_status_t notify(jh_bluez_t *bluez, bool start,
                           jb_string_t *message) {
  DBusError error;
  hal_status_t status =
      call(bluez,
           new_call(jb_string_data(&bluez->paths[TX]), GATT_IFACE,
                    start ? "StartNotify" : "StopNotify"),
           !start, &error);
  if (status == HAL_EIO)
    status = explain(message, status,
                     start ? "cannot start the notifications"
                           : "cannot stop the notifications",
                     &error);
  dbus_error_free(&error);
  return status;
}

/* Drop the layout of the link and its notifications, also those libdbus has
 * not handed over yet: on_message keeps none without the path of TX. */
static void forget_link(jh_bluez_t *bluez) {
  bool pending = false;
  jb_string_clear(&bluez->service);
  for (size_t i = 0; i < CHARACTERISTICS; ++i)
    jb_string_clear(&bluez->paths[i]);
  do {
    (void)dbus_connection_read_write(bluez->bus, 0);
    pending = dbus_connection_get_dispatch_status(bluez->bus) ==
              DBUS_DISPATCH_DATA_REMAINS;
    dispatch(bluez);
  } while (pending && remaining_ms(bluez) != 0);
  jb_vector_clear(&bluez->queue);
  bluez->queued = HAL_OK;
}

/* An object path of a call must not be empty: HAL_ESTATE for a path the
 * link has not found, as before a connection. */
static hal_status_t require_path(const jb_string_t *path,
                                 jb_string_t *message) {
  return jb_string_size(path) != 0
             ? HAL_OK
             : explain(message, HAL_ESTATE, "the device is not connected",
                       NULL);
}

static hal_status_t link_address(void *context, char out[JH_BLE_ADDRESS_SIZE],
                                 jb_string_t *message) {
  jh_bluez_t *bluez = context;
  DBusError error;
  DBusMessageIter value;
  const char *text = "";
  out[0] = '\0';
  if (require_path(&bluez->device, message) != HAL_OK)
    return HAL_ESTATE;
  DBusMessage *reply = get_property(bluez, jb_string_data(&bluez->device),
                                    DEVICE_IFACE, "Address", &value, &error);
  if (reply == NULL) {
    const hal_status_t status =
        dbus_error_is_set(&error)
            ? explain(message, HAL_EIO, "cannot read the address of the device",
                      &error)
            : HAL_ENOMEM;
    dbus_error_free(&error);
    return status;
  }
  if (dbus_message_iter_get_arg_type(&value) == DBUS_TYPE_STRING)
    dbus_message_iter_get_basic(&value, &text);
  for (size_t i = 0; i < JH_BLE_ADDRESS_SIZE - 1u && text[i] != '\0'; ++i) {
    out[i] = jh_ascii_is_lower(text[i]) ? (char)(text[i] - 'a' + 'A') : text[i];
    out[i + 1] = '\0';
  }
  dbus_message_unref(reply);
  return HAL_OK;
}

static hal_status_t link_connect(void *context, uint32_t timeout_ms,
                                 jb_string_t *message) {
  jh_bluez_t *bluez = context;
  begin_wait(bluez, timeout_ms);
  const bool by_name = bluez->address[0] == '\0';
  forget_link(bluez);
  jb_string_clear(&bluez->device);
  hal_status_t status = find_device(bluez, message);
  if (status == HAL_OK)
    status = connect_device(bluez, message);
  if (status == HAL_OK)
    status = await_services(bluez, message);
  if (status == HAL_OK) {
    /* A previous RemoveMatch sent without waiting precedes these replies. */
    dispatch(bluez);
    status = read_layout(bluez, message);
  }
  if (status == HAL_OK)
    status = set_match(bluez, true, message);
  if (status == HAL_OK)
    status = notify(bluez, true, message);
  /* A device found by its name stays the device of every later connection:
   * another one may carry the same name. */
  if (status == HAL_OK && by_name)
    status = link_address(bluez, bluez->address, message);
  status = check_deadline(bluez, status, message, "BLE connection timed out");
  if (status != HAL_OK) {
    /* A layout read in part must not look like a connection. */
    jb_string_t ignored = {0};
    if (by_name)
      bluez->address[0] = '\0';
    if (jb_string_init(&ignored, jb_heap_allocator()) == HAL_OK)
      (void)set_match(bluez, false, &ignored);
    jb_string_destroy(&ignored);
    forget_link(bluez);
  }
  bluez->timed = false;
  return status;
}

static hal_status_t link_read(void *context, jh_ble_value_t value,
                              uint8_t *data, size_t size, size_t *count,
                              jb_string_t *message) {
  jh_bluez_t *bluez = context;
  const size_t index = value == JH_BLE_VERSION ? VERSION : CAPABILITIES;
  *count = 0;
  if (require_path(&bluez->paths[index], message) != HAL_OK)
    return HAL_ESTATE;
  DBusMessage *request =
      new_call(jb_string_data(&bluez->paths[index]), GATT_IFACE, "ReadValue");
  DBusMessageIter arguments, options, reply_iter;
  DBusError error;
  if (request == NULL)
    return HAL_ENOMEM;
  dbus_message_iter_init_append(request, &arguments);
  if (!dbus_message_iter_open_container(&arguments, DBUS_TYPE_ARRAY, "{sv}",
                                        &options) ||
      !dbus_message_iter_close_container(&arguments, &options)) {
    dbus_message_unref(request);
    return HAL_ENOMEM;
  }
  DBusMessage *reply = send(bluez, request, &error);
  if (reply == NULL) {
    const hal_status_t status =
        dbus_error_is_set(&error)
            ? explain(message, HAL_EIO, "cannot read a characteristic", &error)
            : HAL_ENOMEM;
    dbus_error_free(&error);
    return status;
  }
  if (dbus_message_iter_init(reply, &reply_iter))
    *count = copy_bytes(reply_iter, data, size);
  dbus_message_unref(reply);
  return HAL_OK;
}

static bool put_write(DBusMessage *request, const uint8_t *data, size_t size,
                      bool command) {
  DBusMessageIter arguments, bytes, options, entry, value;
  const char *key = "type", *type = command ? "command" : "request";
  dbus_message_iter_init_append(request, &arguments);
  return dbus_message_iter_open_container(&arguments, DBUS_TYPE_ARRAY, "y",
                                          &bytes) &&
         dbus_message_iter_append_fixed_array(&bytes, DBUS_TYPE_BYTE, &data,
                                              (int)size) &&
         dbus_message_iter_close_container(&arguments, &bytes) &&
         dbus_message_iter_open_container(&arguments, DBUS_TYPE_ARRAY, "{sv}",
                                          &options) &&
         dbus_message_iter_open_container(&options, DBUS_TYPE_DICT_ENTRY, NULL,
                                          &entry) &&
         dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key) &&
         dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s",
                                          &value) &&
         dbus_message_iter_append_basic(&value, DBUS_TYPE_STRING, &type) &&
         dbus_message_iter_close_container(&entry, &value) &&
         dbus_message_iter_close_container(&options, &entry) &&
         dbus_message_iter_close_container(&arguments, &options);
}

static hal_status_t link_write(void *context, const uint8_t *data, size_t size,
                               bool command, jb_string_t *message) {
  jh_bluez_t *bluez = context;
  DBusError error;
  if (require_path(&bluez->paths[RX], message) != HAL_OK)
    return HAL_ESTATE;
  DBusMessage *request =
      new_call(jb_string_data(&bluez->paths[RX]), GATT_IFACE, "WriteValue");
  if (request == NULL)
    return HAL_ENOMEM;
  if (!put_write(request, data, size, command)) {
    dbus_message_unref(request);
    return HAL_ENOMEM;
  }
  DBusMessage *reply = send(bluez, request, &error);
  hal_status_t status = HAL_OK;
  if (reply != NULL)
    dbus_message_unref(reply);
  else
    status =
        dbus_error_is_set(&error)
            ? explain(message, HAL_EIO, "cannot write to the device", &error)
            : HAL_ENOMEM;
  dbus_error_free(&error);
  return status;
}

static hal_status_t link_take(void *context, uint32_t wait_ms, uint8_t *data,
                              size_t size, size_t *count,
                              jb_string_t *message) {
  jh_bluez_t *bluez = context;
  (void)message;
  dispatch(bluez);
  if (jb_vector_size(&bluez->queue) == 0) {
    (void)dbus_connection_read_write(bluez->bus, (int)wait_ms);
    dispatch(bluez);
  }
  if (bluez->queued != HAL_OK)
    return bluez->queued;
  if (jb_vector_size(&bluez->queue) == 0)
    return HAL_ETIMEOUT;
  const notification_t *first = jb_vector_const_at(&bluez->queue, 0);
  *count = first->size < size ? first->size : size;
  memcpy(data, first->data, *count);
  return jb_vector_erase(&bluez->queue, 0, 1);
}

typedef struct {
  const char *path; /* Of RX. */
  uint32_t mtu;     /* 0 for a BlueZ that shows none. */
} mtu_search_t;

static bool visit_mtu(void *context, const char *path, const char *interface,
                      DBusMessageIter props) {
  mtu_search_t *search = context;
  DBusMessageIter value;
  dbus_uint16_t mtu = 0;
  if (strcmp(interface, GATT_IFACE) != 0 || strcmp(path, search->path) != 0)
    return true;
  if (find_property(props, "MTU", &value) &&
      dbus_message_iter_get_arg_type(&value) == DBUS_TYPE_UINT16)
    dbus_message_iter_get_basic(&value, &mtu);
  search->mtu = mtu;
  return false;
}

static hal_status_t link_mtu(void *context, uint32_t *mtu,
                             jb_string_t *message) {
  jh_bluez_t *bluez = context;
  mtu_search_t search = {.path = jb_string_data(&bluez->paths[RX])};
  *mtu = 0;
  if (require_path(&bluez->paths[RX], message) != HAL_OK)
    return HAL_ESTATE;
  const hal_status_t status = scan(bluez, visit_mtu, &search, message);
  *mtu = search.mtu;
  return status;
}

static hal_status_t close_link(jh_bluez_t *bluez, jb_string_t *message) {
  DBusError error;
  hal_status_t status =
      call(bluez,
           new_call(jb_string_data(&bluez->device), DEVICE_IFACE, "Disconnect"),
           true, &error);
  if (status == HAL_EIO)
    status = explain(message, status, "cannot disconnect the device", &error);
  dbus_error_free(&error);
  bool connected = true;
  while (status == HAL_OK && connected && remaining_ms(bluez) != 0) {
    status = read_connected(bluez, &connected, message);
    if (status != HAL_OK || !connected)
      break;
    if (!wait_again(bluez, POLL_MS))
      status = explain(message, HAL_ETIMEOUT, "BLE disconnect timed out", NULL);
  }
  return status;
}

static hal_status_t link_disconnect(void *context, bool request,
                                    uint32_t timeout_ms, bool *was_connected,
                                    jb_string_t *message) {
  jh_bluez_t *bluez = context;
  begin_wait(bluez, timeout_ms);
  hal_status_t status = HAL_OK;
  *was_connected = false;
  if (request && jb_string_size(&bluez->device) != 0) {
    jb_string_t ignored = {0};
    if (timeout_ms != 0)
      status = read_connected(bluez, was_connected, message);
    if (jb_string_size(&bluez->paths[TX]) != 0 &&
        jb_string_init(&ignored, jb_heap_allocator()) == HAL_OK)
      (void)notify(bluez, false, &ignored);
    jb_string_destroy(&ignored);
    if (status == HAL_OK && (*was_connected || timeout_ms == 0))
      status = close_link(bluez, message);
  }
  (void)set_match(bluez, false, message);
  forget_link(bluez);
  if (request)
    status = check_deadline(bluez, status, message, "BLE disconnect timed out");
  bluez->timed = false;
  return status;
}

static uint32_t link_clock(void *context) {
  (void)context;
  return hal_millis();
}

static void link_sleep(void *context, uint32_t ms) {
  (void)context;
  hal_delay_ms(ms);
}

static hal_status_t init_strings(jh_bluez_t *bluez) {
  const jb_allocator_t *heap = jb_heap_allocator();
  jb_string_t *const strings[] = {&bluez->name, &bluez->device, &bluez->service,
                                  &bluez->match};
  hal_status_t status =
      jb_vector_init(&bluez->queue, sizeof(notification_t), heap);
  for (size_t i = 0; status == HAL_OK && i < COUNTOF(strings); ++i)
    status = jb_string_init(strings[i], heap);
  for (size_t i = 0; status == HAL_OK && i < CHARACTERISTICS; ++i)
    status = jb_string_init(&bluez->paths[i], heap);
  return status;
}

hal_status_t jh_bluez_open(const char *bus, const char *address,
                           const char *name, jh_bluez_t **out,
                           jb_string_t *message) {
  DBusError error;
  jh_bluez_t *bluez = calloc(1, sizeof *bluez);
  *out = bluez;
  if (bluez == NULL)
    return HAL_ENOMEM;
  hal_status_t status = init_strings(bluez);
  if (status == HAL_OK)
    status = assign(&bluez->name, name != NULL ? name : "");
  for (size_t i = 0;
       address != NULL && i < JH_BLE_ADDRESS_SIZE - 1u && address[i] != '\0';
       ++i)
    bluez->address[i] = jh_ascii_is_lower(address[i])
                            ? (char)(address[i] - 'a' + 'A')
                            : address[i];
  bluez->peer = bus != NULL;
  bluez->queued = HAL_OK;
  bluez->link =
      (jh_ble_link_t){link_connect,   link_read,  link_write,   link_take,
                      link_connected, link_mtu,   link_address, link_disconnect,
                      link_clock,     link_sleep, bluez};
  if (status != HAL_OK)
    return status;
  dbus_error_init(&error);
  bluez->bus = bus != NULL ? dbus_connection_open_private(bus, &error)
                           : dbus_bus_get_private(DBUS_BUS_SYSTEM, &error);
  if (bluez->bus == NULL) {
    status = explain(message, HAL_EIO,
                     "cannot reach the D-Bus system bus of BlueZ", &error);
    dbus_error_free(&error);
    return status;
  }
  dbus_connection_set_exit_on_disconnect(bluez->bus, FALSE);
  if (!dbus_connection_add_filter(bluez->bus, on_message, bluez, NULL))
    return HAL_ENOMEM;
  return HAL_OK;
}

const jh_ble_link_t *jh_bluez_link(jh_bluez_t *bluez) { return &bluez->link; }

void jh_bluez_close(jh_bluez_t *bluez) {
  if (bluez == NULL)
    return;
  if (bluez->bus != NULL) {
    dbus_connection_remove_filter(bluez->bus, on_message, bluez);
    dbus_connection_close(bluez->bus);
    dbus_connection_unref(bluez->bus);
  }
  for (size_t i = 0; i < CHARACTERISTICS; ++i)
    jb_string_destroy(&bluez->paths[i]);
  jb_string_destroy(&bluez->match);
  jb_string_destroy(&bluez->service);
  jb_string_destroy(&bluez->device);
  jb_string_destroy(&bluez->name);
  jb_vector_destroy(&bluez->queue);
  free(bluez);
}
