#!/usr/bin/env python3
"""Locate jh for Python callers and forward the project configuration CLI."""

from __future__ import annotations

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from typing import Any, Mapping, Sequence

REPOSITORY_ROOT = Path(__file__).resolve().parents[1]


class ProjectConfigError(ValueError):
    """The host tool could not be prepared or returned no JSON result."""


def _same_checkout(root: str, expected: Path) -> bool:
    try:
        return Path(root).resolve() == expected.resolve()
    except OSError:
        return False


def jh_executable(
    cmake: str = "cmake", environment: Mapping[str, str] | None = None,
    *, verify_only: bool = False, repo_root: Path = REPOSITORY_ROOT,
) -> str:
    """The jh host CLI of this checkout: JH_EXECUTABLE of the environment when
    it names a file and JH_EXECUTABLE_ROOT, if set, is this checkout;
    otherwise what scripts/jh_bootstrap.cmake publishes, building the tool
    when its inputs changed. The result goes into the environment of this
    process with JH_EXECUTABLE_ROOT, so the processes it starts for this
    checkout ask the bootstrap no more, while a copy of the checkout prepares
    its own. Firmware configure only verifies the tool, so the entries that
    run CMake prepare it with this."""
    environment = os.environ if environment is None else environment
    given = environment.get("JH_EXECUTABLE", "")
    root = environment.get("JH_EXECUTABLE_ROOT", "")
    same = _same_checkout(root, repo_root) if root else repo_root == REPOSITORY_ROOT
    if given and Path(given).is_file() and same:
        return given
    with tempfile.TemporaryDirectory(prefix="jh-bootstrap-") as directory:
        result_file = Path(directory) / "result.txt"
        mode = ["-DJH_VERIFY_ONLY=ON"] if verify_only else []
        try:
            result = subprocess.run(
                [cmake, f"-DJH_ROOT={repo_root}", f"-DJH_RESULT_FILE={result_file}",
                 *mode, "-P", str(repo_root / "scripts" / "jh_bootstrap.cmake")],
                env=dict(environment), stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                text=True, encoding="utf-8", errors="replace", check=False,
            )
        except OSError as error:
            raise ProjectConfigError(
                f"[JH-CFG-SCOPE] cannot run {cmake} to prepare the jh host CLI: {error}"
            ) from error
        if result.returncode != 0 or not result_file.is_file():
            raise ProjectConfigError(
                f"[JH-CFG-SCOPE] cannot prepare the jh host CLI:\n{result.stdout.strip()}"
            )
        executable = result_file.read_text(encoding="utf-8").splitlines()[0]
    os.environ["JH_EXECUTABLE"] = executable
    os.environ["JH_EXECUTABLE_ROOT"] = str(repo_root)
    return executable


def run_jh(arguments: list[str]) -> tuple[int, dict[str, Any]]:
    """Return the exit status and JSON output, including error diagnostics."""
    result = subprocess.run([jh_executable(), *arguments, "--json"], capture_output=True, check=False)
    try:
        output = json.loads(result.stdout.decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as error:
        raise ProjectConfigError(
            f"[JH-CFG-SCOPE] jh {' '.join(arguments[:2])} gave no result (exit {result.returncode}): "
            f"{result.stderr.decode('utf-8', 'replace').strip()}"
        ) from error
    return result.returncode, output


def main(argv: Sequence[str] | None = None) -> int:
    arguments = sys.argv[1:] if argv is None else list(argv)
    return subprocess.run(
        [jh_executable(), "config", *arguments, "--root", str(REPOSITORY_ROOT)],
        check=False,
    ).returncode


if __name__ == "__main__":
    raise SystemExit(main())
