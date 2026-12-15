<a id="jaszczurhal-process-scripts"></a>

# Repository setup, build, and validation scripts

*Also available in [Polish](../pl/00_scripts.md).*

Use this reference to choose the script for setting up a workstation, building the library or an application, running tests, or managing dependencies. It covers the scripts in `scripts/` and the main commands provided elsewhere in the repository.

Run commands from the repository root unless a section states otherwise. Use `--help` for option details. If this reference disagrees with a script, check the implementation.

<a id="main-entry-points"></a>

## Choose a command

| Goal | Command | Result |
|---|---|---|
| Prepare a Debian/Ubuntu workstation | `./runmefirst.sh` | Installs host, ARM, analysis, security, USB, and VS Code workflow prerequisites through `scripts/install_host_tools.sh`, the script Linux CI uses; synchronizes managed components; configures Git hooks. |
| Prepare a native Windows workstation | `powershell -NoProfile -ExecutionPolicy Bypass -File .\runmefirst.ps1` | Prepares the pinned managed Python environment, native toolchains, source components, Cortex-Debug user paths, and the Windows host self-check. |
| Synchronize managed dependencies | `./third_party/update_components.sh` | Fetches missing components, replaces managed installations that differ from tracked pins, and updates the SBOM when the pins change it. |
| Verify dependencies without changing them | `./third_party/update_components.sh --verify-only` | Checks all managed component versions, commits, required files, that no pinned checkout has local edits (submodules included), PMD archive state, the built picotool and cppcheck, and the RISC-V toolchain stamp. |
| Refresh all tracked generated files | `python3 scripts/sync_generated.py --write` | Runs the feature, board, device default, example, root VS Code, and SBOM generators and lists every file changed during synchronization. |
| Verify all tracked generated files | `python3 scripts/sync_generated.py --check` | Runs every generator in read-only verification mode and fails on missing or stale output. |
| Run the complete repository gate | `./runalltests.sh`; before a push `./runalltests.sh --commit` | Cleans managed gate outputs and runs every stage: tests, Clang ASan/UBSan/TSan/libFuzzer checks, Valgrind, static analysis, CPD, target, library and example builds, and the vulnerability scan. Linux CI runs the same stages except the example builds. |
| Run the sanitizer/fuzz gate | `scripts/run_sanitizer_fuzz.sh` | Recreates Clang-instrumented host and jh CLI builds, runs all host tests and the native jh CLI tests under ASan/UBSan and the native host tests under TSan, and smoke-fuzzes the network parsers. |
| Operate a firmware project | `vscode/entry/jh-vscode <action> --project <dir>` on Unix or `vscode/entry/jh-vscode.cmd ...` on Windows | Provides the stable build, upload, monitor, board-selection, IntelliSense, and clean CLI used by VS Code projects. |
| Plan a firmware build | `scripts/jh compile --root . --project <dir> --dry-run` (`--json` for the full result) | Prints the configure and build commands `jh-vscode build` would run; `--json` adds the project model (the `config-dump` members), the CMake trees and the cache keys. The command runs nothing and changes no file. |
| Configure a firmware build | `scripts/jh compile --root . --project <dir> --configure-only` | Runs the CMake configure that `jh-vscode build` starts and stops before the build: resets a stale cache inside the project or the checkout's `.build`, passes the planned environment and records the configured cache keys for the next configure. |
| Build a firmware | `scripts/jh compile --root . --project <dir>` (`--debug` for the debug build) | Builds the firmware for the selected project, as used by `jh-vscode build`. A second `jh compile` of the same artifact directory waits for the first. The command removes the old artifacts, configures and builds with CMake, explains a memory overflow of a failed link, publishes `firmware.elf`, `.bin`, `.hex` and `.map` with the UF2 and OTA images, then prints the memory map overview. |
| Generate a firmware compile database | `scripts/jh compile --root . --project <dir> --compile-db` | Writes `compile_commands.json` in the artifact directory. Use `--json` to read its path from `plan.compileDatabase`. |
| Build a linkable library for any target | `scripts/build_link_library.sh --target <id>` | Selects the family runner under `link_libraries/` from the target's build provider and forwards the remaining options. |
| Build or validate an ESP-IDF project | `scripts/jh esp build --root . --project <dir>` (or `artifacts`) | Resolves the ESP target/board metadata, prepares the pinned SDK on demand, builds or revalidates the project and writes the relocatable multi-image manifest. |
| Flash an ESP-IDF project | `scripts/jh esp flash --root . --project <dir> --port <port>` | Revalidates the existing build and flashes its images at the manifest offsets. |
| Build checked-in examples | `scripts/examples_dispatcher.py build --target <target>` | Builds example manifests through `jh compile`. |
| Build native RP parity fixtures manually | `scripts/build_rp_pico_parity_fixtures.sh` | Builds USB multicore and SDLogger probes for all supported native target/runtime combinations. |

<a id="artifact-policy"></a>

### Output directories

