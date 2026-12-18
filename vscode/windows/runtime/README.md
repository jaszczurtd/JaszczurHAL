# Windows Runtime

The public CLI interface is shared with Linux and exposed through `entry/`.

`entry/jh-vscode.cmd` starts the native `jh vscode` command through
`scripts\jh.ps1 -ManagedEnvironment`, which loads the host tools saved by
`runmefirst.ps1`. The Unix launcher starts the same command. Firmware builds
resolve the bootstrap-recorded tools, use the short managed CMake root, and
retain project-local artifacts and patched compile commands. The native `jh` tool enumerates COM ports, including `COM10+`, and verifies
their VID, PID, serial number, manufacturer, product, interface, location,
HWID and description. For devices using the generic Windows `usbser` driver,
it reads the USB product from the parent PnP device. When Windows cannot expose the device manufacturer, an
exact product plus configured VID and PID is the minimum verified fallback.

Persistent monitors publish a versioned marker in the user's temporary
directory and use a per-port release file as the cooperative control channel.
PID reuse and process start time are checked before any fallback termination.

Build locks use `LockFileEx` file locks and named mutexes, so Windows releases
them when a process exits. Busy-port diagnostics treat Windows access-denied errors
as lock failures and report a validated monitor-marker PID when the operating
system cannot enumerate the COM-port owner.

BOOTSEL discovery enumerates drive roots with `GetLogicalDrives`, reads
the label and filesystem with `GetVolumeInformationW`, and resolves the volume
GUID through `GetVolumeNameForVolumeMountPointW`. Only FAT/FAT32 volumes labeled
`RPI-RP2`, `RP2350`, or `RPI-RP2350` are candidates. Before the reset,
`jh bootsel upload` records their GUIDs. It refuses automatic upload when more than one
new candidate appears. `--bootsel-volume` or user-local `bootselVolume` selects
one verified drive root or GUID explicitly.

UF2 upload validates block magic, payload sizes, sequence completeness, family
groups, the RP2350 absolute-ignore block, and merged OTA images whose global
sequence spans multiple family IDs before opening the destination. The tool opens the destination through the selected volume GUID and checks
the volume serial number on the open handle. It writes the bytes it validated,
checks each write, calls `FlushFileBuffers` and closes the handle. A failed
write, flush or close fails the upload.

`jh-vscode debug-tools` also resolves managed GNU Arm GDB, OpenOCD, and its
CMSIS-DAP/ST-Link target scripts; an actual Cortex session still requires a
separately connected SWD probe.
