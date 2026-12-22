# Managed Third-Party Components

This directory contains two kinds of entries:

- tracked `*_version.conf` files that pin the managed components; the utf8proc,
  Unity, cppcheck, PMD and RISC-V toolchain pins are not among them, because the
  pinned jhbase checkout supplies them from its own `third_party/`;
- git-ignored source, tool, and toolchain installations reconstructed from
  those pins.

Synchronize all components with:

```bash
./third_party/update_components.sh
```

The updater fetches missing components and replaces any installation whose
version or Git commit differs from its tracked configuration. Then it updates
the SBOM, `security/sbom.cdx.json`, when the pins change its content;
`--no-sbom` skips that step. To check the current installations without
changing them, run:

```bash
./third_party/update_components.sh --verify-only
```

`runmefirst.sh` invokes the updater with `--no-sbom` after installing its Linux
host prerequisites, as every Linux CI job does. `runmefirst.ps1` uses the same Python component manager for
native Windows. Individual `scripts/ensure_*.sh` helpers remain available as
focused Unix compatibility launchers, while the central updater is the normal
entry point.

## Source dependencies

| Component | Pin | Managed checkout | Purpose |
|-----------|-----|------------------|---------|
| jhbase | `jhbase_version.conf` | `jhbase/` | Basics library of the C tooling plan (UTF-8, JSON, exact numbers, writer); defines `hal_status_t` and `COUNTOF` for every HAL build, and its `third_party/*_version.conf` are the only pins of utf8proc, Unity, cppcheck, PMD and the RISC-V toolchain |
| utf8proc | `jhbase/third_party/utf8proc_version.conf` | `utf8proc/` | Optional Unicode normalization and character properties in jhbase; kept outside its clean checkout |
| libyaml | `libyaml_version.conf` | `libyaml/` | Parses the GitHub Actions workflow for the host tests |
| tomlc17 | `tomlc17_version.conf` | `tomlc17/` | Parses vulnerability decisions for the scanners and their host tests |
| PCRE2 | `pcre2_version.conf` | `pcre2/` | Host-only regex backend for `jh` schema validation; static PCRE2-8 without JIT |
| BearSSL | `bearssl_version.conf` | `BearSSL/` | TLS engine used by host, RP and STM32 builds |
| cJSON | `cjson_version.conf` | `cJSON/` | JSON parser and utility API |
| LodePNG | `lodepng_version.conf` | `lodepng/` | Memory-oriented PNG codec |
| TJpg_Decoder | `jpeg_version.conf` | `TJpg_Decoder/` | Tiny JPEG Decompressor core for RGB565 output |
| FatFs | `fatfs_version.conf` | `FatFs/` | FAT filesystem core used by shared SD storage |
| Unity | `jhbase/third_party/unity_version.conf` | `Unity/` | Test framework used by host and target-side test builds |
| lwIP | `lwip_version.conf` | `lwip/` | TCP/IP stack used by the JaszczurHAL CYW43 integration |
| littlefs | `littlefs_version.conf` | `littlefs/` | Filesystem core used by the shared provider, host integration test, and native RP/STM32G474 storage |
| BTstack | `btstack_version.conf` | `BTstack/` | BLE and Classic host stack used by the CYW43 Bluetooth integration |
| Bluedroid SBC codec | BTstack pin | `BTstack/3rd-party/bluedroid/` | Apache-2.0 SBC decoder used by A2DP Sink; encoder used by host fixtures only |
| cyw43-driver | `cyw43_driver_version.conf` | vendored in `src/hal/network/cyw43/vendor/` | CYW43xx WiFi and Bluetooth host stack with the redistributed radio firmware |
| Semtech SX126x driver | `sx126x_driver_version.conf` | `sx126x_driver/` | Portable SX1261/SX1262 command driver for the LoRa provider |
| FreeRTOS-Kernel | `freertos_core_version.conf` | `FreeRTOS-Kernel/` | Native RP SMP and STM32G474 FreeRTOS kernel |
| Pico SDK | `pico_sdk_version.conf` | `pico-sdk/` | Native RP2040/RP2350 SDK |
| ESP-IDF | `esp_idf_version.conf` | `esp-idf/` | Native ESP32-family SDK and tool bootstrap |
| picotool | `picotool_version.conf` | `picotool/` | Source for the native RP upload/metadata utility |
| cppcheck | `jhbase/third_party/cppcheck_version.conf` | `../.build/component-tools/cppcheck/` | Source of the static analyzer and MISRA addon used by the cppcheck gates |
| CMake (oldest supported) | `jhbase/third_party/cmake_minimum_version.conf` | `../.build/component-tools/cmake-minimum/` | Official Kitware release of the minimum every `cmake_minimum_required` declares; the `host` and `library-*` gate stages build with it (Linux) |

