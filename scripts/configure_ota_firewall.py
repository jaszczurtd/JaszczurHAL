#!/usr/bin/env python3
"""Compatibility launcher for jh ota firewall."""

import argparse
import sys
from typing import Sequence

DEFAULT_PORT = 8266


def parse_args(argv: Sequence[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=(
            "Configure persistent LAN-scoped firewall rules for the "
            "JaszczurHAL OTA TCP callback and UDP discovery replies. "
            "Windows keeps the TCP callback rule only."
        )
    )
    parser.add_argument("--port", type=int, default=DEFAULT_PORT)
    parser.add_argument("--interface", default="")
    parser.add_argument("--network", default="")
    parser.add_argument(
        "--yes",
        action="store_true",
        help="Apply the detected rules without the confirmation prompt.",
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="Check for the persistent rules without changing the firewall.",
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="Print the scoped rules plan without changing the firewall.",
    )
    args = parser.parse_args(argv)
    if not 1 <= args.port <= 65535:
        parser.error("--port must be in range 1..65535")
    if args.yes and (not args.interface or not args.network):
        parser.error("--yes requires explicit --interface and --network")
    if args.check and args.dry_run:
        parser.error("--check and --dry-run are mutually exclusive")
    return args


def main(argv: Sequence[str]) -> int:
    from project_config import run_jh_utility

    options = parse_args(argv)
    command = ["ota", "firewall", "--port", str(options.port)]
    for key in ("interface", "network"):
        value = getattr(options, key)
        if value:
            command.append(f"--{key}={value}")
    for key in ("yes", "check", "dry_run"):
        if getattr(options, key):
            command.append("--" + key.replace("_", "-"))
    return run_jh_utility(command)


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
