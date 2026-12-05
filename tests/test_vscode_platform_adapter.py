#!/usr/bin/env python3
"""Unit checks for the shared runtime platform boundary."""

from __future__ import annotations

from contextlib import redirect_stderr
import io
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


from repo_root import repo_root  # noqa: E402

ROOT = repo_root(sys.argv, __file__)
sys.path.insert(0, str(ROOT))

from vscode.runtime import exit_codes
from vscode.runtime import jh_vscode as runtime
from vscode.runtime.platform_api import (
    UnsupportedPlatformAdapter,
    get_platform_adapter,
    set_platform_adapter,
)
from vscode.linux.runtime import jh_vscode as linux_compatibility


assert linux_compatibility.SUPPORTED_ACTIONS == runtime.SUPPORTED_ACTIONS
assert runtime.EXIT_MONITOR == exit_codes.EXIT_MONITOR
assert runtime.EXIT_UNSUPPORTED == exit_codes.EXIT_UNSUPPORTED


# Regular packages keep `vscode` from resolving as a namespace package merged
# with a same-named directory from another sys.path entry.
for package in (
    "vscode",
    "vscode/linux",
    "vscode/linux/runtime",
    "vscode/runtime",
    "vscode/runtime/monitor",
    "vscode/windows",
    "vscode/windows/runtime",
):
    assert (ROOT / package / "__init__.py").is_file(), f"missing package marker in {package}"


import_probe = """
import builtins
import sys

real_import = builtins.__import__

def guarded_import(name, *args, **kwargs):
    if name == "fcntl":
        raise ImportError("fcntl intentionally unavailable")
    return real_import(name, *args, **kwargs)

builtins.__import__ = guarded_import
import vscode.runtime.jh_vscode
assert "vscode.linux.runtime.adapter" not in sys.modules
"""
subprocess.run(
    [sys.executable, "-c", import_probe],
    cwd=ROOT,
    check=True,
)


# Unsupported host operations surface as the documented exit code, never as a
# traceback.
set_platform_adapter(UnsupportedPlatformAdapter())
try:
    unsupported_error = io.StringIO()
    with redirect_stderr(unsupported_error):
        assert runtime.main(["list-ports"]) == runtime.EXIT_UNSUPPORTED
    assert "serial list" in unsupported_error.getvalue()
finally:
    set_platform_adapter(None)


class FakePlatformAdapter:
    def __init__(self, root: Path):
        self.root = root
        self.mixed_port = Path("C:\\JH builds/moduł testowy/COM17")

    @property
    def platform_name(self) -> str:
        return "fake"

    def process_cmdline(self, pid: int) -> str:
        return f"python monitor --pid {pid}"

    def process_start_identity(self, pid: int) -> str:
        return f"fake-start:{pid}"

    def port_owner_pids(self, port: str) -> list[int]:
        return [17] if port else []

    def request_monitor_release(self, pid: int) -> None:
        del pid

    def terminate_process(self, pid: int) -> None:
        del pid

    def temporary_directory(self) -> Path:
        return self.root / "temp dir modułu"


with TemporaryDirectory(prefix="jh platform modułu ") as temp_dir:
    root = Path(temp_dir)
    fake = FakePlatformAdapter(root)
    set_platform_adapter(fake)
    try:
        assert get_platform_adapter() is fake
        assert runtime.process_cmdline(42).endswith("42")
        assert runtime.port_owner_pids("COM17") == [17]

        assert runtime.temporary_directory().name == "temp dir modułu"
    finally:
        set_platform_adapter(None)
