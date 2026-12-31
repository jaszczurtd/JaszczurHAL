<a id="jaszczurhal-library-compilation"></a>

# Building JaszczurHAL

*Also available in [Polish](../pl/lib_compilation.md).*

<a id="tldr"></a>

## Essential commands

```bash
./scripts/build_link_library.sh --target rp2040
./scripts/build_link_library.sh --target rp2350-arm
./scripts/build_link_library.sh --target rp2350-riscv
./scripts/build_link_library.sh --target stm32g474
./scripts/build_link_library.sh --target esp32s3
```

> **Part of [JaszczurHAL API Reference](JaszczurHAL_API.md)**

JaszczurHAL uses CMake for host, RP, and STM32 builds. For ESP32, `jh esp` runs the pinned ESP-IDF build system. Embedded builds select a target and physical board from the registry described in [Target and board profiles](boards_profiles_howto.md).

The linkable-library runners live in [`link_libraries/`](../../link_libraries/README.md), one directory per build family. `scripts/build_link_library.sh --target <id>` reads the target's build provider from the registry and starts the matching family runner with the remaining options. Every runner accepts the same core options: `--target`, `--board`, `--all-features`, `--library-only`, `--freertos`, `-p`/`--project-config`, `-D`, `-o`/`--output`, `--clean` and `-j`/`--jobs`. `-p` names one directory with `hal_project_config.h`. That header and the `-D` definitions are evaluated by `jh config cmake`, the reader that firmware projects use, so the header may test the target selector and those definitions.

For the Pico SDK and STM32 families the runner scripts check the provider and start `jh library build`, which applies the output rules, prepares the managed components, configures and builds the CMake project and checks the result. The options and their meaning stay those of the runners; the [`tools/jh` README](../../tools/jh/README.md) lists them.

| Target | Default board | Build entry | Backend selector |
|---|---|---|---|
| Host mock | - | repository-root CMake | `HAL_TARGET_MOCK` |
| RP2040 | `pico` | `link_libraries/rp_pico_lib/` | `HAL_TARGET_RP2040` |
| RP2350 ARM | `pico2` | `link_libraries/rp_pico_lib/` | `HAL_TARGET_RP2350_ARM` |
| RP2350 RISC-V | `pico2` | `link_libraries/rp_pico_lib/` | `HAL_TARGET_RP2350_RISCV` |
| STM32G474 | `nucleo-g474re` | `link_libraries/stm32_lib/` | `HAL_TARGET_STM32G474` |
| ESP32-S3 | `waveshare-esp32-s3-zero` | `link_libraries/esp32_lib/` | `HAL_TARGET_ESP32_S3` |
| ESP32 (experimental) | `esp32-devkitc-v4` | `link_libraries/esp32_lib/` | `HAL_TARGET_ESP32` |

Repository-produced artifacts stay below `.build/`. The helper scripts reject
an output path outside this directory.

`--all-features` selects the target's requestable features within its hardware
limits. On STM32G474 without `device_tree.json`, it omits networking and
Bluetooth and any features that depend on them: no base STM32 board carries
a radio. To include them, provide an assembly with PIM730, for example:

```bash
./scripts/build_link_library.sh --target stm32g474 \
  --project-config examples/08_mqtt --assembly nucleo-pim730 \
  --all-features --library-only
```

An explicit request for CYW43 on a base Nucleo without the radio node is an
error; `--all-features` does not invent wiring.

## Target and board compatibility

The public target selectors live in `src/hal/core/hal_target.h`. Define exactly one
selector when a toolchain does not provide enough information for automatic
detection:

```c
#define HAL_TARGET_RP2040
#define HAL_TARGET_RP2350_ARM
#define HAL_TARGET_RP2350_RISCV
#define HAL_TARGET_STM32G474
#define HAL_TARGET_ESP32
#define HAL_TARGET_ESP32_S3
#define HAL_TARGET_MOCK
```

After target selection, `hal_target.h` defines these values for backend code:

