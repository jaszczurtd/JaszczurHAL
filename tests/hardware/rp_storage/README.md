# RP native storage hardware test

`tests/hardware/rp_storage` validates native EEPROM and LittleFS on physical
RP2040/RP2350 hardware. It commits an EEPROM boot counter, formats and remounts
the LittleFS partition, resets through the watchdog, then verifies EEPROM
persistence and a LittleFS mount without another format.

Build and upload through the regular native workflow:

```sh
vscode/entry/jh-vscode build \
  --project tests/hardware/rp_storage \
  --assembly pico
vscode/entry/jh-vscode upload \
  --project tests/hardware/rp_storage \
  --assembly pico \
  --port /dev/serial/by-id/<device>
```

Run the verifier:

```sh
scripts/jh fixture verify rp_storage \
  --port /dev/serial/by-id/<device>
```

The verifier waits up to 20 s for each answer and as long for the port to
return after the watchdog reset; `--timeout-ms` sets both. The command exits
with 1 when a report differs from the expected one and with 3 when no report
arrives in time or the device does not come back. On Windows run
`.\scripts\jh.ps1` with the `COM` port.

`device_tree.json` describes the hardware of every assembly: `pico` for Pico,
`pico2-arm` and `pico2-riscv` for Pico 2. The test needs only the board. For
Pico 2 use `--assembly pico2-arm` or `--assembly pico2-riscv`.
