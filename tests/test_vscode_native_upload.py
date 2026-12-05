#!/usr/bin/env python3
"""Check the VS Code adapters for native uploads and serial monitoring."""

from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path
import signal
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
    module, "upload_built_image", return_value=0
) as uf2_mock, patch.object(
    module, "run_cmake_upload", return_value=0
) as cmake_target_mock, patch.object(
    module, "end_upload_release"
):
    assert module.command_upload(serial_upload_args) == 0

uf2_mock.assert_called_once_with(
    serial_upload_args, ROOT / "examples" / "01_core_runtime", serial_upload_config,
    port="/dev/ttyACM7", build_port="/dev/ttyACM7", allow_unverified_port=False,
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
        built = {**config, "board": configured_board}
        if serial:
            built["uploadPort"] = native_port
            built["upload"] = {**config["upload"], "port": native_port}
        return json.dumps({"config": built, "plan": plan}), None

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
) as stale_port_config_read, patch.object(
    module, "build_preflight_diagnostics", return_value=[]
), patch.object(
    module, "upload_port_path_exists", return_value=False
), patch.object(
    module,
    "bootsel_inventory",
    return_value=([str(boot_mount)], []),
), patch.object(
    module, "upload_built_image", return_value=0
) as stale_port_uf2, patch.object(
    module, "verify_upload_port"
) as stale_port_verify:
    assert module.command_upload(serial_upload_args) == 0

stale_port_uf2.assert_called_once_with(
    serial_upload_args, ROOT / "examples" / "01_core_runtime", stale_port_config
)
stale_port_config_read.assert_called_once_with(serial_upload_args)
stale_port_verify.assert_not_called()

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
    module, "bootsel_inventory", return_value=([], [])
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
    module, "upload_built_image", return_value=0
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
replacement_uf2.assert_called_once_with(
    serial_upload_args, ROOT / "examples" / "01_core_runtime", replacement_port_config,
    port=replacement_port, build_port=replacement_port, allow_unverified_port=False,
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

for identity, status in ((monitor_config["identity"], 0), ({"enabled": False}, module.EXIT_MONITOR)):
    saved = {"uploadPort": "tty\0invalid", "identity": identity}
    with patch.object(module, "load_config_for_action", return_value=(ROOT, saved, 0)), patch.object(
        module, "select_verified_identity_port", return_value=(None, 0)
    ), patch.object(module.hal_script("project_config"), "jh_executable", return_value=monitor_jh), patch.object(
        module, "run_cancellable_jh", return_value=(0, None)
    ) as monitor:
        assert module.command_monitor(monitor_args, "pico") == status
    if status:
        monitor.assert_not_called()
    else:
        command = monitor.call_args.args[0]
        assert "--port" not in command and "--follow-identity" in command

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
    module, "upload_built_image", return_value=0
) as upload_uf2, patch.object(
    module, "run_cmake_upload"
) as cmake_upload, patch.object(
    module, "end_upload_release"
):
    status = module.command_upload(upload_args)

assert status == 0
build.assert_not_called()
upload_uf2.assert_called_once_with(
    upload_args, ROOT / "examples" / "01_core_runtime", serial_style_config,
    port="/dev/serial/by-id/usb-Fixture-if00", build_port="/dev/ttyACM7",
    allow_unverified_port=False,
)
cmake_upload.assert_not_called()


