# ESP32-S3 Phase 1 hardware test

`tests/hardware/esp32s3_phase1` closes the target, board, build, flash, and
monitor plumbing for the Waveshare ESP32-S3-Zero SKU 25081. It intentionally
does not exercise the GPIO, serial, bus, networking, or storage HAL APIs
assigned to later phases.

`device_tree.json` describes the one assembly, `esp32s3-zero`: the board with
no external hardware. The firmware reports the exact generated target and board
identity, then checks the detected chip model, core count, physical flash size,
PSRAM initialization, and physical PSRAM size against the board registry.
`jh fixture verify esp32s3_phase1` takes the target and board of the assembly
from `device_tree.json`, reads its expectations from the same target and board
descriptors and waits for the repeated report on the native USB Serial/JTAG
port.

Use the stable `/dev/serial/by-id/` path when available. Build and validate the
artifacts through the production ESP-IDF runner:

```bash
scripts/jh esp build --root . \
  --project tests/hardware/esp32s3_phase1 \
  --assembly esp32s3-zero \
  --output .build/hardware/esp32s3_phase1 --clean
scripts/jh esp artifacts --root . \
  --project tests/hardware/esp32s3_phase1 \
  --assembly esp32s3-zero \
  --output .build/hardware/esp32s3_phase1
```

The same project is tracked as a `jh-vscode` ESP-IDF project. Set `PORT` to the
stable alias of the connected board, then build, refresh IntelliSense, upload,
and monitor through the public workflow:

```bash
PORT="/dev/serial/by-id/<Espressif-USB-Serial-JTAG-device>"
vscode/entry/jh-vscode config-dump \
  --project tests/hardware/esp32s3_phase1
vscode/entry/jh-vscode build \
  --project tests/hardware/esp32s3_phase1
vscode/entry/jh-vscode refresh-intellisense \
  --project tests/hardware/esp32s3_phase1
vscode/entry/jh-vscode upload \
  --project tests/hardware/esp32s3_phase1 --port "$PORT"
vscode/entry/jh-vscode monitor \
  --project tests/hardware/esp32s3_phase1 --port "$PORT" \
  --lock-policy replace-own
```

The selected device must match the board profile's USB Serial/JTAG VID/PID
`303a:1001`. To test upload handoff, leave the monitor running and invoke the
same `upload` command from a second terminal. The upload must release only this
project's monitor, flash the complete three-image manifest, reset the board,
and allow the monitor to reconnect.

Stop the monitor before running the standalone verifier because both commands
take exclusive ownership of the serial port:

```bash
scripts/jh fixture verify esp32s3_phase1 --root . --assembly esp32s3-zero \
  --port "$PORT"
```

A successful run reports the first heartbeat of `task0`, with a sequence of at
least one and `status=PASS`. The verifier keeps DTR and RTS low, so opening
the port does not reset the board, and waits for a port that is still away
after an upload. `--timeout-ms` (30 s by default) bounds the whole run. On
Windows run `.\scripts\jh.ps1` with the `COM` port.

`--report <file>` instead of `--port` checks the first report of a saved
monitor log. The command exits with 1 when the report differs from the
descriptors and with 3 when no heartbeat arrives in time, the log holds no
report or cannot be read.
