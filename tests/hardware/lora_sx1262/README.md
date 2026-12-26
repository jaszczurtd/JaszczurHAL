# SX1262 LoRa hardware tests

Two procedures use this directory: raw packets between two radios, and the command router over a reliable LoRa link.

## Raw packets

`tests/hardware/lora_sx1262` uses the buildable
[`27_lora_point_to_point`](../../../examples/27_lora_point_to_point/) firmware and
two radios in the same band. It validates initialization, bidirectional
over-the-air packets, sequence continuity, DIO1-driven asynchronous callbacks,
IRQ/cancel diagnostics, RSSI/SNR metadata, sleep/wake and radio destroy/create
reinitialization.

A passing run does not on its own prove that the DIO1 interrupt fires: the
provider also polls the DIO1 level, so the link keeps working when the interrupt
is dead. To isolate the interrupt, build with the level poll removed and confirm
the link still runs.

In assemblies with a GPIO status LED, a solid LED indicates transmit activity
and a 120 ms pulse confirms a received packet.

Do not pair an LF device with an HF device. Confirm the labels on both radios
and antennas, connect the correct antenna before power-up, use 3.3 V I/O and
comply with local spectrum, power and duty-cycle rules.

### LF pair: two RP2040-LoRa-LF boards

Build and upload the initiator to the first board, then build and upload the
responder to the second board:

```bash
vscode/entry/jh-vscode build \
  --project examples/27_lora_point_to_point \
  --assembly rp2040-lora-lf
vscode/entry/jh-vscode upload \
  --project examples/27_lora_point_to_point \
  --assembly rp2040-lora-lf \
  --port /dev/serial/by-id/<lf-initiator>

vscode/entry/jh-vscode build \
  --project examples/27_lora_point_to_point \
  --assembly rp2040-lora-lf --variant RESPONDER
vscode/entry/jh-vscode upload \
  --project examples/27_lora_point_to_point \
  --assembly rp2040-lora-lf --variant RESPONDER \
  --port /dev/serial/by-id/<lf-responder>
```

The firmware deliberately uses 434.0 MHz for this fixture; this is a test
configuration, not a universal regulatory preset.

### HF pair: external Core1262-HF on RP2040 and STM32G474

Wire both modules as in the example README; the example's `device_tree.json`
holds that wiring in its `pico-core1262-hf` and `nucleo-core1262-hf`
assemblies. Build the Pico as initiator and the NUCLEO-G474RE as responder (or
reverse both roles):

```bash
vscode/entry/jh-vscode build \
  --project examples/27_lora_point_to_point \
  --assembly pico-core1262-hf
vscode/entry/jh-vscode build \
  --project examples/27_lora_point_to_point \
  --assembly nucleo-core1262-hf --variant RESPONDER
```

Both Core1262-HF devices use the same module electrical profile and EU868
technical configuration. The module facts come from the HAL component type
`waveshare,core1262-hf`, the same data `hal_lora_sx126x_core1262_hf_defaults()`
returns; the host wiring belongs to the example's assemblies. The Nucleo
wiring uses SPI2 on PB13/PB14/PB15 and leaves LD2/`HAL_LED_BUILTIN` on PA5.

Before an OTA run, the no-transmit probe may be built and uploaded on either
host with `--variant PROBE`. A pass verifies provider capabilities, explicit
calibration, current RSSI, CAD and standby without enabling the RF transmit
path.

### Verification

Run long enough to observe the automatic lifecycle probes at sequence 10 and
20:

```bash
scripts/jh fixture verify lora_sx1262_pair \
  --initiator-port /dev/serial/by-id/<initiator> \
  --responder-port /dev/serial/by-id/<responder>
```

The command reads both ports for 75 s (`--duration-ms`) and shows their lines
as they arrive. It exits with 0 for a pass, with 1 when a check fails and with
3 when a port fails or neither device reports anything. On Windows run
`.\scripts\jh.ps1` with the `COM` ports. Add `--json` for a result that can be
saved with the hardware report. Logs saved earlier can be checked with
`--initiator-log` and `--responder-log` instead of the two ports.

A pass requires at least five matched ping/pong sequences (`--minimum`),
packet metadata, the asynchronous event loop running on both radios, non-zero
IRQ/callback/cancel counters, `HAL_OK` sleep/wake and `HAL_OK`
reinitialization. The event loop counts as running once a radio prints its
start line or a completed transmission, which the firmware reports only from
that loop. The start line comes once at boot, usually before the port is open.
Then swap which physical device receives the `RESPONDER` build and repeat.

Repeat the gate for the two deterministic test combinations. The base and
`RESPONDER` variants use SF9/10 dBm; `SF7` and `RESPONDER_SF7` use SF7/6 dBm.
Do not assume that SF12/14 dBm is permitted. Both ends of a run must use the
matching variant family. Record module/antenna labels, exact wiring, firmware
revision, distance, packet counts, loss, RSSI/SNR range and the verifier JSON
in the private hardware report.

## Command router over LoRa

The `LINK` and `LINK_RESPONDER` variants of
[`27_lora_point_to_point`](../../../examples/27_lora_point_to_point/) attach
`hal_lora_commands` to one reliable link. The initiator sends a correlated
500-byte binary `echo` request; the responder dispatches it through the shared
router and returns the exact payload. Both encoded directions require three
plaintext link fragments with the default bounds.

The handler policy permits both `LORA_LINK` and `BLE_STREAM`. This gate supplies
only the LoRa adapter. The BLE source entry demonstrates that the route and
wire API are reusable by a later BLE adapter; it does not claim that such an
adapter is implemented.

For two integrated LF boards, build and upload opposite roles. When both
boards are already in BOOTSEL and therefore have no serial port, select each
drive explicitly:

```bash
vscode/entry/jh-vscode upload \
  --project examples/27_lora_point_to_point \
  --assembly rp2040-lora-lf --variant LINK \
  --bootsel-volume /dev/<initiator-partition>

vscode/entry/jh-vscode upload \
  --project examples/27_lora_point_to_point \
  --assembly rp2040-lora-lf --variant LINK_RESPONDER \
  --bootsel-volume /dev/<responder-partition>
```

After both CDC devices enumerate, use stable `/dev/serial/by-id/` paths and
capture at least three complete transactions:

```bash
scripts/jh fixture verify lora_sx1262_commands \
  --initiator-port /dev/serial/by-id/<command-initiator> \
  --responder-port /dev/serial/by-id/<command-responder>
```

`--duration-ms`, `--json`, the log options and the exit codes work as for the
raw packets. `--minimum` asks for more than three transactions; a lower number
is rejected.

A pass requires the expected role marker from both devices and no `JHCMD1`
error or timeout. For at least three nonzero request identifiers, the
initiator request, responder handler and initiator response must agree on the
500-byte length, CRC-32 and three-fragment count. The handler peer and response
source must be `0x1001` and `0x1002`, respectively; both session identifiers
must match their role's nonzero `READY` value. The plaintext security flags
must be zero, RSSI must be in the negative LoRa range, SNR must be bounded, the
handler source must be `LORA_LINK`, handler calls must strictly increase, and
the final status and byte comparison must both succeed.

Swap the two physical devices' roles and repeat. Record their module and
antenna labels, firmware revision, distance, matched request identifiers,
RSSI/SNR range and verifier JSON only in the private hardware report. The
434.0 MHz fixture settings are technical test values; connect the LF antennas
and follow the local spectrum, power and duty-cycle requirements.
