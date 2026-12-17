#!/usr/bin/env python3
"""Validate the cross-platform CMake build-environment contract."""

from __future__ import annotations

import json
import os
from pathlib import Path
import sys
import tempfile
from unittest import mock


from repo_root import repo_root  # noqa: E402

ROOT = repo_root(sys.argv, __file__)
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from vscode.runtime import jh_vscode as runtime

sys.path.insert(0, str(ROOT / "scripts"))
from board_registry import tooling_target_registry


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


esp32s3_tooling = tooling_target_registry(ROOT)["esp32s3"]
require(
    esp32s3_tooling["provider"] == "esp-idf"
    and esp32s3_tooling["toolchain"] == "esp-idf",
    "ESP32-S3 is not exposed through the ESP-IDF tooling provider",
)
require(
    esp32s3_tooling["defaultBoard"] == "waveshare-esp32-s3-zero"
    and [board["id"] for board in esp32s3_tooling["boards"]]
    == ["waveshare-esp32-s3-zero"],
    "ESP32-S3 tooling duplicated or lost the board registry selection",
)
require(
    esp32s3_tooling["requiredFeatures"] == ["HAL_ENABLE_FREERTOS"],
    "ESP32-S3 tooling lost target-required FreeRTOS",
)
require(
    esp32s3_tooling["espIdf"]
    == {
        "builder": "jh",
        "artifactManifest": "${buildDir}/jh_esp_idf_artifacts.json",
    },
    "ESP32-S3 tooling runner contract changed",
)
require(
    not esp32s3_tooling["cache"]
    and all("cache" not in board for board in esp32s3_tooling["boards"]),
    "ESP-IDF tooling leaked CMake target/board selectors",
)
require(
    esp32s3_tooling["boards"][0]["identity"]
    == {"enabled": True, "usbVid": 0x303A, "usbPid": 0x1001},
    "ESP32-S3 tooling did not derive USB identity from board.programming",
)

with tempfile.TemporaryDirectory(prefix="jh build env spacje ") as temporary_text:
    temporary = Path(temporary_text)
    project = temporary / "Projekt modułu" / "firmware module"
    project.mkdir(parents=True)
    state_path = temporary / "host environment.json"
    build_root = temporary / "b"
    tools_root = temporary / "narzędzia hosta"
    tools = {
        "cmake": str(tools_root / "cmake.exe"),
        "ninja": str(tools_root / "ninja.exe"),
        "picotool": str(tools_root / "picotool.exe"),
        "gnu-arm": str(tools_root / "arm" / "bin" / "arm-none-eabi-gcc.exe"),
        "riscv": str(tools_root / "riscv" / "bin" / "riscv32-unknown-elf-gcc.exe"),
        "openocd": str(tools_root / "openocd.exe"),
    }
    arm_objdump = Path(tools["gnu-arm"]).with_name("arm-none-eabi-objdump.exe")
    arm_gdb = Path(tools["gnu-arm"]).with_name("arm-none-eabi-gdb.exe")
    riscv_objdump = Path(tools["riscv"]).with_name("riscv32-unknown-elf-objdump.exe")
    arm_objdump.parent.mkdir(parents=True)
    riscv_objdump.parent.mkdir(parents=True)
    arm_objdump.touch()
    arm_gdb.touch()
    riscv_objdump.touch()
    openocd = Path(tools["openocd"])
    openocd.touch()
    openocd_scripts = openocd.parent / "scripts"
    for relative in (
        "board/st_nucleo_g4.cfg",
        "interface/cmsis-dap.cfg",
        "interface/stlink.cfg",
        "target/rp2040.cfg",
        "target/rp2350.cfg",
        "target/stm32g4x.cfg",
    ):
        path = openocd_scripts / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.touch()
    state_path.write_text(
        json.dumps(
            {
                "schemaVersion": 1,
                "toolsRoot": str(tools_root),
                "buildRoot": str(build_root),
                "python": sys.executable,
                "tools": tools,
            }
        ),
        encoding="utf-8",
    )
    config = {"toolchain": "cmake", "target": "rp2040", "board": "pico"}

    with mock.patch.dict(
        os.environ,
        {
            "JH_TEST_WINDOWS_HOST": "1",
            "JH_WINDOWS_HOST_ENVIRONMENT": str(state_path),
        },
        clear=False,
    ):
        build_dir = runtime.get_cmake_build_dir(config, project)
        require(
            runtime.path_within(build_dir, build_root),
            "native Windows CMake build escaped the short managed build root",
        )
        require(
            runtime.objdump_program(config) == str(arm_objdump),
            "verified GNU Arm objdump was ignored",
        )
        require(
            runtime.objdump_program({"target": "rp2350-riscv"}) == str(riscv_objdump),
            "verified GNU RISC-V objdump was ignored",
        )
        debug_tools = runtime.debug_tool_paths(config)
        require(debug_tools is not None, "verified debug tools were not resolved")
        require(
            debug_tools["openocd"] == tools["openocd"],
            "verified OpenOCD was ignored",
        )
        require(
            debug_tools["gdb"] == str(arm_gdb),
            "GNU Arm GDB beside the compiler was ignored",
        )
        require(
            debug_tools["scripts"] == str(openocd_scripts),
            "OpenOCD scripts root was not resolved",
        )
        require(
            debug_tools["targetConfig"] == "target/rp2040.cfg",
            "RP2040 OpenOCD target config changed",
        )