HAL's CMake integration selects `utf8proc/` when `JHBASE_UNICODE=ON`.
An explicit `JHBASE_UTF8PROC_DIR` overrides that path. Prepare the checkout
with `scripts/ensure_utf8proc.sh`; CMake only verifies it.

JaszczurHAL-owned BearSSL, cJSON, LodePNG, JPEG and FatFs integration wrappers,
along with the lwIP port configuration, remain tracked in their thematic
`src/hal/network/`, `src/hal/codecs/`, and `src/hal/storage/` domains. Unity
integration remains in the test infrastructure. Their upstream source trees
are managed here. Every pinned checkout must be a clean exact-commit checkout:
verify-only mode rejects local, untracked and ignored files in any of them,
submodules included. It reads the actual tracked files and compares their Git
blob hashes with the pin, so `assume-unchanged` and `skip-worktree` cannot hide
edits. CRLF checkouts selected by Git's `text`/`eol` attributes and
`core.autocrlf`/`core.eol` settings remain supported; verification does not run Git
clean/process filters or refresh the index. Initialized submodules are checked
recursively against their pinned commits and repository URLs. Uninitialized,
unused submodule directories must remain empty.
For managed sources that allow local changes, the native installer records
the Git state of a fresh checkout. A pin update can remove the previous
checkout after verification. If the previous checkout predates this record
or contains local Git objects, its copy stays under
`third_party/.jh-component-state/`. The installer reports the path and size
of the copy, along with the command that removes it.

The Linux and Windows setup scripts use `jh components ensure` by default.
They first prepare jhbase, utf8proc, and PCRE2 so the host CLI can build.
For on-demand ESP-IDF setup, use `jh esp setup --root <JaszczurHAL>`.
The shared recipes install cppcheck, PMD, the RISC-V toolchain,
the minimum CMake, and ccache under `.build/component-tools/`.
Set `JHBASE_TOOLS_ROOT` to an absolute path in both HAL and standalone jhbase
to use one installation per tool. Keep that directory outside the managed
`third_party/jhbase` checkout. Run setup again to populate the new cache
when upgrading a checkout. `JH_WITH_INSTALLER=OFF` selects the legacy setup.

The native installer's CMake source dependencies are cached by commit under
`.build/installer-sources/`. Existing CMake build directories can refer to
that commit's source directory when configuring or rebuilding.

The cJSON, LodePNG, TJpg_Decoder, Unity and SX126x helpers also
restore such a checkout in normal mode.
Configured repository origins are enforced, including the project-owned
BearSSL, LodePNG, FatFs and Unity repositories. The `jaszczurtd/ff16` checkout
is a fork of ChaN's R0.16 archive with fixes for CVE-2026-6682 and
CVE-2026-6686, and replaces the unreliable runtime download from
`elm-chan.org`. The littlefs checkout is consumed by one
shared filesystem provider, native RP and STM32G474 CMake recipes, and a
dedicated host RAM-flash integration test. Target backends provide only flash
geometry and checked read/program/erase/sync operations.

The Semtech checkout is kept clean at the exact `v2.5.0` commit. Its tracked
Clear BSD license copy is `LICENSE.SX126X`. Stage 1 LoRa integration will use
only `sx126x.c` and `sx126x_driver_version.c`; optional LR-FHSS and BPSK source
sets remain excluded until separately reviewed.

