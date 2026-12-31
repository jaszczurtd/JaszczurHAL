#pragma once

#include "hal/core/hal_layout_check.h"

#include "hal/bluetooth/hal_ble.h"
#ifdef HAL_ENABLE_BLUETOOTH_CLASSIC
#include "hal/bluetooth/hal_bluetooth_classic.h"
#endif
#ifdef HAL_ENABLE_BLUETOOTH_HID_HOST
#include "hal/bluetooth/hal_bluetooth_hid_host.h"
#endif
#ifdef HAL_ENABLE_BLUETOOTH_A2DP_SINK
#include "hal/bluetooth/hal_bluetooth_a2dp_sink.h"
#endif
#ifdef HAL_ENABLE_BLUETOOTH_AVRCP_TARGET
#include "hal/bluetooth/hal_bluetooth_avrcp_target.h"
#endif
#ifdef HAL_ENABLE_BLUETOOTH_GAMEPAD
#include "hal/bluetooth/hal_gamepad.h"
#endif
#include "hal/gpio/hal_gpio.h"
#include "hal/network/hal_net.h"
#include "hal/system/hal_system.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#ifdef HAL_ENABLE_BLE
// ── BLE ──────────────────────────────────────────────────────────────────────
void hal_mock_ble_reset(void);
hal_status_t hal_mock_ble_inject_ready(const hal_ble_address_t *address);
hal_status_t hal_mock_ble_inject_connection(const hal_ble_address_t *peer);
hal_status_t hal_mock_ble_inject_disconnect(uint8_t reason);
uint16_t hal_mock_ble_native_connection(void);
hal_status_t hal_mock_ble_inject_delayed_disconnect(uint16_t native_connection,
                                                    uint8_t reason);
hal_status_t hal_mock_ble_inject_advertising_stopped(void);
hal_status_t hal_mock_ble_inject_scan_stopped(void);
hal_status_t hal_mock_ble_inject_mtu(uint16_t mtu);
hal_status_t hal_mock_ble_inject_failure(hal_status_t status);
hal_status_t hal_mock_ble_inject_advertising_report(
    const hal_ble_advertising_report_t *report);
void hal_mock_ble_set_service_status(hal_status_t status);
void hal_mock_ble_block_advertising_start(bool blocked);
bool hal_mock_ble_advertising_start_entered(void);
hal_status_t
hal_mock_ble_get_advertising(hal_ble_advertising_config_t *out_config,
                             bool *out_enabled);
hal_status_t hal_mock_ble_get_scan(hal_ble_scan_config_t *out_config,
                                   bool *out_enabled);
#ifdef HAL_ENABLE_BLE_STREAM
hal_status_t hal_mock_ble_inject_stream_subscription(bool subscribed);
hal_status_t hal_mock_ble_inject_stream_frame(const uint8_t *frame,
                                              size_t length);
hal_status_t hal_mock_ble_inject_stream_can_send(void);
void hal_mock_ble_set_stream_notify_status(hal_status_t status);
void hal_mock_ble_set_stream_discard_status(hal_status_t status);
void hal_mock_ble_set_stream_notifications_deferred(bool deferred);
void hal_mock_ble_set_stream_notification_in_progress(bool in_progress);
void hal_mock_ble_set_stream_publish_status(hal_status_t status);
void hal_mock_ble_set_stream_unpublish_status(hal_status_t status);
void hal_mock_ble_block_stream_publish(bool blocked);
bool hal_mock_ble_stream_publish_entered(void);
void hal_mock_ble_block_stream_unpublish(bool blocked);
bool hal_mock_ble_stream_unpublish_entered(void);
bool hal_mock_ble_stream_notification_pending(void);
hal_status_t hal_mock_ble_get_stream_frame(uint8_t *out_frame, size_t capacity,
                                           size_t *out_length);
size_t hal_mock_ble_stream_notify_count(void);
hal_status_t hal_mock_ble_get_stream_published(uint8_t *out_version,
                                               uint16_t *out_capabilities);
#endif
#endif

#ifdef HAL_ENABLE_BLUETOOTH_CLASSIC
// ── Bluetooth Classic ────────────────────────────────────────────────────
void hal_mock_bluetooth_classic_reset(void);
void hal_mock_bluetooth_classic_set_peer_restore_status(hal_status_t status);
uint32_t hal_mock_bluetooth_classic_peer_restore_calls(void);
/** @brief Return the number of SDP queries issued since the last mock reset. */
uint32_t hal_mock_bluetooth_classic_sdp_query_calls(void);
#ifdef __cplusplus
extern "C" {
#endif
void hal_mock_bluetooth_classic_runtime_full_reset(void);
#ifdef __cplusplus
}
#endif
hal_status_t hal_mock_bluetooth_classic_inject_ready(void);
hal_status_t hal_mock_bluetooth_classic_inject_scan_result(
    const hal_bluetooth_classic_scan_result_t *result);
hal_status_t hal_mock_bluetooth_classic_inject_pairing_request(
    const hal_bluetooth_classic_address_t *address,
    hal_bluetooth_classic_pairing_method_t method);
hal_status_t hal_mock_bluetooth_classic_inject_link_key(
    const hal_bluetooth_classic_address_t *address, const uint8_t link_key[16],
    uint8_t link_key_type);
hal_status_t hal_mock_bluetooth_classic_inject_error(hal_status_t status,
                                                     bool fatal);
#ifdef HAL_ENABLE_BLUETOOTH_HID_HOST
#ifdef __cplusplus
extern "C" {
#endif
void hal_mock_bluetooth_hid_runtime_full_reset(void);
#ifdef __cplusplus
}
#endif
hal_status_t hal_mock_bluetooth_hid_inject_connecting(
    const hal_bluetooth_classic_address_t *address);
hal_status_t hal_mock_bluetooth_hid_inject_connected(
    const hal_bluetooth_classic_address_t *address);
hal_status_t hal_mock_bluetooth_hid_inject_descriptor(const uint8_t *descriptor,
                                                      size_t length);
hal_status_t
hal_mock_bluetooth_hid_inject_report(const hal_bluetooth_hid_report_t *report);
hal_status_t hal_mock_bluetooth_hid_inject_disconnected(hal_status_t status);
#endif
#ifdef HAL_ENABLE_BLUETOOTH_A2DP_SINK
#ifdef __cplusplus
extern "C" {
#endif
void hal_mock_bluetooth_a2dp_runtime_full_reset(void);
#ifdef HAL_ENABLE_BLUETOOTH_AVRCP_TARGET
void hal_mock_bluetooth_avrcp_runtime_full_reset(void);
#endif
#ifdef __cplusplus
}
#endif
hal_status_t hal_mock_bluetooth_a2dp_inject_connected(
    const hal_bluetooth_classic_address_t *address);
hal_status_t hal_mock_bluetooth_a2dp_inject_format(
    const hal_bluetooth_a2dp_sbc_format_t *format);
hal_status_t hal_mock_bluetooth_a2dp_inject_started(void);
hal_status_t hal_mock_bluetooth_a2dp_inject_media(const uint8_t *data,
                                                  size_t length);
hal_status_t hal_mock_bluetooth_a2dp_inject_suspended(void);
hal_status_t hal_mock_bluetooth_a2dp_inject_stopped(void);
hal_status_t hal_mock_bluetooth_a2dp_inject_disconnected(hal_status_t status);
#ifdef HAL_ENABLE_BLUETOOTH_AVRCP_TARGET
hal_status_t hal_mock_bluetooth_avrcp_inject_connected(
    const hal_bluetooth_classic_address_t *address);
hal_status_t hal_mock_bluetooth_avrcp_inject_volume(uint8_t volume);
hal_status_t hal_mock_bluetooth_avrcp_inject_disconnected(void);
#endif
#endif
#endif

#ifdef HAL_ENABLE_BLUETOOTH_GAMEPAD
// ── Bluetooth gamepad ───────────────────────────────────────────────────────
void hal_mock_gamepad_reset(void);
void hal_mock_gamepad_runtime_full_reset(void);
hal_status_t hal_mock_gamepad_inject_ready(bool known_device);
hal_status_t hal_mock_gamepad_inject_pairing_request(void);
hal_status_t hal_mock_gamepad_inject_connect(void);
hal_status_t
hal_mock_gamepad_inject_snapshot(const hal_gamepad_snapshot_t *snapshot);
hal_status_t hal_mock_gamepad_inject_disconnect(void);
hal_status_t hal_mock_gamepad_inject_transport_error(hal_status_t status);
void hal_mock_gamepad_set_service_status(hal_status_t status);
/** Simulate the probe deciding a bond is ready to persist: calls the bond
 *  provider's store() (given to hal_gamepad_open_ex()), if any. Returns
 *  HAL_EUNSUPPORTED if no provider was given. */
hal_status_t hal_mock_gamepad_inject_bond_store(void);
uint32_t hal_mock_gamepad_bond_store_calls(void);
uint32_t hal_mock_gamepad_bond_erase_calls(void);
hal_status_t hal_mock_gamepad_last_bond_store_status(void);
#endif

// ── Secure random ────────────────────────────────────────────────────────────
// The host reports HAL_EUNSUPPORTED until a test enables the generator.
void hal_mock_secure_random_reset(void);
void hal_mock_secure_random_set_status(hal_status_t status);
void hal_mock_secure_random_set_seed(uint64_t seed);
void hal_mock_secure_random_set_force_zero(bool enabled);

// ── GPIO ─────────────────────────────────────────────────────────────────────
typedef enum {
  HAL_MOCK_GPIO_EVENT_SET_MODE = 0,
  HAL_MOCK_GPIO_EVENT_WRITE = 1,
} hal_mock_gpio_event_type_t;

typedef struct {
  hal_mock_gpio_event_type_t type;
  uint8_t pin;
  int value;
} hal_mock_gpio_event_t;

bool hal_mock_gpio_get_state(uint8_t pin);
/** @return Low-to-high writes of @p pin by hal_gpio_write() so far; 0 for an
 *          invalid pin. */