with tempfile.TemporaryDirectory(prefix="jh Linux debug tools ") as temporary_text:
    temporary = Path(temporary_text)
    bin_dir = temporary / "usr" / "bin"
    scripts_dir = temporary / "usr" / "share" / "openocd" / "scripts"
    openocd = bin_dir / "openocd"
    gdb_multiarch = bin_dir / "gdb-multiarch"
    openocd.parent.mkdir(parents=True)
    openocd.touch()
    gdb_multiarch.touch()
    for relative in (
        "board/st_nucleo_g4.cfg",
        "interface/stlink.cfg",
        "target/stm32g4x.cfg",
    ):
        path = scripts_dir / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.touch()

    def linux_debug_which(program: str) -> str | None:
        return {
            "openocd": str(openocd),
            "arm-none-eabi-gdb": None,
            "gdb-multiarch": str(gdb_multiarch),
        }.get(program)

    # Windows CI has a bootstrap-produced host record; hide it so this fixture
    # exercises the Linux PATH fallback on every host.
    with mock.patch.object(runtime, "resolved_windows_tools", return_value={}), \
            mock.patch.object(runtime.shutil, "which", side_effect=linux_debug_which):
        debug_tools = runtime.debug_tool_paths({"target": "stm32g474"})
        require(debug_tools is not None, "Linux STM32 debug tools were not resolved")
        require(
            debug_tools["gdb"] == str(gdb_multiarch),
            "gdb-multiarch was not selected as the Linux Arm debugger",
        )
        require(
            debug_tools["scripts"] == str(scripts_dir),
            "target-specific STM32 OpenOCD scripts were rejected",
        )
        require(
            runtime.debug_tool_paths({"target": "rp2350-arm"}) is None,
            "an incomplete RP2350 OpenOCD installation was accepted",
        )

