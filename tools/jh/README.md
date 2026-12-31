# jh host CLI

*Also available in [Polish](README.pl.md).*

`jh json inspect` reads JSON, selects a value by JSON Pointer and optionally
writes or checks an output file. It uses the jhbase parser and file API.
`jh json validate` checks a document against the hardware schema subset,
including references between local files. `jh generate device-defaults` reads
the catalogue of HAL component types and writes or checks the generated
header of their defaults, and `jh generate features` does the same for the
header and CMake data of the HAL feature registry. `jh generate boards`
writes or checks the board files the repository keeps.
`scripts/jh generate all --root .`, and through it the pre-commit hook and the gate,
run these generators through the launcher described below. `jh config inspect` evaluates a project's `hal_project_config.h` as the
build reads it. `jh feature list` and `jh feature resolve` give the feature
registry and the features one build requests, resolved; `jh feature lint`
checks the feature requests of project headers and manifests. `jh board`
validates and lists the board registry and writes the configuration of one
build, and `jh clock` checks and lists the clock tree registry.
`jh firmware read` backs up a selected device's complete flash for reflashing.
`jh firmware upload` programs an STM32G474 ELF over OpenOCD.
`jh ota discover` lists devices that respond to JaszczurHAL OTA discovery.
It broadcasts on local IPv4 interfaces by default. Pass `--host <name|IPv4>`
for an explicit destination. `--port` and `--listen-port` default to UDP/8266.
`--listen-port 0` selects an ephemeral reply port, which the tool also uses if
access to the fixed port is denied or the port is busy. `--timeout-ms` sets the
reply window and defaults to 1000 ms. `--json` returns a versioned object with a
`devices` array, which is empty if no devices reply. Hostnames in replies
can contain spaces and UTF-8 characters.
`jh ota upload --file <path> --target <id> --host <name|IPv4>` sends a
built firmware image to a selected device. It signs RP `.ota` containers and
can save the signed bytes with `--output`. For ESP-IDF, supply the application
BIN. The command checks its application descriptor and chip ID before upload.
`--sha256` checks the input file against the build artifact manifest and
accepts uppercase and lowercase hex digits. `--slot-size` limits the RP
payload, excluding the container header, or the complete ESP-IDF BIN to
the advertised capacity. The password
comes from the variable named by `--password-env`. A device configured for
passwordless OTA requires an explicit `--allow-empty-password`. `--port`
and `--listen-port` default to UDP/8266 and TCP/8266 respectively. A
successful JSON result includes the device `address` and accepted `bytes`.
`jh target` lists the targets with a linkable library and their build facts;
`jh library` builds, installs and inspects that library, and `jh esp` builds
and revalidates ESP-IDF firmware. `jh compile` builds the firmware of a VS
Code project, or only plans or configures that build. `jh serial list` lists
serial ports with their USB identity, and `jh monitor` runs the persistent
serial monitor of the VS Code tasks; see
[Serial ports and monitor](#serial-ports-and-monitor).

Prepare the pinned host dependencies explicitly before configuring:

```sh
cmake -P scripts/jh_components.cmake -- component jhbase
cmake -P scripts/jh_components.cmake -- component utf8proc
cmake -P scripts/jh_components.cmake -- component pcre2
cmake -P scripts/jh_components.cmake -- component bearssl
```

The build also needs utf8proc, pinned by jhbase and prepared separately in
`third_party/utf8proc`: the type catalogue checks units as printable NFC text
through `jb::unicode`.

PCRE2 and BearSSL live in ignored checkouts selected by
`third_party/pcre2_version.conf` and `third_party/bearssl_version.conf`.
Configure and build verify their revision and cleanliness without downloading
or changing dependencies. The shared jhbase checker verifies origin and actual
source bytes, including edits hidden by Git index flags. PCRE2's unused
`deps/sljit` submodule must remain an empty directory. The executable statically
links PCRE2-8 without JIT and BearSSL, which `jh fixture` uses for TLS servers
and test certificates.

Build from the JaszczurHAL checkout, with CMake 3.22 or later:

```sh
cmake -S tools/jh -B .build/jh -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
cmake --build .build/jh
ctest --test-dir .build/jh --output-on-failure
```

On Windows, use a Visual Studio developer PowerShell. With Visual Studio 2026
the generator is `"Visual Studio 18 2026"`, which needs CMake 4.2 or newer:

```powershell
cmake -S tools/jh -B .build/jh -G "Visual Studio 17 2022" -A x64
cmake --build .build/jh --config Release
ctest --test-dir .build/jh -C Release --output-on-failure
```

`scripts/jh` (Linux) and `scripts/jh.ps1` (Windows, `-Arch x64|x86`) build
the tool on first use below `.build/host-tools/<variant>/<key>/bin` and run
it, rebuilding only when an input changed; the
[script reference](../../doc/api/en/00_scripts.md) describes the bootstrap.
The manual build below is the same project the launchers build.

This is a separate host project. It builds the same jhbase as the rest of the
HAL: the pinned `third_party/jhbase` checkout (`scripts/ensure_jhbase.sh`), or
the checkout named by the `JH_JHBASE_DIR` environment variable. It enables
`JHBASE_HOST` for that build and inherits nothing from a firmware build. The
`host` stage of `runalltests.sh` builds the tool and runs these checks.

On Linux, the resulting executable is `.build/jh/jh`; on Windows it is
`.build/jh/Release/jh.exe`. The following examples use `jh`
for that explicit executable:

```sh
jh --help
jh --version --json
jh json inspect --file tests/fixtures/device_tree/cases.json --pointer /cases/0/expected --json
jh json inspect --file input.json --pointer /limits/max --output result.json
jh json inspect --file input.json --pointer /limits/max --output result.json --check --json
jh json validate --file input.json --schema config/hardware/device_tree.schema.json --json
jh generate device-defaults --root . --check
jh generate device-defaults --root . --write --json
jh config inspect --header examples/13_adc/hal_project_config.h --define HAL_TARGET_RP2040 --json
```

Input paths are resolved against cwd captured once on entry. Windows arguments
come from `wmain` and are converted from UTF-16 to UTF-8. Options accept
`--name value` or `--name=value`; flags take no value. Unknown options, extra
command words and a repeated option that the help does not mark as repeatable
fail. `-h` and `-V` abbreviate help and version.
`--` ends option parsing. A value beginning with `--` needs `--name=value`.
An absent `--pointer` selects the root; names are not normalized to NFC.

Without `--json`, inspection prints the selected raw JSON followed by LF.
`--output` publishes those same bytes through the atomic file API, retaining
mtime if they match. It writes no value to stdout. `--check` requires
`--output`, compares bytes without changing anything and reports drift on
stderr. Input is limited to 16 MiB by default; `--max-bytes` accepts 0 through
64 MiB. Parsing also limits depth to 256, values to 1000000, children per
container to 100000, number tokens to 1 MiB and key comparisons to
`32 * max_bytes + 1 MiB` work units.

With `--json`, stdout contains one UTF-8 JSON object and LF. It includes
`formatVersion: 1`, `command` and symbolic `status`. Successful inspection
adds `source`, `pointer` and `value`; file output also adds `output`, `changed`
and `checkOnly`. Number tokens retain their exact spelling. Errors include a
message, the requested Pointer and, when available, source, byte offset, one-based line and byte
column, and the parser's `jsonError` code. Help and version also have JSON
results. Human diagnostics go to stderr.

Validation returns every selected error in Pointer order, comparing decimal
tokens numerically and other tokens by Unicode code point. The JSON result has
`command: "json.validate"`, `source`, `schema` and an `errors` array. Each error
contains `instancePointer`, `schemaUri`, `schemaPointer`, `reason` and `message`.
`schemaUri` percent-escapes filenames; rule locations refer to the actual
keyword after resolving `$ref`. Human errors
go to stderr; successful validation without `--json` writes nothing.

The supported keywords are those used by `config/hardware/*.schema.json`;
this is not a full JSON Schema implementation. Unknown keywords and unsupported
regex constructs fail explicitly. References use local file paths with forward
slashes, with percent-decoded JSON Pointer fragments. Network references are
unsupported. Regex uses UTF-8 search with LF newlines and Python-compatible
`\s`; the adapter accepts the production patterns, including lookahead and
`\uXXXX`. PCRE2 carries Unicode 17.0 data; whitespace expansion is explicit.
Classes such as `\w` and `\d`, backreferences and inline flags are unsupported.
POSIX character classes and an unescaped `]` immediately after `[` or `[^`
are also unsupported. Use `\]` for a literal closing bracket in a class.

Numbers compare exactly in `const`, `enum`, `uniqueItems`, numeric bounds and
`integer`. For example, `0.1` differs from `0.10000000000000001`; `1` equals
`1.0`, while `true` differs from `1`. This can change results compared with the
Python validator's binary64 rounding. Validation does not apply defaults or
normalize strings. Conversion to a target floating type remains a separate step.

Validation limits include 50 million work units, 64 nested schema evaluations,
100000 schema values across unique loaded documents, 64 MiB of schema input,
256 loaded files, 1024 retained errors,
1 MiB of diagnostic text, 8192-byte Pointers and 32768-byte document identities.
Decoded values are limited to 16 KiB and patterns to 4096 bytes. Regex has a
2 MiB allocation arena, a 1 MiB match heap limit, one million match steps and
depth 128. Exhaustion returns `HAL_EOVERFLOW` before publishing any error prefix.
The internal C API in [jh_json_schema.h](json/jh_json_schema.h) accepts caller-owned
scratch, custom limits and optional document/report callbacks.
Hardware resolution adds one root-schema scan per nesting level and instance
token to the work budget, up to 4294967295 units on both 32- and 64-bit hosts.
This accommodates larger device trees while keeping a finite validation budget. Exhaustion carries
the `JH-HW-SCHEMA` diagnostic code and exit code 4.

`jh_json_read_settings` in [jh_json_file.h](json/jh_json_file.h) reads VS Code files and project
manifests the way `load_json_file` of the Python tools does.
It accepts comments outside strings, the last value of a repeated name and
`NaN`/`Infinity`. A missing file reads as an empty object, and the root must
be an object. Numbers keep their original tokens. Unlike Python, it rejects a
`\u` escape of an unpaired surrogate, applies the parser limits (256 nested
containers, 100000 members each) and accepts an integer longer than the 4300
digits `int()` of Python 3.11+ allows. No `jh` command exposes it yet. The
`jh_settings` test checks the reader itself; `jh_settings_compat` compares it
with the CMake JSON reader on checkout files under `.vscode` outside
`tests/hardware` and checks explicit expectations for edge cases.


`jh repository files --root <checkout> --git <absolute-executable>` runs Git
without a shell through `jb::host`. It uses `-C <root> ls-files --cached
--others --exclude-standard -z`, inheriting the environment and the caller's
cwd. Raw stdout retains every byte, including NUL separators and POSIX
filenames outside UTF-8. Child stderr is forwarded. `--json` returns UTF-8
`paths`, `root`, and the process fields `started`, `exited`, `exitCode`,
`termSignal`, `nativeError`; a non-UTF-8 filename fails explicitly in this mode.
`--max-bytes` bounds captured path bytes in JSON mode with the same default
and ceiling as inspection. `--timeout-ms` accepts 0 through 4294967295;
zero waits indefinitely. SIGINT, SIGTERM or SIGHUP (Ctrl+C or Ctrl+Break on
Windows) requests cancellation and waits for process cleanup. Timeout exits with 124 and
cancellation with 130; other Git exit codes are retained. A failure to launch
or stream exits with 3 (4 for allocation or byte limits), and its JSON status
identifies the cause. These process
codes apply only to `repository files`.

Clients may pass `--json --json-version 1`. An unsupported major gives
`HAL_EUNSUPPORTED` and exit 2 before command execution, using the currently
supported result envelope. Omitting the option selects major 1. Within a
major, clients must ignore unknown fields; existing field meanings and types
are stable. A breaking change requires a new major.

## Serial ports and monitor

`jh serial list` lists the ports the VS Code runtime chooses from: on Linux
the existing `/dev/ttyACM*` and `/dev/ttyUSB*` devices, with their
`/dev/serial/by-id` names and USB metadata from sysfs, and on Windows the
`COMn` ports. Linux entries whose names are not UTF-8 are skipped, and so is
a directory that cannot be read. It reads metadata only and opens no port.
`--identity-json`
takes the project USB identity object (`usbVid`, `usbPid`, `usbManufacturer`,
`usbProduct`, `usbSerialNumber`, `usbInterface`, `usbLocation`, `byIdHint`)
and reports how each port matches it. The `--json` result has
`command: "serial.list"`, `platform` and a `ports` array. Each port has
`port`, `platform`, `aliases`, the known USB fields (`vid`, `pid`,
`serialNumber`, `manufacturer`, `product`, `interface`, `location`, `hwid`,
`description`, `platformIdentity`), `identityStatus` (`verified`, `mismatch`,
`missing-metadata` or `not-configured`), `identityScore`, `identityReason` and
`verifiedForProject`.

`jh serial list --identity-json <json> --verified` keeps matching ports and
sorts them by descending score, then by case-folded device name. Use
`jh serial check --port <port> --require-available --identity-json <json>`
to check a configured port or alias. On Linux, `--require-available` accepts
TTY devices, pseudo-terminal slaves and links to either. A bare name from
`aliases` refers to its link in `/dev/serial/by-id`, including when the
monitor or BOOTSEL opens the port. The JSON result includes the resolved port,
the decision and the USB record when one was used. A refusal exits 1.

`jh monitor` is the persistent serial monitor that the `monitor` actions of
`jh-vscode` start. It prints the lines a port sends until Ctrl+C. After a
disconnect or an upload it waits for the device and reconnects. It writes no
JSON result. The preferred port is `--port`; without it, `uploadPort` in
`.vscode/jaszczurhal.local.json` of the `--project` directory, otherwise the
first of `jaszczurhal.uploadPort`, `persistentSerialMonitor.port` and
`serial.port` set in its `.vscode/settings.json`.

- Without `--follow-identity`, the monitor opens the preferred port when it
  exists and otherwise waits for it. Without a preferred port, it opens the
  first listed port of the `--mode` class: `pico` (Raspberry Pi USB devices
  other than the debug probe, the default), `probe` (Raspberry Pi Debug Probe),
  `esp` (Espressif USB) or `any`.
- With `--follow-identity` and an identity from `--identity-json` or
  `--identity-token`, the monitor opens the preferred port only when it
  matches that identity. Otherwise it opens the single matching port, and it
  waits while no port or several ports match.

A busy port with `--lock-policy wait`, the default, is reported with the
processes that hold it, and the monitor tries again every second. `replace-own`,
also spelled `replace-any`, replaces only the JaszczurHAL monitor of the same
project and port, verified by its ownership marker. It asks that monitor to
release the port and terminates it if the same process still runs after 2 s.
Other holders are never stopped. Linux finds the holders with `fuser` and
`lsof`; on Windows only the PID of a verified marker is known.

While a port is open, the monitor keeps an ownership marker with its PID and
process start identity below `jaszczurhal-monitor` in the temporary directory. `jh-vscode upload`
uses the marker to ask the monitor to release the port. On Linux SIGUSR1 has
the same effect. The monitor reconnects when the uploader removes
`.vscode/.jh-upload-in-progress`. If the uploader exits unexpectedly, the
monitor or the next upload removes the stale marker after checking the PID
and process start identity. Older markers contain only a PID.

The monitor locks the port exclusively, sets DTR, clears RTS and, on Linux,
clears HUPCL so that closing the port does not reset the board. It waits
0.2 s and discards pending input. Like `serial.readline()`, it ends a line
when LF arrives or no byte comes for 0.5 s, and also after 1 MiB. CRLF and CR
inside a line break it like LF, invalid UTF-8 becomes U+FFFD and empty lines
are skipped. On a Windows console the
text is written as UTF-16, independently of the console code page.

Ctrl+C prints `Done.` and exits with 0, as does a monitor replaced by another
JaszczurHAL monitor. Invalid arguments exit with 2, and other failures exit
with a nonzero code and a diagnostic on stderr. SIGTERM and SIGHUP end the
process without removing its marker. The next monitor or upload removes the
marker after checking that the process has ended.

## Hardware fixture verifiers

`jh fixture verify <fixture> --port <port>` checks what the firmware of a
`tests/hardware` fixture reports over its serial port. Without a name, or
with an unknown one, it exits with 2 and lists the fixtures it knows. Each
fixture accepts only the options it uses: `--target`, `--board` and
`--runtime` name the target, board and runtime of the firmware, `--records`
the number of records it sends from each core, `--require-bus` fails the
skipped shared-bus check of `stm32_fdcan_canhat`, and `--timeout-ms` changes
how long the command waits for the report, which by default depends on the
fixture, up to 2147483647 ms.

The echo fixtures `rp_freertos_smp` and `rp_usb_cdc_echo` send `--size`
bytes and read nothing for the first `--pause-ms`. `--identity` lets
`rp_usb_cdc_echo` reset the board and compare its serial number with the one
`jh serial list` shows for the port. `--dtr-stuck-ms` sets how long that
fixture keeps the port closed with DTR raised; Windows cannot do that and
needs `0`, which skips the check. `stm32_uart` compares the serial number
with `--serial`, leaves out the board resets with `--skip-reset` and changes
the speed and frame of the open port as its checks go.

The port is locked exclusively. DTR and RTS go up as the RP and STM32
fixtures expect and stay low for the ESP32-S3 ones, whose USB Serial/JTAG
port would otherwise reset the chip. `esp32s3_network` resets the board that
way, because its firmware runs the suite once after a start. An ESP32-S3 port
that is not there yet, as right after an upload, is waited for within the
timeout, and one that fails during the run is opened again. Only
`esp32s3_network` ends with 3 then, because the checks that the board reported
meanwhile would be missing. After a fixture resets its board, the port is
opened again under the same name once the device is back.

The ESP32-S3 and STM32 fixtures report on their own: the command reads their
lines until a report passes or the timeout ends. The STM32 ones first drop
what the ST-LINK still holds from the image before an upload, until half a
second passes without data. A line of 4096 bytes without a newline is no
report and is skipped.

A fixture that checks the pins its firmware reports, or the descriptors of
its target and board, needs `--root` and `--assembly`. Before the port opens,
the command resolves `tests/hardware/<fixture>/device_tree.json` of the
`--root` checkout for that assembly, as `jh hardware resolve` does, and takes
the HAL pin numbers, the target and board ids and the descriptor values the
fixture compares from it. An unknown assembly, a device tree without one of
the pins or a descriptor without one of the values exits with 2.

`esp32s3_phase1` also takes `--report <path>` instead of `--port` and checks
the first report of a saved monitor log; a log without a report, or one that
cannot be read, exits with 3.

`lora_sx1262_pair` and `lora_sx1262_commands` check two devices at once and
take `--initiator-port` and `--responder-port` instead of `--port`. The
command reads both ports for `--duration-ms`, shows their lines on stderr as
they arrive and then compares what the devices reported. `--minimum` sets how
many complete exchanges a pass needs. Saved logs of both devices can be
checked with `--initiator-log` and `--responder-log`. When neither device
reports anything the fixture knows, the command exits with 3. Lines end with
LF, CRLF or CR; a line of 4096 bytes or more, from a port or a log, also ends
the command with 3 (`HAL_EOVERFLOW`). A record with a number the firmware
cannot print, such as an id past 32 bits, is damaged and fails the check.

`bluetooth_gamepad` leads a person through the steps of its check with prompts
on stderr. It reads the expected HID descriptor from
`tests/fixtures/bluetooth_gamepad` of the `--root` checkout and takes no
`--assembly`. A passing run writes its values to `--output` as a JSON file; a
path that cannot be written exits with 3 before the check starts, and when the
write fails after it, the report goes to stderr. `--resume-stability` repeats
only the last step, the 30-minute connection.

`bluetooth_stream` and `bluetooth_stream_commands` take no port: the host is
the BLE central of the board, through BlueZ on Linux. `--address` names the
device, or `--name` its alias. `--root` and `--assembly` give the target and
board the firmware must report, and `--runtime` its runtime;
`bluetooth_stream_commands` reads the assemblies of `examples/26_ble_stream`.
`--reconnects` sets the reconnect cycles, at least 50 for `bluetooth_stream`.
Its load is set by `--burst`, `--stream-seconds`, `--stream-rate`,
`--saturation-frames` and `--saturation-hold-ms`; the stream time and rate
take up to three decimal places, as in `--stream-rate 12.5`. A device found by
`--name` stays the device of every later connection of the run. Each BlueZ
connection has one `--timeout-ms` limit from discovery through notification
setup, including retries. Each disconnect has its own limit. After a timeout
the verifier requests cleanup without waiting for another reply.
`bluetooth_stream` takes about eight minutes and shows progress on stderr.
The verifier exits with 3 if it cannot reach BlueZ.

`rp_ota` and `esp32s3_ota` update their board over WiFi while they ask it for
its state over the serial port. They discover and upload like `jh ota
discover` and `jh ota upload`, over UDP and TCP port 8266 or `--ota-port`, and
read the OTA password from the ignored header of the fixture in the `--root`
checkout. `--timeout-ms` limits the wait for each state of the board, not the
whole run. When the host cannot search for the board, for example because that
port is in use, the command exits with 3.

`rp_ota` needs `--assembly` and `--runtime`. It takes the build of that
assembly from `.build/hardware/rp_ota` of the checkout or from
`--artifact-dir`, and writes the images it packages and signs next to it. The
environment variable `JH_OTA_TEST_PASSWORD`, or the one `--password-env`
names, overrides the password. `--host` names the device when a broadcast does
not reach it or finds two. `--expected-gspi-hz` and `--expected-gspi-program`
change the expected clock of the wireless chip, `--status-only` stops after
the first status and needs neither a password nor a build, and `--coexistence`
also checks firmware that keeps BLE, WiFi and MQTT running during the update.

`esp32s3_ota` reads two ESP-IDF builds, `--image-a` and `--image-b` or
`.build/esp-idf/image-a` and `image-b` of the fixture, and compares each
application with its `jh_esp_idf_artifacts.json`. Besides the update it sends
faulty uploads that the board must refuse.

`esp32s3_network` is the other end of the board's network checks. The command
serves the ports that the firmware announces on the address the firmware was
built for, probes the servers of the board, and shows every serial line on
stderr. `--soak-seconds` keeps up traffic that long after the suite, beyond
the time of `--timeout-ms`. A port in use on the host exits with 3. The TLS
checks of the services suite need the certificates of `jh fixture prepare`.

`jh fixture prepare esp32s3_network --root <path> --host <IPv4>` creates them
for the address of the host: a server certificate and its key in `.tls/` of
the fixture, and the CA certificates for the firmware in `net_test_tls.h`. Git
ignores these files. They are valid from the day before for `--valid-days`,
30 by default. The key is readable by its owner only, except on Windows, where
it gets the permissions of the directory. Build the firmware again after the
command, since the board trusts only the new CA.

The text output and the `--json` result (`command: "fixture.verify"`) give
`result` (`pass` or `fail`), the `message` of a failed check and the
reported `values`. A list of texts, such as the checks of
`stm32_fdcan_canhat`, is a JSON array and takes one line per item in the text
output; a list of numbers stays on one line there. Exit code 0 means the
expected report, 1 a different one, 2 invalid arguments and 3 a port that
cannot be opened or used. A report that does not arrive in time also exits
with 3 (`HAL_ETIMEOUT`), as does an answer to a command longer than 4096 bytes
without a newline (`HAL_EOVERFLOW`).

## BOOTSEL and UF2

`jh bootsel list --json` lists mounted and unmounted RP boot volumes. The
`bootsel` array holds candidate paths. Each entry in `bootselRecords` has
a device path, mount, volume GUID, label and filesystem when available.
`--bootsel-volume <id>` selects by mount path, Linux block path or Windows
volume GUID.

`jh bootsel validate --file firmware.uf2` checks block magic, payload size
and complete numbering for each family. A transfer for one RP2350 family
must finish before another RP2350 family starts. A universal file can
interleave RP2040 and RP2350 blocks because each chip reads its own sequence.
The only supported RP2-ignore block is picotool's RP2350-E10 workaround.
It may appear once before the RP2350 data, numbered separately as block
0 of 2. Counting it in the image can leave the board in BOOTSEL after copying.
Validation requires main flash data and excludes `NOT_MAIN_FLASH`,
`FILE_CONTAINER` and the workaround from that count.
The default input limit is 128 MiB. Both validation and upload accept
`--max-bytes` for larger files.

`jh bootsel upload --file firmware.uf2` writes the validated bytes to a
single boot volume under the file's own name and flushes the file before
reporting success. Before mounting or copying, it checks that the image has
a programmable 256-byte page tagged for the selected chip family. On RP2350,
the bootloader's partition table also controls acceptance of additional
family IDs. With `--port <port>`, the tool records the existing volumes,
requests BOOTSEL at 1200 bps and waits up to eight seconds for a new volume.
An explicit `--bootsel-volume` selects that device even if it was already
present. `--timeout-ms` sets the wait: with a port it must be positive, and
without one the default of zero looks for the volume once.

Pass `--identity-json` with the port to check the running device just before
the reset. Upload checks the file name before it opens the port, so a name the
FAT volume cannot hold never leaves the board waiting in BOOTSEL. Such a name
contains a control character or one of `" * / : < > ? \ |`, ends with a space
or a dot, is not UTF-8 or, on Windows, is a reserved device name such as
`NUL.uf2`. An unsafe selection
exits 4; a transfer failure or an unusable name exits 6. On Linux, if only
the automounter directory identifies the volume, upload checks the FAT root
and the ROM's `INFO_UF2.TXT` before writing. When a board needs mounting,
`jh` calls `udisksctl` without prompting for a password. If the session lacks
mount permission, mount the board and retry. With util-linux before 2.37,
upload reads mounts from the older `MOUNTPOINT` column of `lsblk`.

## RP firmware artifacts

`jh artifact` prepares build outputs on the host. CMake runs these commands
after linking the RP application and bootloader.

```sh
scripts/jh artifact package-ota --file firmware.bin --output firmware.ota \
  --target rp2040 --program-offset "$PROGRAM_OFFSET" --generation 1 \
  --image-version 1.0.0
scripts/jh artifact check-uf2-range --file application.uf2 \
  --start "$FLASH_START" --end "$FLASH_END"
scripts/jh artifact merge-uf2 --boot bootloader.uf2 \
  --application application.uf2 --output firmware.uf2
```

`package-ota` accepts an application BIN up to 32 MiB for `rp2040`,
`rp2350-arm` or `rp2350-riscv`. Pass the build's program offset as a byte
offset from the flash base. The output is an unsigned OTA container.
`jh ota upload` signs it before transfer.

`check-uf2-range` and `merge-uf2` accept at most one RP2350-E10 block per
input UF2 file and up to 128 MiB per file. `check-uf2-range` requires the
first firmware page at `--start` and all pages, including E10, within the
region up to the exclusive `--end`.

`merge-uf2` combines the images in address order and rejects conflicting
pages and mixed firmware families. If both inputs contain an E10 block,
it keeps only the bootloader's block. It places E10 in the first firmware
sector, preserves real data at the same address and skips padding there.

On RP2350 A2, the ROM erases the sector addressed by E10. Current builds put
E10 at the image origin to protect EEPROM/KV. Rebuild older images before
uploading them to A2 if they use picotool's default flash-tail address.
`bootsel upload` copies the supplied image unchanged.
Use the [OTA workflow](../../doc/en/OTAWorkflow.md) to find the build layout.

## Hardware configuration

`jh hardware` reads a project's `device_tree.json` with the shared board,
clock, feature and type registries. All commands take `--root HAL_ROOT` and
`--config-dir PROJECT`; paths are relative to the invocation directory.

```sh
scripts/jh hardware list --root . --config-dir examples/01_core_runtime
scripts/jh hardware resolve --root . --config-dir PROJECT \
  --assembly ASSEMBLY --output-dir .build/project/generated
scripts/jh hardware finalize --root . --config-dir PROJECT \
  --hardware .build/project/generated/jh_hardware_resolved.json \
  --hardware-header .build/project/generated/jh_hardware.h \
  --output-dir .build/project/generated
```

`list` returns sorted assembly names, boards and targets. `select` applies
`--target` and `--assembly` without resolving bindings. `resolve` writes the
early header and the model, including input digests and a final newline in
the JSON file. `resolve --json` can
return the document and header without files; `--include-board` also returns
the selected board, definitions, components and pin numbers. `finalize`
checks the model, header and input digests, then evaluates the program with
`--variant` and repeated `--define NAME[=VALUE]`. It writes the late board
header, build/package CMake records, final JSON, link signature and depfile.
`--compiler CC` with repeated `--compiler-flag=FLAG` records compiler ABI and
structure layout. `identity` accepts the same selection and software options
and returns both digests without retaining outputs.

Outputs must be below `.build`, or the explicit `--output-root`. A failed
generation removes its stale outputs. Diagnostics retain `JH-HW-*` codes,
source paths, JSON Pointers and related locations; `--json` exposes these
fields. CMake builds use `cmake/jh_hardware_config.cmake`, including
`jh_resolve_hardware_header()` for the early header in host mock builds.
The [device tree specification](../../doc/en/device_tree_format.md) describes
selection, generated interfaces and identity inputs.

## STM32G474 upload

`jh firmware upload` programs an existing STM32G474 ELF over SWD. The
following command uses the Nucleo-G474RE configuration and an ST-LINK probe.

```sh
scripts/jh firmware upload --file path/to/firmware.elf \
  --interface interface/stlink.cfg --target-config target/stm32g4x.cfg \
  --serial PROBE_SERIAL --json
```

By default, `jh` looks for `openocd` on PATH. Use `--tool` to select another
executable and `--serial` to select a specific probe. Without `--serial`,
OpenOCD selects the probe. `--timeout-ms 0` is the default and waits for
OpenOCD to finish. The command stages a private copy of the ELF, verifies
the programmed data and restarts the target on success. Under `--json`,
OpenOCD logs go to stderr and the result goes to stdout.

## Writing RP flash data

`jh firmware write` loads a raw data file from the host into flash on an RP
device already in BOOTSEL. Select a non-OTA build. The linker map defines the
firmware extent and the program flash region. Every sector picotool will erase
must fit in that region, after the firmware and before the reserved flash tail.
`--dry-run` prints the planned picotool commands without accessing USB.

```sh
scripts/jh firmware write --root . --project path/to/project \
  --assembly name --serial DEVICE_SERIAL --dry-run --json
```

Without `--assembly`, `jh` checks the local VS Code project settings before the
project manifest. If both Release and Debug match, pass `--build-dir` to select
the completed build used on the device.
On a managed Windows host, it searches the project's CMake tree under the
configured `buildRoot`.

`jh_flash_data.json` in the selected build defines these settings. Numeric
values accept decimal integers and strings with decimal or `0x` numbers.

| Key | Meaning |
| --- | --- |
| `file` | Default data file, relative to the project. Override it with `--file` or a positional path relative to the current directory. |
| `address` | Default flash destination. Override it with `--address`. |
| `addressEnv` | Optional name of an environment variable that overrides `address` when set to a nonempty value. `--address` takes precedence. |
| `flashSize` | Flash capacity limit in bytes. `--flash-size` can override it within the physical flash size in the linker map. |
| `reservedTailSize` | Minimum reservation at the end of the selected flash capacity, in bytes. `--reserved-tail-size` can increase it. |
| `rebootEnv` | Optional name of an environment variable that disables reboot when set to `0`, `false`, `no`, or `off`, ignoring surrounding whitespace and case. `--reboot` and `--no-reboot` override it. The default is to reboot after verification. |

Pass `--tool` to select an executable by path or by name in `PATH`. Pass
`--host-environment` to select the executable in the record's `tools.picotool`
field. Both explicit options must resolve when supplied, and `--tool` takes
precedence. With neither option, `jh` discovers picotool automatically.
With `--json`, `deviceState` reports `unchanged` before a device action,
`bootsel` after a successful load including when verification fails, `running`
after a successful reboot, or `unknown` after a failed load or reboot that
started.

## Full flash backup

`jh firmware read` saves the complete reprogrammable flash as a raw binary:
bootloader, application, OTA slots, partitions, EEPROM/KV, filesystems and
unused bytes. Select a completed build and the device explicitly:

```sh
jh firmware read --project path/to/project --assembly assembly-name \
  --serial DEVICE_OR_PROBE_SERIAL --output backup.bin --json > backup.json
```

RP2040/RP2350 use picotool and its USB serial number. STM32G474 uses OpenOCD
and the probe's serial number. ESP32-S3 uses the selected ESP-IDF Python's
esptool; replace `--serial` with `--port PORT`. Prefer a stable `/dev/serial/by-id/`
path on Linux. The command never chooses the first connected device.

Automatic build discovery searches below `project/.build`. Use `--build-dir`
for builds stored elsewhere or when several builds match, and `--variant`
for a named variant. The native build must match the project and assembly;
the ESP build also checks its recorded project source hashes. Do not rebuild
or change the selected device while reading it. `--tool` accepts an executable
path relative to the invocation directory, an absolute path, or a name in
`PATH`. For ESP, use the interpreter inside the ESP-IDF virtual environment.
The command preserves symlinks in the chosen interpreter path. Without
`--tool`, it uses the build cache and searches only absolute `PATH` entries
for a bare executable name.

The physical range comes from the selected build. RP builds expose
`__jh_flash_device_start` and `__jh_flash_device_size` in `firmware.map`,
including flash reserved outside the application's region; rebuild older
RP firmware before using this command. STM combines its contiguous flash
regions, including EEPROM and LittleFS. ESP uses the build's explicit flash
capacity and validates its partition table. OpenOCD and esptool read the whole
detected flash; a length different from the build fails before publication.
The command does not use picotool's content-based flash-size guess.

`--address NUMBER --size NUMBER` selects a partial range within that physical
map. Both numbers accept decimal or `0x` notation. A dump is limited to 64 MiB;
metadata files to 16 MiB. Discovery stops after 512 directories or eight
levels and asks for `--build-dir`. An ESP build of another assembly is skipped
before reading its variant or artifacts.

The automatic timeout is at least 120000 ms. ESP gets 60000 ms plus the time
for 20 serial bits per requested byte at the selected baud rate, accounting
for UART framing and escaping. `--baud NUMBER` selects ESP baud (default
115200); native USB uses the same conservative budget. `--timeout-ms NUMBER`
overrides the automatic budget, and `--timeout-ms 0` waits indefinitely.
Ctrl+C cancels the reader. Tool output goes to stderr.

Before starting the reader, the command opens a temporary output file in
the destination directory and creates missing parents. It checks the exact
dump length before atomic publication. Reader failures preserve the previous
output. If publication fails after a complete read, the dump remains below
the selected build directory; the error names both the output and the
retained file. Copy that file before cleaning the build directory. Staging
files use mode 0600 on POSIX; Windows grants access to the current user.

Devices must be accessible to the selected reader. `--reset` permits picotool
to enter BOOTSEL through its reset interface, STM to reset before halting, and
ESP to enter its ROM loader and reset to the application afterward. RP
applications that only support a CDC 1200-bps touch must enter BOOTSEL first,
using that interface or the board's BOOTSEL button. Without `--reset`, RP and
ESP must already be in a readable bootloader state. STM halts briefly and
resumes. The JSON `deviceState` reports `bootsel`, `bootloader`, `running`,
`unchanged` or `unknown` after a failed/interrupted tool; it is not a live
application health check. A successful RP read leaves BOOTSEL.

Keep the JSON beside the binary. It includes `address`, `size`, `sha256`,
`flashAddress`, `flashSize`, `completeFlash`, `format: "bin"`, `restoreTool`
and `restoreAddress`. Only `completeFlash: true` denotes a complete flash
backup. Verify the size and SHA-256 before restoring. Restore with the named
tool, the recorded address and an explicit device selector:

| Target | Restore operation |
| --- | --- |
| RP | `picotool load backup.bin -t bin -o ADDRESS --ignore-partitions --verify --ser SERIAL`, then `picotool reboot --ser SERIAL` |
| STM | OpenOCD with the same interface/target files and `adapter serial SERIAL`; `init; reset halt; flash write_image erase backup.bin ADDRESS bin; verify_image backup.bin ADDRESS bin; reset run; shutdown` |
| ESP | ESP-IDF Python `-m esptool --chip esp32s3 --port PORT --after hard-reset write-flash --flash-mode keep --flash-freq keep --flash-size keep ADDRESS backup.bin` |

These restore operations write flash; `firmware read` itself only reads it.
The binary excludes RAM/PSRAM, ROM, OTP/eFuses and option bytes. It preserves
flash contents for restoration with the same device configuration; it does
not clone hardware identity, encryption keys or protection settings. Read
protection may prohibit a backup, and encrypted flash may only be usable on
the original device. The command does not unlock, erase or bypass protection.

Hardware verification is a separate, explicit procedure: select the device,
read the full flash, compare a second independent read and any known installed
image at its recorded offset, then restore the application's running state.
Host tests use small synthetic builds and reader substitutes; default CTest
and the gate do not access devices or hardware-test artifacts.

## Project configuration

`jh config inspect` evaluates the project's `hal_project_config.h`.
`--header <path>` names the header. A
missing file is an empty configuration. Each `--define NAME[=VALUE]`
predefines a macro, in order, as `-D` does. `--preinclude <path>` reads a
header first, the way a device tree build reads its generated `jh_hardware.h`.
The reader handles object-like and
function-like `#define`, `#undef`, the `#if` family with `defined` and integer
expressions, quoted `#include` relative to the including file, `#pragma once`
and `#error`. It ignores `#warning` and `#line`. The `jh_config` test checks
the reader in-process; `jh_config_preprocessor` compares it with the
preprocessor of a GCC or Clang compiler, also on every `hal_project_config.h`
of the checkout outside `tests/hardware`.

Without `--json` the command prints the defined macros as `#define` lines in
definition order and reports an `#error` on stderr. With `--json` the result
(`command: "config.inspect"`) has `header`, `preinclude`, the `files` read,
the `targets` of `JH_PROJECT_TARGETS`, the `variants` of `JH_PROJECT_VARIANTS`
with definitions in the `-D` form, the `macros` in definition order, the
header's own `features`, the `dependencies` (unknown identifiers that decide a
name), `directives` (every `#define` and `#undef` of the files read, in any
branch: `file`, `line`, `directive`, `name` and the `text` after the name) and
`error` (text and place of `#error`, or `null`). Each macro has `name`,
`body`, `source`, `functionLike`, `parameters`, `unresolved` (names its value
uses that the configuration does not define) and `integerState`: `value` with
`integer`, `none` when the build has no integer for it, `outOfRange`, or
`error` with `integerError` (`status`, `message`) when its value fails, such
as an invalid literal or a value over the limit below; only that macro fails.
A header that stops on `#error` is still a result, with exit code 0.

