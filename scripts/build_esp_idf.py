#!/usr/bin/env python3
"""Forward flash requests from jhbase 65116e1 until HAL pins its successor."""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import subprocess
import sys


def main() -> int:
    checkout = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("flash",))
    parser.add_argument("--repo-root", type=Path, default=checkout)
    parser.add_argument("--project", required=True)
    parser.add_argument("--port", required=True)
    for option in ("idf-dir", "target", "board", "assembly", "name", "output", "variant", "project-config"):
        parser.add_argument("--" + option)
    for option in ("source", "include-dir", "link-library", "define"):
        parser.add_argument("--" + option, action="append")
    parser.add_argument("--all-features", action="store_true")
    options = vars(parser.parse_args())
    root = options.pop("repo_root")
    action = options.pop("action")
    try:
        launcher = checkout / "scripts" / "jh"
        if os.name == "nt":
            command = ["powershell.exe", "-NoProfile", "-File", str(launcher.with_suffix(".ps1"))]
        else:
            command = [str(launcher)]
        command.extend(["esp", action, "--root", str(root.expanduser().resolve())])
        for name, value in options.items():
            flag = "--" + name.replace("_", "-")
            if value is True:
                command.append(flag)
            elif value:
                for entry in value if isinstance(value, list) else (value,):
                    command.append(f"{flag}={entry}")
        if os.name == "posix":
            os.execv(command[0], command)
        return subprocess.call(command)
    except OSError as error:
        print(f"error: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
