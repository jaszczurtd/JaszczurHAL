# Communication buses

*Also available in [Polish](../pl/09_buses.md).*

> **Part of [JaszczurHAL API Reference](../../en/JaszczurHAL_API.md)**

This chapter covers data transfers over SPI, I2C, hardware and software UART, and 1-Wire. When sharing a bus, check the locking requirements, buffer lifetimes, and initialization rules.

<a id="hal_spi---spi-bus-and-transfer-api"></a>

## `hal_spi` - SPI transfers

Configure an SPI bus and exchange data using blocking transfers or, where supported, asynchronous DMA transfers.

```c
#include <hal/spi/hal_spi.h>

// Fallible historical void operations now return status in place.
hal_status_t hal_spi_init(uint8_t bus, uint8_t rx_pin, uint8_t tx_pin,
                          uint8_t sck_pin);
hal_status_t hal_spi_begin_transaction(
    uint8_t bus, const hal_spi_settings_t *settings);
hal_status_t hal_spi_end_transaction(uint8_t bus);
hal_status_t hal_spi_transfer_buffer(uint8_t bus, uint8_t *buffer,
                                     size_t len);
hal_status_t hal_spi_transfer_txrx(uint8_t bus, const uint8_t *tx,
                                   uint8_t *rx, size_t len);
hal_status_t hal_spi_write(uint8_t bus, const uint8_t *data, size_t len);

// Value/bool compatibility APIs keep status-returning _ex companions.
hal_status_t hal_spi_transfer_ex(uint8_t bus, uint8_t data,
                                 uint8_t *out_received);
hal_status_t hal_spi_transfer16_ex(uint8_t bus, uint16_t data,
                                   uint16_t *out_received);
hal_status_t hal_spi_write_dma_ex(uint8_t bus, const uint8_t *data, size_t len);
hal_status_t hal_spi_write_dma_async_start_ex(uint8_t bus,
                                              const uint8_t *data, size_t len);
hal_status_t hal_spi_write_dma_async_wait_ex(uint8_t bus);

// Configure pins and start the SPI bus in master mode.
// bus 0/1 map to RP SPI0/1, STM32G474 SPI1/2, or ESP32-S3 SPI2/3.
void hal_spi_deinit(uint8_t bus);

// Optional runtime synchronization for shared SPI buses.
void hal_spi_lock(uint8_t bus);
void hal_spi_unlock(uint8_t bus);

// SPISettings-compatible transaction settings and transfer primitives.
hal_spi_settings_t settings = {4000000u, HAL_SPI_MSBFIRST, HAL_SPI_MODE0};
uint8_t  hal_spi_transfer(uint8_t bus, uint8_t data);
uint16_t hal_spi_transfer16(uint8_t bus, uint16_t data);
bool     hal_spi_write_dma(uint8_t bus, const uint8_t *data, size_t len);

// Asynchronous DMA-capable write path. Backends without async DMA complete
// the transfer before returning from _start().
bool     hal_spi_write_dma_async_start(uint8_t bus, const uint8_t *data, size_t len);
bool     hal_spi_write_dma_async_busy(uint8_t bus);
bool     hal_spi_write_dma_async_wait(uint8_t bus);
```

Bus identifiers are `0` and `1`. Status-returning functions report an invalid identifier as an error; other low-level calls may assert.

The API reports `HAL_EINVAL` for invalid buses, settings, output pointers and
non-empty NULL buffers; async DMA start reports `HAL_EBUSY` when a transfer is
already active. Zero-length buffer operations succeed without requiring a
buffer. STM32G474 polling and DMA wait paths additionally report
`HAL_ETIMEOUT`, and its DMA path reports `HAL_EIO` on a transfer error. RP2040
blocking SDK calls report `HAL_EIO` if they transfer fewer items than
requested. Backends expose only errors they can distinguish honestly.

**DMA writes:** `hal_spi_write_dma()` is the blocking convenience wrapper: it
starts the fastest available backend write path and returns only after the
buffer has been accepted/transmitted according to that backend. The
`hal_spi_write_dma_async_*()` trio exposes the non-blocking form where the
backend supports it. After a successful `_async_start()`, the caller must keep
the `data` buffer alive and unchanged until `_async_busy()` becomes false or
`_async_wait()` returns, and must not start a second async write on the same bus
while the previous one is active. Backends without asynchronous DMA perform the
write inside `_async_start()`, report `_async_busy() == false`, and let
`_async_wait()` return immediately.

- **impl/rp2040:** Native Pico SDK `hardware/spi.h` on SPI0/SPI1 plus `hardware/gpio.h` pin muxing. `hal_spi_write_dma_async_start()` uses SPI TX DMA for MSB-first byte streams and returns before the bus is idle; `hal_spi_end_transaction()` / `hal_spi_deinit()` wait for any active async TX DMA before closing the transaction or releasing the channel.
- **impl/stm32g474:** register-level SPI1/SPI2 master, 8-bit full-duplex,
  software NSS, polling transfer, AF5 pin setup and interrupt-driven TX DMA.
  SPI1 is sourced from PCLK2 and SPI2 from PCLK1 (both SYSCLK); the
  backend selects the fastest power-of-two prescaler that does not exceed the
  requested clock.
  Default pins: SPI bus 0 = PA6/PA7/PA5, bus 1 = PB14/PB15/PB13. SPI1 TX
  reserves DMA1 Channel7 and SPI2 TX reserves DMA1 Channel8; the corresponding
  DMAMUX requests and DMA interrupts chain buffers larger than the 65,535-byte
  hardware counter limit. Async start returns before the bus is idle, while
  transaction end and deinit wait for completion. Buffers in CPU-only CCM SRAM
  use the synchronous polling path because DMA1 cannot access that memory.
- **impl/esp32:** ESP-IDF SPI master on SPI2/SPI3 for HAL bus 0/1. Board and
  target masks validate MISO/MOSI/SCK pins; chip select stays under the portable
  `hal_spi_device` GPIO layer. The bus requests an automatic IDF DMA channel and
  falls back to a non-DMA bus if unavailable. HAL asynchronous DMA uses the
  documented synchronous fallback: `_async_start()` completes the write before
  returning, `_async_busy()` is always false, and `_async_wait()` returns
  immediately. Transfers are chunked to 64 bytes.
- **impl/.mock:** stores init/settings, lock depth, scripted RX bytes and TX log for tests.

**Thread safety:** `hal_spi_begin_transaction()` applies bus settings but does not lock. Use `hal_spi_lock()` / `hal_spi_unlock()` around multi-step driver operations on shared buses. Treat async DMA lifetime as part of the same transaction/critical section: keep chip-select and bus ownership valid until `_async_wait()` completes.

On bare-metal RP targets, waiting callers take the bus in request order;
a driver releasing and reacquiring it cannot overtake another waiting core.
FreeRTOS uses its mutex with priority inheritance. These locks are for task
context.

---

<a id="hal_spi_device---target-neutral-spi-device-descriptor"></a>

## `hal_spi_device` - SPI device transactions

Store the settings for an individual SPI device and perform transactions with bus locking and chip-select control. This allows devices with different settings to share a bus.