| Macro | Value `1` selects |
|---|---|
| `HAL_TARGET_IS_RP2040` | RP2040 |
| `HAL_TARGET_IS_RP2350_ARM` | RP2350 Arm |
| `HAL_TARGET_IS_RP2350_RISCV` | RP2350 RISC-V |
| `HAL_TARGET_IS_STM32G474` | STM32G474 |
| `HAL_TARGET_IS_ESP32` | ESP32 |
| `HAL_TARGET_IS_ESP32_S3` | ESP32-S3 |
| `HAL_TARGET_IS_MOCK` | Mock |
| `HAL_TARGET_IS_RP` | Any RP target |
| `HAL_TARGET_IS_ESP32_FAMILY` | Either ESP32 target |
| `HAL_RP_ARCH_ARM` | RP2040 or RP2350 Arm |
| `HAL_RP_ARCH_RISCV` | RP2350 RISC-V |

Each is always defined as `0` or `1`; test its value with `#if`, for example
`#if HAL_TARGET_IS_RP`. `HAL_TARGET_NAME` contains the selected tooling ID
as a string, such as `"rp2350-arm"` or `"esp32s3"`. Project configuration
headers use the original `HAL_TARGET_*` selectors because these derived
values do not yet exist when the header is read.

`JH_TARGET` identifies the processor and execution platform. `JH_BOARD`
identifies the physical board profile. The source tree tracks the generated
global registry and fallback under `src/hal/generated/`. Each build generates:

```text
include/generated/
  jh_board_config.h
  jh_link_contract.h
```

The generated compatibility symbol has the form
`jh_board_contract_<target>_<board>_<featureHash>`. It makes mismatched
libraries, board headers, and feature sets fail during linking. Keep
`libJaszczurHAL.a` together with the generated headers from the same build.

Feature configuration distinguishes two sets:

- `requestedFeatures`: features specified directly through CMake definitions and `hal_project_config.h`;
- `resolvedFeatures`: the sorted set of requested features and all transitive registry dependencies, used to select sources, dependencies, and the link signature.

Feature entries may include additional `buildEffects`. Generated CMake data selects sources for each feature and repository-managed BearSSL, LittleFS, or SX126x source manifests for RP and STM32. ESP-IDF uses the same entries for portable sources and adds its ESP32-specific files locally. The relevant build scripts define board configuration, target adapters, flash layout, and special firmware images.

A target may require an additional feature. ESP32-S3 always adds `HAL_ENABLE_FREERTOS` and records the target as its source because ESP-IDF starts the scheduler before `app_main()`.

The resolved board JSON stores both feature sets and the full digest of the dependency-resolved set. `features` remains an alias for `resolvedFeatures`. The 12-character `featureHash` is derived from SHA-256 over `hal.profileId` followed by sorted feature names serialized with `=1`. An additional request that leaves the resolved set unchanged also leaves the library signature unchanged.

The JSON also records `boardCompileDefinitions`. CMake exposes them as `JH_BOARD_COMPILE_DEFINITIONS`, and `jh_board_config.h` provides them to projects compiled directly.

Two conditional rules remain outside registry v1: AT24C256 EEPROM can add I2C,
and GPS can add UART when no serial transport was requested. They remain in
`hal_config.h` and are outside feature-hash equivalence. Target, board,
provider, capability, and tunable checks also remain there.

Validate feature inputs strictly before a release build:

```bash
scripts/jh feature lint --root . --input-root .
scripts/jh feature lint --root . --effective --input-root . \
  --resolution-output .build/effective-feature-resolution.json
```

Both commands fail on invalid configuration. Use `--report-only` for temporary migration audits, not as a replacement for normal quality checks.

## Installed package and direct compiler use

After configuring and building the static library for the selected platform, create a complete installation from that same configuration:

Template - replace the values in `<...>` before running:

```text
cmake --install .build/static/<target>/<board> \
  --prefix .build/install/<target>/<board>
```

`scripts/jh library install --build-dir <build> --prefix <prefix>` runs the same installation and fails when the installed archive is missing. `scripts/jh library inspect --prefix <prefix>` lists the installed files with their SHA-256 and, for a device tree package, the identity from its record.

The relevant installed files are:

```text
include/
  JaszczurHAL.h
  hal/generated/
    jh_hal_features.h
    jh_board_registry.h
    jh_board_fallback_config.h
  generated/
    jh_board_config.h
    jh_link_contract.h
  jb/
    abi.h
    array.h
    status.h
lib/
  libJaszczurHAL.a
  cmake/jhbase/
share/JaszczurHAL/generated/
  jh_link_contract_reference.c
  jh_board_resolved.json
```