uint32_t hal_mock_gpio_rise_count(uint8_t pin);
bool hal_mock_gpio_is_output(uint8_t pin);
hal_gpio_mode_t hal_mock_gpio_get_mode(uint8_t pin);
void hal_mock_gpio_inject_level(uint8_t pin, bool high);
void hal_mock_gpio_trace_reset(void);
size_t hal_mock_gpio_trace_count(void);
bool hal_mock_gpio_trace_get(size_t index, hal_mock_gpio_event_t *out_event);
/** @brief Script successive levels returned by hal_gpio_read() for a pin. */
void hal_mock_gpio_push_read_sequence(uint8_t pin, const bool *levels,
                                      size_t len);
/** @brief Clear a scripted hal_gpio_read() sequence for a pin. */
void hal_mock_gpio_clear_read_sequence(uint8_t pin);
/** @brief Fire the interrupt callback registered for pin (via
 * hal_gpio_attach_interrupt). */
void hal_mock_gpio_fire_interrupt(uint8_t pin);
/** @brief Select the simulated caller core used by GPIO IRQ ownership tests. */
void hal_mock_gpio_set_current_core(uint8_t core);
/** @brief Return the simulated caller core used by the GPIO mock. */
uint8_t hal_mock_gpio_get_current_core(void);
/** @brief Return the GPIO IRQ priority set via hal_gpio_set_irq_priority(). */
hal_irq_priority_t hal_mock_gpio_get_irq_priority(void);
/* NOTE on the "write-before-mode" antipattern: the mock faithfully models
 * RP2040 (hal_gpio_set_mode(OUTPUT) clobbers the output latch to 0, like
 * gpio_init()). To guard a driver against it, assert the *driven level* after a
 * drive-high, e.g. drive a pin HIGH then
 * TEST_ASSERT_TRUE(hal_mock_gpio_get_state(pin)) - with the buggy
 * write-then-mode order the level reads LOW. */

// ── Sync / critical section ──────────────────────────────────────────────────
/** @brief Current critical-section nesting depth (0 = not in a section). */
uint32_t hal_mock_critical_depth(void);
/** @brief Number of critical-section entries since the last reset. */
uint32_t hal_mock_critical_enter_count(void);
/** @brief Model of the "interrupts enabled" state; false while masked by a
 *         critical section. Pure test introspection - no real interrupts. */
bool hal_mock_irq_enabled(void);
/** @brief Reset critical-section depth/interrupt model to defaults (depth 0,
 *         interrupts enabled). Call in setUp() for test isolation. */
void hal_mock_critical_section_reset(void);
void hal_mock_mutex_stats_reset(void);
uint32_t hal_mock_mutex_lock_count(void);
uint32_t hal_mock_mutex_unlock_count(void);
uint32_t hal_mock_mutex_max_depth(void);
/** @brief Make the next non-asserting internal mutex allocation fail. */
#ifdef __cplusplus
extern "C" {
#endif
void hal_mock_mutex_fail_next_create(bool fail);
#ifdef __cplusplus
}
#endif

// ── PWM ──────────────────────────────────────────────────────────────────────
uint32_t hal_mock_pwm_get_value(uint8_t pin);
uint8_t hal_mock_pwm_get_resolution(void);

// ── PWM freq-controlled channels ─────────────────────────────────────────────
#ifdef HAL_ENABLE_PWM_FREQ
#include "hal/gpio/hal_pwm_freq.h"
int hal_mock_pwm_freq_get_value(hal_pwm_freq_channel_t ch);
uint32_t hal_mock_pwm_freq_get_frequency(hal_pwm_freq_channel_t ch);
uint8_t hal_mock_pwm_freq_get_pin(hal_pwm_freq_channel_t ch);
bool hal_mock_pwm_freq_is_running(hal_pwm_freq_channel_t ch);
/** Make the next valid hal_pwm_freq_set_frequency() call return @p status
 *  without changing the channel; HAL_OK cancels a pending failure. */
void hal_mock_pwm_freq_fail_next_set_frequency(hal_status_t status);

#endif

// ── DMA PWM-audio ───────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_DMA_PWM_AUDIO
#include "hal/audio/hal_dma_pwm_audio.h"
void hal_mock_dma_pwm_audio_complete(hal_dma_pwm_audio_t audio,
                                     uint8_t buffer_index);

/**
 * @brief Find the active mock DMA PWM-audio channel for one PWM pin.
 * @param pwm_pin PWM output pin configured for the channel.
 * @return Channel handle, or NULL when no matching channel is active.
 */
hal_dma_pwm_audio_t hal_mock_dma_pwm_audio_find_by_pin(uint8_t pwm_pin);

/**
 * @brief Control one-shot failure injection for DMA PWM-audio creation.
 * @param fail true to fail the next create operation; false to clear it.
 */
void hal_mock_dma_pwm_audio_fail_next_create(bool fail);

/**
 * @brief Control one-shot failure injection for DMA PWM-audio pause.
 * @param fail true to fail the next pause operation; false to clear it.
 */
void hal_mock_dma_pwm_audio_fail_next_pause(bool fail);

/**
 * @brief Control one-shot failure injection for DMA PWM-audio resume.
 * @param fail true to fail the next resume operation; false to clear it.
 */
void hal_mock_dma_pwm_audio_fail_next_resume(bool fail);
uint32_t hal_mock_dma_pwm_audio_completion_count(hal_dma_pwm_audio_t audio);
uint8_t hal_mock_dma_pwm_audio_get_pin(hal_dma_pwm_audio_t audio);
uint16_t hal_mock_dma_pwm_audio_get_idle_value(hal_dma_pwm_audio_t audio);
#endif

// ── DAC ──────────────────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_DAC
uint16_t hal_mock_dac_get(uint8_t channel);
bool hal_mock_dac_is_initialized(uint8_t channel);
void hal_mock_dac_reset(void);
#endif

// ── PCNT (pulse counter) ─────────────────────────────────────────────────────
#ifdef HAL_ENABLE_PCNT
#include "hal/analog/hal_pcnt.h"
void hal_mock_pcnt_inject(uint8_t channel, uint32_t pulses);
hal_pcnt_edge_t hal_mock_pcnt_get_edge(uint8_t channel);
uint8_t hal_mock_pcnt_get_pin(uint8_t channel);
void hal_mock_pcnt_reset(void);
#endif

// ── Timer
// ─────────────────────────────────────────────────────────────────────
void hal_mock_timer_advance_us(uint64_t us);
uint64_t hal_mock_timer_get_us(void);
void hal_mock_timer_reset(void);

// ── System ───────────────────────────────────────────────────────────────────
void hal_mock_set_millis(uint32_t ms);
void hal_mock_advance_millis(uint32_t ms);
void hal_mock_set_micros(uint32_t us);
void hal_mock_advance_micros(uint32_t us);
/** @brief Advance hal_micros() by @p step_us after every read, so polling
 *         loops with a timeout run out of time; 0 freezes the clock again. */
void hal_mock_set_micros_step(uint32_t step_us);
void hal_mock_set_micros64(uint64_t us);
void hal_mock_advance_micros64(uint64_t us);
bool hal_mock_watchdog_was_fed(void);
void hal_mock_watchdog_reset_flag(void);
void hal_mock_set_caused_reboot(bool val);
void hal_mock_set_free_heap(uint32_t bytes);
/** @brief Inject a chip temperature value returned by hal_read_chip_temp().
 * Default: 25.0 °C. */
void hal_mock_set_chip_temp(float celsius);
/** @brief Return true if hal_enter_bootloader() has been called in the mock
 * backend. */
bool hal_mock_bootloader_was_requested(void);
/** @brief Clear the mock bootloader request flag. */
void hal_mock_bootloader_reset_flag(void);
/**
 * @brief Set the serial number hal_get_device_serial_ex() returns.
 * @param serial Bytes in reporting order; ignored when NULL.
 * @param len 1..HAL_DEVICE_SERIAL_MAX_BYTES; other lengths are ignored.
 */
void hal_mock_set_device_serial(const uint8_t *serial, size_t len);
/** @brief Return true once hal_system_reset() has been called. */
bool hal_mock_system_reset_was_requested(void);
/** @brief Clear the flag hal_system_reset() sets. */
void hal_mock_system_reset_clear(void);
/** @brief Override the 8-byte UID returned by hal_get_device_uid(). */
void hal_mock_set_device_uid(const uint8_t uid[8]);
/** @brief Restore the default deterministic mock UID. */
void hal_mock_reset_device_uid(void);
/** @brief Force the return value of hal_in_isr() in the mock backend.
 *
 * Lets unit tests exercise ISR-only code paths (e.g. the deferred
 * debug ring used by hal_deb/hal_derr/hal_derr_limited). Defaults
 * to false; remains stable until changed. */
void hal_mock_set_in_isr(bool in_isr);

// ── Fault / crash diagnostics ───────────────────────────────────────────────
/** @brief Override the value returned by hal_get_reset_reason(). */
void hal_mock_set_reset_reason(hal_reset_reason_t reason);
/** @brief Stage a fault snapshot to be returned by hal_get_last_fault().
 *         Pass NULL to mark "no fault available". */
void hal_mock_set_last_fault(const hal_fault_info_t *info);
/** @brief Override the value returned by hal_last_boot_was_brownout(). */
void hal_mock_set_brownout_suspected(bool val);
/** @brief Return true if hal_alive_mark() has been called. */
bool hal_mock_alive_was_marked(void);
/** @brief Clear the alive-marked flag captured by the mock. */
void hal_mock_alive_reset_flag(void);
/** @brief Return true if hal_fault_subsystem_init() has been called. */
bool hal_mock_fault_subsystem_was_inited(void);
/** @brief Return true if hal_stack_guard_init() has armed the guard. */
bool hal_mock_stack_guard_is_armed(void);
/** @brief Reset all fault-diagnostic mock state to defaults. */
void hal_mock_fault_diagnostics_reset(void);

// ── Serial / Debug
// ────────────────────────────────────────────────────────────
const char *hal_mock_serial_last_line(void);
const char *hal_mock_deb_last_line(void);
void hal_mock_serial_reset(void);
/** @brief Limit bytes accepted by one buffered-output poll; zero simulates
 * a stalled receiver. SIZE_MAX restores unlimited writes. Reset also restores
 * that default. Does not affect the legacy synchronous transport. */
void hal_mock_serial_set_tx_limit(size_t limit);
/** @brief Call @p hook with @p user at the start of each synchronous serial
 * write, while the caller holds the serial TX lock. NULL removes the hook;
 * hal_mock_serial_reset() removes it too. Lets tests hold that lock. */