```c
#include <hal/spi/hal_spi_device.h>

hal_spi_device_t device;
hal_spi_settings_t settings = {
    8000000u, HAL_SPI_MSBFIRST, HAL_SPI_MODE0};
hal_status_t status = hal_spi_device_init(&device, 0u, 5u, &settings);

hal_spi_device_operation_t operations[] = {
    {HAL_SPI_DEVICE_OP_WRITE, command, NULL, command_len},
    {HAL_SPI_DEVICE_OP_READ, NULL, response, response_len},
};
status = hal_spi_device_transaction(&device, operations, 2u);
```

The descriptor binds one bus, active-low chip-select pin and effective SPI
settings. `HAL_SPI_DEVICE_CS_NONE` selects a device without HAL-managed CS.
Initialisation configures a connected CS pin as an inactive high output.
Descriptors are target-neutral and use the existing backend SPI/GPIO APIs.
`hal_spi_device_acquire()` and `hal_spi_device_release()` expose a status-first
manual lifetime for stateful transfers. `hal_spi_device_transaction()` executes
READ, WRITE, TRANSFER and TRANSFER_IN_PLACE buffers under one acquisition.
`hal_spi_device_finish()` guarantees release after manual I/O and preserves an
operation error over a later completion error. Once acquisition succeeds, all
transaction paths call backend end, deassert CS and unlock the bus.

---

<a id="hal_i2c---i2c-bus--optional---hal_enable_i2c"></a>

## `hal_i2c` - I2C controller operations  *(optional - `HAL_ENABLE_I2C`)*

Configure an I2C controller, read and write data, and scan for devices with 7-bit addresses. Addressing modes and achievable clock rates depend on the configuration and platform.

On RP targets, `HAL_RP_I2C_TIMEOUT_US` sets the timeout per read/write phase
(default 100000 us, range 1..1000000). Set it in `hal_project_config.h`
according to the transfer size and allowed clock stretching. A combined
write/read has two separately bounded phases; waiting for a bus lock is separate.

A master transfer that times out does not leave the bus stuck on RP,
STM32G474 or ESP32. Before the call returns `HAL_ETIMEOUT`, the backend ends
the transfer, resets the controller, clears the bus (up to nine SCL pulses and
a STOP) and starts the controller again with the same pins, clock and
addressing width, so the next call starts on a fresh controller. On RP this
adds at most about 1.3 ms at 400 kHz to the timed-out phase: about two byte
times for the abort and up to 1.2 ms for the bus clear when a device keeps
stretching SCL. Include it when a caller bounds the whole failed transfer.