`jh config directives --file <path>` lists the `#define` and `#undef` of one
file in the same form without evaluating it, so also for a header the reader
rejects; a missing file gives an empty list.

`jh config cmake --root <HAL> --target <id> --output <file>` writes the
configuration of one build for CMake. `--config-dir <directory>` selects its
`hal_project_config.h`; without it, the command configures a library from
the target and definitions alone. An explicitly empty `--config-dir` is an
argument error (exit 2), for both `config build` and `config cmake`.
`--variant <id>` selects a declared
variant, repeated `--define NAME[=VALUE]` supplies extra definitions, and
`--hardware-header <file>` reads the generated hardware header first.
The command checks the selected target, variant and feature requests before
publishing the file, and preserves an identical output. The file is written
atomically through the output directory: a regular file or a missing one is
accepted, a symbolic link at the output path is refused with exit code 3
(the former Python command wrote through such a link). A feature removed
by the project header stays removed even if a variant requested it.

CMake calls this command directly. The entry points prepare `jh` before
configure; configure only verifies that the executable matches its sources.
Missing or stale tools produce a preparation command rather than a build
during configure. The generated file records all headers read, so changing
an included header triggers reconfigure.

`jh config build` accepts the same project selection and returns its model
with `--json`, without writing a CMake file or resolving feature requests.
The result contains `config` (the `config.inspect` model), `variant`,
`definitions`, `definitionSources`, `requestedFeatures` and `featureRequests`
(symbol, optional value and source for each request). You can supply target
facts with `--selector` and repeated `--required-feature` options. Otherwise,
`jh` reads them from `--root`. A header `#error` rejects a build and sets
`configurationRejected` in the JSON error. Other errors leave it false.
Diagnostics use the usual `jh:` prefix and status suffix.