Other public HAL headers are installed under `include/`. `include/jb/` holds the jhbase headers that HAL headers include (status codes, `COUNTOF`, endian helpers, network addresses, the SHA-256 core, the HTTP server and its file service; their code is part of `libJaszczurHAL.a`), and `lib/cmake/jhbase/` records the jhbase revision and ABI profile. Treat the entire installation as one package. For direct compiler use, add `include/` and `include/generated/` to the include paths and define the target selector and requested features recorded in `jh_board_resolved.json`. Also compile `share/JaszczurHAL/generated/jh_link_contract_reference.c` and link the resulting object with `lib/libJaszczurHAL.a`. For example:

Template - replace the values in `<...>` before running:

```text
"${CXX}" <target compile flags> \
  -I<prefix>/include -I<prefix>/include/generated \
  -DHAL_TARGET_<TARGET>=1 -D<REQUESTED_FEATURE>=1 \
  -c app.cpp -o app.o
"${CC}" <target compile flags> \
  -I<prefix>/include -I<prefix>/include/generated \
  -c <prefix>/share/JaszczurHAL/generated/jh_link_contract_reference.c \
  -o jh_link_contract_reference.o
"${CXX}" <target link flags> app.o jh_link_contract_reference.o \
  <prefix>/lib/libJaszczurHAL.a <platform libraries> -o firmware.elf
```

If the requested features include `HAL_ENABLE_STACK_PROTECTOR`, add `-fstack-protector-strong` when compiling every application C/C++ file. Native firmware CMake configurations do this automatically. The installed library already provides `__stack_chk_guard` / `__stack_chk_fail`; do not add a second stack-protection runtime.

RP and STM32 packages built with TLS include `lib/libjh_bearssl.a` and the
BearSSL license under `share/JaszczurHAL/licenses/`. When linking directly,
place the BearSSL archive after `lib/libJaszczurHAL.a` and before the
platform libraries. For a device tree package, `jh_link_hal_package` reads
the BearSSL entry in the package record and adds both archives in this order.
With an older TLS package, add your own BearSSL archive to the application
target after calling `jh_link_hal_package`.

`hal_config.h` includes the installed generated feature header, giving direct compiler builds the same dependency set without running Python. `jh_board_config.h` also provides the definitions in `jh_board_resolved.json.boardCompileDefinitions`, including radio implementation, bus, stack, and pin selections. Pass only the target selector and recorded feature requests on the command line; do not repeat board-profile definitions with `-D`.

The generated signature reference uses GCC/Clang `constructor, used` attributes. The compatibility check remains active under `--gc-sections` when the supported linker script retains constructor arrays. The target SDK, startup objects, linker script, and platform libraries are still required.

### Package from a device tree

When the `--project-config` directory holds `device_tree.json`, select the assembly instead of the board:

Template - replace the values in `<...>` before running:

```text
./scripts/build_link_library.sh --target stm32g474 \
  --assembly canhat -p path/to/config --library-only
cmake --install .build/static/stm32g474/canhat/<key> --prefix <prefix>
```

The package then also contains `include/generated/jh_hardware.h`, and `share/JaszczurHAL/generated/` holds `jh_hardware_resolved.json`, `jh_hardware_config.json` and `jh_hardware_config.cmake` instead of `jh_board_resolved.json`. Its configuration comes from the directory alone: the runner adds no default features and no `-D` board definitions of its own.

An application using the package computes the configuration it expects from its own `device_tree.json` and `hal_project_config.h`:

- In CMake, include `cmake/jh_hal_package.cmake` from the JaszczurHAL checkout and call `jh_link_hal_package(app PACKAGE <prefix> CONFIG_DIR <config> ASSEMBLY <key>)`. Call it after setting the target's compile options: the expected configuration includes the ABI the compiler reports for them, together with `CMAKE_C_FLAGS` and `CMAKE_C_FLAGS_<CONFIG>`. Options in generator expressions are checked when the application's link-signature reference compiles; a different ABI then stops the build with `#error`. The package's `jh_board_config.h` also checks the struct layout in every unit that includes HAL headers, so packing or enum size set for a single source file, or a `#pragma pack` around the include, stops the compile as well. A package built for other hardware, features, ABI or struct layout stops the configure with `JH-HW-PACKAGE`.
- With the compiler alone, run `scripts/jh hardware resolve` and `finalize` on the application's configuration, passing `--compiler` and every ABI flag as `--compiler-flag=...`, and compile the `jh_link_contract_reference.c` they produce instead of the package's copy. Add `include/`, `include/generated/` and the configuration directory to the include paths and define the target selector, `JH_HARDWARE_HEADER="<prefix>/include/generated/jh_hardware.h"` and the `JH_BOARD_COMPILE_DEFINITIONS` from the package record. Another package then fails to link with an undefined `jh_board_contract_*` symbol.

