# RP Memory Map

The RP2040/RP2350 Pico SDK build derives its flash layout from the selected board
profile and `PICO_FLASH_SIZE_BYTES`. The implementation is in
`cmake/jh_rp_pico_sdk.cmake` and `cmake/jh_rp_sdk_support.cmake`; the generated
flash region and resolved values are written below the active `.build`
directory.

## Standard firmware layout

Without OTA, firmware starts at XIP address `0x10000000`. Optional persistent
storage is reserved at the end of physical flash:

```text
low address                                      physical flash end
| firmware | LittleFS when enabled | EEPROM/KV when enabled |
```

- `HAL_RP_FLASH_EEPROM_SIZE` defaults to 4096 bytes for raw EEPROM and 8192
  bytes when `HAL_ENABLE_KV` is enabled through the native CMake flow.
- `HAL_RP_FLASH_LITTLEFS_SIZE` defaults to 65536 bytes when LittleFS is
  enabled through the official CMake flow.
- Both reservations are multiples of the 4096-byte erase sector.
- KV requires at least two sectors and each half of its selected range must be
  sector-aligned. The two default 4096-byte banks can therefore be erased and
  replaced independently.
- Enabling LittleFS reserves the EEPROM tail as well, which keeps the
  filesystem start stable when EEPROM/KV is enabled later.

The generated firmware linker region ends before the storage reservations.
It is a per-target `pico_flash_region.ld` placed on the Pico SDK linker script
override path, so the SDK's own linker scripts are used unchanged. Every build
with a storage or OTA reservation checks its UF2 after linking: the image must
start at the region origin and stay inside the region, otherwise the build
fails. Pico SDK still receives the physical board flash size for flash address
and range validation.

On RP2350 A2, the ROM writes picotool's RP2350-E10 workaround page even
though it carries the RP2-ignore tag. The build points it at the image origin
so the ROM erases a firmware sector and leaves the EEPROM/KV tail intact.
The range check includes this page but checks the firmware origin separately.

## OTA firmware layout

`HAL_ENABLE_OTA` reserves a 16 KiB copy-to-RAM boot applier, two equal firmware
slots, and four 4 KiB control sectors:

```text
low address                                                   high address
| boot | program | staging | phase | scratch | state A | state B |
|                  optional LittleFS | optional EEPROM/KV        |
```

The program slot begins at offset `0x4000`. CMake splits the remaining
sector-aligned space equally between program and staging, then exports:

- `HAL_RP_OTA_BOOT_SIZE`
- `HAL_RP_OTA_PROGRAM_OFFSET`
- `HAL_RP_OTA_SLOT_SIZE`
- `HAL_RP_OTA_STAGING_OFFSET`
- `HAL_RP_OTA_PHASE_OFFSET`
- `HAL_RP_OTA_SCRATCH_OFFSET`
- `HAL_RP_OTA_STATE_A_OFFSET`
- `HAL_RP_OTA_STATE_B_OFFSET`

The application is linked directly into the program slot. The boot applier is
linked separately into the boot region and copied to SRAM before it mutates
flash. Both images get the same UF2 range check before they are merged.
The merged UF2 keeps a single E10 block at the boot origin when present.
The phase journal and redundant state sectors support interrupted-swap recovery,
trial confirmation, and rollback.

Exact offsets depend on the selected board flash size and enabled storage
features. Inspect the generated CMake cache, linker script, ELF map, or
`jh-vscode config-dump` output for a particular firmware build.

## SRAM

RP SRAM placement follows the selected Pico SDK target linker template.
JaszczurHAL may additionally place flash-operation code in RAM and uses:

- `HAL_RP_CORE0_STACK_SIZE` for the core-0 `PICO_STACK_SIZE` reservation;
- `HAL_RP_CORE1_STACK_SIZE` for the core-1 stack reservation;
- the selected FreeRTOS heap and task stacks in FreeRTOS builds.

With `HAL_ENABLE_STACK_GUARD`, the native build enables the Pico SDK hardware
guard implementation. RP2040 uses an MPU no-access region, while RP2350 uses
the architecture-specific stack-limit/PMP protection. Violations fault
synchronously; application polling is not required. JaszczurHAL reads the
per-core protection registers back from `hal_stack_guard_init_ex()` and uses a
512-byte emergency fault stack per core while retaining diagnostics and
resetting after an overflow.

The fatal path first persists the reset reason and available PC/LR/PSR. It then
attempts a bounded `STACK OVERFLOW; resetting` write only through an already
enabled hardware UART; USB CDC is intentionally skipped because it is not a
panic-safe transport after arbitrary stack corruption.

Retained fault capture assumes the normal XIP mapping is executable. A fault
during the interval in which a coordinated flash operation intentionally
disables XIP is outside that diagnostic guarantee; the complete terminal path
is not wholly SRAM-resident.

The RP FreeRTOS configuration defaults `HAL_FREERTOS_HEAP_SIZE` to 164 KiB.
The HAL-provided `app_task0()` and optional `app_task1()` stacks default to 512
FreeRTOS stack words each, and the core-0 USB worker also defaults to 512
words. All three are dynamic allocations from the FreeRTOS `heap_4` pool.
Projects with a different feature/SRAM budget can override the corresponding
heap and stack macros at build time.

`HAL_RAM_CODE_SOURCES` lists project source files whose code runs from SRAM,
and `HAL_FREERTOS_RAM_CODE=1` adds the kernel task, queue, list and native port
code (default `0`). The build writes one copy of the pinned SDK's
`default_text_excludes.incl` with these objects excluded and passes it through
`PICO_TARGET_LINKER_SCRIPT_OVERRIDE_PATHS`. The SDK's `.data` section collects
the excluded `.text`, and the normal startup copy loads it from flash. SDK and
kernel sources remain unchanged; constants stay in flash. After the link a
check reads the map and stops the build if any of that code stayed in XIP
flash. Inspect the ELF overview for the static SRAM cost; neither option
resizes the FreeRTOS heap or makes the called functions safe while XIP is
disabled. Both apply to firmware linked through the JaszczurHAL firmware
project; an installed static library package keeps its code in flash.

`jh-vscode` prints an ELF section overview after supported build and upload
actions. It reports FLASH/XIP, SRAM, reserved heap/stack, and load addresses
from the final artifact.

## Flash mutation rules

EEPROM/KV, LittleFS, and OTA staging writes use the shared RP flash transaction
coordinator. It serializes callers, validates execution context, pauses the
HAL-owned USB worker, coordinates the other core, masks local interrupts during
the RAM-resident operation, and restores acquired runtime state on every exit
path.

See [Storage](../../doc/api/en/14_storage.md) for filesystem and persistence behavior
and [Native RP OTA Workflow](../../doc/en/OTAWorkflow.md) for image format,
provisioning, update, and recovery.