Use `--header` to keep a relative path in diagnostics and definition
sources. You cannot combine it with `--config-dir`.

Integer arithmetic is signed and 64-bit. A literal or a result outside that
range in an operand a condition computes fails with `[JH-CFG-SCOPE] ... exceeds
the signed 64-bit range of jh` (`HAL_EOVERFLOW`, exit 4), where the Python
reader computes without limit; operands C does not compute are not checked. A
macro value outside the range reports `outOfRange` instead of a number. Like C,
and unlike the regular expressions of the Python reader, numbers and names are
ASCII: a non-ASCII decimal digit cannot be evaluated, and a directive name
followed by a non-ASCII character other than whitespace is rejected. A
condition nests at most 256 levels, macros expand through at most 1000 levels
and a file has at most 16 MiB. Expanding conditions and tracking the names a
value depends on visit at most 1000000 tokens per read, and each value the
command reports has 1000000 of its own, so one value never takes from another;
each macro is scanned once per dependency question, so the work follows the
size of the header, not the number of paths between its macros. A limit fails
with `HAL_EOVERFLOW` and exit 4; Python stops on its recursion limit there or
has no limit.

A rejected header exits with 2 and `HAL_ECONFIG`. The message is the
`[JH-CFG-*]` diagnostic of the Python reader; `code` holds its prefix and
`source` the file and line. Invalid UTF-8 and an octal literal with 8 or 9
give `HAL_EPROTO`, and an unreadable file exits with 3.