Build and test outputs go in `.build/`; managed dependencies are installed in `third_party/`. Configure a manual CMake build into `.build/<name>` as well, for example `cmake -S . -B .build/host`. CMake stops with `[JH-BUILD-DIR]` when a build directory inside the repository is not below a `.build` directory, and the gate fails while any such leftover `CMakeCache.txt` remains. Build directories outside the repository, such as those of consumer projects, are not checked. Run Python tests as `python3 tests/test_<name>.py .`; a first argument that is not the repository root stops the test before it writes anything. See [Build directories and generated files](../../en/FwProjectWorkflow.md#build-directories-and-generated-files) for the directory layout, separate caches for each target and board, and rules for maintaining generated files.

<a id="tooling-interfaces"></a>

## Shared tool configuration

The version-controlled files in `config/tooling/` supply configuration to scripts, generators, CMake, and workstation setup tools. Each JSON document has `schemaVersion: 1` and describes one configuration area:

| Data file | Ownership |
|---|---|
| `artifacts.json` | Names archive metadata files and tracked generated outputs. |
| `board_components.json` | Defines valid board components, providers, and exclusive slots. |
| `managed_components.json` | Defines managed source/tool components, validation metadata, default order, and compatibility launchers. |

Python scripts read this configuration through `scripts/tooling_contract.py` and resolve named output paths through `scripts/repository_layout.py`. Normal CMake configuration does not parse these JSON files. Instead, it uses `cmake/generated/jh_board_components_registry.cmake`, which the board generator creates from `board_components.json`.

After changing board-component configuration or other generator inputs, regenerate the tracked outputs and check that they are up to date:

```bash
python3 scripts/sync_generated.py --write
python3 scripts/sync_generated.py --check
```

Keep protocol and format literals close to their operations. In particular,
explicit `encoding="utf-8"` arguments document the on-disk text format and
are intentionally not replaced by a global string constant. User-facing
messages and one-off syntax tokens likewise stay with the code that owns them.

<a id="repository-level-orchestrators"></a>

## Top-level repository scripts

These scripts live outside `scripts/` and provide the main commands for setting up the workstation and running repository-wide operations.

### `runmefirst.sh`

Sets up Debian, Ubuntu, and compatible systems. Re-running the script restores the same configuration. It:

- removes the repository `.build/` tree before setup;
- runs `scripts/install_host_tools.sh`, described below;
- installs a udev rule for RP2040/RP2350 BOOTSEL/picotool USB access and the
  app-mode `/dev/ttyACM*` port used by the automatic 1200-bps reset;
- checks for persistent LAN-scoped OTA rules for the TCP/8266 callback and
  UDP/8266 discovery replies, and asks before changing the firewall or
  installing `iptables-persistent`;
- builds the jh host CLI (`scripts/jh --version`), which firmware configure
  only verifies;
- configures the repository Git hooks.

The script uses `sudo` for system packages, `/usr/local/bin`, the udev rule,
and an explicitly approved firewall change. It downloads tools and
dependencies, so it requires network access. The focused firewall helper is
`scripts/configure_ota_firewall.py`; it supports `--check`, explicit
`--interface` / `--network`, and confirmed or `--yes` provisioning.

### `scripts/install_host_tools.sh`

Installs the tools of the quality gate and of generated projects: compilers,
CMake, Ninja, Python with PyYAML, Java, Valgrind, Clang sanitizer and fuzz
tooling, clang-tidy, clang-format, the Arm toolchain with newlib, OpenOCD,
`gdb-multiarch`, serial, libusb, rsync, `osv-scanner` and `cve-bin-tool`. It then runs
`third_party/update_components.sh --no-sbom`, which also builds the pinned
cppcheck and leaves the committed SBOM for the gate to check, and ends by
checking every required command and Python module. `runmefirst.sh` and
every Linux CI job call it, so a local gate and CI run with the same tool set.
The `osv-scanner` release and `cve-bin-tool` upstream commit are pinned in
`third_party/osv_scanner_version.conf` and
`third_party/cve_bin_tool_version.conf`, installed after a SHA-256 check and
replaced when another build is found; `osv-scanner` goes into
`/usr/local/bin`, `cve-bin-tool` through pipx into `~/.local/bin`, the places
the scan runs them from. `cve-bin-tool` is installed from the source archive;
its check verifies both the version and the archive hash recorded by pip.
`--check` only reports missing tools and scanners from another build; the
gate's `tools` stage runs it so.

### `runmefirst.ps1`

Idempotent native Windows setup. It prints its complete plan before making a
change, uses short user-local tool/build roots, creates the pinned Python 3.12
environment with hash-verified pyserial, synchronizes source components and the
pinned ccache, resolves CMake, Ninja, GNU Arm, GNU RISC-V, OpenOCD, and
picotool, and builds the jh host CLI with the resolved CMake (`-VerifyOnly`
only checks that one is built from the current sources). Compatible
system tools are reused unless `-Force` is selected. A system OpenOCD is reused
only when its required interface and target scripts can also be resolved;
otherwise setup falls back to the authenticated managed archive.

It records the verified executable set, managed Python, and short build root in
`.build/windows/host-environment.json` for the shared firmware runtime. Editor
mode also preserves and updates the standard VS Code user `settings.json` with
the Windows-specific Cortex-Debug OpenOCD and GNU Arm paths; it creates a
recoverable `.jaszczurhal.bak` file before changing existing settings.

`-VerifyOnly` is read-only. `-ConfigureHost` explicitly allows the documented
long-path settings to be repaired, and `-InstallExtensions` explicitly allows
VS Code profile changes. `-FirmwareOnly` keeps editor checks visible but
optional for headless firmware builders and CI, and skips Cortex-Debug profile
configuration. `-VerifyOnly` checks the configured debugger paths without
writing. The script never elevates itself. See
[Native Windows Setup](../../en/windows_setup.md) for host requirements, commands,
paths, and the current support boundary.

### `scripts/windows_host_inventory.ps1`

Read-only Windows PowerShell 5.1 probe used by `runmefirst.ps1` for its final
host-requirements check. It uses `jh windows inventory` when the native tool
is available and reads its JSON as UTF-8. Before bootstrap, the script can
inspect the host directly. It reports the Windows build and architecture, long-path
settings, Git, Python, CMake, Ninja, GNU Arm, GNU RISC-V, OpenOCD, picotool,
VS Code extensions, and optional repository line-ending checks. Required
failures produce a nonzero exit code. `-Json` emits structured records,
`-RepoPath` enables checkout checks, and `-FirmwareOnly` keeps editor items
visible but optional. The script never changes the host and is also useful as
a standalone setup diagnostic.

### `third_party/update_components.sh`

The normal dependency-management entrypoint. It is a compatibility launcher
for `scripts/component_manager.py all`, which processes sixteen baseline
components in the dependency order declared by
`config/tooling/managed_components.json`:

1. BearSSL
2. cJSON
3. LodePNG
4. TJpg_Decoder
5. FatFs
6. Unity
7. lwIP
8. littlefs
9. BTstack
10. Semtech SX126x driver
11. FreeRTOS-Kernel
12. Pico SDK
13. PMD CPD
14. cppcheck
15. picotool
16. RISC-V toolchain

ESP-IDF is the seventeenth managed component but remains opt-in because its
checkout, recursive submodules, and target tools are large. The production
ESP-IDF runner prepares it on first use; focused setup is available through
`scripts/ensure_esp_idf.sh --enable` or `JH_ENABLE_ESP_IDF=1`.

Normal mode makes each managed installation match its tracked configuration.
`--verify-only` performs no fetch, extraction, checkout replacement, or build,
and rejects a pinned checkout with local edits or untracked files, submodules
included, so a gate never checks other sources than CI downloads. The ESP-IDF
runner applies the same rule before every build. Normal mode repairs such a
checkout only for components marked `clean`. picotool verification includes its required commands and the USB/signing
capabilities enabled by the currently available dependencies. cppcheck
verification checks the reported version, the MISRA addon beside the
executable, and the build stamp.

After a successful synchronization the launcher regenerates the SBOM and
replaces `security/sbom.cdx.json` only when its content differs. The SBOM
records the version and commit of each pin, including the pins read from the
freshly synchronized jhbase checkout, so the working tree passes the gate's
SBOM check right after a pin change. `--verify-only` and `--help` never write
the file, and `--no-sbom` skips the refresh. `scripts/install_host_tools.sh`
passes `--no-sbom`: `runmefirst.sh` and every Linux CI job keep the committed
SBOM, and the gate still rejects a stale one. `runmefirst.ps1` calls the
component manager directly and leaves the SBOM unchanged.

See [Managed Third-Party Components](../../../third_party/README.md) for the pin and
directory layout.

### `runalltests.sh`

The repository quality gate. Its stages, printed by `--list-stages`, are the
only list of checks: a local run executes them in order, and the Linux CI jobs
run the same stages with `--stage NAME[,NAME...]`, each exactly once, after
installing their tools with `scripts/install_host_tools.sh`. The example
builds are the exception: `--list-local-stages` names them, and they run only
locally. Before the first stage the gate prepares the jh host CLI, which the
firmware and library configures of the stages only verify.
`tests/test_ci_gate_stages.py` fails when the workflow and the list drift
apart. `--commit [REV]` runs the gate on a clean checkout of `REV` (default
`HEAD`) in `~/.cache/jaszczurhal/commit-gate/<id>`, outside the repository
so that tools honouring parent `.gitignore` files see it; run it before a push. The pinned git
components come from this tree by `rsync`, and before any stage runs,
whichever were selected, their verification rejects any local edit in them;
PMD and the RISC-V toolchain are installed in the
checkout from their pinned archives, and cppcheck and picotool are built
there; all of them are kept for the next run. `--list-libraries` prints the
target and board of each library stage. `--clean-artifacts` runs no stage: it
removes the gate's build directories, the builds the ESP-IDF fixtures and
hardware tests keep in their own `.build/`, commit-gate checkouts of
repository copies that no longer exist and stale worktree registrations, and
keeps the prepared tools, components, compiler cache and the commit-gate
checkouts of existing repositories. `-j N`, `--jobs N`, and `-jN` select
build parallelism. The gate verifies tracked feature, board, device default,
example, root VS Code, and SBOM projections through `scripts/sync_generated.py --check` and
never rewrites them. The stages are:

1. `tools`: required tools and managed-component verification;
2. `repository`: generated artifacts, release metadata, and the effective
   feature configuration of every project;
3. `host`: host tests, including the optional FreeRTOS POSIX suite;
4. `sanitizer-fuzz`: Clang ASan/UBSan tests, native tests under
   ThreadSanitizer, and libFuzzer smoke checks;
5. `memcheck`: Valgrind memcheck;
6. `cppcheck`: the pinned build (`scripts/run_cppcheck.sh`);
7. `clang-tidy`: host/shared code in the host databases with and without the
   FreeRTOS POSIX tests, and the STM32 backend in both the
   `JH_STM32_HOST_SANITY` host-compiler database and the real ARM database;
8. `cpd`: PMD CPD duplicate detection across owned C/C++ implementations and
   Python scripts;
9. `stm32`: STM32G474 host-compiler, ARM, and SX1276/SX1278 libraries;
10. `rp`: RP2040/RP2350, native FreeRTOS, and RP2040 feature-profile builds
    with artifact validation;
11. `esp-idf`: clean ESP32-S3/ESP32 ESP-IDF fixture builds, whose `sdkconfig`
    is checked against the clock registry, and the ESP32-S3 all-features
    library;
12. `library-<target>`: all-features libraries for each RP and STM32 target,
    without a project header and for an application in a path with spaces;
13. `examples-<target>`: every declared example configuration for RP2040,
    STM32G474, and ESP32-S3, locally only;
14. `security`: `scripts/check_vulnerabilities.sh` with the SBOM CVE scan.

A full run removes only its managed `.build/gate`, `.build/examples`, and
`.build/tests` trees at startup; a `--stage` run keeps them, so stages that
share a build reuse it. The script exits on the first failed stage. The
memcheck stage runs every directly registered native C/C++ test executable labelled
`memcheck`, in the host build and in a Debug build of the jh host CLI
(`tools/jh`). `MEMCHECK_REQUIRED_TESTS` and `JH_MEMCHECK_REQUIRED_TESTS` remain
required critical subsets and prevent those suites from silently leaving the
selection. Python, CMake, and
shell driver tests are excluded: wrapping their parent interpreter would
measure that host tool rather than cross-compiled firmware or child processes.
The Valgrind configuration uses fair thread scheduling so the native FreeRTOS
POSIX scheduler tests are included without stalling. CTest progress is streamed
unfiltered to both the terminal and `.build/gate/logs/jh_memcheck.log`
(`jh_cli_memcheck.log` for the jh host CLI).

### `scripts/run_sanitizer_fuzz.sh`

The shared Linux sanitizer runner of the `sanitizer-fuzz` gate stage,
locally and in CI. It resolves an unversioned or versioned Clang toolchain,
recreates a build below `.build/`, enables ASan, UBSan and libFuzzer, runs the
complete host CTest suite with leak detection and fail-fast undefined-behavior
reporting, then executes bounded smoke runs for the HTTP, WebSocket and
multipart fuzz targets. An input that fails one of them is saved in
`<build-dir>/fuzz-artifacts/`. A second build next to the first (`<build-dir>-tsan`)
runs the native C/C++ tests under ThreadSanitizer and stops at the first
reported race. A third build (`<build-dir>-jh`) runs the native tests of the
jh host CLI under ASan/UBSan. `--build-dir`, `--jobs`, and `--fuzz-runs` select its
managed output and workload; `--check-tools` only verifies Clang availability.

### `scripts/jh`, `scripts/jh.ps1` and `scripts/jh_bootstrap.cmake`

The launchers of the jh host CLI. Both build the tool first when any of its
inputs changed, through the shared `cmake -P` bootstrap, then run the
published executable with the given arguments; stdout stays with the tool
and the bootstrap reports on stderr. The bootstrap needs CMake 3.22 or newer,
Git and a host C11/C++17 compiler: GCC or Clang with Ninja or Make on Linux,
Visual Studio 2019, 2022 or 2026 or `cl.exe` in PATH with `-Generator Ninja`
on Windows. A CMake older than the generator of the installed Visual Studio
(2026 before CMake 4.2) builds with Ninja in the environment that
`vcvarsall.bat` of that installation sets, with Ninja from PATH or from the
installation; `scripts/jh_msvc_environment.cmake` takes that environment and
keeps non-ASCII directories such as a user profile. The bootstrap downloads
nothing; the managed checkouts come from `scripts/ensure_jhbase.sh`,
`scripts/ensure_utf8proc.sh` and `scripts/ensure_pcre2.sh`.

The key of a build covers the `tools/jh` sources and the files outside
`tools/jh` that `scripts/jh_tool_inputs.cmake` lists (the CMake modules and
pin files they read, the bootstrap scripts and the HAL SHA-256 core), the verified revisions of
jhbase, utf8proc and PCRE2, the host variant, the compiler, the generator,
the build type and the CMake version. The result lives in
`.build/host-tools/<variant>/<key>/bin` with a `manifest.json` that records
those inputs and the SHA-256 of the executable; it is reused only when the
manifest names the same key and the file still matches, never through PATH,
a version number or a timestamp. A damaged executable or an interrupted
build is rebuilt from a clean tree, and every key has its own lock, so
concurrent launchers share one build. After publishing, a build deletes its
work tree and keeps the `JH_KEPT_RESULTS` (a `-D` option, default 8) newest
results of the host variant. Older keys, left by earlier sources, pins or
compilers, go unless another process holds their lock or, on Windows, still
runs their executable. Several stay because the hook's index snapshot and the
working tree can need different keys in one output directory. Reusing a
result deletes nothing. The variant is
`linux-<target triple of the compiler>`, `windows-x64` or `windows-x86`
(`-Arch x86` builds a 32-bit process on Windows x64), and the tool must run
before it is published. `JH_DEPENDENCY_ROOT` takes the managed checkouts
from another checkout, verified against this checkout's pins, so an exported
tree such as the hook's index snapshot builds without them;
`JH_OUTPUT_ROOT` publishes below another directory, which lets that snapshot
reuse the tool this checkout already built for the same inputs;
`JH_JHBASE_DIR` selects an external jhbase whose content joins the key;
`JH_BOOTSTRAP_CMAKE` selects the cmake executable.

`-DJH_VERIFY_ONLY=ON` builds nothing and creates nothing: it returns a
published executable built from the current sources, or fails with the
command that prepares one. It prefers the current key and otherwise takes any
result of the same host variant whose manifest records the same `sourceKey`
(the inputs and dependencies without compiler, generator, build type and
CMake version), so a configure with another CMake or PATH than the
preparation still finds the tool. Firmware and library configures use this
mode; `runmefirst.sh`, `runmefirst.ps1`, `runalltests.sh`, `jh-vscode` and
the examples dispatcher prepare the tool beforehand and pass its path to
CMake and to the processes they start in `JH_EXECUTABLE`, with
`JH_EXECUTABLE_ROOT` naming the checkout. Another checkout, such as a copy a
test makes, ignores them and verifies its own tool.
`tools/jh/tests/check_bootstrap.cmake` covers these scenarios in the
`jh_bootstrap` test of the tool's CTest suite.

### `vscode/entry/jh-vscode` and `jh-vscode.cmd`

The Unix and Windows launchers start one public Python entrypoint and shared
firmware-project CLI. The Windows launcher checks for Python 3 and
preserves the CLI arguments and exit-code behavior. Firmware configuration uses
Ninja by default, passes the active Python interpreter, exports compile
commands, and resolves platform picotool/toolchain paths. Before configuring
it prepares the jh host CLI through the bootstrap, with the same CMake and
environment, and passes it to the configure in `JH_EXECUTABLE`. Native Windows
CMake trees use the bootstrap's short build root while final artifacts keep
their manifest paths.

`debug-tools` reports the verified OpenOCD, Arm-capable GDB,
scripts root, and target configuration used by Cortex-Debug. Generated Linux
settings select `gdb-multiarch`; Windows uses the bootstrap-managed GNU Arm
GDB.

Actions, options, device
safeguards, and monitor behavior are documented only in
[JaszczurHAL VS Code Entry](../../../vscode/README.md). Manifest, source-discovery,
target, board, cache, and artifact semantics belong to
[Firmware Project Workflow](../../en/FwProjectWorkflow.md).

<a id="build-scripts"></a>

## Library and firmware builds

### `scripts/build_link_library.sh`

Single entry point for every linkable-library build. `--target <id>` names a
registry target; the script reads its build provider through
`jh target facts` and executes the family runner:
`pico-sdk` selects `build_rp_pico_lib.sh`, `jh-stm32-baremetal` selects
`build_stm32_lib.sh`, and `esp-idf` selects `build_esp32_lib.sh`. All other
options are forwarded unchanged. The host mock has no runner and is rejected.
`--help` without a target lists the runners and targets.

Every runner accepts `--target`, `--board`, `--all-features`, `--library-only`,
`--freertos`, `--project-config`, repeatable `-D`, `--output`, `--clean`, and
`--jobs`; the default output is `.build/static/<target>/<board>/`.
`--project-config` names one directory. Its `hal_project_config.h` and the
`-D` definitions are evaluated by `jh config build` through the
`scripts/project_config.py` adapter. CMake uses `jh config cmake` with the
same evaluator.

When that directory holds `device_tree.json`, the runner builds from it like a
firmware project: `--assembly` and `--variant` select, `--target` only narrows
the choice of assembly, and `--board` is refused. The library then gets no
default feature preset of its runner, `--all-features` adds no hardware, and
the default output becomes `.build/static/<target>/<assembly>/<key>/`, where
the key derives from the configuration directory, variant and requests. The
package next to the archive also holds `include/generated/jh_hardware.h`.

### `scripts/build_rp_pico_lib.sh`

Builds JaszczurHAL with the official Pico SDK for the following targets. The
script checks that the target uses the Pico SDK and starts `jh library build`,
which performs the build described here (see the `tools/jh` README).

| Script target | Pico SDK platform | Default board |
|---|---|---|
| `rp2040` | `rp2040` | `pico` |
| `rp2350-arm` | `rp2350-arm-s` | `pico2` |
| `rp2350-riscv` | `rp2350-riscv` | `pico2` |

Prepares Pico SDK and picotool before building. The `--freertos` option also prepares FreeRTOS-Kernel; `rp2350-riscv` additionally needs the RISC-V toolchain. Use `--example <directory>` to build a portable application as well; it compiles every source file of that example with the example's own `hal_project_config.h`.

By default, each build verifies the static library, ELF/BIN/UF2 artifact
probes, core-entry symbols, and optional example firmware. `--library-only`
builds only the `JaszczurHAL` CMake target and verifies the linkable
`libJaszczurHAL.a` archive. Default output is `.build/static/<target>/<board>/`.

Important options are `--target`, `--board`, `--sdk-dir`, `--toolchain`,
`--picotool-dir`, `--picotool-build-dir`, `--example`, `--freertos`,
`--library-only`, `--project-config`, repeatable `-D`, `--output`, `--clean`,
and `--jobs`.
Both build output directories must remain below `.build/`.

### `scripts/build_stm32_lib.sh`

Builds the STM32 static library with the GNU Arm Embedded toolchain. The script checks that the target is an STM32 bare-metal target and starts `jh library build`, which performs the build. `--target` selects the STM32 registry target (`stm32g474` by default) and `--board` its board profile. Accepts a project configuration, repeated HAL definitions, a custom CMake toolchain file, and an optional FreeRTOS-Kernel path.

Default output:

```text
.build/static/stm32g474/nucleo-g474re/libJaszczurHAL.a
```

`--freertos`, or an explicit `HAL_ENABLE_FREERTOS` definition, invokes
`ensure_freertos_kernel.sh` before CMake configuration. Important options are
`--target`, `--board`, `--all-features`, `--project-config`, repeatable `-D`,
`--freertos`, `--freertos-kernel`, `--output`, `--toolchain`, `--clean`, and
`--jobs`. `--library-only` is accepted for parity; this runner only builds the
archive.

### `scripts/build_esp32_lib.sh`

Builds the ESP-IDF static library for an `esp-idf` registry target
(`esp32s3` by default). The script checks the provider and starts
`jh library build`, which builds the minimal probe application in
`link_libraries/esp32_lib/` with the ESP-IDF backend of `jh esp`, then publishes the JaszczurHAL
component archive as `libJaszczurHAL.a` and copies the generated board headers
to `include/generated/` in the same build directory. Without
`--project-config` the archive holds the core runtime; `--all-features`
requests every directly requestable feature from the target's
`supportedFeatures`. `--library-only`, `--freertos`, and `--jobs` are accepted
for parity with the other runners and change nothing: ESP-IDF always links the
probe, always provides FreeRTOS, and chooses its own parallelism. `--idf-dir`
selects an externally managed checkout.

### ESP-IDF firmware commands

Use `jh esp` to build, inspect, or flash a firmware project. VS Code and the
example dispatcher build with the same backend through `jh compile`.
The library runner calls the backend directly. Component source lists and
dependencies come from `config/tooling/esp_idf_components.json`. Existing scripts
can still invoke `scripts/build_esp_idf.py flash`, which forwards to `jh esp flash`.

| Command | Behavior |
|---|---|
| `jh esp build` | Optionally removes the selected output with `--clean`, generates project/board/SDK inputs, builds with the pinned ESP-IDF, captures toolchain provenance, and validates artifacts. |
| `jh esp artifacts` | Revalidates an existing build and rewrites the deterministic `jh_esp_idf_artifacts.json` manifest without compiling the project; a device tree build only runs the compiler's ABI probes again. |
| `jh esp flash` | Verifies the existing build and programs every image at its manifest offset through `--port`. Pass `--sha256 <digest>` to require the manifest from a particular build. |

ESP-IDF processes started by a build or flash get `TMPDIR` pointing to `tmp/` in
the build directory, which the runner empties before they start and removes
afterwards. ESP-IDF's kconfgen leaves an empty `kconfgen_tmp*.old` in its
temporary directory on every configure; these files go with the run instead of
piling up in the system temporary directory. Flash also stages copies of the
images there. It runs esptool in the build directory, as `idf.py flash` does,
so esptool reads `esptool.cfg` from that directory.

`--project` is required. `--target` defaults to `esp32s3`; its target descriptor
selects `waveshare-esp32-s3-zero` when `--board` is omitted. An explicit
`--output` can use a subdirectory of the project's or repository's `.build`
directory or of an absolute `JH_MANAGED_BUILD_ROOT` outside both source trees.
Repeatable `--source` arguments replace automatic discovery; otherwise the runner includes
supported files in the project root and recursively under `src/`.
Repeatable `--include-dir` and `--link-library` add header directories for
the application and precompiled archives, which may lie outside the project;
jh-vscode passes the manifest's `JH_EXTRA_INCLUDES` and `JH_LINK_LIBRARIES`
through them, and the generated project record lists each archive with its
SHA-256.
`--variant <id>` selects a variant declared in the project header. Repeatable
`--define` arguments belong to static library builds,
`--all-features` requests every directly requestable feature from the target's
`supportedFeatures`, and `--project-config DIR` reads `hal_project_config.h`
from a directory outside the project. Features wrapping cJSON, LodePNG,
TJpgDec or FatFs make the runner prepare those managed sources and add their
include directories to the component.
`--idf-dir` or `JH_ESP_IDF_DIR` selects an exact compatible external checkout.
With `device_tree.json` the `build` action configures the project first,
reads the compile command of the HAL component from `compile_commands.json`
and finalizes the configuration with the ABI and struct layout that command
reports, before anything compiles. The check of the generated files repeats
the measurement with the same command.

The runner consumes `boards/` and the feature registry directly. Target-
required features participate in the resolved set, while requested or
transitive features outside `supportedFeatures` fail with
`[JH-CFG-UNSUPPORTED]`. The ESP32-S3 allowlist contains required FreeRTOS,
the delivered Phase 2 peripheral flags, and the Phase 3 network/service graph.
Its system, sync, GPIO, ADC, simple PWM, serial/debug, and timer sources form
the baseline. The runner also owns `HAL_PROVIDE_APP_ENTRY`, the exact
target/board selectors, generated `sdkconfig` defaults, and the controlled
component graph. It writes the resolved source/dependency lists into the
generated project CMake input consumed by the ESP-IDF component.

The output manifest uses build-relative paths. The only exception is the
absolute path of the `ESPTOOL_WRAPPER` script when the build used one. The
manifest records ordered flash
images and hashes; build artifacts; target, board, feature, partition, and
`sdkconfig` facts; the ESP-IDF version/commit; actual compiler, CMake, Ninja,
IDF Python and esptool versions; and the pinned `tools.json` digest.
Build the Phase 0 fixture with `scripts/jh esp build --root . --project tests/fixtures/esp_idf_phase0 --source main/phase0_main.c --name jh_esp_idf_phase0`.

### `scripts/build_rp_pico_parity_fixtures.sh`

Builds `tests/hardware/rp_usb_multicore` and
`tests/hardware/rp_sdlogger` through the normal `jh-vscode` workflow for:

- RP2040/Pico;
- RP2350 ARM/Pico 2;
- RP2350 RISC-V/Pico 2;
- bare-metal and FreeRTOS on every target.

It cleans only the two managed fixture build trees below `.build/hardware/`.
`--jobs N` controls CMake parallelism. Run this helper explicitly; neither
`runalltests.sh` nor CI invokes it. The corresponding Python verifiers require
physical boards and, for SDLogger, an SPI SD card.

### `scripts/lib/build_artifacts.sh`

Internal shell module sourced by all three build helpers. It defines:

- `jh_tool_path <repo>` to choose the jh host CLI: `JH_EXECUTABLE` when it
  belongs to this checkout (the gate prepares it once), otherwise `scripts/jh`;
- `jh_target_facts <repo> <target>` to print the target facts through
  `jh target facts`;
- `jh_link_library_runner <provider>` to name the family runner of a build
  provider.

It is a library, not a standalone command.

For full target requirements, options, outputs, and manual CMake equivalents,
see [JaszczurHAL Library Compilation](../../en/lib_compilation.md).

<a id="managed-component-scripts"></a>

## Dependency management

`scripts/component_manager.py` owns the cross-platform implementation for Git
clone/fetch/ref/origin/submodule checks, archive download and SHA-256,
ZIP/`tar.gz` extraction, atomic replacement, content manifests, and version
stamps. The focused `ensure_*.sh` files are Unix compatibility launchers that
forward their existing CLI to this Python manager. Component validation
metadata, default ordering, and launcher mappings live in the versioned
`config/tooling/managed_components.json` model.

The focused helpers read tracked pins from `third_party/*_version.conf`.
Normally use `third_party/update_components.sh`; call an individual helper only
for a focused build or diagnostic.

<a id="common-checkout-behavior"></a>

### Working with source checkouts

Git-backed managed directories are exact-commit installations. A missing
directory is cloned at the pinned ref. A directory at another commit, or a
non-Git directory in the managed location, is replaced. `--verify-only`
reports a mismatch without modifying it.

Archive-backed managed directories use an exact SHA-256 pin and a deterministic
manifest of the extracted files. A missing or modified installation is replaced
in normal mode and rejected by `--verify-only`.

The manager retries a download after a transient network failure up to three
times, five seconds apart, and every attempt starts from an empty file.
Transient failures are a timeout, a failed name lookup, a refused or dropped
connection, a transfer that ends before its announced `Content-Length`, and
HTTP 408, 429, 500, 502, 503 or 504. A connection that does not open or
receives no data for 60 seconds ends as a timeout. Other HTTP errors stop the
run at once, and so does a complete download whose SHA-256 differs from the
pin. On Windows the system `curl.exe` fetches HTTPS archives under the same
rules.

User-provided FreeRTOS, Pico SDK, and picotool paths are treated as externally
managed. They are verified and are not replaced by their focused helpers.

### `scripts/ensure_bearssl.sh`

Synchronizes `third_party/BearSSL` from
`third_party/bearssl_version.conf`, verifies the exact commit and required
headers/sources, and supports `--verify-only`, `--repo-root`, and `--dir`.
`--enable` and `--force` are accepted for a uniform updater interface.

### `scripts/ensure_cjson.sh`

Synchronizes `third_party/cJSON` from `third_party/cjson_version.conf` and
verifies the exact commit, license, core sources and utility sources. Options
mirror the BearSSL helper.

### `scripts/ensure_lodepng.sh`

Synchronizes `third_party/lodepng` from `third_party/lodepng_version.conf` and
verifies the clean exact commit, license, header and implementation. Options
mirror the BearSSL helper.

### `scripts/ensure_jpeg.sh`

Synchronizes `third_party/TJpg_Decoder` from `third_party/jpeg_version.conf`
and verifies the clean exact commit, license and Tiny JPEG Decompressor core.
Options mirror the BearSSL helper.

### `scripts/ensure_fatfs.sh`

Synchronizes `third_party/FatFs` from the exact commit of the project-owned
`jaszczurtd/ff16` repository recorded in `third_party/fatfs_version.conf`.
That repository mirrors ChaN's unchanged R0.16 archive. The helper verifies the
repository origin, exact commit, required source and license files, and supports
`--verify-only`, `--repo-root`, and `--dir`.

### `scripts/ensure_jhbase.sh`

Synchronizes `third_party/jhbase` from `third_party/jhbase_version.conf`: a
clean exact-commit checkout of the jhbase basics library. Its own
`third_party/*_version.conf` files are the only pins of Unity, cppcheck, PMD
and the RISC-V toolchain; this repository keeps no copy of those four and only
chooses where it installs each tool (`jhbasePins` in
`config/tooling/managed_components.json`). The updater synchronizes jhbase
before them. `--dir` or `JH_JHBASE_DIR` selects an external checkout, which is
verified (exact commit, required pin files) but not replaced. HAL does not
build or link the library yet.

### `scripts/ensure_unity.sh`

Synchronizes `third_party/Unity` from the Unity pin that jhbase supplies
(`third_party/jhbase/third_party/unity_version.conf`) and verifies the clean
exact commit, repository origin, license and core framework sources. Options
mirror the BearSSL helper.

### `scripts/ensure_lwip.sh`

Synchronizes `third_party/lwip` from `third_party/lwip_version.conf`.
In addition to the exact commit and required paths, it verifies the lwIP
major/minor/revision macros against the configured version. Options mirror the
BearSSL helper.

### `scripts/ensure_littlefs.sh`

Synchronizes `third_party/littlefs` from
`third_party/littlefs_version.conf`. It verifies the exact commit, required
core sources and license, and the configured littlefs major/minor API version.
The native RP and STM32G474 builds compile this managed checkout directly.
Options mirror the BearSSL helper.

### `scripts/ensure_btstack.sh`

Synchronizes `third_party/BTstack` from `third_party/btstack_version.conf`
through `python3 scripts/component_manager.py component btstack`. Options
mirror the BearSSL helper.

### `scripts/ensure_sx126x.sh`

Synchronizes `third_party/sx126x_driver` from
`third_party/sx126x_driver_version.conf` through
`python3 scripts/component_manager.py component sx126x`. It verifies the
clean exact commit, Clear BSD license, base driver and version source set, and
the HAL/status/register headers. Options mirror the BearSSL helper.

### `scripts/ensure_freertos_kernel.sh`

Synchronizes or verifies FreeRTOS-Kernel and its required RP/STM32 ports.
Without an enable condition it is a no-op. It runs when:

- `--enable`, `--freertos`, `--force`, or `--verify-only` is passed;
- `EXTRA_HAL_DEFINES` contains `HAL_ENABLE_FREERTOS`; or
- `HAL_ENABLE_FREERTOS` is present in the environment.

`--kernel-dir` and `JH_FREERTOS_KERNEL_DIR` select an external checkout that is
verified but not replaced. Managed submodules and the kernel version are also
checked. The native RP and STM32G474 direct CMake integrations call
`scripts/component_manager.py` directly; this shell wrapper is the compatibility
entrypoint used by the static-library build helpers.

### `scripts/ensure_pico_sdk.sh`

Synchronizes or verifies the official Pico SDK and initializes the submodules
listed in `third_party/pico_sdk_version.conf`. It is enabled through
`--enable`, `--native`, `--force`, `--verify-only`, or
`JH_ENABLE_PICO_SDK`.

`--sdk-dir` and `JH_PICO_SDK_DIR` select an external checkout.
`--no-submodules` skips configured submodule initialization, while
`--with-submodules "A B"` overrides the list for that invocation.

### `scripts/ensure_picotool.sh`

Synchronizes picotool sources and builds the executable against the selected
Pico SDK. Source lives under `third_party/picotool`; generated files and the
executable default to `.build/tools/picotool/`.

It rebuilds when the source checkout changes, the reported picotool version is
wrong, USB support becomes available, or the SDK now provides signing support
that an older build lacks. `--rebuild` forces a clean rebuild.
`--verify-only` checks both source and executable without changing them.

The helper is enabled through `--enable`, `--build`, `--force`,
`--verify-only`, `--rebuild`, or `JH_ENABLE_PICOTOOL`. Its build directory is
required to stay below `.build/`.

### `scripts/ensure_pmd.sh`

Installs or verifies the PMD 7.26.0 binary distribution pinned by jhbase in
`third_party/jhbase/third_party/pmd_version.conf`. The manager authenticates the ZIP SHA-256,
tracks the complete extracted-file manifest, resolves the platform launcher,
and checks the reported PMD version. A Java runtime is required; Linux
`runmefirst.sh` installs the headless default runtime.

### `scripts/ensure_cppcheck.sh`

Builds cppcheck from the tag commit pinned by jhbase in
`third_party/jhbase/third_party/cppcheck_version.conf`. The source is checked out into
`third_party/cppcheck` and built in `.build/tools/cppcheck/`; `bin/` there holds
the executable together with its `cfg/`, `addons/` and `platforms/`. Analysis
results and the MISRA addon change between cppcheck releases, so gates use this
build instead of the distribution package and every host gets the same
findings.

It rebuilds when the checkout changes, the executable reports a different
version, the MISRA addon is missing, or the build stamp no longer matches the
pin and build options. `--rebuild` forces a clean rebuild; `--verify-only`
checks the checkout and the build without changing them. The build needs
CMake, a C++ compiler, and Python, and runs on Linux only.

### `scripts/ensure_riscv_toolchain.sh`

Installs the Raspberry Pi prebuilt `riscv32-unknown-elf` toolchain that
jhbase pins in `third_party/jhbase/third_party/riscv_toolchain_version.conf`,
for the native `rp2350-riscv` target. It maps
the host architecture to the matching release asset, extracts the archive into
`third_party/riscv-toolchain`, records a component stamp, and verifies the GCC
major version.

If the executable, content manifest, archive identity, or stamp differs from
the tracked configuration, normal mode replaces the installation.
`--verify-only` performs no download or extraction. Authenticated assets cover
x86-64 and AArch64 Linux plus native AMD64 Windows.

<a id="example-and-vs-code-support-scripts"></a>

## Examples and VS Code integration

### `scripts/examples_dispatcher.py`

Treats every directory under `examples/` as an ordinary project: its
`hal_project_config.h` declares targets, features, and variants, and its
hand-written `.vscode/jaszczurhal.project.json` holds the tooling metadata.
The script exposes four subcommands:

| Command | Behavior |
|---|---|
| `generate` | Writes `settings.json`, `tasks.json`, `launch.json`, `keybindings.reference.json`, and `extensions.json` of every example and of `vscode/examples`. It never writes the manifest. |
| `check` | Fails when any of those files differs from what `generate` would write, or when a manifest carries project configuration. |
| `list` | Prints every example with the targets and variants it builds. |
| `build` | Builds every configuration of the selected examples for one target through `jh compile`. |

`build` requires `--target` with one of `rp2040`, `rp2350-arm`,
`rp2350-riscv`, `stm32g474`, or `esp32s3`. Repeatable `--example` limits the
run, `--jobs` controls parallel example projects, and `--verbose` records
invoked commands in the per-example logs. A configuration is a declared target
with the base build or one variant; pairs the header stops with `#error` are
skipped. Each example builds with the board its manifest selects for the
target. An example with `device_tree.json` builds every assembly of the target
with each variant through `jh compile --assembly`. The `list` command shows
those as `<target>/<assembly>`. The local selection never narrows either list.
`jh compile` validates the artifact manifest during each ESP-IDF build.

The `examples-<target>` stages of `runalltests.sh` run `build` for `rp2040`,
`stm32g474`, and `esp32s3`. `list` reports the current matrix, so this page does not keep
counts. RISC-V WiFi examples remain excluded while RP2350 RISC-V + CYW43 is
unsupported.

See [JaszczurHAL Examples](../../../examples/README.md) for the target matrix,
application interface, and build commands.

### `scripts/sync_generated.py`

Single repository-level runner for every tracked generated artifact. `--write`
refreshes the feature registry, static board registry, device type defaults,
example VS Code files, root VS Code files, and repository SBOM. The first
three come from `jh generate features`, `jh generate boards` and
`jh generate device-defaults` through the launcher `scripts/jh`
(`scripts/jh.ps1` on Windows), which builds the tool first when its inputs
changed; the other steps are Python scripts. `--check` invokes
their read-only verification modes and fails on missing or stale output. The runner snapshots tracked and
non-ignored files before execution, then prints the paths changed during the
run. `--report-file <path>` also stores that final list for callers such as
`runalltests.sh`.

File enumeration also runs through the launcher, using `jh repository files`
and an absolute Git path resolved from PATH. Its NUL-separated output preserves
Git's filename bytes, tracked/untracked selection and ignore rules.

### `scripts/generate_board_config.py`

Gives the Python tools that import it the target, board and capability
descriptors under `boards/` as `jh board list` validates them, each registry
read once per process until its files change, and the files of one build from
`jh board config` ([jh README](../../../tools/jh/README.md#board-registry)).
`build_outputs()` returns those files for a target and board; `generate()`
writes them for an ESP-IDF build without a device tree. Device-tree builds
use `jh hardware resolve` and `finalize` directly. The script has no
command line: CMake and `scripts/sync_generated.py` call `jh` directly.

### `scripts/generate_hal_features.py`

Gives the Python tools that import it the closed `HAL_ENABLE_*` /
`HAL_DISABLE_*` namespace and the target-independent dependency graph under
`config/features/` as `jh feature list` validates them, and the resolution of
feature requests from `jh feature resolve`
([jh README](../../../tools/jh/README.md#feature-registry)); each registry is
read once per process until its files change. Its `--lint` runs
`jh feature lint` and adds the effective lint. The tracked production C
header and CMake resolver come from `jh generate features`
([jh README](../../../tools/jh/README.md#feature-registry)), which
`scripts/sync_generated.py` runs. The command line requires `--lint`, which
accepts repeatable `--input-root` arguments. `jh feature lint` checks the feature definitions of every
`hal_project_config.h`, in every branch and every variant, for unknown
symbols, unsupported `=0` values, and direct requests for derived symbols, and
reports headers the project configuration reader cannot evaluate. A project
manifest that carries project configuration is reported with
`[JH-CFG-MANIFEST]`. Findings fail the command by default; `--report-only` is
an explicit manual diagnostic mode.

`--effective` delegates to `jh feature lint --effective`. The C implementation
resolves every configuration a project builds, sharing the feature, board and
hardware registries in one process. It checks each declared target with the
base build and each variant, excluding pairs rejected by `#error`. Boards
come from the manifest; local board-selection state is not read. A project
with `device_tree.json` contributes each assembly with each variant, and its
records also name the `assembly`.

It checks constraints and duplicate active feature requests for each configuration. A `.vscode/jaszczurhal.project.json` manifest marks a project.

An unpaired `hal_project_config.h` that requests at least one HAL feature is evaluated for each target it declares, or without a target when it declares none, with the base build and each variant. Standalone headers without feature requests and reference manifests are parsed but not resolved.

`--resolution-output <path>`
writes deterministic
`requestedFeatures`, `resolvedFeatures`, closure digests, and direct-request
provenance for each effective configuration. The registry test freezes the
matrix digest in `config/effective-features-baseline.json`. Each record maps to
a checked unique target/board/request tuple for the C preprocessors and a
checked unique request set for the target-independent CMake resolver.

The generated C header is included by `hal_config.h` and expands every
target-independent transitive implication. Its generated `HAL_CONFIG_VERBOSE`
section reports every active registered feature after the remaining
configuration rules run. The generated CMake resolver supplies the same
closure to RP and STM32G474 source and dependency selection. The ESP-IDF runner
also resolves that closure, then enforces the target's `supportedFeatures`
allowlist before its controlled minimal component graph is configured.

Board
generation uses the resolved set for `featureHash` and the link signature, while
retaining the direct set as `requestedFeatures`.

`jh-vscode` resolves the registry for the project header evaluated with the
active target and variant, exposes the result through
`featureResolution`, and uses the resolved set for preflight and OTA decisions
while passing direct requests to CMake.

Conditional defaults, provider choices, board capability checks, and target
constraints remain in `hal_config.h`. The `repository` gate stage checks both
artifacts through `scripts/sync_generated.py --check` and runs strict
raw/effective lint; CI uploads the deterministic resolution report. Installed RP and
STM32G474 packages carry the generated feature/board headers, resolved board
JSON, link-signature header, and reference source; a direct compiler consumer
can compile and link those package artifacts without invoking Python.

### `scripts/project_config.py`

Adapts the native project configuration commands for Python tools. The
header is evaluated by `jh config inspect`, the way the C preprocessor
does; `jh config build` selects a target and variant and collects feature
requests with their sources. The
[jh README](../../../tools/jh/README.md#project-configuration) describes the
reader and its 64-bit arithmetic. This module turns the results into objects
for `jh-vscode`, the feature lint, the ESP-IDF runner, the VS Code task
generator and the examples dispatcher. It takes
the tool from `JH_EXECUTABLE` (unless `JH_EXECUTABLE_ROOT` names another
checkout) or prepares it through the bootstrap and publishes both variables
for the processes it starts.

The `cmake` subcommand forwards its arguments to `jh config cmake`. That
native command checks the build's feature requests and writes its features,
definitions, targets, variants and macro values as a CMake file. CMake calls
it directly, without this adapter or Python, after verifying the prepared
tool; configure never builds the tool. A value outside the
64-bit range or over a limit of `jh` has no integer, and only reading that
value through `jh_project_value()` fails; an invalid literal in any value
fails the configure. Diagnostics use the `[JH-CFG-TARGET]`,
`[JH-CFG-VARIANT]`, `[JH-CFG-ERROR]`, and `[JH-CFG-SCOPE]` prefixes. The
header rules are described in
[Targets and variants](../../en/FwProjectWorkflow.md#targets-and-variants).

### `scripts/device_tree_project.py`

The module lists assemblies from a configuration directory with
`device_tree.json` and selects one according to
[Projects with device_tree.json](../../en/FwProjectWorkflow.md#device-tree-projects).
It reads the project configuration with the selected assembly's `jh_hardware.h`
and supplies the assembly × variant build matrix returned by `project_config.py`.
`jh-vscode`, the examples dispatcher, the feature lint and the library workspace
use it.

Library runners obtain the build directory name from `jh library key`.

### `scripts/device_tree_check.py`

The module implements `jh-vscode check-hardware` and is imported by its caller.
It resolves every assembly
of a project's `device_tree.json` as a build does, keeps the first error of
each one, reports an error shared by several assemblies once, and places each
error at the line and column of the JSON member its JSON Pointer names. It
also lists the files a watching check follows: `device_tree.json` and the
project bindings it names.

### `scripts/board_registry.py`

Provides other scripts with validated target and board data from `boards/`. It is used by `jh-vscode`, project generators, and example tools. The module keeps no registry of its own; the descriptor files remain the source of truth.

`build_link_library.sh` uses `jh target facts` to select the runner and
`jh target list` to display available targets.

### Hardware schemas and component types

The C modules in `tools/jh/json` and `tools/jh/hardware` read the hardware
data in `config/hardware/`. `jh hardware resolve` checks the schema,
component types, property bounds, connections, features, capabilities and
recursive child expansion. It rejects duplicate JSON keys and non-finite
numbers before validation. Diagnostics use the `JH-HW-*` codes and JSON
Pointers in the [device tree format](../../en/device_tree_format.md).
The catalogue combines HAL bindings in `config/hardware/bindings/` with
the project bindings listed by `device_tree.json`.

### `jh hardware`

Resolves the `device_tree.json` of a configuration directory into the
hardware of one assembly, following the [device tree format](../../en/device_tree_format.md).
`list --config-dir DIR` prints the assemblies as JSON. `resolve` picks an
assembly (`--assembly`, or `--target` when one assembly fits) and writes
`jh_hardware.h` and `jh_hardware_resolved.json`. `finalize` reads that model,
refuses it when an input changed since `resolve` or the header is not the one
the model produces, evaluates
`hal_project_config.h` after `jh_hardware.h` with `--variant` and `--define`,
checks that the requested features have their hardware, and writes
`jh_board_config.h`, `jh_hardware_config.cmake`, `jh_hardware_config.json`,
the link signature, the relocatable package record `jh_hardware_package.cmake`
and `generation.d`. `identity` prints the selection, `hardwareSha256` and
`configSha256` of one configuration without writing outputs. With
`--compiler` and `--compiler-flag=...`, `finalize` and `identity` add the ABI
and the struct layout the compiler reports for those flags to the
configuration. A failed command
prints one diagnostic (code, file, JSON Pointer) and removes the outputs it
would have written; a failed `resolve` also removes what `finalize` made of
the earlier model. Outputs must lie below a `.build` directory.

Builds call the generator through `cmake/jh_hardware_config.cmake`; an
application linking an installed device tree package uses
`jh_link_hal_package()` from `cmake/jh_hal_package.cmake`, which compares the
package's configuration digest with the one the application generates.

### `jh clock`

`jh clock list` reads `config/hardware/clocks/<target>.json` and the board
registry. It lists clock trees, their STM32G474 board components and reasons
why a board cannot run a tree. Hardware generation uses the same C registry.
`jh clock check` checks the registry: the output frequencies of each tree
follow from its parameters, every board provides the clock sources of the
default tree of each of its targets, the trees match the STM32G474 startup
headers and the pinned Pico SDK defaults, and no HAL build file or example
overrides a Pico SDK clock macro. With `--esp-sdkconfig TARGET=PATH`, which
may be repeated, it also compares an ESP-IDF build's `sdkconfig` with the
default tree of `TARGET`; the `esp-idf` gate stage passes the configurations
of its fixture builds. The [jh README](../../../tools/jh/README.md) describes
both commands.

### `scripts/tooling_contract.py` and `scripts/repository_layout.py`

Import-only loaders for the versioned data models under `config/tooling/`.
`tooling_contract.py` validates the common schema and typed fields;
`repository_layout.py` exposes named archive metadata and tracked generated
artifact paths. Domain catalogs remain separate JSON documents rather than one
global string module. The inventory, projection commands, and format-ownership
rules are defined in [Tooling interfaces](#tooling-interfaces).

### `scripts/vscode_task_config.py`

Import-only source of truth for generated VS Code extensions, keybinding
references, task definitions, board-picker input, and managed Cortex-Debug
profiles. It also provides the migration and synchronization helpers used by
`sync-board-picker`. Generated projects, the standalone project generator, and
the drift tests import these functions instead of maintaining separate JSON
templates. The user-facing behavior of every generated task is documented in
[Generated VS Code Tasks](../../../vscode/README.md#generated-vs-code-tasks).

When renaming a managed task, change its label here, record the old label in
`config/tooling/vscode_task_aliases.json` and map it directly to the current
label. Point any earlier aliases for the same task at the current label as
well. A single `scripts/examples_dispatcher.py generate` then rewrites
`vscode/examples/tasks.json` first and the example workspaces after it.
`jh ide vscode sync` replaces the old managed task and updates task
dependencies and launch references that still use its old label, including
references written as `{"type": ..., "task": ...}` objects and those inside
`windows`, `linux` and `osx` overrides.

### `vscode/tools/create-vscode-example.py`

Generates a standalone dispatcher-backed firmware project with a manifest,
blink application, HAL project configuration, launch configuration, shared
Unix/Windows task commands, extension recommendations, and keybinding
reference. The generated VS Code settings include `cmake.configureSettings` for
the initial target and board, allowing CMake Tools to configure the shared
dispatcher directly. `--target` and `--board` select the initial profile.
`--force` replaces only files owned by the generator in the requested project
directory; `--dry-run` lists the paths without writing them.

### `vscode/tools/manage_vscode_extensions.py`

Reads the shared extension recommendation list and checks the selected VS Code
profile with `code --list-extensions`. The default mode is read-only and exits
nonzero when recommendations are missing. `--install` prints the missing list
and requests confirmation before invoking `code --install-extension`.
`--install --yes` records explicit non-interactive consent. The command verifies
the complete list after installation. `--code` and `JH_VSCODE_CODE` select a
specific VS Code command.

### `vscode/tools/configure_cortex_debug.py`

Reads the verified Windows `host-environment.json`, checks that OpenOCD, GNU
Arm GCC, and adjacent GDB executables exist, and merges their absolute paths
into the standard VS Code user profile as the Windows-specific Cortex-Debug
settings. The updater preserves unrelated JSONC settings, comments, nesting,
and trailing commas. It creates `settings.json.jaszczurhal.bak` before changing
an existing profile and replaces the settings file atomically. `--check` is
read-only, `--yes` confirms a non-interactive update, and `--settings` supports
an explicitly selected VS Code profile or a test fixture. `runmefirst.ps1`
invokes this helper automatically outside `-FirmwareOnly` mode.

### `scripts/configure_ota_firewall.py`

Calls `jh ota firewall` to inspect and configure persistent inbound access for
the host-side OTA callback and OTA discovery replies. The shared entrypoint selects
a Linux or Windows backend, finds the RFC1918 network on the default IPv4
interface, scopes the rules to that interface and subnet, and defaults to port
8266. On Linux it allows TCP for the callback and UDP on the same port, where
host discovery receives replies to its broadcast query. The device answers
from its own address, so a stateful firewall does not match the reply to the
query and drops it unless that UDP port is allowed. Running the helper again
adds the UDP rule to a host configured for the callback only. Active UFW and
firewalld installations use their native persistent configuration; the Linux
fallback uses `iptables-nft`/`iptables` with
`iptables-save` plus the `netfilter-persistent` boot loader, enabled through
systemd when available.
An unfiltered `INPUT` policy already permits both and requires no additional
package or rule.

On Windows, the backend accepts only an active network whose connection
profile is `Private`. It manages one named Windows Defender Firewall inbound
rule restricted to that profile, interface alias, RFC1918 source subnet, TCP,
and the selected local port. Windows Defender Firewall admits a unicast reply
to a broadcast query by default, so the Windows backend adds no UDP rule.
Inspection and planning run without elevation;
applying the rule requires the caller to restart the command in an already
elevated PowerShell. Without elevation, the command exits with code 2 before
asking for approval. The helper never starts an elevated process or changes a
network profile.

Interactive mode shows the rule scope and any iptables package installation,
IPv4 ruleset write, and boot service change before asking for approval. On
Linux, the helper checks whether sudo credentials are available before
asking for approval. If it exits with code 2 and requests authentication,
run `sudo -v` and retry the firewall command. The package installation in
`runmefirst.sh` may outlast the cached sudo credentials, so the script runs
`sudo -v` right before this step. If firewall setup is still deferred, it
prints the command to run later (`scripts/jh ota firewall`) and continues
with Git hook installation. `--check` is
read-only, `--dry-run` prints the complete plan, `--interface`
and `--network` override automatic route detection, `--port` selects a
different fixed OTA host port, and `--yes` supports deliberate
non-interactive provisioning. Only RFC1918 IPv4 networks are accepted, and
setup refuses to expose a port already used by another process.

### `jh artifact`

CMake calls `jh artifact package-ota` to wrap the application BIN in the
JaszczurHAL OTA header. The header records the target, flash offset,
generation, version and payload SHA-256. `jh ota upload` signs the
container with the project password. Packaging accepts application BIN
files up to 32 MiB.

`jh artifact check-uf2-range` checks that the linked image starts at its
flash region origin and fits within the region. `jh artifact merge-uf2`
then combines the bootloader and application, rejects conflicting pages
and numbers the merged blocks in address order. Each UF2 file can be up to
128 MiB. Build artifacts live below the resolved `.build/` directory.
See [Native OTA Workflow](../../en/OTAWorkflow.md).

### `scripts/vscode_library_workspace.py`

Owns the repository-root VS Code static-library workflow. The `select` action
validates target/board pairs against `boards/` and stores the active profile in
gitignored local state. `select --config-dir <dir> [--assembly <key>]
[--variant <id>]` stores a device tree profile instead, and `--interactive`
with `--config-dir` lists the directory's assemblies and variants. `build`,
`refresh-intellisense`, `install`, `clean`, and `config-dump` then resolve the
same build and install paths from that profile; the same three options given
to them replace the stored profile for one command.

Hardware profiles delegate to `build_link_library.sh --library-only`, which
selects the family runner from the registry; mock builds select the root
`hal_mock` CMake target. The ESP-IDF profile builds and refreshes IntelliSense
but has no install action. Every build exports `compile_commands.json`; the IntelliSense
actions write a local `.vscode/c_cpp_properties.json` without changing tracked
settings. Clean removes only the active profile's managed build/install trees.

`sync-vscode` deterministically writes the tracked root tasks, settings,
extension recommendations, and keybinding reference from the board registry.
Use `sync-vscode --check` to reject drift without changing files.

This is not the firmware-project workflow. Dispatcher-backed projects use
`jh-vscode <action> --project <dir>`.

### `scripts/vscode_refresh_intellisense.sh`

Compatibility wrapper for the former repository IntelliSense entrypoint. It
maps `mock`, `rp2040`, `rp2350-arm`, `rp2350-riscv`, `stm32`, or `stm32g474` to
the default board, selects that library profile, and delegates to
`vscode_library_workspace.py refresh-intellisense`.

### `scripts/vscode_clear_build_artifacts.sh`

Removes the entire repository `.build/` directory and nothing else. It takes no options. This deletes cached target builds, examples, tests, IntelliSense data, and the compiled picotool and cppcheck executables. Component sources in `third_party/` remain unchanged. The VS Code `Project: Clean` task deliberately uses the narrower cleanup action for the active library profile.

<a id="static-analysis-and-security-scripts"></a>

## Static analysis, documentation, and security

### `scripts/cppcheck.sh`

Runs the pinned cppcheck with the given arguments. When the build is missing
or does not match the pin, it stops and names the `ensure_cppcheck.sh`
command that repairs it. Projects using JaszczurHAL call it in place of
`cppcheck`, for example for their own cppcheck and MISRA gates:

```bash
<JaszczurHAL>/scripts/cppcheck.sh --version
```

`python3 scripts/component_manager.py tool-path cppcheck` prints the path of
the ready executable after the same check.

### `scripts/run_cppcheck.sh`

The cppcheck stage of `runalltests.sh` over JaszczurHAL's own code.
It scans `src/` with the pinned cppcheck, the suppressions from
`tests/cppcheck-suppressions.txt` and the atomics model from
`config/tooling/cppcheck-atomics.cfg`; vendored code is excluded. Any finding
fails it.

### `scripts/run_cpd.py`

Runs the managed PMD Copy/Paste Detector for standalone use. It reads
`config/tooling/cpd.json`, the same policy the quality gate uses through
`jh cpd gate`. The policy covers owned C/C++ implementation
sources and Python files below `scripts/`. The production scan covers `src/`
and the `jh` host CLI in `tools/jh/`; the test scan covers `tests/`,
`examples/` and `tools/jh/tests/`. Every production, test, or example
C/C++ duplicate group from 100 tokens and every Python-script group from 50
tokens blocks the gate; there is no baseline or accepted-debt list. Generated
and vendored implementations are excluded. The report also gives
duplicate-token coverage globally and for the mock, RP2040, STM32G474, shared,
remaining portable, host-tool, and Python-script scopes. Overlapping token ranges count
only once. Deterministic source lists and XML reports are written to the
requested output directory below `.build/`.

### `scripts/clang_tidy_files.py`

Reads a CMake `compile_commands.json`, selects JaszczurHAL-owned source files,
deduplicates repeated compile entries, and prints anchored file regexes for
`run-clang-tidy`.

Required options are `--build-dir` and `--profile host|stm32`.
`--repo-root` controls path classification. `--output-compile-db` writes the
filtered deterministic database. For STM32 entries, the script adds an
Arm-none-EABI clang target and compiler-reported system includes.

This is an internal validation tool called by `runalltests.sh`, not a code formatter.

### `scripts/check_documentation_links.py`

Checks that Markdown links in the maintained documentation resolve to files and anchors in the repository. CTest registers it as `test_documentation_links`; invalid links fail both local validation and CI.

Run it directly with:

```bash
python3 scripts/check_documentation_links.py .
```

An optional positional argument selects a different repository root. In a Git
checkout, the scan includes tracked and untracked Markdown within its
documentation scope, but skips Git-ignored files such as local notes. Without
Git metadata, it scans the same directories from the filesystem.

### `scripts/check_documentation_i18n_parity.py`

Validates the bilingual documentation layout and every English/Polish pair
under `doc/en/`, `doc/pl/`, `doc/api/en/`, and `doc/api/pl/`, together with the
root READMEs and documentation indexes. It rejects missing or orphaned files,
translation placeholders, implausible size differences, and mismatched heading,
code-fence, or HAL/JH symbol structure. `doc/HAL_FLAGS.txt` is intentionally
shared and remains untranslated. The host
CTest suite registers the check as `test_documentation_i18n_parity`. The root
English README pronunciation heading is language-specific and does not require
an empty Polish counterpart.

Run it directly with:

```bash
python3 scripts/check_documentation_i18n_parity.py .
```

An optional positional argument selects a different repository root.

### `scripts/generate_sbom.py`

Calls `jh sbom` to generate a deterministic CycloneDX 1.5 SBOM. The
native generator reads `security/third_party.json`, resolves the JaszczurHAL version from
`VERSION`, and writes `security/sbom.cdx.json`. An inventory entry with a
`pin` takes its version, commit and purl suffix from the named
`third_party/*_version.conf` (or, through the component manager, from a pin
the jhbase checkout supplies): those fields are `{KEY}` templates over the
pin's keys, a literal copy is rejected, and the SBOM records the pin file as
`jaszczurhal:pin`.

`--inventory` and `--output` override the default input and output paths.
`--check` generates a temporary candidate, compares it with the selected
output, and fails without modifying the tracked file when it is missing or
stale. A relative `JH_JHBASE_DIR` is resolved from the HAL checkout.

### `scripts/check_sbom.sh`

Compatibility wrapper that runs `scripts/jh sbom --root <repo> --check` for
the checkout that holds the script.
The shared `scripts/sync_generated.py --check` runner is the repository and CI
freshness gate.

### `scripts/cve_bin_tool_triage.py`

Writes the OpenVEX file that `scripts/check_vulnerabilities.sh` passes to
`cve-bin-tool`. It reads the decisions in `security/cve-bin-tool-triage.toml`
and the SBOM (`--triage`, `--sbom`), and writes the file given by `--output`;
the scanner needs a `.json` name. A decision is left out, with a warning, when
the component is now pinned to another commit or its `reviewUntil` date has
come (`--today` sets the date). A malformed entry or a component missing from
the SBOM ends the script with an error.

### `scripts/check_vulnerabilities.sh`

Regenerates the tracked SBOM, then runs scanners that are already installed:

- `osv-scanner` scans the repository's own files, then, from the repository
  root and with `.build` left out, the pinned components by their git commits,
  and last the releases that components pinned after a release descend from
  (their SBOM `pedigree`);
- when `JH_SECURITY_SCAN_SOURCE=1`, `cve-bin-tool` scans the generated
  CycloneDX SBOM and drops the findings decided in
  `security/cve-bin-tool-triage.toml`, passed as OpenVEX with
  `--filter-triage`.

`cve-bin-tool` returns the same status for found CVEs and for a failed data
download, so the script first refreshes its database against an empty
directory and then scans the SBOM offline. A failed refresh is retried
(`JH_CVE_REFRESH_ATTEMPTS`, default 3). When the data source stays
unreachable, the scan uses the cached database from `~/.cache/cve-bin-tool`
with a warning; without a cached database the script fails.
`XDG_CACHE_HOME` changes the cache root for both the scanner and this fallback.

The script runs the scanners where `scripts/install_host_tools.sh` installs
them, `/usr/local/bin/osv-scanner` (`JH_OSV_SCANNER_DIR` overrides the
directory) and `~/.local/bin/cve-bin-tool`, whatever else `PATH` holds. It
does not install scanners and warns rather than failing solely because no
scanner is available. Scanner
findings and scanner execution failures still propagate as command failures.
An `osv-scanner` or `cve-bin-tool` other than the build pinned in
`third_party/osv_scanner_version.conf` or
`third_party/cve_bin_tool_version.conf` fails the script before it scans.
For `cve-bin-tool`, this includes a matching version installed from a different
source archive or without pip's source metadata.

See [Security Supply Chain](../../en/security_supply_chain.md) for inventory, SBOM, CI,
triage, and component-update policy.

<a id="asset-script"></a>

## Preparing image assets

### `scripts/image_to_base64.py`

Reads any binary image, Base64-encodes it, and emits a valid C
`static const char[]` declaration. The positional argument is the input image.
Useful options are:

- `--output` / `-o` to write a file instead of standard output;
- `--name` / `-n` to select a valid C identifier;
- `--line-width` to control generated string-literal wrapping.

The misspelled `--otput` option remains a compatibility alias; new commands
should use `--output`.

PNG use is documented in [LodePNG API](18_LodePNG.md#asset-script-png-to-base64).
JPEG use is documented in [JPEG API](19_JPEG.md#asset-script-jpeg-to-base64).

<a id="related-documentation"></a>

## Related guides

- [JaszczurHAL Library Compilation](../../en/lib_compilation.md) describes static
  library and native RP build prerequisites, options, outputs, and manual CMake
  equivalents.
- [Firmware Project Workflow](../../en/FwProjectWorkflow.md) describes
  dispatcher-backed firmware manifests, source discovery, target/board
  resolution, cache ownership, upload, and generated files.
- [JaszczurHAL VS Code Entry](../../../vscode/README.md) is the user-facing
  `jh-vscode` CLI and VS Code task interface.
- [Target and board profiles](../../en/boards_profiles_howto.md) documents descriptor
  fields and how registry defaults merge with project manifests.
- [Windows Runtime](../../../vscode/windows/runtime/README.md) records the native
  Windows runtime boundary and remaining device-adapter work.
- [Native RP Neutral Firmware](../../../vscode/neutral_fw/rp_pico/README.md)
  explains the default-identity image used by `jh-vscode clear-identity`.
- [JaszczurHAL Examples](../../../examples/README.md) documents the example catalog,
  target coverage, application entry interface, variants, and build commands.
- [Managed Third-Party Components](../../../third_party/README.md) documents tracked
  pins, ignored installations, updater behavior, and external checkout policy.
- [Security Supply Chain](../../en/security_supply_chain.md) documents SBOM generation,
  vulnerability scanners, CI policy, and update/triage rules.