<a id="host-mock"></a>

## Host tests with the mock implementation

The repository-root project builds the deterministic mock implementation and test executables:

```bash
cmake -S . -B .build/host
cmake --build .build/host --parallel
ctest --test-dir .build/host --output-on-failure
```

The host build needs a native C/C++ toolchain and CMake. It does not need an
embedded SDK or cross compiler.

## RP2040 and RP2350

RP builds use the official Pico SDK version pinned by the repository, the generated board profile, and the application entry point supplied by HAL.

### Helper script

From the repository root:

```bash
# RP2040 / Pico
./scripts/build_rp_pico_lib.sh

# RP2040 / Pico with an example application
./scripts/build_rp_pico_lib.sh \
  --target rp2040 \
  --assembly pico \
  --example 01_core_runtime

# RP2350 ARM
./scripts/build_rp_pico_lib.sh --target rp2350-arm

# RP2350 RISC-V
./scripts/build_rp_pico_lib.sh --target rp2350-riscv

# Native FreeRTOS SMP
./scripts/build_rp_pico_lib.sh --target rp2040 --freertos

# Linkable static library only, without firmware probes
./scripts/build_rp_pico_lib.sh --target rp2040 --library-only
```

The main options are:

| Option | Meaning |
|---|---|
| `--target NAME` | `rp2040`, `rp2350-arm`, or `rp2350-riscv` |
| `--board NAME` | Board profile compatible with the selected target |
| `--example NAME` | Build `examples/NAME` as firmware from all its sources and its own `hal_project_config.h` |
| `--freertos` | Enable the pinned FreeRTOS SMP kernel |
| `--library-only` | Build only the linkable `libJaszczurHAL.a` target, without firmware probes |
| `-p`, `--project-config DIR` | Directory containing `hal_project_config.h` |
| `-D KEY=VALUE` | Additional HAL definition; repeatable |
| `--sdk-dir PATH` | Pico SDK checkout |
| `--toolchain PATH` | Cross-toolchain root |
| `--picotool-dir PATH` | `picotool` source checkout |
| `-o`, `--output DIR` | Build directory below `.build/` |
| `--clean` | Recreate the selected build directory |
| `-j`, `--jobs N` | Parallel build jobs |

When switching an existing RP2350 RISC-V build to the shared toolchain,
use `--clean` for the library helper or a fresh build directory for direct
CMake. Pico SDK caches the compiler path in the generated CMake tree.

The default output is `.build/static/<target>/<board>/`. A default build
verifies the static library and complete ELF/BIN/UF2 probe set; a
`--library-only` build verifies only the archive:

```text
.build/static/<target>/<board>/
  libJaszczurHAL.a
  include/generated/
  jh_rp_pico_artifact_probe.{elf,bin,uf2}
  jh_rp_pico_core1_probe.{elf,bin,uf2}
  jh_rp_pico_firmware.{elf,bin,uf2}  # with --example
```

The core-1 probe checks application-entry and multicore symbols. In bare-metal configurations, `app_task1()` runs on core 1 provided by Pico SDK. With FreeRTOS, HAL creates tasks with CPU affinity and starts the scheduler.

### Direct CMake build

The helper prepares pinned dependencies and supplies the cache variables.
When `HAL_ENABLE_FREERTOS` is selected, CMake verifies FreeRTOS-Kernel through
`jh components ensure --check`. Prepare the pinned checkout with the setup
script or `scripts/ensure_freertos_kernel.sh --enable`. To use your own
checkout, initialize its pinned submodules and set `JH_FREERTOS_KERNEL_DIR`.
After preparing the dependencies, configure a basic RP2040 build:

