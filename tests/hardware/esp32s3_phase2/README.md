# ESP32-S3 Phase 2 hardware test

`tests/hardware/esp32s3_phase2` validates the Phase 2 peripheral HAL on the
`waveshare-esp32-s3-zero` profile. It needs only the board's native USB cable;
no external sensor, jumper, or SPI/I2C device is required.

The firmware checks:

- system time, architecture, UID, heap, die temperature, watchdog, retained-
  fault boundary, and the enabled FreeRTOS stack-guard behavior;
- FreeRTOS mutexes, critical sections, and `app_task0`/`app_task1` affinity on
  cores 0/1;
- GPIO input with pull-up, output/readback, and a same-owner reconfigured GPIO
  interrupt;
- context-aware GPIO interrupts: one handler serving two pins reaches its own
  context and reports its own pin, a context-free callback replaces it on one
  pin and back, and detaching silences both;
- 12-bit ADC readings driven apart by the GPIO's internal pull-down/pull-up;
- hardware UART1 TX/RX through one GPIO-matrix loopback pin;
- I2C master bus clear, initialization, and a complete address scan (zero
  discovered devices is valid for an unwired board);
- SPI2 master transactions, blocking DMA, and the synchronous async-DMA
  fallback without assuming received data from an absent slave;
- managed dedicated-pool GPTimer pause/resume, repeated ISR callbacks, and
  teardown;
- bidirectional debug traffic over the startup console's native USB
  Serial/JTAG VFS.

`device_tree.json` describes the pins of the one assembly, `esp32s3-zero`, and
the table below repeats them. Nothing needs to be connected to them.

| Check | In `device_tree.json` | GPIO |
|---|---|---|
| output, readback and interrupt | node `gpioSmoke` | 18 |
| context-aware interrupts | nodes `ctxA`, `ctxB` | 13, 14 |
| input with pull-up | node `gpioInput`, on the BOOT button line (net `boot`) | 0 |
| ADC | node `adc` | 3 |
| UART1 loopback | bus `loopUart`, TX only: TX and RX meet inside the GPIO matrix | 17 |
| I2C, 100 kHz | bus `i2c`, SDA / SCL | 8 / 9 |
| SPI2, 2 MHz | bus `spi`, MISO / MOSI / SCK | 10 / 11 / 12 |

Build and materialize the relocatable artifact manifest:

```bash
scripts/jh esp build --root . \
  --project tests/hardware/esp32s3_phase2 \
  --assembly esp32s3-zero \
  --name jh_esp32_phase2_hardware \
  --clean

scripts/jh esp artifacts --root . \
  --project tests/hardware/esp32s3_phase2 \
  --assembly esp32s3-zero \
  --name jh_esp32_phase2_hardware
```

Use the stable `/dev/serial/by-id/...` alias of the board on Linux (or its COM
port on Windows) for both flash and verification:

```bash
scripts/jh esp flash --root . \
  --project tests/hardware/esp32s3_phase2 \
  --assembly esp32s3-zero \
  --name jh_esp32_phase2_hardware \
  --port /dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_SERIAL-if00

scripts/jh fixture verify esp32s3_phase2 --root . --assembly esp32s3-zero \
  --port /dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_SERIAL-if00
```

The verifier sends `PING` every half second and accepts only a complete
`status=PASS` report. It compares the report with the target and board of the
assembly, the task cores of the target descriptor and the `ctxA` and `ctxB`
pins of `device_tree.json`. A missing callback, wrong core, stalled RX path,
out-of-range ADC result, or failed peripheral status therefore cannot be
reported as a successful smoke test.

Like the Phase 1 verifier, it keeps DTR and RTS low and waits for the port
after an upload; `--timeout-ms` defaults to 45 s. The command exits with 1
when no report passes or the passing one fails a check, and with 3 when no
report arrives. On Windows run `.\scripts\jh.ps1` with the `COM` port.

The fixture intentionally does not call `hal_enter_bootloader()`: successful
download-mode entry resets the MCU and requires a separate reconnect/recovery
test. The `tests/fixtures/esp32s3_phase3` project covers its symbol at compile
and link time; the reset itself needs a separate hardware test.

## Hardware coverage

The fixture passes on the Waveshare ESP32-S3-Zero, including the dedicated
timer pool, the stack-guard checks and the context-aware GPIO interrupts.

Outside this fixture, these areas still need hardware tests: the I2C target
role, PWM and PWM_FREQ, RMT/RGB, PCNT, entry into download mode, deliberate
stack and fault injection, and recovery of the fault record kept across a
reset.