## Feature registry

`jh generate features --root <checkout> (--write | --check)` reads the HAL
feature registry: `config/features.schema.json` and every
`config/features/*.json` fragment in name order, hidden names included.
`--config-root` reads another configuration directory. Each file is read the
way `json.loads` reads it: the last value of a repeated name, `NaN` and
`Infinity` are accepted. It rejects comments. The command checks field
sets, symbol, domain and source path patterns, the managed dependencies
the schema lists, relations to
known symbols, no `implies` cycle, symmetric conflicts and no conflict inside
the closure of a symbol.

`--write` publishes `src/hal/generated/jh_hal_features.h` and
`cmake/generated/jh_hal_features.cmake` with mode 0644 and leaves identical
files untouched; `--check` compares them and prints a unified diff of at most
80 lines per file. Their paths come from `config/tooling/artifacts.json` and
are relative to `--output-root` (default `<root>`); an absolute path, a drive
or a `..` segment fails with exit code 2 before anything is written. The
registry and schema
digests are the SHA-256 of the compact JSON with sorted keys and ASCII escapes
that `json.dumps(sort_keys=True, ensure_ascii=True)` writes. With `--json`
the result has `command: "generate.features"`, `status` (`HAL_OK`, or
`HAL_ESTATE` for a missing or stale artifact), `root`, `config`, `output`,
`changed` (the number of files written or given mode 0644; with `--check`,
the number of files that differ) and `checkOnly`.

The command exits with 0 on success, 1 when `--check` finds drift, 2 for an
invalid registry or a registry file it cannot read or write, and 4 when memory
runs out. Unlike the Python generator, it rejects a `\u` escape of an unpaired
surrogate, reports a `kind` of an array or object as a regular finding where
Python stopped with a traceback, and keeps the spelling of a number with a
fraction or exponent in the schema digest, where Python would write the float.

`jh feature list` and `jh feature resolve` read the same registry, from
`--config-root` or `<root>/config`, and fail the same way. `feature list`
prints one line per symbol with its kind and domain. Its `--json` result
(`command: "feature.list"`) has `config`, `registryDigest`,
`registrySchemaDigest` and `features` in name order, each with `name`,
`domain`, `kind`, `implies`, `requires`, `conflicts`, `featureSources`,
`portableSources`, `dependencies`, `note` (`null` without one) and `closure`,
everything the symbol implies directly or through other symbols.

`feature resolve` resolves the features one build requests, as the HAL tools
do for a project configuration. Each `--request <SYMBOL[=VALUE]>` is one
request; the `--source` at the same position names where it comes from, and
without `--source` the requests are `command-line:--request[<n>]`. `--file
<path>` gives the requests in a JSON file instead, read like `json.loads`:
`{"requests": [{"request": "<SYMBOL[=VALUE]>", "source": "<text>"}]}`, each
object with exactly these two strings. The HAL tools use it, since sources
repeated on the command line outgrow the 32767 characters Windows allows.
`--target
<id>` adds each `--required-feature` of that target under the source
`target:<id>:requiredFeatures[<n>]`, unless the build requests it already.
`--context` names the configuration in findings (default `command line`).
The command prints the resolved symbols, one per line, and the findings on
stderr:

- `[JH-CFG-UNKNOWN]`, `[JH-CFG-VALUE]` (a value other than none or `1`) and
  `[JH-CFG-DERIVED]` for one request, after its source;
- `[JH-CFG-REDUNDANT]` for a symbol requested more than once,
  `[JH-CFG-REQUIRES]` and `[JH-CFG-CONFLICT]` for the resolved set, and
  `[JH-CFG-TARGET-REQUIRED]` when the build requests the `HAL_DISABLE_` twin
  of a required feature, after the context.

With `--json` the result (`command: "feature.resolve"`) has `config`,
`registryDigest`, `context`, `target` (`null` without one),
`requestedFeatures` (the valid explicit requests), `resolvedFeatures` (them,
the target's and what they imply), `resolvedFeaturesDigest` (SHA-256 of the
resolved names joined by line feeds), `provenance` (the sources of each
symbol) and `findings`. Exit code 1 means findings, with `status:
"HAL_ECONFIG"`; 2 an invalid registry, arguments or request file; 3 a request
file that cannot be read.

The commands list features in name order and preserve request sources
verbatim, including a leading `./` in a path.

`jh feature lint` checks the feature requests of projects against the same
registry. It reads every `hal_project_config.h` and
`.vscode/jaszczurhal.project.json` below each `--input-root` (a file root is
its own input; default `<root>`), skipping directories named `.build`, `.git`
or `third_party` or starting with `build`, links to directories, and
`tests/hardware` unless `--include-hardware-fixtures` is given. For a header
it checks every `#define` of a `HAL_ENABLE_*` or `HAL_DISABLE_*` name, in any
branch, and every definition of `JH_PROJECT_VARIANTS(X)`, with the request
findings of `feature resolve`; a header the project configuration reader
rejects is one finding with the reader's message, except for the fatal
allocation and limit failures below. A manifest is read like
`json.loads` reads it and gets the findings of `config manifest`. The command
prints the findings sorted, as `error:` (or `warning:` with `--report-only`),
and `linted <n> feature inputs: ...`. With `--json` the result
(`command: "feature.lint"`) has `config`, `reportOnly`, `inputs` and
`findings`. Exit code 1 means findings without `--report-only`; 2 an invalid
registry, a missing input root or a manifest that is not a JSON object.
Allocation or resource-limit failures stop the check with exit 4, including
with `--report-only`; these failures are not lint findings. The reader's
message, diagnostic code (including `JH-CFG-SCOPE`) and source (with a line
when available) are kept in stderr and the JSON error result.

`jh feature lint --root <checkout> --effective` also resolves each declared
target or assembly with its base
configuration and variants, excluding combinations rejected by `#error`.
The native batch shares the feature, board and hardware registries; it reads
project manifests and settings without loading local board-selection state.
`--resolution-output <path>` writes the deterministic configuration matrix,
including requested/resolved features, provenance and its digest. With
`--json`, `effectiveReport` and `effectiveFindings` carry these results.

