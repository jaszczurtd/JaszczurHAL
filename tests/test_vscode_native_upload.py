#!/usr/bin/env python3
"""Unit checks for native RP 1200-bps touch and BOOTSEL wait helpers."""

from __future__ import annotations

import errno
import hashlib
import json
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace
from unittest.mock import patch


from repo_root import repo_root  # noqa: E402

ROOT = repo_root(sys.argv, __file__)
sys.path.insert(0, str(ROOT))

from vscode.runtime import jh_vscode as module

assert module.NATIVE_RP_TARGETS == {"rp2040", "rp2350-arm", "rp2350-riscv"}
assert "upload-ota" in module.SUPPORTED_ACTIONS
assert "ota-discover" in module.SUPPORTED_ACTIONS
assert "clear-identity" in module.SUPPORTED_ACTIONS
assert module.UF2_TARGETS == module.NATIVE_RP_TARGETS
assert module.ota_listen_port({}) == 8266
assert module.ota_listen_port({"listenPort": 0}) == 0
assert module.ota_listen_port({"listenPort": 9000}) == 9000
ota_manifest = {
    "project": "ota-loader-test",
    "ota": {
        "host": "192.0.2.20",
        "port": 8266,
        "listenPort": 8266,
        "passwordEnv": "JH_OTA_TEST_PASSWORD",
    },
}
assert module.normalize_manifest(ota_manifest)["ota"] == ota_manifest["ota"]
assert module.native_rp_upload_uses_serial_bootsel(
    {"target": "rp2040"}, "serial"
)
assert module.native_rp_upload_uses_serial_bootsel(
    {"target": "rp2350-arm"}, "uf2"
)
assert module.native_rp_upload_uses_serial_bootsel(
    {"target": "rp2350-riscv"}, None
)
assert not module.native_rp_upload_uses_serial_bootsel(
    {"target": "stm32g474"}, "serial"
)
assert not module.native_rp_upload_uses_serial_bootsel(
    {"target": "rp2040"}, "custom"
)

serial_upload_args = SimpleNamespace(
    allow_unverified_port=False,
    port=None,
)
serial_upload_config = {
    "toolchain": "cmake",
    "target": "rp2040",
    "uploadPort": "/dev/ttyACM7",
    "upload": {"strategy": "serial"},
}
with patch.object(
    module,
    "load_config_for_action",
    return_value=(ROOT / "examples" / "01_core_runtime", serial_upload_config, 0),
), patch.object(
    module, "build_preflight_diagnostics", return_value=[]
), patch.object(
    module, "upload_port_path_exists", return_value=True
), patch.object(
    module, "verify_upload_port", return_value=0
), patch.object(
    module, "resolve_upload_port_for_tool", side_effect=lambda port: port
), patch.object(
    module, "release_port_for_upload", return_value=0
), patch.object(
    module, "command_build", return_value=0
), patch.object(
    module, "bootsel_candidate_ids", return_value=set()
), patch.object(
    module, "touch_rp_bootloader_port", return_value=0
) as touch_mock, patch.object(
    module, "command_upload_uf2", return_value=0
) as uf2_mock, patch.object(
    module, "run_cmake_upload", return_value=0
) as cmake_target_mock, patch.object(
    module, "end_upload_release"
):
    assert module.command_upload(serial_upload_args) == 0

touch_mock.assert_called_once_with("/dev/ttyACM7")
uf2_mock.assert_called_once_with(
    serial_upload_args,
    build_first=False,
    bootsel_wait_s=8.0,
    excluded_bootsel_ids=set(),
)
cmake_target_mock.assert_not_called()

