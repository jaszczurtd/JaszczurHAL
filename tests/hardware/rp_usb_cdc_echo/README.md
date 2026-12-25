# RP USB CDC hardware test

`tests/hardware/rp_usb_cdc_echo` validates the native RP TinyUSB owner on a
physical Pico or Pico 2, including the RP2350 ARM and RISC-V targets. The
firmware echoes arbitrary CDC bytes and toggles the board LED after each fully
echoed USB receive block. It also runs a 4 s hardware watchdog fed from the
application loop, so any transport path that blocks the loop shows up as a
reset.

Build and perform the first BOOTSEL upload:

```sh
vscode/entry/jh-vscode build \
  --project tests/hardware/rp_usb_cdc_echo \
  --assembly pico
vscode/entry/jh-vscode upload-uf2 \
  --project tests/hardware/rp_usb_cdc_echo \
  --assembly pico
```

`device_tree.json` describes the hardware of every assembly: `pico` for Pico,
`pico2-arm` and `pico2-riscv` for Pico 2, `picow` for Pico W and `pico2w` for
Pico 2 W. The test needs only the board; pass the matching key to
`--assembly`.

When another board is already in BOOTSEL, target-neutral `upload` snapshots the
existing drives before the 1200-bps touch and writes only to the newly appeared
drive.

Validate data integrity, delayed host reads, throughput, close/reopen, and
the DTR-stuck uptime window:

```sh
scripts/jh fixture verify rp_usb_cdc_echo \
  --port /dev/serial/by-id/<device>
```

The echo phases send 4 KiB, then 256 KiB (`--size`) with a 750 ms read pause
(`--pause-ms`), and 16 KiB after a reopen. Writing a payload may take 10 s,
and its echo must be back 20 s after the pause (`--timeout-ms`); the port
gets one try to open again. The command exits with 1 when an echo or a check
differs and with 3 when data or the port does not come back in time. Windows
cannot keep DTR raised on a closed port, so there run `.\scripts\jh.ps1` with
the `COM` port and `--dtr-stuck-ms 0`.

The final `dtr_stuck_uptime` phase reproduces a Linux terminal that clears
`HUPCL` and closes the port: DTR stays asserted while nobody reads. The
verifier first switches the firmware into chatter mode (`JH:DTRSTUCK\n` on the
CDC input), where it emits a `JHDTR uptime_ms=... wdt_reboot=... seq=...`
debug line every 20 ms and toggles the LED every 25 lines. It then closes the
port with `HUPCL` cleared, waits 65 s (`--dtr-stuck-ms 65000`, `0` skips the
phase), reopens, and requires the newest reported uptime to span the whole
window with `wdt_reboot=0` - proof that blocked debug writes cannot starve
the watchdog. `JH:ECHO\n` switches the firmware back to echo mode and a
closing echo exchange confirms the transport recovered.

`--identity` adds a phase that resets the board. `JH:IDENTITY\n` on the CDC
input answers with a `JHID serial=... len=... uid=... reset=... wdt=...` line:
the serial number must be the USB serial number of the port (the flash unique
id, 8 bytes) and equal the UID. `JH:RESET\n` then restarts the board through
`hal_system_reset()`; once the port is back, the next boot must report
`SOFT`.

After the first flash, the target-neutral `upload` action must enter BOOTSEL
through the 1200-bps DTR touch and return with the same CDC identity:

```sh
vscode/entry/jh-vscode upload \
  --project tests/hardware/rp_usb_cdc_echo \
  --assembly pico \
  --port /dev/serial/by-id/<device>
```

Use an explicit stable by-id port when multiple compatible boards are
connected. The workflow intentionally refuses to guess between two verified
ports.

## Linux runtime suspend and resume

Close every process holding the CDC port. Set `USB_DEVICE_SYSFS` to the USB
device node, not its interface node (for example,
`/sys/bus/usb/devices/3-4.1.4`):

```sh
printf '0\n' |
  sudo tee "$USB_DEVICE_SYSFS/power/autosuspend_delay_ms" >/dev/null
printf 'auto\n' |
  sudo tee "$USB_DEVICE_SYSFS/power/control" >/dev/null
sleep 3
cat "$USB_DEVICE_SYSFS/power/runtime_status"

printf 'on\n' |
  sudo tee "$USB_DEVICE_SYSFS/power/control" >/dev/null
sleep 1
cat "$USB_DEVICE_SYSFS/power/runtime_status"
```

The expected states are `suspended` and then `active`. Run the
verifier again after resume, then restore the original
`autosuspend_delay_ms` and `control` values.
