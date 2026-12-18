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
    "rp_flash_transaction/verify_flash_transaction.py",
    "rp_freertos_smp/verify_freertos_smp.py",
    "rp_kv_power_loss/verify_kv_power_loss.py",
    "rp_ota/verify_ota.py",
    "rp_storage/verify_storage.py",
    "rp_usb_multicore/verify_usb_multicore.py",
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


def valid_phase2_report() -> dict[str, int | str]:
    return {
        "sequence": 7,
        "target": "esp32s3",
        "board": "waveshare-esp32-s3-zero",
        "core0": 0,
        "core1": 1,
        "task1": 12,
        "system": 1,
        "sync": 1,
        "gpio": 1,
        "irq": 2,
        "irq_isr": 1,
        "gpio_ctx": 1,
        "ctx_a_hits": 2,
        "ctx_a_pin": 13,
        "ctx_b_hits": 1,
        "ctx_b_pin": 14,
        "ctx_plain": 1,
        "adc": 1,
        "adc_low": 120,
        "adc_high": 3900,
        "uart": 1,
        "i2c": 1,
        "i2c_found": 0,
        "spi": 1,
        "timer": 1,
        "timer_count": 3,
        "timer_isr": 1,
        "serial_rx": 1,
        "stack_guard": 1,
        "heap": 185000,
        "temp_centi": 3175,
        "status": "PASS",
    }


def check_esp32s3_phase2() -> None:
    fixture = HARDWARE / "esp32s3_phase2"
    verifier = load_module("jh_esp32s3_phase2_verifier", fixture / "verify_phase2.py")
    report = valid_phase2_report()
    payload = " ".join(f"{key}={value}" for key, value in report.items())
    parsed = verifier.parse_report(
        f"I (123) stdout: {verifier.REPORT_PREFIX}{payload}\r\n".encode()
    )
    require(parsed == report, "esp32s3_phase2: report parser changed")
    verifier.validate_report(
        parsed,
        verifier.load_expected_contract("esp32s3", "waveshare-esp32-s3-zero"),
    )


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


check_esp32s3_phase2()
check_line_verifiers()
