#!/usr/bin/env python3
"""Pytest verification suite for scripts/hw_cfg.py.

Verifies byte-for-byte & CRC-32 parity against scripts/hw_cfg_vectors.json,
4096-byte 0xFF partition padding, strict ESP32-S3 GPIO validation rules,
UART0 GPIO43/44 stderr warnings, CLI --out/--inspect/--json round-trips,
and --flash / --erase-config esptool invocations.
"""

from __future__ import annotations

from dataclasses import replace
import io
import json
from pathlib import Path
import struct
import subprocess
import sys
from unittest import mock

import pytest

SCRIPTS_DIR = Path(__file__).resolve().parent
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

import hw_cfg  # noqa: E402

VECTORS_PATH = SCRIPTS_DIR / "hw_cfg_vectors.json"


def load_vectors_doc() -> dict[str, object]:
    return json.loads(VECTORS_PATH.read_text(encoding="utf-8"))


def load_vectors() -> list[dict[str, object]]:
    doc = load_vectors_doc()
    vectors = doc["vectors"]
    assert isinstance(vectors, list)
    assert len(vectors) == 4
    return vectors


def run_cli(argv: list[str]) -> tuple[int, str, str]:
    stdout = io.StringIO()
    stderr = io.StringIO()
    with mock.patch.object(sys, "stdout", stdout), mock.patch.object(sys, "stderr", stderr):
        try:
            rc = hw_cfg.main(argv)
        except SystemExit as exc:
            code = exc.code
            rc = 0 if code is None else (code if isinstance(code, int) else 1)
    return rc, stdout.getvalue(), stderr.getvalue()


def test_metadata_matches_vectors_schema() -> None:
    doc = load_vectors_doc()
    assert doc["schemaVersion"] == hw_cfg.VK_HW_CFG_VERSION_V1
    assert doc["structSize"] == hw_cfg.VK_HW_CFG_STRUCT_SIZE_V1
    assert doc["partitionOffset"] == hw_cfg.VK_HW_CFG_PARTITION_OFFSET
    assert doc["partitionSize"] == hw_cfg.VK_HW_CFG_PARTITION_SIZE


@pytest.mark.parametrize("vector", load_vectors(), ids=lambda v: str(v["name"]))
def test_golden_vectors_encode_and_decode_exact(vector: dict[str, object]) -> None:
    name = str(vector["name"])
    cfg_dict = vector["config"]
    assert isinstance(cfg_dict, dict)
    expected_hex = str(vector["hex"])
    expected_bytes = bytes.fromhex(expected_hex)
    expected_crc = int(str(vector["crc32"]), 16)

    # Preset dictionary matches canonical vector config identically
    assert name in hw_cfg.PRESETS
    preset_cfg = hw_cfg.PRESETS[name]
    assert preset_cfg.to_dict() == cfg_dict

    # Encode from HwCfg.from_dict matches 64-byte hex and CRC32 byte-for-byte
    cfg = hw_cfg.HwCfg.from_dict(cfg_dict)
    raw64 = hw_cfg.encode_cfg(cfg, emit_warnings=False)
    assert len(raw64) == 64
    assert raw64 == expected_bytes
    assert raw64.hex() == expected_hex

    crc_unpacked = struct.unpack("<I", raw64[60:64])[0]
    assert crc_unpacked == expected_crc
    assert hw_cfg.compute_crc32(raw64[:60]) == expected_crc

    # Reserved region [24..59] is 36 zero bytes
    assert raw64[24:60] == b"\x00" * 36

    # Decode from 64-byte struct matches original config and CRC32
    decoded64 = hw_cfg.decode_cfg(expected_bytes, emit_warnings=False)
    assert decoded64.cfg == cfg
    assert decoded64.cfg.to_dict() == cfg_dict
    assert decoded64.crc32 == expected_crc
    assert decoded64.raw64 == expected_bytes
    assert decoded64.file_size == 64
    assert decoded64.padding_clean is True

    # Partition blob (4096 bytes) pads bytes 64..4095 with 0xFF and decodes identically
    partition = hw_cfg.encode_partition(cfg, emit_warnings=False)
    assert len(partition) == 4096
    assert partition[:64] == expected_bytes
    assert partition[64:4096] == b"\xff" * (4096 - 64)

    decoded4k = hw_cfg.decode_cfg(partition, emit_warnings=False)
    assert decoded4k.cfg == cfg
    assert decoded4k.crc32 == expected_crc
    assert decoded4k.file_size == 4096
    assert decoded4k.padding_clean is True