`jh config manifest --file <path> [--label <text>]` reports the project
configuration a manifest carries although it belongs in
`hal_project_config.h`: the fields `variants` and `example`, and in
`cmake.cache` or `targetProfiles.<target>.cmake.cache` the key `JH_VARIANT`,
the keys `EXTRA_HAL_DEFINES`, `JH_EXTRA_DEFINES` and `JH_PROJECT_SOURCES` and
HAL feature symbols, each finding with `[JH-CFG-MANIFEST]` after the label
(default: the path). It reads the manifest as jh-vscode does: comments are
allowed and a missing file has no findings. `jh-vscode` and the examples
dispatcher check manifests through it. With `--json` the result
(`command: "config.manifest"`) has `file`, `label`, `exists` and `findings`;
exit code 1 means findings.

`jh feature lint` reports invalid UTF-8 and invalid octal literals in a
header. For errors in JSON input, both the lint and the registry reader
show the line, column and reason from jhbase.

## Board registry

`jh board validate --root <checkout>` checks the board registry below
`--boards-root` (default `<root>/boards`): `capabilities.json`, then every
`targets/*.json` and every `profiles/*.json` in name order, each read the way
`json.loads` reads it. Descriptors refer to registries below `--root`, which
the command reads too: the component registry
`config/tooling/board_components.json`, the feature registry and the clock
schemas. It checks exact fields, IDs and macros, capability bits, pin sets,
devices with their
roles and buses, CAN channels, components, USB identities, pin reservations,
clock inputs and sources, unique board IDs, profile IDs and selectors, and a
compatible default and source fallback board for every target. Diagnostics
use the format `<file>: <JSON path>: got <value>; expected
<rule>`. On success the command prints `validated <n> targets and <m>
boards`; with `--json` the result (`command: "board.validate"`) has
`boardsRoot`, `targets` and `boards` with the two counts.

`jh board list` checks the same registry and prints `target <id>` and
`board <id>` lines. Its `--json` result (`command: "board.list"`) has
`boardsRoot`, `targets` and `boards`, each entry with `id`, `path` and the
`descriptor` as read (a USB ID written as a `0x` string becomes its number,
in the same place), `capabilities`, `components` with `id`, `providers` and
`slot`, and the tables the generators use: `deviceRoles`, `canControllers`,
`canTransceivers`, `canChannelSignals`, `busDeviceKind` and
`singleEndpointDeviceKinds`. `jh board default --target <id>` prints the
default board of a known target; its `--json` result
(`command: "board.default"`) has `target` and `board`.

`jh generate boards --root <checkout> (--write | --check)` writes the three
board files the repository keeps, at the paths of
`config/tooling/artifacts.json` below `--output-root` (default `<root>`):
`jh_board_registry.h` with the profile enum and the capability bits,
`jh_board_fallback_config.h` with the selector rules and the facts of every
target and board for a build that has no generated configuration, and
`jh_board_components_registry.cmake` with the component catalogue for CMake.
The files follow the registry of `--boards-root`. `--write` creates missing
directories and prints `generated 3 board artifacts (<n> changed)`.
`--check` changes nothing and prints `verified 3 generated board artifacts`;
on drift it names each missing file, shows each stale one as a diff of at
most 120 lines and exits with 1.

`jh board config --root <checkout> --target <id>` writes the configuration of
one build for the board of `--board`, by default the target's default board:

- `jh_board_config.cmake` with the `JH_BOARD_*` variables CMake reads;
- `jh_board_config.h` with the `HAL_TARGET_*` and `HAL_BOARD_*` facts and the
  board definitions as macros;
- `jh_link_contract.h` with its definition and reference sources, the link
  signature of target, board and features;
- `jh_board_resolved.json` with the resolved build;
- `generation.d`, the JSON files the generation read below `--boards-root` and
  `<root>/config`.

`--feature` requests a HAL feature and may repeat; the requests resolve with
the required features of the target and everything they imply. `--define`
passes a build definition, which may not hold a generator expression, may
name a feature symbol only bare or with `=1`, and may not select the
`HAL_BOARD_PROFILE_*` or `HAL_CYW43_PROFILE_*` selector of another board.
`--output-dir` must lie below `--output-root`, or below the `.build`
directory next to `--boards-root` when there is none; that root must have a
`.build` component or lie below the directory in `JH_MANAGED_BUILD_ROOT`.
These paths and `--boards-root` resolve as Python's `Path.resolve()` does, so
outside Windows a symbolic link resolves before a `..` that follows it. The
command creates the directory, removes a `jh_board_registry.h` an older
generator left there and rewrites only the files that changed. Its `--json`
result (`command: "board.config"`) has `target`, `board`, `files` with the
text of all seven files, and `outputDir` and `changed` when it wrote them;
with `--json`, `--output-dir` is optional. `cmake/jh_board_profiles.cmake`
runs the command during configure, and the build configures again when a
file of `generation.d`, a new JSON file below either directory or the `jh`
executable changes.

The generated header gives the facts of the selected target: descriptor ID,
backend, MCU and subtype names, CPU description and core count, FPU presence
and total and usable RAM, and of the board `HAL_BOARD_EXPECTED_FLASH_BYTES`.
The board definitions appear the same way in
`jh_board_resolved.json.boardCompileDefinitions`,
`JH_BOARD_COMPILE_DEFINITIONS` and the header. The reference source keeps the
signature symbol with `constructor, used` on GCC and Clang, so a mismatch of
target, board or features stays a link error when the linker drops unused
sections.

`--file <path>` names a JSON object with the values a device tree assembly
owns: `board`, the board descriptor the assembly resolved; `headerDefinitions`
and `cmakeDefinitions`, the definitions in the header and on the compiler
command line; `components`; `headerPrelude`, lines that follow the includes of
`jh_board_config.h`; `generationExtra`, further inputs that end `generation.d`;
and `contractHash`, the digest in the signature symbol. An absent member keeps
the board's value.

The commands exit with 0 on success, 1 when `generate boards --check` finds
drift, 2 for an invalid registry, a registry file or `--file` they cannot
read, an unknown target or board, a rejected request or an output file they
cannot write, 3 when `board config` cannot resolve or create the output
directory or remove an older `jh_board_registry.h` from it, and 4 when memory
runs out.

`generation.d` lists the JSON files and any extra inputs. CMake records the
`jh` executable and its sources separately.

The commands accept in an integer field only a number
written without a fraction or exponent and within the signed 64-bit range.
They reject `true` and `false`, for example in a capability `bit`, where
Python took them as 1 and 0; the schema validator rejects them too. They also
reject `1.0`, which Python accepted where it compared the value, as in
`schemaVersion` or a pin ID, and which the schema validator treats as an
integer. Python also accepted larger integers, for example in memory sizes,
`cores` or `profileId`. The ranges of one pin set cover at most 65536 pins
(`expected a range within 65536 pins`), while Python expanded every range
into a set and ran out of memory on a large `last`. A USB `vid` or `pid` may
also be a string with `0x` and hexadecimal digits, which the script did not
accept ([board profile guide](../../doc/en/boards_profiles_howto.md)).

The commands list a set in a message in sorted order, where Python used its
set order, which changes from one run to the next. A value of the wrong type or a missing member is a regular message
where Python stopped with a `TypeError`, `KeyError` or `AttributeError`, and
a file that cannot be read gives `invalid JSON: cannot read input file`
instead of the operating system's error text.

## Clock registry

`jh clock check --root <checkout>` checks the clock trees of
`config/hardware/clocks/<target>.json` (`--clocks` reads another directory)
against the board registry of `--boards-root` and the code that sets the
clocks. Every registry file is read with the hardware loader, validated with
`config/hardware/clock_tree.schema.json` and must be named after its
`target`. The command then confirms that every target has a registry, that the
output frequencies of each tree follow from its backend parameters, that only
STM32G474 has trees besides `default` (the HAL never sets the Pico SDK,
ESP-IDF or mock clock), that every required source is a clock input of its
target, and that every board provides the sources the default tree of each
of its targets needs. Last, it compares the trees with the STM32G474 startup
headers and the pinned Pico SDK defaults, and fails when a `.cmake`, `.txt`,
`.h`, `.c` or `.cpp` file below `cmake`, `link_libraries`, `src`, `config` or
`examples` defines a Pico SDK clock macro. `--esp-sdkconfig TARGET=PATH`, which
may be repeated, also compares the `sdkconfig` of an ESP-IDF build with the
default tree of `TARGET`; the `esp-idf` gate stage passes the configurations
of its fixture builds. On success the command prints
`[OK] clock registry: <n> targets, <m> trees`; with `--json` the result
(`command: "clock.check"`) has `clocks`, `targets`, `trees` and
`espSdkconfigs`.

`jh clock list` prints one `<target> <tree>` line per tree. Its `--json`
result (`command: "clock.list"`) has `clocks`, `targets` with `id`, `path` and
the `registry` file as read, `stm32g474TreeComponents` (the board component
that makes the startup code build each STM32G474 tree, `null` for none) and
`boardSources`: for every board, compatible target and tree of that target,
the `errors` with the `pointer` into the board's `clockSources` and the
`message`. The listing reads the trees and the board profiles and targets
the way `json.loads` reads them, without checking them: `jh clock check` and
`jh board validate` do.
`jh hardware` uses this registry directly through the shared C modules.

A check that fails has exit code 1 and the message of
`scripts/clock_registry.py` before the port, printed as `jh: <message>
(<status>)` instead of `[ERROR] clock registry: <message>`. A registry file with invalid
JSON has exit code 2, a file the command cannot read 3, an invalid argument
2 and memory exhaustion 4.

The commands differ from that script in these cases:

- The formulas compute with numbers and booleans as Python does, floats and
  floor division of floats included, but an integer result past the signed
  64-bit range or a zero divisor gives
  `the parameters divide by zero or overflow 64-bit arithmetic` or
  `the parameters overflow 64-bit arithmetic`, and a string parameter gives
  `parameter <name> is <value>, the frequencies need a number`. Python
  computed with integers of any size, stopped with `ZeroDivisionError` or
  `TypeError`, and for a string `cpuFreqMhz` repeated the string a million
  times.
- A missing `pllQ` of a tree that takes FDCAN from PLL Q is
  `missing parameters ['pllQ']`, and a target an `--esp-sdkconfig` names
  without a registry or a parameter is a regular message, where Python stopped
  with `KeyError`.
- The registry files are read like the other hardware files: a repeated name,
  a non-finite number or an unpaired surrogate is `<file>: invalid JSON:
  <reason>` with the line and column, and so is broken JSON, where Python
  stopped with a traceback. A file that cannot be read names the file and the status instead
  of the operating system's error text.
- The boards come from the validated board registry, so a board that
  `jh board validate` rejects fails the check with that message, where the
  script read the profiles without validation.
- Headers and build files are read as bytes, with CR LF and lone CR read as
  LF, as Python read them. In the patterns, `\s`, `\w`, `\b` and `\d` know
  ASCII only, where Python's `re` also counted other Unicode letters, digits
  and spaces. A header that is not valid UTF-8 is checked as well, where
  Python stopped with `UnicodeDecodeError`.
- From each start position a pattern search may take 64 steps per byte of
  the file, and at least ten million, which covers backtracking over a whole
  file. A search that needs more stops the check with exit code 4 and
  `<file>: the pattern search stopped: <reason>`; Python's `re` has no such
  limit.

## Type catalogue and device defaults

`jh generate device-defaults --root <checkout>` reads every `*.json` of
`config/hardware/bindings` as a HAL type named after its compatible
(`vendor,name` becomes `vendor-name.json`), validates each file with
`config/hardware/binding.schema.json` and then applies the rules beyond the
schema: a `cType` must hold the JSON `type`; `unit` is printable NFC text
without surrounding whitespace, judged with the Unicode data pinned by jhbase;
`minimum`, `maximum`, `default` and `enum` members fit the C type, with
`float`/`double` rounded once from the exact decimal and refused on overflow
or on a nonzero value rounding to zero; a `default` is an `enum` member within
the bounds; `when.property` names a property of the type; a child names a
known type and sets only its properties with fitting values; a connection
names a signal of the module and targets signals of declared children, each
owned once; `requiresFeatures` are flags of `config/features/*.json` and
`provides` are capabilities of `boards/capabilities.json`; child expansion has
no cycle. A number spelt with a fraction or exponent must also keep a finite,
nonzero magnitude in binary64, as the Python loader required.

