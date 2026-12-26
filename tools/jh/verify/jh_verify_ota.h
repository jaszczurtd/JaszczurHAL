#ifndef JH_VERIFY_OTA_H
#define JH_VERIFY_OTA_H
/** @file jh_verify_ota.h
 * What the verifiers of the OTA fixtures share: a device that answers
 * one-byte commands on its serial port while the host updates it over the
 * network, with the OTA client of jh ota and with exchanges that depart from
 * the protocol on purpose. C11. */
#include "jh_failure.h"
#include "jh_ota_discovery.h"
#include "jh_ota_upload.h"
#include "jh_verify.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Room for the line that answers a challenge, with its NUL. */
#define JH_VERIFY_OTA_PROOF_SIZE 103u

/** The steps of an exchange. */
typedef enum {
  JH_VERIFY_OTA_SETUP, /**< Of the host; the device has seen nothing. */
  JH_VERIFY_OTA_INVITE,
  JH_VERIFY_OTA_PROVE,
  JH_VERIFY_OTA_CONNECT,
  JH_VERIFY_OTA_TRANSFER,
  JH_VERIFY_OTA_CONFIRM
} jh_verify_ota_step_t;

/** An upload that departs from the protocol where a member says so. */
typedef struct {
  /** The device, the password, the ports, the timeout and the callbacks. */
  jh_ota_upload_options_t options;
  const unsigned char *image;
  size_t length;
  size_t bytes;      /**< The host ends the stream after these; length sends
                      * the whole image and waits for its confirmation. */
  uint16_t command;  /**< 0 announces an application, 100 a file system. */
  uint32_t size;     /**< The announced size, or 0 for length. */
  const char *md5;   /**< The announced MD5, or NULL for that of image. */
  const char *proof; /**< The line sent in place of the AUTH2 proof, or NULL. */
  bool foreign;      /**< Another socket sends the proof. */
} jh_verify_ota_exchange_t;

/** How an exchange ended. */
typedef struct {
  jh_verify_ota_step_t step;            /**< The last one taken. */
  const char *operation;                /**< What failed; static. */
  size_t acknowledged;                  /**< Image bytes. */
  bool closed;                          /**< The device ended the TCP stream. */
  char proof[JH_VERIFY_OTA_PROOF_SIZE]; /**< The proof sent. */
} jh_verify_ota_outcome_t;

/** Take the steps of exchange until one fails: its status, with the step and
 * the reason in outcome, or HAL_OK. */
hal_status_t jh_verify_ota_exchange(const jh_verify_ota_exchange_t *exchange,
                                    jh_verify_ota_outcome_t *outcome);

/** The host side of an update: jh_ota_discover, jh_ota_upload,
 * jh_rp_package_ota and jh_verify_ota_exchange. Tests replace it. */
typedef struct {
  hal_status_t (*discover)(const jh_ota_discovery_options_t *options,
                           jb_vector_t *devices, const char **operation);
  hal_status_t (*upload)(const jh_ota_upload_options_t *options,
                         jh_ota_upload_result_t *result,
                         const char **operation);
  hal_status_t (*package)(const char *binary, const char *output,
                          const char *target, uint32_t program_offset,
                          uint32_t generation, const char *version,
                          jh_failure_t *failure);
  hal_status_t (*exchange)(const jh_verify_ota_exchange_t *exchange,
                           jh_verify_ota_outcome_t *outcome);
} jh_verify_ota_io_t;

extern const jh_verify_ota_io_t jh_verify_ota_host;

/** One of the two images a run moves the device between. */
typedef struct {
  const char *path; /**< The ESP application, or the RP container to write. */
  const char *signed_path;   /**< The signed RP container to write, or NULL. */
  const char *sha256;        /**< Of the ESP application, or NULL. */
  const unsigned char *data; /**< The bytes of the ESP application. */
  size_t size;
} jh_verify_ota_image_t;

/** What a fixture with OTA reads besides the port. */
struct jh_verify_ota_options {
  const jh_verify_ota_io_t *io;
  const char *target;    /**< Of --assembly. */
  const char *password;  /**< NULL with status_only. */
  const char *host;      /**< --host: where to look for the device, or NULL for
                          * the broadcast address of each interface. */
  uint16_t port;         /**< --ota-port, of the device and of the host. */
  uint32_t step_ms;      /**< --timeout-ms: the longest wait for one state. */
  bool status_only;      /**< --status-only. */
  bool coexistence;      /**< --coexistence. */
  uint32_t gspi_hz;      /**< --expected-gspi-hz. */
  uint32_t gspi_program; /**< --expected-gspi-program. */
  const char *binary;    /**< The RP application to package. */
  uint32_t program_offset;         /**< Of that application. */
  jh_verify_ota_image_t images[2]; /**< A and B. */
};

/** The value of #define JH_OTA_TEST_PASSWORD "..." in header, replacing out;
 * found is false without such a line or with another escape than \\ and \". */
hal_status_t jh_verify_ota_password(jb_json_span_t header, jb_string_t *out,
                                    bool *found);