# The adapter configures the same tree as builds. A custom serial flasher
# receives the native device after monitor release, while OpenOCD needs no
# port handling. A failed configure or one using a different board must
# never reach the upload target.
for strategy, configure_status, configured_board in (
    ("custom", 0, "nucleo-g474re"),
    ("openocd", 0, "nucleo-g474re"),
    ("custom", module.EXIT_BUILD, "nucleo-g474re"),
    ("custom", 0, "weact-stm32g474ceu6"),
):
    project = ROOT / "examples" / "01_core_runtime"
    selected_port = "/dev/serial/by-id/usb-Fixture-if00"
    native_port = "/dev/ttyACM7"
    serial = strategy != "openocd"
    config = {
        "toolchain": "cmake",
        "target": "stm32g474",
        "board": "nucleo-g474re",
        "upload": {"strategy": strategy, "port": selected_port},
    }
    if serial:
        config["cmake"] = {"targets": {"upload": "custom_upload"}}
    project_args = module.build_parser().parse_args(["upload", "--project", str(project)])
    plan = {
        "build": ["fixture-cmake", "--build", "ignored", "--target", "firmware"],
        "artifactDir": "native artifact directory",
        "cmakeBuildDir": "native CMake tree",
        "buildEnvironment": {"JH_MANAGED_BUILD_ROOT": "native build root"},
    }
    calls = []

    def configured_project():
        calls.append("configure")
        return json.dumps({
            "config": {**config, "board": configured_board}, "plan": plan
        }), None

    with patch.object(
        module, "load_config_for_action", return_value=(project, config, 0)
    ), patch.object(
        module, "build_preflight_diagnostics", return_value=[]
    ), patch.object(
        module, "verify_upload_port", return_value=0
    ) as verify, patch.object(
        module, "resolve_upload_port_for_tool", return_value=native_port
    ) as resolve_port, patch.object(
        module, "release_port_for_upload", side_effect=lambda *_: calls.append("release") or 0
    ) as release, patch.object(
        module.hal_script("project_config"), "jh_executable", return_value="fixture-jh"
    ), patch.object(module.subprocess, "Popen") as native, patch.object(
        module, "run_command_capture", side_effect=lambda *args, **kwargs: (
            calls.append("upload") or 0, ""
        ),
    ) as cmake_upload, patch.object(
        module, "end_upload_release", side_effect=lambda *_: calls.append("end")
    ) as end_release, patch.object(module, "print_memory_map_overview"):
        child = native.return_value.__enter__.return_value
        child.returncode = configure_status
        child.communicate.side_effect = configured_project
        status = module.command_upload(project_args)
    upload_allowed = configure_status == 0 and configured_board == config["board"]
    assert status == (0 if upload_allowed else module.EXIT_UPLOAD)
    assert project_args.port is None
    command = native.call_args.args[0]
    assert command[-2:] == ["--configure-only", "--json"]
    assert (command[command.index("--port") + 1] if "--port" in command else None) == (
        native_port if serial else None
    )
    expected = ["release"] if serial else []
    expected.append("configure")
    if upload_allowed:
        cmake_upload.assert_called_once()
        assert cmake_upload.call_args.args[0] == [
            "fixture-cmake", "--build", "native CMake tree", "--target",
            "custom_upload" if serial else "firmware_upload",
        ]
        assert cmake_upload.call_args.kwargs["environment"]["JH_MANAGED_BUILD_ROOT"] == "native build root"
        expected.append("upload")
    else:
        cmake_upload.assert_not_called()
    if serial:
        verify.assert_called_once_with(config, selected_port, allow_unverified=False)
        resolve_port.assert_called_once_with(selected_port)
        release.assert_called_once_with(native_port, project)
        end_release.assert_called_once_with(project)
        expected.append("end")
    else:
        verify.assert_not_called()
        resolve_port.assert_not_called()
        release.assert_not_called()
        end_release.assert_not_called()
    assert calls == expected