def test_override_flags_from_bare_devkit_matches_custom_sh1106_led_vector(
    tmp_path: Path,
) -> None:
    vectors = {str(v["name"]): v for v in load_vectors()}
    target = vectors["custom-sh1106-led"]
    out_bin = tmp_path / "custom.bin"

    rc, _, err = run_cli(
        [
            "--preset",
            "bare-devkit",
            "--oled",
            "--oled-height",
            "64",
            "--oled-x-offset",
            "2",
            "--oled-addr",
            "0x3d",
            "--pin-sda",
            "17",
            "--pin-scl",
            "18",
            "--pin-ok",
            "0",
            "--no-nav",
            "--no-battery",
            "--led",
            "--pin-led",
            "48",
            "--led-active-low",
            "--out",
            str(out_bin),
        ]
    )
    assert rc == 0, err
    blob = out_bin.read_bytes()
    assert len(blob) == 4096
    assert blob[:64].hex() == target["hex"]
    assert blob[64:] == b"\xff" * (4096 - 64)


def test_disabling_modules_from_full_preset_matches_bare_devkit(tmp_path: Path) -> None:
    vectors = {str(v["name"]): v for v in load_vectors()}
    bare = vectors["bare-devkit"]
    out_bin = tmp_path / "bare.bin"

    rc, _, err = run_cli(
        [
            "--preset",
            "full-lipo-oled32",
            "--no-oled",
            "--no-nav",
            "--no-battery",
            "--no-led",
            "--pin-ok",
            "0",
            "--out",
            str(out_bin),
        ]
    )
    assert rc == 0, err
    blob = out_bin.read_bytes()
    assert blob[:64].hex() == bare["hex"]
    assert blob[64:] == b"\xff" * (4096 - 64)


class TestBinaryHeaderAndCrcValidation:
    def test_bad_crc_rejected(self) -> None:
        raw = bytearray(hw_cfg.encode_cfg(hw_cfg.PRESETS["breadboard-oled64"]))
        raw[17] ^= 0x01  # Flip bit in pin_btn_ok without recomputing CRC
        with pytest.raises(hw_cfg.HwCfgValidationError) as exc_info:
            hw_cfg.decode_cfg(bytes(raw))
        assert exc_info.value.code == hw_cfg.VK_HW_CFG_ERR_CRC

        # Flip bit in CRC field itself
        raw2 = bytearray(hw_cfg.encode_cfg(hw_cfg.PRESETS["bare-devkit"]))
        raw2[63] ^= 0x80
        with pytest.raises(hw_cfg.HwCfgValidationError) as exc_info2:
            hw_cfg.decode_cfg(bytes(raw2))
        assert exc_info2.value.code == hw_cfg.VK_HW_CFG_ERR_CRC

    def test_bad_magic_and_erased_partition_rejected(self) -> None:
        raw = bytearray(hw_cfg.encode_cfg(hw_cfg.PRESETS["bare-devkit"]))
        raw[0:4] = b"VKHD"
        with pytest.raises(hw_cfg.HwCfgValidationError) as exc_info:
            hw_cfg.decode_cfg(bytes(raw))
        assert exc_info.value.code == hw_cfg.VK_HW_CFG_ERR_MAGIC

        erased = hw_cfg.make_erased_partition()
        assert erased == b"\xff" * 4096
        with pytest.raises(hw_cfg.HwCfgValidationError) as exc_erased:
            hw_cfg.decode_cfg(erased)
        assert exc_erased.value.code == hw_cfg.VK_HW_CFG_ERR_MAGIC

    def test_bad_version_struct_size_file_size_and_unknown_flags_rejected(self) -> None:
        base = bytearray(hw_cfg.encode_cfg(hw_cfg.PRESETS["bare-devkit"]))

        # Wrong file lengths
        for bad_len in (0, 16, 63, 65, 512, 4095, 4097):
            with pytest.raises(hw_cfg.HwCfgValidationError) as exc_len:
                hw_cfg.decode_cfg(b"\x00" * bad_len)
            assert exc_len.value.code == hw_cfg.VK_HW_CFG_ERR_SIZE

        # Unsupported version (even with recomputed CRC)
        bad_ver = bytearray(base)
        struct.pack_into("<H", bad_ver, 4, 2)
        struct.pack_into("<I", bad_ver, 60, hw_cfg.compute_crc32(bytes(bad_ver[:60])))
        with pytest.raises(hw_cfg.HwCfgValidationError) as exc_ver:
            hw_cfg.decode_cfg(bytes(bad_ver))
        assert exc_ver.value.code == hw_cfg.VK_HW_CFG_ERR_VERSION

        # Invalid struct_size (even with recomputed CRC)
        bad_sz = bytearray(base)
        struct.pack_into("<H", bad_sz, 6, 60)
        struct.pack_into("<I", bad_sz, 60, hw_cfg.compute_crc32(bytes(bad_sz[:60])))
        with pytest.raises(hw_cfg.HwCfgValidationError) as exc_sz:
            hw_cfg.decode_cfg(bytes(bad_sz))
        assert exc_sz.value.code == hw_cfg.VK_HW_CFG_ERR_SIZE

        # Unknown flag bit (1 << 5) with valid CRC
        bad_flags = bytearray(base)
        struct.pack_into("<I", bad_flags, 8, 1 << 5)
        struct.pack_into("<I", bad_flags, 60, hw_cfg.compute_crc32(bytes(bad_flags[:60])))
        with pytest.raises(hw_cfg.HwCfgValidationError) as exc_flags:
            hw_cfg.decode_cfg(bytes(bad_flags))
        assert exc_flags.value.code == hw_cfg.VK_HW_CFG_ERR_UNKNOWN_FLAGS


