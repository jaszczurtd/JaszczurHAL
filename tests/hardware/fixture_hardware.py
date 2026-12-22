"""Hardware of a hardware-test fixture, read from its device_tree.json.

Verifiers take the assembly list and the pins from the fixture's own
description instead of repeating them. The native HAL tool reads the file
without publishing generated artifacts.
"""

from __future__ import annotations

import json
import os
from pathlib import Path
import subprocess
import tempfile
from typing import Any

ROOT = Path(__file__).resolve().parents[2]


def jh_executable() -> str:
    """Use a prepared CLI only when it belongs to this checkout."""
    given = os.environ.get("JH_EXECUTABLE")
    owner = os.environ.get("JH_EXECUTABLE_ROOT")
    if given and Path(given).is_file() and (not owner or Path(owner).resolve() == ROOT):
        return given
    with tempfile.TemporaryDirectory(prefix="jh-fixture-") as directory:
        result = Path(directory) / "jh.txt"
        subprocess.run(
            [os.environ.get("JH_BOOTSTRAP_CMAKE") or "cmake", f"-DJH_ROOT={ROOT}",
             f"-DJH_RESULT_FILE={result}", "-P", str(ROOT / "scripts/jh_bootstrap.cmake")],
            stdout=subprocess.DEVNULL, check=True)
        executable = result.read_text(encoding="utf-8").splitlines()[0]
    os.environ.update(JH_EXECUTABLE=executable, JH_EXECUTABLE_ROOT=str(ROOT))
    return executable


def _hardware(fixture: Path, action: str, *arguments: str) -> dict[str, Any]:
    result = subprocess.run(
        [jh_executable(), "hardware", action, "--root", str(ROOT),
         "--config-dir", str(fixture), *arguments, "--json"],
        capture_output=True, check=False)
    try:
        document = json.loads(result.stdout)
    except ValueError as error:
        raise ValueError(f"jh hardware {action} gave no result (exit {result.returncode}): "
                         f"{result.stderr.decode('utf-8', 'replace').strip()}") from error
    if result.returncode:
        raise ValueError(document.get("message", f"jh hardware {action} exited {result.returncode}"))
    return document


def assemblies(fixture: Path) -> dict[str, dict[str, str]]:
    """Assembly name -> {"target", "board"} of the fixture."""
    return {item["name"]: {"target": item["target"], "board": item["board"]}
            for item in _hardware(fixture, "list")["assemblies"]}


def select(fixture: Path, assembly: str | None = None) -> str:
    """The named assembly, or the only one when none is named."""
    names = sorted(assemblies(fixture))
    if assembly is None and len(names) == 1:
        return names[0]
    if assembly not in names:
        raise ValueError(f"{Path(fixture).name}: choose an assembly from {names}")
    return assembly


def hardware(fixture: Path, assembly: str) -> dict[str, Any]:
    """Resolved hardware model of one assembly."""
    return _hardware(fixture, "resolve", "--assembly", assembly)["document"]["hardware"]


def pin(fixture: Path, assembly: str, node: str, signal: str) -> int:
    """HAL pin number of a connected SoC signal, as the firmware reports it."""
    result = _hardware(fixture, "resolve", "--assembly", assembly, "--include-board")
    encoded = result["assemblyBoard"]["pinNumbers"].get(f"{node}.{signal}")
    if encoded is None:
        raise ValueError(f"{node}.{signal} has no SoC pin in {assembly}")
    return encoded