stale_port_config = {
    "toolchain": "cmake",
    "target": "rp2040",
    "uploadPort": "/dev/serial/by-id/usb-Fixture-stale-if00",
    "upload": {"strategy": "serial"},
}
boot_mount = Path("/media/test/RPI-RP2")
with patch.object(
    module,
    "load_config_for_action",
    return_value=(ROOT / "examples" / "01_core_runtime", stale_port_config, 0),
), patch.object(
    module, "build_preflight_diagnostics", return_value=[]
), patch.object(
    module, "upload_port_path_exists", return_value=False
), patch.object(
    module,
    "find_single_bootsel_mount",
    return_value=(boot_mount, [str(boot_mount)]),
), patch.object(
    module, "command_upload_uf2", return_value=0
) as stale_port_uf2, patch.object(
    module, "verify_upload_port"
) as stale_port_verify, patch.object(
    module, "touch_rp_bootloader_port"
) as stale_port_touch:
    assert module.command_upload(serial_upload_args) == 0

stale_port_uf2.assert_called_once_with(serial_upload_args)
stale_port_verify.assert_not_called()
stale_port_touch.assert_not_called()

replacement_port_config = {
    "toolchain": "cmake",
    "target": "rp2040",
    "uploadPort": "/dev/serial/by-id/usb-Fixture-old-if00",
    "upload": {"strategy": "serial"},
    "identity": {
        "enabled": True,
        "usbManufacturer": "Fixture",
        "usbProduct": "Named module",
    },
}
replacement_port = "/dev/ttyACM9"
with patch.object(
    module,
    "load_config_for_action",
    return_value=(
        ROOT / "examples" / "01_core_runtime",
        replacement_port_config,
        0,
    ),
), patch.object(
    module, "build_preflight_diagnostics", return_value=[]
), patch.object(
    module, "upload_port_path_exists", return_value=False
), patch.object(
    module, "find_single_bootsel_mount", return_value=(None, [])
), patch.object(
    module,
    "select_verified_identity_port",
    return_value=(replacement_port, 0),
) as replacement_select, patch.object(
    module, "verify_upload_port", return_value=0
) as replacement_verify, patch.object(
    module, "resolve_upload_port_for_tool", side_effect=lambda port: port
), patch.object(
    module, "release_port_for_upload", return_value=0
) as replacement_release, patch.object(
    module, "command_build", return_value=0
), patch.object(
    module, "bootsel_candidate_ids", return_value=set()
), patch.object(
    module, "touch_rp_bootloader_port", return_value=0
) as replacement_touch, patch.object(
    module, "command_upload_uf2", return_value=0
) as replacement_uf2, patch.object(
    module, "end_upload_release"
):
    assert module.command_upload(serial_upload_args) == 0

replacement_select.assert_called_once_with(replacement_port_config)
replacement_verify.assert_called_once_with(
    replacement_port_config,
    replacement_port,
    allow_unverified=False,
)
replacement_release.assert_called_once_with(
    replacement_port,
    ROOT / "examples" / "01_core_runtime",
)
replacement_touch.assert_called_once_with(replacement_port)
replacement_uf2.assert_called_once_with(
    serial_upload_args,
    build_first=False,
    bootsel_wait_s=8.0,
    excluded_bootsel_ids=set(),
)

explicit_port_args = SimpleNamespace(
    allow_unverified_port=False,
    port="/dev/serial/by-id/usb-Fixture-explicit-if00",
)
with patch.object(
    module,
    "load_config_for_action",
    return_value=(ROOT / "examples" / "01_core_runtime", stale_port_config, 0),
), patch.object(
    module, "build_preflight_diagnostics", return_value=[]
), patch.object(
    module, "upload_port_path_exists"
) as explicit_exists, patch.object(
    module, "select_verified_identity_port"
) as explicit_select, patch.object(
    module, "verify_upload_port", return_value=module.EXIT_UNSAFE_DEVICE
) as explicit_verify:
    assert (
        module.command_upload(explicit_port_args)
        == module.EXIT_UNSAFE_DEVICE
    )

explicit_exists.assert_not_called()
explicit_select.assert_not_called()
explicit_verify.assert_called_once_with(
    stale_port_config,
    explicit_port_args.port,
    allow_unverified=False,
)

