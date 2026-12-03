#!/usr/bin/env python3
"""Exercise native RP OTA trial, confirmation, and automatic rollback."""

from __future__ import annotations

import argparse
import ast
import importlib.util
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time


ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import fixture_hardware  # noqa: E402
import project_config  # noqa: E402
from vscode.runtime.serial_io import (  # noqa: E402
    open_serial_port,
    read_line,
    serial_error_types,
)

ARTIFACT_SCRIPT_PATH = ROOT / "scripts" / "rp_ota_artifacts.py"
HAL_OK = 1
HAL_ENOENT = -6
BOOT_STABLE = 0
BOOT_TRIAL = 2
LOCAL_SECRETS = Path(__file__).with_name("ota_test_secrets.h")
FIXTURE_DIR = Path(__file__).resolve().parent
BUILD_DIR = ROOT / ".build" / "hardware" / "rp_ota"
PASSWORD_ENV = "JH_OTA_HARDWARE_PASSWORD"

STATUS_PATTERN = re.compile(rb"^JHOTA-HW1 (.+)\n$")
CONFIRM_PATTERN = re.compile(rb"^JHOTA-CONFIRM status=(-?\d+)\n$")


def load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


SERIAL_ERRORS = serial_error_types()


def open_port(path: str):
    port = open_serial_port(path)
    port.dtr = True
    time.sleep(0.1)
    return port


def command(path: str, value: bytes, timeout_s: float) -> bytes:
    with open_port(path) as port:
        port.reset_input_buffer()
        port.write(value)
        port.flush()
        return read_line(port, time.monotonic() + timeout_s)


def parse_status(line: bytes) -> dict[str, int | str]:
    match = STATUS_PATTERN.fullmatch(line)
    if match is None:
        raise RuntimeError(f"invalid status response: {line!r}")
    result: dict[str, int | str] = {}
    for field in match.group(1).decode("ascii").split():
        key, value = field.split("=", 1)
        if key in {
            "target",
            "board",
            "runtime",
            "ipv4",
            "program_version",
            "staging_version",
        }:
            result[key] = value
        else:
            result[key] = int(value)
    return result


def query_status(path: str, timeout_s: float) -> dict[str, int | str]:
    return parse_status(command(path, b"S", timeout_s))


def wait_for_status(path: str, timeout_s: float, predicate) -> dict[str, int | str]:
    deadline = time.monotonic() + timeout_s
    last_error: Exception | None = None
    last_status: dict[str, int | str] | None = None
    while time.monotonic() < deadline:
        try:
            last_status = query_status(path, min(3.0, timeout_s))
            if predicate(last_status):
                return last_status
        except (
            OSError,
            RuntimeError,
            TimeoutError,
            *SERIAL_ERRORS,
        ) as exc:
            last_error = exc
        time.sleep(0.25)
    raise TimeoutError(
        f"device did not reach expected state; last={last_status}, error={last_error}"
    )


def confirm(path: str, timeout_s: float) -> None:
    line = command(path, b"C", timeout_s)
    match = CONFIRM_PATTERN.fullmatch(line)
    if match is None or int(match.group(1)) != HAL_OK:
        raise RuntimeError(f"trial confirmation failed: {line!r}")


def reboot(path: str) -> None:
    try:
        with open_port(path) as port:
            port.write(b"R")
            port.flush()
    except SERIAL_ERRORS:
        pass


def jh_ota(arguments: list[str], password: str | None = None):
    """Exit code and JSON result of `jh ota`, the client VS Code uses."""
    environment = dict(os.environ)
    if password is not None:
        environment[PASSWORD_ENV] = password
        arguments = [*arguments, "--password-env", PASSWORD_ENV]
    result = subprocess.run(
        [project_config.jh_executable(), "ota", *arguments, "--json"],
        env=environment,
        capture_output=True,
        check=False,
    )
    try:
        return result.returncode, json.loads(result.stdout)
    except ValueError as error:
        raise RuntimeError(
            f"jh ota {arguments[0]} gave no result (exit {result.returncode}): "
            f"{result.stderr.decode('utf-8', 'replace').strip()}"
        ) from error


