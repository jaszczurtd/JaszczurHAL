#ifndef JH_SERIAL_H
#define JH_SERIAL_H

/** @file jh_serial.h
 * Serial port records and USB identity matching of the VS Code runtime.
 * Records are the pyserial comports() fields that jb_serial_visit reports,
 * with the rules of vscode/linux/runtime/adapter.py and
 * vscode/windows/runtime/adapter.py on top; identity matching follows
 * vscode/runtime/serial_identity.py. Strings are UTF-8; an empty string
 * stands for Python's "" and None alike, as SerialPortRecord stores them. */
#include <jb/serial.h>
#include <jb/string.h>
#include <jb/vector.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  JH_SERIAL_HOST = 0, /**< The rules of the system jh runs on. */
  JH_SERIAL_LINUX,
  JH_SERIAL_WINDOWS
} jh_serial_platform_t;

/** One port: SerialPortRecord of vscode/runtime/platform_api.py. */
typedef struct {
  jb_string_t device, serial_number, manufacturer, product, interface, location,
      hwid, description, platform_identity;
  jb_vector_t aliases; /**< jb_string_t: /dev/serial/by-id link names. */
  uint16_t vid, pid;
  bool has_vid, has_pid;
  jh_serial_platform_t platform; /**< JH_SERIAL_LINUX or JH_SERIAL_WINDOWS. */
} jh_serial_record_t;

/** Where records come from. A NULL source, or zero members, select the host:
 * its platform, /dev, /sys and jb_serial_visit. Tests pass their own trees
 * and a visit that reports fixture ports. */
typedef struct {
  jh_serial_platform_t platform;
  const char *dev_root; /**< Linux /dev. */
  const char *sys_root; /**< Linux /sys. */
  hal_status_t (*visit)(jb_serial_port_fn visit, void *context);
} jh_serial_source_t;

/** The platform a source selects, never JH_SERIAL_HOST. */
jh_serial_platform_t jh_serial_platform(const jh_serial_source_t *source);
/** "linux" or "windows", the SerialPortRecord.platform text. */
const char *jh_serial_platform_name(jh_serial_platform_t platform);

/** Start an empty vector of jh_serial_record_t; release it with
 * jh_serial_records_destroy. */
hal_status_t jh_serial_records_init(jb_vector_t *records);
void jh_serial_records_destroy(jb_vector_t *records);

/** list_serial_ports() of the platform adapter, replacing the contents of
 * records (initialized by jh_serial_records_init). Linux lists the existing
 * /dev/ttyACM* and /dev/ttyUSB* entries and the targets of the
 * /dev/serial/by-id links named so, sorted by name, each with its by-id link
 * names, USB metadata of up to eight sysfs levels and the comports() fields of
 * the same device, whose empty fields that metadata fills. Windows lists the
 * COMn ports of comports() under their normalized names, sorted stably by
 * number, with the bus-reported product as product and platform identity and
 * no "Microsoft" manufacturer beside it.
 * Unlike Python, a symbolic link loop in /dev/serial/by-id is skipped and a
 * sysfs USB ID that is not a hexadecimal number from 0 through 0xFFFF in
 * ASCII counts as missing. */
hal_status_t jh_serial_list(const jh_serial_source_t *source,
                            jb_vector_t *records);

/** serial_fallback_candidates(), appended to out (jb_string_t): Linux the
 * /dev entries named ttyACM* and ttyUSB*, existing or not, sorted; Windows
 * the devices of records. */
hal_status_t jh_serial_fallback_candidates(const jh_serial_source_t *source,
                                           const jb_vector_t *records,
                                           jb_vector_t *out);

/** Whether device is a port the monitor lists: /dev/ttyACM* or /dev/ttyUSB*
 * below the Linux /dev, or COMn (optionally \\.\COMn) on Windows. */
bool jh_serial_is_candidate(const jh_serial_source_t *source,
                            const char *device);
/** resolve_serial_port(): Linux the real path of port when it is a tty
 * directly in /dev, otherwise port unchanged; Windows normalize_com_port(). */
hal_status_t jh_serial_resolve(const jh_serial_source_t *source,
                               const char *port, jb_string_t *out);
/** normalize_com_port(): strip, slashes as backslashes, and COMn for a COM
 * name with or without the \\.\ prefix, in any letter case. */
hal_status_t jh_serial_normalize_com(const char *port, jb_string_t *out);
/** The device jb_serial_open takes for the port pyserial opens, replacing
 * out: Windows normalize_com_port(), Linux port itself or, for a relative
 * port, the working directory, "/" and port, which the kernel resolves as it
 * resolves the relative path. Without a working directory, its error. */
