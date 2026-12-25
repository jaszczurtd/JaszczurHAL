# RP flash transaction hardware test

`tests/hardware/rp_flash_transaction` validates the native RP flash
coordinator on a physical Pico or Pico 2. It runs RAM-resident operations from
both cores, checks that a busy RAM-to-RAM DMA channel is tolerated while a
channel reading the XIP window is refused, rejects XIP callbacks, checks
recursive-entry handling, mutates one flash sector, and verifies cleanup plus
recovery after an operation stops between erase and program.

A second command runs the load probe: a DMA ring and an ADC scan on ADC0-ADC2
(GPIO 26-28) keep running while the host writes junk into the CDC port, and
sixteen published `hal_kv` writes alternate between the cores. Guard words
behind the scan buffer and the block counter prove that the ring neither
stalls nor runs past its buffer while a core keeps interrupts masked for the
flash transaction. The status line reports the reset reason and the retained
fault record, so a crash in the previous run is named on the next query.

The probe owns the EEPROM/KV reservation at the end of the board flash and the
sector right below it. Do not run it on firmware that stores unrelated data
there. The board LED toggles once per KV write.

`device_tree.json` describes the hardware of every assembly: `pico` for Pico,
`pico2-arm` and `pico2-riscv` for Pico 2. Its nodes `adc0`-`adc2` are the
scanned inputs GPIO 26-28; the probe needs nothing connected to them.

Build and upload the bare-metal variant through the regular workflow. For
Pico 2 replace `pico` with `pico2-arm` or `pico2-riscv`:

```sh
vscode/entry/jh-vscode build \
  --project tests/hardware/rp_flash_transaction \
  --assembly pico
vscode/entry/jh-vscode upload \
  --project tests/hardware/rp_flash_transaction \
  --assembly pico \
  --port /dev/serial/by-id/<device>
```

For the FreeRTOS SMP run, add `--variant FREERTOS` to the same build and
upload commands. The variant defines `HAL_ENABLE_FREERTOS=1` and builds into
its own directory, so the bare-metal image stays as it is:

```sh
vscode/entry/jh-vscode upload \
  --project tests/hardware/rp_flash_transaction \
  --assembly pico --variant FREERTOS \
  --port /dev/serial/by-id/<device>
```

Run the verifier; it queries the status, runs the transaction probes, then
the load probe, and expects a clean fault record, running tasks and the same
reset reason after each phase:

```sh
scripts/jh fixture verify rp_flash_transaction \
  --port /dev/serial/by-id/<device>
```

The verifier waits up to 20 s for each answer and three times as long for the
load probe; `--timeout-ms` sets the wait for an answer. The command exits with
1 when a report differs from the expected one and with 3 when no report arrives
in time or the device drops off USB during the load probe. On Windows run
`.\scripts\jh.ps1` with the `COM` port.