monitor_config = {
    "uploadPort": "/dev/serial/by-id/usb-Fixture-old-if00",
    "identity": {
        "enabled": True,
        "usbManufacturer": "Fixture",
        "usbProduct": "Named module",
        "byIdHint": "Named_Module",
    },
}
monitor_args = SimpleNamespace(
    baud=115200,
    lock_policy="replace-own",
    port=None,
)
monitor_jh = str(ROOT / ".build" / "fixture-jh")
with patch.object(
    module,
    "load_config_for_action",
    return_value=(ROOT / "examples" / "01_core_runtime", monitor_config, 0),
), patch.object(
    module, "upload_port_path_exists", return_value=False
), patch.object(
    module,
    "select_verified_identity_port",
    return_value=(replacement_port, 0),
) as monitor_select, patch.object(
    module.hal_script("project_config"), "jh_executable", return_value=monitor_jh
), patch.object(
    module, "run_cancellable_jh", return_value=(0, None)
) as monitor_run:
    assert module.command_monitor(monitor_args, "pico") == 0

monitor_select.assert_called_once_with(monitor_config)
monitor_command = monitor_run.call_args.args[0]
assert monitor_command[:8] == [
    monitor_jh, "monitor", "--project", str(ROOT / "examples" / "01_core_runtime"),
    "--baud", "115200", "--mode", "pico",
]
assert monitor_command[8:10] == ["--lock-policy", "replace-own"]
assert "--follow-identity" in monitor_command
assert "--identity-token" in monitor_command
assert "--identity-json" in monitor_command
identity_json_index = monitor_command.index("--identity-json")
monitor_identity = json.loads(monitor_command[identity_json_index + 1])
assert monitor_identity["usbManufacturer"] == "Fixture"
assert monitor_identity["usbProduct"] == "Named module"
assert monitor_command[-2:] == ["--port", replacement_port]

explicit_monitor_args = SimpleNamespace(
    baud=115200,
    lock_policy="replace-own",
    port="/dev/serial/by-id/usb-Fixture-explicit-if00",
)
with patch.object(
    module,
    "load_config_for_action",
    return_value=(ROOT / "examples" / "01_core_runtime", monitor_config, 0),
), patch.object(
    module, "upload_port_path_exists"
) as explicit_monitor_exists, patch.object(
    module, "select_verified_identity_port"
) as explicit_monitor_select, patch.object(
    module.hal_script("project_config"), "jh_executable", return_value=monitor_jh
), patch.object(
    module, "run_cancellable_jh", return_value=(0, None)
) as explicit_monitor_run:
    assert module.command_monitor(explicit_monitor_args, "pico") == 0

explicit_monitor_exists.assert_not_called()
explicit_monitor_select.assert_not_called()
explicit_monitor_command = explicit_monitor_run.call_args.args[0]
assert "--follow-identity" not in explicit_monitor_command
assert explicit_monitor_command[-2:] == ["--port", explicit_monitor_args.port]

# A failed monitor maps to the monitor exit code, as the Python monitor did.
with patch.object(
    module,
    "load_config_for_action",
    return_value=(ROOT / "examples" / "01_core_runtime", monitor_config, 0),
), patch.object(
    module.hal_script("project_config"), "jh_executable", return_value=monitor_jh
), patch.object(
    module, "run_cancellable_jh", return_value=(1, None)
):
    assert module.command_monitor(explicit_monitor_args, "pico") == module.EXIT_MONITOR

assert module.managed_build_dir_allowed(
    ROOT / ".build" / "examples" / "01_core_runtime",
    ROOT / "examples" / "01_core_runtime",
)
assert not module.managed_build_dir_allowed(
    ROOT / "build_legacy",
    ROOT / "examples" / "01_core_runtime",
)

class FakeSerialException(Exception):
    pass


