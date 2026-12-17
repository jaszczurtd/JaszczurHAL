#!/usr/bin/env python3
"""Unit checks for Windows COM identity and monitor ownership safety."""

from __future__ import annotations

from contextlib import redirect_stderr, redirect_stdout
import io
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

from vscode.runtime import jh_vscode as runtime
from vscode.runtime.monitor.ownership import (
    MONITOR_OWNERSHIP_VERSION,
    RELEASE_UPLOAD,
    MonitorOwnershipConflict,
    load_monitor_ownership,
    monitor_release_action,
    register_monitor_ownership,
    request_monitor_release,
    unregister_monitor_ownership,
)
from vscode.runtime.platform_api import set_platform_adapter
from vscode.runtime.serial_identity import SerialIdentityExpectation
from vscode.windows.runtime.adapter import (
    WindowsPlatformAdapter,
    normalize_com_port,
)


adapter = WindowsPlatformAdapter()
assert normalize_com_port("com11") == "COM11"
assert normalize_com_port(r"\\.\COM20") == "COM20"
assert normalize_com_port("//./COM31") == "COM31"

if sys.platform == "win32":
    assert adapter.process_start_identity(os.getpid()).startswith("windows:")
    assert "python" in adapter.process_cmdline(os.getpid()).lower()
    with TemporaryDirectory(prefix="jh windows ownership ") as directory:
        native_project = Path(directory) / "native ownership"
        native_project.mkdir()
        native_owner = register_monitor_ownership(
            adapter,
            native_project,
            "COM27",
        )
        assert load_monitor_ownership(adapter, native_project, "com27") == native_owner
        request_monitor_release(adapter, native_owner, RELEASE_UPLOAD)
        assert monitor_release_action(native_owner) == RELEASE_UPLOAD
        unregister_monitor_ownership(native_owner)

# The native fixture test (jh_serial) exercises COM discovery, bus-reported
# product and all identity scores. Check the adapter consumes its results.
try:
    SerialIdentityExpectation.from_config({"usbVid": "not-a-usb-id"})
except ValueError as exc:
    assert "usbVid" in str(exc)
else:
    raise AssertionError("invalid USB identifier was silently ignored")

config = {"identity": {"enabled": True, "usbSerialNumber": "FIESTA-A"}}
record = {
    "port": "COM3",
    "platform": "windows",
    "aliases": [],
    "identityStatus": "verified",
    "verifiedForProject": True,
    "serialNumber": "FIESTA-A",
}
project_config = runtime.hal_script("project_config")
set_platform_adapter(adapter)
try:
    with patch.object(project_config, "run_jh", side_effect=AssertionError("stale port reached jh")) as native:
        for stale in ("COM3\0tail", "COM3\udcff"):
            assert not runtime.upload_port_path_exists(stale)
            assert runtime.serial_port_check(stale, config["identity"])["decision"] == "unknown"
        native.assert_not_called()

    accepted = {"status": "HAL_OK", "decision": "accepted", "port": "COM3", "record": record}
    with patch.object(project_config, "run_jh", return_value=(0, accepted)) as native:
        assert runtime.verify_upload_port(config, "com3") == 0
        args, = native.call_args.args
        assert args[:3] == ["serial", "check", "--port=com3"]
        assert json.loads(args[args.index("--identity-json") + 1]) == (
            SerialIdentityExpectation.from_config(config["identity"]).as_dict()
        )
        assert runtime.verify_upload_port(config, "COM11", allow_unverified=True) == 0
        assert "--identity-json" not in native.call_args.args[0]

    for decision, status in (
        ("unknown", None),
        ("unverified", "missing-metadata"),
        ("unverified", "mismatch"),
    ):
        denied_record = {**record, "identityStatus": status,
                         "identityReason": "fixture", "aliases": ["foreign"]}
        response = {"status": "HAL_OK", "port": "COM11", "decision": decision,
                    "record": denied_record if status else None}
        error = io.StringIO()
        with patch.object(project_config, "run_jh", return_value=(1, response)), redirect_stderr(error):
            assert runtime.verify_upload_port(config, "COM11") == runtime.EXIT_UNSAFE_DEVICE
        assert "COM11" in error.getvalue()
        if status:
            assert "foreign" in error.getvalue() and "fixture" in error.getvalue()

    selection_cases = (
        ([], (None, 0)),
        ([record], ("COM3", 0)),
        ([record, {**record, "port": "COM11"}], (None, runtime.EXIT_UNSAFE_DEVICE)),
    )
    for ports, expected in selection_cases:
        with patch.object(
            project_config, "run_jh", return_value=(0, {"status": "HAL_OK", "ports": ports})
        ) as native, redirect_stderr(io.StringIO()):
            assert runtime.select_verified_identity_port(config) == expected
            assert "--verified" in native.call_args.args[0]

    requirements = io.StringIO()
    with redirect_stderr(requirements):
        runtime.print_identity_upload_requirements(config)
    assert "COM metadata" in requirements.getvalue() and "/dev/serial" not in requirements.getvalue()

    list_output = io.StringIO()
    with patch.object(
        project_config, "run_jh", return_value=(0, {"status": "HAL_OK", "ports": [record]})
    ) as native, patch.object(
        runtime, "bootsel_inventory", return_value=([], [])
    ), redirect_stdout(list_output):
        args = SimpleNamespace(project=None, target=None, board=None, port=None, json=True)
        assert runtime.command_list_ports(args) == 0
    assert native.call_args.args[0] == ["serial", "list"]
    listed = json.loads(list_output.getvalue())
    assert listed["bootselSupported"] and listed["bootsel"] == listed["bootselRecords"] == []
    assert listed["serial"] == [record]
