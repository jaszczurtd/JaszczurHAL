<a id="native-windows-setup"></a>

# Setting up a native Windows environment

*Also available in [Polish](../pl/windows_setup.md).*

The JaszczurHAL setup script prepares a firmware development environment directly on Windows. It installs pinned tools without WSL, Git Bash, winget, Chocolatey, or a globally installed firmware toolchain.

The minimum supported system is Windows 10 1809 (build 17763), AMD64. Install Git for Windows and VS Code before cloning and opening the repository. The setup script manages Python, CMake, Ninja, GNU Arm Embedded, GNU RISC-V, OpenOCD, picotool, ccache, pyserial, and pinned source dependencies. On first use, the ESP32-S3 runner also prepares the pinned ESP-IDF revision and its official target tools in `third_party\esp-idf` and `%USERPROFILE%\.espressif`. The GNU Arm check includes GDB. Reusing an OpenOCD installation requires the CMSIS-DAP, ST-Link, RP2040, RP2350, and STM32G4 scripts used by the generated debug configurations.

Setup also builds the jh host CLI, which reads the project configuration when CMake configures firmware. It needs Visual Studio 2019, 2022 or 2026 with the MSVC x64/x86 toolset; the Build Tools edition with the C++ build tools workload is enough. The managed CMake predates the Visual Studio 2026 generator, so with that release setup builds jh with Ninja in the developer environment of the installation.

## Host settings

Native firmware builds require both long-path switches:

- Windows `LongPathsEnabled=1` under
  `HKLM\SYSTEM\CurrentControlSet\Control\FileSystem`;
- Git `core.longpaths=true`.

By default, setup checks both settings without changing them. If Git long-path support is missing, it prints the required command. Pass `-ConfigureHost` to permit changes to `core.longpaths`. The script can change the Windows registry setting only from an already elevated PowerShell session; it never elevates itself.

Endpoint scanning can substantially slow CMake/Ninja builds or quarantine new
`.exe`, `.elf`, and `.uf2` files. Keep the managed tools and build roots short,
and ask the administrator or security team for narrowly scoped exclusions when
measured build performance or quarantines require them. The bootstrap does not
change anti-malware configuration.

<a id="setup"></a>

## Installing and configuring tools

Keep the working copy on a local Windows volume, such as `C:`. The script rejects WSL UNC paths (`\\wsl.localhost\...`) because Git for Windows cannot safely manage and update that working copy.

Run Windows PowerShell 5.1 or newer from the repository root:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\runmefirst.ps1
```

The complete plan is printed before the first host or filesystem change. The
default locations are short user-local paths:

```text
%USERPROFILE%\.jh\tools
%USERPROFILE%\.jh\build
```

The managed Python 3.12 base lives below the tools root. Its isolated pyserial
environment is created at `.build\windows\venv`, where `jh-vscode.cmd` finds it
without a global `PATH` change.

Setup records the configuration in `.build\windows\host-environment.json`. Project tools use this file to select verified paths for CMake, Ninja, GNU Arm, GNU RISC-V, OpenOCD, picotool, Python, and the build root. `-VerifyOnly` compares the recorded state byte-for-byte with the configuration resolved by the current check.

Editor mode also merges the resolved debugger paths into the standard VS Code
user profile as `cortex-debug.openocdPath.windows` and
`cortex-debug.armToolchainPath.windows`. Existing JSONC comments and unrelated
settings are preserved. Before changing an existing file, setup saves
`settings.json.jaszczurhal.bak`; `-VerifyOnly` checks the two values without
writing. `-FirmwareOnly` leaves the VS Code profile unchanged.

Useful modes are:

```powershell
# Allow the documented long-path host settings to be repaired.
.\runmefirst.ps1 -ConfigureHost

# Explicitly allow installation of recommended VS Code extensions.
.\runmefirst.ps1 -InstallExtensions

# Prefer every pinned managed tool over a compatible system installation.
.\runmefirst.ps1 -Force

# Read-only component and host requirements check.
.\runmefirst.ps1 -VerifyOnly

