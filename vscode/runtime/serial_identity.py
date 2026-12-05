"""USB identity configuration passed to the native serial monitor."""

from __future__ import annotations

from dataclasses import dataclass
from typing import Any


IDENTITY_MISSING_METADATA = "missing-metadata"


def normalize_identity_text(value: str) -> str:
    """Normalize descriptor text without depending on host separators."""

    return "".join(character.lower() for character in value if character.isalnum())


def _optional_text(value: Any) -> str:
    return str(value).strip() if value is not None else ""


def _optional_usb_id(value: Any, field_name: str) -> int | None:
    if isinstance(value, int):
        if 0 <= value <= 0xFFFF:
            return value
        raise ValueError(f"{field_name} must be in range 0..65535")
    if not isinstance(value, str) or not value.strip():
        return None
    text = value.strip().lower()
    try:
        base = 16 if (
            text.startswith("0x")
            or len(text) == 4
            or any(ch in "abcdef" for ch in text)
        ) else 10
        parsed = int(text, base)
    except ValueError as exc:
        raise ValueError(
            f"{field_name} must be an integer or a USB hexadecimal identifier"
        ) from exc
    if not 0 <= parsed <= 0xFFFF:
        raise ValueError(f"{field_name} must be in range 0..65535")
    return parsed


@dataclass(frozen=True)
class SerialIdentityExpectation:
    manufacturer: str = ""
    product: str = ""
    serial_number: str = ""
    interface: str = ""
    location: str = ""
    by_id_hint: str = ""
    vid: int | None = None
    pid: int | None = None

    @classmethod
    def from_config(cls, identity: dict[str, Any] | None) -> "SerialIdentityExpectation":
        value = identity if isinstance(identity, dict) else {}
        return cls(
            manufacturer=_optional_text(value.get("usbManufacturer")),
            product=_optional_text(value.get("usbProduct")),
            serial_number=_optional_text(value.get("usbSerialNumber")),
            interface=_optional_text(value.get("usbInterface")),
            location=_optional_text(value.get("usbLocation")),
            by_id_hint=_optional_text(value.get("byIdHint")),
            vid=_optional_usb_id(value.get("usbVid"), "usbVid"),
            pid=_optional_usb_id(value.get("usbPid"), "usbPid"),
        )

    def as_dict(self) -> dict[str, Any]:
        return {
            "usbManufacturer": self.manufacturer,
            "usbProduct": self.product,
            "usbSerialNumber": self.serial_number,
            "usbInterface": self.interface,
            "usbLocation": self.location,
            "byIdHint": self.by_id_hint,
            "usbVid": self.vid,
            "usbPid": self.pid,
        }