hal_status_t jh_serial_open_name(const jh_serial_source_t *source,
                                 const char *port, jb_string_t *out);
/** serial_port_exists(): Linux whether the user-expanded path exists, Windows
 * whether records holds the port. */
hal_status_t jh_serial_exists(const jh_serial_source_t *source,
                              const jb_vector_t *records, const char *port,
                              bool *exists);
/** serial_port_record(): the index in records of the port, or SIZE_MAX. Linux
 * compares resolved paths and also accepts a by-id link name; Windows
 * compares normalized names without letter case. */
hal_status_t jh_serial_find(const jh_serial_source_t *source,
                            const jb_vector_t *records, const char *port,
                            size_t *index);

typedef enum {
  JH_IDENTITY_MANUFACTURER,
  JH_IDENTITY_PRODUCT,
  JH_IDENTITY_SERIAL_NUMBER,
  JH_IDENTITY_INTERFACE,
  JH_IDENTITY_LOCATION,
  JH_IDENTITY_VID,
  JH_IDENTITY_PID,
  JH_IDENTITY_BY_ID_HINT,
  JH_IDENTITY_FIELD_COUNT
} jh_identity_field_t;

/** SerialIdentityExpectation: configured fields are nonempty or has_*. */
typedef struct {
  jb_string_t manufacturer, product, serial_number, interface, location,
      by_id_hint;
  uint16_t vid, pid;
  bool has_vid, has_pid;
} jh_serial_expectation_t;

hal_status_t jh_serial_expectation_init(jh_serial_expectation_t *expected);
void jh_serial_expectation_destroy(jh_serial_expectation_t *expected);
/** SerialIdentityExpectation.from_config() of json.loads(text):
 * usbManufacturer, usbProduct, usbSerialNumber, usbInterface, usbLocation and
 * byIdHint as str(value).strip(), usbVid and usbPid as an integer, a boolean,
 * or a decimal or hexadecimal string. HAL_ETYPE means the text is not an
 * object; HAL_EINVAL an invalid ID, with the Python message in error. Unlike
 * Python, an ID string with non-ASCII digits is rejected, and so is JSON with
 * an unpaired surrogate escape. */
hal_status_t jh_serial_expectation_parse(const char *text, size_t length,
                                         jh_serial_expectation_t *expected,
                                         jb_string_t *error);
bool jh_serial_expectation_configured(const jh_serial_expectation_t *expected);

typedef enum {
  JH_IDENTITY_VERIFIED,
  JH_IDENTITY_MISMATCH,
  JH_IDENTITY_MISSING_METADATA,
  JH_IDENTITY_NOT_CONFIGURED
} jh_identity_status_t;

/** SerialIdentityMatch: fields in the order Python lists them. */
typedef struct {
  jh_identity_status_t status;
  unsigned score;
  uint8_t matched[JH_IDENTITY_FIELD_COUNT], missing[JH_IDENTITY_FIELD_COUNT],
      mismatched[JH_IDENTITY_FIELD_COUNT];
  size_t matched_count, missing_count, mismatched_count;
} jh_serial_match_t;

/** normalize_identity_text(): the alphanumeric characters of UTF-8 text,
 * lowercased one by one, appended to out after clearing it. HAL_EPROTO for
 * text that is not valid UTF-8. */
hal_status_t jh_identity_normalize(const char *text, size_t length,
                                   jb_string_t *out);
/** match_serial_identity(). */
hal_status_t jh_serial_match(const jh_serial_record_t *record,
                             const jh_serial_expectation_t *expected,
                             jh_serial_match_t *match);
/** port_matches_identity() of the monitor: a verified match when expected is
 * configured, otherwise whether any nonempty token of tokens (jb_string_t,
 * already passed through jh_identity_normalize, as the monitor does with
 * --identity-token) occurs in the normalized description, manufacturer,
 * product, interface and hwid joined by spaces. tokens and expected may be
 * NULL. */
hal_status_t jh_serial_matches_identity(const jh_serial_record_t *record,
                                        const jb_vector_t *tokens,
                                        const jh_serial_expectation_t *expected,
                                        bool *matches);
/** "verified", "mismatch", "missing-metadata" or "not-configured". */
const char *jh_identity_status_name(jh_identity_status_t status);
/** The Python field name, such as "serialNumber". */
const char *jh_identity_field_name(jh_identity_field_t field);
/** SerialIdentityMatch.reason(), replacing out. */
hal_status_t jh_serial_match_reason(const jh_serial_match_t *match,
                                    jb_string_t *out);

#ifdef __cplusplus
}
#endif

#endif
