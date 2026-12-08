#pragma once

#include "hal/core/hal_config.h"
#include "hal/core/hal_status.h"

#include <stdint.h>

/**
 * @brief I2C device address.
 *
 * Holds 0x000..0x07F after 7-bit init (hal_i2c_init()/hal_i2c_init_bus()) or
 * 0x000..0x3FF after 10-bit init (hal_i2c_init_10bit()/
 * hal_i2c_init_bus_10bit(), HAL_ENABLE_I2C_10BIT). Addressing mode is a
 * property of the initialised controller, not of a single call: the same
 * numeric value is a 7-bit address after one kind of init and a 10-bit
 * address after the other. A controller never mixes 7-bit and 10-bit devices;
 * switching modes requires re-initialising the bus.
 *
 * Declared unconditionally (even when HAL_ENABLE_I2C is off) so headers and
 * mocks that merely reference the type - without requiring the I2C module
 * itself - still compile.
 */
typedef uint16_t hal_i2c_address_t;

#ifdef HAL_ENABLE_I2C_10BIT
/** @brief Addressing mode of an initialised I2C controller. */
typedef enum {
  HAL_I2C_ADDR_MODE_7BIT = 0,
  HAL_I2C_ADDR_MODE_10BIT = 1,
} hal_i2c_addr_mode_t;
#endif