class FakeTouch:
    def __init__(self, kwargs: dict) -> None:
        self.kwargs = kwargs
        self.dtr_changes: list[bool] = []

    def __enter__(self) -> "FakeTouch":
        return self

    def __exit__(self, exc_type, exc, traceback) -> None:
        return None

    @property
    def dtr(self) -> bool:
        return self.dtr_changes[-1] if self.dtr_changes else False

    @dtr.setter
    def dtr(self, value: bool) -> None:
        self.dtr_changes.append(value)


created: list[FakeTouch] = []


def serial_factory(**kwargs):
    touch = FakeTouch(kwargs)
    created.append(touch)
    return touch


fake_serial = SimpleNamespace(
    Serial=serial_factory,
    SerialException=FakeSerialException,
)

with patch.dict(sys.modules, {"serial": fake_serial}), patch.object(
    module.time, "sleep", return_value=None
):
    status = module.touch_rp_bootloader_port("/dev/ttyACM7")

assert status == 0
assert len(created) == 1
assert created[0].kwargs["port"] == "/dev/ttyACM7"
assert created[0].kwargs["baudrate"] == 1200
assert created[0].dtr_changes == [True, False]


class DisconnectingTouch(FakeTouch):
    @FakeTouch.dtr.setter
    def dtr(self, value: bool) -> None:
        self.dtr_changes.append(value)
        if not value:
            raise OSError(errno.EIO, "device entered BOOTSEL")


def disconnecting_serial_factory(**kwargs):
    return DisconnectingTouch(kwargs)


disconnecting_serial = SimpleNamespace(
    Serial=disconnecting_serial_factory,
    SerialException=FakeSerialException,
)
with patch.dict(sys.modules, {"serial": disconnecting_serial}), patch.object(
    module.time, "sleep", return_value=None
):
    assert module.touch_rp_bootloader_port("/dev/ttyACM7") == 0

serial_style_config = {
    "toolchain": "cmake",
    "target": "rp2040",
    "uploadPort": "/dev/serial/by-id/usb-Fixture-if00",
    "upload": {"strategy": "serial"},
}
upload_args = SimpleNamespace(port=None, allow_unverified_port=False)
with patch.object(
    module,
    "load_config_for_action",
    return_value=(ROOT / "examples" / "01_core_runtime", serial_style_config, 0),
), patch.object(
    module, "build_preflight_diagnostics", return_value=[]
), patch.object(
    module, "upload_port_path_exists", return_value=True
), patch.object(
    module, "verify_upload_port", return_value=0
), patch.object(
    module,
    "resolve_upload_port_for_tool",
    return_value="/dev/ttyACM7",
), patch.object(
    module, "release_port_for_upload", return_value=0
), patch.object(
    module, "command_build", return_value=0
) as build, patch.object(
    module, "bootsel_candidate_ids", return_value={"block:/dev/sdd1"}
), patch.object(
    module, "touch_rp_bootloader_port", return_value=0
) as touch, patch.object(
    module, "command_upload_uf2", return_value=0
) as upload_uf2, patch.object(
    module, "run_cmake_upload"
) as cmake_upload, patch.object(
    module, "end_upload_release"
):
    status = module.command_upload(upload_args)

assert status == 0
build.assert_called_once()
touch.assert_called_once_with("/dev/ttyACM7")
upload_uf2.assert_called_once_with(
    upload_args,
    build_first=False,
    bootsel_wait_s=8.0,
    excluded_bootsel_ids={"block:/dev/sdd1"},
)
cmake_upload.assert_not_called()

with patch.object(
    module,
    "find_single_bootsel_mount",
    side_effect=[(None, []), (boot_mount, [str(boot_mount)])],
), patch.object(module.time, "sleep", return_value=None):
    mount, candidates = module.wait_for_single_bootsel_mount(1.0)

assert mount == boot_mount
assert candidates == [str(boot_mount)]

ambiguous = ["/media/test/RPI-RP2", "/media/test/RP2350"]
with patch.object(
    module, "find_single_bootsel_mount", return_value=(None, ambiguous)
):
    mount, candidates = module.wait_for_single_bootsel_mount(1.0)