# Check a headless firmware builder without requiring or configuring VS Code.
.\runmefirst.ps1 -FirmwareOnly
```

`-VerifyOnly` cannot be combined with either consent switch. A missing,
modified, or stale component fails the check without repair.
`-FirmwareOnly` changes only the final inventory classification: VS Code and
its extensions remain listed as optional, while every firmware prerequisite
stays required. CI combines this mode with `-ConfigureHost` during setup and
uses it again during the read-only verification pass.

The bootstrap reuses compatible system CMake, Ninja, GNU Arm, and OpenOCD
installations unless `-Force` is present. Managed archives are authenticated by
SHA-256, extracted through atomic directory replacement, and recorded with a
complete content manifest. The final report contains every resolved executable
path. OpenOCD reuse additionally requires a complete adjacent or conventional
`share\openocd\scripts` installation; an incomplete system package is skipped
in favor of the managed archive. Running setup again leaves valid components
unchanged.

## Cortex-Debug and probe drivers

Cortex-Debug uses the verified paths recorded during setup. To inspect the tools selected for a particular project, run `debug-tools`:

```powershell
.\vscode\entry\jh-vscode.cmd debug-tools `
  --project .\examples\01_core_runtime `
  --assembly pico2-arm --json
```

The result contains `openocd`, `gdb`, `armToolchainPath`, the OpenOCD scripts
root, and the target's diagnostic interface/target configuration pair.
Cortex-Debug resolves `arm-none-eabi-gdb` from the configured toolchain
directory. Generated launch configurations select the complete OpenOCD setup
for each profile and do not depend on project-private
`cortex-debug.gdbPath`, scripts-root, or SVD settings. The managed Raspberry Pi
OpenOCD archive finds its adjacent scripts directory without a global `PATH`
change.

Pico and Pico 2 BOOTSEL USB devices are debug targets and do not provide an
SWD probe over that connection. Cortex debugging requires a separate
Raspberry Pi Debug Probe, a Pico running Debug Probe/Picoprobe firmware, or a
compatible probe wired to SWD. The standard RP configuration uses
`interface/cmsis-dap.cfg`. The NUCLEO-G474RE profile uses its on-board ST-Link
through `board/st_nucleo_g4.cfg`, which selects SWD and the board's hardware
reset behavior; it does not require a separate probe or external SWD wiring.
Generated RP launch profiles set `adapter speed 5000` for RP2040 and
`adapter speed 2000` for RP2350. Do not remove these commands: the bare
CMSIS-DAP/target scripts otherwise fall back to 100 kHz, and RP2350 flash
discovery can exceed GDB's default remote timeout and desynchronize its initial
packet exchange on Windows.

The bootstrap inventories probe devices but does not install, replace, or
rebind Windows USB drivers. If OpenOCD reports that no matching CMSIS-DAP
device exists, check the physical SWD connection and Device Manager first. A
driver change is a separate administrator action: identify the exact probe
interface, review the probe vendor's current Windows instructions, and obtain
consent before changing it. Do not apply a USB driver to the Pico BOOTSEL mass
storage interface.

Connect the probe's `SWDIO` and `SWCLK` to the matching target pins and
connect their grounds. For NUCLEO-G474RE use the generated
`board/st_nucleo_g4.cfg` profile. A session using only `interface/stlink.cfg`
and `target/stm32g4x.cfg` may fail to detect a board that needs Nucleo's
hardware-reset configuration.

OpenOCD may report an old Debug Probe/Picoprobe firmware and enable a slower
compatibility workaround. This warning does not prevent SWD debugging. Update
the probe firmware separately using the probe vendor's instructions when the
lower transfer rate matters; the JaszczurHAL bootstrap does not modify probe
firmware.

HTTPS downloads on Windows use the operating system's `curl.exe` and Schannel
trust store with HTTPS-only redirects and TLS 1.2 or newer. This supports
managed enterprise TLS inspection without disabling certificate validation.
A download that ends with a timeout or HTTP 408, 429, 500, 502, 503 or 504 is
retried up to three times, five seconds apart. Every downloaded archive must
still match its pinned SHA-256 before extraction.

<a id="firmware-build-layout"></a>

## Build directories and output files

Firmware configuration uses Ninja by default on both Windows and Unix. A
project can select another generator with `cmake.generator` in
`.vscode/jaszczurhal.project.json`. The runtime passes its current verified
Python interpreter as `Python3_EXECUTABLE`, enables
`CMAKE_EXPORT_COMPILE_COMMANDS`, and supplies resolved host executable paths as
single process arguments so spaces and semicolon-separated CMake lists remain
intact.

On Windows, CMake caches and compiler dependency files live below the short
bootstrap `BuildRoot`, grouped by a stable project-path hash and target/board.
Final ELF, BIN, HEX, UF2, MAP and OTA files, and the copy of the compile
database, remain under the project's declared `buildDir`. `refresh-intellisense`
reads the database CMake wrote in the short CMake tree and copies its entries
unchanged to that stable project location.

Every successful build refreshes the selected target artifacts, even when Ninja has nothing to rebuild. Switching targets therefore cannot leave the previous target image in `buildDir`. Starting a build removes the stable set of uploadable files; a failed configuration or compilation cannot leave an old image available for a later upload.

`clean` checks path safety and then removes both managed directories.

ESP-IDF projects use their declared `buildDir` directly instead of the short
CMake cache root. The production runner still enforces that the directory is
below a project or repository `.build` root. It records only relative paths in
`jh_esp_idf_artifacts.json`, so the manifest and selected bootloader,
partition-table, application, log, and configuration artifacts can be uploaded
from Windows CI without embedding a runner-specific absolute path.

To check compilation and linking of the Phase 3 ESP32-S3 test project, run this in native PowerShell:

```powershell
.\vscode\entry\jh-vscode.cmd build `
  --project .\tests\fixtures\esp32s3_phase3
```