void hal_mock_serial_set_write_hook(void (*hook)(void *user), void *user);
void hal_mock_serial_inject_rx(const char *data, int len);

// ── USB CDC ─────────────────────────────────────────────────────────────────
void hal_mock_usb_reset(void);
void hal_mock_usb_set_connected(bool connected);
void hal_mock_usb_inject_rx(const uint8_t *data, size_t length);
const uint8_t *hal_mock_usb_tx_data(void);
size_t hal_mock_usb_tx_size(void);
bool hal_mock_usb_reset_requested(void);

// ── ISR-deferred debug ring (test introspection) ─────────────────────────────
/** @brief Number of records currently pending in the ISR ring. */
size_t hal_mock_debug_isr_used_slots(void);
/** @brief Total slot capacity of the active ISR ring (effective = cap-1). */
size_t hal_mock_debug_isr_capacity(void);
/** @brief Number of records dropped due to overflow since last drain. */
uint32_t hal_mock_debug_isr_dropped(void);
/** @brief Reset the ISR ring (head/tail/dropped) without draining records. */
void hal_mock_debug_isr_reset(void);
/** @brief Swap the ring buffer for a smaller test-owned slot array.
 *
 * Pass slots == NULL (and any cap) to restore the built-in default ring.
 * The caller retains ownership of the slot array; it must outlive any
 * subsequent debug log activity. The ring is reset by this call.
 * @param cap Number of slots; must be >= 2. */
void hal_mock_debug_isr_set_test_capacity(size_t cap);
/** @brief Restore the built-in default ISR ring. */
void hal_mock_debug_isr_restore_default_ring(void);
// ── CAN ──────────────────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_CAN
#include "hal/can/hal_can.h"
void hal_mock_can_inject(hal_can_t h, uint32_t id, uint8_t len,
                         const uint8_t *data);
/** @brief Oldest frame the channel sent, as a classic id/len/data triple.
 *  @return HAL_OK, HAL_EINVAL for a NULL output or a handle the mock does
 *          not serve, or HAL_EAGAIN when nothing was sent. */
hal_status_t hal_mock_can_get_sent(hal_can_t h, uint32_t *id, uint8_t *len,
                                   uint8_t *data);
void hal_mock_can_inject_frame(hal_can_t h, const hal_can_frame_t *frame);
/** @brief Oldest frame the channel sent; statuses as hal_mock_can_get_sent().
 */
hal_status_t hal_mock_can_get_sent_frame(hal_can_t h, hal_can_frame_t *frame);
void hal_mock_can_reset(hal_can_t h);
void hal_mock_can_set_state(hal_can_t h, hal_can_state_t state);
void hal_mock_can_set_error_counters(hal_can_t h, uint8_t tx, uint8_t rx);
/** @brief Make the next @p count calls to hal_can_create() fail, as when the
 *         controller does not answer; 0 restores normal creation. */
void hal_mock_can_fail_creates(unsigned count);

/**
 * @brief Make CAN handles created from now on behave like the native FDCAN
 *        backend: queued from simulated interrupts (received frames and send
 *        outcomes pass through the facade queues) and with the filters of
 *        hal_can_add_filter(). Off by default, which keeps the synchronous,
 *        classic-filter behaviour of the SPI controllers.
 */
void hal_mock_can_set_queued(bool queued);

/**
 * @brief Make the next @p count queued sends (hal_can_send_frame_ex()) of a
 *        queued channel end with HAL_CAN_TX_FAILED, like failed one-shot
 *        attempts.
 */
void hal_mock_can_fail_sends(hal_can_t h, unsigned count);

/**
 * @brief Report one message RAM access failure of the controller, counted in
 *        hal_can_status_t::ram_access_failures like on the native FDCAN
 *        backend (by the simulated interrupt on a queued channel).
 */
void hal_mock_can_report_ram_access_failure(hal_can_t h);

#endif

// ── ADC ──────────────────────────────────────────────────────────────────────
uint8_t hal_mock_adc_get_resolution(void);
void hal_mock_adc_inject(uint8_t pin, int value);

// ── ADC scan ─────────────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_ADC_SCAN
/** Hand the running scan one finished block: frames must equal the configured
 * block size; the block lands in the next caller buffer, the completion hook
 * runs and the sequence advances, as the DMA ring would do. */
hal_status_t hal_mock_adc_scan_complete(const uint16_t *samples,
                                        uint32_t frames);
#endif

// ── SoftwareSerial (swserial)
// ─────────────────────────────────────────────────
#ifdef HAL_ENABLE_SWSERIAL
#include "hal/serial/hal_swserial.h"
/** @brief Inject bytes into the mock software-serial RX buffer. */
void hal_mock_swserial_push(hal_swserial_t h, const uint8_t *data, int len);
/** @brief Reset RX buffer and last-write capture. */
void hal_mock_swserial_reset(hal_swserial_t h);
/** @brief Return the last string written via hal_swserial_write/println. */
const char *hal_mock_swserial_last_write(hal_swserial_t h);
#endif

// ── Hardware UART
// ─────────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_UART
#include "hal/serial/hal_uart.h"
/** @brief Inject bytes into the mock hardware-UART RX buffer. */
void hal_mock_uart_push(hal_uart_t h, const uint8_t *data, int len);
/** @brief Reset RX buffer and last-write capture. */
void hal_mock_uart_reset(hal_uart_t h);
/** @brief Return the last string written via hal_uart_write/println. */
const char *hal_mock_uart_last_write(hal_uart_t h);
/**
 * @brief Let @p bytes of the modelled transmit queue leave.
 *
 * hal_uart_try_write_ex() fills the queue (HAL_UART_TX_BUFFER_SIZE bytes)
 * and nothing empties it but this call, so tests decide when it is full.
 */
void hal_mock_uart_drain_tx(hal_uart_t h, size_t bytes);
/** @brief Return the current RX pin stored in the handle. */
uint8_t hal_mock_uart_get_rx_pin(hal_uart_t h);
/** @brief Return the current TX pin stored in the handle. */
uint8_t hal_mock_uart_get_tx_pin(hal_uart_t h);

/** @brief TX observer callback signature for mock UART scripting. */
typedef void (*hal_mock_uart_write_cb_t)(hal_uart_t h, const char *text,
                                         void *user);
/** @brief Install a callback fired after every write/println; pass NULL to
 * clear. */
void hal_mock_uart_set_write_callback(hal_uart_t h, hal_mock_uart_write_cb_t cb,
                                      void *user);

/**
 * @brief Override the status returned by the next mock UART begin operation.
 * @param h Mock UART handle. A NULL handle is ignored.
 * @param status One-shot result; HAL_OK clears any pending failure.
 * @note The override is consumed by the next hal_uart_begin() call.
 */
void hal_mock_uart_set_next_begin_status(hal_uart_t h, hal_status_t status);

/**
 * @brief Override the status returned by the next mock UART write operation.
 * @param h Mock UART handle. A NULL handle is ignored.
 * @param status One-shot result; HAL_OK clears any pending failure.
 * @note The override is consumed by the next hal_uart_write_ex()
 *         call.
 */
void hal_mock_uart_set_next_write_status(hal_uart_t h, hal_status_t status);

/**
 * @brief Override the status returned by the next mock UART flush operation.
 * @param h Mock UART handle. A NULL handle is ignored.
 * @param status One-shot result; HAL_OK clears any pending failure.
 * @note The override is consumed by the next hal_uart_flush() call.
 */
void hal_mock_uart_set_next_flush_status(hal_uart_t h, hal_status_t status);
#endif

// ── SPI
// ───────────────────────────────────────────────────────────────────────
bool hal_mock_spi_is_initialized(void);
uint8_t hal_mock_spi_get_bus(void);
uint8_t hal_mock_spi_get_rx_pin(void);
uint8_t hal_mock_spi_get_tx_pin(void);
uint8_t hal_mock_spi_get_sck_pin(void);
int hal_mock_spi_get_lock_depth(uint8_t bus);
bool hal_mock_spi_transaction_active(uint8_t bus);
uint32_t hal_mock_spi_get_clock_hz(uint8_t bus);
uint8_t hal_mock_spi_get_bit_order(uint8_t bus);
uint8_t hal_mock_spi_get_data_mode(uint8_t bus);
uint32_t hal_mock_spi_get_transfer_count(uint8_t bus);
uint32_t hal_mock_spi_get_dma_write_count(uint8_t bus);
void hal_mock_spi_fail_next_begin(uint8_t bus, bool fail);
void hal_mock_spi_fail_next_end(uint8_t bus, bool fail);
void hal_mock_spi_fail_next_write(uint8_t bus, bool fail);
void hal_mock_spi_fail_next_dma_write(uint8_t bus, bool fail);
void hal_mock_spi_push_rx(uint8_t bus, const uint8_t *data, size_t len);
size_t hal_mock_spi_get_tx(uint8_t bus, uint8_t *out, size_t max_len);
void hal_mock_spi_reset(void);

/** @brief A simulated SPI peripheral answering on the mock bus. */
typedef struct {
  /** Chip select went low: a new instruction starts. */
  void (*select)(void *user);
  /** One byte on the wire: @p mosi from the host, the result goes back. */
  uint8_t (*exchange)(void *user, uint8_t mosi);
  /** Chip select went high: the instruction ends. */
  void (*deselect)(void *user);
} hal_mock_spi_device_t;

/**
 * @brief Let a simulated peripheral answer on @p bus instead of the scripted
 *        bytes of hal_mock_spi_push_rx().
 *
 * The device sees the bytes sent while @p cs_pin is low; an instruction starts
 * with the first such byte and ends at hal_spi_end_transaction() or when the
 * pin went high before the next byte, as a driver that toggles chip select
 * inside one transaction does. Bytes sent with the pin high read 0xFF and do
 * not reach it. hal_mock_spi_reset()
 * detaches it.
 * @param bus SPI bus.
 * @param cs_pin GPIO the driver uses as chip select (active low).
 * @param device Callbacks; NULL detaches.
 * @param user Passed to every callback.
 */
void hal_mock_spi_attach_device(uint8_t bus, uint8_t cs_pin,
                                const hal_mock_spi_device_t *device,
                                void *user);

// ── LoRa radio
// ──────────────────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_LORA
#include "hal/radio/hal_lora_radio.h"