assert mount is None
assert candidates == ambiguous

old_mount = Path("/media/test/RP2350")
new_mount = Path("/media/test/RPI-RP2")
blocks = [
    {
        "path": "/dev/sdd1",
        "label": "RP2350",
        "fstype": "vfat",
        "mountpoints": [str(old_mount)],
    },
    {
        "path": "/dev/sde1",
        "label": "RPI-RP2",
        "fstype": "vfat",
        "mountpoints": [str(new_mount)],
    },
]
with patch.object(module, "find_bootsel_blocks", return_value=blocks), patch.object(
    module, "find_bootsel_mounts", return_value=[old_mount, new_mount]
):
    assert module.bootsel_candidate_ids() == {
        "block:/dev/sdd1",
        "block:/dev/sde1",
    }
    mount, candidates = module.find_single_bootsel_mount({"block:/dev/sdd1"})

assert mount == new_mount
assert candidates == [str(new_mount)]

device = {
    "address": "192.0.2.10",
    "hostname": "pico-kitchen",
    "target": "rp2040",
    "port": 8266,
    "slotSize": 1007616,
    "generation": 12,
    "bootMode": 2,
}

discover_args = SimpleNamespace(host=None, json=False)
with patch.object(
    module,
    "load_config_for_action",
    return_value=(
        ROOT,
        {
            "ota": {
                "host": "192.0.2.20",
                "broadcast": "192.0.2.255",
                "port": 8266,
                "listenPort": 9100,
            }
        },
        0,
    ),
), patch.object(
    module.hal_script("project_config"), "run_jh", return_value=(0, {"devices": [device]})
) as discover_mock, patch.object(module, "print_ota_devices") as print_mock:
    assert module.command_ota_discover(discover_args) == 0

discover_mock.assert_called_once_with([
    "ota", "discover", "--port", "8266", "--listen-port", "9100", "--host", "192.0.2.20",
])
print_mock.assert_called_once_with([device], as_json=False)

configured = module.choose_ota_device(
    [],
    {"target": "rp2350-arm"},
    {"host": "192.0.2.20", "hostname": "pico-office", "port": 9000},
    SimpleNamespace(host=None, interactive=False),
)
assert configured == {
    "address": "192.0.2.20",
    "hostname": "pico-office",
    "target": "rp2350-arm",
    "port": 9000,
}