```c
#include <hal/i2c/hal_i2c.h>

// I2C device address: 0x000..0x07F after 7-bit init, 0x000..0x3FF after
// 10-bit init (HAL_ENABLE_I2C_10BIT). Addressing mode is a property of the
// initialised controller, not of a single call - the same numeric value is
// interpreted differently depending on which init variant configured the bus.
typedef uint16_t hal_i2c_address_t;

#ifdef HAL_ENABLE_I2C_10BIT
typedef enum {
  HAL_I2C_ADDR_MODE_7BIT = 0,
  HAL_I2C_ADDR_MODE_10BIT = 1,
} hal_i2c_addr_mode_t;
#endif

// Common I2C clock constants:
#define HAL_I2C_CLOCK_STANDARD_HZ    100000UL   // Standard-mode, 100 kHz
#define HAL_I2C_CLOCK_FAST_HZ        400000UL   // Fast-mode, 400 kHz
#define HAL_I2C_CLOCK_FAST_PLUS_HZ  1000000UL   // Fast-mode Plus, 1 MHz
#define HAL_I2C_CLOCK_HIGH_SPEED_HZ 3400000UL   // High-speed mode, 3.4 MHz

// Common I2C transaction result constants:
#define HAL_I2C_RESULT_OK           0u
#define HAL_I2C_ERROR_GENERIC       2u
#define HAL_I2C_ERROR_OTHER         3u
#define HAL_I2C_ERROR_TIMEOUT       4u

// Fallible historical void operations now return status in place.
hal_status_t hal_i2c_init(uint8_t sda_pin, uint8_t scl_pin,
                          uint32_t clock_hz);
hal_status_t hal_i2c_init_bus(uint8_t bus, uint8_t sda_pin,
                              uint8_t scl_pin, uint32_t clock_hz);
#ifdef HAL_ENABLE_I2C_10BIT
// Same as hal_i2c_init(_bus), but the controller interprets every address
// passed to a transfer on this bus as a 10-bit address. hal_i2c_scan(_bus)
// stays 7-bit-only and returns HAL_EUNSUPPORTED on a 10-bit bus.
hal_status_t hal_i2c_init_10bit(uint8_t sda_pin, uint8_t scl_pin,
                                uint32_t clock_hz);
hal_status_t hal_i2c_init_bus_10bit(uint8_t bus, uint8_t sda_pin,
                                    uint8_t scl_pin, uint32_t clock_hz);
hal_i2c_addr_mode_t hal_i2c_get_addr_mode(void);
hal_i2c_addr_mode_t hal_i2c_get_addr_mode_bus(uint8_t bus);
#endif
hal_status_t hal_i2c_set_clock(uint32_t clock_hz);
hal_status_t hal_i2c_set_clock_bus(uint8_t bus, uint32_t clock_hz);
// Read back the configured (normalised requested, not effective/measured)
// clock accepted by the last init()/set_clock() call.
hal_status_t hal_i2c_get_clock(uint32_t *out_clock_hz);
hal_status_t hal_i2c_get_clock_bus(uint8_t bus, uint32_t *out_clock_hz);
hal_status_t hal_i2c_bus_clear(uint8_t sda_pin, uint8_t scl_pin);
hal_status_t hal_i2c_bus_clear_bus(uint8_t bus, uint8_t sda_pin,
                                   uint8_t scl_pin);

// One bounded scan of the usable 7-bit range 0x08..0x77. The callback is
// optional and runs before every probe; hal_watchdog_feed can be passed
// directly. A NULL addresses pointer with capacity 0 performs a count-only
// scan. outFound receives the total count even when the output is too small.
// Always 7-bit-only, even on a bus initialised with hal_i2c_init_10bit().
typedef void (*hal_i2c_scan_callback_t)(void);
hal_status_t hal_i2c_scan(uint8_t *addresses, size_t capacity,
                          size_t *outFound,
                          hal_i2c_scan_callback_t callback);
hal_status_t hal_i2c_scan_bus(uint8_t bus, uint8_t *addresses,
                              size_t capacity, size_t *outFound,
                              hal_i2c_scan_callback_t callback);

// Status companions for historical value/bool-returning operations.
hal_status_t hal_i2c_end_transmission_ex(void);
hal_status_t hal_i2c_end_transmission_bus_ex(uint8_t bus);
hal_status_t hal_i2c_write_byte_ex(hal_i2c_address_t address, uint8_t data,
                                   bool *outWriteOk);
hal_status_t hal_i2c_write_byte_bus_ex(uint8_t bus, hal_i2c_address_t address,
                                       uint8_t data, bool *outWriteOk);
hal_status_t hal_i2c_read_byte_ex(hal_i2c_address_t address, uint8_t *outValue);
hal_status_t hal_i2c_read_byte_bus_ex(uint8_t bus, hal_i2c_address_t address,
                                      uint8_t *outValue);
hal_status_t hal_i2c_write_read_ex(hal_i2c_address_t address,
                                   const uint8_t *tx, size_t tx_len,
                                   uint8_t *rx, size_t rx_len);
hal_status_t hal_i2c_write_read_bus_ex(uint8_t bus, hal_i2c_address_t address,
                                       const uint8_t *tx, size_t tx_len,
                                       uint8_t *rx, size_t rx_len);
hal_status_t hal_i2c_read_bytes_ex(hal_i2c_address_t address, uint8_t *rx,
                                   size_t rx_len);
hal_status_t hal_i2c_read_bytes_bus_ex(uint8_t bus, hal_i2c_address_t address,
                                       uint8_t *rx, size_t rx_len);
hal_status_t hal_i2c_request_from_ex(hal_i2c_address_t address, uint8_t count,
                                     uint8_t *outReceived);
hal_status_t hal_i2c_request_from_bus_ex(uint8_t bus, hal_i2c_address_t address,
                                         uint8_t count, uint8_t *outReceived);
void    hal_i2c_deinit(void);
void    hal_i2c_deinit_bus(uint8_t bus);

// Manual lock/unlock - use when wrapping a third-party library that calls the
// backend-native bus object directly.
void    hal_i2c_lock(void);
void    hal_i2c_unlock(void);
void    hal_i2c_lock_bus(uint8_t bus);
void    hal_i2c_unlock_bus(uint8_t bus);

// Transaction primitives (begin/write/end acquire/release the mutex automatically)
void    hal_i2c_begin_transmission(hal_i2c_address_t address);
size_t  hal_i2c_write(uint8_t data);        // returns 1 on success, 0 on failure
uint8_t hal_i2c_end_transmission(void);     // returns 0 on success, non-zero on error
void    hal_i2c_begin_transmission_bus(uint8_t bus, hal_i2c_address_t address);
size_t  hal_i2c_write_bus(uint8_t bus, uint8_t data);
uint8_t hal_i2c_end_transmission_bus(uint8_t bus);

// One-shot "begin + write one byte + end" helper (acquires/releases mutex internally).
// *outWriteOk (optional) receives the hal_i2c_write() queued-bytes status.
// Return value is the end_transmission status (0 on success).
uint8_t hal_i2c_write_byte(hal_i2c_address_t address, uint8_t data, bool *outWriteOk);
uint8_t hal_i2c_write_byte_bus(uint8_t bus, hal_i2c_address_t address, uint8_t data, bool *outWriteOk);

// Symmetric one-shot "request + read 1 byte" helper.
// The internal mutex is held across the full request+read sequence.
// *outReadOk (optional) receives true when exactly one byte was received.
// Returns the byte read, or 0 on failure - inspect *outReadOk to distinguish
// a genuine 0x00 from a communication error.
uint8_t hal_i2c_read_byte(hal_i2c_address_t address, bool *outReadOk);
uint8_t hal_i2c_read_byte_bus(uint8_t bus, hal_i2c_address_t address, bool *outReadOk);

// Combined write-then-read helper for register-pointer sensors.
// Writes tx bytes, keeps the bus active for a repeated-start read, and reads
// exactly rx_len bytes. Returns true only when both phases complete.
bool    hal_i2c_write_read(hal_i2c_address_t address,
                           const uint8_t *tx, size_t tx_len,
                           uint8_t *rx, size_t rx_len);
bool    hal_i2c_write_read_bus(uint8_t bus, hal_i2c_address_t address,
                               const uint8_t *tx, size_t tx_len,
                               uint8_t *rx, size_t rx_len);

// Direct read helper for sensors that expose current data without a register
// pointer phase. Holds the bus mutex across request+copy.
bool    hal_i2c_read_bytes(hal_i2c_address_t address, uint8_t *rx, size_t rx_len);
bool    hal_i2c_read_bytes_bus(uint8_t bus, hal_i2c_address_t address,
                               uint8_t *rx, size_t rx_len);

// Legacy buffered receive API. Not an atomic read sequence unless
// the caller wraps request+available/read in hal_i2c_lock()/hal_i2c_unlock().
// Prefer hal_i2c_read_bytes(_bus) or hal_i2c_write_read(_bus) in drivers.
uint8_t hal_i2c_request_from(hal_i2c_address_t address, uint8_t count);  // returns bytes received
int     hal_i2c_available(void);    // bytes in receive buffer
int     hal_i2c_read(void);         // one byte, or -1 if empty
uint8_t hal_i2c_request_from_bus(uint8_t bus, hal_i2c_address_t address, uint8_t count);
int     hal_i2c_available_bus(uint8_t bus);
int     hal_i2c_read_bus(uint8_t bus);

// Transaction counter - counts completed write (end_transmission) and read
// (request_from) transactions since init. Resets on init. Wraps at UINT32_MAX.
uint32_t hal_i2c_get_transaction_count(void);
uint32_t hal_i2c_get_transaction_count_bus(uint8_t bus);

// Device-busy probe - send address, check ACK/NACK immediately.
// Returns true if the device did NOT ACK (busy or absent).
// Typical use: poll after an AT24C256 write until the chip is ready.
bool    hal_i2c_is_busy(hal_i2c_address_t address);
bool    hal_i2c_is_busy_bus(uint8_t bus, hal_i2c_address_t address);

```

Only bus values 0 and 1 are supported. Other values are programmer errors and
trigger `HAL_ASSERT` in checked builds.

The `_ex` variants return `HAL_OK` on success and `hal_status_t` diagnostics
for new code. Invalid buses or buffers return `HAL_EINVAL`; uninitialized bus
use returns `HAL_EUNINIT` where the backend can detect it; legacy
`HAL_I2C_ERROR_TIMEOUT` maps to `HAL_ETIMEOUT`, generic NACK/bus failures map
to `HAL_EBUS`, and non-specific backend failures map to `HAL_EIO`.
Existing wrappers keep their `void`, `uint8_t` and `bool` return shapes for
source compatibility.

On RP and STM32G474, status-returning reads preserve `HAL_ETIMEOUT` separately
from `HAL_EBUS`. A failed read may leave partial data in the destination.
`hal_i2c_request_from[_bus]_ex()` reports the received count independently of
the status and keeps those bytes available through `available/read`.
On STM32G474, waiting for the final STOP can time out even after every byte
arrives. This returns `HAL_ETIMEOUT`; legacy `bool` reads return `false`,
while legacy `request_from()` still returns the received count.

`hal_i2c_scan()` replaces the old `tools.cpp` `i2cScanner()` helper. It scans
once rather than owning an infinite print/delay loop, skips reserved 7-bit
addresses, has no serial dependency, supports both controllers, reports
buffer truncation as `HAL_EOVERFLOW`, and keeps watchdog servicing explicit
through its optional callback. Applications own presentation and scheduling:

```c
uint8_t addresses[HAL_I2C_SCAN_ADDRESS_COUNT];
size_t found = 0;
hal_status_t status =
    hal_i2c_scan(addresses, HAL_I2C_SCAN_ADDRESS_COUNT, &found,
                 hal_watchdog_feed);
```

**Init behavior:** `hal_i2c_init*()` creates the per-bus mutex, configures
SDA/SCL, clock and starts the backend controller; it should still be called
during setup before normal I2C traffic. Runtime calls keep an atomic create-once
fallback for defensive use before init. Use
`hal_i2c_set_clock()` / `hal_i2c_set_clock_bus()` to retune an already
configured bus while keeping the change inside the HAL bus mutex.