typedef enum {
  HAL_MOCK_LORA_CONFIGURE = 0,
  HAL_MOCK_LORA_TRANSMIT,
  HAL_MOCK_LORA_RECEIVE_START,
  HAL_MOCK_LORA_RECEIVE_POLL,
  HAL_MOCK_LORA_GET_INSTANT_RSSI,
  HAL_MOCK_LORA_CAD_START,
  HAL_MOCK_LORA_CAD_POLL,
  HAL_MOCK_LORA_CALIBRATE,
  HAL_MOCK_LORA_CANCEL,
  HAL_MOCK_LORA_SLEEP,
  HAL_MOCK_LORA_STANDBY,
} hal_mock_lora_operation_t;

/** @brief Fail the next radio initialization; HAL_OK restores success. */
void hal_mock_lora_set_next_initialize_status(hal_status_t status);
/** @brief Set one per-handle provider result consumed by the next operation. */
hal_status_t hal_mock_lora_set_next_status(hal_lora_radio_t radio,
                                           hal_mock_lora_operation_t operation,
                                           hal_status_t status);
/** @brief Queue one packet and its metadata for the selected virtual radio. */
hal_status_t hal_mock_lora_inject_receive(hal_lora_radio_t radio,
                                          const uint8_t *data, size_t length,
                                          const hal_lora_packet_info_t *info);
/** @brief Set the value returned by the next instantaneous RSSI reads. */
hal_status_t hal_mock_lora_set_instant_rssi(hal_lora_radio_t radio,
                                            int16_t rssi_dbm);
/** @brief Complete the next CAD poll with a detected or clear result. */
hal_status_t hal_mock_lora_inject_channel_activity(hal_lora_radio_t radio,
                                                   bool detected);
/** @brief Copy the most recent packet passed to blocking transmit. */
hal_status_t hal_mock_lora_get_last_transmit(hal_lora_radio_t radio,
                                             uint8_t *buffer,
                                             size_t buffer_size,
                                             size_t *out_length);
/** @brief Route successful transmissions between two virtual radios. */
hal_status_t hal_mock_lora_connect(hal_lora_radio_t first,
                                   hal_lora_radio_t second);
/** @brief Drop the next successful over-the-air deliveries from one radio. */
hal_status_t hal_mock_lora_drop_next_transmits(hal_lora_radio_t radio,
                                               uint8_t count);
/** @brief Reset global mock injection state when no radio handles are active.
 */
void hal_mock_lora_reset(void);
#endif

// ── OneWire
// ───────────────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_ONEWIRE
#include "hal/onewire/hal_onewire.h"
/** @brief Force presence response returned by hal_onewire_reset(). */
void hal_mock_onewire_set_presence(hal_onewire_t h, bool present);
/** @brief Inject byte stream consumed by hal_onewire_read/read_bytes/read_bit.
 */
void hal_mock_onewire_inject_read(hal_onewire_t h, const uint8_t *data,
                                  int len);
/** @brief Clear queued ROMs used by hal_onewire_search(). */
void hal_mock_onewire_reset_search_roms(hal_onewire_t h);
/** @brief Append ROM to the search queue. Returns false when queue is full. */
bool hal_mock_onewire_push_search_rom(hal_onewire_t h, const uint8_t rom[8]);
/** @brief Return the latest byte written via hal_onewire_write/write_bytes. */
uint8_t hal_mock_onewire_get_last_write(hal_onewire_t h);
/** @brief Return the latest bit written via hal_onewire_write_bit(). */
uint8_t hal_mock_onewire_get_last_write_bit(hal_onewire_t h);
/** @brief Return true and copy ROM selected by hal_onewire_select(). */
bool hal_mock_onewire_get_last_selected_rom(hal_onewire_t h,
                                            uint8_t out_rom[8]);
/** @brief Return number of hal_onewire_reset() calls. */
uint32_t hal_mock_onewire_get_reset_count(hal_onewire_t h);
/** @brief Return number of hal_onewire_skip() calls. */
uint32_t hal_mock_onewire_get_skip_count(hal_onewire_t h);
/** @brief Return number of hal_onewire_depower() calls. */
uint32_t hal_mock_onewire_get_depower_count(hal_onewire_t h);
/** @brief Return maximal lock depth observed for this handle. */
int hal_mock_onewire_get_max_lock_depth(hal_onewire_t h);
#endif

// ── RGB LED
// ───────────────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_RGB_LED
#include "hal/gpio/hal_rgb_led.h"
bool hal_mock_rgb_led_is_initialized(void);
hal_rgb_led_color_t hal_mock_rgb_led_get_color(void);
uint8_t hal_mock_rgb_led_get_brightness(void);
hal_rgb_led_pixel_type_t hal_mock_rgb_led_get_pixel_type(void);
uint8_t hal_mock_rgb_led_get_pin(void);
uint8_t hal_mock_rgb_led_get_num_pixels(void);
void hal_mock_rgb_led_reset(void);
void hal_mock_rgb_led_fail_next_init(bool fail);
void hal_mock_rgb_led_fail_next_write(bool fail);
#endif

// ── Display
// ───────────────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_DISPLAY
#include "hal/display/hal_display.h"
/** @brief Reset all mock display state to defaults. */
void hal_mock_display_reset(void);
/** @brief Make the next mock display flush fail as a backend I/O error. */
void hal_mock_display_fail_next_io(void);
/** @brief Return the last string passed to hal_display_print(). */
const char *hal_mock_display_last_print(void);
/** @brief Return the last string passed to hal_display_println(). */
const char *hal_mock_display_last_println(void);
/** @brief Return the current font set via hal_display_set_font(). */
hal_font_id_t hal_mock_display_get_font(void);
/** @brief Return the current text colour set via hal_display_set_text_color().
 */
uint16_t hal_mock_display_get_text_color(void);
/** @brief Return the current text size set via hal_display_set_text_size(). */
uint8_t hal_mock_display_get_text_size(void);
/** @brief Read the current cursor position. */
void hal_mock_display_get_cursor(int *x, int *y);
/** @brief Read parameters of the last hal_display_fill_rect() call. */
void hal_mock_display_get_last_fill_rect(int *x, int *y, int *w, int *h,
                                         uint16_t *color);
/** @brief Read parameters of the last hal_display_draw_rgb_bitmap() call. */
void hal_mock_display_get_last_bitmap(int *x, int *y, uint16_t **data, int *w,
                                      int *h);
/** @brief Return true when the mock display has an open write stream. */
bool hal_mock_display_stream_active(void);
/** @brief Read parameters of the last hal_display_begin_write() call. */
void hal_mock_display_get_last_stream_window(int *x, int *y, int *w, int *h);
/** @brief Return total pixels written through hal_display_write_pixels_fast().
 */
size_t hal_mock_display_get_stream_fast_pixels(void);
/** @brief Return total bytes written through hal_display_write_pixels_be(). */
size_t hal_mock_display_get_stream_be_bytes(void);
/** @brief Return total bytes written through hal_display_write_pixels_dma(). */
size_t hal_mock_display_get_stream_dma_bytes(void);
#endif

// ── WiFi ─────────────────────────────────────────────────────────────────────
#include "hal/network/hal_wifi.h"
/** @brief Reset all mock WiFi state to defaults. */
void hal_mock_wifi_reset(void);
/** @brief Inject the connected flag returned by hal_wifi_is_connected(). */
void hal_mock_wifi_set_connected(bool connected);
/** @brief Inject the status value returned by hal_wifi_status(). */
void hal_mock_wifi_set_status(int status);
/** @brief Inject RSSI value returned by hal_wifi_rssi(). */
void hal_mock_wifi_set_rssi(int32_t rssi);
/** @brief Inject the local IP string returned by hal_wifi_get_local_ip(). */
void hal_mock_wifi_set_local_ip(const char *ip);
/** @brief Inject the DNS IP string returned by hal_wifi_get_dns_ip(). */
void hal_mock_wifi_set_dns_ip(const char *ip);
/** @brief Inject the MAC string returned by hal_wifi_get_mac(). */
void hal_mock_wifi_set_mac(const char *mac);
/** @brief Inject the ping result returned by hal_wifi_ping(). */
void hal_mock_wifi_set_ping_result(int result);
/** @brief Return the hostname set by hal_wifi_set_hostname(). */
const char *hal_mock_wifi_get_hostname(void);
/** @brief Return the timeout set by hal_wifi_set_timeout_ms(). */
uint32_t hal_mock_wifi_get_timeout_ms(void);
/** @brief Inject one WiFi scan result returned by hal_wifi_get_scan_result().
 */
bool hal_mock_wifi_set_scan_result(size_t index, const char *ssid,
                                   hal_wifi_encryption_t encryption,
                                   const uint8_t bssid[HAL_WIFI_BSSID_LEN],
                                   int32_t channel, int32_t rssi);
/** @brief Reset mock hostname resolver entries. */
void hal_mock_net_reset(void);
/** @brief Callback invoked by the mock hal_net_service() implementation. */
typedef void (*hal_mock_net_service_callback_t)(void *ctx);
/** @brief Install a service callback used to exercise reentrant clients. */
void hal_mock_net_set_service_callback(hal_mock_net_service_callback_t callback,
                                       void *ctx);
/** @brief Select address families advertised by the mock network backend. */
bool hal_mock_net_set_capabilities(hal_net_capabilities_t capabilities);
/** @brief Add or replace a mock DNS resolver entry. */
bool hal_mock_net_set_dns_entry(const char *host, const char *ip);
/** @brief Append an A or AAAA result for a mock hostname. */
bool hal_mock_net_add_dns_entry(const char *host, const char *ip);
#ifdef __cplusplus
extern "C" {
#endif
/**
 * @brief Keep a started hostname lookup pending for a number of polls.
 * @param polls Polls of jh_net_resolve_poll() answered with HAL_EAGAIN before
 *              the result arrives; 0 (the default) answers when the lookup
 *              starts. Address literals and hal_net_resolve_ex() ignore it.
 */
void hal_mock_net_set_resolve_pending_polls(uint32_t polls);
/** @brief Number of started lookups neither finished nor cancelled. */
size_t hal_mock_net_get_pending_resolve_count(void);
/** @brief Number of lookups cancelled since hal_mock_net_reset(). */
size_t hal_mock_net_get_cancelled_resolve_count(void);
#ifdef __cplusplus
}
#endif