```bash
cmake -S link_libraries/rp_pico_lib -B .build/manual/rp2040-pico \
  -DPICO_SDK_PATH="$PWD/third_party/pico-sdk" \
  -DJH_PICOTOOL_EXECUTABLE="$PWD/.build/tools/picotool/picotool" \
  -DJH_TARGET=rp2040 \
  -DJH_BOARD=pico
cmake --build .build/manual/rp2040-pico --parallel
```

For an application directory, add:

```bash
-DJH_RP_PICO_APP_DIR="$PWD/examples/01_core_runtime" \
-DHAL_PROJECT_CONFIG_DIR="$PWD/examples/01_core_runtime"
```

The application provides `app_start()`, `app_task0()`, and optionally `app_task1()`. `src/hal_app_entry.cpp` defines `main()` and invokes these functions according to the selected bare-metal or FreeRTOS execution model.

<a id="embedding-the-rp-cmake-support"></a>

### Using the RP CMake integration in your project

Projects using the shared target-selection workflow include `cmake/targets/rp-pico.cmake`. A custom Pico SDK CMake project can use the same integration:

```cmake
include(path/to/JaszczurHAL/cmake/jh_rp_pico_sdk.cmake)

add_executable(firmware
    app.cpp
)
jh_add_rp_pico_firmware(firmware)
```

The helper attaches the HAL, generated board metadata, selected Pico SDK
libraries, linker layout, application entry, and ELF/BIN/UF2 post-processing.

Flash layout, persistent storage, OTA slots, and RAM ownership are documented
in [RP memory map](../../link_libraries/rp_pico_lib/MEMORY_MAP.md).

## STM32G474

The STM32G474 build produces a static library for the generated board profile. `--target` selects the STM32 registry target; `stm32g474` is the default and currently the only one:

```bash
# Bare-metal
./scripts/build_stm32_lib.sh

# FreeRTOS
./scripts/build_stm32_lib.sh --freertos

# Project configuration and extra features
./scripts/build_stm32_lib.sh \
  --board nucleo-g474re \
  -p /path/to/firmware \
  -D HAL_ENABLE_MCP2515 \
  -D HAL_ENABLE_LITTLEFS
```

The default output is:

```text
.build/static/stm32g474/nucleo-g474re/
  libJaszczurHAL.a
  include/generated/
```

Direct CMake configuration uses the supplied toolchain:

```bash
cmake -S link_libraries/stm32_lib -B .build/manual/stm32g474-nucleo \
  -DCMAKE_TOOLCHAIN_FILE=link_libraries/stm32_lib/toolchain_stm32g474.cmake \
  -DJH_TARGET=stm32g474 \
  -DJH_BOARD=nucleo-g474re
cmake --build .build/manual/stm32g474-nucleo --parallel
```

The same implementation can be built with the host compiler for basic checks and to generate the STM32 compilation database for clang-tidy. This mode leaves `JH_STM32G474_HW` undefined and must be enabled explicitly. A missing cross toolchain therefore cannot silently create a host library instead of firmware:

```bash
cmake -S link_libraries/stm32_lib -B .build/manual/stm32g474-host \
  -DJH_STM32_HOST_SANITY=ON \
  -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
cmake --build .build/manual/stm32g474-host --parallel
```

Without either `CMAKE_TOOLCHAIN_FILE` or `JH_STM32_HOST_SANITY` the
configuration stops and names both options. Generated board files stay inside
the CMake build tree, so keep the build directory under a `.build` root.

Pass project features through `EXTRA_HAL_DEFINES` or `scripts/build_stm32_lib.sh -D ...`.
`HAL_ENABLE_FREERTOS` enables the pinned kernel. The build helper prepares it
for `--freertos` or explicit `-D HAL_ENABLE_FREERTOS`. When the feature is
selected in `hal_project_config.h`, prepare the dependencies with setup
before configuring. CMake verifies the checkout selected by
`JH_FREERTOS_KERNEL_DIR`.

Bare-metal firmware uses a cooperative loop through the generated HAL application entry. FreeRTOS firmware uses scheduler-managed tasks.

The firmware link must include the generated link-signature reference object and use
the matching linker configuration. Its constructor root keeps the reference
live when `--gc-sections` is enabled; a missing or mismatched archive therefore
still fails with the expected undefined compatibility symbol. See
[STM32G474 memory map](../../link_libraries/stm32_lib/MEMORY_MAP.md) for flash, SRAM, persistent
storage, and OTA reservations.

## ESP32-S3 with ESP-IDF