The CYW43 import is the one dependency that is not fetched. Its driver
sources, the CYW43xx firmware images and the Bluetooth shared-bus files sit
in `src/hal/network/cyw43/vendor/`, because the firmware is a redistributed
binary that RP2040 and STM32G474 builds have to compile byte for byte.
Instead of a checkout, `cyw43_driver_version.conf` records the upstream
revision and `vendor/SHA256SUMS` records every file;
`test_cyw43_dependency_boundary` checks both and rejects any vendored file
the manifest does not list. The import ships two license alternatives and
which one applies depends on the target: the George Robotics grant is
limited to personal, non-commercial use, while the Raspberry Pi grant in
`src/hal/network/cyw43/LICENSE.RP` covers Raspberry Pi silicon only and so
does not reach STM32G474 builds. Both are recorded in the SBOM.

The Pico SDK submodules required by native builds are listed in
`PICO_SDK_SUBMODULES` in `pico_sdk_version.conf`. JaszczurHAL deliberately uses
the separately pinned `lwip/` checkout instead of the SDK's lwIP submodule.
BTstack is compiled directly from the exact revision of the project-maintained
`jaszczurtd/btstack` fork recorded in `btstack_version.conf`; JaszczurHAL does
not apply local source patches during configuration. Its bundled Bluedroid SBC
sources retain Apache-2.0 notices; the tracked license copy is
`LICENSE.BLUEDROID-SBC` and the component is listed separately in the SBOM.

External FreeRTOS or Pico SDK checkouts can still be selected through the
documented `JH_FREERTOS_KERNEL_DIR`, `JH_PICO_SDK_DIR`, and helper-script path
options. Such user-managed paths receive the same origin, revision and content
checks but are never replaced or cleaned.

ESP-IDF is pinned to an exact release commit and fetched on demand with
`scripts/ensure_esp_idf.sh --enable`. Its recursive submodules are part of the
verified checkout set. The same command idempotently runs the official
ESP-IDF installer for `ESP_IDF_TARGETS`, then verifies the toolchain and Python
environment. Set `JH_ESP_IDF_DIR` or pass `--dir` to verify and use an external
checkout without replacing it. Source `third_party/esp-idf/export.sh` in each
terminal that invokes ESP-IDF tools directly.

The manager and build runner keep Python bytecode below `.build/python-cache`
(or an explicit `PYTHONPYCACHEPREFIX`) instead of writing it into the SDK.
Verification disables bytecode writes. Normal preparation of the managed
ESP-IDF checkout removes old, untracked CPython cache files in `__pycache__`
when their Python source is tracked, including in initialized submodules.
It keeps unrelated files and local source edits; these still fail verification.
Verify-only and external checkouts remain read-only.

The production runner accepts a project directory, resolves the
`esp32s3` target and `waveshare-esp32-s3-zero` board descriptors, prepares the
pinned SDK environment, and validates the complete build requirements:

```bash
scripts/jh esp build --root . \
  --project tests/fixtures/esp32s3_phase3 \
  --target esp32s3 --board waveshare-esp32-s3-zero --clean
```

This is the compile/link fixture used by CI and the local gate. It validates
the complete delivered ESP32-S3 feature graph and artifacts without claiming
runtime hardware acceptance.

The runner generates `sdkconfig` defaults from the board flash/PSRAM facts,
uses the shared `app_main()` entry and generated feature-resolved ESP-IDF
component graph, rejects features outside the target's allowlist, and emits the
`jh_esp_idf_artifacts.json` manifest. Its paths are relative to the build
directory, except the absolute path of the `ESPTOOL_WRAPPER` script when the
build used one. The manifest records every flash image
with its offset, size, and SHA-256, the partition-table profile, the final
`sdkconfig` digest, the exact ESP-IDF commit, and actual compiler, CMake, Ninja,
Python, esptool, and ESP-IDF tool-registry provenance. The default output is
`<project>/.build/esp-idf/<target>/<board>/`; `--output` may select another
directory below the project or repository `.build` root.

Project, fixture, and CI builds use `jh esp build`, and `jh esp flash` programs
the board. `scripts/build_esp_idf.py flash` remains for existing scripts and
forwards to `jh esp flash`. ESP32-S3 includes baseline system/sync/GPIO/ADC/
serial/simple-PWM/timer backends. Its feature-resolved component graph adds
UART, I2C controller/target, SPI, PWM_FREQ, RMT/RGB, PCNT, stack-guard
configuration, native connectivity/services, and optional APP_TASK1 dispatch.