with TemporaryDirectory(prefix="jh-esp-ota-") as temporary_dir:
    esp_project = Path(temporary_dir)
    esp_build = esp_project / ".build"
    esp_build.mkdir()
    esp_application = esp_build / "application.bin"
    esp_payload = b"\xe9raw-esp-idf-application-image"
    esp_application.write_bytes(esp_payload)
    esp_manifest = {
        "integration": {
            "resolvedFeatures": ["HAL_ENABLE_FREERTOS", "HAL_ENABLE_OTA"]
        },
        "flashImages": [
            {
                "offset": "0x20000",
                "path": "application.bin",
                "size": len(esp_payload),
                "sha256": hashlib.sha256(esp_payload).hexdigest(),
            }
        ],
    }
    esp_config = {
        "toolchain": "esp-idf",
        "target": "esp32s3",
        "board": "waveshare-esp32-s3-zero",
        "buildDir": str(esp_build),
        "ota": {
            "host": "192.0.2.32",
            "port": 8266,
            "allowEmptyPassword": True,
        },
    }
    with patch.object(
        module,
        "validate_esp_idf_artifact_manifest",
        return_value=(
            esp_manifest,
            {"applicationBinary": esp_application},
            [esp_application],
        ),
    ), patch.object(
        module,
        "_esp_idf_artifact_path",
        side_effect=AssertionError("validated paths must not be resolved twice"),
    ):
        source, image = module.esp_idf_ota_image(esp_config, esp_project)
    assert source == esp_application
    assert image == esp_payload

    invalid_manifest = json.loads(json.dumps(esp_manifest))
    invalid_manifest["flashImages"][0]["sha256"] = "0" * 64
    with patch.object(
        module,
        "validate_esp_idf_artifact_manifest",
        return_value=(
            invalid_manifest,
            {"applicationBinary": esp_application},
            [esp_application],
        ),
    ):
        try:
            module.esp_idf_ota_image(esp_config, esp_project)
        except ValueError as error:
            assert "differs from its manifest" in str(error)
        else:
            raise AssertionError("ESP OTA accepted an application hash mismatch")

    esp_upload_args = SimpleNamespace(host=None, interactive=False)
    jh_path = str(esp_project / "jh")
    with patch.object(
        module,
        "load_config_for_action",
        return_value=(esp_project, esp_config, 0),
    ), patch.object(
        module, "command_build", return_value=0
    ) as esp_build_mock, patch.object(
        module,
        "esp_idf_ota_image",
        return_value=(esp_application, esp_payload),
    ), patch.object(
        module.hal_script("project_config"), "jh_executable", return_value=jh_path,
    ), patch.object(
        module, "run_cancellable_jh", return_value=(0, None)
    ) as esp_upload_mock, patch.object(
        module, "print_memory_map_overview"
    ):
        assert module.command_upload_ota(esp_upload_args) == 0

    esp_build_mock.assert_called_once()
    esp_upload_mock.assert_called_once()
    assert esp_upload_mock.call_args.args[0] == [
        jh_path, "ota", "upload", "--file", str(esp_application),
        "--target", "esp32s3", "--host", "192.0.2.32", "--port", "8266",
        "--listen-port", "8266", "--sha256", hashlib.sha256(esp_payload).hexdigest(),
        "--allow-empty-password",
    ]

    discovered_config = json.loads(json.dumps(esp_config))
    discovered_config["ota"] = {
        "broadcast": "192.0.2.255",
        "port": 8266,
        "listenPort": 9100,
        "passwordEnv": "TEST_JH_OTA_UPLOAD_SECRET",
    }
    discovered_device = {
        "address": "192.0.2.33",
        "hostname": "esp-kitchen",
        "target": "esp32s3",
        "port": 8266,
        "slotSize": 4096,
    }
    with patch.object(
        module,
        "load_config_for_action",
        return_value=(esp_project, discovered_config, 0),
    ), patch.object(module, "command_build", return_value=0), patch.object(
        module,
        "esp_idf_ota_image",
        return_value=(esp_application, esp_payload),
    ), patch.dict(os.environ, {"TEST_JH_OTA_UPLOAD_SECRET": "fake-secret"}), patch.object(
        module, "native_ota_devices", return_value=[discovered_device]
    ) as discovered_mock, patch.object(
        module.hal_script("project_config"), "jh_executable", return_value=jh_path,
    ), patch.object(
        module, "run_cancellable_jh", return_value=(0, None)
    ) as discovered_upload_mock, patch.object(
        module, "print_memory_map_overview"
    ):
        assert module.command_upload_ota(esp_upload_args) == 0

    # The callback and the discovery replies share the configured host port.
    discovered_mock.assert_called_once_with(8266, "192.0.2.255", 9100)
    discovered_upload_mock.assert_called_once()
    discovered_command = discovered_upload_mock.call_args.args[0]
    assert discovered_command == [
        jh_path, "ota", "upload", "--file", str(esp_application),
        "--target", "esp32s3", "--host", "192.0.2.33", "--port", "8266",
        "--listen-port", "9100", "--sha256", hashlib.sha256(esp_payload).hexdigest(),
        "--slot-size", "4096", "--password-env", "JH_OTA_UPLOAD_PASSWORD",
    ]
    assert discovered_upload_mock.call_args.args[1]["JH_OTA_UPLOAD_PASSWORD"] == "fake-secret"