**Clock modes:** The named clock constants map to I2C-bus specification modes:
Standard-mode (100 kHz), Fast-mode (400 kHz), Fast-mode Plus / Fm+ (1 MHz),
and High-speed mode / Hs-mode (3.4 MHz). 1 MHz and 3.4 MHz are real-world
use cases: Fm+ is common for faster local board-level peripherals and bus
buffers, while Hs-mode appears in high-rate sensors such as some Bosch
environmental sensors and ST motion sensors. Always check the controller,
board routing, pull-ups, bus capacitance, and every device datasheet before
selecting these speeds. In particular, Hs-mode has protocol/timing requirements
beyond simply writing a larger clock value, so backend/controller support must
be verified on the target platform.

**Reference:** NXP UM10204, "I2C-bus specification and user manual", defines
Standard-mode, Fast-mode, Fast-mode Plus, and High-speed mode.

**10-bit addressing (`HAL_ENABLE_I2C_10BIT`, optional):** Addressing width is
a property of the initialised controller, never of a single call or a single
address value: `hal_i2c_init()`/`hal_i2c_init_bus()` put a bus in 7-bit mode
(`0x000..0x07F`), `hal_i2c_init_10bit()`/`hal_i2c_init_bus_10bit()` put it in
10-bit mode (`0x000..0x3FF`); the same numeric address is interpreted
differently depending on which init variant configured the bus, and a
controller never mixes 7-bit and 10-bit devices at once.

The address argument changed from `uint8_t` to `hal_i2c_address_t` (`uint16_t`). Ordinary address literals remain compatible, but code that depends on the exact argument type needs adjustment.

`hal_i2c_scan()`/`hal_i2c_scan_bus()` remain 7-bit-only
forever and return `HAL_EUNSUPPORTED` when called against a 10-bit bus.
Switching a bus between modes requires an explicit re-init, which runs the
normal stop/reset cycle and invalidates state tied to the previous mode.

