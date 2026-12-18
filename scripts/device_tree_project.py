"""Read the hardware model of test fixtures with jh hardware list and resolve."""

from __future__ import annotations

from pathlib import Path
from typing import Any

import project_config


class HardwareError(ValueError):
    """A hardware diagnostic returned by jh, with its source location."""

    def __init__(self, code: str, source: Path | str, pointer: str, message: str, *,
                 related: tuple[str, ...] = (), line: int | None = None,
                 argument: str | None = None) -> None:
        where = f"{source}:{line}" if line is not None else f"{source}:{pointer or '/'}"
        extra = f" (earlier: {', '.join(related)})" if related else ""
        extra += f" (argument {argument})" if argument else ""
        super().__init__(f"[{code}] {where}: {message}{extra}")
        self.code = code
        self.source = str(source)
        self.pointer = pointer
        self.detail = message
        self.related = tuple(related)
        self.line = line
        self.column = 1
        self.argument = argument


def command(command_name: str, config_dir: Path, *arguments: str) -> dict[str, Any]:
    """Call the versioned hardware CLI; configuration rules remain in jh."""
    status, result = project_config.run_jh([
        "hardware", command_name, "--root", str(project_config.REPOSITORY_ROOT),
        "--config-dir", str(config_dir), *arguments,
    ])
    if status:
        error = HardwareError(result.get("code", "JH-HW-GENERATION"),
                              result.get("source", config_dir / "device_tree.json"),
                              result.get("pointer", ""),
                              result.get("detail", result.get("message", f"jh exit {status}")),
                              related=tuple(result.get("related", ())),
                              argument=result.get("argument"),
                              line=result.get("line"))
        error.column = result.get("column", 1)
        error.args = (result.get("message", str(error)),)
        raise error
    return result


def resolved(config_dir: Path, *, assembly: str, include_board: bool = False) -> dict[str, Any]:
    """Resolve one assembly through jh without publishing files."""
    arguments = ["--assembly", assembly]
    if include_board:
        arguments += ["--include-board"]
    return command("resolve", config_dir, *arguments)


def assemblies(config_dir: Path) -> list[dict[str, str]]:
    """``{name, target, board}`` of every assembly, sorted by name. A broken
    file is an error, never a reason to fall back to the board path."""
    return command("list", config_dir)["assemblies"]