// ── SD logger ───────────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_SDLOGGER
#include "hal/storage/hal_sdlogger.h"
/** @brief Reset all mock SD logger state to defaults. */
void hal_mock_sdlogger_reset(void);
/** @brief Control SD.begin() result returned by the mock backend. */
void hal_mock_sdlogger_set_sd_begin_result(bool result);
/** @brief Control periodic log file open result. */
void hal_mock_sdlogger_set_log_open_result(bool result);
/** @brief Control crash log file open result. */
void hal_mock_sdlogger_set_crash_open_result(bool result);
/** @brief Return last periodic log filename. */
const char *hal_mock_sdlogger_log_filename(void);
/** @brief Return last crash log filename. */
const char *hal_mock_sdlogger_crash_filename(void);
/** @brief Return periodic log content flushed by the mock backend. */
const char *hal_mock_sdlogger_log_content(void);
/** @brief Return crash log content written by the mock backend. */
const char *hal_mock_sdlogger_crash_content(void);
/** @brief Return number of periodic log flushes. */
uint32_t hal_mock_sdlogger_log_flush_count(void);
/** @brief Return number of crash log flushes. */
uint32_t hal_mock_sdlogger_crash_flush_count(void);
/** @brief Return number of SD.begin() calls. */
uint32_t hal_mock_sdlogger_sd_begin_count(void);
/** @brief Return true after hal_sdlogger_close() closes the log. */
bool hal_mock_sdlogger_log_was_closed(void);
/** @brief Return true after hal_sdlogger_crash_close() closes the crash log. */
bool hal_mock_sdlogger_crash_was_closed(void);
#endif

// ── LittleFS ─────────────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_LITTLEFS
#include "hal/storage/hal_littlefs.h"
/** @brief Reset all mock LittleFS state to defaults. */
void hal_mock_littlefs_reset(void);
/** @brief Control result returned by hal_littlefs_begin() (default: true). */
void hal_mock_littlefs_set_begin_result(bool result);
/** @brief Inject the exact status returned by the LittleFS mount provider. */
void hal_mock_littlefs_set_begin_status(hal_status_t status);
/** @brief Control result returned by hal_littlefs_end() (default: true). */
void hal_mock_littlefs_set_end_result(bool result);
/** @brief Control result returned by hal_littlefs_format() (default: true). */
void hal_mock_littlefs_set_format_result(bool result);
/** @brief Inject total bytes returned by hal_littlefs_total_bytes(). */
void hal_mock_littlefs_set_total_bytes(size_t total_bytes);
/** @brief Inject used bytes returned by hal_littlefs_used_bytes(). */
void hal_mock_littlefs_set_used_bytes(size_t used_bytes);
/** @brief Inject file existence for a path. */
void hal_mock_littlefs_set_exists(const char *path, bool exists);
#endif

// ── UDP ──────────────────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_UDP
#include "hal/network/hal_udp.h"
/** @brief Reset all mock UDP state to defaults. */
void hal_mock_udp_reset(void);
/** @brief Inject one inbound UDP datagram for hal_udp_parse_packet/read. */
void hal_mock_udp_inject_packet(const char *remote_ip, uint16_t remote_port,
                                const uint8_t *payload, uint16_t len);
/** @brief Inject one inbound UDP datagram into a specific UDP socket. */
void hal_mock_udp_inject_packet_to(hal_udp_socket_t socket,
                                   const char *remote_ip, uint16_t remote_port,
                                   const uint8_t *payload, uint16_t len);
/** @brief Control result returned by hal_udp_end_packet() (default: true). */
void hal_mock_udp_set_end_packet_result(bool result);
/** @brief Control end-packet result for a specific mock UDP socket. */
void hal_mock_udp_set_end_packet_result_for(hal_udp_socket_t socket,
                                            bool result);
/** @brief Return local port set by hal_udp_begin(). */
uint16_t hal_mock_udp_get_local_port(void);
/** @brief Return local port bound on a specific mock UDP socket. */
uint16_t hal_mock_udp_get_local_port_for(hal_udp_socket_t socket);
/** @brief Return destination host captured by hal_udp_begin_packet*(). */
const char *hal_mock_udp_get_last_begin_packet_host(void);
/** @brief Return destination port captured by hal_udp_begin_packet*(). */
uint16_t hal_mock_udp_get_last_begin_packet_port(void);
/** @brief Return payload captured from hal_udp_write*(). */
const uint8_t *hal_mock_udp_get_last_tx_payload(void);
/** @brief Return payload captured from a specific mock UDP socket. */
const uint8_t *hal_mock_udp_get_last_tx_payload_for(hal_udp_socket_t socket);
/** @brief Return payload length captured from hal_udp_write*(). */
uint16_t hal_mock_udp_get_last_tx_len(void);
/** @brief Return payload length captured from a specific mock UDP socket. */
uint16_t hal_mock_udp_get_last_tx_len_for(hal_udp_socket_t socket);
/** @brief Return last remote endpoint used by hal_udp_socket_sendto(). */
bool hal_mock_udp_get_last_tx_remote_for(hal_udp_socket_t socket,
                                         hal_net_endpoint_t *out);
/** @brief Return whether hal_udp_end_packet() was called. */
bool hal_mock_udp_was_end_packet_called(void);
#endif

// ── TCP ──────────────────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_TCP
#include "hal/network/hal_tcp.h"
/** @brief Reset all mock TCP client state to defaults. */
void hal_mock_tcp_reset(void);
/** @brief Control result returned by hal_tcp_socket_connect() (default: true).
 */
void hal_mock_tcp_set_connect_result(bool result);
#ifdef __cplusplus
extern "C" {
#endif
/**
 * @brief Keep a started connection in progress for a number of polls.
 * @param polls Polls of jh_tcp_socket_connect_poll() answered with HAL_EAGAIN
 *              before the result arrives; 0 (the default) completes the
 *              connection when it starts. hal_tcp_socket_connect_ex() ignores
 *              it.
 */
void hal_mock_tcp_set_connect_pending_polls(uint32_t polls);
/**
 * @brief Let every start and every poll of a connection take time.
 * @param ms Milliseconds that pass, as in hal_delay_ms(), before
 *           jh_tcp_socket_connect_start() or jh_tcp_socket_connect_poll()
 *           returns; 0 is the default.
 */
void hal_mock_tcp_set_connect_step_ms(uint32_t ms);
/**
 * @brief Queue the result of one of the next connection attempts.
 *
 * Attempts take queued results in order; an empty queue falls back to
 * hal_mock_tcp_set_connect_result().
 * @return false when the queue of eight results is full or @p status is
 *         HAL_EAGAIN, which names an attempt in progress and not its result;
 *         hal_mock_tcp_set_connect_pending_polls() keeps an attempt pending.
 */
bool hal_mock_tcp_queue_connect_status(hal_status_t status);
#ifdef __cplusplus
}
#endif
/**
 * @brief Set the remaining mock TCP send capacity in bytes.
 * @param socket Live mock socket; NULL or closed sockets are rejected.
 * @param capacity Bytes accepted before HAL_EAGAIN; SIZE_MAX means unlimited
 *                 (the default). Call again to simulate newly available space.
 * @return HAL_OK or HAL_EINVAL for an invalid socket.
 */
hal_status_t hal_mock_tcp_set_send_capacity(hal_tcp_socket_t socket,
                                            size_t capacity);
/**
 * @brief Set a mock TCP send result without accepting any bytes on failure.
 * @param socket Live mock socket; NULL or closed sockets are rejected.
 * @param status HAL_OK restores normal sending; another status persists until
 *               replaced or the socket is reset. Zero-length sends succeed.
 * @return HAL_OK or HAL_EINVAL for an invalid socket.
 */
hal_status_t hal_mock_tcp_set_send_status(hal_tcp_socket_t socket,
                                          hal_status_t status);
/** @brief Return the most recently allocated TCP socket. */
hal_tcp_socket_t hal_mock_tcp_get_last_opened_socket(void);
/** @brief Inject inbound bytes into a specific mock TCP socket. */
void hal_mock_tcp_inject_rx(hal_tcp_socket_t socket, const uint8_t *payload,
                            uint16_t len);
/** @brief Queue inbound bytes for the next successful mock TCP connection. */
void hal_mock_tcp_set_next_rx(const uint8_t *payload, uint16_t len);
/** @brief Append inbound bytes for a later successful mock TCP connection. */
bool hal_mock_tcp_queue_next_rx(const uint8_t *payload, uint16_t len);
/** @brief Return payload captured from a specific mock TCP socket. */
const uint8_t *hal_mock_tcp_get_last_tx_payload(hal_tcp_socket_t socket);
/** @brief Return captured payload length for a specific mock TCP socket. */
uint16_t hal_mock_tcp_get_last_tx_len(hal_tcp_socket_t socket);
/**
 * @brief Return how many received bytes a socket held when it was closed.
 *
 * A network stack resets a connection that is closed with such bytes, and the
 * peer can lose the last answer.
 */
uint16_t hal_mock_tcp_get_unread_len(hal_tcp_socket_t socket);
/** @brief Return the remote endpoint used by hal_tcp_socket_connect(). */
bool hal_mock_tcp_get_remote_endpoint(hal_tcp_socket_t socket,
                                      hal_net_endpoint_t *out);
/** @brief Inject one pending inbound client into a mock TCP listener. */
bool hal_mock_tcp_listener_inject_client(hal_tcp_listener_t listener,
                                         const hal_net_endpoint_t *remote);
/** @brief Inject a client that ends its connection before the accept. */
bool hal_mock_tcp_listener_inject_ended_client(
    hal_tcp_listener_t listener, const hal_net_endpoint_t *remote);
/** @brief Return the local port bound on a specific mock TCP listener. */
uint16_t hal_mock_tcp_listener_get_local_port(hal_tcp_listener_t listener);
/**
 * @brief Copy the local endpoint bound on a specific mock TCP listener.
 * @return false for an invalid listener or NULL @p out.
 */
bool hal_mock_tcp_listener_get_local_endpoint(hal_tcp_listener_t listener,
                                              hal_net_endpoint_t *out);