- **impl/rp2040:** Native Pico SDK `hardware/i2c.h` on I2C0/I2C1 plus `hardware/gpio.h` pin muxing; per-bus mutex guards all transactions. Clock requests above Fast-mode Plus are clamped to 1 MHz because RP2040 I2C does not implement Hs-mode. `hal_i2c_bus_clear()` drives SCL/SDA at GPIO level as open drain and waits up to 100 us for a stretched SCL to rise. After the pulses it keeps SCL high and sends a START and a STOP, so a device that was sending data gets no further clock edge to drive its next bit. The Pico SDK returns from a timeout without ABORT or STOP, which can leave the master holding SCL low; after a timeout the backend sets `IC_ENABLE.ABORT`, resets the I2C block, runs the same bus clear on the bus's pins and calls `i2c_init()` again. 10-bit mode sets the DesignWare `IC_CON.IC_10BITADDR_MASTER` bit for the controller's lifetime at init and uses a dedicated low-level FIFO/timeout transfer path (`IC_TAR` carries the full 10-bit address; the stock Pico SDK's `i2c_write_timeout_us()`/`i2c_read_timeout_us()` hard-assert a 7-bit address and cannot be reused).
- **impl/stm32g474:** Register-level I2C v2 master on I2C1/I2C2. Both controllers explicitly select HSI16 as their kernel source, so the validated 16 MHz TIMINGR presets remain independent of the APB clock. The backend validates SDA/SCL alternate-function mappings, configures GPIO open-drain pull-ups, supports the HAL clock tiers, handles write/read/write-read/is-busy paths on both buses, and performs GPIO-level bus clear with clock-independent microsecond pacing before init. After a timeout it requests `CR2.STOP`, clears `CR1.PE` (a software reset that releases SCL/SDA), runs the bus clear on the bus's pins and configures the controller again. 10-bit mode sets `CR2.ADD10` and puts the raw 10-bit address in `CR2.SADD[9:0]` (7-bit mode keeps the existing `SADD[7:1]` shift); `CR2.HEAD10R` is deliberately never set, matching the mainline Linux `i2c-stm32f7` driver for the same I2C v2 IP, which always sends the complete 10-bit header on every phase.
- **impl/esp32:** ESP-IDF's master/controller API on I2C0/I2C1 with
  generated board-pin validation, internal pull-ups, cached device handles,
  a 100 ms transfer/probe timeout, and controller reset after a timeout. Clock
  changes drop cached device handles so subsequent transfers recreate them with
  the new rate. GPIO-level bus clear emits up to nine SCL pulses and is accepted
  only while the selected controller is deinitialized. 10-bit mode configures
  each cached device handle with `I2C_ADDR_BIT_LEN_10`; the device-handle cache
  widens from 128 to 1024 entries only when `HAL_ENABLE_I2C_10BIT` is compiled
  in, so 7-bit-only builds keep the smaller footprint. ESP-IDF's
  `i2c_master_probe()` always probes as a 7-bit address regardless of the value
  passed in, so `hal_i2c_is_busy_bus()` on a 10-bit bus substitutes a 1-byte
  read through the correctly configured device handle instead of a true
  zero-byte probe.
- **impl/.mock:** ring buffer; injectable via mock helpers. Injected RX bytes are consumed sequentially by request/read transactions, which lets tests script multi-register flows. `hal_i2c_end_transmission()` returns `HAL_I2C_ERROR_GENERIC` when the mock busy flag is set, `HAL_I2C_RESULT_OK` otherwise. `hal_i2c_bus_clear()` increments an internal counter (query via `hal_mock_i2c_get_bus_clear_count()`); counter resets on `hal_i2c_init()`.

**Thread safety:** Hardware backends serialize transfer APIs with an internal per-bus `hal_mutex_t`. A shared internal helper updates the recursive owner and nesting depth atomically, so contending tasks or cores never read unsynchronized lock state. The clock setters and getters take the same per-bus lock, so a clock read waits while another task or core holds the bus. Use `hal_i2c_lock` / `hal_i2c_unlock` to extend critical regions around direct third-party/backend bus calls. `hal_i2c_init*()` / `hal_i2c_deinit*()` reconfigure shared bus objects and must be serialized by the application during setup/teardown. Mock backend does not synchronize concurrent access.

Mock controls and inspection functions:
```c
void    hal_mock_i2c_inject_rx(const uint8_t *data, int len);                    // pre-load receive buffer on bus 0
void    hal_mock_i2c_inject_rx_bus(uint8_t bus, const uint8_t *data, int len);   // pre-load receive buffer on selected bus
hal_i2c_address_t hal_mock_i2c_get_last_addr(void);                              // last address on bus 0
hal_i2c_address_t hal_mock_i2c_get_last_addr_bus(uint8_t bus);                   // last address on selected bus
#ifdef HAL_ENABLE_I2C_10BIT
bool    hal_mock_i2c_is_10bit(void);                                             // true if bus 0 is in 10-bit mode
bool    hal_mock_i2c_is_10bit_bus(uint8_t bus);                                  // true if selected bus is in 10-bit mode
#endif
int     hal_mock_i2c_get_lock_depth(void);                                        // current lock depth on bus 0
int     hal_mock_i2c_get_lock_depth_bus(uint8_t bus);                             // current lock depth on selected bus
int     hal_mock_i2c_get_read_byte_lock_depth(void);                              // lock depth captured at the byte-read point in hal_i2c_read_byte() on bus 0
int     hal_mock_i2c_get_read_byte_lock_depth_bus(uint8_t bus);                   // lock depth captured at the byte-read point in hal_i2c_read_byte_bus() on selected bus
bool    hal_mock_i2c_is_initialized(void);                                        // init state for bus 0
bool    hal_mock_i2c_is_initialized_bus(uint8_t bus);                             // init state for selected bus
void    hal_mock_i2c_set_busy(bool busy);                                         // control hal_i2c_is_busy() + end_transmission NACK on bus 0
void    hal_mock_i2c_set_busy_bus(uint8_t bus, bool busy);                        // control hal_i2c_is_busy() + end_transmission NACK on selected bus
void    hal_mock_i2c_set_device_present(uint8_t address, bool present);            // configure scan ACK map on bus 0
void    hal_mock_i2c_set_device_present_bus(uint8_t bus, uint8_t address, bool present); // configure scan ACK map on selected bus
uint32_t hal_mock_i2c_get_bus_clear_count(void);                                  // number of bus_clear calls on bus 0
uint32_t hal_mock_i2c_get_bus_clear_count_bus(uint8_t bus);                       // number of bus_clear calls on selected bus
```

Example using single-operation read and write functions:

PCF8574 is addressed once and has no register layout: a single write byte
drives all 8 output latches; a single read byte returns the current port
value. Using `hal_i2c_write_byte()` and `hal_i2c_read_byte()` keeps the
driver code free of explicit begin/write/end or request/read sequences.

```c
#include <hal/i2c/hal_i2c.h>

#define PCF8574_ADDR 0x38   // 7-bit address (A2..A0 = 0)

static uint8_t s_portLatch;  // shadow of the 8 output bits

/** Initialize the expander to all-zero outputs. */
bool pcf8574_init(void) {
    s_portLatch = 0x00;
    bool writeOk = false;
    uint8_t endTx = hal_i2c_write_byte(PCF8574_ADDR, s_portLatch, &writeOk);
    return writeOk && (endTx == 0);
}

/** Drive one output pin (0..7). */
bool pcf8574_write_pin(uint8_t pin, bool high) {
    if (pin > 7) return false;
    if (high) s_portLatch |=  (uint8_t)(1u << pin);
    else      s_portLatch &= (uint8_t)~(1u << pin);

    bool writeOk = false;
    uint8_t endTx = hal_i2c_write_byte(PCF8574_ADDR, s_portLatch, &writeOk);
    return writeOk && (endTx == 0);
}

/** Sample one input pin (0..7). Returns false on I2C error too. */
bool pcf8574_read_pin(uint8_t pin) {
    if (pin > 7) return false;
    bool readOk = false;
    uint8_t port = hal_i2c_read_byte(PCF8574_ADDR, &readOk);
    if (!readOk) return false;
    return (port & (uint8_t)(1u << pin)) != 0;
}
```

Note: the helpers rely on the HAL's *internal* per-bus mutex, which covers
a single begin/end pair. Code that interleaves a write-then-read against
another multi-step transaction on the same bus (e.g. set register pointer
-> request N bytes) must serialize the two sequences with a caller-owned
mutex in addition, since the HAL mutex is released at each `end_transmission`.

---

<a id="hal_i2c_slave---i2c-slavetarget-with-register-map--optional---hal_enable_i2c_slave"></a>

## `hal_i2c_slave` - I2C peripheral register map  *(optional - `HAL_ENABLE_I2C_SLAVE`)*

Expose a register map to an external I2C controller. The controller selects a register and then reads or writes consecutive bytes.

Exposes a fixed-size register map over I2C slave mode. A remote master writes
a one-byte register pointer, then reads N bytes starting from that address.
The pointer advances for each byte clocked by the master and survives STOP
conditions, so a later bare read continues from the last position. Reads must
stay within the configured register map.

The ESP-IDF target API exposes bytes accepted into its TX FIFO/ring buffer, but
not how many bytes the controller clocked. The ESP32 backend therefore uses a
software producer cursor for the first register not yet accepted by ESP-IDF.
Unclocked bytes remain in the FIFO/ring buffer across STOP, preserving the
wire-level cursor. A new register-pointer write clears that pending suffix and
queues a fresh snapshot from the selected register. Local `reg_write*()` calls
do not change bytes already queued; select a register again to refresh them.

This is independent of the I2C master module (`hal_i2c`) - both can be
disabled/enabled separately, but they cannot share the same bus simultaneously.

Enable `HAL_ENABLE_I2C_SLAVE_SNAPSHOT` to freeze one register map per read on
RP, STM32 and mock. The snapshot is taken when the first byte is served and
released at the transaction boundary; later local writes appear on the next
read. ESP32 keeps the same snapshot through partial queue submissions until a
new register-pointer write. This adds one map per controller and does not hold
a lock during transmission. Use `hal_i2c_slave_reg_write_block*()` to publish
related fields under a single short lock; byte-by-byte updates can still leave
a partially published image at snapshot time. Sequence and freshness checks
remain the application's responsibility.

```c
#include <hal/i2c/hal_i2c_slave.h>

// Default register map size (override in hal_project_config.h)
#ifndef HAL_I2C_SLAVE_REG_MAP_SIZE
#define HAL_I2C_SLAVE_REG_MAP_SIZE 32U
#endif

// Init / deinit
void hal_i2c_slave_init(uint8_t sda_pin, uint8_t scl_pin, uint8_t address);
void hal_i2c_slave_init_bus(uint8_t bus, uint8_t sda_pin, uint8_t scl_pin, uint8_t address);
void hal_i2c_slave_deinit(void);
void hal_i2c_slave_deinit_bus(uint8_t bus);

// Write to register map (application -> slave buffer).
// Out-of-range registers are silently ignored.
void hal_i2c_slave_reg_write8(uint8_t reg, uint8_t value);
void hal_i2c_slave_reg_write8_bus(uint8_t bus, uint8_t reg, uint8_t value);
void hal_i2c_slave_reg_write16(uint8_t reg, uint16_t value);   // big-endian: MSB at reg, LSB at reg+1
void hal_i2c_slave_reg_write16_bus(uint8_t bus, uint8_t reg, uint16_t value);

// All-or-nothing block publication; HAL_EINVAL for invalid bus/pointer/range.
hal_status_t hal_i2c_slave_reg_write_block(uint8_t reg, const uint8_t *data, size_t count);
hal_status_t hal_i2c_slave_reg_write_block_bus(uint8_t bus, uint8_t reg, const uint8_t *data, size_t count);

// Read from register map
uint8_t  hal_i2c_slave_reg_read8(uint8_t reg);
uint8_t  hal_i2c_slave_reg_read8_bus(uint8_t bus, uint8_t reg);
uint16_t hal_i2c_slave_reg_read16(uint8_t reg);
uint16_t hal_i2c_slave_reg_read16_bus(uint8_t bus, uint8_t reg);

// Query address
uint8_t hal_i2c_slave_get_address(void);
uint8_t hal_i2c_slave_get_address_bus(uint8_t bus);

// Backend-observed activity counter; see the target notes below.
// Useful for detecting live bus activity without polling reg_write return values.
// Resets on init. Wraps at UINT32_MAX. Thread-safe (atomic).
uint32_t hal_i2c_slave_get_transaction_count(void);
uint32_t hal_i2c_slave_get_transaction_count_bus(uint8_t bus);
```

Only bus values 0 and 1 are supported. Other values are programmer errors and
trigger `HAL_ASSERT` in checked builds. The status-returning block writer
returns `HAL_EINVAL` for an invalid bus. Its zero-length write permits NULL
data with an in-range register; other writes require the complete block to fit.

**Register map protocol (I2C):**
1. Master writes: `[reg_address]` - sets the register pointer
2. Master reads N bytes - slave responds with `regs[ptr], regs[ptr+1], ...`
3. Master writes: `[reg_address, data0, data1, ...]` - sets pointer, then writes data sequentially

- **impl/rp2040:** Native Pico SDK `hardware/i2c.h` peripheral mode on I2C0/I2C1 plus `hardware/irq.h` event handling. RX FIFO, read-request, START and STOP/TX-abort interrupts drive the register-map protocol directly.
- **impl/stm32g474:** Register-level I2C v2 target mode on I2C1/I2C2. The backend selects HSI16 as the kernel clock and configures SDA/SCL alternate functions, own-address match, conservative `TIMINGR`, RX/TX/ADDR/STOP/NACK/error interrupts, TXDR flush on NACK/STOP, and serves the same register-map protocol from I2C EV/ER IRQ handlers.
- **impl/esp32:** ESP-IDF I2C target devices on controller 0/1. Receive/request
  callbacks keep ISR work bounded and signal one FreeRTOS worker per active bus;
  the worker resets the TX FIFO or writes a register-map snapshot through the
  official target-mode driver. A new register-pointer write resets stale queued
  TX data before the next snapshot. Partial queue acceptance advances only the
  producer cursor portion that ESP-IDF accepted; the remaining queued bytes carry
  the wire-level cursor across STOP. An intervening pointer write is protected by
  a generation check. This backend's transaction counter records
  completed writes and accepted read-service requests. Deinit first closes ISR
  event admission, unregisters callbacks, drains the worker, destroys the driver
  to form the interrupt-lifetime barrier, and only then deletes worker
  synchronization objects.
- **impl/.mock:** direct register-map access; simulation helpers for master write/read.

**Thread safety:** `reg_write*` / `reg_read*` are thread-safe for normal task/core callers on hardware backends. The register map is protected by a short backend-local lock shared with bus callbacks/ISRs, so handlers do not take HAL mutexes in FreeRTOS builds. `init` / `deinit` must be serialized by the application during setup/teardown. Mock backend does not synchronize concurrent access.

Mock test functions:
```c
bool    hal_mock_i2c_slave_is_initialized(void);                                       // init state for bus 0
bool    hal_mock_i2c_slave_is_initialized_bus(uint8_t bus);
uint8_t hal_mock_i2c_slave_get_reg(uint8_t reg);                                       // read register directly (bus 0)
uint8_t hal_mock_i2c_slave_get_reg_bus(uint8_t bus, uint8_t reg);
void    hal_mock_i2c_slave_set_reg(uint8_t reg, uint8_t value);                         // write register directly (bus 0)
void    hal_mock_i2c_slave_set_reg_bus(uint8_t bus, uint8_t reg, uint8_t value);
uint8_t hal_mock_i2c_slave_get_reg_ptr(void);                                          // current pointer (bus 0)
uint8_t hal_mock_i2c_slave_get_reg_ptr_bus(uint8_t bus);
void    hal_mock_i2c_slave_simulate_receive(const uint8_t *data, int len);              // simulate master-write
void    hal_mock_i2c_slave_simulate_receive_bus(uint8_t bus, const uint8_t *data, int len);
int     hal_mock_i2c_slave_simulate_request(uint8_t *out_buf, int max_len);             // simulate master-read
int     hal_mock_i2c_slave_simulate_request_bus(uint8_t bus, uint8_t *out_buf, int max_len);
```

---

<a id="hal_swserial---software-uart--optional---hal_enable_swserial"></a>

## `hal_swserial` - software serial port  *(optional - `HAL_ENABLE_SWSERIAL`)*

Provide UART communication without using a hardware UART controller. RP2040/RP2350 use PIO and DMA; other platform implementations are described below.

UART frame-format constants for `config` are defined in `hal/serial/hal_uart_config.h`.

```c
#include <hal/serial/hal_uart_config.h>

// 5/6/7/8 data bits, N/E/O parity, 1/2 stop bits
HAL_UART_CFG_5N1  HAL_UART_CFG_6N1  HAL_UART_CFG_7N1  HAL_UART_CFG_8N1
HAL_UART_CFG_5N2  HAL_UART_CFG_6N2  HAL_UART_CFG_7N2  HAL_UART_CFG_8N2
HAL_UART_CFG_5E1  HAL_UART_CFG_6E1  HAL_UART_CFG_7E1  HAL_UART_CFG_8E1
HAL_UART_CFG_5E2  HAL_UART_CFG_6E2  HAL_UART_CFG_7E2  HAL_UART_CFG_8E2
HAL_UART_CFG_5O1  HAL_UART_CFG_6O1  HAL_UART_CFG_7O1  HAL_UART_CFG_8O1
HAL_UART_CFG_5O2  HAL_UART_CFG_6O2  HAL_UART_CFG_7O2  HAL_UART_CFG_8O2
```

Public configuration options have stable numeric values:

```c
#include <hal/serial/hal_swserial.h>

typedef hal_swserial_impl_t *hal_swserial_t;  // opaque handle

hal_status_t hal_swserial_create_ex(uint8_t rx_pin, uint8_t tx_pin,
                                    hal_swserial_t *out_handle);
hal_swserial_t hal_swserial_create(uint8_t rx_pin, uint8_t tx_pin);

hal_status_t hal_swserial_set_rx_ex(hal_swserial_t h, uint8_t rx_pin);
bool hal_swserial_set_rx(hal_swserial_t h, uint8_t rx_pin);
hal_status_t hal_swserial_set_tx_ex(hal_swserial_t h, uint8_t tx_pin);
bool hal_swserial_set_tx(hal_swserial_t h, uint8_t tx_pin);

hal_status_t hal_swserial_begin(hal_swserial_t h, uint32_t baud,
                                uint16_t config);  // e.g. HAL_UART_CFG_8N1
int  hal_swserial_available(hal_swserial_t h);

hal_status_t hal_swserial_read_ex(hal_swserial_t h, uint8_t *out_value);
int  hal_swserial_read(hal_swserial_t h);     // returns byte (0-255) or -1 if empty
hal_status_t hal_swserial_write_ex(hal_swserial_t h, const uint8_t *data,
                                   size_t len, size_t *out_written);
size_t hal_swserial_write(hal_swserial_t h, const uint8_t *data, size_t len);
hal_status_t hal_swserial_println_ex(hal_swserial_t h, const char *s,
                                     size_t *out_written);
size_t hal_swserial_println(hal_swserial_t h, const char *s);
hal_status_t hal_swserial_flush(hal_swserial_t h);  // block until TX complete
void hal_swserial_destroy(hal_swserial_t h);
```

New code should prefer the status forms. `create_ex()` reports `HAL_EINVAL`
for invalid/overlapping pins and `HAL_ENOMEM` when the instance or native
PIO/DMA resources are exhausted. Pin changes after `begin()` report
`HAL_ESTATE`; I/O before `begin()` reports `HAL_EUNINIT`; an empty
`read_ex()` reports `HAL_EAGAIN`. A zero-length `write_ex()` is valid even
with a NULL data pointer. The optional `out_written` from `println_ex()`
counts payload bytes only, excluding CRLF, to preserve the historical return
value.

`begin()` and `flush()` historically returned `void`; they now return
`hal_status_t` directly, so existing callers may continue to ignore the result.
The handle-, bool- and value-returning functions remain compatibility wrappers
over their adjacent status implementations. `available()` remains a cheap
polling getter (0 for an invalid or unstarted handle), and `destroy()` remains
infallible cleanup.

```c
hal_swserial_t port = NULL;
hal_status_t st = hal_swserial_create_ex(rx_pin, tx_pin, &port);
if (st == HAL_OK) {
    st = hal_swserial_begin(port, 9600, HAL_UART_CFG_8N1);
}

uint8_t byte = 0;
if (st == HAL_OK && hal_swserial_read_ex(port, &byte) == HAL_OK) {
    // consume byte
}
```

**impl/rp2040:** a native Pico SDK backend. Two PIO state machines perform RX and TX bit timing, and DMA transfers completed RX frames to a circular buffer. It does not execute a byte-long GPIO callback, delay loop or critical section. Every handle requires two free PIO state machines and one free DMA channel; the PIO programs are shared between handles on a PIO block.

**impl/stm32g474 / impl/.mock:** the shared HAL GPIO/timing/sync backend. The
mock also exposes deterministic RX/TX helpers for host tests.

Public operations are serialized by a per-instance HAL mutex. Create/destroy
should follow the project-wide setup/teardown serialization policy.

**Mock helpers:**
```c
void        hal_mock_swserial_push(hal_swserial_t h, const uint8_t *data, int len);
void        hal_mock_swserial_reset(hal_swserial_t h);
const char *hal_mock_swserial_last_write(hal_swserial_t h);
```

---

<a id="hal_uart---hardware-uart--optional---hal_enable_uart"></a>

## `hal_uart` - hardware serial port  *(optional - `HAL_ENABLE_UART`)*

Configure a hardware UART and read or write data. Available ports, synchronization, and interrupt-core ownership depend on the platform.

```c
#include <hal/serial/hal_uart.h>

typedef enum {
    HAL_UART_PORT_1 = 1,
    HAL_UART_PORT_2 = 2,
} hal_uart_port_t;

typedef hal_uart_impl_t *hal_uart_t;

typedef struct {
    // Receiver overruns; on STM32G474 also late receive DMA interrupts after
    // which bytes may be missing uncounted (see below).
    uint32_t rx_overrun;
    // Framing errors; STM32 noise errors are counted here too.
    uint32_t rx_framing;
    uint32_t rx_parity;
    // Explicit break condition when the backend exposes a break flag.
    uint32_t rx_break;
    uint32_t rx_buffer_overflow;
} hal_uart_error_counters_t;

hal_uart_t hal_uart_create(hal_uart_port_t port, uint8_t rx_pin, uint8_t tx_pin);
bool hal_uart_set_rx(hal_uart_t h, uint8_t rx_pin);
bool hal_uart_set_tx(hal_uart_t h, uint8_t tx_pin);
hal_status_t hal_uart_begin(hal_uart_t h, uint32_t baud, uint16_t config);
int  hal_uart_available(hal_uart_t h);
int  hal_uart_read(hal_uart_t h);
size_t hal_uart_write(hal_uart_t h, const uint8_t *data, size_t len);
size_t hal_uart_println(hal_uart_t h, const char *s);
hal_status_t hal_uart_flush(hal_uart_t h);   // block until TX complete
bool hal_uart_get_error_counters(hal_uart_t h,
                                 hal_uart_error_counters_t *counters);
void hal_uart_destroy(hal_uart_t h);

// Status-first bulk and non-blocking I/O.
hal_status_t hal_uart_read_bytes_ex(hal_uart_t h, uint8_t *out, size_t size,
                                    size_t *out_read);
hal_status_t hal_uart_try_write_ex(hal_uart_t h, const uint8_t *data,
                                   size_t len);
hal_status_t hal_uart_tx_free_ex(hal_uart_t h, size_t *out_free);
```

`hal_uart_begin()` and `hal_uart_flush()` are status-first (they replaced the
former `void` + `_ex` pair). The `bool`/value operations (`set_rx`, `set_tx`,
`read`, `write`, `println`, `get_error_counters`) keep their compatibility
signatures and each has an adjacent `_ex` status variant.

- `hal_uart_read_bytes_ex()` copies up to `size` received bytes without
  waiting: `HAL_OK` with the count, `HAL_EAGAIN` when nothing is waiting.
- `hal_uart_try_write_ex()` queues all `len` bytes or none and never waits:
  `HAL_EAGAIN` when the transmit queue lacks room, `HAL_EOVERFLOW` when `len`
  exceeds the whole queue. `hal_uart_tx_free_ex()` reports the room. Both are
  for loops that must not block (bridges, protocol pumps); STM32G474 and the
  mock implement them, RP2040 and ESP32-S3 return `HAL_EUNSUPPORTED`.
- `hal_uart_write_ex()` blocks until every byte is queued; on STM32G474 it
  gives up with `HAL_ETIMEOUT` (count in `out_written`) when the queue makes
  no progress for twice its drain time plus 100 ms.

- **impl/rp2040:** RP2040 SDK UART (`uart0` / `uart1`) with interrupt-driven RX.
  `hal_uart_begin()` installs and enables `UARTx_IRQ` in the calling core's NVIC,
  so that core becomes the UART RX IRQ's implicit owner. Repeating
  `hal_uart_begin()` and calling `hal_uart_destroy()` must occur on the same core
  that performed the successful begin. The current UART API does not record an
  owner for diagnostics and does not return `HAL_ESTATE` for a wrong-core
  lifecycle call; cross-core serialization by itself does not change that IRQ
  affinity requirement. In FreeRTOS/SMP builds, perform UART lifecycle operations
  from a task pinned to the intended core and do not migrate that task while the
  UART is active.
- **impl/stm32g474:** register-level USART1 (`PORT_1`, PCLK2) and USART2
  (`PORT_2`, PCLK1), both clocked from SYSCLK with 16x oversampling: rates
  from about 10 baud (through the USART prescaler) up to SYSCLK/16, divider
  rounded to the nearest step (3 Mbaud is within 0.6 % at 160 and 170 MHz).
  Other rates return `HAL_EUNSUPPORTED`.
  - Pins (AF7, pin id = port * 16 + number): `PORT_1` RX PA10, PB7, PC5, PE1;
    TX PA9, PB6, PC4, PE0, PG9. `PORT_2` RX PA3, PA15, PB4, PD6; TX PA2,
    PA14, PB3, PD5. Pass 255 for a direction that is not connected (TX-only or
    RX-only port); other pins are refused at create.
  - Reception runs on a circular DMA ring (DMA2 channel 1 / 3) of
    `HAL_UART_RX_BUFFER_SIZE` bytes with no CPU work per byte; reads take what
    the DMA wrote. When the reader falls more than a ring behind (minus 16
    bytes of margin), the older half is dropped and counted in
    `rx_buffer_overflow`; the newest half stays readable.
  - The half and full ring interrupts count the laps of the DMA. Held off
    (interrupts masked) for up to one and a half rings of line time (768
    bytes, 2.6 ms at 3 Mbaud with the default size), nothing is miscounted.
    Held off longer, whole rings may go by unseen: the reader still gets the
    newest bytes, but cannot count what was lost, so `rx_overrun` counts the
    event. The cycle counter bounds the bytes that could have arrived (after
    more than about 12 s without a read or a receive interrupt, the
    millisecond clock does, since the counter wraps), so a long mask raises
    the event even when little data came. Size the ring
    for the longest interrupt mask on the receive path, such as a flash
    erase in the same bank.
  - Transmission runs on DMA (DMA2 channel 2 / 4) from a queue of
    `HAL_UART_TX_BUFFER_SIZE` bytes; writes return once the bytes are queued.
    `hal_uart_flush()` waits for the last stop bit.
  - Frames of 7, 8 or 9 bits including parity: 7N, 8N, 6E/6O, 7E/7O, 8E/8O,
    with one or two stop bits. Other formats return `HAL_EUNSUPPORTED`. With
    parity, received bytes are masked to the data bits.
  - The USART interrupt counts ORE, FE, NE (as framing) and PE; a DMA bus
    error on reception counts as `rx_overrun`.
  - `PORT_2` is also the debug console (ST-LINK virtual COM port on the
    Nucleo). `hal_uart_begin()` takes USART2 over: `printf`, HAL logs,
    assertion text and the fault message write nothing while the handle is
    active (the fault record itself survives the reset).
    `hal_uart_destroy()` gives USART2 back and the console resumes at 115200.
  - Reading and writing lock separately per handle: a blocking write that
    waits for room does not hold up reads, and `hal_uart_try_write_ex()`
    returns `HAL_EAGAIN` while another writer holds the queue. A read
    preempted long enough for the DMA to come round onto the bytes it was
    copying drops them and counts them in `rx_buffer_overflow`.
  - A repeated `hal_uart_begin()` lets queued bytes leave at the old rate
    first; when they cannot leave within the drain time it returns
    `HAL_ETIMEOUT` and the port runs on unchanged.
- **impl/esp32:** HAL ports 1/2 map to ESP-IDF UART1/UART2; UART0 remains reserved
  from this HAL surface. Each active handle owns a 512-byte IDF RX buffer and a
  32-entry event queue used to accumulate overrun, buffer-overflow, break,
  framing, and parity counters. Public I/O is serialized by a per-instance mutex.
  The core that successfully calls `hal_uart_begin()` owns lifecycle teardown;
  wrong-core rebegin reports `HAL_ESTATE`, while wrong-core destroy asserts and
  leaves the handle active. Pin reassignment is accepted only before begin unless
  the pin value is unchanged.
- **impl/.mock:** ring buffer plus last-write capture; injectable via mock helpers.
- **Error counters:** cumulative since `hal_uart_begin()`; mock reset also clears them.

**Thread safety:** Portable callers should still serialize lifecycle and shared
handle use. ESP32-S3 serializes runtime I/O per instance, but that lock does not
replace its same-core lifecycle rule. RP2040 remains caller-serialized and its
same-core lifecycle rule also applies. STM32G474 locks reading and writing
separately per handle.

**Mock helpers:**
```c
void        hal_mock_uart_push(hal_uart_t h, const uint8_t *data, int len);
void        hal_mock_uart_reset(hal_uart_t h);
const char *hal_mock_uart_last_write(hal_uart_t h);
uint8_t     hal_mock_uart_get_rx_pin(hal_uart_t h);
uint8_t     hal_mock_uart_get_tx_pin(hal_uart_t h);

typedef void (*hal_mock_uart_write_cb_t)(hal_uart_t h, const char *text, void *user);
void        hal_mock_uart_set_write_callback(hal_uart_t h,
                                             hal_mock_uart_write_cb_t cb,
                                             void *user);
// hal_uart_try_write_ex() fills a modelled HAL_UART_TX_BUFFER_SIZE queue that
// only this call empties.
void        hal_mock_uart_drain_tx(hal_uart_t h, size_t bytes);
```

---

<a id="hal_onewire---1-wire-bus--optional---hal_enable_onewire"></a>

## `hal_onewire` - 1-Wire communication  *(optional - `HAL_ENABLE_ONEWIRE`)*

Read and write a 1-Wire bus through a single GPIO pin. Hardware implementations require an external pull-up resistor; the mock implementation supports scripted responses for tests.

Thread-safe wrapper for one 1-Wire bus bound to a single GPIO pin. Hardware
builds use the shared HAL-only bit-bang driver in
`src/hal/onewire/`; the mock backend keeps deterministic scripted
responses for host tests.

```c
#include <hal/onewire/hal_onewire.h>

typedef struct hal_onewire_impl_s *hal_onewire_t;

hal_onewire_t hal_onewire_init(uint8_t data_pin);
void          hal_onewire_deinit(hal_onewire_t h);

bool    hal_onewire_reset(hal_onewire_t h);
void    hal_onewire_select(hal_onewire_t h, const uint8_t rom[8]);
void    hal_onewire_skip(hal_onewire_t h);
void    hal_onewire_write(hal_onewire_t h, uint8_t value, bool power);
size_t  hal_onewire_write_bytes(hal_onewire_t h, const uint8_t *data,
                                uint16_t len, bool power);
uint8_t hal_onewire_read(hal_onewire_t h);
size_t  hal_onewire_read_bytes(hal_onewire_t h, uint8_t *out, uint16_t len);
void    hal_onewire_write_bit(hal_onewire_t h, uint8_t bit);
uint8_t hal_onewire_read_bit(hal_onewire_t h);
void    hal_onewire_depower(hal_onewire_t h);

void    hal_onewire_reset_search(hal_onewire_t h);
void    hal_onewire_target_search(hal_onewire_t h, uint8_t family_code);
bool    hal_onewire_search(hal_onewire_t h, uint8_t out_rom[8],
                           bool search_mode);
```

> **CRC helpers moved.** The Dallas/Maxim CRC-8 and CRC-16 routines that used to
> live here are now generic and live in `hal_crc.h`
> (`hal_crc8_maxim`, `hal_crc16_maxim`, `hal_crc16_maxim_check`). See
> [Utilities -> `hal_crc`](16_utilities.md).

- **impl/rp2040 + impl/stm32g474:** Both delegate to the same shared driver. The
  driver uses HAL GPIO input/output switching, `hal_delay_us()` slot timing and
  HAL critical sections around timing-sensitive sub-slots. An external 1-Wire
  pull-up is still expected, matching the original OneWire electrical model.
- **impl/.mock:** Scripted presence/read/search responses.

**Thread safety:** Hardware builds use a per-handle mutex and a shared bus
mutex around public operations. DS18B20 uses its own low-level driver instance
so multi-step scratchpad transactions remain atomic under the DS18B20 mutex.

---


---

*Next: [CAN and display](10_can_display.md)*