def upload(
    device: dict, image: Path, target: str, password: str, signed: Path | None = None
) -> tuple[int, dict]:
    """Sign @p image with @p password and upload it to the discovered device;
    the signed container is kept in @p signed when given."""
    command = [
        "upload", "--file", str(image), "--target", target,
        "--host", device["address"], "--port", str(device["port"]),
        "--slot-size", str(device["slotSize"]),
    ]
    if signed is not None:
        command += ["--output", str(signed)]
    return jh_ota(command, password)


def wait_for_device(
    target: str,
    hostname: str,
    port: int,
    broadcast: str | None,
    timeout_s: float,
):
    deadline = time.monotonic() + timeout_s
    last_matches = []
    command = [
        "discover", "--port", str(port),
        "--timeout-ms", str(int(min(1.0, timeout_s) * 1000)),
    ]
    if broadcast:
        command += ["--host", broadcast]
    while time.monotonic() < deadline:
        status, result = jh_ota(command)
        if status != 0:
            raise RuntimeError(f"OTA discovery failed: {result.get('message')}")
        devices = result["devices"]
        last_matches = [
            device
            for device in devices
            if device["target"] == target and device["hostname"] == hostname
        ]
        if len(last_matches) == 1:
            return last_matches[0]
        time.sleep(0.25)
    raise RuntimeError(
        f"expected one {target}/{hostname} OTA device, found {last_matches}"
    )


def state_identity(status: dict[str, int | str]) -> dict[str, int | str]:
    return {
        key: status[key]
        for key in (
            "state",
            "mode",
            "attempts",
            "max",
            "program_generation",
            "staging_generation",
            "program_version",
            "staging_version",
            "kv_count",
        )
    }


def gspi_clock(status: dict[str, int | str]) -> dict[str, int | str]:
    return {
        "clkSysHz": status["clk_sys"],
        "targetHz": status["gspi_target"],
        "actualHz": status["gspi_actual"],
        "dividerInt": status["gspi_div_int"],
        "dividerFrac8": status["gspi_div_frac8"],
        "program": status["gspi_program"],
    }


def validate_storage(status: dict[str, int | str], allow_format: bool) -> None:
    if (
        status["kv_status"] != HAL_OK
        or int(status["kv_count"]) < 1
        or status["littlefs"] != HAL_OK
        or status["storage_total"] != 65536
        or status["littlefs_format"] not in (0, 1)
    ):
        raise RuntimeError(f"persistent storage coexistence failed: {status}")
    if not allow_format and status["littlefs_format"] != 0:
        raise RuntimeError(f"LittleFS was reformatted after reboot: {status}")