#ifdef __cplusplus
extern "C" {
#endif
#ifdef HAL_ENABLE_I2C

/**
 * @file hal_i2c.h
 * @brief Hardware abstraction for I2C bus.
 *
 * Wraps platform-specific pin assignment, bus startup and transfer
 * primitives so that project code is decoupled from backend-specific I2C
 * peripherals and can be tested on a PC using a mock implementation.
 *
 * Two I2C controllers are supported via bus-index APIs:
 *   - bus 0 -> default controller (RP2040/ESP32-S3 I2C0, STM32G474 I2C1)
 *   - bus 1 -> second controller (RP2040/ESP32-S3 I2C1, STM32G474 I2C2)
 * Any other bus value is invalid and triggers HAL_ASSERT in checked builds.
 *
 * The legacy no-bus APIs are preserved and operate on bus 0.
 *
 * Thread-safety: the HAL owns an internal per-bus mutex.
 *   - hal_i2c_begin_transmission() acquires the bus guard.
 *   - hal_i2c_end_transmission()   releases the begin-transmission guard.
 *   - hal_i2c_write_read(), hal_i2c_read_bytes() and
 *     hal_i2c_read_byte() hold the bus guard across request+buffer drain and
 *     are the preferred read APIs for thread-safe drivers.
 *   - hal_i2c_request_from(), hal_i2c_available() and hal_i2c_read() are
 *     legacy buffered receive APIs. They are not an atomic read sequence
 *     unless the caller wraps the full request/available/read sequence in
 *     hal_i2c_lock() / hal_i2c_unlock().
 *   - For multi-step device-driver sequences that must be atomic, use
 *     hal_i2c_lock() and hal_i2c_unlock() to guard the whole sequence
 *     explicitly. HAL I2C calls made by the same execution context inside
 *     that manual lock reuse it instead of taking the platform mutex again;
 *     nested end/request helpers do not release the caller's outer lock.
 *
 * Mutex lifecycle: hal_i2c_init()/hal_i2c_init_bus() creates the per-bus
 * mutex early in normal use. Runtime calls keep an atomic create-once fallback
 * for defensive use before init, so two FreeRTOS tasks or hardware cores
 * cannot accidentally create different locks for the same bus. Hardware
 * backends also update the recursive owner and nesting depth atomically.
 *
 * Init order: hal_i2c_init()/hal_i2c_init_bus() is still required to
 * configure pins, clock and start the selected hardware controller before real
 * bus traffic.
 *
 * Timeout recovery: on RP, STM32G474 and ESP32 a master transfer that times
 * out does not leave the bus stuck. Before the call returns HAL_ETIMEOUT (or
 * HAL_I2C_ERROR_TIMEOUT, or "busy" from hal_i2c_is_busy()), the backend ends
 * the transfer, resets the controller, clears the bus as
 * hal_i2c_bus_clear_bus() does and starts the controller again with the same
 * pins, clock and addressing width. The next call starts on a fresh
 * controller. The recovery runs under the bus lock; on RP it adds at most
 * about 1.3 ms at 400 kHz to the timed-out phase.
 */

#include <stdbool.h>
#include <stddef.h>

/** @brief I2C standard-mode clock: 100 kHz. */
#define HAL_I2C_CLOCK_STANDARD_HZ 100000UL

/** @brief I2C fast-mode clock: 400 kHz. */
#define HAL_I2C_CLOCK_FAST_HZ 400000UL

/** @brief I2C fast-mode plus clock: 1 MHz. */
#define HAL_I2C_CLOCK_FAST_PLUS_HZ 1000000UL

/** @brief I2C high-speed mode clock: 3.4 MHz. */
#define HAL_I2C_CLOCK_HIGH_SPEED_HZ 3400000UL

/** @brief First non-reserved 7-bit address probed by hal_i2c_scan(). */
#define HAL_I2C_SCAN_FIRST_ADDRESS 0x08u

/** @brief Last non-reserved 7-bit address probed by hal_i2c_scan(). */
#define HAL_I2C_SCAN_LAST_ADDRESS 0x77u

/** @brief Number of usable addresses covered by a complete I2C scan. */
#define HAL_I2C_SCAN_ADDRESS_COUNT                                             \
  (HAL_I2C_SCAN_LAST_ADDRESS - HAL_I2C_SCAN_FIRST_ADDRESS + 1u)

/** @brief I2C transaction completed successfully. */
#define HAL_I2C_RESULT_OK 0u

/** @brief I2C transaction failed with a generic bus/device error. */
#define HAL_I2C_ERROR_GENERIC 2u

/** @brief I2C transaction failed with a non-specific backend error. */
#define HAL_I2C_ERROR_OTHER 3u

/** @brief I2C transaction timed out. */
#define HAL_I2C_ERROR_TIMEOUT 4u

/**
 * @brief Optional callback invoked before each address probe during a scan.
 *
 * Pass hal_watchdog_feed directly when long scans must keep the watchdog fed.
 */
typedef void (*hal_i2c_scan_callback_t)(void);

/**
 * @brief Scan the default I2C bus for devices that acknowledge their address.
 *
 * Performs one bounded scan of the non-reserved 7-bit address range
 * 0x08..0x77. Discovered addresses are written in ascending order. A NULL
 * @p addresses pointer is valid only when @p capacity is zero and provides a
 * count-only scan. @p outFound always receives the total number of devices
 * detected, even when a supplied output buffer is too small.
 *
 * @param addresses Optional destination array for discovered addresses.
 * @param capacity Number of entries available in @p addresses.
 * @param outFound Destination for the total number of discovered devices.
 * @param callback Optional callback invoked before every probe. May be NULL.
 * @return HAL_OK on a complete or count-only scan, HAL_EOVERFLOW when more
 *         devices were found than fit in a supplied @p addresses buffer,
 *         HAL_EINVAL for invalid arguments,
 *         HAL_EUNINIT before bus initialisation, or a backend transfer error.
 */
hal_status_t hal_i2c_scan(uint8_t *addresses, size_t capacity, size_t *outFound,
                          hal_i2c_scan_callback_t callback);

/** @brief Bus-selecting variant of hal_i2c_scan(). */
hal_status_t hal_i2c_scan_bus(uint8_t bus, uint8_t *addresses, size_t capacity,
                              size_t *outFound,
                              hal_i2c_scan_callback_t callback);

/** @brief Status-returning variant of hal_i2c_end_transmission(). */
hal_status_t hal_i2c_end_transmission_ex(void);

/** @brief Status-returning variant of hal_i2c_end_transmission_bus(). */
hal_status_t hal_i2c_end_transmission_bus_ex(uint8_t bus);

/**
 * @brief Status-returning variant of hal_i2c_write_byte().
 *
 * @p outWriteOk remains optional and receives the byte-queue result, matching
 * the legacy helper. The returned status also reports a queue failure.
 */
hal_status_t hal_i2c_write_byte_ex(hal_i2c_address_t address, uint8_t data,
                                   bool *outWriteOk);

/** @brief Bus-selecting variant of hal_i2c_write_byte_ex(). */
hal_status_t hal_i2c_write_byte_bus_ex(uint8_t bus, hal_i2c_address_t address,
                                       uint8_t data, bool *outWriteOk);

/**
 * @brief Status-returning one-byte read helper.
 * @param outValue Destination byte. Must not be NULL.
 * @return HAL_OK on success; HAL_ETIMEOUT on RP/STM32 transfer timeout,
 * HAL_EBUS on NACK/bus failure, or an argument/initialization error.
 */
hal_status_t hal_i2c_read_byte_ex(hal_i2c_address_t address, uint8_t *outValue);

/** @brief Bus-selecting variant of hal_i2c_read_byte_ex(). */
hal_status_t hal_i2c_read_byte_bus_ex(uint8_t bus, hal_i2c_address_t address,
                                      uint8_t *outValue);

/**
 * @brief Status-returning variant of hal_i2c_write_read().
 * @return HAL_OK on success; HAL_ETIMEOUT on RP/STM32 transfer timeout,
 * HAL_EBUS on NACK/bus failure, or an argument/initialization error.
 * @note The receive buffer may contain partial data on failure.
 */
hal_status_t hal_i2c_write_read_ex(hal_i2c_address_t address, const uint8_t *tx,
                                   size_t tx_len, uint8_t *rx, size_t rx_len);

/** @brief Bus-selecting variant of hal_i2c_write_read_ex(). */
hal_status_t hal_i2c_write_read_bus_ex(uint8_t bus, hal_i2c_address_t address,
                                       const uint8_t *tx, size_t tx_len,
                                       uint8_t *rx, size_t rx_len);

/**
 * @brief Status-returning variant of hal_i2c_read_bytes().
 * @return HAL_OK on success; HAL_ETIMEOUT on RP/STM32 transfer timeout,
 * HAL_EBUS on NACK/bus failure, or an argument/initialization error.
 * @note The receive buffer may contain partial data on failure. STM32 also
 * reports a timeout if all bytes arrive but the final STOP does not.
 */
hal_status_t hal_i2c_read_bytes_ex(hal_i2c_address_t address, uint8_t *rx,
                                   size_t rx_len);

/** @brief Bus-selecting variant of hal_i2c_read_bytes_ex(). */
hal_status_t hal_i2c_read_bytes_bus_ex(uint8_t bus, hal_i2c_address_t address,
                                       uint8_t *rx, size_t rx_len);

/**
 * @brief Status-returning variant of hal_i2c_request_from().
 * @param outReceived Destination for received byte count. Must not be NULL.
 * Received bytes remain available through available/read even on failure;
 * the count can be complete when STM32 times out waiting for STOP.
 * @return HAL_OK on success; HAL_ETIMEOUT on RP/STM32 transfer timeout,
 * HAL_EBUS on NACK/bus failure, or an argument/initialization error.
 */
hal_status_t hal_i2c_request_from_ex(hal_i2c_address_t address, uint8_t count,
                                     uint8_t *outReceived);

/** @brief Bus-selecting variant of hal_i2c_request_from_ex(). */
hal_status_t hal_i2c_request_from_bus_ex(uint8_t bus, hal_i2c_address_t address,
                                         uint8_t count, uint8_t *outReceived);

/**
 * @brief Configure I2C pins, start the bus in controller (master) mode,
 *        and initialise the internal thread-safety mutex.
 * @param sda_pin  SDA pin number.
 * @param scl_pin  SCL pin number.
 * @param clock_hz Bus clock frequency in Hz, e.g.
 *                 HAL_I2C_CLOCK_STANDARD_HZ, HAL_I2C_CLOCK_FAST_HZ,
 *                 HAL_I2C_CLOCK_FAST_PLUS_HZ, or
 *                 HAL_I2C_CLOCK_HIGH_SPEED_HZ.
 * @return HAL_OK on success or HAL_EINVAL/HAL_ECONFIG for an invalid setup.
 */
hal_status_t hal_i2c_init(uint8_t sda_pin, uint8_t scl_pin, uint32_t clock_hz);

/**
 * @brief Configure pins and start the selected I2C controller.
 * @param bus      I2C controller index (0 = default, 1 = second controller).
 * @param sda_pin  SDA pin number.
 * @param scl_pin  SCL pin number.
 * @param clock_hz Bus clock frequency in Hz.
 * @return HAL_OK on success or HAL_EINVAL/HAL_ECONFIG for an invalid setup.
 */
hal_status_t hal_i2c_init_bus(uint8_t bus, uint8_t sda_pin, uint8_t scl_pin,
                              uint32_t clock_hz);

#ifdef HAL_ENABLE_I2C_10BIT
/**
 * @brief Configure I2C pins and start the default bus in 10-bit addressing
 *        mode.
 *
 * Every address passed to a transfer on this bus is then interpreted as a
 * 10-bit address (0x000..0x3FF). See hal_i2c_address_t for the addressing-mode
 * rules. hal_i2c_scan()/hal_i2c_scan_bus() remain 7-bit-only and return
 * HAL_EUNSUPPORTED on a bus initialised this way.
 *
 * @param sda_pin  SDA pin number.
 * @param scl_pin  SCL pin number.
 * @param clock_hz Bus clock frequency in Hz.
 * @return HAL_OK on success or HAL_EINVAL/HAL_ECONFIG for an invalid setup.
 */
hal_status_t hal_i2c_init_10bit(uint8_t sda_pin, uint8_t scl_pin,
                                uint32_t clock_hz);

/**
 * @brief Configure pins and start the selected I2C controller in 10-bit
 *        addressing mode. See hal_i2c_init_10bit().
 * @param bus      I2C controller index (0 = default, 1 = second controller).
 * @param sda_pin  SDA pin number.
 * @param scl_pin  SCL pin number.
 * @param clock_hz Bus clock frequency in Hz.
 * @return HAL_OK on success or HAL_EINVAL/HAL_ECONFIG for an invalid setup.
 */
hal_status_t hal_i2c_init_bus_10bit(uint8_t bus, uint8_t sda_pin,
                                    uint8_t scl_pin, uint32_t clock_hz);

/**
 * @brief Return the addressing mode of the default I2C controller.
 * @return HAL_I2C_ADDR_MODE_7BIT before init or after 7-bit init,
 *         HAL_I2C_ADDR_MODE_10BIT after 10-bit init.
 */
hal_i2c_addr_mode_t hal_i2c_get_addr_mode(void);

/**
 * @brief Return the addressing mode of the selected I2C controller.
 * @param bus I2C controller index (0 = default, 1 = second controller).
 */
hal_i2c_addr_mode_t hal_i2c_get_addr_mode_bus(uint8_t bus);
#endif /* HAL_ENABLE_I2C_10BIT */

/**
 * @brief Change the clock of the default I2C controller after init.
 * @param clock_hz Bus clock frequency in Hz.
 * @return HAL_OK on success.
 */
hal_status_t hal_i2c_set_clock(uint32_t clock_hz);

/**
 * @brief Change the clock of the selected I2C controller after init.
 * @param bus      I2C controller index (0 = default, 1 = second controller).
 * @param clock_hz Bus clock frequency in Hz.
 * @return HAL_OK on success or HAL_EINVAL for an invalid bus.
 */
hal_status_t hal_i2c_set_clock_bus(uint8_t bus, uint32_t clock_hz);

/**
 * @brief Read back the configured clock of the default I2C controller.
 *
 * Returns the normalised value accepted by the last hal_i2c_init()/
 * hal_i2c_set_clock() (e.g. 0 replaced by the standard-mode default) - the
 * requested setting, not the effective prescaler output or a measured value.
 *
 * @param out_clock_hz Destination for the configured frequency. Must not be
 *                      NULL.
 * @return HAL_OK on success, HAL_EINVAL for a NULL output pointer, or
 *         HAL_ENOMEM when the bus lock cannot be created.
 */
hal_status_t hal_i2c_get_clock(uint32_t *out_clock_hz);

/**
 * @brief Read back the configured clock of the selected I2C controller.
 *
 * Takes the bus lock like hal_i2c_set_clock_bus(), so it waits while another
 * task or core holds the bus and never returns a value mid-change.
 * @param bus          I2C controller index (0 = default, 1 = second
 *                      controller).
 * @param out_clock_hz Destination for the configured frequency. Must not be
 *                      NULL.
 * @return HAL_OK on success, HAL_EINVAL for an invalid bus/NULL pointer, or
 *         HAL_ENOMEM when the bus lock cannot be created.
 */
hal_status_t hal_i2c_get_clock_bus(uint8_t bus, uint32_t *out_clock_hz);

/**
 * @brief Stop the I2C bus.
 */
void hal_i2c_deinit(void);

/**
 * @brief Stop the selected I2C controller.
 * @param bus I2C controller index (0 = default, 1 = second controller).
 */
void hal_i2c_deinit_bus(uint8_t bus);

/**
 * @brief Acquire the I2C bus mutex.
 *
 * Use this together with hal_i2c_unlock() when a driver needs to guard a
 * larger multi-step I2C sequence. Calls such as
 * hal_i2c_begin_transmission(), hal_i2c_request_from() and
 * hal_i2c_write_read() may be used inside the guarded section; they will not
 * recursively take the underlying platform mutex or release this outer lock.
 *
 */
void hal_i2c_lock(void);

/**
 * @brief Acquire the mutex for the selected I2C controller.
 * @param bus I2C controller index (0 = default, 1 = second controller).
 */
void hal_i2c_lock_bus(uint8_t bus);

/**
 * @brief Release the I2C bus mutex.
 */
void hal_i2c_unlock(void);

/**
 * @brief Release the mutex for the selected I2C controller.
 * @param bus I2C controller index (0 = default, 1 = second controller).
 */
void hal_i2c_unlock_bus(uint8_t bus);

/**
 * @brief Acquire the bus guard and begin a transmission to the given address.
 *
 * If the current execution context already owns the bus via hal_i2c_lock(),
 * this reuses that guarded section. Pair with hal_i2c_end_transmission(),
 * which releases only this begin/end nesting level.
 *
 * @param address I2C device address; see hal_i2c_address_t.
 */
void hal_i2c_begin_transmission(hal_i2c_address_t address);

/**
 * @brief Acquire the selected bus guard and begin transmission to address.
 * @param bus     I2C controller index (0 = default, 1 = second controller).
 * @param address I2C device address; see hal_i2c_address_t.
 */
void hal_i2c_begin_transmission_bus(uint8_t bus, hal_i2c_address_t address);

/**
 * @brief Write one byte into the current transmission buffer.
 * @param data Byte to send.
 * @return Number of bytes queued (1 on success, 0 on failure).
 */
size_t hal_i2c_write(uint8_t data);

/**
 * @brief Write one byte to the selected bus transmission buffer.
 * @param bus  I2C controller index (0 = default, 1 = second controller).
 * @param data Byte to send.
 * @return Number of bytes queued (1 on success, 0 on failure).
 */
size_t hal_i2c_write_bus(uint8_t bus, uint8_t data);

/**
 * @brief Flush the transmission buffer to the bus and release the begin guard.
 *
 * When called inside an outer hal_i2c_lock() section, the outer lock remains
 * held after this function returns.
 *
 * @return 0 on success, non-zero error code on failure.
 */
uint8_t hal_i2c_end_transmission(void);

/**
 * @brief One-shot "beginTransmission + write one byte + endTransmission"
 * helper.
 *
 * Wraps the three-step sequence most commonly used to push a single register
 * pointer or configuration byte to an I2C slave. The internal I2C mutex is
 * acquired by begin and released by end, so the helper is safe to call from
 * cooperating threads without any extra locking. If called inside an explicit
 * hal_i2c_lock() section, it reuses that outer lock.
 *
 * @param address    I2C device address; see hal_i2c_address_t.
 * @param data       Byte to transmit.
 * @param outWriteOk Optional pointer. Receives true when hal_i2c_write()
 *                   reported the byte was queued, false otherwise. May be NULL.
 * @return hal_i2c_end_transmission() status (0 on success, non-zero on error).
 */
uint8_t hal_i2c_write_byte(hal_i2c_address_t address, uint8_t data,
                           bool *outWriteOk);

/**
 * @brief Bus-selecting variant of hal_i2c_write_byte().
 * @param bus        I2C controller index (0 = default, 1 = second controller).
 * @param address    I2C device address; see hal_i2c_address_t.
 * @param data       Byte to transmit.
 * @param outWriteOk Optional pointer; see hal_i2c_write_byte(). May be NULL.
 * @return hal_i2c_end_transmission_bus() status.
 */
uint8_t hal_i2c_write_byte_bus(uint8_t bus, hal_i2c_address_t address,
                               uint8_t data, bool *outWriteOk);

/**
 * @brief One-shot "request 1 byte + read" helper, symmetric to
 * hal_i2c_write_byte().
 *
 * Requests a single byte from @p address and returns it. The internal I2C
 * mutex is held across the full request+read sequence, making this helper
 * atomic with respect to other HAL I2C operations on the same bus.
 *
 * @param address   I2C device address; see hal_i2c_address_t.
 * @param outReadOk Optional pointer. Receives true when the atomic request
 *                  and byte copy completed successfully. Receives false on
 *                  any failure. May be NULL.
 * @return The byte read, or 0 when the transaction failed (inspect @p outReadOk
 *         to distinguish a valid 0x00 from a failure).
 */
uint8_t hal_i2c_read_byte(hal_i2c_address_t address, bool *outReadOk);

/**
 * @brief Bus-selecting variant of hal_i2c_read_byte().
 * @param bus       I2C controller index (0 = default, 1 = second controller).
 * @param address   I2C device address; see hal_i2c_address_t.
 * @param outReadOk Optional pointer; see hal_i2c_read_byte(). May be NULL.
 * @return The byte read, or 0 when the transaction failed.
 */
uint8_t hal_i2c_read_byte_bus(uint8_t bus, hal_i2c_address_t address,
                              bool *outReadOk);

/**
 * @brief Combined write-then-read transaction on the default I2C controller.
 *
 * Writes @p tx_len bytes, keeps the transaction active for a repeated-start
 * read, then reads @p rx_len bytes into @p rx. This matches the common
 * register-pointer pattern used by I2C sensors.
 *
 * @param address I2C device address; see hal_i2c_address_t.
 * @param tx      Bytes to write before the repeated-start read.
 * @param tx_len  Number of bytes to write.
 * @param rx      Destination buffer for read bytes.
 * @param rx_len  Number of bytes to read.
 * @return true when both phases complete and exactly @p rx_len bytes are read.
 */
bool hal_i2c_write_read(hal_i2c_address_t address, const uint8_t *tx,
                        size_t tx_len, uint8_t *rx, size_t rx_len);

/**
 * @brief Bus-selecting variant of hal_i2c_write_read().
 */
bool hal_i2c_write_read_bus(uint8_t bus, hal_i2c_address_t address,
                            const uint8_t *tx, size_t tx_len, uint8_t *rx,
                            size_t rx_len);

/**
 * @brief Read bytes from an I2C device without a preceding register write.
 *
 * Requests @p rx_len bytes from @p address and copies them into @p rx while
 * holding the internal I2C bus mutex. This matches sensors whose current data
 * register is read directly after address+read, without a register pointer
 * phase.
 *
 * @param address I2C device address; see hal_i2c_address_t.
 * @param rx      Destination buffer.
 * @param rx_len  Number of bytes to read.
 * @return true when exactly @p rx_len bytes are read.
 */
bool hal_i2c_read_bytes(hal_i2c_address_t address, uint8_t *rx, size_t rx_len);

/**
 * @brief Bus-selecting variant of hal_i2c_read_bytes().
 */
bool hal_i2c_read_bytes_bus(uint8_t bus, hal_i2c_address_t address, uint8_t *rx,
                            size_t rx_len);

/**
 * @brief Flush selected bus transmission and release its begin guard.
 * @param bus I2C controller index (0 = default, 1 = second controller).
 * @return 0 on success, non-zero error code on failure.
 */
uint8_t hal_i2c_end_transmission_bus(uint8_t bus);

/**
 * @brief Legacy request into the backend receive buffer.
 *
 * This guards only the physical request transaction. The bytes remain in the
 * backend receive buffer and later hal_i2c_available()/hal_i2c_read() calls are
 * not atomic with the request unless the caller wraps the full sequence in
 * hal_i2c_lock()/hal_i2c_unlock(). Prefer hal_i2c_read_bytes() or
 * hal_i2c_write_read() in new thread-safe code.
 *
 * @param address I2C device address; see hal_i2c_address_t.
 * @param count   Number of bytes to request.
 * @return Number of bytes received.
 */
uint8_t hal_i2c_request_from(hal_i2c_address_t address, uint8_t count);

/**
 * @brief Bus-selecting variant of the legacy buffered receive API.
 * @param bus     I2C controller index (0 = default, 1 = second controller).
 * @param address I2C device address; see hal_i2c_address_t.
 * @param count   Number of bytes to request.
 * @return Number of bytes received.
 */
uint8_t hal_i2c_request_from_bus(uint8_t bus, hal_i2c_address_t address,
                                 uint8_t count);

/**
 * @brief Return bytes available in the legacy receive buffer.
 * @return Byte count.
 */
int hal_i2c_available(void);

/**
 * @brief Return bytes available in the legacy receive buffer of selected bus.
 * @param bus I2C controller index (0 = default, 1 = second controller).
 * @return Byte count.
 */
int hal_i2c_available_bus(uint8_t bus);

/**
 * @brief Read one byte from the legacy receive buffer.
 * @return Byte value, or -1 if none available.
 */
int hal_i2c_read(void);

/**
 * @brief Read one byte from the selected bus legacy receive buffer.
 * @param bus I2C controller index (0 = default, 1 = second controller).
 * @return Byte value, or -1 if none available.
 */
int hal_i2c_read_bus(uint8_t bus);

/**
 * @brief Check whether an I2C device is busy by probing its address.
 *
 * Sends the device address and immediately ends the transmission without
 * data.  A NACK response (non-zero return from endTransmission) means the
 * device is busy or absent; an ACK (0) means it is ready.
 *
 * Typical use: poll after a write to an AT24C256 EEPROM until the chip
 * finishes its internal write cycle and starts ACKing again.
 *
 * @param address I2C address to probe; see hal_i2c_address_t.
 * @return true  if the device did NOT ACK (busy / absent).
 * @return false if the device ACKed (ready).
 */
bool hal_i2c_is_busy(hal_i2c_address_t address);

/**
 * @brief Probe device ACK state on the selected I2C controller.
 * @param bus     I2C controller index (0 = default, 1 = second controller).
 * @param address I2C address to probe; see hal_i2c_address_t.
 * @return true if the device did NOT ACK (busy / absent), false otherwise.
 */
bool hal_i2c_is_busy_bus(uint8_t bus, hal_i2c_address_t address);

/**
 * @brief Return the number of completed I2C transactions (writes and reads)
 *        since initialisation on the default bus (bus 0).
 *
 * Incremented by hal_i2c_end_transmission() (write) and
 * hal_i2c_request_from() (read). Resets to 0 on hal_i2c_init().
 * Wraps at UINT32_MAX. Thread-safe (atomic access).
 */
uint32_t hal_i2c_get_transaction_count(void);

/**
 * @brief Return the transaction count for a specific I2C bus.
 * @param bus I2C controller index (0 = default, 1 = second controller).
 */
uint32_t hal_i2c_get_transaction_count_bus(uint8_t bus);

/**
 * @brief Perform an I2C bus clear procedure (per I2C specification).
 *
 * Toggles SCL up to 9 times at GPIO level to release a slave that is
 * holding SDA low (e.g. after a master reset mid-transaction). With both
 * lines high it then generates a START and a STOP condition, which reset a
 * slave wherever it stopped in a transfer.  Leaves SDA/SCL as inputs with
 * pull-ups.
 * The pins work as open drain: the procedure drives a line only low and lets
 * the pull-ups raise it, so it never fights a device that holds a line.
 *
 * Must be called @b before hal_i2c_init() - the bus is not usable for
 * I2C transactions during this procedure.
 *
 * @param sda_pin  SDA pin number.
 * @param scl_pin  SCL pin number.
 * @return HAL_OK on success or HAL_EINVAL for invalid pins.
 */
hal_status_t hal_i2c_bus_clear(uint8_t sda_pin, uint8_t scl_pin);

/**
 * @brief Perform a bus clear on the specified I2C controller pins.
 * @param bus     I2C controller index (0 = default, 1 = second controller).
 * @param sda_pin SDA pin number.
 * @param scl_pin SCL pin number.
 * @return HAL_OK on success or HAL_EINVAL for an invalid bus/pin mapping.
 */
hal_status_t hal_i2c_bus_clear_bus(uint8_t bus, uint8_t sda_pin,
                                   uint8_t scl_pin);

#endif /* HAL_ENABLE_I2C */
#ifdef __cplusplus
}
#endif