On POSIX, names without the `.json` suffix are ignored before reading their
metadata or validating UTF-8. An unrelated file with a non-UTF-8 name does
not block generation. Hidden JSON files and links to regular JSON files
are included; dangling links are skipped.

The header path comes from `generatedArtifacts.deviceDefaultsHeader` in
`config/tooling/artifacts.json`, relative to `--output-root` (default: the
root); an absolute path, a drive or a `..` segment fails with exit code 2
before anything is written. `--bindings <dir>` reads another directory of types, for tests on
edited copies. Exactly one of `--write` and `--check` is required. `--write`
publishes the header through the atomic file API, keeping an identical file
untouched, and prints `generated 1 device defaults artifacts (N changed)`.
`--check` changes nothing: an up-to-date header prints `verified 1 generated
device defaults artifacts`, a missing or different one is reported on stderr
with a unified diff of at most 40 lines, and the exit code is 1. The header
holds the position of each string enum value as
`JH_ENUM_<TYPE>_<PROPERTY>_<VALUE>`, so C code can `static_assert` that a HAL
enum keeps the order of the type, each property default as
`JH_DEFAULT_<TYPE>_<PROPERTY>` and each child default as
`JH_DEFAULT_<MODULE>_<CHILD>_<PROPERTY>` after the values the module sets for
that child, with types and properties in code point order. HAL helpers such
as `hal_lora_sx126x_core1262_hf_defaults()` and `hal_can_default_config()`
read these macros instead of keeping a second table. Literals follow the
table of the [device tree format](../../doc/en/device_tree_format.md).
A macro produced twice fails instead of being renamed.

With `--json` the result has `command: "generate.device-defaults"`,
`status` (`HAL_OK`, or `HAL_ESTATE` for a missing or stale header), `root`,
`bindings`, `output`, `changed` and `checkOnly`. A rejected catalogue exits
with 2 and `status: "HAL_ECONFIG"`; its result adds `code` (`JH-HW-SCHEMA`,
`JH-HW-BINDING` or `JH-HW-PROPERTY`), `source` (the file) and `pointer` (the
JSON Pointer of the failing value, empty for the whole file), and the message
reads `[code] source:pointer: detail`. Only the first failure is reported,
the one with the lowest Pointer of the first file in name order. A missing
root, bindings directory or registry file exits with 3.

| Exit code | Meaning |
|---|---|
| 0 | Success, including an up-to-date output. |
| 1 | `--check` found a missing or different output. |
| 2 | Bad arguments, invalid JSON/schema, failed validation, a rejected type catalogue, feature registry or project header, or an unresolved Pointer. |
| 3 | Path, file, stdout or unexpected runtime failure. |
| 4 | Allocation failure, an input/parser/validator/output limit or the 64-bit range of the project configuration reader. |

These codes belong to this CLI. Existing `jh-vscode` commands keep their
current entrypoint and exit codes.

Install the executable and the licenses of PCRE2, BearSSL, jhbase, Ryu,
utf8proc and JaszczurHAL with `cmake --install <build> --config Release
--component jh --prefix <destination>`. The binary can be moved with its
installation prefix; it does not require the source tree to run.

## Library builds

`jh target list --root <checkout>` prints `<id> <provider> <status>` for every
registry target with a linkable-library provider (`pico-sdk`,
`jh-stm32-baremetal`, `esp-idf`), sorted by ID. `jh target facts --root
<checkout> --target <id>` prints the facts a library runner reads, one
`KEY=VALUE` line each: `provider`, `defaultBoard`, `isa`, `status` and
`supportedFeatures` (separated by spaces, without a trailing `=1`). An unknown
target exits with 2 and lists the known IDs. Both commands accept
`--boards-root` and `--json`.

`jh library build --root <checkout> --target <id> [options]` builds
`libJaszczurHAL.a` of a Pico SDK, STM32 or ESP-IDF target with its project in
`link_libraries/`. `scripts/build_rp_pico_lib.sh`, `scripts/build_stm32_lib.sh`
and `scripts/build_esp32_lib.sh` start this command; they keep their options,
default target and provider check. The command takes the runners' options in
long form: `--board`, `--assembly`, `--variant`, `--project-config`,
repeatable `--define`, `--all-features` (which also enables FreeRTOS),
`--freertos`, `--library-only`, `--output`, `--clean` and `--jobs`. The Pico
SDK path adds `--sdk-dir`, `--toolchain` (the toolchain root),
`--picotool-dir`, `--picotool-build-dir` and `--example`; STM32 adds
`--toolchain` (a CMake toolchain file) and `--freertos-kernel`; ESP-IDF adds
`--idf-dir`. On ESP-IDF the command builds the probe application of
`link_libraries/esp32_lib/` with `jh esp build`, copies the component archive
to `<output>/libJaszczurHAL.a` and the generated headers to
`<output>/include/generated/`; `--library-only` and `--freertos` change
nothing there.

Relative Pico SDK paths and `--project-config` start at the checkout on the
Pico SDK path and at the working directory on STM32, as the runners read
them. An explicit build directory can use `<root>/.build` or a subdirectory
of an absolute `JH_MANAGED_BUILD_ROOT` outside the checkout. The command guards
the file system root, the checkout and its parent against cleanup.
By default the output directory is
`.build/static/<target>/<board>`, or `.build/static/<target>/<key>` when the
configuration directory holds `device_tree.json` (see `jh library key`).
Before CMake runs, the command prepares the managed components through
`scripts/ensure_*.sh` (on Windows through the component manager). On Windows
the Pico SDK build uses the picotool installed by `runmefirst.ps1` on `PATH`.
Progress and CMake output go to stdout, or to stderr with `--json`.
A board that contradicts a device tree, or an assembly or variant without
one, exits with 2. A failed child process passes on its exit code, and other
errors exit with 1.

`jh library key --config-dir <dir> [--assembly <name>] [--request <text>]...`
prints the build directory key of a device tree library,
`<assembly or "auto">/<16 hex digits>`. The digits start the SHA-256 of the
resolved configuration directory, the assembly and the requests in sorted
order, so the same selection always builds in the same place.

`jh library install --build-dir <build> --prefix <prefix>` runs
`cmake --install` for a configured library build and requires
`<prefix>/lib/libJaszczurHAL.a`. `jh library inspect --prefix <prefix>` lists
the files of an installed package with their SHA-256. It also reports the
package kind (`board` or `device-tree`) and, for a device tree package,
`JH_CONFIG_SHA256`, `JH_HARDWARE_SHA256` and `JH_HARDWARE_ABI` from its record.

### Credentials

`jh credentials configure --project <path>` creates the missing local
configuration files from the public examples. It reads every example before
it creates the first file, and it never replaces a file: one that appears
meanwhile, for example saved by an editor, stays as it is. On Linux each file
appears through a hard link, so the project needs a file system with hard
links (FAT has none). `--test` uses the public test fixtures and refuses
existing local configuration files. When such a file appears during the run,
the command removes the files it created and exits with 2. Two configure runs
on the same project take turns: the second waits until the first finishes.
The wait leaves no lock file behind; on Linux it needs a file system with
directory locks (`flock`). Add
`--template <path>` to install a new copy from a consumer's public template.
Installation refuses an existing destination, and a failed installation
removes the directories it created. An error names the failed step and its
path.

A consumer test can check its template with
`cmake -DCREDENTIALS_TEMPLATE=<dir> -P <checkout>/cmake/jh_check_credentials_template.cmake`.
The script runs this installation with the test fixtures in a scratch
directory below the working directory and removes it again. It takes jh from
`JH_EXECUTABLE` or from the bootstrap result that `runmefirst`, a jh-vscode
build or `scripts/jh` prepared.

`jh library build --root <checkout> --credentials <path> --target <id>`
uses the firmware toolchain selected by the HAL target registry and writes
`<path>/build/<target>/libCredentials.a`. The supported targets are RP2040,
RP2350 Arm, RP2350 RISC-V, STM32G474, ESP32 and ESP32-S3.
`--build-dir` (or `--output`) changes the output directory; an empty value
keeps the default, as `--output` does for the HAL library. The command finds
the tools, the SDK and the compiler before it creates the output directory.

Pico SDK targets use the Pico SDK of a HAL library build: `JH_PICO_SDK_DIR`,
else `third_party/pico-sdk`. RP2350 RISC-V takes its compiler from
`--toolchain-bin` or the managed tools first, then from the RISC-V toolchain
of a library build: `JH_RISCV_TOOLCHAIN_DIR`, else
`.build/component-tools/riscv-toolchain` under the dependency root.
`JHBASE_TOOLS_ROOT` selects the shared tools directory. Relative toolchain
paths start at the checkout. Like
the library build, the command checks them with `scripts/ensure_pico_sdk.sh`
and `scripts/ensure_riscv_toolchain.sh` (on Windows through the component
manager) before CMake runs.

Each output directory has a `.jh-cmake` tree for one build configuration:
the target, the tools, the compiler and the Pico SDK path. To change any of
them, use a different output directory or remove that CMake tree. The same
applies to CMake trees created before configuration tracking. A Pico SDK
target tree from a jh that did not record the Pico SDK path does not match
either, even with the same SDK and compiler: after updating, remove
`<output>/.jh-cmake` once and the next build configures it again.

`--cmake`, `--ninja` and `--host-environment` name files, and
`--toolchain-bin` names the directory that holds the compiler of a Pico SDK or
STM32 target, directly or in `bin/`. A missing one exits with 1 and names the
option and the path. Without `--cmake`, `--ninja` or `--toolchain-bin` the
command takes that tool from the record of managed tools
(`--host-environment`, else `JH_HOST_ENVIRONMENT` or
`.build/windows/host-environment.json` of the checkout), then from `PATH`.
`--dry-run` prints the configure and build argument arrays and the archive
path as JSON, without the SDK checks. An archive built with deployment
credentials contains those values.

## ESP-IDF builds

`jh esp build --root <checkout> --project <dir> [options]` builds an ESP-IDF
firmware project with the pinned ESP-IDF, and `jh esp artifacts` revalidates an
existing build without compiling it. These commands accept `--target`
(default `esp32s3`), `--board` or `--assembly`, `--variant`, `--name`,
`--output`, repeatable `--source`, `--include-dir`, `--link-library` and
`--define`, `--clean` (build only), `--all-features`, `--project-config` and
`--idf-dir`. The build directory contains the
board or device tree inputs in `generated/jaszczurhal/`, `sdkconfig.defaults`
with its stamp, `jh_esp_idf_project.cmake` and `.json`,
`jh_esp_idf_toolchain.json`, `build.log` and the manifest
`jh_esp_idf_artifacts.json`. The component source lists and dependencies come from
`config/tooling/esp_idf_components.json`. Each build records the output of
`idf.py reconfigure` followed by `cmake --build` in `build.log`. Artifact
validation checks diagnostics from both phases. ESP-IDF processes get `TMPDIR`
pointing to `tmp/` in the build directory, which the run empties before they
start and removes afterwards. ESP-IDF's kconfgen leaves an empty
`kconfgen_tmp*.old` in its temporary directory on every configure; these files
go with the run instead of piling up in the system temporary directory.

Each `jh esp` command takes the exclusive lock `.jh-build.lock` in the build
directory. While another build of that directory holds it, the command says so
on stdout (stderr with `--json`), waits, and then resolves the project again,
since the project may have changed in the meantime. If the project now selects
a different build directory, the command fails. `--clean` removes everything
in the build directory except this lock.

To program the board, run `jh esp flash --root <checkout> --project <dir>
--port <port>` with the same target, board or assembly, and build directory
as the build. The command checks the published manifest and writes its images
at their recorded offsets. Pass `--sha256 <digest>` to require a specific
manifest. `jh esp build --json` reports its digest as `manifestSha256`.
Before running `esptool`, the command compares the current toolchain with the
one recorded in the manifest and requires a rebuild if they differ.
`--require-available` refuses a port that does not exist, and
`--identity-json <json>` also refuses a port whose USB identity does not match,
as `jh serial check` does. Both checks run just before `esptool` opens the
port. `jh-vscode upload` uses the manifest SHA-256 from the same ESP-IDF build
and checks port availability. It also checks the project's USB identity
when enabled. A port in URL form, such as
`rfc2217://` or `socket://`, reaches `esptool` unchanged and pyserial opens
it; neither check accepts such a port.