class TestEsp32S3GpioValidator:
    @pytest.mark.parametrize(
        "forbidden_pin",
        [3, 19, 20, *range(26, 38), 45, 46, 49, 100, -1],
    )
    def test_forbidden_pins_rejected_on_btn_ok_and_led_and_oled(
        self, forbidden_pin: int
    ) -> None:
        cfg_ok = replace(hw_cfg.PRESETS["bare-devkit"], pin_btn_ok=forbidden_pin)
        with pytest.raises(hw_cfg.HwCfgValidationError) as exc_ok:
            hw_cfg.validate_esp32s3(cfg_ok, emit_warnings=False)
        assert exc_ok.value.code == hw_cfg.VK_HW_CFG_ERR_FORBIDDEN_PIN

        cfg_led = replace(
            hw_cfg.PRESETS["bare-devkit"],
            led_enabled=True,
            pin_status_led=forbidden_pin,
        )
        with pytest.raises(hw_cfg.HwCfgValidationError) as exc_led:
            hw_cfg.validate_esp32s3(cfg_led, emit_warnings=False)
        assert exc_led.value.code == hw_cfg.VK_HW_CFG_ERR_FORBIDDEN_PIN

        cfg_sda = replace(
            hw_cfg.PRESETS["breadboard-oled64"],
            pin_oled_sda=forbidden_pin,
        )
        with pytest.raises(hw_cfg.HwCfgValidationError) as exc_sda:
            hw_cfg.validate_esp32s3(cfg_sda, emit_warnings=False)
        assert exc_sda.value.code == hw_cfg.VK_HW_CFG_ERR_FORBIDDEN_PIN

        # If fits in uint8, also verify decode_cfg rejects binary with valid CRC
        if 0 <= forbidden_pin <= 255:
            packed = hw_cfg.pack_cfg_unchecked(cfg_led)
            with pytest.raises(hw_cfg.HwCfgValidationError) as exc_dec:
                hw_cfg.decode_cfg(packed, emit_warnings=False)
            assert exc_dec.value.code == hw_cfg.VK_HW_CFG_ERR_FORBIDDEN_PIN

    def test_unassigned_pin_none_on_enabled_role_reports_pin_role(self) -> None:
        cfg_ok = replace(hw_cfg.PRESETS["bare-devkit"], pin_btn_ok=hw_cfg.VK_HW_CFG_PIN_NONE)
        with pytest.raises(hw_cfg.HwCfgValidationError) as exc_ok:
            hw_cfg.validate_esp32s3(cfg_ok, emit_warnings=False)
        assert exc_ok.value.code == hw_cfg.VK_HW_CFG_ERR_PIN_ROLE

        cfg_led = replace(
            hw_cfg.PRESETS["bare-devkit"],
            led_enabled=True,
            pin_status_led=hw_cfg.VK_HW_CFG_PIN_NONE,
        )
        with pytest.raises(hw_cfg.HwCfgValidationError) as exc_led:
            hw_cfg.validate_esp32s3(cfg_led, emit_warnings=False)
        assert exc_led.value.code == hw_cfg.VK_HW_CFG_ERR_PIN_ROLE

        cfg_sda = replace(
            hw_cfg.PRESETS["breadboard-oled64"],
            pin_oled_sda=hw_cfg.VK_HW_CFG_PIN_NONE,
        )
        with pytest.raises(hw_cfg.HwCfgValidationError) as exc_sda:
            hw_cfg.validate_esp32s3(cfg_sda, emit_warnings=False)
        assert exc_sda.value.code == hw_cfg.VK_HW_CFG_ERR_PIN_ROLE

    def test_forbidden_pins_inside_adc1_and_rtc_ranges_rejected_as_forbidden(self) -> None:
        # GPIO3 is inside 1..10 (ADC1), GPIO19/20 are inside 1..21 (RTC), all forbidden!
        base = hw_cfg.PRESETS["full-lipo-oled32"]

        with pytest.raises(hw_cfg.HwCfgValidationError) as exc_vbat:
            hw_cfg.validate_esp32s3(replace(base, pin_vbat_adc=3), emit_warnings=False)
        assert exc_vbat.value.code == hw_cfg.VK_HW_CFG_ERR_FORBIDDEN_PIN

        for usb_pin in (19, 20):
            with pytest.raises(hw_cfg.HwCfgValidationError) as exc_vbus:
                hw_cfg.validate_esp32s3(
                    replace(base, pin_vbus_sense=usb_pin), emit_warnings=False
                )
            assert exc_vbus.value.code == hw_cfg.VK_HW_CFG_ERR_FORBIDDEN_PIN

            with pytest.raises(hw_cfg.HwCfgValidationError) as exc_btn:
                hw_cfg.validate_esp32s3(
                    replace(base, pin_btn_ok=usb_pin), emit_warnings=False
                )
            assert exc_btn.value.code == hw_cfg.VK_HW_CFG_ERR_FORBIDDEN_PIN

    def test_gpio0_rejected_for_led_sda_scl_nav_vbat_vbus_and_battery_btn_ok(self) -> None:
        # GPIO0 allowed ONLY for pin_btn_ok when battery_enabled is False
        assert (
            hw_cfg.validate_esp32s3(
                replace(hw_cfg.PRESETS["bare-devkit"], pin_btn_ok=0),
                emit_warnings=False,
            )
            == []
        )

        # GPIO0 as LED
        with pytest.raises(hw_cfg.HwCfgValidationError) as exc_led:
            hw_cfg.validate_esp32s3(
                replace(
                    hw_cfg.PRESETS["bare-devkit"],
                    pin_btn_ok=1,
                    led_enabled=True,
                    pin_status_led=0,
                ),
                emit_warnings=False,
            )
        assert exc_led.value.code == hw_cfg.VK_HW_CFG_ERR_PIN_ROLE

        # GPIO0 as SDA / SCL
        for field_name in ("pin_oled_sda", "pin_oled_scl"):
            cfg = replace(hw_cfg.PRESETS["breadboard-oled64"], **{field_name: 0})
            with pytest.raises(hw_cfg.HwCfgValidationError) as exc_i2c:
                hw_cfg.validate_esp32s3(cfg, emit_warnings=False)
            assert exc_i2c.value.code == hw_cfg.VK_HW_CFG_ERR_PIN_ROLE

        # GPIO0 as NAV UP / DOWN / BACK
        for field_name in ("pin_btn_up", "pin_btn_down", "pin_btn_back"):
            cfg = replace(hw_cfg.PRESETS["breadboard-oled64"], **{field_name: 0})
            with pytest.raises(hw_cfg.HwCfgValidationError) as exc_nav:
                hw_cfg.validate_esp32s3(cfg, emit_warnings=False)
            assert exc_nav.value.code == hw_cfg.VK_HW_CFG_ERR_PIN_ROLE

        # GPIO0 as VBAT / VBUS / battery-enabled BTN_OK
        for field_name in ("pin_vbat_adc", "pin_vbus_sense", "pin_btn_ok"):
            cfg = replace(hw_cfg.PRESETS["full-lipo-oled32"], **{field_name: 0})
            with pytest.raises(hw_cfg.HwCfgValidationError) as exc_bat:
                hw_cfg.validate_esp32s3(cfg, emit_warnings=False)
            assert exc_bat.value.code == hw_cfg.VK_HW_CFG_ERR_PIN_ROLE

    @pytest.mark.parametrize("bad_vbat", [0, 11, 12, 18, 21, 38, 48])
    def test_vbat_outside_adc1_rejected(self, bad_vbat: int) -> None:
        cfg = replace(hw_cfg.PRESETS["full-lipo-oled32"], pin_vbat_adc=bad_vbat)
        with pytest.raises(hw_cfg.HwCfgValidationError) as exc_info:
            hw_cfg.validate_esp32s3(cfg, emit_warnings=False)
        assert exc_info.value.code == hw_cfg.VK_HW_CFG_ERR_PIN_ROLE

    @pytest.mark.parametrize("bad_rtc", [0, 22, 25, 38, 42, 48])
    def test_vbus_and_battery_btn_ok_outside_rtc_rejected(self, bad_rtc: int) -> None:
        cfg_vbus = replace(hw_cfg.PRESETS["full-lipo-oled32"], pin_vbus_sense=bad_rtc)
        with pytest.raises(hw_cfg.HwCfgValidationError) as exc_vbus:
            hw_cfg.validate_esp32s3(cfg_vbus, emit_warnings=False)
        assert exc_vbus.value.code == hw_cfg.VK_HW_CFG_ERR_PIN_ROLE

        cfg_ok = replace(hw_cfg.PRESETS["full-lipo-oled32"], pin_btn_ok=bad_rtc)
        with pytest.raises(hw_cfg.HwCfgValidationError) as exc_ok:
            hw_cfg.validate_esp32s3(cfg_ok, emit_warnings=False)
        assert exc_ok.value.code == hw_cfg.VK_HW_CFG_ERR_PIN_ROLE

    def test_nav_without_oled_rejected(self) -> None:
        cfg = replace(
            hw_cfg.PRESETS["breadboard-oled64"],
            oled_enabled=False,
            pin_oled_sda=hw_cfg.VK_HW_CFG_PIN_NONE,
            pin_oled_scl=hw_cfg.VK_HW_CFG_PIN_NONE,
        )
        with pytest.raises(hw_cfg.HwCfgValidationError) as exc_info:
            hw_cfg.validate_esp32s3(cfg, emit_warnings=False)
        assert exc_info.value.code == hw_cfg.VK_HW_CFG_ERR_NAV_WITHOUT_OLED

    def test_invalid_oled_params_rejected(self) -> None:
        base = hw_cfg.PRESETS["breadboard-oled64"]
        for bad_cfg in (
            replace(base, oled_height=16),
            replace(base, oled_height=0),
            replace(base, oled_x_offset=5),
            replace(base, oled_x_offset=-1),
            replace(base, oled_i2c_addr=0x3E),
        ):
            with pytest.raises(hw_cfg.HwCfgValidationError) as exc_info:
                hw_cfg.validate_esp32s3(bad_cfg, emit_warnings=False)
            assert exc_info.value.code == hw_cfg.VK_HW_CFG_ERR_OLED_PARAMS

    def test_duplicate_pins_rejected_among_enabled_roles_only(self) -> None:
        base = hw_cfg.PRESETS["full-lipo-oled32"]
        for dup_cfg in (
            replace(base, pin_oled_scl=base.pin_oled_sda),
            replace(base, pin_btn_up=base.pin_btn_ok),
            replace(base, pin_vbus_sense=base.pin_vbat_adc),
            replace(base, led_enabled=True, pin_status_led=base.pin_oled_sda),
        ):
            with pytest.raises(hw_cfg.HwCfgValidationError) as exc_info:
                hw_cfg.validate_esp32s3(dup_cfg, emit_warnings=False)
            assert exc_info.value.code == hw_cfg.VK_HW_CFG_ERR_PIN_CONFLICT

        # Disabled role sharing pin number with an enabled role must NOT conflict
        disabled_dup = replace(base, led_enabled=False, pin_status_led=base.pin_btn_ok)
        assert hw_cfg.validate_esp32s3(disabled_dup, emit_warnings=False) == []

    def test_uart0_gpio43_and_gpio44_emit_warning_to_stderr(self, tmp_path: Path) -> None:
        out_bin = tmp_path / "uart_warn.bin"
        rc, out, err = run_cli(
            [
                "--preset",
                "bare-devkit",
                "--oled",
                "--pin-sda",
                "43",
                "--pin-scl",
                "44",
                "--out",
                str(out_bin),
            ]
        )
        assert rc == 0
        assert "Wrote" in out
        assert "GPIO43" in err
        assert "GPIO44" in err

        rc_insp, json_out, insp_err = run_cli(["--inspect", str(out_bin), "--json"])
        assert rc_insp == 0
        assert "GPIO43" in insp_err
        assert "GPIO44" in insp_err
        parsed = json.loads(json_out)
        assert parsed["valid"] is True
        assert len(parsed["warnings"]) == 2


