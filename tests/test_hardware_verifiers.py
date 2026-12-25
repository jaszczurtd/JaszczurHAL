#!/usr/bin/env python3
"""Exercise the hardware verifier parsers with synthetic input only."""

from __future__ import annotations

import importlib.util
from pathlib import Path
import sys
from unittest import mock

from repo_root import repo_root  # noqa: E402

ROOT = repo_root(sys.argv, __file__)
sys.path.insert(0, str(ROOT))

from scripted_serial_port import ScriptedPort  # noqa: E402
from vscode.runtime import serial_io  # noqa: E402

HARDWARE = ROOT / "tests" / "hardware"
# Verifiers that read request/response lines through the shared reader.
LINE_VERIFIERS = (
    "rp_ota/verify_ota.py",
)


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    require(spec is not None and spec.loader is not None, f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


def check_line_verifiers() -> None:
    """Verifiers give up at their deadline even while bytes keep arriving."""
    for relative in LINE_VERIFIERS:
        module = load_module(Path(relative).stem, HARDWARE / relative)
        port = ScriptedPort(b"x", step=0.05, repeat=True)
        with mock.patch.object(serial_io.time, "monotonic", port.clock):
            try:
                module.read_line(port, 0.2)
            except TimeoutError:
                pass
            else:
                raise AssertionError(f"{relative}: read_line did not time out")
        require(port.now < 0.3, f"{relative}: read_line overran its deadline")


check_line_verifiers()