This project checks compilation and linking only. It does not validate uploading or monitoring on hardware. Device projects use `list-ports`, `upload`, and `monitor` with the COM port exposed by the board's USB Serial/JTAG interface.

The selected COM record must match the board registry's `303a:1001` programmer
identity. A stale port, mismatching VID/PID, or several auto-detected matches is
rejected. Upload cooperatively releases a JaszczurHAL-owned monitor and allows
it to reconnect after ESP-IDF resets the board. `--allow-unverified-port` is an
explicit escape hatch for a deliberately selected `--port`; generated tasks do
not use it. ESP32-S3 Debug builds and managed Cortex-Debug profiles are not
provided.

GitHub Actions builds a generated application from a Windows path containing spaces for RP2040, RP2350 ARM, RP2350 RISC-V, and STM32G474. Checks cover Ninja configuration, the static-library CMake target where applicable, representative firmware, declared artifacts, the CMake compilation database, and MSVC warning settings. They also verify that Windows-incompatible POSIX, FreeRTOS, and BearSSL host tests are explicitly marked as disabled. The MSVC job builds and runs a focused HAL CRC test and checks the portable BSD socket-header interface with `/W4 /permissive- /WX`. The full BSD adapter exports POSIX symbols rather than the Winsock ABI, so its tests run on firmware or a Linux host. BearSSL integration tests also require Linux because their test harness and transport use Bash and POSIX sockets.

The `windows-tooling` job caches the pinned ESP-IDF revision and official tools, performs a clean production build of `tests/fixtures/esp32s3_phase3`, and publishes its relocatable manifest, build log, bootloader, partition table, and application images. A successful CI build does not validate Phase 3 behavior on hardware.

The repository does not define a Windows static-analysis profile. The documented managed tool set and host environment provide neither `clang-tidy` nor `cppcheck`, and MSVC Build Tools are not a version-pinned setup component. Compilation with strict MSVC warnings remains the required Windows check. Add a static-analysis profile only with an authenticated, version-pinned analyzer executable so local and CI results remain comparable.

## Troubleshooting

Start with the read-only host and component check:

```powershell
.\runmefirst.ps1 -VerifyOnly
```

