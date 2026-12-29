#!/usr/bin/env python3
"""VeriKey ESP32-S3 Runtime Hardware Configuration CLI (vk_hw_cfg_v1).

Generates, validates, inspects, flashes, and erases the 64-byte `vk_hw_cfg_v1_t`
block padded with 0xFF to a 4096-byte `hw_cfg` flash partition image at offset
0x460000, matching `firmware/core/include/vk_hw_cfg.h` and
`scripts/hw_cfg_vectors.json`.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass, replace
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib

# Canonical vk_hw_cfg_v1 constants (must match firmware/core/include/vk_hw_cfg.h)
VK_HW_CFG_MAGIC = b"VKHC"
VK_HW_CFG_VERSION_V1 = 1
VK_HW_CFG_STRUCT_SIZE_V1 = 64
VK_HW_CFG_PARTITION_SIZE = 4096
VK_HW_CFG_PARTITION_OFFSET = 0x460000
VK_HW_CFG_PARTITION_LABEL = "hw_cfg"
VK_HW_CFG_PARTITION_SUBTYPE = 0x84
VK_HW_CFG_PIN_NONE = 0xFF

VK_HW_FLAG_OLED_EN = 1 << 0
VK_HW_FLAG_NAV_EN = 1 << 1
VK_HW_FLAG_BATTERY_EN = 1 << 2
VK_HW_FLAG_LED_EN = 1 << 3
VK_HW_FLAG_LED_ACTIVE_LOW = 1 << 4
VK_HW_FLAG_KNOWN_MASK = (
    VK_HW_FLAG_OLED_EN
    | VK_HW_FLAG_NAV_EN
    | VK_HW_FLAG_BATTERY_EN
    | VK_HW_FLAG_LED_EN
    | VK_HW_FLAG_LED_ACTIVE_LOW
)

# Canonical error codes matching vk_hw_cfg_err_t
VK_HW_CFG_OK = "VK_HW_CFG_OK"
VK_HW_CFG_ERR_NULL = "VK_HW_CFG_ERR_NULL"
VK_HW_CFG_ERR_MAGIC = "VK_HW_CFG_ERR_MAGIC"
VK_HW_CFG_ERR_VERSION = "VK_HW_CFG_ERR_VERSION"
VK_HW_CFG_ERR_SIZE = "VK_HW_CFG_ERR_SIZE"
VK_HW_CFG_ERR_CRC = "VK_HW_CFG_ERR_CRC"
VK_HW_CFG_ERR_UNKNOWN_FLAGS = "VK_HW_CFG_ERR_UNKNOWN_FLAGS"
VK_HW_CFG_ERR_NAV_WITHOUT_OLED = "VK_HW_CFG_ERR_NAV_WITHOUT_OLED"
VK_HW_CFG_ERR_OLED_PARAMS = "VK_HW_CFG_ERR_OLED_PARAMS"
VK_HW_CFG_ERR_FORBIDDEN_PIN = "VK_HW_CFG_ERR_FORBIDDEN_PIN"
VK_HW_CFG_ERR_PIN_ROLE = "VK_HW_CFG_ERR_PIN_ROLE"
VK_HW_CFG_ERR_PIN_CONFLICT = "VK_HW_CFG_ERR_PIN_CONFLICT"

# ESP32-S3 forbidden GPIOs:
#   3: JTAG strapping
#   19, 20: Native USB D-/D+
#   26..37: SPI flash / Octal PSRAM
#   45, 46: VDD_SPI / ROM boot strapping
FORBIDDEN_ESP32S3_PINS: frozenset[int] = frozenset(
    {3, 19, 20, *range(26, 38), 45, 46}
)
ESP32S3_MAX_GPIO = 48
UART0_CONSOLE_PINS: frozenset[int] = frozenset({43, 44})

BODY_STRUCT = struct.Struct("<4sHHI12B36s")
FULL_STRUCT = struct.Struct("<4sHHI12B36sI")


class HwCfgValidationError(ValueError):
    """Raised when a hardware config fails binary or ESP32-S3 validation."""

    def __init__(self, code: str, message: str) -> None:
        super().__init__(f"{code}: {message}")
        self.code = code
        self.detail = message


@dataclass(frozen=True)
class HwCfg:
    """In-memory representation of vk_hw_cfg_v1_t."""

    oled_enabled: bool = False
    nav_enabled: bool = False
    battery_enabled: bool = False
    led_enabled: bool = False
    led_active_low: bool = False
    oled_height: int = 32
    oled_x_offset: int = 0
    oled_i2c_addr: int = 0x3C
    pin_oled_sda: int = VK_HW_CFG_PIN_NONE
    pin_oled_scl: int = VK_HW_CFG_PIN_NONE
    pin_btn_ok: int = 0
    pin_btn_up: int = VK_HW_CFG_PIN_NONE
    pin_btn_down: int = VK_HW_CFG_PIN_NONE
    pin_btn_back: int = VK_HW_CFG_PIN_NONE
    pin_vbat_adc: int = VK_HW_CFG_PIN_NONE
    pin_vbus_sense: int = VK_HW_CFG_PIN_NONE
    pin_status_led: int = VK_HW_CFG_PIN_NONE

    @property
    def flags(self) -> int:
        return (
            (VK_HW_FLAG_OLED_EN if self.oled_enabled else 0)
            | (VK_HW_FLAG_NAV_EN if self.nav_enabled else 0)
            | (VK_HW_FLAG_BATTERY_EN if self.battery_enabled else 0)
            | (VK_HW_FLAG_LED_EN if self.led_enabled else 0)
            | (VK_HW_FLAG_LED_ACTIVE_LOW if self.led_active_low else 0)
        )

    def to_dict(self) -> dict[str, bool | int]:
        return {
            "oled_enabled": bool(self.oled_enabled),
            "nav_enabled": bool(self.nav_enabled),
            "battery_enabled": bool(self.battery_enabled),
            "led_enabled": bool(self.led_enabled),
            "led_active_low": bool(self.led_active_low),
            "oled_height": int(self.oled_height),
            "oled_x_offset": int(self.oled_x_offset),
            "oled_i2c_addr": int(self.oled_i2c_addr),
            "pin_oled_sda": int(self.pin_oled_sda),
            "pin_oled_scl": int(self.pin_oled_scl),
            "pin_btn_ok": int(self.pin_btn_ok),
            "pin_btn_up": int(self.pin_btn_up),
            "pin_btn_down": int(self.pin_btn_down),
            "pin_btn_back": int(self.pin_btn_back),
            "pin_vbat_adc": int(self.pin_vbat_adc),
            "pin_vbus_sense": int(self.pin_vbus_sense),
            "pin_status_led": int(self.pin_status_led),
        }

    @classmethod
    def from_dict(cls, data: dict[str, object]) -> HwCfg:
        return cls(
            oled_enabled=bool(data["oled_enabled"]),
            nav_enabled=bool(data["nav_enabled"]),
            battery_enabled=bool(data["battery_enabled"]),
            led_enabled=bool(data["led_enabled"]),
            led_active_low=bool(data["led_active_low"]),
            oled_height=_require_int(data["oled_height"], "oled_height"),
            oled_x_offset=_require_int(data["oled_x_offset"], "oled_x_offset"),
            oled_i2c_addr=_require_int(data["oled_i2c_addr"], "oled_i2c_addr"),
            pin_oled_sda=_require_int(data["pin_oled_sda"], "pin_oled_sda"),
            pin_oled_scl=_require_int(data["pin_oled_scl"], "pin_oled_scl"),
            pin_btn_ok=_require_int(data["pin_btn_ok"], "pin_btn_ok"),
            pin_btn_up=_require_int(data["pin_btn_up"], "pin_btn_up"),
            pin_btn_down=_require_int(data["pin_btn_down"], "pin_btn_down"),
            pin_btn_back=_require_int(data["pin_btn_back"], "pin_btn_back"),
            pin_vbat_adc=_require_int(data["pin_vbat_adc"], "pin_vbat_adc"),
            pin_vbus_sense=_require_int(data["pin_vbus_sense"], "pin_vbus_sense"),
            pin_status_led=_require_int(data["pin_status_led"], "pin_status_led"),
        )


@dataclass(frozen=True)
class DecodedHwCfg:
    """Decoded and validated vk_hw_cfg_v1_t payload plus binary metadata."""

    cfg: HwCfg
    crc32: int
    flags: int
    raw64: bytes
    file_size: int
    padding_clean: bool
    warnings: tuple[str, ...]


PRESETS: dict[str, HwCfg] = {
    "bare-devkit": HwCfg(
        oled_enabled=False,
        nav_enabled=False,
        battery_enabled=False,
        led_enabled=False,
        led_active_low=False,
        oled_height=32,
        oled_x_offset=0,
        oled_i2c_addr=0x3C,
        pin_oled_sda=VK_HW_CFG_PIN_NONE,
        pin_oled_scl=VK_HW_CFG_PIN_NONE,
        pin_btn_ok=0,
        pin_btn_up=VK_HW_CFG_PIN_NONE,
        pin_btn_down=VK_HW_CFG_PIN_NONE,
        pin_btn_back=VK_HW_CFG_PIN_NONE,
        pin_vbat_adc=VK_HW_CFG_PIN_NONE,
        pin_vbus_sense=VK_HW_CFG_PIN_NONE,
        pin_status_led=VK_HW_CFG_PIN_NONE,
    ),
    "breadboard-oled64": HwCfg(
        oled_enabled=True,
        nav_enabled=True,
        battery_enabled=False,
        led_enabled=False,
        led_active_low=False,
        oled_height=64,
        oled_x_offset=0,
        oled_i2c_addr=0x3C,
        pin_oled_sda=8,
        pin_oled_scl=9,
        pin_btn_ok=1,
        pin_btn_up=2,
        pin_btn_down=4,
        pin_btn_back=7,
        pin_vbat_adc=VK_HW_CFG_PIN_NONE,
        pin_vbus_sense=VK_HW_CFG_PIN_NONE,
        pin_status_led=VK_HW_CFG_PIN_NONE,
    ),
    "full-lipo-oled32": HwCfg(
        oled_enabled=True,
        nav_enabled=True,
        battery_enabled=True,
        led_enabled=False,
        led_active_low=False,
        oled_height=32,
        oled_x_offset=0,
        oled_i2c_addr=0x3C,
        pin_oled_sda=8,
        pin_oled_scl=9,
        pin_btn_ok=1,
        pin_btn_up=2,
        pin_btn_down=4,
        pin_btn_back=7,
        pin_vbat_adc=5,
        pin_vbus_sense=6,
        pin_status_led=VK_HW_CFG_PIN_NONE,
    ),
    "custom-sh1106-led": HwCfg(
        oled_enabled=True,
        nav_enabled=False,
        battery_enabled=False,
        led_enabled=True,
        led_active_low=True,
        oled_height=64,
        oled_x_offset=2,
        oled_i2c_addr=0x3D,
        pin_oled_sda=17,
        pin_oled_scl=18,
        pin_btn_ok=0,
        pin_btn_up=VK_HW_CFG_PIN_NONE,
        pin_btn_down=VK_HW_CFG_PIN_NONE,
        pin_btn_back=VK_HW_CFG_PIN_NONE,
        pin_vbat_adc=VK_HW_CFG_PIN_NONE,
        pin_vbus_sense=VK_HW_CFG_PIN_NONE,
        pin_status_led=48,
    ),
}


def _require_int(value: object, field_name: str) -> int:
    if not isinstance(value, int) or isinstance(value, bool):
        raise TypeError(f"{field_name} must be an int, got {type(value).__name__}")
    return value


def compute_crc32(data: bytes) -> int:
    """Compute IEEE 802.3 CRC-32 as unsigned 32-bit integer."""
    return zlib.crc32(data) & 0xFFFFFFFF


def is_forbidden_esp32s3_pin(pin: int) -> bool:
    """Return True if pin is forbidden or out of ESP32-S3 range 0..48."""
    return (
        not isinstance(pin, int)
        or isinstance(pin, bool)
        or pin < 0
        or pin > ESP32S3_MAX_GPIO
        or pin in FORBIDDEN_ESP32S3_PINS
    )


def _describe_forbidden_pin(role: str, pin: int) -> str:
    if pin == VK_HW_CFG_PIN_NONE:
        return f"{role} is unassigned (0xFF) while its module is enabled"
    if pin < 0 or pin > ESP32S3_MAX_GPIO:
        return f"{role} GPIO{pin} is outside ESP32-S3 range 0..{ESP32S3_MAX_GPIO}"
    if pin in (19, 20):
        return f"{role} GPIO{pin} is reserved for ESP32-S3 native USB D-/D+"
    if 26 <= pin <= 37:
        return f"{role} GPIO{pin} is reserved for ESP32-S3 SPI flash / PSRAM (26..37)"
    return f"{role} GPIO{pin} is a forbidden ESP32-S3 strapping pin (3, 45, 46)"


def validate_esp32s3(cfg: HwCfg, *, emit_warnings: bool = True) -> list[str]:
    """Validate HwCfg against canonical ESP32-S3 rules in vk_hw_cfg.h.

    Returns a list of non-fatal warning strings (e.g. UART0 GPIO43/GPIO44).
    Raises HwCfgValidationError on any rule violation.
    """
    if cfg is None:
        raise HwCfgValidationError(VK_HW_CFG_ERR_NULL, "cfg is None")

    # 1. NAV_EN requires OLED_EN
    if cfg.nav_enabled and not cfg.oled_enabled:
        raise HwCfgValidationError(
            VK_HW_CFG_ERR_NAV_WITHOUT_OLED,
            "navigation buttons (NAV_EN) require OLED (OLED_EN) to be enabled",
        )

    # 2. OLED parameters when OLED_EN is set
    if cfg.oled_enabled:
        if _is_invalid_int(cfg.oled_height) or cfg.oled_height not in (32, 64):
            raise HwCfgValidationError(
                VK_HW_CFG_ERR_OLED_PARAMS,
                f"oled_height must be 32 or 64 when OLED is enabled (got {cfg.oled_height})",
            )
        if _is_invalid_int(cfg.oled_x_offset) or not (0 <= cfg.oled_x_offset <= 4):
            raise HwCfgValidationError(
                VK_HW_CFG_ERR_OLED_PARAMS,
                f"oled_x_offset must be in 0..4 when OLED is enabled (got {cfg.oled_x_offset})",
            )
        if _is_invalid_int(cfg.oled_i2c_addr) or cfg.oled_i2c_addr not in (0x3C, 0x3D):
            raise HwCfgValidationError(
                VK_HW_CFG_ERR_OLED_PARAMS,
                f"oled_i2c_addr must be 0x3C or 0x3D when OLED is enabled (got {cfg.oled_i2c_addr!r})",
            )

    # Collect enabled pin roles in deterministic order
    enabled_pins: list[tuple[str, int]] = [("pin_btn_ok", cfg.pin_btn_ok)]
    if cfg.oled_enabled:
        enabled_pins.append(("pin_oled_sda", cfg.pin_oled_sda))
        enabled_pins.append(("pin_oled_scl", cfg.pin_oled_scl))
    if cfg.nav_enabled:
        enabled_pins.append(("pin_btn_up", cfg.pin_btn_up))
        enabled_pins.append(("pin_btn_down", cfg.pin_btn_down))
        enabled_pins.append(("pin_btn_back", cfg.pin_btn_back))
    if cfg.battery_enabled:
        enabled_pins.append(("pin_vbat_adc", cfg.pin_vbat_adc))
        enabled_pins.append(("pin_vbus_sense", cfg.pin_vbus_sense))
    if cfg.led_enabled:
        enabled_pins.append(("pin_status_led", cfg.pin_status_led))

    # 3. Missing sentinel (0xFF -> PIN_ROLE) and forbidden pins check across all enabled roles
    for role, pin in enabled_pins:
        if pin == VK_HW_CFG_PIN_NONE:
            raise HwCfgValidationError(
                VK_HW_CFG_ERR_PIN_ROLE,
                f"{role} must be assigned when enabled (0xFF/unassigned not allowed)",
            )
        if is_forbidden_esp32s3_pin(pin):
            raise HwCfgValidationError(
                VK_HW_CFG_ERR_FORBIDDEN_PIN,
                _describe_forbidden_pin(role, pin),
            )

    # 4. Role-specific pin constraints
    if cfg.battery_enabled:
        if not (1 <= cfg.pin_btn_ok <= 21):
            raise HwCfgValidationError(
                VK_HW_CFG_ERR_PIN_ROLE,
                f"pin_btn_ok GPIO{cfg.pin_btn_ok} must be an ESP32-S3 RTC GPIO (1..21) when battery_enabled is set",
            )
    else:
        if not (0 <= cfg.pin_btn_ok <= ESP32S3_MAX_GPIO):
            raise HwCfgValidationError(
                VK_HW_CFG_ERR_PIN_ROLE,
                f"pin_btn_ok GPIO{cfg.pin_btn_ok} must be in 0..{ESP32S3_MAX_GPIO}",
            )

    if cfg.oled_enabled:
        for role, pin in (
            ("pin_oled_sda", cfg.pin_oled_sda),
            ("pin_oled_scl", cfg.pin_oled_scl),
        ):
            if not (1 <= pin <= ESP32S3_MAX_GPIO):
                raise HwCfgValidationError(
                    VK_HW_CFG_ERR_PIN_ROLE,
                    f"{role} GPIO{pin} must be in 1..{ESP32S3_MAX_GPIO} (GPIO0 not allowed)",
                )

    if cfg.nav_enabled:
        for role, pin in (
            ("pin_btn_up", cfg.pin_btn_up),
            ("pin_btn_down", cfg.pin_btn_down),
            ("pin_btn_back", cfg.pin_btn_back),
        ):
            if not (1 <= pin <= ESP32S3_MAX_GPIO):
                raise HwCfgValidationError(
                    VK_HW_CFG_ERR_PIN_ROLE,
                    f"{role} GPIO{pin} must be in 1..{ESP32S3_MAX_GPIO} (GPIO0 not allowed)",
                )

    if cfg.battery_enabled:
        if not (1 <= cfg.pin_vbat_adc <= 10):
            raise HwCfgValidationError(
                VK_HW_CFG_ERR_PIN_ROLE,
                f"pin_vbat_adc GPIO{cfg.pin_vbat_adc} must be in ESP32-S3 ADC1 range 1..10",
            )
        if not (1 <= cfg.pin_vbus_sense <= 21):
            raise HwCfgValidationError(
                VK_HW_CFG_ERR_PIN_ROLE,
                f"pin_vbus_sense GPIO{cfg.pin_vbus_sense} must be in ESP32-S3 RTC range 1..21",
            )

    if cfg.led_enabled:
        if not (1 <= cfg.pin_status_led <= ESP32S3_MAX_GPIO):
            raise HwCfgValidationError(
                VK_HW_CFG_ERR_PIN_ROLE,
                f"pin_status_led GPIO{cfg.pin_status_led} must be in 1..{ESP32S3_MAX_GPIO} (GPIO0 not allowed)",
            )

    # 5. Duplicate pin check among enabled roles
    seen_pins: dict[int, str] = {}
    for role, pin in enabled_pins:
        if pin in seen_pins:
            raise HwCfgValidationError(
                VK_HW_CFG_ERR_PIN_CONFLICT,
                f"duplicate GPIO{pin} assigned to both {seen_pins[pin]} and {role}",
            )
        seen_pins[pin] = role

    # 6. Non-fatal warnings for UART0 TX/RX pins (GPIO43/GPIO44)
    warnings: list[str] = []
    for role, pin in enabled_pins:
        if pin in UART0_CONSOLE_PINS:
            msg = (
                f"Warning: GPIO{pin} ({role}) shares ESP32-S3 UART0 console "
                "(GPIO43=U0TXD, GPIO44=U0RXD)."
            )
            warnings.append(msg)
            if emit_warnings:
                print(msg, file=sys.stderr)

    return warnings


def _is_invalid_int(val: object) -> bool:
    return not isinstance(val, int) or isinstance(val, bool)


def pack_cfg_unchecked(cfg: HwCfg) -> bytes:
    """Pack a 64-byte vk_hw_cfg_v1_t struct with valid CRC-32 without GPIO validation."""
    u8_fields = (
        ("oled_height", cfg.oled_height),
        ("oled_x_offset", cfg.oled_x_offset),
        ("oled_i2c_addr", cfg.oled_i2c_addr),
        ("pin_oled_sda", cfg.pin_oled_sda),
        ("pin_oled_scl", cfg.pin_oled_scl),
        ("pin_btn_ok", cfg.pin_btn_ok),
        ("pin_btn_up", cfg.pin_btn_up),
        ("pin_btn_down", cfg.pin_btn_down),
        ("pin_btn_back", cfg.pin_btn_back),
        ("pin_vbat_adc", cfg.pin_vbat_adc),
        ("pin_vbus_sense", cfg.pin_vbus_sense),
        ("pin_status_led", cfg.pin_status_led),
    )
    for name, val in u8_fields:
        if _is_invalid_int(val) or not (0 <= val <= 0xFF):
            raise HwCfgValidationError(
                VK_HW_CFG_ERR_FORBIDDEN_PIN if name.startswith("pin_") else VK_HW_CFG_ERR_OLED_PARAMS,
                f"{name}={val!r} does not fit in uint8 (0..255)",
            )

    body = BODY_STRUCT.pack(
        VK_HW_CFG_MAGIC,
        VK_HW_CFG_VERSION_V1,
        VK_HW_CFG_STRUCT_SIZE_V1,
        cfg.flags,
        cfg.oled_height,
        cfg.oled_x_offset,
        cfg.oled_i2c_addr,
        cfg.pin_oled_sda,
        cfg.pin_oled_scl,
        cfg.pin_btn_ok,
        cfg.pin_btn_up,
        cfg.pin_btn_down,
        cfg.pin_btn_back,
        cfg.pin_vbat_adc,
        cfg.pin_vbus_sense,
        cfg.pin_status_led,
        b"\x00" * 36,
    )
    crc = compute_crc32(body)
    return body + struct.pack("<I", crc)


def encode_cfg(cfg: HwCfg, *, emit_warnings: bool = True) -> bytes:
    """Validate and encode HwCfg into its canonical 64-byte vk_hw_cfg_v1_t binary."""
    validate_esp32s3(cfg, emit_warnings=emit_warnings)
    return pack_cfg_unchecked(cfg)


def encode_partition(cfg: HwCfg, *, emit_warnings: bool = True) -> bytes:
    """Validate and encode HwCfg into a 4096-byte 0xFF-padded flash partition image."""
    raw64 = encode_cfg(cfg, emit_warnings=emit_warnings)
    return raw64 + (b"\xff" * (VK_HW_CFG_PARTITION_SIZE - VK_HW_CFG_STRUCT_SIZE_V1))


def make_erased_partition() -> bytes:
    """Return 4096 bytes of 0xFF to reset hw_cfg partition to headless fallback."""
    return b"\xff" * VK_HW_CFG_PARTITION_SIZE


def decode_cfg(
    data: bytes,
    *,
    validate: bool = True,
    emit_warnings: bool = True,
) -> DecodedHwCfg:
    """Decode a 64-byte struct or 4096-byte partition blob, verifying header, CRC32, and GPIO rules."""
    if len(data) not in (VK_HW_CFG_STRUCT_SIZE_V1, VK_HW_CFG_PARTITION_SIZE):
        raise HwCfgValidationError(
            VK_HW_CFG_ERR_SIZE,
            f"expected {VK_HW_CFG_STRUCT_SIZE_V1} or {VK_HW_CFG_PARTITION_SIZE} bytes, got {len(data)} bytes",
        )

    raw64 = bytes(data[:VK_HW_CFG_STRUCT_SIZE_V1])
    (
        magic,
        version,
        struct_size,
        flags,
        oled_height,
        oled_x_offset,
        oled_i2c_addr,
        pin_oled_sda,
        pin_oled_scl,
        pin_btn_ok,
        pin_btn_up,
        pin_btn_down,
        pin_btn_back,
        pin_vbat_adc,
        pin_vbus_sense,
        pin_status_led,
        _reserved,
        crc32_le,
    ) = FULL_STRUCT.unpack(raw64)

    if magic != VK_HW_CFG_MAGIC:
        if raw64 == b"\xff" * VK_HW_CFG_STRUCT_SIZE_V1:
            raise HwCfgValidationError(
                VK_HW_CFG_ERR_MAGIC,
                "invalid magic 0xffffffff (partition is erased; expected b'VKHC')",
            )
        raise HwCfgValidationError(
            VK_HW_CFG_ERR_MAGIC,
            f"invalid magic {magic!r} (expected {VK_HW_CFG_MAGIC!r})",
        )

    if version != VK_HW_CFG_VERSION_V1:
        raise HwCfgValidationError(
            VK_HW_CFG_ERR_VERSION,
            f"unsupported version {version} (expected {VK_HW_CFG_VERSION_V1})",
        )

    if struct_size != VK_HW_CFG_STRUCT_SIZE_V1:
        raise HwCfgValidationError(
            VK_HW_CFG_ERR_SIZE,
            f"invalid struct_size {struct_size} (expected {VK_HW_CFG_STRUCT_SIZE_V1})",
        )

    expected_crc = compute_crc32(raw64[:60])
    if crc32_le != expected_crc:
        raise HwCfgValidationError(
            VK_HW_CFG_ERR_CRC,
            f"CRC-32 mismatch: stored 0x{crc32_le:08x}, computed 0x{expected_crc:08x}",
        )

    if (flags & ~VK_HW_FLAG_KNOWN_MASK) != 0:
        raise HwCfgValidationError(
            VK_HW_CFG_ERR_UNKNOWN_FLAGS,
            f"unknown flag bits in 0x{flags:08x} (known mask 0x{VK_HW_FLAG_KNOWN_MASK:08x})",
        )

    cfg = HwCfg(
        oled_enabled=bool(flags & VK_HW_FLAG_OLED_EN),
        nav_enabled=bool(flags & VK_HW_FLAG_NAV_EN),
        battery_enabled=bool(flags & VK_HW_FLAG_BATTERY_EN),
        led_enabled=bool(flags & VK_HW_FLAG_LED_EN),
        led_active_low=bool(flags & VK_HW_FLAG_LED_ACTIVE_LOW),
        oled_height=oled_height,
        oled_x_offset=oled_x_offset,
        oled_i2c_addr=oled_i2c_addr,
        pin_oled_sda=pin_oled_sda,
        pin_oled_scl=pin_oled_scl,
        pin_btn_ok=pin_btn_ok,
        pin_btn_up=pin_btn_up,
        pin_btn_down=pin_btn_down,
        pin_btn_back=pin_btn_back,
        pin_vbat_adc=pin_vbat_adc,
        pin_vbus_sense=pin_vbus_sense,
        pin_status_led=pin_status_led,
    )

    warnings: list[str] = []
    if validate:
        warnings = validate_esp32s3(cfg, emit_warnings=emit_warnings)

    padding_clean = (
        len(data) == VK_HW_CFG_STRUCT_SIZE_V1
        or data[VK_HW_CFG_STRUCT_SIZE_V1:]
        == b"\xff" * (VK_HW_CFG_PARTITION_SIZE - VK_HW_CFG_STRUCT_SIZE_V1)
    )
    return DecodedHwCfg(
        cfg=cfg,
        crc32=crc32_le,
        flags=flags,
        raw64=raw64,
        file_size=len(data),
        padding_clean=padding_clean,
        warnings=tuple(warnings),
    )


def build_esptool_cmd(
    port: str,
    bin_path: str | Path,
    *,
    python_exe: str | None = None,
) -> list[str]:
    """Return canonical esptool invocation writing 4 KB hw_cfg partition at 0x460000."""
    exe = python_exe if python_exe is not None else (sys.executable or "python3")
    return [
        exe,
        "-m",
        "esptool",
        "--chip",
        "esp32s3",
        "-p",
        port,
        "-b",
        "460800",
        "--before",
        "default-reset",
        "--after",
        "hard-reset",
        "write-flash",
        "--flash-mode",
        "dio",
        "--flash-size",
        "16MB",
        "--flash-freq",
        "80m",
        f"0x{VK_HW_CFG_PARTITION_OFFSET:06x}",
        str(bin_path),
    ]


def flash_partition_blob(port: str, blob: bytes) -> int:
    """Write a 4096-byte blob to ESP32-S3 flash offset 0x460000 via esptool."""
    if len(blob) != VK_HW_CFG_PARTITION_SIZE:
        raise ValueError(
            f"partition blob must be {VK_HW_CFG_PARTITION_SIZE} bytes, got {len(blob)}"
        )

    fd, tmp_name = tempfile.mkstemp(prefix="verikey_hw_cfg_", suffix=".bin")
    tmp_path = Path(tmp_name)
    try:
        with os.fdopen(fd, "wb") as f:
            f.write(blob)
        cmd = build_esptool_cmd(port, tmp_path)
        try:
            proc = subprocess.run(cmd, check=False)
        except OSError as exc:
            print(f"Error invoking esptool: {exc}", file=sys.stderr)
            return 1
        return proc.returncode
    finally:
        tmp_path.unlink(missing_ok=True)


def _fmt_pin(pin: int) -> str:
    return "none" if pin == VK_HW_CFG_PIN_NONE else f"GPIO{pin}"


def format_human_summary(decoded: DecodedHwCfg, *, source: str | None = None) -> str:
    """Render human-readable summary of a decoded vk_hw_cfg_v1_t block."""
    cfg = decoded.cfg
    lines = ["VeriKey Hardware Config (vk_hw_cfg_v1)"]
    if source is not None:
        pad_note = (
            ", 0xFF-padded"
            if decoded.file_size == VK_HW_CFG_PARTITION_SIZE and decoded.padding_clean
            else (
                ", non-0xFF trailing bytes"
                if decoded.file_size == VK_HW_CFG_PARTITION_SIZE
                else ""
            )
        )
        lines.append(f"  File:             {source} ({decoded.file_size} bytes{pad_note})")
    lines.append(
        f"  Partition:        {VK_HW_CFG_PARTITION_LABEL} @ 0x{VK_HW_CFG_PARTITION_OFFSET:06x} "
        f"({VK_HW_CFG_PARTITION_SIZE} bytes)"
    )
    lines.append(
        f"  Header:           magic=VKHC version={VK_HW_CFG_VERSION_V1} "
        f"size={VK_HW_CFG_STRUCT_SIZE_V1} flags=0x{decoded.flags:08x}"
    )
    lines.append(f"  CRC-32 (IEEE):    0x{decoded.crc32:08x} (VALID)")
    lines.append("  Validation:       VK_HW_CFG_OK (ESP32-S3 GPIO rules passed)")
    lines.append(f"  BTN_OK:           {_fmt_pin(cfg.pin_btn_ok)}")

    if cfg.oled_enabled:
        ctrl_hint = "SH1106" if cfg.oled_x_offset == 2 else "SSD1306"
        lines.append(
            f"  OLED:             enabled (128x{cfg.oled_height}, "
            f"x_offset={cfg.oled_x_offset} [{ctrl_hint}], "
            f"addr=0x{cfg.oled_i2c_addr:02x}, "
            f"SDA={_fmt_pin(cfg.pin_oled_sda)}, SCL={_fmt_pin(cfg.pin_oled_scl)})"
        )
    else:
        lines.append("  OLED:             disabled")

    if cfg.nav_enabled:
        lines.append(
            f"  Navigation:       enabled (UP={_fmt_pin(cfg.pin_btn_up)}, "
            f"DOWN={_fmt_pin(cfg.pin_btn_down)}, BACK={_fmt_pin(cfg.pin_btn_back)})"
        )
    else:
        lines.append("  Navigation:       disabled")

    if cfg.battery_enabled:
        lines.append(
            f"  Battery/Power:    enabled (VBAT={_fmt_pin(cfg.pin_vbat_adc)}, "
            f"VBUS={_fmt_pin(cfg.pin_vbus_sense)})"
        )
    else:
        lines.append("  Battery/Power:    disabled")

    if cfg.led_enabled:
        polarity = "active-low" if cfg.led_active_low else "active-high"
        lines.append(
            f"  Status LED:       enabled ({_fmt_pin(cfg.pin_status_led)}, {polarity})"
        )
    else:
        lines.append("  Status LED:       disabled")

    return "\n".join(lines)


def format_json_summary(decoded: DecodedHwCfg, *, source: str | None = None) -> str:
    """Render JSON summary of a decoded vk_hw_cfg_v1_t block."""
    payload: dict[str, object] = {
        "valid": True,
        "version": VK_HW_CFG_VERSION_V1,
        "struct_size": VK_HW_CFG_STRUCT_SIZE_V1,
        "file_size": decoded.file_size,
        "partition_offset": f"0x{VK_HW_CFG_PARTITION_OFFSET:06x}",
        "partition_size": VK_HW_CFG_PARTITION_SIZE,
        "padding_clean": decoded.padding_clean,
        "flags": decoded.flags,
        "crc32": f"0x{decoded.crc32:08x}",
        "hex": decoded.raw64.hex(),
        "config": decoded.cfg.to_dict(),
        "warnings": list(decoded.warnings),
    }
    if source is not None:
        payload["file"] = source
    return json.dumps(payload, indent=2)


def _parse_int(raw: str) -> int:
    text = raw.strip()
    try:
        if text.lower().startswith(("0x", "-0x", "+0x")):
            return int(text, 16)
        return int(text, 10)
    except ValueError as exc:
        raise argparse.ArgumentTypeError(f"invalid integer value: {raw!r}") from exc


def build_cfg_from_args(args: argparse.Namespace) -> HwCfg:
    """Start from selected preset and apply CLI flag overrides."""
    preset_name = args.preset if args.preset is not None else "bare-devkit"
    cfg = PRESETS[preset_name]

    if args.oled is not None:
        if args.oled:
            cfg = replace(cfg, oled_enabled=True)
        else:
            cfg = replace(
                cfg,
                oled_enabled=False,
                pin_oled_sda=VK_HW_CFG_PIN_NONE,
                pin_oled_scl=VK_HW_CFG_PIN_NONE,
            )

    if args.oled_height is not None:
        cfg = replace(cfg, oled_height=args.oled_height)
    if args.oled_x_offset is not None:
        cfg = replace(cfg, oled_x_offset=args.oled_x_offset)
    if args.oled_addr is not None:
        cfg = replace(cfg, oled_i2c_addr=args.oled_addr)
    if args.pin_sda is not None:
        cfg = replace(cfg, pin_oled_sda=args.pin_sda)
    if args.pin_scl is not None:
        cfg = replace(cfg, pin_oled_scl=args.pin_scl)

    if args.pin_ok is not None:
        cfg = replace(cfg, pin_btn_ok=args.pin_ok)

    if args.nav is not None:
        if args.nav:
            cfg = replace(cfg, nav_enabled=True)
        else:
            cfg = replace(
                cfg,
                nav_enabled=False,
                pin_btn_up=VK_HW_CFG_PIN_NONE,
                pin_btn_down=VK_HW_CFG_PIN_NONE,
                pin_btn_back=VK_HW_CFG_PIN_NONE,
            )

    if args.pin_up is not None:
        cfg = replace(cfg, pin_btn_up=args.pin_up)
    if args.pin_down is not None:
        cfg = replace(cfg, pin_btn_down=args.pin_down)
    if args.pin_back is not None:
        cfg = replace(cfg, pin_btn_back=args.pin_back)

    if args.battery is not None:
        if args.battery:
            cfg = replace(cfg, battery_enabled=True)
        else:
            cfg = replace(
                cfg,
                battery_enabled=False,
                pin_vbat_adc=VK_HW_CFG_PIN_NONE,
                pin_vbus_sense=VK_HW_CFG_PIN_NONE,
            )

    if args.pin_vbat is not None:
        cfg = replace(cfg, pin_vbat_adc=args.pin_vbat)
    if args.pin_vbus is not None:
        cfg = replace(cfg, pin_vbus_sense=args.pin_vbus)

    if args.led is not None:
        if args.led:
            cfg = replace(cfg, led_enabled=True)
        else:
            cfg = replace(
                cfg,
                led_enabled=False,
                led_active_low=False,
                pin_status_led=VK_HW_CFG_PIN_NONE,
            )

    if args.pin_led is not None:
        cfg = replace(cfg, pin_status_led=args.pin_led)
    if args.led_active_low is not None:
        cfg = replace(cfg, led_active_low=args.led_active_low)

    return cfg


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=(
            "VeriKey ESP32-S3 hardware configurator (vk_hw_cfg_v1, 64B struct / "
            "4096B partition @ 0x460000)"
        )
    )

    parser.add_argument(
        "--preset",
        choices=tuple(PRESETS.keys()),
        default=None,
        help="Base hardware preset (default: bare-devkit)",
    )

    oled_grp = parser.add_mutually_exclusive_group()
    oled_grp.add_argument("--oled", dest="oled", action="store_true", default=None, help="Enable I2C OLED display")
    oled_grp.add_argument("--no-oled", dest="oled", action="store_false", help="Disable I2C OLED display")

    parser.add_argument(
        "--oled-height",
        type=_parse_int,
        choices=(32, 64),
        default=None,
        help="OLED pixel height (32 or 64)",
    )
    parser.add_argument(
        "--oled-x-offset",
        type=_parse_int,
        default=None,
        metavar="N",
        help="OLED column X offset 0..4 (0=SSD1306, 2=SH1106)",
    )
    parser.add_argument(
        "--oled-addr",
        type=_parse_int,
        choices=(0x3C, 0x3D),
        default=None,
        metavar="{0x3c,0x3d}",
        help="OLED 7-bit I2C address (0x3c or 0x3d)",
    )
    parser.add_argument("--pin-sda", type=_parse_int, default=None, metavar="N", help="OLED I2C SDA GPIO (1..48)")
    parser.add_argument("--pin-scl", type=_parse_int, default=None, metavar="N", help="OLED I2C SCL GPIO (1..48)")

    parser.add_argument(
        "--pin-ok",
        type=_parse_int,
        default=None,
        metavar="N",
        help="Mandatory OK/confirm button GPIO (0..48, or RTC 1..21 with --battery)",
    )

    nav_grp = parser.add_mutually_exclusive_group()
    nav_grp.add_argument("--nav", dest="nav", action="store_true", default=None, help="Enable UP/DOWN/BACK navigation buttons")
    nav_grp.add_argument("--no-nav", dest="nav", action="store_false", help="Disable UP/DOWN/BACK navigation buttons")

    parser.add_argument("--pin-up", type=_parse_int, default=None, metavar="N", help="UP button GPIO (1..48)")
    parser.add_argument("--pin-down", type=_parse_int, default=None, metavar="N", help="DOWN button GPIO (1..48)")
    parser.add_argument("--pin-back", type=_parse_int, default=None, metavar="N", help="BACK button GPIO (1..48)")

    bat_grp = parser.add_mutually_exclusive_group()
    bat_grp.add_argument("--battery", dest="battery", action="store_true", default=None, help="Enable LiPo battery ADC + VBUS sense")
    bat_grp.add_argument("--no-battery", dest="battery", action="store_false", help="Disable LiPo battery ADC + VBUS sense")

    parser.add_argument("--pin-vbat", type=_parse_int, default=None, metavar="N", help="VBAT divider ADC1 GPIO (1..10)")
    parser.add_argument("--pin-vbus", type=_parse_int, default=None, metavar="N", help="USB VBUS sense RTC GPIO (1..21)")

    led_grp = parser.add_mutually_exclusive_group()
    led_grp.add_argument("--led", dest="led", action="store_true", default=None, help="Enable status LED")
    led_grp.add_argument("--no-led", dest="led", action="store_false", help="Disable status LED")

    parser.add_argument("--pin-led", type=_parse_int, default=None, metavar="N", help="Status LED GPIO (1..48)")

    pol_grp = parser.add_mutually_exclusive_group()
    pol_grp.add_argument(
        "--led-active-low",
        dest="led_active_low",
        action="store_true",
        default=None,
        help="Drive status LED active-low",
    )
    pol_grp.add_argument(
        "--led-active-high",
        dest="led_active_low",
        action="store_false",
        help="Drive status LED active-high",
    )

    parser.add_argument("--out", metavar="PATH", help="Write validated 4096-byte hw_cfg.bin partition image")
    parser.add_argument("--inspect", metavar="PATH", help="Inspect and validate a 64B or 4096B hw_cfg binary")
    parser.add_argument("--json", action="store_true", help="Output inspection/preview summary as JSON")
    parser.add_argument("--flash", metavar="PORT", help="Flash 4096-byte hw_cfg.bin to 0x460000 via esptool")
    parser.add_argument(
        "--erase-config",
        metavar="PORT",
        help="Write 4096 bytes of 0xFF to 0x460000 to reset to headless fallback",
    )

    return parser


def _has_config_overrides(args: argparse.Namespace) -> bool:
    override_attrs = (
        "preset",
        "oled",
        "oled_height",
        "oled_x_offset",
        "oled_addr",
        "pin_sda",
        "pin_scl",
        "pin_ok",
        "nav",
        "pin_up",
        "pin_down",
        "pin_back",
        "battery",
        "pin_vbat",
        "pin_vbus",
        "led",
        "pin_led",
        "led_active_low",
    )
    return any(getattr(args, attr) is not None for attr in override_attrs)


def main(argv: list[str] | None = None) -> int:
    parser = build_arg_parser()
    args = parser.parse_args(argv)

    # Check mutually incompatible action flags
    if args.inspect is not None:
        if args.out or args.flash or args.erase_config:
            print(
                "Error: --inspect cannot be combined with --out, --flash, or --erase-config.",
                file=sys.stderr,
            )
            return 2
        if _has_config_overrides(args):
            print(
                "Error: --inspect reads an existing binary and cannot be combined with preset/pin flags.",
                file=sys.stderr,
            )
            return 2

        inspect_path = Path(args.inspect)
        try:
            raw = inspect_path.read_bytes()
        except OSError as exc:
            print(f"Error reading {inspect_path}: {exc}", file=sys.stderr)
            return 1

        try:
            decoded = decode_cfg(raw, validate=True, emit_warnings=True)
        except HwCfgValidationError as exc:
            print(f"INVALID hw_cfg ({inspect_path}): {exc}", file=sys.stderr)
            return 1

        if args.json:
            print(format_json_summary(decoded, source=str(inspect_path)))
        else:
            print(format_human_summary(decoded, source=str(inspect_path)))
        return 0

    if args.erase_config is not None:
        if args.out or args.flash:
            print(
                "Error: --erase-config cannot be combined with --out or --flash.",
                file=sys.stderr,
            )
            return 2
        if _has_config_overrides(args):
            print(
                "Error: --erase-config writes an erased 0xFF partition and cannot be combined with preset/pin flags.",
                file=sys.stderr,
            )
            return 2

        rc = flash_partition_blob(args.erase_config, make_erased_partition())
        if rc != 0:
            print(
                f"Error: esptool exited with status {rc} while erasing hw_cfg at 0x{VK_HW_CFG_PARTITION_OFFSET:06x}.",
                file=sys.stderr,
            )
            return rc
        print(
            f"Erased hw_cfg partition at 0x{VK_HW_CFG_PARTITION_OFFSET:06x} on {args.erase_config} "
            f"({VK_HW_CFG_PARTITION_SIZE} bytes of 0xFF -> headless fallback)."
        )
        return 0

    # Build and validate configuration
    cfg = build_cfg_from_args(args)
    try:
        blob = encode_partition(cfg, emit_warnings=True)
    except HwCfgValidationError as exc:
        print(f"Error: invalid hardware configuration ({exc})", file=sys.stderr)
        return 1

    decoded = decode_cfg(blob, validate=True, emit_warnings=False)

    if args.out is not None:
        out_path = Path(args.out)
        try:
            out_path.parent.mkdir(parents=True, exist_ok=True)
            out_path.write_bytes(blob)
        except OSError as exc:
            print(f"Error writing {out_path}: {exc}", file=sys.stderr)
            return 1
        if not args.json:
            print(
                f"Wrote {out_path} ({len(blob)} bytes, crc32=0x{decoded.crc32:08x}, "
                f"flags=0x{decoded.flags:08x})"
            )

    if args.flash is not None:
        rc = flash_partition_blob(args.flash, blob)
        if rc != 0:
            print(
                f"Error: esptool exited with status {rc} while flashing hw_cfg to 0x{VK_HW_CFG_PARTITION_OFFSET:06x}.",
                file=sys.stderr,
            )
            return rc
        if not args.json:
            print(
                f"Flashed hw_cfg partition to 0x{VK_HW_CFG_PARTITION_OFFSET:06x} on {args.flash} "
                f"(crc32=0x{decoded.crc32:08x})."
            )

    if args.json or (args.out is None and args.flash is None):
        if args.json:
            print(format_json_summary(decoded, source=args.out))
        else:
            print(format_human_summary(decoded))

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
