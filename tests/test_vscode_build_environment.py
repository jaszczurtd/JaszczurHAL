#!/usr/bin/env python3
"""Validate the cross-platform CMake build-environment contract."""

from __future__ import annotations

from contextlib import redirect_stdout
import io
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

with tempfile.TemporaryDirectory(prefix="jh-esp32s3-config-dump-") as temporary_text:
    esp32s3_project = Path(temporary_text) / "project"
    manifest_dir = esp32s3_project / ".vscode"
    manifest_dir.mkdir(parents=True)
    (manifest_dir / "jaszczurhal.project.json").write_text(
        json.dumps(
            {
                "schemaVersion": 1,
                "project": "ESP32-S3 config dump test",
                "module": "esp32s3_config_dump_test",
                "target": "esp32s3",
                "board": "waveshare-esp32-s3-zero",
                "espIdf": {"runner": "tools/flash.py"},
            }
        ),
        encoding="utf-8",
    )

    esp32s3_config_dump_output = io.StringIO()
    esp32s3_config_dump_args = runtime.build_parser().parse_args(
        ["config-dump", "--project", str(esp32s3_project), "--json"]
    )
    with redirect_stdout(esp32s3_config_dump_output):
        require(
            runtime.command_config_dump(esp32s3_config_dump_args) == 0,
            "ESP32-S3 config-dump failed",
        )
    esp32s3_config_dump = json.loads(esp32s3_config_dump_output.getvalue())
    require(
        esp32s3_config_dump["toolchain"] == "esp-idf"
        and esp32s3_config_dump["_sources"]["espIdf"]
        == "registry:esp32s3.build.provider"
        and esp32s3_config_dump["espIdf"]["builder"] == "jh"
        and esp32s3_config_dump["espIdf"]["runner"] == "tools/flash.py"
        and esp32s3_config_dump["identity"]
        == {"enabled": True, "usbVid": 0x303A, "usbPid": 0x1001}
        and esp32s3_config_dump["_sources"]["identity"]
        == "registry:esp32s3.boards.waveshare-esp32-s3-zero.programming.usb"
        and esp32s3_config_dump["featureResolution"]["requestedFeatures"] == []
        and esp32s3_config_dump["featureResolution"]["resolvedFeatures"]
        == ["HAL_ENABLE_FREERTOS"]
        and esp32s3_config_dump["featureResolution"]["provenance"]
        == {
            "HAL_ENABLE_FREERTOS": [
                "target:esp32s3:requiredFeatures[0]"
            ]
        },
        "ESP32-S3 config dump differs from target-required feature resolution",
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

    # jh serial list/check return fresh records. Mutating this fixture between
    # build, release and flash models USB re-enumeration at each boundary.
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
    matching_adapter = serial_adapter([matching_record])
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

    managed_root = temporary / "windows-build-root"
    managed_output = managed_root / "esp"
    esp_upload_config = dict(esp_config, buildDir=str(managed_output))
    upload_args = runtime.build_parser().parse_args(
        [
            "upload",
            "--project",
            str(project),
            "--port",
            "/dev/ttyACM7",
        ]
    )
    digest = "f1" * 32
    flash_plan = {
        "flash": ["jh", "esp", "flash", "--output", str(managed_output)],
        "espFlashManifestSha256": digest,
    }
    with mock.patch.object(
        runtime,
        "load_config_for_action",
        return_value=(project, esp_upload_config, 0),
    ), mock.patch.object(
        runtime, "native_device_json", side_effect=matching_adapter
    ), mock.patch.object(
        runtime, "load_windows_host_environment",
        return_value={"buildRoot": str(managed_root), "tools": {"cmake": "cmake"}},
    ), mock.patch.object(
        runtime, "release_port_for_upload", return_value=0
    ) as release_port, mock.patch.object(
        runtime, "end_upload_release"
    ) as end_release, mock.patch.object(
        runtime, "compile_firmware", return_value=(0, flash_plan)
    ) as upload_compile, mock.patch.object(
        runtime, "run_cancellable_jh", return_value=(0, None)
    ) as run_flash:
        require(runtime.command_upload(upload_args) == 0, "ESP-IDF upload failed")
    run_flash.assert_called_once()
    command = run_flash.call_args.args[0]
    require(
        command[:3] == ["jh", "esp", "flash"]
        and command[command.index("--sha256") + 1] == digest
        and "--port=/dev/ttyACM7" in command
        and command[command.index("--output") + 1] == str(managed_output),
        "ESP-IDF upload did not rebuild or hand the resolved port to the runner",
    )
    require(
        (run_flash.call_args.args[1] or {}).get("JH_MANAGED_BUILD_ROOT")
        == str(managed_root),
        "ESP-IDF flash did not receive the managed build root",
    )
    upload_compile.assert_called_once()
    release_port.assert_called_once_with("/dev/ttyACM7", project)
    end_release.assert_called_once_with(project)
    # jh compile accepts the buildRoot of a host record without tools, so the
    # flash runner must receive it as well, with PATH left alone.
    with mock.patch.object(
        runtime, "load_windows_host_environment",
        return_value={"buildRoot": str(managed_root), "tools": {}},
    ), mock.patch.object(runtime, "run_cancellable_jh", return_value=(0, None)) as run_flash:
        require(
            runtime.flash_esp_build(flash_plan, "/dev/ttyACM7", None) == 0,
            "ESP-IDF flash without host tools failed",
        )
    flash_environment = run_flash.call_args.args[1] or {}
    require(
        flash_environment.get("JH_MANAGED_BUILD_ROOT") == str(managed_root)
        and flash_environment.get("PATH") == os.environ.get("PATH"),
        "ESP-IDF flash without host tools lost the managed build root",
    )

    stable_alias = "usb-Espressif_USB_JTAG_serial_debug_unit-fixture-if00"
    moving_records = [
        serial_device("/dev/ttyACM7", aliases=(stable_alias,))
    ]
    moving_adapter = serial_adapter(moving_records)
    auto_config = dict(esp_config)
    auto_config.pop("uploadPort", None)
    auto_upload_args = runtime.build_parser().parse_args(
        ["upload", "--project", str(project)]
    )

    def move_verified_device_during_build(*_args, **_kwargs):
        moving_records[:] = [
            serial_device("/dev/ttyACM8", aliases=(stable_alias,))
        ]
        return 0, flash_plan

    with mock.patch.object(
        runtime,
        "load_config_for_action",
        return_value=(project, auto_config, 0),
    ), mock.patch.object(
        runtime, "build_preflight_diagnostics", return_value=[]
    ), mock.patch.object(
        runtime, "native_device_json", side_effect=moving_adapter
    ), mock.patch.object(
        runtime, "compile_firmware", side_effect=move_verified_device_during_build
    ), mock.patch.object(
        runtime, "release_port_for_upload", return_value=0
    ) as moving_release, mock.patch.object(
        runtime, "end_upload_release"
    ), mock.patch.object(
        runtime, "flash_esp_build", return_value=0
    ) as moving_flash:
        require(
            runtime.command_upload(auto_upload_args) == 0,
            "ESP-IDF upload lost the verified device after its tty path changed",
        )
    moving_release.assert_called_once_with("/dev/ttyACM8", project)
    moving_flash.assert_called_once_with(
        flash_plan, str(Path("/dev/serial/by-id") / stable_alias), auto_config["identity"]
    )

    release_moving_records = [
        serial_device("/dev/ttyACM7", aliases=(stable_alias,))
    ]
    release_moving_adapter = serial_adapter(release_moving_records)

    def move_verified_device_during_release(port, released_project):
        require(
            port == "/dev/ttyACM7" and released_project == project,
            "ESP-IDF upload released an unexpected pre-handoff port",
        )
        release_moving_records[:] = [
            serial_device("/dev/ttyACM8", aliases=(stable_alias,))
        ]
        return 0

    with mock.patch.object(
        runtime,
        "load_config_for_action",
        return_value=(project, auto_config, 0),
    ), mock.patch.object(
        runtime, "build_preflight_diagnostics", return_value=[]
    ), mock.patch.object(
        runtime, "native_device_json", side_effect=release_moving_adapter
    ), mock.patch.object(
        runtime, "compile_firmware", return_value=(0, flash_plan)
    ), mock.patch.object(
        runtime,
        "release_port_for_upload",
        side_effect=move_verified_device_during_release,
    ), mock.patch.object(
        runtime, "end_upload_release"
    ) as release_moving_end, mock.patch.object(
        runtime, "flash_esp_build", return_value=0
    ) as release_moving_flash:
        require(
            runtime.command_upload(auto_upload_args) == 0,
            "ESP-IDF upload lost the stable alias during monitor release",
        )
    release_moving_flash.assert_called_once_with(
        flash_plan, str(Path("/dev/serial/by-id") / stable_alias), auto_config["identity"]
    )
    release_moving_end.assert_called_once_with(project)

    def post_build_identity_change(
        replacement_records: list[dict],
    ) -> tuple[int, mock.Mock, mock.Mock]:
        current_records = [matching_record]
        adapter = serial_adapter(current_records)

        def mutate_identity(*_args, **_kwargs):
            current_records[:] = replacement_records
            return 0, flash_plan

        with mock.patch.object(
            runtime,
            "load_config_for_action",
            return_value=(project, esp_config, 0),
        ), mock.patch.object(
            runtime, "build_preflight_diagnostics", return_value=[]
        ), mock.patch.object(
            runtime, "native_device_json", side_effect=adapter
        ), mock.patch.object(
            runtime, "compile_firmware", side_effect=mutate_identity
        ), mock.patch.object(
            runtime, "release_port_for_upload", return_value=0
        ) as release, mock.patch.object(
            runtime, "end_upload_release"
        ), mock.patch.object(
            runtime, "flash_esp_build", return_value=0
        ) as flash:
            return runtime.command_upload(upload_args), release, flash

    changed_identity_status, changed_identity_release, changed_identity_flash = (
        post_build_identity_change(
            [
                serial_device("/dev/ttyACM7", verified=False)
            ]
        )
    )
    require(
        changed_identity_status == runtime.EXIT_UNSAFE_DEVICE,
        "ESP-IDF upload did not reject an identity swap during the build",
    )
    changed_identity_release.assert_not_called()
    changed_identity_flash.assert_not_called()

    stale_after_build_status, stale_after_build_release, stale_after_build_flash = (
        post_build_identity_change([])
    )
    require(
        stale_after_build_status == runtime.EXIT_UNSAFE_DEVICE,
        "ESP-IDF upload did not reject a stale port after the build",
    )
    stale_after_build_release.assert_not_called()
    stale_after_build_flash.assert_not_called()

    release_swap_records = [matching_record]
    release_swap_adapter = serial_adapter(release_swap_records)

    def swap_identity_during_release(*_args, **_kwargs):
        release_swap_records[:] = [
            serial_device("/dev/ttyACM7", verified=False)
        ]
        return 0

    with mock.patch.object(
        runtime,
        "load_config_for_action",
        return_value=(project, esp_config, 0),
    ), mock.patch.object(
        runtime, "build_preflight_diagnostics", return_value=[]
    ), mock.patch.object(
        runtime, "native_device_json", side_effect=release_swap_adapter
    ), mock.patch.object(
        runtime, "compile_firmware", return_value=(0, flash_plan)
    ), mock.patch.object(
        runtime,
        "release_port_for_upload",
        side_effect=swap_identity_during_release,
    ), mock.patch.object(
        runtime, "end_upload_release"
    ) as release_swap_end, mock.patch.object(
        runtime, "flash_esp_build", return_value=0
    ) as release_swap_flash:
        release_swap_status = runtime.command_upload(upload_args)
    require(
        release_swap_status == runtime.EXIT_UNSAFE_DEVICE,
        "ESP-IDF upload did not reject an identity swap during monitor release",
    )
    release_swap_flash.assert_not_called()
    release_swap_end.assert_called_once_with(project)

    def rejected_esp_upload(
        port: str,
        adapter,
        *,
        allow_unverified: bool = False,
        config: dict | None = None,
    ) -> tuple[int, mock.Mock, mock.Mock]:
        arguments = ["upload", "--project", str(project)]
        if port:
            arguments.extend(["--port", port])
        if allow_unverified:
            arguments.append("--allow-unverified-port")
        args = runtime.build_parser().parse_args(arguments)
        selected_config = config or esp_config
        with mock.patch.object(
            runtime,
            "load_config_for_action",
            return_value=(project, selected_config, 0),
        ), mock.patch.object(
            runtime, "build_preflight_diagnostics", return_value=[]
        ), mock.patch.object(
            runtime, "native_device_json", side_effect=adapter
        ), mock.patch.object(
            runtime, "compile_firmware", return_value=(0, flash_plan)
        ) as build, mock.patch.object(
            runtime, "release_port_for_upload", return_value=0
        ), mock.patch.object(
            runtime, "end_upload_release"
        ), mock.patch.object(
            runtime, "flash_esp_build", return_value=0
        ) as flash:
            return runtime.command_upload(args), build, flash

    wrong_identity_adapter = serial_adapter(
        [
            serial_device("/dev/ttyACM8", verified=False)
        ]
    )
    status, rejected_build, rejected_flash = rejected_esp_upload(
        "/dev/ttyACM8", wrong_identity_adapter
    )
    require(
        status == runtime.EXIT_UNSAFE_DEVICE,
        "ESP-IDF upload accepted an explicit port with the wrong VID/PID",
    )
    rejected_build.assert_not_called()
    rejected_flash.assert_not_called()

    status, stale_build, stale_flash = rejected_esp_upload(
        "/dev/ttyACM9", serial_adapter([])
    )
    require(
        status == runtime.EXIT_UNSAFE_DEVICE,
        "ESP-IDF upload accepted a stale explicit port",
    )
    stale_build.assert_not_called()
    stale_flash.assert_not_called()

    multiple_config = dict(esp_config)
    multiple_config.pop("uploadPort", None)
    multiple_adapter = serial_adapter(
        [
            matching_record,
            serial_device("/dev/ttyACM8"),
        ]
    )
    status, multiple_build, multiple_flash = rejected_esp_upload(
        "", multiple_adapter, config=multiple_config
    )
    require(
        status == runtime.EXIT_UNSAFE_DEVICE,
        "ESP-IDF upload selected one of multiple matching boards",
    )
    multiple_build.assert_not_called()
    multiple_flash.assert_not_called()

    status, escaped_build, escaped_flash = rejected_esp_upload(
        "/dev/ttyACM8",
        wrong_identity_adapter,
        allow_unverified=True,
    )
    require(
        status == 0,
        "--allow-unverified-port no longer overrides ESP-IDF USB identity",
    )
    escaped_build.assert_called_once()
    escaped_flash.assert_called_once_with(
        flash_plan, "/dev/ttyACM8", None
    )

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
    patched_path = build_dir / "compile_commands_patched.json"
    # jh publishes the database. The adapter consumes the path in its plan.
    build_dir.mkdir(parents=True, exist_ok=True)
    original_database = json.dumps([{
        "directory": str(build_dir), "file": "app.cpp",
        "command": "xtensa-esp32s3-elf-g++ -c app.cpp",
    }]).encode("utf-8")
    patched_path.write_bytes(original_database)
    with mock.patch.object(
        runtime,
        "load_config_for_action",
        return_value=(project, esp_config, 0),
    ), mock.patch.object(
        runtime, "compile_firmware",
        return_value=(0, {"compileDatabase": str(patched_path)}),
    ) as refresh_compile:
        require(
            runtime.command_refresh_intellisense(refresh_args) == 0,
            "ESP-IDF IntelliSense refresh failed",
        )
    refresh_compile.assert_called_once_with(
        refresh_args, project, esp_config, mode="--compile-db",
        read_plan=True, show_memory_overview=False,
    )
    cpp_properties = json.loads(
        (vscode_dir / "c_cpp_properties.json").read_text(encoding="utf-8")
    )["configurations"][0]
    require(
        cpp_properties["compileCommands"] == str(patched_path)
        and "intelliSenseMode" not in cpp_properties
        and patched_path.read_bytes() == original_database,
        "ESP-IDF IntelliSense replaced Xtensa compile commands with an Arm mode",
    )
