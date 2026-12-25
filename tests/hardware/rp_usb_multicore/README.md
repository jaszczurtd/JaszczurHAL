# RP multicore USB hardware test

`tests/hardware/rp_usb_multicore` starts one CDC producer on each RP core. Both
producers write 4096 independently numbered and checksummed records through
`hal_usb` while the host verifies record boundaries, integrity, completeness,
producer affinity, and the final HAL status. A malformed line detects
byte-level interleaving between concurrent writes.

Build and upload the bare-metal RP2040 variant:

```sh
vscode/entry/jh-vscode build \
  --project tests/hardware/rp_usb_multicore \
  --assembly pico
vscode/entry/jh-vscode upload \
  --project tests/hardware/rp_usb_multicore \
  --assembly pico \
  --port /dev/serial/by-id/<device>
scripts/jh fixture verify rp_usb_multicore \
  --port /dev/serial/by-id/<device> \
  --target rp2040 --board pico --runtime baremetal
```

`device_tree.json` describes the hardware of every assembly: `pico` for Pico,
`pico2-arm` and `pico2-riscv` for Pico 2. The test needs only the board. For
Pico 2 build with `--assembly pico2-arm` or `--assembly pico2-riscv` and pass
`--target rp2350-arm` or `--target rp2350-riscv` with `--board pico2` to the
verifier. Add `--variant FREERTOS` to build and upload commands and use
`--runtime freertos` for the FreeRTOS SMP run.

`--records` (4096 by default, at most 1000000) must match
`JH_USB_MULTICORE_RECORDS` in the firmware build. The verifier gives every
record and the result 60 s, counted from the command it sends once the port
settles; `--timeout-ms` changes that. The command exits with 1 when a record
or the result differs from the expected one and with 3 when the result does
not arrive in time. On Windows run `.\scripts\jh.ps1` with the `COM` port.