finally:
    set_platform_adapter(None)


class OwnershipAdapter(WindowsPlatformAdapter):
    def __init__(self, temporary_root: Path):
        super().__init__()
        self.temporary_root = temporary_root
        self.processes: dict[int, str] = {}
        self.owners: list[int] = []
        self.release_requests: list[int] = []
        self.terminated: list[int] = []
        self.reuse_on_release: tuple[int, str] | None = None

    def temporary_directory(self) -> Path:
        return self.temporary_root

    def process_start_identity(self, pid: int) -> str:
        return self.processes.get(pid, "")

    def process_cmdline(self, pid: int) -> str:
        return f"managed monitor {pid}" if pid in self.processes else "foreign"

    def port_owner_pids(self, port: str) -> list[int]:
        del port
        return list(self.owners)

    def request_monitor_release(self, pid: int) -> None:
        self.release_requests.append(pid)
        if self.reuse_on_release is not None and self.reuse_on_release[0] == pid:
            self.processes[pid] = self.reuse_on_release[1]

    def terminate_process(self, pid: int) -> None:
        self.terminated.append(pid)
        self.processes.pop(pid, None)
        self.owners = [owner for owner in self.owners if owner != pid]


with TemporaryDirectory(prefix="jh ownership ") as temporary:
    temporary_root = Path(temporary)
    project = temporary_root / "project with spaces"
    project.mkdir()
    ownership_adapter = OwnershipAdapter(temporary_root)

    ownership_adapter.processes[101] = "start-101"
    owner = register_monitor_ownership(
        ownership_adapter,
        project,
        "COM17",
        pid=101,
    )
    payload = json.loads(owner.marker_path.read_text(encoding="utf-8"))
    assert payload["version"] == MONITOR_OWNERSHIP_VERSION
    assert payload["port"] == "COM17"
    assert payload["pid"] == 101
    assert payload["processStart"] == "start-101"
    assert load_monitor_ownership(ownership_adapter, project, "com17") == owner
    ownership_adapter.processes[104] = "parallel-start"
    try:
        register_monitor_ownership(ownership_adapter, project, "COM17", pid=104)
    except MonitorOwnershipConflict:
        pass
    else:
        raise AssertionError("two monitors registered the same port")
    request_monitor_release(ownership_adapter, owner, RELEASE_UPLOAD)
    assert monitor_release_action(owner) == RELEASE_UPLOAD
    unregister_monitor_ownership(owner)
    assert not owner.marker_path.exists()
    assert not owner.release_path.exists()

    ownership_adapter.processes[102] = "start-before-reuse"
    reused = register_monitor_ownership(
        ownership_adapter,
        project,
        "COM18",
        pid=102,
    )
    ownership_adapter.processes[102] = "start-after-reuse"
    assert load_monitor_ownership(ownership_adapter, project, "COM18") is None
    assert not reused.marker_path.exists()

    ownership_adapter.processes[103] = "start-crash"
    crashed = register_monitor_ownership(
        ownership_adapter,
        project,
        "COM19",
        pid=103,
    )
    ownership_adapter.processes.pop(103)
    assert load_monitor_ownership(ownership_adapter, project, "COM19") is None
    assert not crashed.marker_path.exists()

    set_platform_adapter(ownership_adapter)
    try:
        foreign_pid = os.getpid() + 1
        ownership_adapter.processes[foreign_pid] = "foreign-start"
        ownership_adapter.owners = [foreign_pid]
        foreign_error = io.StringIO()
        with redirect_stderr(foreign_error):
            assert (
                runtime.release_port_for_upload("COM21", project)
                == runtime.EXIT_UNSAFE_DEVICE
            )
        assert "not owned by this project monitor" in foreign_error.getvalue()
        assert ownership_adapter.terminated == []

        ownership_adapter.processes[301] = "cooperative-start"
        ownership_adapter.owners = [301]
        register_monitor_ownership(
            ownership_adapter,
            project,
            "COM22",
            pid=301,
        )
        real_request = request_monitor_release

        def cooperative_request(adapter_value, ownership_value, action):
            real_request(adapter_value, ownership_value, action)
            unregister_monitor_ownership(ownership_value)
            ownership_adapter.owners = []

        with patch.object(runtime, "request_monitor_release", cooperative_request):
            assert runtime.release_port_for_upload("COM22", project) == 0
        assert ownership_adapter.terminated == []
        runtime.end_upload_release(project)

        ownership_adapter.processes[302] = "timeout-start"
        ownership_adapter.owners = [302]
        register_monitor_ownership(
            ownership_adapter,
            project,
            "COM23",
            pid=302,
        )
        with patch.object(
            runtime.time,
            "monotonic",
            side_effect=[0.0, 4.0, 4.0, 4.5],
        ), patch.object(runtime.time, "sleep"):
            assert runtime.release_port_for_upload("COM23", project) == 0
        assert ownership_adapter.terminated == [302]
        runtime.end_upload_release(project)

        ownership_adapter.processes[303] = "reuse-before"
        ownership_adapter.owners = [303]
        register_monitor_ownership(
            ownership_adapter,
            project,
            "COM24",
            pid=303,
        )
        ownership_adapter.reuse_on_release = (303, "reuse-after")
        reuse_error = io.StringIO()
        with patch.object(
            runtime.time,
            "monotonic",
            side_effect=[0.0, 4.0],
        ), redirect_stderr(reuse_error):
            assert (
                runtime.release_port_for_upload("COM24", project)
                == runtime.EXIT_UNSAFE_DEVICE
            )
        assert 303 not in ownership_adapter.terminated
        runtime.end_upload_release(project)
    finally:
        set_platform_adapter(None)