/** @brief Return the effective backlog set on a specific mock TCP listener. */
uint8_t hal_mock_tcp_listener_get_backlog(hal_tcp_listener_t listener);
/** @brief Return number of pending clients queued on a mock TCP listener. */
uint8_t hal_mock_tcp_listener_get_pending_count(hal_tcp_listener_t listener);
/** @brief Find a mock listener by bound local port. */
hal_tcp_listener_t hal_mock_tcp_listener_find_by_port(uint16_t local_port);
/** @brief Return the last socket created by listener accept. */
hal_tcp_socket_t hal_mock_tcp_get_last_accepted_socket(void);
#endif

// ── BSD sockets adapter ─────────────────────────────────────────────────────
#ifdef HAL_ENABLE_BSD_SOCKETS
/** @brief Reset BSD socket fd table state used by host tests. */
void hal_mock_bsd_sockets_reset(void);
/** @brief Return the UDP HAL handle currently mapped to a BSD fd. */
hal_udp_socket_t hal_mock_bsd_socket_get_udp_handle(int fd);
/** @brief Return the TCP socket HAL handle currently mapped to a BSD fd. */
hal_tcp_socket_t hal_mock_bsd_socket_get_tcp_handle(int fd);
/** @brief Return the TCP listener HAL handle currently mapped to a BSD fd. */
hal_tcp_listener_t hal_mock_bsd_socket_get_tcp_listener(int fd);
#endif

// ── WireGuard ───────────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_WIREGUARD
#include "hal/network/wireguard/hal_wireguard.h"
/** @brief Reset all mock WireGuard state to defaults. */
void hal_mock_wireguard_reset(void);
/** @brief Control result returned by hal_wireguard_begin*() (default: true). */
void hal_mock_wireguard_set_begin_result(bool result);
/** @brief Control result returned by hal_wireguard_peer_up() (default: false).
 */
void hal_mock_wireguard_set_peer_up_result(bool result);
/** @brief Control result returned by hal_wireguard_kick_handshake*() (default:
 * true). */
void hal_mock_wireguard_set_kick_result(bool result);
/** @brief Force initialized state observed by hal_wireguard_is_initialized().
 */
void hal_mock_wireguard_set_initialized(bool initialized);
/** @brief Set endpoint values returned by hal_wireguard_peer_up(). */
void hal_mock_wireguard_set_peer_endpoint(
    const uint8_t ip[HAL_WIREGUARD_IPV4_OCTETS], uint16_t port);
/** @brief Return number of hal_wireguard_peer_up_quick() calls since reset. */
uint32_t hal_mock_wireguard_get_peer_up_quick_call_count(void);
/** @brief Return last local tunnel IP passed to hal_wireguard_begin*(). */
const uint8_t *hal_mock_wireguard_get_last_local_ip(void);
/** @brief Return last allowed IP passed to hal_wireguard_begin_advanced*(). */
const uint8_t *hal_mock_wireguard_get_last_allowed_ip(void);
/** @brief Return last allowed mask passed to hal_wireguard_begin_advanced*().
 */
const uint8_t *hal_mock_wireguard_get_last_allowed_mask(void);
/** @brief Return endpoint host passed to hal_wireguard_begin*(). */
const char *hal_mock_wireguard_get_last_remote_peer_address(void);
/** @brief Return endpoint port passed to hal_wireguard_begin*(). */
uint16_t hal_mock_wireguard_get_last_remote_peer_port(void);
/** @brief Return the preshared key text of the latest start ("" for none). */
const char *hal_mock_wireguard_get_last_preshared_key(void);
/** @brief Return the keepalive interval in seconds of the latest start. */
uint16_t hal_mock_wireguard_get_last_keepalive_s(void);
/** @brief Return true when latest start used hal_wireguard_begin_advanced*().
 */
bool hal_mock_wireguard_was_begin_advanced(void);
/** @brief Return probe IP passed to hal_wireguard_kick_handshake*(). */
const uint8_t *hal_mock_wireguard_get_last_probe_ip(void);
/** @brief Return probe port passed to hal_wireguard_kick_handshake*(). */
uint16_t hal_mock_wireguard_get_last_probe_port(void);
/** @brief Return min interval passed to hal_wireguard_kick_handshake*(). */
uint32_t hal_mock_wireguard_get_last_probe_min_interval_ms(void);
#endif

// ── MQTT ─────────────────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_MQTT
#include "hal/network/mqtt/hal_mqtt.h"
/** @brief Reset all mock MQTT state to defaults. */
void hal_mock_mqtt_reset(void);
/** @brief Control whether hal_mqtt_connect*() succeeds (default: true). */
void hal_mock_mqtt_set_connect_result(bool result);
/** @brief Control value returned by hal_mqtt_loop() (default: true). */
void hal_mock_mqtt_set_loop_result(bool result);
/** @brief Force connection state returned by hal_mqtt_connected(). */
void hal_mock_mqtt_set_connected(bool connected);
/** @brief Force state value returned by hal_mqtt_state(). */
void hal_mock_mqtt_set_state(int state);
/** @brief Queue one inbound MQTT message delivered on next hal_mqtt_loop(). */
void hal_mock_mqtt_inject_message(const char *topic, const uint8_t *payload,
                                  uint16_t length);
/** @brief Return broker host configured via hal_mqtt_set_server(). */
const char *hal_mock_mqtt_get_server_host(void);
/** @brief Return broker port configured via hal_mqtt_set_server(). */
uint16_t hal_mock_mqtt_get_server_port(void);
/** @brief Return topic captured from last hal_mqtt_publish*(). */
const char *hal_mock_mqtt_get_last_publish_topic(void);
/** @brief Return payload captured from last hal_mqtt_publish*(). */
const uint8_t *hal_mock_mqtt_get_last_publish_payload(void);
/** @brief Return payload length captured from last hal_mqtt_publish*(). */
uint16_t hal_mock_mqtt_get_last_publish_len(void);
/** @brief Return retained flag captured from last hal_mqtt_publish*(). */
bool hal_mock_mqtt_get_last_publish_retained(void);
/** @brief Return topic captured from last hal_mqtt_subscribe(). */
const char *hal_mock_mqtt_get_last_subscribe_topic(void);
/** @brief Return qos captured from last hal_mqtt_subscribe(). */
uint8_t hal_mock_mqtt_get_last_subscribe_qos(void);
/** @brief Return topic captured from last hal_mqtt_unsubscribe(). */
const char *hal_mock_mqtt_get_last_unsubscribe_topic(void);
/** @brief Return keepalive value set by hal_mqtt_set_keepalive(). */
uint16_t hal_mock_mqtt_get_keepalive(void);
/** @brief Return socket timeout value set by hal_mqtt_set_socket_timeout(). */
uint16_t hal_mock_mqtt_get_socket_timeout(void);
#endif

// ── TLS ──────────────────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_TLS
#include "hal/network/tls/hal_tls.h"
/** @brief Put a mock TLS client in a provider-free connected state.
 *
 * This state is intended only for exercising zero-length read/write contracts.
 */
hal_status_t hal_mock_tls_mark_connected_for_zero_io(hal_tls_client_t client);
#endif

// ── OTA ──────────────────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_OTA
#include "hal/network/ota/hal_ota.h"
/** @brief Reset all mock OTA state to defaults. */
void hal_mock_ota_reset(void);
/** @brief Control result returned by hal_ota_begin() (default: true). */
void hal_mock_ota_set_begin_result(bool result);
/** @brief Inject OTA start event consumed on next hal_ota_handle(). */
void hal_mock_ota_inject_start(hal_ota_command_t command);
/** @brief Inject OTA end event consumed on next hal_ota_handle(). */
void hal_mock_ota_inject_end(void);
/** @brief Inject OTA progress event consumed on next hal_ota_handle(). */
void hal_mock_ota_inject_progress(uint32_t progress, uint32_t total);
/** @brief Inject OTA error event consumed on next hal_ota_handle(). */
void hal_mock_ota_inject_error(hal_ota_error_t error);
/** @brief Return currently configured OTA port. */
uint16_t hal_mock_ota_get_port(void);
/** @brief Return currently configured OTA hostname. */
const char *hal_mock_ota_get_hostname(void);
/** @brief Return currently configured OTA password. */
const char *hal_mock_ota_get_password(void);
/** @brief Return number of hal_ota_handle() calls. */
uint32_t hal_mock_ota_get_handle_count(void);
#endif

// ── Time / NTP ──────────────────────────────────────────────────────────────
#include "hal/time/hal_time.h"
/** @brief Reset all mock time state to defaults. */
void hal_mock_time_reset(void);
/** @brief Inject Unix timestamp returned by hal_time_unix(). */
void hal_mock_time_set_unix(uint64_t unix_time);
/** @brief Inject local-time breakdown returned by hal_time_get_local(). */
void hal_mock_time_set_local(const struct tm *tm_local);
/** @brief Return the timezone string set by hal_time_set_timezone(). */
const char *hal_mock_time_get_timezone(void);
/** @brief Return the primary NTP server set by hal_time_sync_ntp(). */
const char *hal_mock_time_get_ntp_primary(void);
/** @brief Return the secondary NTP server set by hal_time_sync_ntp(). */
const char *hal_mock_time_get_ntp_secondary(void);

// ── Thermocouple
// ──────────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_THERMOCOUPLE
#include "hal/temperature/hal_thermocouple.h"
/** @brief Inject the hot-junction temperature returned by
 * hal_thermocouple_read(). */
void hal_mock_thermocouple_set_temp(hal_thermocouple_t h, float temp);
#ifdef HAL_ENABLE_MCP9600
/** @brief Inject the cold-junction temperature returned by
 * hal_thermocouple_read_ambient(). */
void hal_mock_thermocouple_set_ambient(hal_thermocouple_t h, float temp);
/** @brief Inject the raw ADC value returned by hal_thermocouple_read_adc_raw().
 */
void hal_mock_thermocouple_set_adc_raw(hal_thermocouple_t h, int32_t raw);
/** @brief Inject the status byte returned by hal_thermocouple_get_status();
 * with HAL_MCP9600_STATUS_INPUTRANGE set hal_thermocouple_read_ex() fails
 * with HAL_EHW, as on the device. */
void hal_mock_thermocouple_set_status(hal_thermocouple_t h, uint8_t status);
#endif
#endif