with tempfile.TemporaryDirectory(prefix="jh ESP-IDF VS Code ") as temporary_text:
    temporary = Path(temporary_text)
    alias_root = temporary / "path alias"
    alias_root.mkdir()
    project = alias_root / ".." / alias_root.name / "firmware project"
    vscode_dir = project / ".vscode"
    build_dir = project / ".build"
    vscode_dir.mkdir(parents=True)
    (project / "hal_project_config.h").write_text(
        "#pragma once\n#define HAL_PROVIDE_APP_ENTRY\n", encoding="utf-8"
    )
    esp_config = {
        "project": "ESP-IDF fixture",
        "module": "esp_fixture",
        "toolchain": "esp-idf",
        "target": "esp32s3",
        "board": "waveshare-esp32-s3-zero",
        "buildDir": str(build_dir),
        "espIdf": {
            "builder": "jh",
            "runner": str(ROOT / "scripts" / "build_esp_idf.py"),
            "artifactManifest": str(
                build_dir / "jh_esp_idf_artifacts.json"
            ),
        },
        "variant": "BENCH",
        "upload": {"strategy": "esp-idf"},
        "uploadPort": "/dev/ttyACM7",
        "identity": {
            "enabled": True,
            "usbVid": 0x303A,
            "usbPid": 0x1001,
        },
        "featureResolution": {"resolvedFeatures": []},
    }

    # The monitor uses the registry identity. Native upload tests cover USB
    # re-enumeration during the build and monitor release.
    def serial_device(device, *, verified=True, aliases=()):
        return {
            "port": device, "aliases": list(aliases), "platform": "linux",
            "identityStatus": "verified" if verified else "mismatch",
            "identityReason": "matched vid, pid" if verified else "mismatched vid, pid",
            "verifiedForProject": verified,
        }

    def serial_adapter(records):
        def device_json(command, **_kwargs):
            if "--identity-json" in command:
                identity = json.loads(command[command.index("--identity-json") + 1])
                require(identity["usbVid"] == 0x303A and identity["usbPid"] == 0x1001,
                        "native serial check lost expected VID/PID")
            if command[:2] == ["serial", "list"]:
                require("--verified" in command and "--identity-json" in command,
                        "automatic ESP selection omitted native verification")
                return {"ports": [r for r in records if r["verifiedForProject"]]}
            require(command[:2] == ["serial", "check"], "unexpected native device operation")
            port, = [arg.removeprefix("--port=") for arg in command if arg.startswith("--port=")]
            record = next((r for r in records if port == r["port"] or
                           any(port == str(Path("/dev/serial/by-id") / alias)
                               for alias in r["aliases"])), None)
            if "--identity-json" in command and not record:
                decision = "unknown"
            elif "--identity-json" in command and not record["verifiedForProject"]:
                decision = "unverified"
            elif "--require-available" in command and not record:
                decision = "unavailable"
            else:
                decision = "accepted"
            return {"port": record["port"] if record else port, "decision": decision, "record": record}
        return device_json

    matching_record = serial_device("/dev/ttyACM7")
    def compile_esp(args, directory, config, **options):
        require(directory == project and config == esp_config, "ESP build lost its selection")
        require(args.project == str(project), "ESP build did not forward --project")
        require(options["show_memory_overview"], "ESP build disabled its normal overview")
        return 0, {}

    build_args = runtime.build_parser().parse_args(
        ["build", "--project", str(project)]
    )
    with mock.patch.object(
        runtime, "load_config_for_action", return_value=(project, esp_config, 0)
    ), mock.patch.object(runtime, "compile_firmware", side_effect=compile_esp) as compile:
        require(runtime.command_build(build_args) == 0, "ESP-IDF build failed")
    require(compile.call_count == 1, "ESP build bypassed jh compile")

    monitor_commands: list[list[str]] = []
    monitor_args = runtime.build_parser().parse_args(
        ["monitor", "--project", str(project)]
    )
    monitor_adapter = serial_adapter([matching_record])
    with mock.patch.object(
        runtime,
        "load_config_for_action",
        return_value=(project, esp_config, 0),
    ), mock.patch.object(
        runtime, "native_device_json", side_effect=monitor_adapter
    ), mock.patch.object(
        runtime.hal_script("project_config"),
        "jh_executable",
        return_value="fixture-jh",
    ), mock.patch.object(
        runtime,
        "run_cancellable_jh",
        side_effect=lambda command, environment, **options: monitor_commands.append(
            list(command)
        )
        or (0, None),
    ):
        require(
            runtime.command_monitor(monitor_args, "pico") == 0,
            "ESP-IDF monitor failed",
        )
    monitor_command = monitor_commands[0]
    require(
        monitor_command[:2] == ["fixture-jh", "monitor"]
        and monitor_command[monitor_command.index("--mode") + 1] == "esp"
        and "--follow-identity" in monitor_command
        and monitor_command[-2:] == ["--port", "/dev/ttyACM7"],
        "ESP-IDF monitor did not inherit the upload port and provider mode",
    )
    monitor_identity = json.loads(
        monitor_command[monitor_command.index("--identity-json") + 1]
    )
    require(
        monitor_identity["usbVid"] == 0x303A
        and monitor_identity["usbPid"] == 0x1001,
        "ESP-IDF monitor did not follow the registry USB identity",
    )

    refresh_args = runtime.build_parser().parse_args(
        ["refresh-intellisense", "--project", str(project)]
    )
    with mock.patch.object(
        runtime.hal_script("project_config"), "jh_executable", return_value="fixture-jh"
    ), mock.patch.object(
        runtime, "run_cancellable_jh", return_value=(0, None)
    ) as refresh:
        require(runtime.command_refresh_intellisense(refresh_args) == 0,
                "ESP-IDF IntelliSense refresh failed")
    require(
        refresh.call_args.args[0][:3] == ["fixture-jh", "ide", "refresh-intellisense"],
        "legacy invocation did not reach native IntelliSense refresh",
    )