class TestCliRoundTripAndFlashing:
    @pytest.mark.parametrize("vector", load_vectors(), ids=lambda v: str(v["name"]))
    def test_cli_out_and_inspect_json_roundtrip(
        self, vector: dict[str, object], tmp_path: Path
    ) -> None:
        preset_name = str(vector["name"])
        out_bin = tmp_path / f"{preset_name}.bin"

        rc_out, out_stdout, out_stderr = run_cli(
            ["--preset", preset_name, "--out", str(out_bin)]
        )
        assert rc_out == 0, out_stderr
        assert str(out_bin) in out_stdout

        blob = out_bin.read_bytes()
        assert len(blob) == 4096
        assert blob[:64].hex() == vector["hex"]
        assert blob[64:] == b"\xff" * (4096 - 64)

        # Inspect 4096B file as JSON
        rc_json, json_stdout, json_stderr = run_cli(
            ["--inspect", str(out_bin), "--json"]
        )
        assert rc_json == 0, json_stderr
        payload = json.loads(json_stdout)
        assert payload["valid"] is True
        assert payload["file_size"] == 4096
        assert payload["padding_clean"] is True
        assert payload["crc32"] == vector["crc32"]
        assert payload["hex"] == vector["hex"]
        assert payload["config"] == vector["config"]

        # Inspect raw 64B slice as human-readable text
        raw64_path = tmp_path / f"{preset_name}_64.bin"
        raw64_path.write_bytes(blob[:64])
        rc_txt, txt_stdout, txt_stderr = run_cli(["--inspect", str(raw64_path)])
        assert rc_txt == 0, txt_stderr
        assert "VK_HW_CFG_OK" in txt_stdout
        assert str(vector["crc32"]) in txt_stdout

    def test_cli_rejects_invalid_config_and_corrupted_inspect_file(
        self, tmp_path: Path
    ) -> None:
        bad_out = tmp_path / "should_not_exist.bin"
        rc_bad, _, err_bad = run_cli(
            ["--preset", "bare-devkit", "--nav", "--out", str(bad_out)]
        )
        assert rc_bad != 0
        assert hw_cfg.VK_HW_CFG_ERR_NAV_WITHOUT_OLED in err_bad
        assert not bad_out.exists()

        corrupt_path = tmp_path / "corrupt.bin"
        raw = bytearray(hw_cfg.encode_partition(hw_cfg.PRESETS["bare-devkit"]))
        raw[10] = 0xAA
        corrupt_path.write_bytes(bytes(raw))

        rc_insp, _, err_insp = run_cli(["--inspect", str(corrupt_path), "--json"])
        assert rc_insp != 0
        assert hw_cfg.VK_HW_CFG_ERR_CRC in err_insp

    def test_cli_flash_and_erase_config_invoke_esptool_at_0x460000(self) -> None:
        captured_calls: list[tuple[list[str], bytes]] = []

        def fake_run(cmd: list[str], check: bool = False) -> subprocess.CompletedProcess[bytes]:
            assert check is False
            tmp_file = Path(cmd[-1])
            assert tmp_file.exists()
            captured_calls.append((list(cmd), tmp_file.read_bytes()))
            return subprocess.CompletedProcess(cmd, 0)

        with mock.patch.object(hw_cfg.subprocess, "run", side_effect=fake_run):
            rc_flash, _, err_flash = run_cli(
                ["--preset", "breadboard-oled64", "--flash", "/dev/ttyACM0"]
            )
            assert rc_flash == 0, err_flash

            rc_erase, _, err_erase = run_cli(["--erase-config", "/dev/ttyACM0"])
            assert rc_erase == 0, err_erase

        assert len(captured_calls) == 2

        flash_cmd, flash_bytes = captured_calls[0]
        assert flash_cmd[1:-1] == [
            "-m",
            "esptool",
            "--chip",
            "esp32s3",
            "-p",
            "/dev/ttyACM0",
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
            "0x460000",
        ]
        assert not Path(flash_cmd[-1]).exists()  # temp file cleaned up
        assert flash_bytes == hw_cfg.encode_partition(hw_cfg.PRESETS["breadboard-oled64"])

        erase_cmd, erase_bytes = captured_calls[1]
        assert erase_cmd[-2] == "0x460000"
        assert not Path(erase_cmd[-1]).exists()  # temp file cleaned up
        assert erase_bytes == b"\xff" * 4096