// ── DS18B20
// ───────────────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_DS18B20
#include "hal/temperature/hal_ds18b20.h"
/** @brief Inject value consumed by the next successful conversion completion.
 */
void hal_mock_ds18b20_set_next_temp(hal_ds18b20_t h, float temp_c);
/** @brief Control presence result used by init/request checks. */
void hal_mock_ds18b20_set_presence(hal_ds18b20_t h, bool present);
/** @brief Control CRC result of the scratchpad read at conversion completion.
 */
void hal_mock_ds18b20_set_crc_ok(hal_ds18b20_t h, bool ok);
/** @brief Return number of successful hal_ds18b20_request() starts. */
uint32_t hal_mock_ds18b20_get_request_count(hal_ds18b20_t h);
#endif

// ── RTC ─────────────────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_RTC
#include "hal/rtc/hal_rtc.h"
/**
 * @brief Replace current mock RTC date-time payload.
 *
 * An impossible date is stored as well, so reads return HAL_EPROTO like an
 * unset RTC. The clock integrity flag stays unchanged.
 */
void hal_mock_rtc_set_datetime(hal_rtc_t h, const hal_rtc_datetime_t *dt);
/** @brief Inject clock integrity state returned by
 * hal_rtc_get_clock_integrity(). */
void hal_mock_rtc_set_clock_integrity(hal_rtc_t h, bool ok);
/** @brief Inject event flags consumed by hal_rtc_get_and_clear_flags(). */
void hal_mock_rtc_set_flags(hal_rtc_t h, uint8_t flags);
/** @brief Complete an armed mock relative RTC wake-up. */
void hal_mock_rtc_fire_wakeup(hal_rtc_t h);
#endif

// ── Power management
// ─────────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_POWER_MANAGEMENT
/** @brief Reset retained mock wake state between tests. */
void hal_mock_power_reset(void);
#endif

// ── GPS ───────────────────────────────────────────────────────────────────

/** @brief Inject latitude and longitude into the mock GPS. */
void hal_mock_gps_set_location(double lat, double lng);
/** @brief Set the mock location-valid flag (returned by
 * hal_gps_location_is_valid()). */
void hal_mock_gps_set_valid(bool valid);
/** @brief Set the mock location-updated flag (returned by
 * hal_gps_location_is_updated()). */
void hal_mock_gps_set_updated(bool updated);
/** @brief Set the mock location age in milliseconds (returned by
 * hal_gps_location_age()). */
void hal_mock_gps_set_age(uint32_t age_ms);
/** @brief Set the mock ground speed in km/h (returned by hal_gps_speed_kmph()).
 */
void hal_mock_gps_set_speed(double kmph);
/** @brief Set the mock GPS date fields. */
void hal_mock_gps_set_date(int year, int month, int day);
/** @brief Set the mock GPS time fields (UTC). */
void hal_mock_gps_set_time(int hour, int minute, int second);
#ifdef HAL_ENABLE_GPS
#include "hal/gps/hal_gps.h"
/**
 * @brief Set the value returned by hal_gps_get_utc(), including its age.
 * @param utc Date, time and age to report, or NULL to make the getter return
 *            HAL_EAGAIN.
 */
void hal_mock_gps_set_utc(const hal_gps_utc_t *utc);
#endif
/** @brief Set the mock GPS altitude (metres). */
void hal_mock_gps_set_altitude_m(double altitude_m);
/** @brief Set the mock GPS course over ground (degrees). */
void hal_mock_gps_set_course_deg(double course_deg);
/** @brief Set the mock GPS dilution-of-precision values. */
void hal_mock_gps_set_dop(double hdop, double vdop, double pdop);
/** @brief Set the mock GPS satellite counts (used / in view). */
void hal_mock_gps_set_satellites(uint32_t used, uint8_t in_view);
/** @brief Set the mock GPS fix quality (GGA) and fix mode (GSA). */
void hal_mock_gps_set_fix(uint8_t quality, uint8_t mode);
/** @brief Set the mock GPS horizontal accuracy (metres). */
void hal_mock_gps_set_horizontal_accuracy_m(double accuracy_m);
/** @brief Reset all mock GPS state to zero / invalid. */
void hal_mock_gps_reset(void);

// ── EEPROM ───────────────────────────────────────────────────────────────────
#ifdef HAL_ENABLE_EEPROM
#include "hal/storage/hal_eeprom.h"
/** @brief Read a byte directly from the mock EEPROM backing store. */
uint8_t hal_mock_eeprom_get_byte(uint16_t addr);
/** @brief Return the EEPROM type set by hal_eeprom_init(). */
hal_eeprom_type_t hal_mock_eeprom_get_type(void);
/** @brief Return true if hal_eeprom_commit() has been called since the last
 * reset. */
bool hal_mock_eeprom_was_committed(void);
/** @brief Clear the committed flag (allows re-checking in tests). */
void hal_mock_eeprom_clear_committed_flag(void);
/** @brief Return number of byte writes performed since last reset/counter
 * clear. */
uint32_t hal_mock_eeprom_get_write_count(void);
/** @brief Clear EEPROM byte-write counter. */
void hal_mock_eeprom_clear_write_count(void);
/**
 * @brief Select the status returned by mock EEPROM read/write/commit/reset.
 * @param status HAL_OK for normal operation or an injected failure status.
 */
void hal_mock_eeprom_set_io_status(hal_status_t status);
/** Override only EEPROM commit results; pass HAL_OK to restore success. */
void hal_mock_eeprom_set_commit_status(hal_status_t status);
typedef enum {
  HAL_MOCK_EEPROM_REPLACE_FAIL_NONE = 0,
  HAL_MOCK_EEPROM_REPLACE_FAIL_AFTER_INVALIDATE,
  HAL_MOCK_EEPROM_REPLACE_FAIL_AFTER_BODY,
  HAL_MOCK_EEPROM_REPLACE_FAIL_AFTER_VERIFY,
  HAL_MOCK_EEPROM_REPLACE_FAIL_AFTER_PUBLISH,
} hal_mock_eeprom_replace_fail_phase_t;
/** Inject a power-loss-style failure into region replacement. */
void hal_mock_eeprom_set_replace_fail_phase(
    hal_mock_eeprom_replace_fail_phase_t phase);
/**
 * @brief Cut the next append short, as a power loss would.
 *
 * One-shot: the next append stores only its first @p written bytes and returns
 * HAL_EIO; later appends behave normally.
 */
void hal_mock_eeprom_tear_next_append(uint16_t written);
/**
 * @brief Return how many erases ran since the last reset or counter clear.
 *
 * Counts erase operations and region replacements whose destination was not
 * erased (0xFF) on a flash type; an EEPROM type never erases.
 */
uint32_t hal_mock_eeprom_get_erase_count(void);
/** @brief Clear the erase counter. */
void hal_mock_eeprom_clear_erase_count(void);
/** @brief Reset all mock EEPROM state (memory, type, committed flag) to
 * defaults. */
void hal_mock_eeprom_reset(void);
#endif

// ── I2C ──────────────────────────────────────────────────────────────────────
#include "hal/i2c/hal_i2c.h"

/**
 * @brief Pre-load the receive buffer used by hal_i2c_read().
 * @param data Pointer to the byte array to inject.
 * @param len  Number of bytes (clamped to MOCK_I2C_BUF_SIZE = 256).
 */
void hal_mock_i2c_inject_rx(const uint8_t *data, int len);
/** @brief Pre-load receive buffer for selected I2C mock bus (0 = Wire, 1 =
 * Wire1). */
void hal_mock_i2c_inject_rx_bus(uint8_t bus, const uint8_t *data, int len);
/** @brief Return the address of the last hal_i2c_begin_transmission()
 * call. */
hal_i2c_address_t hal_mock_i2c_get_last_addr(void);
/** @brief Return the last transmission address for selected I2C mock bus. */
hal_i2c_address_t hal_mock_i2c_get_last_addr_bus(uint8_t bus);
#ifdef HAL_ENABLE_I2C_10BIT
/** @brief Return true when the default I2C mock bus is in 10-bit addressing
 * mode. */
bool hal_mock_i2c_is_10bit(void);
/** @brief Return true when the selected I2C mock bus is in 10-bit addressing
 * mode. */
bool hal_mock_i2c_is_10bit_bus(uint8_t bus);
#endif
/** @brief Return the current logical/reentrant lock depth for selected I2C mock
 * bus. */
int hal_mock_i2c_get_lock_depth_bus(uint8_t bus);
/** @brief Return logical/reentrant lock depth for default I2C bus (0 = Wire).
 */
int hal_mock_i2c_get_lock_depth(void);
/** @brief Return the modeled physical mutex depth for selected I2C mock bus
 * (0 or 1). */
int hal_mock_i2c_get_mutex_depth_bus(uint8_t bus);
/** @brief Return the modeled physical mutex depth for default I2C bus. */
int hal_mock_i2c_get_mutex_depth(void);
/** @brief Return modeled physical mutex take count for selected I2C mock bus.
 */
uint32_t hal_mock_i2c_get_mutex_take_count_bus(uint8_t bus);
/** @brief Return modeled physical mutex take count for default I2C bus. */
uint32_t hal_mock_i2c_get_mutex_take_count(void);
/** @brief Return modeled physical mutex give count for selected I2C mock bus.
 */
uint32_t hal_mock_i2c_get_mutex_give_count_bus(uint8_t bus);
/** @brief Return modeled physical mutex give count for default I2C bus. */
uint32_t hal_mock_i2c_get_mutex_give_count(void);
/** @brief Return lock depth observed at the byte-read point inside
 * hal_i2c_read_byte_bus(). */
int hal_mock_i2c_get_read_byte_lock_depth_bus(uint8_t bus);
/** @brief Return lock depth observed at the byte-read point for default I2C
 * bus. */
int hal_mock_i2c_get_read_byte_lock_depth(void);
/** @brief Return true when selected I2C mock bus is marked initialized. */
bool hal_mock_i2c_is_initialized_bus(uint8_t bus);
/** @brief Return initialized flag for default I2C bus (0 = Wire). */
bool hal_mock_i2c_is_initialized(void);
/** @brief Return the last configured I2C clock for selected I2C mock bus. */
uint32_t hal_mock_i2c_get_clock_hz_bus(uint8_t bus);
/** @brief Return the last configured I2C clock for default I2C bus. */
uint32_t hal_mock_i2c_get_clock_hz(void);
/** @brief Control the value returned by hal_i2c_is_busy() (default: false). */
void hal_mock_i2c_set_busy(bool busy);
/** @brief Control busy state for selected I2C mock bus (0 = Wire, 1 = Wire1).
 */