/** The flash offset of the program in container, an unsigned OTA image of a
 * build for target. HAL_EPROTO for bytes that are none, HAL_ECONFIG for an
 * image of another target. */
hal_status_t jh_verify_ota_offset(jb_json_span_t container, const char *target,
                                  uint32_t *offset);

/** The boot modes of hal_ota that the runs tell apart. */
enum { JH_VERIFY_OTA_STABLE = 0, JH_VERIFY_OTA_TRIAL = 2 };

/** A run of an OTA verifier. A failure ends it, and the functions below then
 * do nothing, so a verifier is a plain sequence of steps. */
typedef struct {
  jh_verify_session_t *session;
  const jh_verify_ota_options_t *ota;
  jh_verify_result_t *result;
  void (*prompt)(const char *text); /**< Of the options, or NULL. */
  const jh_verify_keys_t *keys;     /**< Of the answer to S. */
  size_t required;          /**< The first names every answer to S has. */
  jh_verify_keyed_t status; /**< The last answer to S. */
  jh_verify_keyed_t line;   /**< The line being read. */
  hal_status_t error;       /**< Why no verdict is possible, or HAL_OK. */
  bool ended;               /**< A failure that the next steps build on. */
} jh_verify_ota_run_t;

hal_status_t jh_verify_ota_start(jh_verify_ota_run_t *run,
                                 jh_verify_session_t *session,
                                 const jh_verify_options_t *options,
                                 jh_verify_result_t *result,
                                 const jh_verify_keys_t *keys, size_t required);
/** Release run. The status of the fixture's run. */
hal_status_t jh_verify_ota_finish(jh_verify_ota_run_t *run);
bool jh_verify_ota_going(const jh_verify_ota_run_t *run);

/** Fail the report with text and end the run. The caller may append to the
 * message with run->error. */
void jh_verify_ota_end(jh_verify_ota_run_t *run, const char *text);
/** jh_verify_ota_end with the last status as a Python dict after text. */
void jh_verify_ota_end_status(jh_verify_ota_run_t *run, const char *text);
/** Append status and, for a failure, operation to the message. */
void jh_verify_ota_put_status(jh_verify_ota_run_t *run, hal_status_t status,
                              const char *operation);
/** Tell the person at the device how the run goes. */
void jh_verify_ota_show(const jh_verify_ota_run_t *run, const char *text);

/** The integer of field index of the last status. */
int64_t jh_verify_ota_value(const jh_verify_ota_run_t *run, size_t index);

/** Send the one-byte command, again every second, until a line with the first
 * required names of keys answers it, and put that line into answer. The port
 * is opened again when it fails. HAL_ETIMEOUT without an answer. */
hal_status_t jh_verify_ota_ask(jh_verify_ota_run_t *run, const char *command,
                               const jh_verify_keys_t *keys, size_t required,
                               uint32_t timeout_ms, jh_verify_keyed_t *answer);
/** jh_verify_ota_ask for step_ms: true with an answer; a silent device ends
 * the run. */
bool jh_verify_ota_query(jh_verify_ota_run_t *run, const char *command,
                         const jh_verify_keys_t *keys, size_t required,
                         jh_verify_keyed_t *answer);

/** Whether the last status is the one waited for. */
typedef bool (*jh_verify_ota_reached_t)(const jh_verify_ota_run_t *run,
                                        const void *context);
/** Ask for the status until reached takes it. After step_ms the run ends with
 * "the device did not reach <state>: <status>", or without a verdict when no
 * status came. */
void jh_verify_ota_wait(jh_verify_ota_run_t *run, const char *state,
                        jh_verify_ota_reached_t reached, const void *context);

/** Close the port while the device restarts and open it again pause_ms
 * later. */
void jh_verify_ota_reopen(jh_verify_ota_run_t *run, uint32_t pause_ms);

/** Discover devices: count those with hostname and the target of the run and
 * put the last of them into device. A failed discovery ends the run. */
void jh_verify_ota_discover(jh_verify_ota_run_t *run,
                            const jh_ota_discovery_options_t *query,
                            const char *hostname, size_t *count,
                            jh_ota_discovered_device_t *device);

/** Put a password the device must refuse into wrong, which this initializes:
 * wipe it with jh_ota_clear_password. false when the run is over. */
bool jh_verify_ota_wrong_password(jh_verify_ota_run_t *run, jb_string_t *wrong);

/** Whether to repeat an invitation that the device ignored: for 15 s from
 * started_ms, as it may still be busy with an earlier exchange. */
bool jh_verify_ota_retry(const jh_verify_ota_run_t *run, uint32_t started_ms);

/** jh_ota_upload of image to device with password, repeated while the device
 * ignores the invitation. With keep_signed the signed RP container goes to
 * image->signed_path. operation names what failed. */
hal_status_t jh_verify_ota_upload(jh_verify_ota_run_t *run,
                                  const jh_verify_ota_image_t *image,
                                  const jh_ota_discovered_device_t *device,
                                  const char *password, bool keep_signed,
                                  const char **operation);

#ifdef __cplusplus
}
#endif

#endif