# The original selection, the native plan (possibly made after taking the
# build lock), and the current project must agree before the adapter sends
# an image. The neutral firmware has its own identity in the native plan.
with TemporaryDirectory(prefix="jh-upload-guard-") as work:
    project = Path(work)
    selected = {
        "target": "rp2040", "board": "pico", "toolchain": "cmake",
        "upload": {"strategy": "uf2", "bootselVolume": "fixture"},
        "identity": {"enabled": True, "usbSerialNumber": "A"},
        "ota": {"hostname": "A"}, "artifacts": {"ota": "A.ota", "uf2": "A.uf2"},
    }
    for action, update, during_build in (
        ("upload-ota", {"ota": {"hostname": "B"}}, False),
        ("upload-ota", {"ota": {"hostname": "A", "host": "192.0.2.11"}}, True),
        ("upload-ota", {"artifacts": {"ota": "B.ota", "uf2": "A.uf2"}}, False),
        ("upload-uf2", {"artifacts": {"ota": "A.ota", "uf2": "B.uf2"}}, False),
        ("clear-identity", {"identity": {"enabled": True, "usbSerialNumber": "B"}}, True),
        ("upload-uf2", {"board": "pico2"}, True),
    ):
        args = module.build_parser().parse_args([action, "--project", str(project)])
        updated = {**selected, **update}
        # Cover both independent comparisons: a transient selection in the
        # plan, or a late edit after an otherwise matching plan.
        current = updated if during_build else selected
        configured = dict(selected if during_build else updated)
        if action == "clear-identity":
            configured["identity"] = {"enabled": False}
        def finish_build(command, _env, **_kwargs):
            image = "ota" if action == "upload-ota" else "uf2"
            directory = Path(command[command.index(f"--{image}-copy") + 1])
            output = directory / f"firmware.{image}"
            output.write_bytes(b"fixture")
            return 0, json.dumps({
                "config": configured, "plan": {"artifactDir": work, "cmakeBuildDir": work},
                image: str(output),
            })
        with patch.object(module, "load_config_for_action", side_effect=[
            (project, selected, 0), (project, current, 0)
        ]), patch.object(module, "bootsel_inventory", return_value=(["fixture"], [])), patch.object(
            module.hal_script("project_config"), "jh_executable", return_value="jh"
        ), patch.object(module, "run_cancellable_jh", side_effect=finish_build) as child, patch.object(
            module, "upload_ota_copy", side_effect=AssertionError("OTA reached the transport")
        ), patch.object(module, "upload_uf2_artifact", side_effect=AssertionError("UF2 reached the transport")):
            assert module.dispatch(args) == module.EXIT_UNSAFE_DEVICE
            assert child.call_count == 1 and child.call_args.args[0][1] == "compile"

    args = module.build_parser().parse_args(["upload-ota", "--project", str(project), "--host", "192.0.2.20"])
    changed_host = {**selected, "ota": {"hostname": "A", "host": "192.0.2.11"}}
    with patch.object(module, "load_config_for_action", return_value=(project, changed_host, 0)):
        assert module.recheck_upload_config(args, project, selected, changed_host, "ota", None) == 0

    for action in ("upload-uf2", "clear-identity", "upload-ota"):
        args = module.build_parser().parse_args([action, "--project", str(project)])
        with patch.object(module, "load_config_for_action", return_value=(project, selected, 0)), patch.object(
            module, "bootsel_inventory", return_value=(["fixture"], [])
        ), patch.object(module.tempfile, "tempdir", str(project / "removed-temp-root")), patch.object(
            module, "run_cancellable_jh"
        ) as child:
            assert module.dispatch(args) == module.EXIT_UPLOAD
            child.assert_not_called()

    args = module.build_parser().parse_args(["upload-uf2", "--project", str(project)])
    with patch.object(module, "get_platform_adapter", return_value=module.UnsupportedPlatformAdapter()), patch.object(
        module, "load_config_for_action", return_value=(project, selected, 0)
    ), patch.object(module, "compile_firmware", side_effect=AssertionError("unsupported BOOTSEL started the build")) as build:
        assert module.command_upload_uf2(args) == module.EXIT_UNSUPPORTED
        build.assert_not_called()

    # Exercise the compile JSON, private copy and native upload in one
    # call: the serial selection and the ESP digest must reach the sender.
    digest = hashlib.sha256(b"built image").hexdigest()
    port = "/dev/serial/by-id/usb-fixture"
    for image, outside, native_digest, expected_status in (
        ("uf2", False, None, 0), ("uf2", True, None, module.EXIT_BUILD),
        ("ota", False, digest, 0), ("ota", True, digest, module.EXIT_BUILD),
        ("ota", False, None, module.EXIT_BUILD), ("ota", False, "xyz", module.EXIT_BUILD),
    ):
        cfg = selected if image == "uf2" else {
            "toolchain": "esp-idf", "target": "esp32s3",
            "ota": {"host": "192.0.2.1", "allowEmptyPassword": True},
        }
        args.host = None
        sent = []

        def native_step(command, _env, **kwargs):
            if command[1] != "compile":
                sent.append(command)
                return 0, None
            directory = Path(command[command.index(f"--{image}-copy") + 1])
            name = "firmware.uf2" if image == "uf2" else "application.bin"
            output = (project if outside else directory) / name
            output.write_bytes(b"built image")
            reply = {"config": cfg, "plan": {"artifactDir": work, "cmakeBuildDir": work}, image: str(output)}
            if native_digest is not None:
                reply["otaSha256"] = native_digest
            return 0, json.dumps(reply)

        with patch.object(module, "load_config_for_action", return_value=(project, cfg, 0)), patch.object(
            module.hal_script("project_config"), "jh_executable", return_value="jh"
        ), patch.object(module, "run_cancellable_jh", side_effect=native_step), patch.object(module, "print_memory_map_overview"):
            assert module.upload_built_image(args, project, cfg, image=image, port=port) == expected_status
        if expected_status:
            assert not sent
        elif image == "uf2":
            assert len(sent) == 1 and f"--port={port}" in sent[0] and "--identity-json" in sent[0]
        else:
            assert len(sent) == 1 and sent[0][sent[0].index("--sha256") + 1] == digest