Common problems and remedies:

- A checkout reached through `\\wsl.localhost\...` is rejected. Clone or move
  the repository to a local Windows volume such as `C:` and run the native
  bootstrap there.
- GNU Arm reports missing C++ headers or Ninja cannot create dependency files.
  Keep `ToolsRoot` and `BuildRoot` short, then verify both Windows and Git
  long-path settings as described above.
- `jh-vscode.cmd` reports an incomplete launcher environment. Re-run setup and
  inspect `.build\windows\host-environment.json`; the launcher needs Python 3.
  The native `jh` executable handles serial and BOOTSEL operations.
- A COM upload reports access denied or a busy port. Run `Project: List ports`
  or `jh-vscode.cmd list-ports --project <path>` and inspect the reported
  identity and monitor-owner PID. The upload handoff closes only a verified
  JaszczurHAL monitor; close unrelated terminal programs manually.
- An ESP32-S3 COM port is rejected as unverified. Confirm that Device Manager
  or `list-ports --json` reports USB VID/PID `303a:1001` for the selected port;
  disconnect duplicate matching boards or pass the intended verified COM port
  explicitly.
- More than one BOOTSEL device is visible. Disconnect the extra board or pass
  the intended drive root or volume GUID with `--bootsel-volume`. The native
  `jh bootsel upload` command checks the volume label and FAT filesystem.
- Cortex-Debug cannot start OpenOCD or GDB. Run `debug-tools --json` for the
  selected project, confirm the reported files, then check the probe and target
  in Device Manager. Driver changes remain a separate administrator action.
- OTA callback discovery works but transfer cannot connect back to the host.
  Keep the active Windows network profile `Private` and inspect the scoped rule
  without changing it:

  ```powershell
  .\.build\windows\venv\Scripts\python.exe `
    .\scripts\configure_ota_firewall.py --check
  ```

Device selection, monitor ownership, BOOTSEL safety, and task behavior are
described in [JaszczurHAL VS Code Entry](../../vscode/README.md). OTA recovery and
trial/rollback diagnostics are in [Native OTA Workflow](OTAWorkflow.md).

<a id="current-support-boundary"></a>

## Supported workflows

Windows support covers project launching and compilation, generated VS Code task overrides, line-ending handling, component management, and host setup. It also includes the four-family CMake firmware build matrix, COM and BOOTSEL uploads, OTA firewall configuration, debug-tool discovery, socket-header portability checks, production ESP32-S3 ESP-IDF build/upload/monitor operations, and Windows CI.

Full POSIX socket, FreeRTOS POSIX, and Bash-driven BearSSL integration tests remain explicitly
Linux-only. The native Windows OTA callback, trial confirmation, and automatic
rollback have been validated on Pico 2 W over a trusted `Private` LAN.

OTA hardware requires local fixture credentials; hardware debug additionally
requires a connected SWD probe.

## Recorded SWD hardware checks

These results describe the tested setups; they do not establish support for
every probe, board, or Windows version.

The native Windows hardware smoke used an official Raspberry Pi Debug Probe
running firmware 2.3.1 and a Pico 2 W as the RP2350 Arm target. Windows exposed the probe through the Microsoft WinUSB driver;
no
driver installation or rebinding was required. Managed OpenOCD detected both
Cortex-M33 cores, and managed GNU Arm GDB loaded a Debug ELF, stopped at
`main`, resumed to `app_start`, and detached. A final OpenOCD `reset run`
returned the application USB CDC port.

The native STM32 hardware smoke used a NUCLEO-G474RE with its on-board ST-Link
V3J9M3 (`0483:374e`) on Windows 10 LTSC. Managed OpenOCD
`0.12.0+dev (2026-07-01-10:44)` detected a Cortex-M4 r0p1, 512 KiB of dual-bank
flash, six breakpoints, and four watchpoints. Managed GNU Arm GDB programmed
the representative `01_core_runtime` Debug image, stopped first at `main` and
then at `app_start`, detached cleanly, and issued `reset run`.
