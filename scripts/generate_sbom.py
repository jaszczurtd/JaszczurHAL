#!/usr/bin/env python3
"""Generate a deterministic CycloneDX SBOM from reviewed source inventories.

Compatibility command for `jh sbom`, which owns the generator and its
inventory validation.
"""

from __future__ import annotations

import argparse
import pathlib
import subprocess


REPO_ROOT = pathlib.Path(__file__).resolve().parents[1]
DEFAULT_INVENTORY = REPO_ROOT / "security" / "third_party.json"
DEFAULT_ESP_IDF_TOOLS = REPO_ROOT / "security" / "esp_idf_tools.json"
DEFAULT_OUTPUT = REPO_ROOT / "security" / "sbom.cdx.json"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--inventory", type=pathlib.Path, default=DEFAULT_INVENTORY)
    parser.add_argument(
        "--esp-idf-tools",
        type=pathlib.Path,
        default=DEFAULT_ESP_IDF_TOOLS,
    )
    parser.add_argument("--output", type=pathlib.Path, default=DEFAULT_OUTPUT)
    parser.add_argument(
        "--check",
        action="store_true",
        help="verify that the output is current without changing it",
    )
    args = parser.parse_args()

    from sync_generated import JH_LAUNCHER

    command = [*JH_LAUNCHER, "sbom", "--root", str(REPO_ROOT),
               "--inventory", str(args.inventory), "--esp-idf-tools", str(args.esp_idf_tools),
               "--output", str(args.output)]
    if args.check:
        command.append("--check")
    return subprocess.run(command, check=False).returncode


if __name__ == "__main__":
    raise SystemExit(main())