device = {
    "address": "192.0.2.10",
    "hostname": "pico-kitchen",
    "target": "rp2040",
    "port": 8266,
    "slotSize": 1007616,
    "generation": 12,
    "bootMode": 2,
}

if os.name != "nt":
    # This child exits successfully in response to the forwarded signal.
    # The canceled operation must still end before another upload stage.
    clean_exit = [
        sys.executable, "-c",
        "import os, signal, sys, time\n"
        "signal.signal(signal.SIGINT, lambda *_: sys.exit(0))\n"
        "os.kill(os.getppid(), signal.SIGINT)\n"
        "time.sleep(3)\n"
        "sys.exit(1)\n",
    ]
    assert module.run_cancellable_jh(clean_exit, os.environ.copy())[0] == 130
    assert module.run_cancellable_jh(clean_exit, os.environ.copy(), clean_monitor_interrupt=True)[0] == 0

    with TemporaryDirectory(prefix="jh-ota-cancel-") as work:
        root = Path(work)
        config = {"target": "rp2040", "ota": {"allowEmptyPassword": True}}
        args = SimpleNamespace(host=None, interactive=True)
        devices = [device, {**device, "address": "192.0.2.11"}]

        def finish_image(*_args, ota_copy, **_kwargs):
            output = ota_copy / "firmware.ota"
            output.write_bytes(b"fixture")
            return 0, {"otaCopy": str(output)}

        def cancel_selection(_prompt):
            assert list(root.glob("jh-ota-*/firmware.ota"))
            signal.raise_signal(signum)
            raise AssertionError("selection continued after cancellation")

        def unhandled(_signal, _frame):
            raise AssertionError("signal reached the caller before upload cleanup")

        for signum in (signal.SIGTERM, signal.SIGHUP):
            original = signal.signal(signum, unhandled)
            try:
                with patch.object(module, "compile_firmware", side_effect=finish_image), patch.object(
                    module.tempfile, "tempdir", work
                ), patch.object(module, "native_ota_devices", return_value=devices), patch.object(
                    sys.stdin, "isatty", return_value=True
                ), patch("builtins.input", side_effect=cancel_selection):
                    assert module.upload_built_image(args, root, config, image="ota") == 130
                assert not list(root.iterdir()) and signal.getsignal(signum) is unhandled
            finally:
                signal.signal(signum, original)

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
    esp_digest = hashlib.sha256(esp_payload).hexdigest()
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
    # A later ESP build may already have withdrawn its published manifest.
    # The upload still uses the SHA-256 verified for the private copy.
    assert not (esp_build / "jh_esp_idf_artifacts.json").exists()

    esp_upload_args = SimpleNamespace(host=None, interactive=False)
    jh_path = str(esp_project / "jh")
    with patch.object(
        module,
        "load_config_for_action",
        return_value=(esp_project, esp_config, 0),
    ), patch.object(
        module, "compile_firmware",
        return_value=(0, {"artifactDir": str(esp_build), "otaCopy": str(esp_application),
                        "otaSha256": esp_digest}),
    ) as esp_build_mock, patch.object(
        module.hal_script("project_config"), "jh_executable", return_value=jh_path,
    ), patch.object(
        module, "run_cancellable_jh", return_value=(0, None)
    ) as esp_upload_mock, patch.object(
        module, "print_memory_map_overview"
    ):
        assert module.command_upload_ota(esp_upload_args) == 0

    esp_build_mock.assert_called_once()
    # The upload builds with the configuration check and sends jh's copy.
    assert esp_build_mock.call_args.kwargs["check_upload_config"] is True
    assert esp_build_mock.call_args.kwargs["ota_copy"] is not None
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
    ), patch.object(
        module, "compile_firmware",
        return_value=(0, {"artifactDir": str(esp_build), "otaCopy": str(esp_application),
                        "otaSha256": esp_digest}),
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