`scripts/build_esp32_lib.sh` produces the same library layout as the RP and STM32 runners. It checks the provider and starts `jh library build`, which builds the minimal ESP-IDF application in `link_libraries/esp32_lib/` with the ESP-IDF backend of `jh esp` and publishes the JaszczurHAL component archive next to the generated board headers:

```bash
# Core runtime only, default board.
./scripts/build_esp32_lib.sh --target esp32s3

# Every feature the target supports.
./scripts/build_esp32_lib.sh --target esp32s3 --all-features

# Project configuration and extra features.
./scripts/build_esp32_lib.sh \
  --target esp32s3 \
  -p /path/to/firmware \
  -D HAL_ENABLE_WIFI \
  -D HAL_ENABLE_MQTT
```

```text
.build/static/esp32s3/waveshare-esp32-s3-zero/
  libJaszczurHAL.a
  include/generated/
  esp32_lib.elf              # link probe application
  esp-idf/, bootloader/, ... # ESP-IDF build tree
```

Without `-p` the probe's own `hal_project_config.h` requests no features, so the archive holds the core runtime; ESP-IDF always supplies FreeRTOS. `--all-features` requests every directly requestable feature from the target's `supportedFeatures` list. `--library-only` and `--freertos` are accepted for parity with the other runners: ESP-IDF always links the probe application and always provides FreeRTOS.

After building, use `cmake --install` as described under "Installed package and direct compiler use". The installation contains the HAL archive, public and generated headers, the jhbase status package with its revision and ABI profile, and the configuration records from that build. The archive still depends on the ESP-IDF components and `sdkconfig` that produced it. Link a complete firmware from an ESP-IDF project configured for the same target, board and feature set.

Build firmware with `scripts/jh esp build`. Use `scripts/jh esp artifacts` to check the build or `scripts/jh esp flash` to verify its images and write them over the selected serial port.

Template - replace the values in `<...>` before running:

```text
# Clean build using the target's default board.
scripts/jh esp build --root . \
  --project tests/fixtures/esp32s3_phase3 \
  --target esp32s3 --board waveshare-esp32-s3-zero --clean

# Revalidate an existing build without compiling.
scripts/jh esp artifacts --root . \
  --project tests/fixtures/esp32s3_phase3 \
  --target esp32s3 --board waveshare-esp32-s3-zero

# Revalidate, then flash an application project at its manifest offsets.
scripts/jh esp flash --root . \
  --project path/to/esp32-project \
  --target esp32s3 --board waveshare-esp32-s3-zero \
  --port /dev/serial/by-id/<Espressif-USB-Serial-JTAG-device>
```

`tests/fixtures/esp32s3_phase3` is a compile/link test configuration used by CI and Gate 8. It enables all ESP32-S3 implementations delivered through Phase 3 and checks feature dependencies, component selection, compilation, linking, partition generation, and artifact publication. It does not test runtime behavior on hardware.

The default build directory is
`<project>/.build/esp-idf/esp32s3/waveshare-esp32-s3-zero/`. `--output` may
select another location below the project or repository `.build` root.
Repeatable `--source` arguments replace automatic discovery; without them, the
runner includes supported source files in the project root and recursively
under `src/`. `--variant <id>` selects a variant declared in the project
header, repeatable `--define` arguments are meant for static library builds,
`--all-features` requests the target's full requestable set, and
`--project-config DIR` reads `hal_project_config.h` from a directory outside
the project. `--idf-dir` or `JH_ESP_IDF_DIR` selects an externally managed
checkout only after its exact pin and tools pass verification.

