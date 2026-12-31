# JaszczurHAL VS Code Entry

This directory contains the shared VS Code firmware workflow for projects that
use JaszczurHAL: build, debug build, upload, UF2 upload, ESP-IDF flash, serial
monitor, IntelliSense refresh, board/port helpers, and USB identity cleanup.

The tracked configuration used when the JaszczurHAL repository root itself is
opened in VS Code is a separate static-library workflow documented in the
[library compilation guide](../doc/en/lib_compilation.md#repository-workspace-and-vs-code).
It deliberately does not treat the repository root as a firmware project.

The stable public surface is `entry/`. Project `.vscode/tasks.json` files should
call `entry/jh-vscode` on Unix and `entry/jh-vscode.cmd` on Windows, and keep
project-specific behavior in configuration.
Both launchers invoke `jh vscode`. It shares the `jh ide` implementation
for USB identity, BOOTSEL selection and build locks. The persistent monitor
uses [jh monitor](../tools/jh/README.md#serial-ports-and-monitor).
For the full firmware project model, see
[`doc/en/FwProjectWorkflow.md`](../doc/en/FwProjectWorkflow.md). For the complete
native RP and ESP32-S3 OTA requirements, including firewall and recovery, see
[`doc/en/OTAWorkflow.md`](../doc/en/OTAWorkflow.md).

## Host Launchers

Run `jh-vscode --help` to see the actions and options. The launcher
uses `jh` for `debug-tools`, `check-hardware --watch`, `--help` and `--version`
as well as for builds and device actions. SDK tools can still require Python.
For native builds on Windows, the CMD launcher sets `JH_COMPONENT_PYTHON`
from `JH_VSCODE_PYTHON` or uses the managed environment if neither variable
is set. When no interpreter is configured, `jh ide` tries `py -3` before
`python` on `PATH`.

Both `Project: Select board` tasks validate and save your choice locally, then
refresh IntelliSense for the base configuration of that board or assembly.
For native RP projects, CMake generates the compile database without linking
firmware. ESP-IDF may run a full build. If the refresh fails, the selection
stays saved and the terminal shows a warning. After resolving a missing SDK or
tool, run `Project: Refresh IntelliSense` to retry.

The automatic refresh replaces `.vscode/c_cpp_properties.json` only while the
file is exactly as the last refresh left it. `jh` recognizes it by the
SHA-256 stored in `.vscode/jaszczurhal.local.json`, so a file with a single
changed path stays as it is. Without a stored checksum, `jh` treats the file as
yours. The manual task always replaces the file, and the automatic refresh
follows the board again from then on.

Generated `tasks.json` files keep the Unix command in `command` and add a
Windows override that reads `jaszczurhal.vscodeEntryWindows`. Generated
`settings.json` files point that setting at the adjacent `jh-vscode.cmd`.
This keeps task labels and arguments identical on both hosts.

Windows device actions use native COM and volume APIs; they do not require WSL,
Git Bash, or a POSIX compatibility layer.

## CLI interface

```text
jh-vscode <action> [options]
```

Implemented actions:

```text
build
build-debug
upload
upload-uf2
upload-ota
ota-discover
monitor
monitor-probe
monitor-any
refresh-intellisense
clean
select-board
sync-board-picker
list-ports
change-port
clear-identity
config-dump
debug-tools
check-hardware
```

Compatibility note: `debug` is accepted as an alias for `build-debug` only for
early migration work. New tasks should use `build-debug`.

`change-port` selects a serial port interactively or through `--port` and saves
it as user-local `uploadPort` in `.vscode/jaszczurhal.local.json`.

`debug-tools --project <path> --json` resolves a verified Arm-capable GDB,
OpenOCD executable, scripts root, and board-family interface/target scripts.
Generated Linux settings select `gdb-multiarch`, installed by
`runmefirst.sh`. Script validation is target-specific, so a distro OpenOCD
that contains the selected STM32 profile remains usable even when it predates
another target family.
On native Windows these paths come from the bootstrap host-environment record;
`runmefirst.ps1` writes `openocd` and `armToolchainPath` to the Windows-specific
Cortex-Debug user settings. The command output remains available for diagnosis.

`list-ports --json` reports the compatibility `bootsel` path list and structured
`bootselRecords`. Each structured record includes the mount, device path,
Windows volume GUID, label, and filesystem when the platform exposes them.

`sync-board-picker` refreshes the `boardSelection` input and its automatic
folder-open task from the current `boards/` registry. It preserves custom
fields on both entries and leaves `settings.json` alone. In a project with
`device_tree.json` the input lists its assemblies, with the manifest's
`assembly` as default, and a target or board left in local state by the board
path is removed. It also creates or repairs
the managed Cortex-Debug profiles in `launch.json` for RP2040, RP2350 ARM, and
STM32G474/ST-Link. The ELF path comes from the tracked project manifest, legacy
JaszczurHAL profiles are migrated, and configurations with consumer-owned names
are preserved. Generated projects run the synchronization when a trusted
workspace opens. VS Code may require one-time approval through `Tasks: Manage
Automatic Tasks`; `Project: Select board` remains the dynamic terminal fallback.
In a project with `device_tree.json` the synchronization also writes one debug
profile for each assembly and variant of a debugged target, with its hidden
pre-launch build task, and the `Project: Check device tree` task. Profiles and
tasks follow the file, not the local selection, so `select-board` never
changes tracked files. Every profile name starts with `Project: Debug ` and
every managed task name with `Project: Build (Debug) ` or is
`Project: Check device tree`; the synchronization replaces them and keeps the
others.

`sync-board-picker --verbose` lists the files written. Add `--json` to get
the synchronized `tasks.json` and `launch.json` documents on stdout under
`files`, with the number of updated documents in `changed`. In this mode
the launcher sends text messages to stderr.

`check-hardware --project <path>` resolves every assembly of `device_tree.json`
as a build does and prints the first error of each one as
`<file>:<line>:<column>: error: [<code>] <message> (assembly <key>)`, naming
the line and column of the JSON member the error refers to. An error shared
by several assemblies is printed once, with all their keys. The action exits
with a nonzero status when it finds a problem. With `--watch` it checks again
after each change of `device_tree.json` or the project bindings it lists, and
prints `jh-vscode check-hardware: checking <path>` before each check and the
number of problems after it. The JSON schema named by `$schema` still marks
structural errors while typing; the rules of boards, pins, reservations,
buses, nodes, and clocks are checked only by the resolver.

## Generated VS Code Tasks

The generator writes the same task labels and arguments on both hosts. Unix
uses `jaszczurhal.vscodeEntry`; the Windows override uses
`jaszczurhal.vscodeEntryWindows`. The maintained tasks are:

| Task | CLI action | Behavior |
|---|---|---|
| `Project: Build` | `build` | Builds the active target and board in Release mode and publishes its stable artifacts. This is the default VS Code build task. |
| `Project: Build (Debug)` | `build-debug` | Uses a separate Debug CMake cache, publishes the Debug ELF, and serves as the pre-launch task for every managed Cortex-Debug profile of a project without `device_tree.json`. |
| `Project: Upload` | `upload` | Builds and uploads through the active target backend: verified CDC-to-BOOTSEL UF2 for RP, OpenOCD for STM32G474, or a verified USB Serial/JTAG port for ESP32-S3. |
| `Project: Upload (UF2 / BOOTSEL)` | `upload-uf2` | Builds an RP image, validates the UF2, and copies it to one verified BOOTSEL volume. It refuses ambiguous volumes. |
| `Project: Upload (OTA)` | `upload-ota --interactive` | Builds the target-specific OTA image, discovers matching native RP or ESP-IDF devices, authenticates when configured, and prompts when an explicit device choice is required. |
| `Project: Discover OTA devices` | `ota-discover` | Lists compatible OTA responders and their address, target, generation, slot, and boot state. |
| `Project: List ports` | `list-ports` | Shows serial records, project identity matches, and BOOTSEL candidates without opening a device. |
| `Project: Change port` | `change-port` | Selects a serial port interactively and stores it in the gitignored local project configuration. |
| `Project: Serial Monitor` | `monitor --lock-policy replace-own` | Starts the persistent project monitor and may replace only another verified JaszczurHAL monitor owning the same port. |
| `Project: Debug Probe Monitor` | `monitor-probe --lock-policy replace-own` | Starts the persistent serial monitor for the configured debug-probe identity. |
| `Project: Serial Monitor (Any)` | `monitor-any --lock-policy wait` | Waits for any eligible serial port and never displaces another owner. |
| `Project: Refresh IntelliSense` | `refresh-intellisense` | Builds the compile-database target and writes the patched database at the stable path consumed by cpptools. |
| `Project: Clean` | `clean` | Removes the project artifacts and its matching managed CMake trees after path-safety validation. |
| `Project: Clear USB Identity` | `clear-identity` | Builds neutral RP firmware and flashes it only after the current USB identity or BOOTSEL selection passes the normal safety checks. |
| `Project: Config Dump` | `config-dump` | Prints the fully resolved manifest, local overrides, target, board, paths, upload configuration, and HAL feature resolution. |
| `Project: Select board` | `select-board --interactive` | Selects the target and board in the terminal, or an assembly of `device_tree.json`, and persists the selection locally. |
| `Project: Select board (GUI)` | `select-board --selection ...` | Uses the generated VS Code picker and persists the selected target/board pair, or assembly, locally. |
| `Project: Sync board picker` | `sync-board-picker` | Runs once on trusted folder open, refreshes picker values, and creates or repairs the managed RP2040, RP2350 Arm, and STM32G474 debug profiles while preserving consumer-owned profiles. |
| `Project: Build variant: <id>` | `build --variant <id>` | Appears for each variant declared by `JH_PROJECT_VARIANTS` in `hal_project_config.h`, with the detail "Build the <id> variant: <description>.", and builds it as module `<module>_<id>` into `<buildDir>/variants/<id>` through the normal artifact pipeline. |
| `Project: Upload variant: <id>` | `upload --variant <id>` | Builds and uploads that variant through the active target backend, like `Project: Upload`. |
| `Project: Refresh IntelliSense variant: <id>` | `refresh-intellisense --variant <id>` | Points IntelliSense at the compile database of that variant, so the editor shows the code with its defines; the C/C++ configuration is then named `<module>_<id>`. A variant build does not change what the editor shows, and `Project: Refresh IntelliSense` returns to the base build. |
| `Project: Check device tree` | `check-hardware --watch` | Appears with `device_tree.json`. Runs in the background from trusted folder open, checks every assembly after each save, and lists the problems in the Problems panel at their place in the file. |
| `Project: Build (Debug) <assembly>[ variant: <id>]` | `build-debug --assembly <assembly> [--variant <id>]` | Hidden. Appears with `device_tree.json` for each assembly and variant of a debugged target, and builds exactly that configuration for its debug profile. |

Without `device_tree.json` the Run and Debug panel exposes three Cortex-Debug
launch configurations:

- `Project: Debug Firmware` for RP2040 through CMSIS-DAP/Picoprobe;
- `Project: Debug Firmware (RP2350 ARM)` through CMSIS-DAP/Picoprobe;
- `Project: Debug Firmware (STM32G474 / ST-Link)` through ST-Link.

Each invokes `Project: Build (Debug)` first and then loads the resulting ELF
with the profile-specific probe, OpenOCD configuration, and reset policy.

With `device_tree.json` there is one profile for each assembly and variant of
an RP2040, RP2350 ARM, or STM32G474 target, for example
`Project: Debug pico (RP2040)` or
`Project: Debug pico variant: SWSERIAL (RP2040)`. Each profile uses the probe
settings of its target, builds its own assembly and variant first, and loads
that build's ELF from `<buildDir>/<target>/<assembly>[/variants/<id>]`, so it
never loads an image of another assembly or MCU. The profile of the manifest's
`assembly` is listed first. ESP32-S3 and RP2350 RISC-V assemblies have no
profile.

Common options:

```text
--project <path>       Firmware module directory.
--target <id>          Override active target family for this invocation.
--board <id>           Override active board within the target.
--assembly <key>       Select an assembly of device_tree.json; it fixes target
                       and board.
--variant <id>         Select a variant declared in hal_project_config.h.
--selection <t:b>      Persist target/board selection, or an assembly key;
                       GUI labels are accepted.
--interactive          Prompt for target/board or assembly selection.
--port <port>          Override configured upload/monitor port.
--bootsel-volume <id>  Select one BOOTSEL drive root or Windows volume GUID.
--host <address>       Bypass OTA discovery and use this device address.
--baud <baud>          Serial monitor baud rate, default 115200.
--lock-policy <mode>   Serial monitor lock policy: wait, replace-own, replace-any.
--allow-unverified-port
                       Expert-only serial upload to an explicitly selected port
                       that does not match configured USB identity.
--verbose              Enable verbose output.
--json                 Emit machine-readable output where supported.
--watch                check-hardware: check again after each change of
                       device_tree.json.
--help                 Show help.
--version              Show tool version.
```

For module actions, `--project` means the firmware module directory. It does not
mean the repository root. Examples:

```text
jh-vscode build --project /home/user/projects/weather-station/firmware
jh-vscode build --project /home/user/projects/home-hub/src/display
jh-vscode clear-identity --project /home/user/projects/home-hub/src/controller
```

`build`, `build-debug`, `debug-tools`, `upload`, `upload-uf2`, `upload-ota`, `ota-discover`,
`refresh-intellisense`, `clean`, `change-port`, `clear-identity`, and
`check-hardware` require `--project`. Actions that touch a device must fail before accessing serial
ports, BOOTSEL disks, or build artifacts when the target module is ambiguous.

RP and STM32 firmware projects use `toolchain: "cmake"` and the shared
JaszczurHAL dispatcher. `jh-vscode` delegates release, debug and compile
database builds to `jh compile`. For uploads handled by a CMake target,
`jh compile --configure-only` prepares the selected build tree and
`jh-vscode` runs the upload target in that tree.

```text
firmware
firmware_debug
firmware_upload
firmware_compile_db
```

For the shared STM32G474 build, `firmware_upload` builds the ELF and invokes
`jh firmware upload` to program, verify and restart the device through OpenOCD.
To select a specific probe for this target, set `cmake.cache.OPENOCD_SERIAL`
to its serial number in the project configuration.

By default, `jh compile` configures CMake with Ninja, exports compile commands,
and passes the interpreter selected for component tools. Generated and
migrated projects set `cmake.sourceDir` in `.vscode/jaszczurhal.project.json`
to the shared multi-target dispatcher, for example
`${jhRoot}/cmake/jh_firmware_project`, and pass the
module directory as `JH_PROJECT_DIR`. `cmake.generator` provides an explicit
generator override. Standalone projects generated by
`jh ide create-example` and the checked-in repository examples also
mirror the initial dispatcher cache into `.vscode/settings.json` as
`cmake.configureSettings`, so VS Code CMake Tools can configure the shared
dispatcher directly when a project folder opens. Its isolated
`cmake.buildDirectory` keeps that automatic configuration separate from builds
started through `jh-vscode` tasks.

`jh-vscode` builds only with the checkout it runs from. When `jaszczurhal.root`
in `.vscode/settings.json` or a dispatcher `cmake.sourceDir` leads to another
JaszczurHAL checkout, for example a second clone, every action stops with
`[JH-HAL-ROOT]` before it touches CMake. Point both at the checkout of the
`jh-vscode` you run.

Native Windows reads the verified tool and short build-root state produced by
`runmefirst.ps1`. CMake caches stay below that short root, while final firmware
artifacts remain in the manifest `buildDir`. `refresh-intellisense` points VS
Code at the database that `jh compile --compile-db` writes in `buildDir`. A build
attempt first removes stable uploadable firmware, then republishes artifacts
only after the selected target succeeds.

The `rp2040`, `rp2350-arm`, and `rp2350-riscv` targets build directly with the
official Pico SDK. RP firmware exposes HAL-owned USB CDC. With a selected
serial port, normal `upload` releases the project monitor,
performs a 1200-bps DTR touch, waits for the single BOOTSEL drive and copies the
UF2. STM32G474 uses the registry's native target recipe, supports bare-metal
and FreeRTOS firmware variants, and uploads through OpenOCD.

ESP32-S3 projects use `toolchain: "esp-idf"`. The target registry provides the
output manifest path, upload strategy, FreeRTOS requirement and programming USB
VID/PID. `jh ide upload` rebuilds the project with ESP-IDF and checks the port
before and after asking the project monitor to release it. The native flash
operation holds the build lock and checks the manifest SHA-256 from this
build. A changed manifest or image stops the upload before programming.
A project can name its own flash script in `espIdf.runner` of the project
manifest, relative to the project directory. `upload` then runs it with Python
as `<runner> flash`, with the build options and `--port`, instead of
`jh esp flash`. The manifest digest and the final port check of `jh esp flash`
do not apply to that script.
With no explicit port, `monitor` follows one matching USB Serial/JTAG device.

`jh ide refresh-intellisense` builds and checks the ESP-IDF artifacts and
publishes the compile database for cpptools with its
Xtensa compiler and flags. ESP32-S3 does not provide `build-debug` or managed Cortex-Debug
launch profiles.

## Adding Project Source Files

Source discovery and the `JH_EXTRA_SOURCES` rules are defined in
[Adding Project Source Files](../doc/en/FwProjectWorkflow.md#adding-project-source-files).
That document is the only source for project layout and manifest examples.

## New Project Generator

Use `jh ide create-example` to create a standalone, CMake-first VS Code
firmware project next to your other firmware repositories:

```bash
JaszczurHAL/scripts/jh ide create-example --root JaszczurHAL \
  --output /home/user/projects/jaszczurhal-vscode-example
```

The generated project contains a small blink application, project-local
`.vscode/` files, and a `hal_project_config.h` with `HAL_PROVIDE_APP_ENTRY`.
It does **not** carry a project-local firmware `CMakeLists.txt`; the manifest
points `cmake.sourceDir` at the shared JaszczurHAL dispatcher, stores the
initial `target`/`board` selection, and settings provide the same initial cache
to CMake Tools for direct editor configuration. Use `--target` and `--board` to
choose a non-default initial board:

```bash
JaszczurHAL/scripts/jh ide create-example --root JaszczurHAL \
  --output /home/user/projects/jaszczurhal-stm32-example \
  --target stm32g474 \
  --board nucleo-g474re
```

Feature flags in the project header and in the active variant accept bare
`HAL_ENABLE_X` or `HAL_ENABLE_X=1`. `jh-vscode` rejects `=0` with
`[JH-CFG-VALUE]` before CMake configure. It also rejects a manifest that
carries project configuration (the `variants` or `example` fields, or
`JH_EXTRA_DEFINES`, `EXTRA_HAL_DEFINES`, `JH_PROJECT_SOURCES`, `JH_VARIANT`,
`HAL_ENABLE_*`, or `HAL_DISABLE_*` in a CMake cache) with `[JH-CFG-MANIFEST]`.

After evaluating the project header for the active target and variant,
`jh-vscode` validates unknown and derived symbols, resolves transitive
implications, and checks registry requirements and conflicts. `config-dump` exposes this result as
`featureResolution`, with `registryDigest`, `requestedFeatures`,
`resolvedFeatures`, `resolvedFeaturesDigest`, and per-request `provenance`.
Requested features remain the CMake inputs; preflight and OTA eligibility use
the resolved set.

The `esp32s3` descriptor permits target-required `HAL_ENABLE_FREERTOS`, the
delivered Phase 2 peripheral flags, and the Phase 3 network/service graph.
System, synchronization, GPIO, ADC, simple PWM, serial/debug, and timer
backends are included in the target baseline. The production runner rejects
requested or transitively resolved features outside that descriptor allowlist
with `[JH-CFG-UNSUPPORTED]`.

The project header is a macro-only input loaded before target auto-detection;
do not include JaszczurHAL headers or use derived target/board selectors in it.
Conditions on the target selector and on variant definitions are supported,
and the header declares the project's targets and variants. The rules are in
[Targets and variants](../doc/en/FwProjectWorkflow.md#targets-and-variants).

The generated project uses `jh-vscode` for the same actions as migrated
projects:

```bash
../JaszczurHAL/vscode/entry/jh-vscode build --project "$PWD"
../JaszczurHAL/vscode/entry/jh-vscode build-debug --project "$PWD"
../JaszczurHAL/vscode/entry/jh-vscode refresh-intellisense --project "$PWD"
../JaszczurHAL/vscode/entry/jh-vscode select-board --project "$PWD" --interactive
```

`build` and `build-debug` invoke `jh compile`. `build-debug` configures
`CMAKE_BUILD_TYPE=Debug` in a separate per-target and
per-board CMake cache. It publishes the result through the same stable artifact
paths as `build`, so upload tasks always use the most recently successful
build.

Generated Cortex-Debug launch configurations provide profiles for RP2040,
RP2350 Arm, and STM32G474 with explicit OpenOCD configuration files, while the
extension resolves GDB from its configured Arm toolchain path. Select the
matching target and board with `Project: Select board` before starting a
profile because the shared Debug pre-launch task builds the active selection.

RP profiles use `interface/cmsis-dap.cfg` plus the matching RP target script. A
Pico in BOOTSEL remains only the target, so OpenOCD needs a separate
CMSIS-DAP/Picoprobe connected to its SWD pins. The STM32G474 profile uses the
NUCLEO-G474RE's on-board ST-Link through `board/st_nucleo_g4.cfg`, connects
under hardware reset, and requires no external probe wiring.

Generated RP
profiles also set a validated adapter speed explicitly: 5 MHz for RP2040 and
2 MHz for RP2350. Without that setting, OpenOCD falls back to 100 kHz and
RP2350 flash discovery can exceed GDB's default remote timeout on Windows.

The full generated project should live outside the HAL checkout.
The `vscode/examples/` directory remains a place for lightweight configuration
snippets, not a checked-in firmware project.

The shared snippets and the generated `.vscode` files of the checked-in
examples use the repository-wide generated-artifact runner. An example's
manifest is written by hand and is only checked, never rewritten:

```bash
scripts/jh generate all --root . --check
scripts/jh generate all --root . --write
```

The first command is read-only and suitable for CI. The second refreshes every
tracked generated file from its source.

## VS Code Extensions

Check the active VS Code profile against the shared recommendation list:

```bash
scripts/jh ide extensions --root .
```

Install missing entries interactively:

```bash
scripts/jh ide extensions --root . --install
```

`--install --yes` provides explicit non-interactive consent for bootstrap or
automation. Every installation is followed by `code --list-extensions`
verification. Use `--code <path>` or `JH_VSCODE_CODE` when the VS Code command
is outside `PATH`.

## VS Code Keyboard Shortcuts

Project `.vscode/keybindings.reference.json` files are references only. VS Code
does not load them automatically and there is no repository-local keyboard
shortcut activation step. Shortcuts work only when the matching entries are
present in the real VS Code user file:

```text
~/.config/Code/User/keybindings.json
```

After migrating a project, make sure that global shortcuts call the maintained
task labels:

```text
Ctrl+Shift+1  Project: Build
Ctrl+Shift+2  Project: Upload
Ctrl+Shift+3  Project: Serial Monitor
Ctrl+Shift+4  Project: Upload (UF2 / BOOTSEL)
Ctrl+Shift+5  Project: Debug Probe Monitor
Ctrl+Shift+6  Project: Refresh IntelliSense
Ctrl+Shift+7  Project: Clean
Ctrl+Shift+8  Project: Upload (OTA)
Ctrl+Shift+9  Project: Config Dump
Ctrl+Shift+Alt+1  Project: Select board (GUI)
Ctrl+Shift+Alt+2  Project: Select board
Ctrl+Shift+Alt+3  Project: Discover OTA devices
```

Old bindings such as `Project: Monitor (persistent)` or
`Project: Monitor (Debug Probe)` will open the "Show all tasks" prompt once
the compatibility aliases are removed from project `tasks.json`.

If `Ctrl+Shift+3` does not start the monitor, inspect the real user
`keybindings.json` first. The correct binding is:

```json
{
    "key": "ctrl+shift+3",
    "command": "workbench.action.tasks.runTask",
    "args": "Project: Serial Monitor"
}
```

After editing the user keybindings file, reload the VS Code window if the old
binding is still cached.

After a successful CMake `build`, `upload`, or `upload-uf2`, `jh-vscode` prints
a compact ELF memory map overview when a `firmware.elf` artifact is available.
The overview is derived from `arm-none-eabi-objdump -h`, groups allocated
sections by FLASH/XIP, SRAM, PSRAM, and OTHER, and shows VMA/LMA placement,
section sizes, and short notes. Set `JH_VSCODE_MEMORY_OVERVIEW=0` to suppress
this extra console output.

The final build line identifies the target, board and CPU from the target
registry. For RP builds, it also shows the family ID checked in the UF2 file.
For example, a build for Pico prints

```text
Firmware: rp2040 / pico | ARM Cortex-M0+ | UF2 family verified: rp2040 (0xe48bff56)
```

The check also runs when Ninja has no work to do. A missing or mismatched
family ID on a flash page stops the build before `jh` publishes the firmware
or starts the upload. Switching boards keeps each build directory available
for incremental builds.

The `monitor` actions run `jh monitor` with the project, its configured port
and, when the monitor follows the project USB identity, that identity.
The serial monitor defaults to `--lock-policy wait`. `replace-own` may stop only
another JaszczurHAL monitor for the same project after validating its versioned
ownership marker, PID, and process start identity. The legacy `replace-any`
spelling follows the same ownership restriction and never terminates an
unrelated process.

For identity-enabled Pico projects, an implicitly configured monitor port may
follow the single CDC device matching the project's verified USB identity when
the saved path disappears or the host assigns a different `ttyACM` or COM
number.
This also covers replacing a board with another unit running the same firmware.
The monitor verifies a saved port even when its path still exists. If no
verified saved port is available, it opens exactly one matching device and
waits when zero or multiple devices match. An explicit `--port` remains pinned
to the requested path.

For identity-enabled serial uploads, `upload` verifies the selected serial port
before opening it. The adapter uses `jh serial list` and `jh serial check`.
Linux reads USB metadata from sysfs and resolves by-id aliases. Windows
enumerates COM ports and reads the USB product from the parent PnP device
when needed. Every configured stable field must match; incomplete metadata remains
unverified. First flashing a clean serial-only board whose identity is supplied
by its existing firmware must be an explicit operation with
`--allow-unverified-port --port <port>`. Default VS Code tasks must not pass
this flag.

Default application USB IDs come from `usbDevice` in the selected target
descriptor. Fixed programmer IDs come from the selected board's
`programming.usb` descriptor. Projects inherit application defaults and may
explicitly override them through `identity.usbVid` and `identity.usbPid`;
remove duplicated platform defaults from a manifest when the project should
follow board selection. Targets without USB metadata receive no invented IDs.
The firmware's default USB IDs and the host tools consume the same registry.
Project monitoring matches USB identity across native CDC and USB-UART bridges,
independently of the legacy Pico/ESP port classification. `config-dump --json`
shows the effective identity.

## Configuration Precedence

Target/board selection, manifest overlays, settings fallback, and local state
precedence are defined only in
[Target And Configuration Resolution](../doc/en/FwProjectWorkflow.md#target-and-configuration-resolution).

## Minimal Project Manifest

The maintained manifest example and overlay rules live in
[Minimal Manifest](../doc/en/FwProjectWorkflow.md#minimal-manifest).
Machine validation uses `schema/jh_vscode_project.schema.json`.

## USB Identity

USB identity means firmware descriptors visible to the host as
manufacturer/product, for example in `lsusb`, `dmesg`, VS Code Serial Monitor,
`/dev/serial/by-id`, or Windows COM metadata. Manifests may additionally pin
`usbVid`, `usbPid`, `usbSerialNumber`, `usbInterface`, or `usbLocation`. A COM
number is only a local selection stored in
`.vscode/jaszczurhal.local.json`; it is never treated as stable identity.

For ESP-IDF boards, `boards/profiles/<board>.json.programming.usb` describes
the programmer endpoint's fixed VID/PID. `jh-vscode` projects that fact into
the same verifier in memory; projects must not duplicate it in their manifest.
Application manufacturer, product, and `byIdHint` do not describe that endpoint
and are omitted. Serial number, interface, and USB location selectors remain
available to distinguish programmers with the same VID/PID.

For native RP builds, identity is injected through CMake cache entries:

```text
-DJH_USB_MANUFACTURER="Jaszczur"
-DJH_USB_PRODUCT="Router Reset"
-DJH_USB_VID=11914
-DJH_USB_PID=10
```

Enabled identity supplies the configured VID/PID and, when both are present,
manufacturer and product strings. Omitted fields use HAL defaults. Disabled
identity uses HAL's default descriptors.

`clear-identity` is a separate action. It requires `--project`, builds the
neutral firmware from `neutral_fw/rp_pico/` through the selected native Pico
SDK target and board, omits custom USB identity cache entries, and flashes a
verified serial target or one unambiguous BOOTSEL device. The neutral build
shares the project's build lock and publishes into `neutral_identity/`. When
the build finishes, `jh ide clear-identity` rechecks the board, assembly,
variant, USB identity, upload settings and port. A mismatch stops the action
with exit code 4 before reset.

`upload-uf2` is RP-family/UF2-only and intentionally keeps manual BOOTSEL simple:
it builds the project and calls `jh bootsel upload`. Like native RP `upload`, it
sends the UF2 image of that build, `artifacts.uf2` or else `firmware.uf2` of the
artifact directory. `jh compile` copies it before another build of the
directory can start. Before reset the adapter compares the upload settings
and selected artifact with the build result and the current project settings.
A mismatch stops the action with exit code 4. The tool
validates every 512-byte block before resetting the device or opening the
destination. It requires a single matching volume and copies the same bytes it
validated.
Linux mounts a single unmounted FAT candidate through `udisksctl` when needed.
Windows reads drive label and filesystem through WinAPI and uses the volume GUID
as the snapshot identity. Both hosts accept only `RPI-RP2`, `RP2350`, or
`RPI-RP2350`. Use target-neutral `upload` for STM32/OpenOCD.

When multiple BOOTSEL volumes are intentionally connected, pass
`--bootsel-volume <drive-root-or-volume-guid>`. The same value may be stored as
`bootselVolume` in the gitignored `.vscode/jaszczurhal.local.json`; a drive root
such as `E:\` is local to one Windows host. The upload still verifies the label
and FAT filesystem before using the selection.

For native RP targets, target-neutral `upload` uses the configured/verified CDC
port for the 1200-bps reset and then follows the same single-drive UF2 safety
rules. Before resetting the device, `jh bootsel upload` records the visible
volumes. It then waits for a new matching volume or the explicitly selected
one. On Windows it identifies volumes by GUID. When the configured CDC
path is stale because the selected board is already in BOOTSEL, `upload` falls
back to the single visible BOOTSEL device
instead of rejecting the missing serial identity. When a replacement board is
already running compatible firmware, a stale saved path may instead be replaced
by the single CDC port matching the project's verified USB identity. Zero or
multiple identity matches remain an error. An explicit `--port` never uses
either fallback. The first flash still requires manual BOOTSEL because blank
firmware has no CDC reset endpoint.

When `upload` finds this project's persistent serial monitor on the upload
port, it sends a per-port cooperative release request, waits for the monitor to
close the handle, keeps a short-lived project marker while the upload is in
progress, and lets the monitor reconnect after the board returns. A bounded
fallback may stop only the process whose PID and start identity still match the
ownership marker. Stale markers, PID reuse, and foreign port owners are never
terminated. Busy-port diagnostics include the validated marker PID when an OS
owner lookup is unavailable, as it is for COM ports on Windows.

On Windows, `jh bootsel upload` writes the UF2, flushes the destination handle and
closes it before reporting success. Read-only media, a disappearing drive,
short writes, and truncated or inconsistent UF2 artifacts fail with upload exit
code 6. The validator requires a complete block sequence for every family ID,
since the boot ROM ends a transfer where the family changes; this covers merged
OTA images as well.

## Native OTA

`upload-ota` is the network update path for native `rp2040` and `rp2350-arm`
WiFi board builds with `HAL_ENABLE_OTA`. It builds the project, takes the
`.ota` image of that build (see [OTA workflow](../doc/en/OTAWorkflow.md)), signs the image header with the configured password, transfers
it into the device's staging slot and waits for device acceptance. The password
is not embedded in the unsigned build artifact. The `rp2350-riscv` target can
build the OTA container and boot applier, but the current RISC-V board profile
has no CYW43 transport, so it has no operational network upload path.

For ESP-IDF projects, `upload-ota` performs the same production build and
device selection. While holding the build lock, `jh compile` requires
`HAL_ENABLE_OTA` in the resolved feature set and verifies the application BIN
against its size and SHA-256 in `jh_esp_idf_artifacts.json`. The uploader
checks the private copy against that digest and sends the raw application.
The ESP32-S3 device stages
the image in its inactive `two-ota-large` app partition and uses ESP-IDF
trial/confirm/rollback state. This path is implementation- and compile/link-
complete but still requires hardware, interruption, rollback, and negative-
security verification.

`ota-discover` broadcasts a JaszczurHAL discovery request and lists hostname,
address, target, port, slot size, image generation and boot mode. Upload
automatically selects one device matching the active target and configured
hostname. If several match, the generated task uses `--interactive`; automation
should set manifest `ota.host` or pass `--host <address>` explicitly.

The shared `ota` settings and RP-only `artifacts.ota` field are defined in
[OTA Manifest Configuration](../doc/en/FwProjectWorkflow.md#ota-manifest-configuration).
Keep secrets outside the tracked manifest with `ota.passwordEnv`. An inline
`ota.password` is intended only for development examples. Empty passwords are
rejected unless `ota.allowEmptyPassword` is explicitly true. With a non-empty
password, the host requires the shared HMAC-SHA256 AUTH2 exchange and rejects a
direct `OK` or legacy `AUTH` response. `allowEmptyPassword` explicitly permits
an unauthenticated development transfer; it does not configure a password on
the device. The host uses one connected UDP socket for invitation and AUTH2,
accepts only strict control-line framing, and transfers data only when the TCP
callback address matches the UDP peer selected by the OS.
The host callback defaults to TCP/8266, and discovery replies return to
UDP/8266. `runmefirst.sh` offers persistent, LAN-scoped firewall rules for
both after explicit confirmation.

Firmware integration, first installation, host firewall rules, keyboard
shortcuts, trial confirmation, rollback, recovery, and troubleshooting are
owned by [Native OTA Workflow](../doc/en/OTAWorkflow.md).

For RP, the first installation still uses the merged UF2 through BOOTSEL. That image
contains the boot applier and application. Later OTA boots are trials:
application code must call `hal_ota_confirm_boot_ex()` only after its startup
self-tests and required services succeed. Otherwise the boot applier rolls
back after the configured attempt limit. Manual BOOTSEL remains the recovery
path. ESP32-S3 recovery instead reflashes the complete validated ESP-IDF image
set over USB Serial/JTAG.

The reference application is
[`examples/25_ota`](../examples/25_ota/README.md). Its built-in WiFi transport
supports Pico W/RP2040 and Pico 2 W/RP2350 ARM. The RP2350 RISC-V image and boot
applier are buildable, but the repository does not yet provide a supported
CYW43 network backend for that ISA.

## Exit Codes

```text
0   Success.
1   Generic failure.
2   Invalid CLI usage.
3   Missing or invalid project configuration.
4   Ambiguous or unsafe device selection.
5   Build failed.
6   Upload failed.
7   Monitor failed.
8   Unsupported action, platform path, or incomplete launcher dependencies.
130 Firmware build canceled.
```

Exit code 7 covers every `jh monitor` run that does not end with Ctrl+C or a
replacement by another JaszczurHAL monitor, including one stopped by task
cancellation. Exit code 8 covers every host operation the active platform adapter does
not implement.

## Generated Files And Build Cache

Artifact roots, compile databases, generated adapters, target/board cache
isolation, stale-cache reset, and cache-key ownership are defined only in
[Build Directories And Generated Files](../doc/en/FwProjectWorkflow.md#build-directories-and-generated-files).