`esptool` runs the way `idf.py flash` runs it: in the build directory, where it
also reads `esptool.cfg`, with `ESPPORT` and `ESPBAUD` set to the port and baud
rate of this flash. The baud rate comes from `ESPBAUD` in the environment and
defaults to 460800. Copies of the images go to `tmp/`, which `TMPDIR` names,
and leave with it after the flash. `flash.log` in the build directory records
the transfer. If the build used `ESPTOOL_WRAPPER`, the manifest records the
absolute path and SHA-256 of that script. Flash verifies the script and runs
it with the ESP-IDF Python interpreter. If the script changes during the
flash, the artifact check that follows fails.

A failure prints `jh: stage=<stage> failed: <message>`. Once the command holds
the lock of its build directory, it also writes the same line to
`jh_esp_idf_failure.txt` there. A failure before that point, such as an
unresolved project, a canceled wait for a lock or a build directory that
changed during that wait, leaves the file alone. The command then exits
with 1, with 4 when memory runs out or `jh esp flash` refuses the port, and
with 130 when canceled. The host Python
that exports the ESP-IDF environment and runs the component manager is
`JH_COMPONENT_PYTHON`, or `python3` (`python` on Windows) from `PATH`, the
interpreter the `scripts/ensure_*.sh` scripts use. `jh compile --python`
replaces `JH_COMPONENT_PYTHON` for its build, and jh-vscode passes its own
interpreter there.

## Firmware builds

`jh compile --root <checkout> --project <dir> [options]` builds the firmware of
a VS Code project the way `jh-vscode build` does. With `--dry-run` it only
computes that build, without starting a process or changing a file. The model
has the members and values of `jh-vscode config-dump --json`: the manifest,
`.vscode/settings.json`, the local selection in
`.vscode/jaszczurhal.local.json`, the device tree assembly or the registry
board, the target profile, the variant and the resolved HAL features. The plan
holds the CMake source and build trees, the artifact directory, the configure
and build commands with the environment they add, the cache keys the configure
records and forgets and whether a stale CMake cache is reset. It also lists the
artifacts the build publishes, the preflight messages that would stop the build
and the objdump of the memory map overview. An ESP-IDF project gets its `jh esp
build` and `jh esp artifacts` commands instead. The options are `--target`,
`--board`, `--assembly`, `--variant`, `--port`, `--bootsel-volume` and
`--verbose` of jh-vscode, `--debug` for the debug build and `--python <path>`.
`--manifest-only` skips the local selection in
`.vscode/jaszczurhal.local.json`, so only the manifest, the settings and the
options select the build. `--dry-run` without `--json` prints the commands as
`jh-vscode build --verbose` does.

`Python3_EXECUTABLE` of the configure is `--python`, else
`JH_COMPONENT_PYTHON`, else `python3` (`python` on Windows) from `PATH`, with
links resolved; jh-vscode passes its own interpreter. For an ESP-IDF project,
`--python` with its links resolved becomes `JH_COMPONENT_PYTHON` of the build
and takes precedence over that variable; without the option the build keeps
the variable from the environment. The Pico SDK writes this
path into the boot stage 2 commands, so another spelling of the same
interpreter rebuilds and relinks RP firmware once. Below a Windows `buildRoot`
of `host-environment.json` each variant has its own CMake tree,
`<buildRoot>/<key>/cmake/variants/<id>`. Configuration errors exit with 2. An
ESP-IDF debug build and a toolchain without a build exit with 8, the code
jh-vscode returns for a build it does not support.

`--configure-only` runs the configure step of a CMake build the way `jh-vscode
build` starts it, then stops. Like the build, it first takes the exclusive lock
`.jh-build.lock` in the artifact directory; while another build of that
directory holds it, the command says so on stderr, waits and then plans the
build again, since the other build may have changed the CMake tree. A cache of
another source tree or generator loses `CMakeCache.txt` and `CMakeFiles/`
first, with a warning; outside the project, the checkout's `.build` and a
Windows `buildRoot` the command refuses to touch it. CMake runs in the working
directory with the environment the plan adds and writes to stdout, or to stderr
with `--json`. `--verbose`, or `jaszczurhal.verbose` in the settings, echoes
the command first. After a successful configure the sorted cache keys of the
project go to `.jh-vscode-cache-keys.json` in the CMake tree, in the format
jh-vscode writes, so the next configure forgets the keys the project dropped.
ESP-IDF projects configure inside `jh esp build` and exit with 2 here. A failed
step exits with 5, the build failure code of jh-vscode.

Before the lock of the artifact directory, the configure and the build take
the project lock, a lock of the project directory itself. `jh esp` takes it
too, and `jh project clean` takes it exclusively, so a build waits for a
running clean and a clean waits for running builds. The waiting command prints
`waiting for project lock <dir>`, and a build that waited plans again. On
POSIX hosts builds share this lock, so builds of different artifact
directories of one project can run at the same time. Windows uses a named
mutex, which has no shared mode, so builds of one project run there one after
another.

Without `--dry-run` and `--configure-only` the command builds the firmware,
under the same lock. It first removes `firmware.elf`, `.bin`, `.hex`, `.map`,
`.uf2` and `.ota` from the artifact directory, so a failed build leaves nothing
to upload. Preflight messages stop the build before CMake runs: a skeleton
target, or STM32G474 network modules without the CYW43 gSPI/lwIP backend
profile. Then the configure above runs, followed by `cmake --build` of the
target `firmware`, or `firmware_debug` with `--debug`. When the link fails, the
command lists the memory regions the firmware overflowed and the sections that
do not fit under `JaszczurHAL diagnostics:` on stderr; the preflight messages
appear there in the same form. After a successful build it copies the
artifacts of the plan from the CMake tree to the artifact directory, even when
the build had nothing to do. It then prints the memory map overview of
`firmware.elf`: the sections of each memory region with their addresses and
sizes, and the flash and SRAM totals. `JH_VSCODE_MEMORY_OVERVIEW` set to `0`,
`false`, `no` or `off` turns the overview off; a missing or failing objdump
only prints a warning. A failed build step exits with 5. For ESP-IDF, the
command calls the backend of `jh esp build` and checks the configured
artifact manifest under the same lock. The dry-run plan shows the equivalent
standalone commands.

After a firmware build, `jh` prints the selected target, board and CPU. The
plan takes `cpuArchName` and, for RP targets, `uf2Platform` from the registry.
Before publishing RP artifacts, `jh` checks the family ID of every flash page
in `firmware.uf2`, even on an incremental build. The summary includes the
verified family ID. A malformed image or a family mismatch stops the build
with exit code 5. The same check applies to a custom RP image before
`--uf2-copy` writes it. With `--json`, the summary goes to stderr.

`--neutral-identity` builds the selected native RP board with the neutral
firmware under `vscode/neutral_fw/rp_pico`. It uses the project's build lock and
places the neutral image in `neutral_identity/` in the artifact directory.
`--uf2-copy <dir>` copies the UF2 image of a successful build into an existing
directory before the command releases the lock: `artifacts.uf2` of the
project, or else `firmware.uf2` of the artifact directory, under its own file
name. The JSON result names the copy as `uf2`. A custom image in the CMake
or artifact directory must come from the current build. An explicit path
outside both trees can point to a prebuilt image. A missing image exits
with 5. The option does not combine with `--dry-run`,
`--configure-only`, `--compile-db` or an ESP-IDF project (exit code 2).
`--ota-copy <dir>` reports the OTA copy as `ota`. For RP, set
`artifacts.ota` or leave a single unsigned `.ota` in the artifact directory
tree. The search skips build directories reserved for other variants or
neutral firmware. If several match, one file directly in the artifact directory takes
precedence over nested matches. For ESP-IDF, the build checks the size and
SHA-256 of `applicationBinary` against its flash-image record before writing
the copy. It returns the verified digest as `otaSha256`. Use a separate
destination for each image if their file names match. If writing the second
copy fails, `jh` restores the previous file at the first destination or
removes the newly created copy. Choose copy directories outside the project's
artifact and CMake build trees, including when building neutral firmware.
`--ota-copy` requires a build and excludes
`--dry-run`, `--configure-only` and `--compile-db`.
`--compile-db` runs the CMake target `firmware_compile_db` or the manifest's
`compileDb` target while keeping the published firmware files. It looks for
`compile_commands.json` in the selected CMake tree. A custom `compileDb`
target can also generate a fresh database directly in the artifact directory.
For ESP-IDF, it builds and checks the artifacts before reading the database
named by the manifest. The command makes the database available as
`compile_commands.json` in the artifact directory. The JSON plan reports the
path as `compileDatabase`. A manifest that explicitly names the older
`compile_commands_patched.json` keeps that filename during the transition.
An invalid database or a write error exits with 1.

SIGINT, SIGTERM or SIGHUP cancels the configure or the build with 130; a
SIGTERM or SIGHUP the caller ignores stays ignored.

`jh ide config-dump --root <path> --project <path> --json` returns the
effective project configuration without planning a build. `jh ide
resolve-selection` validates an explicit `--target` and optional `--board`,
or an `--assembly`, against the project manifest. It returns the resolved
choice with `--json` before the editor saves it.

`jh ide ota-discover` reads the OTA destination, port and listen port from
the selected project. `--host` overrides the discovery destination.
`--json` returns the device array used by `jh-vscode ota-discover`.

`jh ide monitor`, `jh ide monitor-probe` and `jh ide monitor-any` open the
persistent monitor. The project monitor follows the configured USB identity
unless given an explicit `--port`. The monitor actions accept `--baud`
and `--lock-policy`. `jh ide list-ports --json` returns the serial and
BOOTSEL inventory. `jh ide change-port` accepts `--port` or prompts for a
port. `jh ide select-board` accepts a target and board or a device-tree
assembly, lists choices by default, and prompts with `--interactive`.
Both selection commands update `jaszczurhal.local.json` in the
project's `.vscode` directory.

After saving a board, `select-board` refreshes IntelliSense for the base
configuration. If the tools are unavailable, it keeps the selection and prints
a warning. The same happens when `c_cpp_properties.json` has changed since the
last refresh: its SHA-256 no longer matches `intelliSenseSha256` in
`jaszczurhal.local.json`, or no checksum is stored.
Use `--json` with an explicit selection to read `intelliSenseRefreshed`.
The interactive prompt does not support `--json`.

`jh ide upload --root <path> --project <path>` uses the project's upload
strategy. RP boards with UF2 or serial upload use a private UF2 copy.
If the configured `upload.bootselVolume` is missing and no port was selected,
`jh` looks for the board's verified CDC port even when another BOOTSEL
drive is mounted.
For OpenOCD, `jh` runs the CMake target in `cmake.targets.upload` (default
`firmware_upload`) without probing a serial port. ESP-IDF builds and flashes
under one lock. A custom `espIdf.runner` runs after the lock is released.

`jh ide clear-identity --root <path> --project <path>` requires an RP project
with UF2 upload. It builds neutral firmware for the selected board and checks
the original project identity again before flashing. Use `--port <port>` for
CDC reset or `--bootsel-volume <id>` to select a mounted BOOTSEL volume.
Both actions can pause the project's monitor. `--allow-unverified-port`
skips the USB identity check for the port. It cannot release a port held
by another process.

`jh ide upload-uf2` builds an RP image for an existing BOOTSEL volume.
`jh ide upload-ota` builds the configured RP or ESP-IDF OTA image.
The commands take a private copy while holding the build lock and check
the current configuration again before transferring it. These actions
take the same `--root` and `--project` as `config-dump`.

## Example configurations and Git hooks

`jh example list --root <path>` lists every example's targets, assemblies and
variants. Use `--example <name>` to select one or `--json` to read the build
records. `jh config matrix --root <path> --project <path> --json` returns the
same build records for one project. The configuration reader omits builds
that the project header rejects with `#error`.

`jh example build --root <path> --target <id> [--example <name>]` builds
the selected configurations. Repeat `--example` to select several examples.
`--jobs` sets the total build budget. The dispatcher writes the output and
error stream of each assembly and variant to `.build/examples/logs`.