The runner generates board-derived flash/PSRAM `sdkconfig` defaults, selects the
[partition table](FwProjectWorkflow.md#esp32-partitions), builds the project
sources with a small JaszczurHAL integration component, and validates the
result before publishing `jh_esp_idf_artifacts.json`. The manifest contains
relative paths for the ELF, MAP, application BIN, bootloader, partition table,
compile database, generated board/link metadata, and logs. Its ordered
`flashImages` retain each offset, size, and SHA-256. Configuration provenance
includes the final `sdkconfig` digest and selected partition profile; toolchain
provenance includes the pinned ESP-IDF version/commit, actual compiler, CMake,
Ninja, IDF Python and esptool versions, and the ESP-IDF `tools.json` digest.

ESP32-S3 always enables `HAL_ENABLE_FREERTOS`. It also supports the delivered Phase 2 peripheral flags, the Phase 3 network and service features, and the portable drivers that only need those buses: sensors, displays, touch, NFC, I/O expanders, CAN over MCP2515, GPS and cellular modems, the command router, JSON and image codecs, FatFs over SPI, and PWM audio through DACless. The runner prepares the managed cJSON, LodePNG, TJpgDec and FatFs sources on demand and adds their include directories to the component. The baseline component contains system, synchronization, GPIO, ADC, simple PWM, serial, diagnostics, hardware and software timers, and the PID controller. A directly requested or implied feature outside the descriptor's allowlist fails with `[JH-CFG-UNSUPPORTED]`.

Generated project CMake contains the resolved feature set, source list, and public/private ESP-IDF component dependencies. The component configuration uses these lists instead of maintaining a separate source graph. The source lists and component dependencies per feature come from `config/tooling/esp_idf_components.json`.

<a id="repository-workspace-and-vs-code"></a>

## Working in the repository with VS Code

To build static libraries in VS Code, open the JaszczurHAL repository root. This workflow is separate from building a firmware project but uses the same task names:

| Shortcut | Repository task |
|---|---|
| `Ctrl+Shift+1` | `Project: Build` |
| `Ctrl+Shift+6` | `Project: Refresh IntelliSense` |
| `Ctrl+Shift+7` | `Project: Clean` |
| `Ctrl+Shift+0` | `Project: Install library` |
| `Ctrl+Shift+Alt+1` | `Project: Select board (GUI)` |
| `Ctrl+Shift+Alt+2` | `Project: Select board` |

The initial profile is `rp2040:pico`. Selection reads target and board data
from `boards/` and is stored in the gitignored
`.vscode/jaszczurhal.library.local.json`. Supported profiles include host mock,
the three RP targets, STM32G474 and the ESP-IDF targets. Hardware profiles
build through `scripts/build_link_library.sh --library-only`. Build artifacts
stay in:

```text
.build/vscode/library/<target>/<board>/
```

A profile can also come from a configuration directory with
`device_tree.json`: `Library: Select device tree configuration` asks for the
directory and lists its assemblies with their variants, and
`scripts/jh ide library --root . --action select --config-dir <dir>
--assembly <key> [--variant <id>]` does the same from a terminal. The state
then keeps only the directory, assembly and variant; target and board come
from the assembly. Such a profile builds and installs into
`<target>/<assembly>/<digest>/`, where the digest names the directory and
variant, so two projects or variants never share a tree. `--config-dir`,
`--assembly` and `--variant` given to `build`, `install`, `clean`,
`refresh-intellisense` or `config-dump` replace the stored profile for that
command, which is then not read; `select` replaces a stored profile even when
it no longer resolves.

`Project: Build` creates the library for the active profile and selects its compilation database for cpptools. `Project: Refresh IntelliSense` performs the same incremental build, then regenerates the gitignored `.vscode/c_cpp_properties.json`. Hardware configurations produce `libJaszczurHAL.a`; the mock produces `libhal_mock.a`.

`Project: Install library` builds the active RP or STM32 profile and installs the library, public and generated headers, and signature data to `.build/install/<target>/<board>/`. The mock and ESP-IDF profiles do not support this IDE action. For ESP-IDF, install the completed build with `cmake --install` as described above. `Project: Clean` removes only the active profile's build and installation directories and its generated IntelliSense file. Other configurations, managed tools, and dependency sources are preserved.

Version-controlled `.vscode` files in the repository root are generated from the board registry. After changing the registry or tasks, check or regenerate the generated files:

```bash
scripts/jh generate all --root . --check
scripts/jh generate all --root . --write
```

Upload, serial-monitor, and debug-probe shortcuts remain firmware-only and are
intentionally undefined when the repository root is open.

## Firmware projects and VS Code

Create a project, inspect its configuration, and build it with:

```bash
./scripts/jh ide create-example --root . --output /path/to/project
./vscode/entry/jh-vscode config-dump --project /path/to/project
./vscode/entry/jh-vscode build --project /path/to/project
```

Generated projects provide build, upload, monitor, debug, OTA, and test tasks configured for the selected board. See [Firmware Project Workflow](FwProjectWorkflow.md) and [VS Code integration](../../vscode/README.md).