def ota_password(env_name: str) -> str:
    value = os.environ.get(env_name)
    if value:
        return value
    if LOCAL_SECRETS.is_file():
        match = re.search(
            r'^#define\s+JH_OTA_TEST_PASSWORD\s+(".+")\s*$',
            LOCAL_SECRETS.read_text(encoding="utf-8"),
            re.MULTILINE,
        )
        if match is not None:
            parsed = ast.literal_eval(match.group(1))
            if isinstance(parsed, str) and parsed:
                return parsed
    raise RuntimeError(
        f"OTA password is absent from {env_name} and {LOCAL_SECRETS}"
    )


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", required=True)
    parser.add_argument(
        "--assembly",
        choices=sorted(fixture_hardware.assemblies(FIXTURE_DIR)),
        required=True,
        help="assembly of the uploaded image (device_tree.json)",
    )
    parser.add_argument(
        "--runtime", choices=("baremetal", "freertos"), required=True
    )
    parser.add_argument(
        "--artifact-dir",
        type=Path,
        help="build output of the image (default: that of --assembly and --runtime)",
    )
    parser.add_argument("--password-env", default="JH_OTA_TEST_PASSWORD")
    parser.add_argument("--ota-port", type=int, default=8266)
    parser.add_argument(
        "--broadcast",
        help="discovery destination (default: the broadcast address of each interface)",
    )
    parser.add_argument("--timeout", type=float, default=60.0)
    parser.add_argument(
        "--status-only",
        action="store_true",
        help="validate fixture identity and gSPI telemetry without performing OTA",
    )
    parser.add_argument("--expected-gspi-hz", type=int, default=31_250_000)
    parser.add_argument(
        "--expected-gspi-program", type=int, choices=(0, 1), default=0
    )
    args = parser.parse_args()
    args.target = fixture_hardware.assemblies(FIXTURE_DIR)[args.assembly]["target"]
    if args.artifact_dir is None:
        # Each assembly and variant builds into its own directory.
        args.artifact_dir = BUILD_DIR / args.target / args.assembly
        if args.runtime == "freertos":
            args.artifact_dir = args.artifact_dir / "variants" / "FREERTOS"

    expected_hostname = (
        "jh-ota-rp2040" if args.target == "rp2040" else "jh-ota-rp2350-arm"
    )
    ready = wait_for_status(
        args.port,
        args.timeout,
        lambda status: status["config"] == 1
        and status["wifi"] == 1
        and status["ota"] == 1,
    )
    if (
        ready["target"] != args.target
        or ready["board"] != args.assembly
        or ready["runtime"] != args.runtime
    ):
        raise RuntimeError(f"unexpected fixture identity: {ready}")
    validate_storage(ready, allow_format=True)
    if (
        ready["gspi_status"] != HAL_OK
        or ready["gspi_target"] != args.expected_gspi_hz
        or ready["gspi_actual"] > ready["gspi_target"]
        or ready["gspi_actual"] < ready["gspi_target"] * 99 // 100
        or ready["gspi_program"] != args.expected_gspi_program
    ):
        raise RuntimeError(f"unexpected automatic gSPI clock: {ready}")
    if args.status_only:
        print(
            json.dumps(
                {
                    "port": args.port,
                    "target": args.target,
                    "assembly": args.assembly,
                    "runtime": args.runtime,
                    "ipv4": ready["ipv4"],
                    "gspiClock": gspi_clock(ready),
                    "storage": {
                        "kvBootCount": ready["kv_count"],
                        "littlefsBytes": ready["storage_total"],
                        "startupFormat": ready["littlefs_format"],
                    },
                    "status": "pass",
                },
                indent=2,
            )
        )
        return 0

    password = ota_password(args.password_env)
    artifacts = load_module("rp_ota_artifacts", ARTIFACT_SCRIPT_PATH)
    binary = args.artifact_dir / "firmware.bin"
    template = args.artifact_dir / "firmware.ota"
    if not binary.is_file() or not template.is_file():
        raise FileNotFoundError(
            f"missing OTA build artifacts in {args.artifact_dir}"
        )

    template_bytes = template.read_bytes()
    program_offset = int.from_bytes(template_bytes[16:20], "little")
    if ready["state"] == HAL_OK and ready["mode"] == BOOT_TRIAL:
        confirm(args.port, args.timeout)
        ready = wait_for_status(
            args.port,
            args.timeout,
            lambda status: status["state"] == HAL_OK
            and status["mode"] == BOOT_STABLE,
        )
    elif ready["state"] not in (HAL_OK, HAL_ENOENT):
        raise RuntimeError(f"fixture starts from an invalid OTA state: {ready}")

    generation_a = max(
        1001,
        int(ready["program_generation"]) + 1,
        int(ready["staging_generation"]) + 1,
    )
    generation_b = generation_a + 1
    image_a = args.artifact_dir / "hardware-A.ota"
    image_b = args.artifact_dir / "hardware-B.ota"
    signed_a = args.artifact_dir / "hardware-A.signed.ota"
    signed_b = args.artifact_dir / "hardware-B.signed.ota"
    artifacts.package_ota(
        binary, image_a, args.target, program_offset, generation_a, "hw-A"
    )
    artifacts.package_ota(
        binary, image_b, args.target, program_offset, generation_b, "hw-B"
    )
    device = wait_for_device(
        args.target,
        expected_hostname,
        args.ota_port,
        args.broadcast,
        args.timeout,
    )
    before_wrong_password = state_identity(ready)
    status, result = upload(device, image_a, args.target, f"wrong-{password}")
    wrong_password_rejected = status != 0 and result.get("status") == "HAL_EAUTH"
    if not wrong_password_rejected:
        raise RuntimeError(f"device did not refuse a wrong OTA password: {result}")
    after_wrong_password = query_status(args.port, args.timeout)
    if state_identity(after_wrong_password) != before_wrong_password:
        raise RuntimeError(
            "wrong-password attempt changed OTA state: "
            f"before={before_wrong_password}, after={after_wrong_password}"
        )

    device = wait_for_device(
        args.target,
        expected_hostname,
        args.ota_port,
        args.broadcast,
        args.timeout,
    )
    status, result = upload(device, image_a, args.target, password, signed_a)
    if status != 0:
        raise RuntimeError(f"upload of image A failed: {result}")
    trial_a = wait_for_status(
        args.port,
        args.timeout,
        lambda status: status["state"] == HAL_OK
        and status["mode"] == BOOT_TRIAL
        and status["program_generation"] == generation_a
        and status["program_version"] == "hw-A",
    )
    validate_storage(trial_a, allow_format=False)
    confirm(args.port, args.timeout)
    stable_a = wait_for_status(
        args.port,
        args.timeout,
        lambda status: status["mode"] == BOOT_STABLE
        and status["program_generation"] == generation_a
        and status["program_version"] == "hw-A",
    )
    validate_storage(stable_a, allow_format=False)

    device = wait_for_device(
        args.target,
        expected_hostname,
        args.ota_port,
        args.broadcast,
        args.timeout,
    )
    status, result = upload(device, image_b, args.target, password, signed_b)
    if status != 0:
        raise RuntimeError(f"upload of image B failed: {result}")
    trial_b = wait_for_status(
        args.port,
        args.timeout,
        lambda status: status["state"] == HAL_OK
        and status["mode"] == BOOT_TRIAL
        and status["program_generation"] == generation_b
        and status["program_version"] == "hw-B",
    )
    validate_storage(trial_b, allow_format=False)

    # During a trial the staging slot holds the rollback copy, so the device
    # must refuse a new image and keep its state.
    device = wait_for_device(
        args.target,
        expected_hostname,
        args.ota_port,
        args.broadcast,
        args.timeout,
    )
    status, trial_upload = upload(device, image_a, args.target, password)
    trial_upload_rejected = status != 0
    if not trial_upload_rejected:
        raise RuntimeError("device accepted an OTA upload during a trial boot")
    after_trial_upload = query_status(args.port, args.timeout)
    if state_identity(after_trial_upload) != state_identity(trial_b):
        raise RuntimeError(
            "upload attempt during a trial changed OTA state: "
            f"before={state_identity(trial_b)}, "
            f"after={state_identity(after_trial_upload)}"
        )

    rollback_boots = []
    for _ in range(int(trial_b["max"]) + 2):
        reboot(args.port)
        status = wait_for_status(
            args.port,
            args.timeout,
            lambda value: value["state"] == HAL_OK,
        )
        validate_storage(status, allow_format=False)
        rollback_boots.append(state_identity(status))
        if status["mode"] == BOOT_STABLE:
            break
    rolled_back = rollback_boots[-1]
    if (
        rolled_back["mode"] != BOOT_STABLE
        or rolled_back["program_generation"] != generation_a
        or rolled_back["program_version"] != "hw-A"
        or rolled_back["staging_generation"] != generation_b
        or rolled_back["staging_version"] != "hw-B"
        or int(rolled_back["kv_count"]) <= int(ready["kv_count"])
    ):
        raise RuntimeError(f"automatic rollback failed: {rolled_back}")

    recovered_device = wait_for_device(
        args.target,
        expected_hostname,
        args.ota_port,
        args.broadcast,
        args.timeout,
    )
    print(
        json.dumps(
            {
                "port": args.port,
                "target": args.target,
                "assembly": args.assembly,
                "runtime": args.runtime,
                "gspiClock": gspi_clock(ready),
                "device": recovered_device,
                "wrongPassword": {
                    "rejected": wrong_password_rejected,
                    "stateUnchanged": True,
                },
                "trialUpload": {
                    "status": trial_upload.get("status"),
                    "stateUnchanged": True,
                },
                "trialA": state_identity(trial_a),
                "stableA": state_identity(stable_a),
                "trialB": state_identity(trial_b),
                "rollbackBoots": rollback_boots,
                "status": "pass",
            },
            indent=2,
        )
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