void hal_mock_i2c_set_busy_bus(uint8_t bus, bool busy);
/** @brief Set whether an address ACKs probes on the default mock I2C bus. */
void hal_mock_i2c_set_device_present(uint8_t address, bool present);
/** @brief Set whether an address ACKs probes on a selected mock I2C bus. */
void hal_mock_i2c_set_device_present_bus(uint8_t bus, uint8_t address,
                                         bool present);
/** @brief Return how many times hal_i2c_bus_clear() was called on bus 0. */
uint32_t hal_mock_i2c_get_bus_clear_count(void);
/** @brief Return how many times hal_i2c_bus_clear_bus() was called on the given
 * bus. */
uint32_t hal_mock_i2c_get_bus_clear_count_bus(uint8_t bus);
/** @brief Clear the captured write-frame log on bus 0. */
void hal_mock_i2c_reset_write_log(void);
/** @brief Clear the captured write-frame log on the given bus. */
void hal_mock_i2c_reset_write_log_bus(uint8_t bus);
/** @brief Number of write frames (begin..end) captured on bus 0 since reset. */
int hal_mock_i2c_get_write_frame_count(void);
/** @brief Number of write frames captured on the given bus since reset. */
int hal_mock_i2c_get_write_frame_count_bus(uint8_t bus);
/**
 * @brief Copy a captured write frame (bus 0) into @p out.
 * @return frame length in bytes, or -1 if @p index is out of range.
 */
int hal_mock_i2c_get_write_frame(int index, uint8_t *out, int max);
/** @brief Copy a captured write frame on the given bus into @p out. */
int hal_mock_i2c_get_write_frame_bus(uint8_t bus, int index, uint8_t *out,
                                     int max);

// ── I2C Slave ────────────────────────────────────────────────────────────────
#include "hal/i2c/hal_i2c_slave.h"

/** @brief Return true if I2C slave on default bus is initialized. */
bool hal_mock_i2c_slave_is_initialized(void);
/** @brief Return true if I2C slave on selected bus is initialized. */
bool hal_mock_i2c_slave_is_initialized_bus(uint8_t bus);
/** @brief Read a register directly from the mock slave map (bus 0). */
uint8_t hal_mock_i2c_slave_get_reg(uint8_t reg);
/** @brief Read a register directly from the mock slave map (selected bus). */
uint8_t hal_mock_i2c_slave_get_reg_bus(uint8_t bus, uint8_t reg);
/** @brief Write a register directly into the mock slave map (bus 0). */
void hal_mock_i2c_slave_set_reg(uint8_t reg, uint8_t value);
/** @brief Write a register directly into the mock slave map (selected bus). */
void hal_mock_i2c_slave_set_reg_bus(uint8_t bus, uint8_t reg, uint8_t value);
/** @brief Return the current register pointer (bus 0). */
uint8_t hal_mock_i2c_slave_get_reg_ptr(void);
/** @brief Return the current register pointer (selected bus). */
uint8_t hal_mock_i2c_slave_get_reg_ptr_bus(uint8_t bus);
/** @brief Simulate a master-write: first byte = reg pointer, rest = data. */
void hal_mock_i2c_slave_simulate_receive(const uint8_t *data, int len);
/** @brief Simulate a master-write on selected bus. */
void hal_mock_i2c_slave_simulate_receive_bus(uint8_t bus, const uint8_t *data,
                                             int len);
/** @brief Simulate a master-read starting from current reg pointer. Returns
 * bytes copied. */
int hal_mock_i2c_slave_simulate_request(uint8_t *out_buf, int max_len);
/**
 * @brief Install a hook called after each byte of a simulated master read.
 * @param hook Receives the bus index and register just read; NULL disables it.
 * @note May publish local registers to simulate updates during a transaction.
 * Must not reenter bus simulation or change device lifetime. Global to both
 * buses; tests must clear the hook when finished.
 */
void hal_mock_i2c_slave_set_read_hook(void (*hook)(uint8_t bus, uint8_t reg));
/** @brief Simulate a master-read on selected bus. */
int hal_mock_i2c_slave_simulate_request_bus(uint8_t bus, uint8_t *out_buf,
                                            int max_len);

// ── External ADC (ADS1115) ───────────────────────────────────────────────────

/** @brief Inject a raw 16-bit ADC result for the given channel (0-3). */
void hal_mock_ext_adc_inject_raw(uint8_t channel, int16_t value);
/** @brief Inject a pre-scaled float result for the given channel (0-3). */
void hal_mock_ext_adc_inject_scaled(uint8_t channel, float value);
/** @brief Return the adc_range value set by hal_ext_adc_init(). */
float hal_mock_ext_adc_get_range(void);

// ── Command router ───────────────────────────────────────────────────────────

/** @brief Destroy the pool mutex and every context mutex, then mark the pool
 * uninitialized so the next hal_command_router_default()/_create() call
 * recreates them from scratch. Lets Helgrind/DRD observe a real destroy;
 * production firmware never calls this. Call only when no other thread is
 * using the router (e.g. after joining every worker thread in a test). */
void hal_mock_command_router_full_reset(void);

// ── KV store ─────────────────────────────────────────────────────────────────

/** @brief Destroy the KV module's singleton mutex so the next hal_kv_init()
 * call recreates it from scratch. Lets Helgrind/DRD observe a real destroy;
 * production firmware never calls this. Call only when no other thread is
 * using the KV store. */
void hal_mock_kv_full_reset(void);

// ── Debug / serial ───────────────────────────────────────────────────────────

/** @brief Destroy every debug/serial singleton mutex and clear the lazy-init
 * flag so the next hal_debug_init()/hal_debug_ensure_init() call recreates
 * them from scratch. Lets Helgrind/DRD observe a real destroy; production
 * firmware never calls this. */
void hal_mock_debug_serial_full_reset(void);

// ── TLS
// ───────────────────────────────────────────────────────────────────────

/** @brief Destroy the pool mutex and every client mutex, then mark the pool
 * uninitialized so the next client operation recreates them from scratch.
 * Lets Helgrind/DRD observe a real destroy; production firmware never
 * calls this. Call only when no other thread is using the TLS pool. */
void hal_mock_tls_full_reset(void);

// ── Notify
// ────────────────────────────────────────────────────────────────────

/** @brief Destroy the pool mutex and every channel-context mutex, then mark
 * the pool uninitialized so the next channel operation recreates them from
 * scratch. Lets Helgrind/DRD observe a real destroy; production firmware
 * never calls this. Call only when no other thread is using the notify
 * pool. */
void hal_mock_notify_full_reset(void);

// ── LoRa radio dispatch pool ─────────────────────────────────────────────────

/** @brief Destroy the pool mutex and every context mutex, then mark the
 * pool uninitialized so the next radio operation recreates them from
 * scratch. Lets Helgrind/DRD observe a real destroy; production firmware
 * never calls this. Call only when no other thread is using the radio
 * pool. */
void hal_mock_lora_radio_dispatch_full_reset(void);

// ── LoRa link pool ───────────────────────────────────────────────────────────

/** @brief Destroy the pool mutex and every context mutex, then mark the
 * pool uninitialized so the next link operation recreates them from
 * scratch. Lets Helgrind/DRD observe a real destroy; production firmware
 * never calls this. Call only when no other thread is using the link
 * pool. */
void hal_mock_lora_link_full_reset(void);

// ── LoRa command adapter pool ────────────────────────────────────────────────

/** @brief Destroy the pool mutex and every context mutex, then mark the
 * pool uninitialized so the next adapter operation recreates them from
 * scratch. Lets Helgrind/DRD observe a real destroy; production firmware
 * never calls this. Call only when no other thread is using the adapter
 * pool. */
void hal_mock_lora_commands_full_reset(void);

// ── BLE runtime ──────────────────────────────────────────────────────────────

/** @brief Destroy the BLE runtime's singleton mutex so the next operation
 * recreates it from scratch. Lets Helgrind/DRD observe a real destroy;
 * production firmware never calls this. Call hal_ble_deinitialize() first
 * so the mutex is not destroyed while held or while the backend is still
 * active. */
void hal_mock_ble_runtime_full_reset(void);

// ── Board runtime ────────────────────────────────────────────────────────────

/** @brief Destroy the board-capability registry's singleton mutex so the
 * next operation recreates it from scratch. Lets Helgrind/DRD observe a
 * real destroy; production firmware never calls this. */
void hal_mock_board_runtime_full_reset(void);

// ── BLE Stream runtime ───────────────────────────────────────────────────────

/** @brief Destroy the BLE Stream runtime's singleton mutex so the next
 * operation recreates it from scratch. Lets Helgrind/DRD observe a real
 * destroy; production firmware never calls this. Call
 * hal_ble_stream_deinitialize() first so the mutex is not destroyed while
 * held or while a session is still active. */
void hal_mock_ble_stream_runtime_full_reset(void);

// ── BLE command adapter ──────────────────────────────────────────────────────

/** @brief Destroy the pool mutex and the context mutex, then mark the pool
 * uninitialized so the next adapter operation recreates them from scratch.
 * Lets Helgrind/DRD observe a real destroy; production firmware never
 * calls this. Call only when no other thread is using the adapter. */
void hal_mock_ble_commands_full_reset(void);

// ── GPS engine ───────────────────────────────────────────────────────────────

/** @brief Destroy the GPS engine's singleton mutex so the next hal_gps_init()
 * call recreates it from scratch. Lets Helgrind/DRD observe a real destroy;
 * production firmware never calls this. */
void hal_mock_gps_engine_full_reset(void);

/** @brief Inject one 16 MHz capture timestamp; returns HAL_OK or HAL_EUNINIT.
 * @param ticks Hardware timestamp, wrapping at 32 bits.
 * @param measured_us Timestamp in mock hal_micros units. */
hal_status_t hal_mock_pulse_capture_edge(uint32_t ticks, uint32_t measured_us);
/** @brief Inject a backend error (or HAL_OK to clear it) for capture tests. */
void hal_mock_pulse_capture_fault(hal_status_t status);