`security/esp_idf_tools.json` is the reviewed snapshot of the pin-selected tool
environment. It records six binary/data tools and eleven first-party Espressif
Python tools declared by the core ESP-IDF requirements, with exact versions,
upstreams, and normalized SPDX licenses. The SBOM generator consumes this
snapshot directly; the tool entries are not duplicated in
`security/third_party.json`.

## Built tools and toolchains

PMD 7.26.0, pinned by jhbase's `pmd_version.conf`, is installed from its
authenticated binary ZIP below `.build/component-tools/pmd/`. The installer verifies the archive digest, complete
extracted-file manifest, and reported PMD version. A system Java runtime is the
only host requirement; `runmefirst.sh` installs `default-jre-headless`.
`config/tooling/cpd.json` defines the source scope and thresholds for
`jh cpd gate` in the quality gate and the standalone `scripts/run_cpd.py`.

picotool sources live in `third_party/picotool`, while all generated build
artifacts and the executable live under:

```text
.build/tools/picotool/
```

cppcheck, pinned by jhbase's `cppcheck_version.conf`, is built into
`.build/component-tools/cppcheck/`. Its `bin/` holds the executable, `cfg/`,
`addons/` and `platforms/`. Gates run it through `scripts/cppcheck.sh`, which
refuses a build that does not match the pin.

The `rp2350-riscv` target uses the prebuilt toolchain pinned by jhbase's
`riscv_toolchain_version.conf` and installed at:

```text
.build/component-tools/riscv-toolchain/bin/riscv32-unknown-elf-gcc
```

Its release identity and complete extracted-file manifest are recorded inside
the ignored installation so the updater can replace stale or modified content.
The pin includes authenticated x86-64/AArch64 Linux assets and the native AMD64
Windows ZIP. Native ARM targets continue to use `arm-none-eabi`; they do not
consume this RISC-V toolchain. A bump of this pin in jhbase has to suit the
Pico SDK pinned here: `tests/test_rp_sdk_support.cmake` checks that the SDK
detects the pinned triple and that the compiler accepts one of the Zcmp flag
sets the SDK probes. jhbase also pins the Xtensa toolchain of its ESP32-S3
profile. HAL takes its Xtensa compiler from ESP-IDF instead, and
`tests/check_component_contracts.cmake` checks that the jhbase pin names the same
release and SHA-256 sums as the ESP-IDF tools manifest.

Native Windows host archives are pinned in `windows_tools_version.conf`.
`runmefirst.ps1` places managed Python, CMake, Ninja, GNU Arm, OpenOCD,
picotool, and RISC-V tools below a short user-local root and records resolved
executables in `resolved-tools.json`.

The Linux scanners of the security stage are pinned with their URLs and
SHA-256: `osv-scanner` in `osv_scanner_version.conf` (x86-64 and AArch64
binaries) and `cve-bin-tool` in `cve_bin_tool_version.conf` (an upstream
commit's source archive; pip resolves its dependencies). `scripts/install_host_tools.sh` installs them,
`osv-scanner` into `/usr/local/bin` and `cve-bin-tool` with pipx into
`~/.local/bin`, after checking the digest. Its `--check` and
`scripts/check_vulnerabilities.sh` run them from there, whatever else `PATH`
holds, and refuse another version. For `cve-bin-tool`, they also verify pip's
installed source-archive hash; a matching version alone does not select the
pinned commit.

Metrix++, which the `complexity` stage runs, is pinned the same way in
`metrixpp_version.conf` (an upstream commit's source archive). The installer
puts it with pipx into `~/.local/bin`, and the stage refuses an installation
with another version or source-archive hash.

picotool needs `libusb-1.0-0-dev` and `pkg-config` for USB access. It builds
against the pinned Pico SDK and uses the SDK's Mbed TLS submodule for RP2350
hashing and signing support. On both Linux and Windows, verification requires
the expected `load`, `verify`, and `reboot` commands. A Linux installation is
rebuilt when newly available libusb or SDK Mbed TLS support exposes a missing
USB or `seal` capability instead of accepting a version-only match.
