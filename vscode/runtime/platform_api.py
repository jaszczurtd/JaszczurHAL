"""Platform boundary for the shared JaszczurHAL host runtime."""

from __future__ import annotations

import importlib
from pathlib import Path
import sys
from typing import cast, Protocol


class PlatformOperationUnsupported(RuntimeError):
    """Raised when the active host has no adapter for an operation."""


class PlatformAdapter(Protocol):
    """Host operations required by the shared runtime."""

    @property
    def platform_name(self) -> str: ...

    def resolve_serial_port(self, port: str) -> str: ...

    def process_cmdline(self, pid: int) -> str: ...

    def process_start_identity(self, pid: int) -> str: ...

    def port_owner_pids(self, port: str) -> list[int]: ...

    def request_monitor_release(self, pid: int) -> None: ...

    def terminate_process(self, pid: int) -> None: ...

    def temporary_directory(self) -> Path: ...


class UnsupportedPlatformAdapter:
    """Import-safe placeholder until a host adapter is implemented."""

    def __getattr__(self, operation: str):
        raise PlatformOperationUnsupported(
            f"platform operation '{operation}' is unavailable on {sys.platform}"
        )


_adapter: PlatformAdapter | None = None


def set_platform_adapter(adapter: PlatformAdapter | None) -> None:
    """Override the active adapter for deterministic tests."""

    global _adapter
    _adapter = adapter


def get_platform_adapter() -> PlatformAdapter:
    """Load the host adapter lazily so the shared core stays import-safe."""

    global _adapter
    if _adapter is None:
        if sys.platform.startswith("linux"):
            module = importlib.import_module("vscode.linux.runtime.adapter")
            _adapter = module.PLATFORM
        elif sys.platform == "win32":
            module = importlib.import_module("vscode.windows.runtime.adapter")
            _adapter = module.PLATFORM
        else:
            _adapter = cast(PlatformAdapter, UnsupportedPlatformAdapter())
    return _adapter