`jh repository install-hooks --root <path>` configures the checkout's
`.githooks` directory and makes its hooks executable on POSIX. Pass
`--absolute` when the repository stores an absolute `core.hooksPath`.
The HAL hooks call `repository normalize` for staged text files and
`repository check-message` to validate the commit subject. A partially staged
file is normalized from its index blob, so unstaged edits stay untouched.

## VS Code and quality tools

`jh ide refresh-intellisense --root <path> --project <path>` prepares the
compile database and writes `.vscode/c_cpp_properties.json`, whatever the file
contains. It stores the checksum of the new file in `jaszczurhal.local.json`
and writes both under the project lock, so it waits for running builds. Use
`--assembly <name>` or `--variant <id>` to select the database for that
configuration. cpptools reads the database directly. CMake builds select
`gcc-arm`, while ESP-IDF uses the compiler and flags from the database.

`jh ide sync-board-picker --root <path> --project <path>` refreshes the
picker and its folder-open task in an existing `.vscode/tasks.json`. It
updates managed debug tasks and profiles, creating `launch.json` if needed.
Custom tasks, debuggers and `settings.json` stay intact. The default comes
from the manifest. For a device tree project the command removes obsolete
local `target` and `board` keys while keeping the assembly and port.
Duplicate picker entries stop synchronization before any file is written.
Use `--verbose` to list each file written. With `--json`, stdout contains
one `ide.sync-board-picker` result. Its `files` object holds `tasks.json`
and `launch.json`, and `changed` counts how many of those two files changed.
The summary and verbose messages go to stderr.

`jh ide vscode sync --project <path> [--root <path>]` updates tasks,
developer settings and Cortex-Debug profiles. It preserves custom tasks,
inputs, launch profiles and settings. Without `--root`, the project's
`jaszczurhal.root` setting selects the HAL checkout. Use
`jh ide vscode check` with the same arguments to check for drift.
`--dry-run --json` returns the three documents without writing files.

`jh release check --root <path>` checks that the project version in
`security/sbom.cdx.json` matches the single `version=<value>` line in
`VERSION`. Pass `--tag <name> --release-ref <ref>` together to also check
that the tag name equals the version and the tag points to a commit in the
history of the release ref.

`jh sbom --root <path> --check` compares the tracked CycloneDX document with
the result of the inventory and the pinned dependencies. Omit `--check`
to refresh the document.

`jh cpd gate --root <path>` runs the HAL duplicate checks with the declared
C/C++ and Python thresholds. A consumer can call `jh cpd scan` with an
explicit source list, language, threshold and output report. Use
`jh cpd inspect --file <report> --root <path> --json` to read a report.
The HAL and Fiesta scripts use `jh gate run` to run their named stages
in order and record durations.

## Native host-tool installer

The launcher enables `jh components ensure` by default. This command
requires a jhbase revision with external installer sources and
the shared tool recipes. The bootstrap prepares the pinned libarchive,
zlib and curl checkouts outside jhbase. To prepare them separately, run
`cmake -P cmake/jh_install_dependencies.cmake`. On Linux, install the OpenSSL
development package (`libssl-dev` on Debian and Ubuntu).

The BLE Stream fixtures of `jh fixture verify` reach BlueZ with libdbus. On
Linux, `jh` uses the libdbus-1 development package (`libdbus-1-dev`) when
pkg-config finds it. Without the package, or with `JH_WITH_BLUEZ=OFF`, `jh`
still builds, and these fixtures exit with 3 and name what is missing. After
the package is installed, the next `scripts/jh` call builds `jh` with it.

With `JH_WITH_INSTALLER=OFF`, `jh components source` still prepares Git
checkouts and `jh esp setup` handles ESP-IDF. On Linux, CMake also manages
private cppcheck and picotool builds. `jh components check-manifest` verifies
the files and links in an existing installation. To install or repair an
archive in a private directory, the CMake adapter calls
`jh components install-archive` with the pinned URL, SHA-256 and version
stamp. It builds a separate installer-enabled CLI for this operation and
for Windows setup. The installer checks the digest and extracts the ZIP or
tar.gz into a temporary directory before replacing the installation.
Trailing separators in `--dir` and `--component-dir` are optional. A private
Windows install can reuse a tools root managed by the shared installer.
Each replacement uses a unique backup name. A cleanup warning reports the
old tree's location after a successful install. Later runs leave that
backup alone.

`jh components ensure --root <path> --name <component>` installs or checks
cppcheck, PMD, the RISC-V or Xtensa toolchain, the minimum CMake, or ccache.
`--check` only verifies the installation. Use `--json` to read the resolved
path and set `JHBASE_TOOLS_ROOT` to share an installation with jhbase. If the
variable is unset, HAL uses `.build/component-tools` under its dependency root.
The same command prepares the Git sources in the HAL catalog, including
Unity, Pico SDK, FreeRTOS and ESP-IDF with their pinned submodules. For Pico SDK,
FreeRTOS, ESP-IDF and jhbase, `--component-dir <path>` selects a checkout the
caller manages, and jh only verifies it. Other components are prepared in that
directory, as with `--dir` in the `ensure_*.sh` scripts. There jh replaces
only an empty directory or a clean checkout, and keeps the previous checkout
unless jh installed it and it is unchanged. It refuses a directory with other
files, a file system root and the working directory.

On Linux, `--name picotool` builds the version from the HAL pin into
`.build/tools/picotool` and verifies the commands provided by the available
USB and signing dependencies. Prepare the Pico SDK first. Use `--sdk-dir`
to select its checkout explicitly.

For a caller-managed Pico SDK, ESP-IDF or FreeRTOS kernel checkout,
`--init-submodules` permits initializing missing submodules. Normal verification remains read-only.

## Repository generation and checks

After a registry change run `scripts/jh generate all --root . --write`.
Use `--check` to detect stale files. `generate workspace` and `generate examples`
address the root project and examples separately. Run `scripts/jh docs links --root .`
for local links and `scripts/jh docs parity --root .` for EN/PL consistency.
Both checks skip `tests/hardware` unless given `--include-hardware-fixtures`.

`jh ide library --root . --action select --selection rp2040:pico` saves the library
profile. `--action config-dump` shows its paths. The `build`, `refresh-intellisense`,
`clean` and `install` actions also accept `--config-dir` with optional `--assembly`
and `--variant`.

`jh ide vscode sync` and `check` accept an optional `--file <path>`.
For a consumer project the JSON file `{"schemaVersion":1}` enables generation
of `keybindings.reference.json` and removes a local `jaszczurhal.uploadPort`
from tracked settings on sync. To add a `task`, set `after` to the label of the
preceding task. An optional `binding` must have `args` equal to `task.label`.

`jh compiler-cache --root . --name <label>` prints Bash assignments or, with
`--json`, the `unset` list and `environment` object. `jh example build --compiler-cache`
enables ccache and reports cache statistics.

`jh tidy files --root . --build-dir <path> --profile host|mock|stm32|tools`
reads `compile_commands.json` and lists the source files for clang-tidy:
the portable HAL code, the mock backend, the STM32G474 backend or the jh
host CLI with `tools/quality`. Use `--output <path>` to write the filtered
compilation database.

`jh ram check --file <ELF> --nm <path> --objdump <path>` checks the RP
functions that must run from RAM. It follows branches with known targets.
The default `--atomic-helpers none` rejects atomic helpers in flash. Use
`wide` or `all` only for targets that allow those helpers.

## Memory checks

The `memcheck` gate runs the native tests under Valgrind and the CLI suites
through `jh_cli_memory`. The latter checks each `jh` subprocess, including
the installed executable and commands expected to fail. Reports live in
`cli-memory-reports/` below the test build; a missing, incomplete or failing
report fails the suite. CMake and Python run the assertions outside Valgrind.

Configure `tools/jh` with `-DJH_TEST_VALGRIND=ON` to register this check,
then run `ctest --test-dir <build> -R '^jh_cli_memory$' --output-on-failure`.
It runs two suites at a time; `CTEST_PARALLEL_LEVEL` raises that, and the
gate passes its `-j` this way.
The `sanitizer-fuzz` gate runs the same suites with ASan/UBSan and leak
detection. It also checks their report files, so an expected command failure
cannot hide a memory error. Both modes use the Unix test launcher.

## Sources

The C modules of the tool build as C11. [jh_failure.h](base/jh_failure.h)
defines the failure record each C function fills for its caller, and the
spans and lists of owned strings the modules share.
[jh_json_file.h](json/jh_json_file.h) reads JSON files, VS Code settings and
the schema documents a validation loads, [jh_python_repr.h](json/jh_python_repr.h)
quotes text as Python's `repr()` does, and
[jh_generated_output.h](src/jh_generated_output.h) publishes and checks
generated artifacts. [jh_feature_registry.h](config/jh_feature_registry.h)
loads the HAL feature registry, renders its artifacts and resolves feature
requests; its digests use the SHA-256 core of jhbase (`jb/sha256.h`), the
same core that `hal_sha256_*` calls. [jh_feature_lint.h](config/jh_feature_lint.h) finds the inputs of the
feature lint and checks project manifests.
[jh_board_registry.h](config/jh_board_registry.h) loads and validates the board
registry, and [jh_clock_registry.h](config/jh_clock_registry.h) the clock tree
registry with the checks of the code that sets the clocks.
[jh_project_config.h](config/jh_project_config.h) reads
`hal_project_config.h`: it expands macros, decides the conditions, parses the
target and variant declarations, tracks the names it cannot see and renders
the `config inspect` result. Its text operations, condition tokenizer and
signed 64-bit arithmetic are in
[jh_config_expression.h](config/jh_config_expression.h).
[jh_project_build.h](config/jh_project_build.h) selects one project build from
that result, collects its feature requests and renders its CMake file.
[jh_type_catalogue.h](hardware/jh_type_catalogue.h) loads and checks the HAL
types, and [jh_device_defaults.h](hardware/jh_device_defaults.h) renders their
default values and enum positions as C macros.
[jh_hardware.h](hardware/jh_hardware.h) resolves hardware, and
[jh_hardware_build.h](hardware/jh_hardware_build.h) finalizes its compiler ABI
and build artifacts. [jh_effective_features.h](hardware/jh_effective_features.h)
checks effective feature configurations using the same registries.
These modules and the CLI in
[src/](src/) are C11, with explicit status returns and resource ownership.
The [schema validator](json/jh_json_schema.h) and its tests are also C11.
Its temporary strings use jhbase containers with an arena allocator. Each
evaluation restores its scratch position, while reports retain their text
until reporting finishes. Validation and PCRE2 use only caller-owned scratch.
`const` and `enum` diagnostics reserve their measured length once, avoiding
abandoned growth buffers in the arena. Measuring preserves the work budget.
The [device reader](device/jh_firmware_read.h) selects the build's physical
flash map and delegates device access to the managed programmer.

## Host setup and standalone utilities

`runmefirst.ps1` uses `jh windows tools` by default
to resolve Windows programs, verify or repair the managed archives, and
publish both tool-state files. The first launch uses an available CMake
3.22+ or the pinned bootstrap archive. With Visual Studio 2026 and CMake older
than 4.2, it prepares Ninja if the system and Visual Studio lack it.
`-Force` selects managed tools and `-VerifyOnly` checks the existing installation.
`jh windows inventory` lists the detected host tools and reports the
results of optional editor checks.

`jh esp setup --root <checkout>` prepares the pinned sources, SDK tools
and reviewed Espressif package versions. `--check` verifies the installed
tooling and `--sources-only` limits the operation to the checkout.
The SDK's own Python installer and build remain dependencies.

- `jh project clean --root <checkout> --project <dir>` withdraws only the
  selected managed build outputs. The artifact directory keeps the build lock.
  `--target`, `--board`, `--assembly`, `--variant` and `--manifest-only`
  select the build as for `jh compile`. The command first waits for running
  builds of the project; see the project lock in
  [Firmware builds](#firmware-builds).
- `jh ide extensions --root <checkout>` lists missing recommendations. Use
  `--install` to request installation in the current editor profile.
- `jh artifact image-base64 --file <image>` emits a C declaration to stdout
  or to `--output`, with optional `--name` and `--line-width`.
- `jh ota firewall --check` checks the scoped OTA rule and `--dry-run`
  shows the configuration. The Linux backend handles TCP and UDP. The
  Windows backend applies the TCP callback rule to the Private profile.
