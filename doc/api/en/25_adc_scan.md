# Hardware-paced ADC scan

Enable `HAL_ENABLE_ADC_SCAN` and include `<hal/analog/hal_adc_scan.h>` to
sample a fixed set of pins continuously at a hardware-timed period. The
converter runs the pins one after another, DMA writes the results into the
two halves of a buffer you own, and the application only ever reads finished
blocks. Every sample has a known position in time, and the CPU never waits
for a conversion.

The following example uses RP GPIO26, GPIO28 and the internal temperature
sensor. Its pin numbers and timing comments apply to RP builds.

```c
static uint16_t blocks[2u * 400u * 3u] __attribute__((aligned(4)));

hal_adc_scan_config_t config = {0};
config.pins[0] = 26u;
config.pins[1] = 28u;
config.pins[2] = HAL_ADC_SCAN_PIN_TEMPERATURE;
config.pin_count = 3u;
config.conversion_period_ns = 4000u; /* each pin every 12 us */
config.buffer = blocks;
config.block_frames = 400u;          /* one block every 4.8 ms */
hal_status_t status = hal_adc_scan_start(&config);

/* In the application loop. */
hal_adc_scan_block_t block;
if (status == HAL_OK && hal_adc_scan_take(&block) == HAL_OK) {
    const uint8_t shunt = hal_adc_scan_pin_position(26u);
    for (uint32_t k = 0u; k < block.frames; ++k) {
        const uint16_t raw = block.samples[(k * block.pin_count) + shunt];
        /* k * hal_adc_scan_frame_period_ns() is the sample's offset. */
        (void)raw;
    }
}
```

For STM32G474, choose ADC1 pins using the HAL encoding, for example PA0 as
`0u` and PA1 as `1u`, and update the pin passed to
`hal_adc_scan_pin_position()`. Including temperature can lengthen the actual
frame period. For ESP32-S3, choose available ADC1 GPIOs, omit
`HAL_ADC_SCAN_PIN_TEMPERATURE`, adjust `pin_count` and the buffer, and request
at least 12000 ns per conversion. Read `hal_adc_scan_frame_period_ns()` for
the effective timing on each platform.

The `SCAN` variant of [13_adc](../../../examples/13_adc/) prints block
statistics on RP and STM32G474 targets.

## Blocks, positions and the marker

A frame holds one sample of every pin. Frames are laid out one after another
in a block, and the position of a pin inside a frame comes from
`hal_adc_scan_pin_position()`: the RP converter delivers its inputs in
ascending order whatever the configured order, STM32G474 and ESP32-S3 keep
the configured order. `hal_adc_scan_frame_period_ns()` is the time between two
samples of one pin as the converter actually runs; backends round the
requested conversion period up to what they can do.
The period getter reads an atomic snapshot without taking the scan mutex;
it returns zero after the scan stops.

`hal_adc_scan_take()` hands out the newest completed block once and returns
`HAL_EAGAIN` until the next one completes. The block stays valid until the
following block completes, so process or copy it within one block period; a
block a slow consumer never asked for is not queued, it only shows as a gap
in `sequence`. `hal_adc_scan_latest()` returns the newest sample of a pin,
from the block in progress when it already holds a full frame.

The optional `marker` hook runs at block completion and its result travels
with the block. On RP and STM32G474 that is inside the DMA interrupt on the
core that started the scan: a few loads at most, no HAL calls, no locks. Use
it to pair a block with something like a PWM counter. On ESP32-S3 the hook and
`completed_us` are taken by the task that collects the block: both `take()`
and `latest()` collect the driver's stream before answering, so the newest
sample is fresh whichever of them the application calls. The driver ring
holds two blocks of records, which is how long the application may look away
between two calls; the scan build makes the driver's interrupt IRAM-safe, so a
flash write (the cache off for tens of milliseconds) drops frames from the
ring but never stops the stream.

On RP the ring runs on the DMA alone: each data channel chains to a control
channel that resets the other channel's write pointer, so the CPU only
publishes finished blocks. A core that keeps interrupts masked for longer than
a block, for example during a flash transaction, loses blocks: the interrupt
then counts at most two of them into `sequence` and `completed_us` shows the
pause, but the ring never writes past its buffer. The scan takes four DMA
channels. On STM32G474 the circular DMA channel keeps the ring going the same
way; a late interrupt with both half-transfer flags pending publishes the half
the channel is not filling.

The optional `notify(notify_user, from_isr)` hook runs after completion
metadata is published. Use it only for a nonblocking task notification;
choose the ISR-safe API when `from_isr` is true. Do not call scan APIs, take
locks, format output or process samples in this hook. Its context must remain
alive until stop returns. RP and STM32 call it from the DMA interrupt; ESP32
calls it while a task collects the stream, so it does not replace polling
on ESP32. The mock calls it from the completion caller. A notification does
not extend the completed buffer's lifetime or queue skipped blocks.

## Ownership

Start and stop belong to one owner core; take and latest are serialized and
must not be called from an ISR. While a scan runs it owns the converter. On
RP and STM32G474 the DACless audio path and the scan exclude each other with
`HAL_EBUSY`, and `hal_adc_read()` of a scanned pin returns the newest scanned
sample instead of converting; a pin outside the scan reads 0 for the duration,
as it does under DACless. On ESP32-S3 the scan keeps ADC1 in continuous mode
and `hal_adc_read()` of a scanned pin is served the same way.

A scan may be stopped for one-shot conversions of other pins and started
again. Every scan begins with the first frame position: on RP the stop leaves
no sample in the converter FIFO and no armed DMA channel behind.

## Backend limits

| Target | Period | Pins | Notes |
| --- | --- | --- | --- |
| RP2040 / RP2350 | 2 us and up, whole 48 MHz cycles | up to 5 (GPIO26..29 and temperature) | four DMA channels, `DMA_IRQ_0` exclusively |
| STM32G474 | request at least 1 us; rounded up to a hardware sample-time step | up to 8 | ADC1 regular sequence, DMA1 channel 3 circular |
| ESP32-S3 | 12 us and up (83.3 kS/s) | ADC1 pads only, no temperature | ESP-IDF continuous driver |

On STM32G474, including the temperature sensor raises the sample time for
the sequence to at least 247.5 ADC cycles. With the 12.5 conversion cycles,
that is about 6.12 us per pin at a 42.5 MHz ADC clock, or 6.5 us at 40 MHz.
Read `hal_adc_scan_frame_period_ns()` for the resulting frame period.

`hal_adc_scan_start()` rejects periods below
`HAL_ADC_SCAN_MIN_CONVERSION_NS` (1000 ns) with `HAL_EINVAL` before calling
the backend. It reports `HAL_EUNSUPPORTED` for a period or pin the
backend cannot serve, `HAL_EBUSY` when the converter or the interrupt is
already taken, and `HAL_ENOMEM` when no DMA channel is free. Stop is
idempotent and releases everything, also after a failed start.

The RP2040, STM32G474 and ESP32-S3 backends are validated on hardware
(`tests/hardware/rp_flash_transaction`, `stm32_storage_scan` and
`esp32s3_adc_scan`); RP2350 hardware validation is still pending.
